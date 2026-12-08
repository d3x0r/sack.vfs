// sack-gui imglib-webgpu — shared types and globals.
//
// This driver registers three sack interfaces against the WebGPU/Dawn layer
// already linked into sack-gui:
//
//   webgpu.image      (IMAGE_INTERFACE)     — interface_image.cc
//   webgpu.image.3d   (IMAGE_3D_INTERFACE)  — interface_image_3d.cc
//   webgpu.render.3d  (RENDER3D_INTERFACE)  — interface_render_3d.cc
//
// Each interface_*.cc is the registration TU — it owns the struct of
// function pointers and the PRIORITY_PRELOAD that calls RegisterInterface.
// Function bodies live in the *_ops.cc TUs.
//
// Per-image GPU state is held in a driver-side PTREEROOT keyed by Image*
// rather than embedded in ImageFile_tag. Embedding would have required
// -D_WEBGPU_DRIVER propagated to every TU that allocates an ImageFile —
// including sack's own CPU imglib (the sack.image fallback the driver
// delegates to). Side-table costs one tree lookup per access, which is
// rounding error next to the actual draw work.
//
// CPU fallback: at first-use we resolve sack.image / sack.image++ and copy
// its function pointer table into ours; entries we want to GPU-accelerate
// are then overwritten. Result: every IMAGE_INTERFACE slot has a working
// implementation without 100+ trivial dispatch stubs.

#ifndef SACK_GUI_IMGLIB_WEBGPU_LOCAL_H
#define SACK_GUI_IMGLIB_WEBGPU_LOCAL_H

#ifndef _WEBGPU_DRIVER
#define _WEBGPU_DRIVER
#endif

#ifndef __3D__
#define __3D__
#endif

#ifndef IMAGE_LIBRARY_SOURCE
#define IMAGE_LIBRARY_SOURCE
#endif
#include <node.h>

#include <stdhdrs.h>
#include <procreg.h>
#include <imglib/imagestruct.h>
#include <imglib/fontstruct.h>
#include <image.h>
#include <image3d.h>
#include <render.h>
#include <render3d.h>
#include <sqlgetoption.h>


#undef New
#undef Reallocate
#undef Allocate

#include "webgpu/webgpu.h"

#include "pose.h"

// WGSL `struct Draw { mvp : mat4x4<f32>, clip : vec4<f32> }` -- 20 floats.
#define WEBGPU_DRAW_FLOATS       20
#define WEBGPU_DRAW_UNIFORM_SIZE ( WEBGPU_DRAW_FLOATS * sizeof( float ) )

IMAGE_NAMESPACE

// ----------------------------------------------------------------------
// Per-driver global state.
// ----------------------------------------------------------------------
//
// device_ / queue_ are borrowed from a WGPUDevice created on the JS side
// via sack.gpu.requestAdapter().requestDevice(). The webgpu_module exposes
// webgpu_get_active_device() / webgpu_get_active_queue() (added alongside
// the existing webgpu_get_instance() accessor) so we can pick them up
// lazily on first draw.
//
struct webgpu_image_driver_state
{
	// Cached CPU image interface — used as the fallback for every entry
	// we don't GPU-accelerate. Resolved lazily on first use to dodge
	// PRIORITY_PRELOAD ordering issues.
	PIMAGE_INTERFACE     cpu_image_interface;
	PIMAGE_3D_INTERFACE  cpu_image_3d_interface;

	// Borrowed device/queue. NULL until JS produces a device.
	WGPUDevice device_;
	WGPUQueue  queue_;

	// Four internal pipelines, lazily created on first draw that needs them.
	//
	//   pipe_solid    : pos(vec2) + color(u8x4)                — lines, rects, BlatColor*
	//   pipe_textured : pos(vec2) + uv(vec2) + tint(u8x4)      — BlotImage COPY / SHADED
	//   pipe_multi    : pos(vec2) + uv(vec2) + 3×u8x4 shade    — BlotImage MULTISHADE
	//   pipe_normal   : pos+uv+tint, diffuse + normal map      — lit BlotImage with normal-map
	//
	WGPURenderPipeline pipe_solid_;
	WGPURenderPipeline pipe_textured_;
	WGPURenderPipeline pipe_multi_;
	WGPURenderPipeline pipe_normal_;
	// World-panel variants: same shaders, depth-TESTED against the 3D scene
	// (see make_depth_stencil_state). NULL when the surface has no depth
	// attachment; the getters then return the HUD pipelines.
	WGPURenderPipeline pipe_solid_w_;
	WGPURenderPipeline pipe_textured_w_;
	WGPURenderPipeline pipe_multi_w_;
	WGPURenderPipeline pipe_normal_w_;

