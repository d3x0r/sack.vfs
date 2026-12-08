// sack-gui imglib-webgpu — driver global state + lazy initialization.
//
// Lazy first-use init resolves:
//   1. The CPU sack.image / sack.image++ interface (always available
//      once the imglib has registered, but order vs. our PRIORITY_PRELOAD
//      is not guaranteed — hence lazy).
//   2. The WebGPU device/queue from the JS binding (only available after
//      JS has called sack.gpu.requestAdapter().requestDevice()).
//
// Pipelines, samplers, palette buffer are created on first need.

#define IMAGE_LIBRARY_SOURCE_MAIN
#include "local.h"
#include "../webgpu/webgpu_module.h"   // webgpu_get_instance, future accessors

IMAGE_NAMESPACE

// Module global. Static-zero initialized, so cpu_image_interface starts NULL
// and we treat that as "not yet resolved."
//struct webgpu_image_driver_state webgpu_image_driver;

// External accessors we expect the webgpu_module to expose. Declared here
// so we can use them; the implementation slot in webgpu_module.cc returns
// the most-recently-created GPUDevice's WGPUDevice handle (and its queue).
//
// If those accessors aren't wired up yet at link time, this TU still
// builds — the symbols are weak references via the explicit checks below.
extern "C" WGPUDevice webgpu_get_active_device( void );
extern "C" WGPUQueue  webgpu_get_active_queue( void );

PIMAGE_INTERFACE webgpu_image_get_cpu( void )
{
	if( !l.cpu_image_interface )
	{
		// Try C++ name first (we're in a C++ TU); fall back to the C name.
		l.cpu_image_interface = (PIMAGE_INTERFACE)GetInterface( "sack.image++" );
		if( !l.cpu_image_interface )
			l.cpu_image_interface = (PIMAGE_INTERFACE)GetInterface( "sack.image" );
	}
	return l.cpu_image_interface;
}

static PIMAGE_3D_INTERFACE webgpu_image_get_cpu_3d( void )
{
	if( !l.cpu_image_3d_interface )
	{
		l.cpu_image_3d_interface = (PIMAGE_3D_INTERFACE)GetInterface( "sack.image.3d++" );
		if( !l.cpu_image_3d_interface )
			l.cpu_image_3d_interface = (PIMAGE_3D_INTERFACE)GetInterface( "sack.image.3d" );
		if( !l.cpu_image_3d_interface )
			l.cpu_image_3d_interface = (PIMAGE_3D_INTERFACE)GetInterface( "image.3d" );
	}
	return l.cpu_image_3d_interface;
}

LOGICAL webgpu_image_ensure_init( void )
{
	if( !l.flags_initialized_ )
	{
		webgpu_image_get_cpu();
		webgpu_image_get_cpu_3d();
		// scale mirrors puregl2 driver's profile-driven scale (defaults 0.1).
		l.scale = (RCOORD)SACK_GetProfileInt( GetProgramName(), "SACK/Image Library/Scale", 10 );
		if( l.scale == 0.0 )
			l.scale = 1.0;
		else
			l.scale = 1.0f / l.scale;
		l.flags_initialized_ = 1;
	}

	// Device acquisition is independent and can become available later.
	if( !l.device_ )
	{
		l.device_ = webgpu_get_active_device();
		l.queue_  = webgpu_get_active_queue();
	}

	return ( l.cpu_image_interface != NULL ) && ( l.device_ != NULL );
}

// Pipeline lazy creation lives in driver_pipelines.cc — implementations
// of webgpu_image_get_pipe_solid/textured/multi/normal and the setter
// API (light direction, palette entries, normal-map binding, etc.).

// ----------------------------------------------------------------------
// Per-image state allocator.
// ----------------------------------------------------------------------

// ----------------------------------------------------------------------
// Per-image state — side-table.
//
// Keyed by Image* (cast to uintptr_t). BT_OPT_NODUPLICATES with the
// default key compare (unsigned integer) is exactly what we want.
// Tree is process-global; entries are removed by webgpu_per_image_release,
// which the wgpu_UnmakeImageFileEx override invokes before the CPU side
// frees the ImageFile.
// ----------------------------------------------------------------------

static PTREEROOT g_per_image_tree;

static void ensure_per_image_tree( void )
{
	if( !g_per_image_tree )
		g_per_image_tree = CreateBinaryTree();
}

// The per-image tree is touched from every thread that draws (PSI dialogs
// run their own loops), so it gets a lock. GPU objects, though, are only
// released on the render thread: Dawn isn't thread-safe, and a release on a
// dialog thread raced queue submits on the JS thread (FinishUse crash).
// webgpu_per_image_release unlinks the entry at once -- so a new Image at
// the same address gets a fresh one -- and parks it; the render thread frees
// parked entries at the start of its next pass, when no walk holds them.
static uint32_t g_tree_lock;
static PLIST    g_release_pending;   // struct webgpu_per_image *, guarded by g_tree_lock

struct tree_lock {
	tree_lock()  { while( LockedExchange( &g_tree_lock, 1 ) ) Relinquish(); }
	~tree_lock() { g_tree_lock = 0; }
};

struct webgpu_per_image *webgpu_per_image_get( Image img )
{
	if( !img )
		return NULL;
	tree_lock lock;
	ensure_per_image_tree();
	uintptr_t key = (uintptr_t)img;
	struct webgpu_per_image *pi =
		(struct webgpu_per_image *)FindInBinaryTree( g_per_image_tree, key );
	if( !pi )
	{
		pi = (struct webgpu_per_image *)AllocateEx( sizeof( *pi ) DBG_SRC );
		MemSet( pi, 0, sizeof( *pi ) );
		AddBinaryNode( g_per_image_tree, pi, key );
	}
	return pi;
}

struct webgpu_per_image *webgpu_per_image_find( Image img )
{
	if( !img || !g_per_image_tree )
		return NULL;
	tree_lock lock;
	return (struct webgpu_per_image *)FindInBinaryTree( g_per_image_tree, (uintptr_t)img );
}

void webgpu_per_image_release( Image img )
{
	if( !img || !g_per_image_tree )
		return;
	tree_lock lock;
	uintptr_t key = (uintptr_t)img;
	struct webgpu_per_image *pi =
		(struct webgpu_per_image *)FindInBinaryTree( g_per_image_tree, key );
	if( !pi )
		return;
	RemoveBinaryNode( g_per_image_tree, pi, key );
	AddLink( &g_release_pending, pi );
}

// Render thread only.
void webgpu_per_image_drain_releases( void )
{
	PLIST list;
	{
		tree_lock lock;
		list = g_release_pending;
		g_release_pending = NULL;
	}
	if( !list ) return;
	INDEX idx;
	struct webgpu_per_image *pi;
	LIST_FORALL( list, idx, struct webgpu_per_image *, pi ) {
		// Wait out a drawer still appending under this entry's lock.
		while( LockedExchange( &pi->bundle_lock_, 1 ) ) Relinquish();
		if( pi->bundle_ )      wgpuRenderBundleRelease( pi->bundle_ );
		if( pi->draw_bg_ )     wgpuBindGroupRelease( pi->draw_bg_ );
		if( pi->draw_buffer_ ) wgpuBufferRelease( pi->draw_buffer_ );
		if( pi->diffuse_bg_ )  wgpuBindGroupRelease( pi->diffuse_bg_ );
		if( pi->normal_bg_ )   wgpuBindGroupRelease( pi->normal_bg_ );
		if( pi->src_view_ )    wgpuTextureViewRelease( pi->src_view_ );
		if( pi->src_texture_ ) wgpuTextureRelease( pi->src_texture_ );
		if( pi->ops_ )         webgpu_op_list_release( pi->ops_ );
		Release( pi );
	}
	DeleteList( &list );
}

void webgpu_image_mark_dirty( Image img )
{
	struct webgpu_per_image *pi = webgpu_per_image_get( img );
	if( pi )
		pi->dirty_ = 1;
}

// ----------------------------------------------------------------------
// Column-major 4x4 helpers (m[col*4 + row]) for the Draw uniform.
// ----------------------------------------------------------------------
static void mat4_mul( const float a[16], const float b[16], float out[16] )
{
	float r[16];
	for( int c = 0; c < 4; c++ )
		for( int row = 0; row < 4; row++ )
			r[c*4+row] = a[0*4+row]*b[c*4+0] + a[1*4+row]*b[c*4+1]
			           + a[2*4+row]*b[c*4+2] + a[3*4+row]*b[c*4+3];
	MemCpy( out, r, sizeof( r ) );
}