	// World camera for posed panels, column-major, as three.js stores them:
	// camera.projectionMatrix.elements and camera.matrixWorldInverse.elements.
	// Set every frame from JS (ctx.setWorldCamera). Until it's set, posed
	// panels aren't drawn.
	float    world_proj_[16];
	float    world_view_[16];
	uint32_t world_camera_valid_;

	// The pass world panels draw into, and the attachment state the world
	// pipelines + bundles are built for. Normally three's scene pass: the
	// canvas pass when three renders direct, an offscreen (often float, often
	// MSAA) target when it renders sRGB / tone mapped. Undefined color =
	// not seen yet: world pipelines follow the surface (color + depth, 1x).
	WGPUTextureFormat world_color_format_;
	WGPUTextureFormat world_depth_format_;
	uint32_t          world_samples_;
	uint32_t          world_linear_;        // float target: shaders emit linear
	uint32_t          world_target_generation_;  // bumped on any change above
	uint32_t          world_drawn_this_frame_;   // cleared at the canvas pass

	WGPUBindGroupLayout bgl_globals_;        // group(0): palette + lighting uniforms
	WGPUBindGroupLayout bgl_draw_;           // group(1): per-image Draw uniform (mvp + clip)
	WGPUBindGroupLayout bgl_texture_;        // group(2): sampler + diffuse  (textured/multi)
	WGPUBindGroupLayout bgl_texture_normal_; // group(2): sampler + diffuse + normal (normal pipe)
	WGPUSampler        sampler_linear_;
	WGPUSampler        sampler_nearest_;

	// Theme palette. Late-resolved colors: vertices carry a base-color index
	// (or literal RGBA when the high bit is set); the fragment shader looks
	// up palette_[index] when the index path is taken. Theme swap rewrites
	// this buffer; no bundle invalidation needed.
	WGPUBuffer    palette_buffer_;
	WGPUBuffer    lighting_buffer_;          // Lighting uniform — see shaders.wgsl
	WGPUBindGroup globals_group_;            // bound at group(0) — palette + lighting
	uint32_t      palette_generation_;

	// Color format of the swapchain attachment our bundles target. Set once
	// by the binding (after surface configure) via webgpu_image_set_surface_format,
	// or defaults to BGRA8Unorm on Windows / RGBA8Unorm elsewhere — the
	// format is a platform constant in practice (not even GL had this vary).
	WGPUTextureFormat surface_format_;

	// Depth-stencil format of the render pass that will execute our bundles.
	// Undefined = pure 2D pass (no depth attachment) — bundles record with
	// depthStencilFormat=Undefined.  Non-Undefined = mixed-mode pass (e.g.
	// three.js 3D content + our HUD bundles on top); bundles record with
	// depthStencilFormat=this + depthReadOnly=true so they don't write depth
	// but pass attachment compatibility checks. Caller (canvas binding /
	// three.js integration) sets this via webgpu_image_set_surface_depth_format
	// before any drawing.
	WGPUTextureFormat surface_depth_format_;

	// Bumped when any font's atlas resizes (so per-image bundles can compare
	// against bundle_atlas_generation_ and re-record).
	uint32_t   font_atlas_generation_;

	// Bumped whenever surface_depth_format_ changes. Each per-image entry
	// records the value it last encoded its bundle with; mismatch on a
	// frame walk forces a re-record so the bundle's attachment state
	// catches up.
	uint32_t   depth_format_generation_;

	RCOORD scale;

	// Surface dimensions. Used to convert PSI pixel coords to NDC at
	// op-record time. The binding/sack-side hook calls
	// webgpu_image_set_surface_size on canvas configure/resize.
	uint32_t surface_w_;
	uint32_t surface_h_;

	uint32_t flags_initialized_ : 1;
};