// base * translate(tx, ty, 0) -- only column 3 changes.
static void mat4_translate_xy( const float base[16], float tx, float ty, float out[16] )
{
	MemCpy( out, base, 16 * sizeof( float ) );
	for( int row = 0; row < 4; row++ )
		out[12+row] = base[0*4+row]*tx + base[1*4+row]*ty + base[12+row];
}

// HUD projection: world (pose space) -> NDC for a W x H surface. The pose
// maps pixel +y down to world -y, so world y spans [-H, 0].
static void hud_projection( float W, float H, float m[16] )
{
	MemSet( m, 0, 16 * sizeof( float ) );
	m[0]  = 2.0f / W;
	m[5]  = 2.0f / H;
	m[10] = 1.0f;
	m[12] = -1.0f;
	m[13] =  1.0f;
	m[15] = 1.0f;
}

// Lazily create an image's Draw uniform + bind group (once per entry).
static WGPUBindGroup ensure_draw_bg( struct webgpu_per_image *pi )
{
	if( pi->draw_bg_ )
		return pi->draw_bg_;
	if( !l.bgl_draw_ )
		webgpu_image_get_pipe_solid();   // build_all creates bgl_draw_
	if( !l.bgl_draw_ )
		return NULL;
	WGPUBufferDescriptor bd = {};
	bd.size  = WEBGPU_DRAW_UNIFORM_SIZE;
	bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
	pi->draw_buffer_ = wgpuDeviceCreateBuffer( l.device_, &bd );
	WGPUBindGroupEntry e = {};
	e.binding = 0;
	e.buffer  = pi->draw_buffer_;
	e.size    = WEBGPU_DRAW_UNIFORM_SIZE;
	WGPUBindGroupDescriptor bgd = {};
	bgd.layout     = l.bgl_draw_;
	bgd.entryCount = 1;
	bgd.entries    = &e;
	pi->draw_bg_      = wgpuDeviceCreateBindGroup( l.device_, &bgd );
	pi->draw_written_ = 0;
	return pi->draw_bg_;
}

// Write mvp + local clip into the image's Draw uniform, skipping the queue
// write when nothing changed (the common case for a static HUD).
static void write_draw_uniform( struct webgpu_per_image *pi, const float mvp[16],
                                float cx0, float cy0, float cx1, float cy1 )
{
	float d[WEBGPU_DRAW_FLOATS];
	MemCpy( d, mvp, 16 * sizeof( float ) );
	d[16] = cx0; d[17] = cy0; d[18] = cx1; d[19] = cy1;
	if( pi->draw_written_ && !MemCmp( d, pi->draw_last_, sizeof( d ) ) )
		return;
	wgpuQueueWriteBuffer( l.queue_, pi->draw_buffer_, 0, d, sizeof( d ) );
	MemCpy( pi->draw_last_, d, sizeof( d ) );
	pi->draw_written_ = 1;
}