#ifndef IMAGE_LIBRARY_SOURCE_MAIN
extern
#endif
struct webgpu_image_driver_state webgpu_image_driver;
#define l webgpu_image_driver

// First-use initializer. Idempotent. Resolves the CPU interface(s) and
// (if the JS device is ready) the device/queue. Returns TRUE if both the
// CPU fallback AND the device are now usable, FALSE if the device is not
// yet available (CPU fallback can still be used regardless).
LOGICAL webgpu_image_ensure_init( void );

// Returns our driver's IMAGE_INTERFACE pointer, populated and ready to
// be installed as an image's reverse_interface. NULL if the CPU fallback
// hasn't resolved yet (very early init).
PIMAGE_INTERFACE webgpu_image_get_interface_for_reverse( void );

// Returns the resolved CPU image interface, or NULL if it hasn't been
// registered yet. The override functions use this for non-FINAL_RENDER
// targets.
PIMAGE_INTERFACE webgpu_image_get_cpu( void );

// Pipeline lazy-creation. Returns NULL if the device isn't ready.
// world != 0 selects the depth-tested world-panel variant.
WGPURenderPipeline webgpu_image_get_pipe_solid   ( int world = 0 );
WGPURenderPipeline webgpu_image_get_pipe_textured( int world = 0 );
WGPURenderPipeline webgpu_image_get_pipe_multi   ( int world = 0 );
WGPURenderPipeline webgpu_image_get_pipe_normal  ( int world = 0 );

// Setters wired up by sack-side / JS-side code as appropriate.
void webgpu_image_set_surface_format       ( WGPUTextureFormat fmt );
void webgpu_image_set_surface_depth_format ( WGPUTextureFormat fmt );
void webgpu_image_set_surface_size         ( uint32_t w, uint32_t h );
void webgpu_image_set_light_direction( float x, float y, float z );
void webgpu_image_set_light_color    ( float r, float g, float b );
void webgpu_image_set_ambient        ( float r, float g, float b, float intensity );
void webgpu_image_set_palette_entry  ( int idx, float r, float g, float b, float a );
void webgpu_image_refresh_psi_palette( void );  // re-pulls slots 1..14 from PSI

// Bind a normal map to an image. When a BlotImage* targets this image as
// source, the driver routes the draw through pipe_normal_ instead of
// pipe_textured_. Pass NULL normal to clear.
void webgpu_image_set_normal_map( Image diffuse, Image normal );

// Ensure src has an up-to-date GPU texture mirroring its CPU pixmap.
// Returns NULL if device not ready or src has no data. Idempotent.
WGPUTexture webgpu_image_ensure_src_texture( Image src );

// Per-source bind groups (sampler + texture(s)). Lazy-created and cached
// on the source's webgpu_per_image; invalidated when the texture changes.
WGPUBindGroup webgpu_image_get_diffuse_bg( Image src );
WGPUBindGroup webgpu_image_get_normal_bg ( Image src );

// ----------------------------------------------------------------------
// Per-image extra state — hangs off ImageFile::wgpuPerImage.
// ----------------------------------------------------------------------
struct webgpu_per_image
{
	// Source-side: the GPU texture mirroring the CPU pixmap, refreshed
	// from img->image whenever IF_FLAG_UPDATED is set.
	WGPUTexture     src_texture_;
	WGPUTextureView src_view_;
	uint32_t        src_upload_generation_;
	// Byte order of the pixels: the decoders follow the interface's
	// bGLColorMode at the moment they run (1 = RGBA, 0 = sack-native BGRA),
	// and JS loads turn it on while PSI's own loads may run with it off.
	// Recorded at load by our loader wrappers; unknown is decided from the
	// current mode at first upload.
	int             src_order_;   // 0 unknown, 1 RGBA, 2 BGRA
	WGPUTextureFormat src_format_;

	// Optional normal map paired with this image. When present, BlotImage*
	// sourcing this image routes through pipe_normal_. Set via
	// webgpu_image_set_normal_map(). NOT owned — caller owns the Image
	// lifetime; the per-image entry holds borrowed pointers and is
	// invalidated by the normal image's own UnmakeImageFileEx.
	Image           normal_image_;

	// Cached bind groups for group(1). Recreated on src_texture_ change.
	WGPUBindGroup   diffuse_bg_;          // sampler + diffuse
	WGPUBindGroup   normal_bg_;           // sampler + diffuse + normal
	Image           normal_bg_for_image_; // what normal_image_ was when normal_bg_ was built

	// Target-side: per-subimage retained render bundle. NULL means
	// "needs recording on next frame walk."
	WGPURenderBundle bundle_;
	uint32_t         bundle_lock_;            // simple LockedExchange spinlock
	uint32_t         dirty_;                  // atomic; set by any thread on op
	uint32_t         bundle_atlas_generation_;
	uint32_t         bundle_palette_generation_;
	uint32_t         bundle_depth_generation_;
	uint32_t         bundle_world_target_generation_;  // world bundles only
	uint32_t         bundle_world_;           // pipeline variant the bundle was recorded with

	// Set on the sub-image of a posed (world-space) virtual renderer. The
	// HUD walk skips such an image and its children; the world pass draws
	// it as a root with its own pose.
	uint32_t         world_;

	// Retained op-list snapshot — what the bundle was recorded from.
	struct webgpu_op_list *ops_;

	// Per-image Draw uniform (group 1): mvp + clip rect. The bundle binds
	// draw_bg_ once at record time; the walker rewrites draw_buffer_'s
	// contents when the image moves, so replay needs no re-record. Created
	// once and never replaced for the life of the entry -- a bundle holds
	// the bind group, so swapping it would silently strand the bundle.
	WGPUBuffer    draw_buffer_;
	WGPUBindGroup draw_bg_;
	float         draw_last_[WEBGPU_DRAW_FLOATS];   // last values written
	uint32_t      draw_written_;                    // draw_last_ is valid

	// Set after a bundle record. The next draw op on this subimage
	// resets the op-list before appending — that's how we model PSI's
	// "smudged control redraws itself fresh" semantics without needing
	// PSI to explicitly clear anything.
	uint32_t needs_reset_;
};
// Holds an image's bundle_lock_ for a scope. PSI draws from whatever thread
// its event arrived on (HUD mouse comes from the window thread) while the
// frame walker records on the JS thread; every op-list append and every
// record must hold this, or the record reads a list that grows / reallocs
// under it. Not recursive.
struct webgpu_pi_lock {
	uint32_t *p;
	webgpu_pi_lock( struct webgpu_per_image *pi ) : p( &pi->bundle_lock_ ) {
		while( LockedExchange( p, 1 ) ) Relinquish();
	}
	~webgpu_pi_lock() { *p = 0; }
};
struct webgpu_op_list;  // opaque — defined in bundle.cc

// ----------------------------------------------------------------------
// Op-list API — called from image_ops.cc when recording a GPU draw, and
// from the frame walker to encode the recorded ops into a WGPURenderBundle.
//
// The list is segregated by pipeline (solid / textured / multi-shaded) so
// the encoder can issue one setPipeline+draw per pipeline-in-use, with
// inner batch breaks only on texture changes for the textured pipelines.
//
// All append calls are caller-locked: ops_list itself is not thread-safe.
// Callers (subimage recording paths) take the per-subimage lock first.
// ----------------------------------------------------------------------

struct webgpu_op_list *webgpu_op_list_new   ( void );
void                   webgpu_op_list_release( struct webgpu_op_list *ops );
void                   webgpu_op_list_reset ( struct webgpu_op_list *ops );

// Solid-colored quad in clip space. Vertex order: TL, TR, BL, BR (tristrip).
// `color` is the packed u32 (palette-index encoding or literal RGBA per the
// resolve_color() convention in shaders.wgsl).
void webgpu_op_list_solid_quad( struct webgpu_op_list *ops,
                                 float x0, float y0, float x1, float y1,
                                 uint32_t color );

// Solid-colored arbitrary tristrip (4 NDC verts in tristrip order).
// Used for diagonal lines — perpendicular-offset quads aren't axis-aligned.
void webgpu_op_list_solid_tristrip( struct webgpu_op_list *ops,
                                     const float verts[4][2],
                                     uint32_t color );

// Textured quad with per-vertex tint. `verts` and `uvs` are 4×vec2 arrays
// (caller fills in any transform). Batch is keyed by `source` so the encoder
// can look up the cached bind group at record time. Texture upload is
// resolved on demand via webgpu_image_ensure_src_texture.
void webgpu_op_list_textured_quad( struct webgpu_op_list *ops,
                                    const float verts[4][2],
                                    const float uvs[4][2],
                                    uint32_t tint,
                                    Image source );