// Recursive tree walker. Walks the PSI image tree from `img`. `base` is the
// matrix from root-local pixels to clip space (HUD: ortho * identity pose;
// world: proj * view * pose). abs_x/abs_y accumulate the image's offset in
// root pixels; (clip_*) is the visible rect in root pixels, narrowed by
// every ancestor -- PSI children are clipped to their parents.
//
// For each FINAL_RENDER image:
//   - if dirty, re-record the bundle from the op-list under the per-image lock
//   - write its Draw uniform (mvp = base * T(abs), clip in its own local
//     pixels), then executeBundles
//
// Z-order is "youngest first" by walking pChild → pElder, which matches PSI's
// older-behind-newer convention. (puregl2 does the same.)
//
// `world` selects the depth-tested pipelines. The HUD walk (world == 0)
// skips posed panels entirely; the world pass draws each one as a root.
static void draw_image_recursive( WGPURenderPassEncoder pass, Image img,
                                   const float base[16], int world,
                                   int32_t parent_abs_x, int32_t parent_abs_y,
                                   int32_t clip_x0, int32_t clip_y0,
                                   int32_t clip_x1, int32_t clip_y1 )
{
	if( !img )
		return;
	if( img->flags & ( IF_FLAG_HIDDEN | IF_FLAG_FREE ) )
		return;   // FREE: unmade, waiting on its sub-images to go
	if( !world ) {
		struct webgpu_per_image *wpi = webgpu_per_image_find( img );
		if( wpi && wpi->world_ )
			return;   // a posed panel: drawn by the world pass instead
	}

	int32_t abs_x = parent_abs_x + img->real_x;
	int32_t abs_y = parent_abs_y + img->real_y;

	// Narrow the clip to this image's own rect.
	if( abs_x > clip_x0 ) clip_x0 = abs_x;
	if( abs_y > clip_y0 ) clip_y0 = abs_y;
	if( abs_x + img->real_width  < clip_x1 ) clip_x1 = abs_x + img->real_width;
	if( abs_y + img->real_height < clip_y1 ) clip_y1 = abs_y + img->real_height;
	if( clip_x0 >= clip_x1 || clip_y0 >= clip_y1 )
		return;   // fully clipped -- and so is every descendant

	if( ( img->flags & IF_FLAG_FINAL_RENDER ) && !( img->flags & IF_FLAG_IN_MEMORY ) )
	{
		struct webgpu_per_image *pi = webgpu_per_image_get( img );
		WGPUBindGroup draw_bg = pi ? ensure_draw_bg( pi ) : NULL;
		if( pi && draw_bg )
		{
			// Re-record bundle when dirty, OR when global generation
			// counters (depth format, atlas, palette) have moved since
			// this bundle was recorded — bundles need to be encoded
			// against the *current* attachment state and uniform layout.
			LOGICAL gen_stale = pi->bundle_
				&& ( pi->bundle_depth_generation_ != l.depth_format_generation_
				  || pi->bundle_atlas_generation_ != l.font_atlas_generation_
				  || pi->bundle_world_ != (uint32_t)world
				  || ( world && pi->bundle_world_target_generation_ != l.world_target_generation_ ) );
			if( ( pi->dirty_ || gen_stale ) && pi->ops_ ) {
				while( LockedExchange( &pi->bundle_lock_, 1 ) )
					Relinquish();
				if( pi->bundle_ ) {
					wgpuRenderBundleRelease( pi->bundle_ );
					pi->bundle_ = NULL;
				}
				pi->bundle_ = webgpu_op_list_record( pi->ops_, l.surface_format_, draw_bg, world );
				pi->bundle_world_ = (uint32_t)world;
				pi->bundle_atlas_generation_   = l.font_atlas_generation_;
				pi->bundle_palette_generation_ = l.palette_generation_;
				pi->bundle_depth_generation_   = l.depth_format_generation_;
				pi->bundle_world_target_generation_ = l.world_target_generation_;
				pi->dirty_       = 0;
				pi->needs_reset_ = 1;   // next draw op clears ops_ before append
				pi->bundle_lock_ = 0;
			}
			if( pi->bundle_ ) {
				float mvp[16];
				mat4_translate_xy( base, (float)abs_x, (float)abs_y, mvp );
				write_draw_uniform( pi, mvp,
				    (float)( clip_x0 - abs_x ), (float)( clip_y0 - abs_y ),
				    (float)( clip_x1 - abs_x ), (float)( clip_y1 - abs_y ) );
				wgpuRenderPassEncoderExecuteBundles( pass, 1, &pi->bundle_ );
			}
		}
	}

	// Recurse children — pChild is the youngest. Walking the pElder chain
	// from pChild visits youngest → oldest, which matches the puregl2
	// draw order (oldest sub-images get the youngest's overlay last in
	// the pass already; render bundles don't reorder).
	// At the HUD root, the panels (PSI frames) are drawn in the render
	// layer's z-order instead of tree order -- that list is also what
	// hit-testing walks, and it changes when a frame is clicked to the front.
	Image panels[64];
	int npanels = 0;
	if( !world && !img->pParent )
		npanels = webgpu_render_hud_panels( panels, 64 );
	for( Image c = img->pChild; c; c = c->pElder ) {
		int k;
		for( k = 0; k < npanels && panels[k] != c; k++ ) ;
		if( k < npanels ) continue;   // drawn below, in stack order
		draw_image_recursive( pass, c, base, world, abs_x, abs_y,
		                      clip_x0, clip_y0, clip_x1, clip_y1 );
	}
	for( int k = 0; k < npanels; k++ )
		if( panels[k]->pParent == img )
			draw_image_recursive( pass, panels[k], base, world, abs_x, abs_y,
			                      clip_x0, clip_y0, clip_x1, clip_y1 );
}