// Multi-shaded textured quad — three per-vertex shade colors (one per
// source channel).
void webgpu_op_list_multi_quad( struct webgpu_op_list *ops,
                                 const float verts[4][2],
                                 const float uvs[4][2],
                                 uint32_t shadeR, uint32_t shadeG, uint32_t shadeB,
                                 Image source );

// ----------------------------------------------------------------------
// Custom-shader ops (driver_pipelines.cc). A caller-supplied WGSL fragment
// stage over a quad; the driver supplies the vertex stage, the per-image
// Draw uniform (mvp + clip), LINEAR_OUT and premultiplied output. The user
// code defines
//     fn shade( in : CustomIn ) -> vec4<f32>     // straight (not premul) rgba
// with CustomIn { clip_pos, uv (0..1 over the quad), local (image pixels) },
// and may declare
//     @group(2) @binding(0) var<uniform>       u     : <its struct>;   (uniform_size > 0)
//     @group(2) @binding(1) var<storage, read> cells : <its type>;     (storage_size > 0)
// Buffers live in the shader object; writing them needs no bundle re-record
// (the bundle captures the bind group, not the contents) -- animation and
// content updates are just writes. Reference counted: op lists hold one
// per batch.
// ----------------------------------------------------------------------
struct webgpu_custom_shader;
// NULL on failure; for a WGSL error, `err` gets "line:col: message" lines
// (line numbers in the caller's code). err may be NULL.
// `sheet` (optional): a fixed-cell glyph sheet, bound as
//     @group(2) @binding(2) var sheet      : texture_2d<f32>;
//     @group(2) @binding(3) var sheet_samp : sampler;          (nearest)
// The shader holds a reference to it.
struct webgpu_cell_sheet;
struct webgpu_custom_shader *webgpu_custom_shader_create( const char *wgsl,
                                                          uint32_t uniform_size,
                                                          uint32_t storage_size,
                                                          struct webgpu_cell_sheet *sheet,
                                                          char *err, size_t errlen );

// ----------------------------------------------------------------------
// Fixed-cell glyph sheet (cell_sheet.cc). Every glyph in a cell of one
// size; slot N is at ( N % cols, N / cols ) * cell. Slots 0..127 = ASCII.
// Other code points get a slot on first use (rendered + uploaded then).
// Capacity fixed at creation (<= 8192x8192 texels); full -> '?'.
// ----------------------------------------------------------------------
struct webgpu_cell_sheet *webgpu_cell_sheet_create( SFTFont font, uint32_t capacity );
void     webgpu_cell_sheet_addref ( struct webgpu_cell_sheet *s );
void     webgpu_cell_sheet_release( struct webgpu_cell_sheet *s );
uint32_t webgpu_cell_sheet_slot   ( struct webgpu_cell_sheet *s, uint32_t rune );
void     webgpu_cell_sheet_info   ( struct webgpu_cell_sheet *s, uint32_t *cell_w, uint32_t *cell_h,
                                    uint32_t *cols, uint32_t *rows, uint32_t *capacity, uint32_t *used );
WGPUTextureView webgpu_cell_sheet_view ( struct webgpu_cell_sheet *s );
Image           webgpu_cell_sheet_image( struct webgpu_cell_sheet *s );   // the CPU copy
void webgpu_custom_shader_addref ( struct webgpu_custom_shader *s );
void webgpu_custom_shader_release( struct webgpu_custom_shader *s );
void webgpu_custom_shader_write_uniform( struct webgpu_custom_shader *s, uint32_t offset,
                                         const void *data, size_t len );
void webgpu_custom_shader_write_storage( struct webgpu_custom_shader *s, uint32_t offset,
                                         const void *data, size_t len );
WGPURenderPipeline webgpu_custom_shader_pipeline  ( struct webgpu_custom_shader *s, int world );
WGPUBindGroup      webgpu_custom_shader_bind_group( struct webgpu_custom_shader *s );
void webgpu_op_list_custom_quad( struct webgpu_op_list *ops,
                                 const float verts[4][2],
                                 struct webgpu_custom_shader *shader );