// ----------------------------------------------------------------------
// World pass.
// ----------------------------------------------------------------------

void webgpu_image_set_world_camera( const float proj[16], const float view[16] )
{
	if( !proj || !view ) {
		l.world_camera_valid_ = 0;
		return;
	}
	MemCpy( l.world_proj_, proj, sizeof( l.world_proj_ ) );
	MemCpy( l.world_view_, view, sizeof( l.world_view_ ) );
	l.world_camera_valid_ = 1;
}

// view = [R | t] (rigid), so the camera sits at -R^T t.
LOGICAL webgpu_image_world_camera_pos( float out[3] )
{
	if( !l.world_camera_valid_ )
		return FALSE;
	const float *m = l.world_view_;
	for( int i = 0; i < 3; i++ )
		out[i] = -( m[i*4+0] * m[12] + m[i*4+1] * m[13] + m[i*4+2] * m[14] );
	return TRUE;
}

void webgpu_image_draw_posed( WGPURenderPassEncoder pass, Image img,
                              const struct webgpu_pose *pose )
{
	if( !pass || !img || !pose || !l.world_camera_valid_ )
		return;
	float pv[16], pm[16], base[16];
	mat4_mul( l.world_proj_, l.world_view_, pv );
	pose_to_mat4( pose, pm );
	mat4_mul( pv, pm, base );
	// The panel's own top-left is its origin: neutralise its position in
	// the surface tree (real_x/real_y are its HUD placement) and clip to
	// its own extent.
	draw_image_recursive( pass, img, base, 1, -img->real_x, -img->real_y,
	                      0, 0, img->real_width, img->real_height );
}

void webgpu_image_execute_into_pass( WGPURenderPassEncoder pass, Image root )
{
	if( !pass || !root )
		return;
	if( !webgpu_image_ensure_init() )
		return;
	if( !l.surface_w_ || !l.surface_h_ )
		return;   // can't project without surface dimensions

	webgpu_per_image_drain_releases();
	// PSI repaints it asked for (Redraw) run now, so what they draw is
	// recorded before the walk below and shows this frame.
	webgpu_render_run_pending_redraws();

	// The HUD is the zero pose: no rotation, no offset, one world unit per
	// pixel. base = ortho * pose. A posed (world-space) window will reuse
	// this walker with base = proj * view * pose_to_mat4( its pose ).
	struct webgpu_pose hud_pose = { { 0, 0, 0 }, { 0, 0, 0 }, 1.0f };
	float proj[16], pose[16], base[16];
	hud_projection( (float)l.surface_w_, (float)l.surface_h_, proj );
	pose_to_mat4( &hud_pose, pose );
	mat4_mul( proj, pose, base );

	// Clipping is in the shader now, so the viewport/scissor just cover the
	// whole surface -- reset them in case the host (three.js) left a
	// smaller one set on this pass.
	wgpuRenderPassEncoderSetViewport( pass, 0.0f, 0.0f,
	    (float)l.surface_w_, (float)l.surface_h_, 0.0f, 1.0f );
	wgpuRenderPassEncoderSetScissorRect( pass, 0, 0, l.surface_w_, l.surface_h_ );

	// Posed panels first -- they sit in the 3D scene, depth-tested against
	// it -- then the HUD over everything. Skipped when three's offscreen
	// scene pass already took them this frame (webgpu_image_world_pass).
	if( !l.world_drawn_this_frame_ ) {
		// three renders direct this frame: the canvas pass IS the scene pass.
		// If the world target was an offscreen one, fall back to the canvas.
		if( l.world_color_format_ != WGPUTextureFormat_Undefined ) {
			l.world_color_format_ = WGPUTextureFormat_Undefined;
			l.world_target_generation_++;
		}
		webgpu_render_draw_world( pass );
	}
	l.world_drawn_this_frame_ = 0;   // the canvas pass ends the frame

	// Subtract the root's own real_x/real_y so the root always lands at
	// (0,0) of the surface. On Win32 sack updates the display image's
	// real_x/real_y to track the window's screen position; without this
	// the rendered content would translate every time the window is dragged.
	draw_image_recursive( pass, root, base, 0, -root->real_x, -root->real_y,
	                      0, 0, (int32_t)l.surface_w_, (int32_t)l.surface_h_ );
}