// Draw one onto an image (pixels, image-local). Part of that image's repaint
// like any other draw op -- call it from the image's draw/redraw.
void webgpu_image_draw_custom( Image dest, int32_t x, int32_t y, uint32_t w, uint32_t h,
                               struct webgpu_custom_shader *shader );

// Normal-mapped textured quad — same vertex format as textured. The
// source's previously bound normal-map (via webgpu_image_set_normal_map)
// is picked up at encode time when the normal-pipeline bind group is built.
void webgpu_op_list_normal_quad( struct webgpu_op_list *ops,
                                  const float verts[4][2],
                                  const float uvs[4][2],
                                  uint32_t tint,
                                  Image source );

// Encode the op-list into a new WGPURenderBundle. Returns NULL if no ops
// to encode (or device not yet ready). The caller owns the returned bundle
// and must wgpuRenderBundleRelease when done. The op-list is left intact as
// the bundle's retained source (see needs_reset_).
//
// `color_format` should match the target attachment so the bundle is
// compatible with the executing pass.
WGPURenderBundle webgpu_op_list_record( struct webgpu_op_list *ops,
                                         WGPUTextureFormat color_format,
                                         WGPUBindGroup draw_bg,
                                         int world );

// Allocate-on-demand for an image's per-image state.
struct webgpu_per_image *webgpu_per_image_get( Image img );
// Lookup only -- NULL if the image has no entry. For hot paths that must
// not create entries for every image they visit.
struct webgpu_per_image *webgpu_per_image_find( Image img );
void webgpu_per_image_release( Image img );          // any thread: unlinks, defers GPU frees
void webgpu_per_image_drain_releases( void );        // render thread: frees deferred entries

// Hook the frame walker calls to compose dirty subimages back into a bundle.
void webgpu_image_mark_dirty( Image img );
void webgpu_image_execute_into_pass( WGPURenderPassEncoder pass, Image root );

// Designate the PSI image that's bound to the active surface — i.e. the
// root of the image tree we should walk when the binding tells us a
// surface-targeting render pass is about to end. Pass NULL to detach.
// Called by sack-side code that connects an Image to a canvas. Parameter
// is void* so the canvas binding TU doesn't have to pull sack imglib
// headers (Image == struct ImageFile_tag *).
void webgpu_image_set_surface_root( void *root );

// World pass. set_world_camera takes three.js-layout column-major matrices.
// draw_posed walks `img` as the root of a panel placed by `pose`, through
// the world camera, with the depth-tested pipelines. world_camera_pos
// recovers the camera position from the view matrix (for sorting).
void    webgpu_image_set_world_camera( const float proj[16], const float view[16] );
LOGICAL webgpu_image_world_camera_pos( float out[3] );
void    webgpu_image_draw_posed( WGPURenderPassEncoder pass, Image img,
                                 const struct webgpu_pose *pose );

// Implemented in render_ops.cc: draws every posed virtual renderer,
// back-to-front. Called by the surface-pass dispatcher before the HUD.
void webgpu_render_draw_world( WGPURenderPassEncoder pass );
// HUD panel surfaces in draw order (bottom of the stack first); render_ops.cc.
extern "C" int webgpu_render_hud_panels( Image *out, int max );
// Attachment state world panels are drawn with (driver_pipelines.cc).
void webgpu_image_world_target( WGPUTextureFormat *color, WGPUTextureFormat *depth,
                                uint32_t *samples, int *linear );
// Implemented in render_ops.cc: runs the redraw callbacks PSI requested
// via Redraw() since the last pass. Called at the start of each surface pass.
void webgpu_render_run_pending_redraws( void );

IMAGE_NAMESPACE_END

// ----------------------------------------------------------------------
// C-linkage hook called from the webgpu_module render path. Declared
// outside the IMAGE_NAMESPACE so the binding can name it without
// namespace gymnastics. Implementation in driver.cc forwards to the
// namespaced webgpu_image_execute_into_pass against the surface-root
// previously set via webgpu_image_set_surface_root().
extern "C" void webgpu_image_dispatch_surface_pass( WGPURenderPassEncoder pass );

#endif // SACK_GUI_IMGLIB_WEBGPU_LOCAL_H