// World panels into a pass that is NOT the canvas: three's scene pass when it
// renders offscreen. The binding offers every non-canvas pass that has a
// depth attachment; we take the first canvas-sized one per frame (shadow
// maps etc. are other sizes or color-less). Its formats / sample count
// become the world target; a change rebuilds the world pipelines and
// re-records world bundles.
void webgpu_image_world_pass( WGPURenderPassEncoder pass, WGPUTextureFormat color,
                              uint32_t samples, WGPUTextureFormat depth,
                              uint32_t w, uint32_t h )
{
	if( !pass || l.world_drawn_this_frame_ )
		return;
	if( !webgpu_image_ensure_init() || !l.world_camera_valid_ )
		return;
	if( !l.surface_w_ || w != l.surface_w_ || h != l.surface_h_ )
		return;
	uint32_t linear = ( color == WGPUTextureFormat_RGBA16Float
	                 || color == WGPUTextureFormat_RGBA32Float
	                 || color == WGPUTextureFormat_RG11B10Ufloat ) ? 1 : 0;
	if( color   != l.world_color_format_ || depth != l.world_depth_format_
	 || samples != l.world_samples_      || linear != l.world_linear_ ) {
		l.world_color_format_ = color;
		l.world_depth_format_ = depth;
		l.world_samples_      = samples;
		l.world_linear_       = linear;
		l.world_target_generation_++;
		lprintf( "imglib-webgpu: world target -> color %d depth %d x%u (%ux%u)",
		         (int)color, (int)depth, samples, w, h );
	}
	webgpu_per_image_drain_releases();
	webgpu_render_run_pending_redraws();
	wgpuRenderPassEncoderSetViewport( pass, 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f );
	wgpuRenderPassEncoderSetScissorRect( pass, 0, 0, w, h );
	webgpu_render_draw_world( pass );
	l.world_drawn_this_frame_ = 1;
}

// Surface-root tracking. The binding's render-path hook
// (GPURenderPassEncoder.end on a surface-targeting pass) calls our
// extern "C" dispatcher; the dispatcher walks whichever root has been
// designated by sack-side code that connects an Image to a canvas.
static Image g_surface_root = NULL;

void webgpu_image_set_surface_root( void *root )
{
	g_surface_root = (Image)root;
}

// Read-only accessor for code outside this TU (render_ops.cc) that needs
// to know what the surface root is.
Image webgpu_image_get_surface_root( void )
{
	return g_surface_root;
}

IMAGE_NAMESPACE_END

// C-linkage shim. Lives outside IMAGE_NAMESPACE so the symbol name is
// `webgpu_image_dispatch_surface_pass` flat — easy for the binding to
// resolve. NULL root means no Image has been bound to a canvas yet;
// silently no-op.
//
// IMAGE_NAMESPACE expands to `namespace sack { namespace image {`, so
// our internals live in sack::image and we pull them in here.
extern "C" void webgpu_image_dispatch_surface_pass( WGPURenderPassEncoder pass )
{
	if( !pass )
		return;
	sack::image::Image root = sack::image::g_surface_root;
	if( !root )
		return;
	sack::image::webgpu_image_execute_into_pass( pass, root );
}

extern "C" void webgpu_image_dispatch_world_pass( WGPURenderPassEncoder pass,
                                                  WGPUTextureFormat color, uint32_t samples,
                                                  WGPUTextureFormat depth,
                                                  uint32_t w, uint32_t h )
{
	if( !sack::image::g_surface_root )
		return;   // no PSI surface bound: nothing of ours in the scene
	sack::image::webgpu_image_world_pass( pass, color, samples, depth, w, h );
}
