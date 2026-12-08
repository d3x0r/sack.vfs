// sack-gui imglib-webgpu — real pipeline / bind-group / buffer construction.
//
// All lazy: created on first call to webgpu_image_get_pipe_*, returns NULL
// until a WGPUDevice is available. Once built, the objects live for the
// driver's lifetime. Pipelines aren't cached by format — surface format is
// a platform constant (BGRA on Windows, RGBA elsewhere) per discussion.
//
// The WGSL source for all four pipelines lives in shaders.wgsl and is
// embedded here as a raw string literal so we don't need build-time tooling.

#include "local.h"

// PSI's GetBaseColor — populates palette slots 1..14 from the running
// PSI theme. Slot 0 stays reserved as transparent. Mapping mirrors
// ControlColorTypes from sack/include/controls.h:
//
//   palette[1]  HIGHLIGHT                (PSI 0)
//   palette[2]  NORMAL                   (PSI 1)
//   palette[3]  SHADE                    (PSI 2)
//   palette[4]  SHADOW                   (PSI 3)
//   palette[5]  TEXTCOLOR                (PSI 4)
//   palette[6]  CAPTION                  (PSI 5)
//   palette[7]  CAPTIONTEXTCOLOR         (PSI 6)
//   palette[8]  INACTIVECAPTION          (PSI 7)
//   palette[9]  INACTIVECAPTIONTEXTCOLOR (PSI 8)
//   palette[10] SELECT_BACK              (PSI 9)
//   palette[11] SELECT_TEXT              (PSI 10)
//   palette[12] EDIT_BACKGROUND          (PSI 11)
//   palette[13] EDIT_TEXT                (PSI 12)
//   palette[14] SCROLLBAR_BACK           (PSI 13)
//   palette[15] unused (magenta sentinel)
//
// CDATA encoding for "use palette slot N":  alpha == 0, low 4 bits == N.
// So `0x00000002` from JS = palette[2] = NORMAL background. Convenient
// for theme swap — SetBaseColor + a single re-upload of the palette
// buffer re-skins everything that uses these CDATAs, no bundle re-record.
#include <controls.h>

IMAGE_NAMESPACE

// ----------------------------------------------------------------------
// WGSL source — kept in sync with shaders.wgsl. Edit there first, then
// paste here. (TODO: build-time generator that turns shaders.wgsl into
// an .inc file so the two can't drift.)
// ----------------------------------------------------------------------

static const char *const kImglibWGSL = R"WGSL(
struct Palette {
    colors : array<vec4<f32>, 16>,
};
@group(0) @binding(0) var<uniform> palette : Palette;

struct Lighting {
    light_dir     : vec4<f32>,
    light_color   : vec4<f32>,
    ambient_color : vec4<f32>,
};
@group(0) @binding(1) var<uniform> lighting : Lighting;

fn resolve_color(packed : u32) -> vec4<f32> {
    // alpha != 0 → literal RGBA.
    // alpha == 0 → palette index in low 4 bits. Slot 0 is reserved as
    // fully transparent so the convention CDATA(0) = transparent holds
    // (with the premultiplied blend that's a no-op blit, which is what
    // fill(0) / cleared bundle should produce).
    let a : u32 = (packed >> 24u) & 0xFFu;
    if (a == 0u) {
        let idx : u32 = packed & 0x0Fu;
        return palette.colors[idx];
    }
    // CDATA is AARRGGBB (colordef.h, non-_OPENGL_DRIVER build).
    let r = f32((packed >> 16u) & 0xFFu) / 255.0;
    let g = f32((packed >>  8u) & 0xFFu) / 255.0;
    let b = f32((packed       ) & 0xFFu) / 255.0;
    let af = f32(a) / 255.0;
    return vec4<f32>(r, g, b, af);
}

// Per-image draw state, written by the frame walker each frame (only when it
// changes). Vertices are in image-local pixels; mvp takes them to clip space
// (HUD: ortho * offset; world: proj * view * pose * offset). clip is the
// visible rect in the same local pixels -- the image intersected with every
// ancestor -- replacing the viewport, which can't clip a posed quad.
struct Draw {
    mvp  : mat4x4<f32>,
    clip : vec4<f32>,   // x0, y0, x1, y1 (local pixels, x1/y1 exclusive)
};
@group(1) @binding(0) var<uniform> draw : Draw;

fn to_clip(pos : vec2<f32>) -> vec4<f32> {
    return draw.mvp * vec4<f32>(pos, 0.0, 1.0);
}
// World panels drawn into a float (linear working space) target -- three's
// offscreen scene buffer -- must emit linear color: three's output pass
// applies the sRGB transfer, which would otherwise brighten them twice.
// Set per pipeline; every fragment entry uses it (Dawn rejects a pipeline
// constant its entry point doesn't reference).
override LINEAR_OUT : bool = false;
fn out_rgb(c : vec3<f32>) -> vec3<f32> {
    if (!LINEAR_OUT) { return c; }
    let lo = c / 12.92;
    let hi = pow((c + vec3<f32>(0.055)) / 1.055, vec3<f32>(2.4));
    return select(hi, lo, c <= vec3<f32>(0.04045));
}
fn clip_test(local : vec2<f32>) {
    if (local.x < draw.clip.x || local.y < draw.clip.y ||
        local.x >= draw.clip.z || local.y >= draw.clip.w) {
        discard;
    }
}

struct VsSolidIn  { @location(0) pos : vec2<f32>, @location(1) color : u32, };
struct VsSolidOut { @builtin(position) clip_pos : vec4<f32>, @location(0) color : vec4<f32>, @location(7) local : vec2<f32>, };
@vertex fn vs_solid(in : VsSolidIn) -> VsSolidOut {
    var o : VsSolidOut;
    o.clip_pos = to_clip(in.pos);
    o.local    = in.pos;
    o.color    = resolve_color(in.color);
    return o;
}
@fragment fn fs_solid(in : VsSolidOut) -> @location(0) vec4<f32> {
    clip_test(in.local);
    // Premultiplied output to match the pipeline's blend state.
    return vec4<f32>(out_rgb(in.color.rgb) * in.color.a, in.color.a);
}

@group(2) @binding(0) var samp : sampler;
@group(2) @binding(1) var tex  : texture_2d<f32>;

struct VsTexIn  { @location(0) pos : vec2<f32>, @location(1) uv : vec2<f32>, @location(2) tint : u32, };
struct VsTexOut { @builtin(position) clip_pos : vec4<f32>, @location(0) uv : vec2<f32>, @location(1) tint : vec4<f32>, @location(7) local : vec2<f32>, };
@vertex fn vs_textured(in : VsTexIn) -> VsTexOut {
    var o : VsTexOut;
    o.clip_pos = to_clip(in.pos);
    o.local = in.pos;
    o.uv = in.uv; o.tint = resolve_color(in.tint);
    return o;
}
@fragment fn fs_textured(in : VsTexOut) -> @location(0) vec4<f32> {
    clip_test(in.local);
    let c = textureSample(tex, samp, in.uv / vec2<f32>(textureDimensions(tex))) * in.tint;
    // Premultiplied output to match the pipeline's blend state.
    return vec4<f32>(out_rgb(c.rgb) * c.a, c.a);
}

struct VsMultiIn  { @location(0) pos : vec2<f32>, @location(1) uv : vec2<f32>, @location(2) shadeR : u32, @location(3) shadeG : u32, @location(4) shadeB : u32, };
struct VsMultiOut { @builtin(position) clip_pos : vec4<f32>, @location(0) uv : vec2<f32>, @location(1) shadeR : vec4<f32>, @location(2) shadeG : vec4<f32>, @location(3) shadeB : vec4<f32>, @location(7) local : vec2<f32>, };
@vertex fn vs_multi(in : VsMultiIn) -> VsMultiOut {
    var o : VsMultiOut;
    o.clip_pos = to_clip(in.pos);
    o.local = in.pos;
    o.uv = in.uv;
    o.shadeR = resolve_color(in.shadeR);
    o.shadeG = resolve_color(in.shadeG);
    o.shadeB = resolve_color(in.shadeB);
    return o;
}
@fragment fn fs_multi(in : VsMultiOut) -> @location(0) vec4<f32> {
    clip_test(in.local);
    let t = textureSample(tex, samp, in.uv / vec2<f32>(textureDimensions(tex)));
    let rgb = t.r * in.shadeR.rgb + t.g * in.shadeG.rgb + t.b * in.shadeB.rgb;
    return vec4<f32>(out_rgb(rgb) * t.a, t.a);
}

@group(2) @binding(2) var tex_normal : texture_2d<f32>;
struct VsNormalOut { @builtin(position) clip_pos : vec4<f32>, @location(0) uv : vec2<f32>, @location(1) tint : vec4<f32>, @location(7) local : vec2<f32>, };
@vertex fn vs_normal(in : VsTexIn) -> VsNormalOut {
    var o : VsNormalOut;
    o.clip_pos = to_clip(in.pos);
    o.local = in.pos;
    o.uv = in.uv; o.tint = resolve_color(in.tint);
    return o;
}
@fragment fn fs_normal(in : VsNormalOut) -> @location(0) vec4<f32> {
    clip_test(in.local);
    let uv      = in.uv / vec2<f32>(textureDimensions(tex));   // uv arrives in texels
    let diffuse = textureSample(tex,        samp, uv);
    let n_raw   = textureSample(tex_normal, samp, uv).rgb;
    let normal  = normalize(n_raw * 2.0 - vec3<f32>(1.0));
    let l_dir   = normalize(lighting.light_dir.xyz);
    let lambert = max(dot(normal, l_dir), 0.0);
    let ambient = lighting.ambient_color.rgb * lighting.ambient_color.a;
    let direct  = lighting.light_color.rgb * lambert;
    let lit     = vec4<f32>(diffuse.rgb * (ambient + direct), diffuse.a) * in.tint;
    return vec4<f32>(out_rgb(lit.rgb) * lit.a, lit.a);
}
)WGSL";

// ----------------------------------------------------------------------
// Platform default surface format. Both formats are Vulkan-supported;
// pick whichever matches the swapchain Dawn will hand us.
// ----------------------------------------------------------------------

static WGPUTextureFormat default_surface_format( void )
{
#if defined( _WIN32 )
	return WGPUTextureFormat_BGRA8Unorm;
#else
	return WGPUTextureFormat_RGBA8Unorm;
#endif
}

// ----------------------------------------------------------------------
// One-time pipeline construction.
// ----------------------------------------------------------------------

static int g_pipelines_built = 0;
static int g_resources_built = 0;   // shader module, layouts, samplers, buffers
static WGPUShaderModule g_shader_module = NULL;
static WGPUPipelineLayout g_pipeline_layout_simple = NULL;  // bgl_globals_ + bgl_texture_
static WGPUPipelineLayout g_pipeline_layout_normal = NULL;  // bgl_globals_ + bgl_texture_normal_
static WGPUPipelineLayout g_pipeline_layout_solid  = NULL;  // bgl_globals_ only

// Depth-stencil format the pipelines were last built for. If the caller
// changes surface_depth_format_ later (e.g. wiring up three.js's HUD),
// build_all() will detect the mismatch and rebuild the pipeline objects
// so setPipeline inside the bundle encoder doesn't fail validation.
static WGPUTextureFormat g_pipelines_depth_format = WGPUTextureFormat_Undefined;

// What the world-panel pipelines were last built for (ensure_world_pipelines).
static uint32_t          g_world_built_gen   = (uint32_t)-1;
static WGPUTextureFormat g_world_built_depth = WGPUTextureFormat_Undefined;

// Populated by make_depth_stencil_state when surface has depth. Index 0 is
// the HUD: read-only + always-compare -- "we don't touch depth but declare
// the attachment so we're pass-compatible." Index 1 is a world panel:
// still read-only, but depth-TESTED against the 3D scene so geometry in
// front of a panel hides it. No depth writes in either: world panels are
// drawn last in the pass, sorted back-to-front, so nothing later needs
// their depth, and painter's order within a panel stays exact (no
// z-fighting between a window's background and its controls).
static WGPUDepthStencilState g_dss[2];

// Returns the depth state when a depth attachment exists, NULL otherwise.
// The pipeline descriptor's `depthStencil` field is nullable; leaving it
// NULL means "no depth-stencil state" which is what pure-2D wants.
static WGPUDepthStencilState *make_depth_stencil_state( int world, WGPUTextureFormat depth_fmt )
{
	if( depth_fmt == WGPUTextureFormat_Undefined )
		return NULL;
	WGPUDepthStencilState *d = &g_dss[ world ? 1 : 0 ];
	MemSet( d, 0, sizeof( *d ) );
	d->format              = depth_fmt;
	d->depthWriteEnabled   = WGPUOptionalBool_False;        // read-only
	// three.js' WebGPU backend uses a standard (not reversed) [0,1] depth
	// range by default; LessEqual passes a panel lying exactly on a surface.
	// Diagnostic switch: 0 makes world panels skip the depth test (draw over
	// the scene) -- isolates "depth rejects it" from "never rasterised".
	static int world_depth_test = -1;
	if( world_depth_test < 0 )
		world_depth_test = (int)SACK_GetProfileInt( GetProgramName(), "SACK/Image Library/WebGPU/World depth test", 1 );
	d->depthCompare        = ( world && world_depth_test ) ? WGPUCompareFunction_LessEqual
	                                                       : WGPUCompareFunction_Always;
	d->stencilReadMask     = 0xFFFFFFFF;
	d->stencilWriteMask    = 0xFFFFFFFF;
	d->stencilFront.compare     = WGPUCompareFunction_Always;
	d->stencilFront.failOp      = WGPUStencilOperation_Keep;
	d->stencilFront.depthFailOp = WGPUStencilOperation_Keep;
	d->stencilFront.passOp      = WGPUStencilOperation_Keep;
	d->stencilBack              = d->stencilFront;
	return d;
}

static WGPUSampler make_sampler( WGPUFilterMode filter )
{
	WGPUSamplerDescriptor sd = {};
	sd.addressModeU = WGPUAddressMode_ClampToEdge;
	sd.addressModeV = WGPUAddressMode_ClampToEdge;
	sd.addressModeW = WGPUAddressMode_ClampToEdge;
	sd.magFilter    = filter;
	sd.minFilter    = filter;
	sd.mipmapFilter = WGPUMipmapFilterMode_Nearest;
	sd.maxAnisotropy = 1;
	return wgpuDeviceCreateSampler( l.device_, &sd );
}

static WGPUBindGroupLayout make_bgl_globals( void )
{
	WGPUBindGroupLayoutEntry entries[2] = {};
	entries[0].binding    = 0;
	entries[0].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
	entries[0].buffer.type = WGPUBufferBindingType_Uniform;
	entries[1].binding    = 1;
	entries[1].visibility = WGPUShaderStage_Fragment;
	entries[1].buffer.type = WGPUBufferBindingType_Uniform;
	WGPUBindGroupLayoutDescriptor d = {};
	d.entryCount = 2;
	d.entries    = entries;
	return wgpuDeviceCreateBindGroupLayout( l.device_, &d );
}

static WGPUBindGroupLayout make_bgl_texture( bool with_normal )
{
	WGPUBindGroupLayoutEntry entries[3] = {};
	entries[0].binding         = 0;
	entries[0].visibility      = WGPUShaderStage_Fragment;
	entries[0].sampler.type    = WGPUSamplerBindingType_Filtering;
	entries[1].binding         = 1;
	entries[1].visibility      = WGPUShaderStage_Fragment;
	entries[1].texture.sampleType    = WGPUTextureSampleType_Float;
	entries[1].texture.viewDimension = WGPUTextureViewDimension_2D;
	entries[2].binding         = 2;
	entries[2].visibility      = WGPUShaderStage_Fragment;
	entries[2].texture.sampleType    = WGPUTextureSampleType_Float;
	entries[2].texture.viewDimension = WGPUTextureViewDimension_2D;
	WGPUBindGroupLayoutDescriptor d = {};
	d.entryCount = with_normal ? 3 : 2;
	d.entries    = entries;
	return wgpuDeviceCreateBindGroupLayout( l.device_, &d );
}

static WGPUBuffer make_uniform_buffer( size_t bytes, const void *initial )
{
	WGPUBufferDescriptor bd = {};
	bd.size  = bytes;
	bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
	WGPUBuffer buf = wgpuDeviceCreateBuffer( l.device_, &bd );
	if( initial )
		wgpuQueueWriteBuffer( l.queue_, buf, 0, initial, bytes );
	return buf;
}

// Premultiplied-alpha color target. Shaders are expected to output
// (r*a, g*a, b*a, a). Final = src + dst*(1-src.a). This matches
// canvas alphaMode='premultiplied' which is what enables see-through
// composition against the desktop on layered windows.
static WGPUColorTargetState color_target( WGPUTextureFormat fmt, WGPUBlendState *blend_storage )
{
	blend_storage->color.operation = WGPUBlendOperation_Add;
	blend_storage->color.srcFactor = WGPUBlendFactor_One;             // src already premultiplied
	blend_storage->color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
	blend_storage->alpha.operation = WGPUBlendOperation_Add;
	blend_storage->alpha.srcFactor = WGPUBlendFactor_One;
	blend_storage->alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
	WGPUColorTargetState cts = {};
	cts.format    = fmt;
	cts.blend     = blend_storage;
	cts.writeMask = WGPUColorWriteMask_All;
	return cts;
}

// What a pipeline is built for: color target, depth (Undefined = none),
// sample count, and whether the shaders emit linear color (LINEAR_OUT).
struct pipe_target {
	WGPUTextureFormat color;
	WGPUTextureFormat depth;
	uint32_t          samples;
	int               world;
	int               linear;
};

// Fill the parts every pipeline shares from the target.
static void apply_target( WGPURenderPipelineDescriptor *pd, WGPUFragmentState *fs,
                          WGPUConstantEntry *ce, const struct pipe_target *t )
{
	ce->key   = WGPUStringView{ "LINEAR_OUT", WGPU_STRLEN };
	ce->value = t->linear ? 1.0 : 0.0;
	fs->constantCount = 1;
	fs->constants     = ce;
	pd->depthStencil      = make_depth_stencil_state( t->world, t->depth );
	pd->multisample.count = t->samples ? t->samples : 1;
}

static WGPURenderPipeline make_pipeline_solid( const struct pipe_target *t )
{
	WGPUTextureFormat fmt = t->color;
	WGPUVertexAttribute attrs[2] = {};
	attrs[0].format         = WGPUVertexFormat_Float32x2;
	attrs[0].offset         = 0;
	attrs[0].shaderLocation = 0;
	attrs[1].format         = WGPUVertexFormat_Uint32;
	attrs[1].offset         = 8;
	attrs[1].shaderLocation = 1;
	WGPUVertexBufferLayout vbl = {};
	vbl.arrayStride    = 12;
	vbl.stepMode       = WGPUVertexStepMode_Vertex;
	vbl.attributeCount = 2;
	vbl.attributes     = attrs;

	WGPUBlendState blend = {};
	WGPUColorTargetState ct = color_target( fmt, &blend );

	WGPUFragmentState fs = {};
	fs.module      = g_shader_module;
	fs.entryPoint  = WGPUStringView{ "fs_solid", WGPU_STRLEN };
	fs.targetCount = 1;
	fs.targets     = &ct;

	WGPURenderPipelineDescriptor pd = {};
	pd.layout              = g_pipeline_layout_solid;
	pd.vertex.module       = g_shader_module;
	pd.vertex.entryPoint   = WGPUStringView{ "vs_solid", WGPU_STRLEN };
	pd.vertex.bufferCount  = 1;
	pd.vertex.buffers      = &vbl;
	pd.primitive.topology  = WGPUPrimitiveTopology_TriangleList;
	pd.multisample.mask    = 0xFFFFFFFF;
	WGPUConstantEntry ce = {};
	apply_target( &pd, &fs, &ce, t );
	pd.fragment            = &fs;
	return wgpuDeviceCreateRenderPipeline( l.device_, &pd );
}

static WGPURenderPipeline make_pipeline_textured( const struct pipe_target *t,
                                                   const char *vs_entry, const char *fs_entry,
                                                   WGPUPipelineLayout layout )
{
	WGPUTextureFormat fmt = t->color;
	WGPUVertexAttribute attrs[3] = {};
	attrs[0].format         = WGPUVertexFormat_Float32x2;
	attrs[0].offset         = 0;
	attrs[0].shaderLocation = 0;
	attrs[1].format         = WGPUVertexFormat_Float32x2;
	attrs[1].offset         = 8;
	attrs[1].shaderLocation = 1;
	attrs[2].format         = WGPUVertexFormat_Uint32;
	attrs[2].offset         = 16;
	attrs[2].shaderLocation = 2;
	WGPUVertexBufferLayout vbl = {};
	vbl.arrayStride    = 20;
	vbl.stepMode       = WGPUVertexStepMode_Vertex;
	vbl.attributeCount = 3;
	vbl.attributes     = attrs;

	WGPUBlendState blend = {};
	WGPUColorTargetState ct = color_target( fmt, &blend );

	WGPUFragmentState fs = {};
	fs.module      = g_shader_module;
	fs.entryPoint  = WGPUStringView{ fs_entry, WGPU_STRLEN };
	fs.targetCount = 1;
	fs.targets     = &ct;

	WGPURenderPipelineDescriptor pd = {};
	pd.layout              = layout;
	pd.vertex.module       = g_shader_module;
	pd.vertex.entryPoint   = WGPUStringView{ vs_entry, WGPU_STRLEN };
	pd.vertex.bufferCount  = 1;
	pd.vertex.buffers      = &vbl;
	pd.primitive.topology  = WGPUPrimitiveTopology_TriangleList;
	pd.multisample.mask    = 0xFFFFFFFF;
	WGPUConstantEntry ce = {};
	apply_target( &pd, &fs, &ce, t );
	pd.fragment            = &fs;
	return wgpuDeviceCreateRenderPipeline( l.device_, &pd );
}

static WGPURenderPipeline make_pipeline_multi( const struct pipe_target *t )
{
	WGPUTextureFormat fmt = t->color;
	WGPUVertexAttribute attrs[5] = {};
	attrs[0].format = WGPUVertexFormat_Float32x2; attrs[0].offset = 0;  attrs[0].shaderLocation = 0;
	attrs[1].format = WGPUVertexFormat_Float32x2; attrs[1].offset = 8;  attrs[1].shaderLocation = 1;
	attrs[2].format = WGPUVertexFormat_Uint32;    attrs[2].offset = 16; attrs[2].shaderLocation = 2;
	attrs[3].format = WGPUVertexFormat_Uint32;    attrs[3].offset = 20; attrs[3].shaderLocation = 3;
	attrs[4].format = WGPUVertexFormat_Uint32;    attrs[4].offset = 24; attrs[4].shaderLocation = 4;
	WGPUVertexBufferLayout vbl = {};
	vbl.arrayStride    = 28;
	vbl.stepMode       = WGPUVertexStepMode_Vertex;
	vbl.attributeCount = 5;
	vbl.attributes     = attrs;

	WGPUBlendState blend = {};
	WGPUColorTargetState ct = color_target( fmt, &blend );

	WGPUFragmentState fs = {};
	fs.module      = g_shader_module;
	fs.entryPoint  = WGPUStringView{ "fs_multi", WGPU_STRLEN };
	fs.targetCount = 1;
	fs.targets     = &ct;

	WGPURenderPipelineDescriptor pd = {};
	pd.layout              = g_pipeline_layout_simple;
	pd.vertex.module       = g_shader_module;
	pd.vertex.entryPoint   = WGPUStringView{ "vs_multi", WGPU_STRLEN };
	pd.vertex.bufferCount  = 1;
	pd.vertex.buffers      = &vbl;
	pd.primitive.topology  = WGPUPrimitiveTopology_TriangleList;
	pd.multisample.mask    = 0xFFFFFFFF;
	WGPUConstantEntry ce = {};
	apply_target( &pd, &fs, &ce, t );
	pd.fragment            = &fs;
	return wgpuDeviceCreateRenderPipeline( l.device_, &pd );
}

// Release everything build_all created. Used both at full shutdown and
// when the surface depth format changes (which requires rebuilding the
// pipeline objects against the new attachment state).
static void release_pipelines( void )
{
	if( l.pipe_solid_    ) { wgpuRenderPipelineRelease( l.pipe_solid_    ); l.pipe_solid_    = NULL; }
	if( l.pipe_textured_ ) { wgpuRenderPipelineRelease( l.pipe_textured_ ); l.pipe_textured_ = NULL; }
	if( l.pipe_multi_    ) { wgpuRenderPipelineRelease( l.pipe_multi_    ); l.pipe_multi_    = NULL; }
	if( l.pipe_normal_   ) { wgpuRenderPipelineRelease( l.pipe_normal_   ); l.pipe_normal_   = NULL; }
	if( l.pipe_solid_w_    ) { wgpuRenderPipelineRelease( l.pipe_solid_w_    ); l.pipe_solid_w_    = NULL; }
	if( l.pipe_textured_w_ ) { wgpuRenderPipelineRelease( l.pipe_textured_w_ ); l.pipe_textured_w_ = NULL; }
	if( l.pipe_multi_w_    ) { wgpuRenderPipelineRelease( l.pipe_multi_w_    ); l.pipe_multi_w_    = NULL; }
	if( l.pipe_normal_w_   ) { wgpuRenderPipelineRelease( l.pipe_normal_w_   ); l.pipe_normal_w_   = NULL; }
	g_pipelines_built = 0;
	g_world_built_gen = (uint32_t)-1;   // world set rebuilds on next use
}

static void build_all( void )
{
	// Rebuild pipelines if the depth format changed since last build.
	if( g_pipelines_built && g_pipelines_depth_format != l.surface_depth_format_ ) {
		lprintf( "imglib-webgpu: rebuilding pipelines for depth format %d -> %d",
			(int)g_pipelines_depth_format, (int)l.surface_depth_format_ );
		release_pipelines();
	}
	if( g_pipelines_built )
		return;
	if( !l.device_ )
		return;

	// Everything up to "Pipelines." below is depth-format independent and is
	// built ONCE. A depth-format change only rebuilds the pipeline objects;
	// re-running this block leaked the shader module, layouts, samplers and
	// buffers, and reset the palette/lighting buffers to their defaults
	// (losing refreshPSIPalette / set_light_* changes).
	if( !g_resources_built ) {

	// Shader module — one for all four pipelines.
	WGPUShaderSourceWGSL wgsl = {};
	wgsl.chain.sType   = WGPUSType_ShaderSourceWGSL;
	wgsl.code          = WGPUStringView{ kImglibWGSL, WGPU_STRLEN };
	WGPUShaderModuleDescriptor smd = {};
	smd.nextInChain    = &wgsl.chain;
	g_shader_module    = wgpuDeviceCreateShaderModule( l.device_, &smd );

	// Samplers.
	l.sampler_linear_  = make_sampler( WGPUFilterMode_Linear );
	l.sampler_nearest_ = make_sampler( WGPUFilterMode_Nearest );

	// Bind-group layouts.
	l.bgl_globals_         = make_bgl_globals();
	l.bgl_texture_         = make_bgl_texture( false );
	l.bgl_texture_normal_  = make_bgl_texture( true );
	{
		// group(1): per-image Draw uniform (mvp + clip), vertex + fragment.
		WGPUBindGroupLayoutEntry e = {};
		e.binding     = 0;
		e.visibility  = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
		e.buffer.type = WGPUBufferBindingType_Uniform;
		e.buffer.minBindingSize = WEBGPU_DRAW_UNIFORM_SIZE;
		WGPUBindGroupLayoutDescriptor d = {};
		d.entryCount = 1;
		d.entries    = &e;
		l.bgl_draw_ = wgpuDeviceCreateBindGroupLayout( l.device_, &d );
	}

	// Pipeline layouts: group(0) globals, group(1) per-image draw,
	// group(2) textures (absent for solid).
	{
		WGPUBindGroupLayout bgls[2] = { l.bgl_globals_, l.bgl_draw_ };
		WGPUPipelineLayoutDescriptor pld = {};
		pld.bindGroupLayoutCount = 2;
		pld.bindGroupLayouts     = bgls;
		g_pipeline_layout_solid  = wgpuDeviceCreatePipelineLayout( l.device_, &pld );
	}
	{
		WGPUBindGroupLayout bgls[3] = { l.bgl_globals_, l.bgl_draw_, l.bgl_texture_ };
		WGPUPipelineLayoutDescriptor pld = {};
		pld.bindGroupLayoutCount = 3;
		pld.bindGroupLayouts     = bgls;
		g_pipeline_layout_simple = wgpuDeviceCreatePipelineLayout( l.device_, &pld );
	}
	{
		WGPUBindGroupLayout bgls[3] = { l.bgl_globals_, l.bgl_draw_, l.bgl_texture_normal_ };
		WGPUPipelineLayoutDescriptor pld = {};
		pld.bindGroupLayoutCount = 3;
		pld.bindGroupLayouts     = bgls;
		g_pipeline_layout_normal = wgpuDeviceCreatePipelineLayout( l.device_, &pld );
	}

	// Palette uniform — 16 × vec4<f32> = 256 B.
	// Slot 0: reserved transparent — what resolve_color returns for CDATA(0).
	// Slots 1..14: pulled from PSI's GetBaseColor(0..13). PSI may not have
	//   initialised its base colours yet (priority preload ordering with
	//   our driver build); any slot returning alpha=0 falls back to white.
	// Slot 15: magenta sentinel so an out-of-range palette index is obvious.
	float palette[16][4] = { { 0.0f, 0.0f, 0.0f, 0.0f } };  // slot 0
	for( int i = 0; i < 14; i++ ) {
		CDATA c = sack::PSI::GetBaseColor( (INDEX)i );
		float r = (float)( ( c >> 16 ) & 0xFF ) / 255.0f;   // CDATA = AARRGGBB
		float g = (float)( ( c >>  8 ) & 0xFF ) / 255.0f;
		float b = (float)( ( c       ) & 0xFF ) / 255.0f;
		float a = (float)( ( c >> 24 ) & 0xFF ) / 255.0f;
		if( a == 0.0f ) {
			// PSI hasn't set this slot (or returned a transparent value).
			// Use opaque white so the colour shows up obviously rather
			// than vanishing under premultiplied blend.
			r = g = b = a = 1.0f;
		}
		palette[i + 1][0] = r;
		palette[i + 1][1] = g;
		palette[i + 1][2] = b;
		palette[i + 1][3] = a;
	}
	palette[15][0] = 1.0f; palette[15][1] = 0.0f;
	palette[15][2] = 1.0f; palette[15][3] = 1.0f;   // 15 magenta sentinel
	l.palette_buffer_ = make_uniform_buffer( sizeof( palette ), palette );

	// Lighting uniform — 48 B, but pad to 64 for alignment friendliness.
	float lighting[12] = {
		 0.0f,  1.0f,  0.5f, 0.0f,   // light_dir (xyz) — top-front
		 1.0f,  0.95f, 0.85f, 0.0f,  // light_color (warm white)
		 0.30f, 0.30f, 0.35f, 1.0f,  // ambient_color + intensity (alpha = scalar)
	};
	l.lighting_buffer_ = make_uniform_buffer( sizeof( lighting ), lighting );

	// Globals bind group — combines palette + lighting at group(0).
	WGPUBindGroupEntry gentries[2] = {};
	gentries[0].binding = 0;
	gentries[0].buffer  = l.palette_buffer_;
	gentries[0].size    = sizeof( palette );
	gentries[1].binding = 1;
	gentries[1].buffer  = l.lighting_buffer_;
	gentries[1].size    = sizeof( lighting );
	WGPUBindGroupDescriptor bgd = {};
	bgd.layout     = l.bgl_globals_;
	bgd.entryCount = 2;
	bgd.entries    = gentries;
	l.globals_group_ = wgpuDeviceCreateBindGroup( l.device_, &bgd );

	g_resources_built = 1;
	} // !g_resources_built

	// Pipelines.
	WGPUTextureFormat fmt = l.surface_format_ ? l.surface_format_ : default_surface_format();
	l.surface_format_     = fmt;
	struct pipe_target hud = { fmt, l.surface_depth_format_, 1, 0, 0 };
	l.pipe_solid_    = make_pipeline_solid( &hud );
	l.pipe_textured_ = make_pipeline_textured( &hud, "vs_textured", "fs_textured", g_pipeline_layout_simple );
	l.pipe_multi_    = make_pipeline_multi( &hud );
	l.pipe_normal_   = make_pipeline_textured( &hud, "vs_normal",   "fs_normal",   g_pipeline_layout_normal );
	// World variants are built on demand for the world target -- see
	// ensure_world_pipelines().

	g_pipelines_depth_format = l.surface_depth_format_;
	g_pipelines_built = 1;
}

// The attachment state world panels draw into: the pass the binding reported
// (webgpu_image_dispatch_world_pass) or, before any, the canvas pass.
void webgpu_image_world_target( WGPUTextureFormat *color, WGPUTextureFormat *depth,
                                uint32_t *samples, int *linear )
{
	if( l.world_color_format_ != WGPUTextureFormat_Undefined ) {
		*color   = l.world_color_format_;
		*depth   = l.world_depth_format_;
		*samples = l.world_samples_ ? l.world_samples_ : 1;
		*linear  = (int)l.world_linear_;
	} else {
		*color   = l.surface_format_;
		*depth   = l.surface_depth_format_;
		*samples = 1;
		*linear  = 0;
	}
}

// World pipelines track the world target; rebuilt when its generation moves
// (or the surface depth format does, which the fallback target follows).
static void ensure_world_pipelines( void )
{
	if( g_world_built_gen == l.world_target_generation_
	    && g_world_built_depth == l.surface_depth_format_ )
		return;
	if( l.pipe_solid_w_    ) { wgpuRenderPipelineRelease( l.pipe_solid_w_    ); l.pipe_solid_w_    = NULL; }
	if( l.pipe_textured_w_ ) { wgpuRenderPipelineRelease( l.pipe_textured_w_ ); l.pipe_textured_w_ = NULL; }
	if( l.pipe_multi_w_    ) { wgpuRenderPipelineRelease( l.pipe_multi_w_    ); l.pipe_multi_w_    = NULL; }
	if( l.pipe_normal_w_   ) { wgpuRenderPipelineRelease( l.pipe_normal_w_   ); l.pipe_normal_w_   = NULL; }
	g_world_built_gen   = l.world_target_generation_;
	g_world_built_depth = l.surface_depth_format_;

	struct pipe_target w = { WGPUTextureFormat_Undefined, WGPUTextureFormat_Undefined, 1, 1, 0 };
	webgpu_image_world_target( &w.color, &w.depth, &w.samples, &w.linear );
	// No depth = nothing to test against: leave them NULL so the getters
	// fall back to the HUD pipelines (the panel draws over the scene).
	if( w.depth == WGPUTextureFormat_Undefined || w.color == WGPUTextureFormat_Undefined )
		return;
	lprintf( "imglib-webgpu: world pipelines for color %d depth %d x%u%s",
	         (int)w.color, (int)w.depth, w.samples, w.linear ? " (linear out)" : "" );
	l.pipe_solid_w_    = make_pipeline_solid( &w );
	l.pipe_textured_w_ = make_pipeline_textured( &w, "vs_textured", "fs_textured", g_pipeline_layout_simple );
	l.pipe_multi_w_    = make_pipeline_multi( &w );
	l.pipe_normal_w_   = make_pipeline_textured( &w, "vs_normal",   "fs_normal",   g_pipeline_layout_normal );
}

// ----------------------------------------------------------------------
// Pipeline getters — override the stubs in driver.cc.
// ----------------------------------------------------------------------

#define PIPE_GETTER( name ) \
	WGPURenderPipeline webgpu_image_get_pipe_##name( int world ) { \
		build_all(); \
		if( world ) ensure_world_pipelines(); \
		return ( world && l.pipe_##name##_w_ ) ? l.pipe_##name##_w_ : l.pipe_##name##_; }
PIPE_GETTER( solid )
PIPE_GETTER( textured )
PIPE_GETTER( multi )
PIPE_GETTER( normal )
#undef PIPE_GETTER

// ----------------------------------------------------------------------
// Custom-shader ops. See local.h for the contract.
// ----------------------------------------------------------------------

// Prepended to the user's code: the same group(0)/group(1) declarations and
// helpers the built-in shaders use, a vertex stage, and the fragment entry
// that wraps the user's shade().
static const char *const kCustomPrelude = R"WGSL(
struct Palette { colors : array<vec4<f32>, 16>, };
@group(0) @binding(0) var<uniform> palette : Palette;
fn resolve_color(packed : u32) -> vec4<f32> {
    let a : u32 = (packed >> 24u) & 0xFFu;
    if (a == 0u) { return palette.colors[packed & 0x0Fu]; }
    return vec4<f32>(f32((packed >> 16u) & 0xFFu) / 255.0, f32((packed >> 8u) & 0xFFu) / 255.0,
                     f32(packed & 0xFFu) / 255.0, f32(a) / 255.0);
}
struct Draw { mvp : mat4x4<f32>, clip : vec4<f32>, };
@group(1) @binding(0) var<uniform> draw : Draw;
override LINEAR_OUT : bool = false;
fn out_rgb(c : vec3<f32>) -> vec3<f32> {
    if (!LINEAR_OUT) { return c; }
    let lo = c / 12.92;
    let hi = pow((c + vec3<f32>(0.055)) / 1.055, vec3<f32>(2.4));
    return select(hi, lo, c <= vec3<f32>(0.04045));
}
struct CustomIn {
    @builtin(position) clip_pos : vec4<f32>,
    @location(0) uv : vec2<f32>,
    @location(7) local : vec2<f32>,
};
@vertex fn vs_custom(@location(0) pos : vec2<f32>, @location(1) uv : vec2<f32>) -> CustomIn {
    var o : CustomIn;
    o.clip_pos = draw.mvp * vec4<f32>(pos, 0.0, 1.0);
    o.uv       = uv;
    o.local    = pos;
    return o;
}
// shade() is the user's (WGSL declarations are order-independent).
@fragment fn fs_custom(in : CustomIn) -> @location(0) vec4<f32> {
    if (in.local.x < draw.clip.x || in.local.y < draw.clip.y ||
        in.local.x >= draw.clip.z || in.local.y >= draw.clip.w) { discard; }
    let c = shade(in);
    return vec4<f32>(out_rgb(c.rgb) * c.a, c.a);
}
)WGSL";

struct webgpu_custom_shader {
	uint32_t            refs;
	WGPUShaderModule    module;
	WGPUBindGroupLayout bgl;
	WGPUPipelineLayout  layout;
	WGPUBuffer          uniform;   // NULL if uniform_size == 0
	WGPUBuffer          storage;   // NULL if storage_size == 0
	uint32_t            uniform_size, storage_size;
	struct webgpu_cell_sheet *sheet;   // referenced; NULL if none
	WGPUBindGroup       bg;
	WGPURenderPipeline  pipe_hud;
	WGPUTextureFormat   hud_color, hud_depth;
	WGPURenderPipeline  pipe_world;
	uint32_t            world_gen;
	WGPUTextureFormat   world_depth;
};

static WGPURenderPipeline make_pipeline_custom( struct webgpu_custom_shader *s,
                                                const struct pipe_target *t )
{
	// The textured vertex layout (stride 20); the shader reads pos + uv only.
	WGPUVertexAttribute attrs[2] = {};
	attrs[0].format = WGPUVertexFormat_Float32x2; attrs[0].offset = 0; attrs[0].shaderLocation = 0;
	attrs[1].format = WGPUVertexFormat_Float32x2; attrs[1].offset = 8; attrs[1].shaderLocation = 1;
	WGPUVertexBufferLayout vbl = {};
	vbl.arrayStride    = 20;
	vbl.stepMode       = WGPUVertexStepMode_Vertex;
	vbl.attributeCount = 2;
	vbl.attributes     = attrs;

	WGPUBlendState blend = {};
	WGPUColorTargetState ct = color_target( t->color, &blend );
	WGPUFragmentState fs = {};
	fs.module      = s->module;
	fs.entryPoint  = WGPUStringView{ "fs_custom", WGPU_STRLEN };
	fs.targetCount = 1;
	fs.targets     = &ct;

	WGPURenderPipelineDescriptor pd = {};
	pd.layout             = s->layout;
	pd.vertex.module      = s->module;
	pd.vertex.entryPoint  = WGPUStringView{ "vs_custom", WGPU_STRLEN };
	pd.vertex.bufferCount = 1;
	pd.vertex.buffers     = &vbl;
	pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	pd.multisample.mask   = 0xFFFFFFFF;
	WGPUConstantEntry ce = {};
	apply_target( &pd, &fs, &ce, t );
	pd.fragment           = &fs;
	return wgpuDeviceCreateRenderPipeline( l.device_, &pd );
}

// Compilation messages for a just-created module, gathered synchronously.
// Native Dawn compiles at creation, so the future is already complete and a
// zero-timeout WaitAny delivers it. Errors (not warnings) go into `err` with
// line numbers relative to the user's code. Returns 1 if there were errors.
struct compile_result { char *err; size_t errlen; uint32_t first_user_line; int errors; int done; };

static void on_compile_info( WGPUCompilationInfoRequestStatus status,
                             struct WGPUCompilationInfo const *info,
                             void *u1, void * )
{
	struct compile_result *r = (struct compile_result *)u1;
	r->done = 1;
	if( status != WGPUCompilationInfoRequestStatus_Success || !info ) return;
	size_t used = 0;
	for( size_t i = 0; i < info->messageCount; i++ ) {
		const WGPUCompilationMessage *m = &info->messages[i];
		if( m->type != WGPUCompilationMessageType_Error ) continue;
		r->errors++;
		if( used + 1 >= r->errlen ) continue;
		long line = (long)m->lineNum - (long)r->first_user_line + 1;
		const char *where = line >= 1 ? "" : " (in driver prelude)";
		int n = snprintf( r->err + used, r->errlen - used, "%s%ld:%u: %.*s%s",
		                  used ? "\n" : "", line >= 1 ? line : (long)m->lineNum,
		                  (unsigned)m->linePos,
		                  (int)( m->message.length == WGPU_STRLEN ? strlen( m->message.data )
		                                                          : m->message.length ),
		                  m->message.data ? m->message.data : "", where );
		if( n > 0 ) used += ( (size_t)n < r->errlen - used ) ? (size_t)n : r->errlen - used - 1;
	}
}

static int check_compile( WGPUShaderModule module, uint32_t first_user_line,
                          char *err, size_t errlen )
{
	struct compile_result r = { err, errlen, first_user_line, 0, 0 };
	if( err && errlen ) err[0] = 0;
	WGPUCompilationInfoCallbackInfo ci = {};
	ci.mode      = WGPUCallbackMode_WaitAnyOnly;
	ci.callback  = on_compile_info;
	ci.userdata1 = &r;
	WGPUFuture f = wgpuShaderModuleGetCompilationInfo( module, ci );
	WGPUAdapter  adapter  = wgpuDeviceGetAdapter( l.device_ );
	WGPUInstance instance = adapter ? wgpuAdapterGetInstance( adapter ) : NULL;
	if( instance ) {
		WGPUFutureWaitInfo w = {};
		w.future = f;
		wgpuInstanceWaitAny( instance, 1, &w, 0 );
		wgpuInstanceRelease( instance );
	}
	if( adapter ) wgpuAdapterRelease( adapter );
	if( !r.done )
		lprintf( "imglib-webgpu: shader compilation info not ready; not checked" );
	return r.errors ? 1 : 0;
}

struct webgpu_custom_shader *webgpu_custom_shader_create( const char *wgsl,
                                                          uint32_t uniform_size,
                                                          uint32_t storage_size,
                                                          struct webgpu_cell_sheet *sheet,
                                                          char *err, size_t errlen )
{
	if( err && errlen ) err[0] = 0;
	if( !wgsl || !webgpu_image_ensure_init() )
		return NULL;
	build_all();   // shared layouts (globals, draw)
	if( !g_resources_built )
		return NULL;

	struct webgpu_custom_shader *s = (struct webgpu_custom_shader *)AllocateEx( sizeof( *s ) DBG_SRC );
	MemSet( s, 0, sizeof( *s ) );
	s->refs = 1;
	// Uniform bindings want 16-byte multiples; storage 4.
	s->uniform_size = ( uniform_size + 15 ) & ~15u;
	s->storage_size = ( storage_size + 3 ) & ~3u;

	{	// Module = prelude + user code.
		size_t a = strlen( kCustomPrelude ), b = strlen( wgsl );
		char *src = (char *)AllocateEx( a + b + 2 DBG_SRC );
		MemCpy( src, kCustomPrelude, a );
		src[a] = '\n';
		MemCpy( src + a + 1, wgsl, b );
		src[a + 1 + b] = 0;
		WGPUShaderSourceWGSL w = {};
		w.chain.sType = WGPUSType_ShaderSourceWGSL;
		w.code        = WGPUStringView{ src, WGPU_STRLEN };
		WGPUShaderModuleDescriptor smd = {};
		smd.nextInChain = &w.chain;
		s->module = wgpuDeviceCreateShaderModule( l.device_, &smd );
		Release( src );
		// The user's line 1 follows the prelude and the '\n' we added.
		uint32_t first_user_line = 1;
		for( const char *p = kCustomPrelude; *p; p++ ) if( *p == '\n' ) first_user_line++;
		first_user_line++;
		if( check_compile( s->module, first_user_line, err, errlen ) ) {
			wgpuShaderModuleRelease( s->module );
			Release( s );
			return NULL;
		}
	}

	{	// group(2): binding 0 uniform, binding 1 read-only storage -- each
		// only if asked for.
		WGPUBindGroupLayoutEntry le[4] = {};
		WGPUBindGroupEntry       be[4] = {};
		uint32_t n = 0;
		if( s->uniform_size ) {
			WGPUBufferDescriptor bd = {};
			bd.size  = s->uniform_size;
			bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
			s->uniform = wgpuDeviceCreateBuffer( l.device_, &bd );
			le[n].binding     = 0;
			le[n].visibility  = WGPUShaderStage_Fragment | WGPUShaderStage_Vertex;
			le[n].buffer.type = WGPUBufferBindingType_Uniform;
			be[n].binding = 0; be[n].buffer = s->uniform; be[n].size = s->uniform_size;
			n++;
		}
		if( s->storage_size ) {
			WGPUBufferDescriptor bd = {};
			bd.size  = s->storage_size;
			bd.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst;
			s->storage = wgpuDeviceCreateBuffer( l.device_, &bd );
			le[n].binding     = 1;
			le[n].visibility  = WGPUShaderStage_Fragment;
			le[n].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
			be[n].binding = 1; be[n].buffer = s->storage; be[n].size = s->storage_size;
			n++;
		}
		if( sheet && webgpu_cell_sheet_view( sheet ) ) {
			s->sheet = sheet;
			webgpu_cell_sheet_addref( sheet );
			le[n].binding = 2;
			le[n].visibility = WGPUShaderStage_Fragment;
			le[n].texture.sampleType    = WGPUTextureSampleType_Float;
			le[n].texture.viewDimension = WGPUTextureViewDimension_2D;
			be[n].binding = 2; be[n].textureView = webgpu_cell_sheet_view( sheet );
			n++;
			le[n].binding = 3;
			le[n].visibility = WGPUShaderStage_Fragment;
			le[n].sampler.type = WGPUSamplerBindingType_Filtering;
			be[n].binding = 3; be[n].sampler = l.sampler_nearest_;
			n++;
		}
		WGPUBindGroupLayoutDescriptor ld = {};
		ld.entryCount = n;
		ld.entries    = le;
		s->bgl = wgpuDeviceCreateBindGroupLayout( l.device_, &ld );
		WGPUBindGroupDescriptor bgd = {};
		bgd.layout     = s->bgl;
		bgd.entryCount = n;
		bgd.entries    = be;
		s->bg = wgpuDeviceCreateBindGroup( l.device_, &bgd );

		WGPUBindGroupLayout bgls[3] = { l.bgl_globals_, l.bgl_draw_, s->bgl };
		WGPUPipelineLayoutDescriptor pld = {};
		pld.bindGroupLayoutCount = 3;
		pld.bindGroupLayouts     = bgls;
		s->layout = wgpuDeviceCreatePipelineLayout( l.device_, &pld );
	}
	s->world_gen = (uint32_t)-1;
	return s;
}

void webgpu_custom_shader_addref( struct webgpu_custom_shader *s )
{
	if( s ) LockedIncrement( &s->refs );
}

void webgpu_custom_shader_release( struct webgpu_custom_shader *s )
{
	if( !s || LockedDecrement( &s->refs ) ) return;
	// Bundles already recorded keep their own references to the GPU objects.
	if( s->pipe_hud )   wgpuRenderPipelineRelease( s->pipe_hud );
	if( s->pipe_world ) wgpuRenderPipelineRelease( s->pipe_world );
	if( s->bg )         wgpuBindGroupRelease( s->bg );
	if( s->layout )     wgpuPipelineLayoutRelease( s->layout );
	if( s->bgl )        wgpuBindGroupLayoutRelease( s->bgl );
	if( s->uniform )    wgpuBufferRelease( s->uniform );
	if( s->storage )    wgpuBufferRelease( s->storage );
	if( s->module )     wgpuShaderModuleRelease( s->module );
	if( s->sheet )      webgpu_cell_sheet_release( s->sheet );
	Release( s );
}

static void custom_write( WGPUBuffer buf, uint32_t size, uint32_t offset,
                          const void *data, size_t len )
{
	if( !buf || !data || offset >= size ) return;
	if( len > size - offset ) len = size - offset;
	len &= ~(size_t)3;   // writeBuffer wants 4-byte multiples
	if( len ) wgpuQueueWriteBuffer( l.queue_, buf, offset & ~3u, data, len );
}

void webgpu_custom_shader_write_uniform( struct webgpu_custom_shader *s, uint32_t offset,
                                         const void *data, size_t len )
{
	if( s ) custom_write( s->uniform, s->uniform_size, offset, data, len );
}

void webgpu_custom_shader_write_storage( struct webgpu_custom_shader *s, uint32_t offset,
                                         const void *data, size_t len )
{
	if( s ) custom_write( s->storage, s->storage_size, offset, data, len );
}

// Per-target pipelines, rebuilt when the target moves -- the same triggers as
// the built-in sets (HUD: surface format/depth; world: world target gen).
WGPURenderPipeline webgpu_custom_shader_pipeline( struct webgpu_custom_shader *s, int world )
{
	if( !s ) return NULL;
	build_all();
	if( world ) {
		ensure_world_pipelines();
		struct pipe_target w = { WGPUTextureFormat_Undefined, WGPUTextureFormat_Undefined, 1, 1, 0 };
		webgpu_image_world_target( &w.color, &w.depth, &w.samples, &w.linear );
		// No depth to test against: the HUD pipeline, as the built-ins do.
		if( w.depth != WGPUTextureFormat_Undefined && w.color != WGPUTextureFormat_Undefined ) {
			if( !s->pipe_world || s->world_gen != l.world_target_generation_
			    || s->world_depth != l.surface_depth_format_ ) {
				if( s->pipe_world ) wgpuRenderPipelineRelease( s->pipe_world );
				s->pipe_world  = make_pipeline_custom( s, &w );
				s->world_gen   = l.world_target_generation_;
				s->world_depth = l.surface_depth_format_;
			}
			return s->pipe_world;
		}
	}
	if( !s->pipe_hud || s->hud_color != l.surface_format_ || s->hud_depth != l.surface_depth_format_ ) {
		if( s->pipe_hud ) wgpuRenderPipelineRelease( s->pipe_hud );
		struct pipe_target hud = { l.surface_format_, l.surface_depth_format_, 1, 0, 0 };
		s->pipe_hud  = make_pipeline_custom( s, &hud );
		s->hud_color = l.surface_format_;
		s->hud_depth = l.surface_depth_format_;
	}
	return s->pipe_hud;
}

WGPUBindGroup webgpu_custom_shader_bind_group( struct webgpu_custom_shader *s )
{
	return s ? s->bg : NULL;
}

// ----------------------------------------------------------------------
// Setters.
// ----------------------------------------------------------------------

void webgpu_image_set_surface_format( WGPUTextureFormat fmt )
{
	// Honoured only before build_all() runs. After pipelines exist this
	// is a no-op — but in practice the format is platform-fixed so there's
	// no real reason to change it post-build.
	l.surface_format_ = fmt;
}

void webgpu_image_set_surface_depth_format( WGPUTextureFormat fmt )
{
	if( l.surface_depth_format_ == fmt )
		return;
	l.surface_depth_format_ = fmt;
	l.depth_format_generation_++;   // forces walker to re-record bundles
	lprintf( "imglib-webgpu: surface depth format -> %d (gen %u)",
		(int)fmt, l.depth_format_generation_ );
}

void webgpu_image_set_light_direction( float x, float y, float z )
{
	if( !l.lighting_buffer_ ) return;
	float dir[4] = { x, y, z, 0.0f };
	wgpuQueueWriteBuffer( l.queue_, l.lighting_buffer_, 0, dir, sizeof( dir ) );
}

void webgpu_image_set_light_color( float r, float g, float b )
{
	if( !l.lighting_buffer_ ) return;
	float col[4] = { r, g, b, 0.0f };
	wgpuQueueWriteBuffer( l.queue_, l.lighting_buffer_, 16, col, sizeof( col ) );
}

void webgpu_image_set_ambient( float r, float g, float b, float intensity )
{
	if( !l.lighting_buffer_ ) return;
	float amb[4] = { r, g, b, intensity };
	wgpuQueueWriteBuffer( l.queue_, l.lighting_buffer_, 32, amb, sizeof( amb ) );
}

void webgpu_image_set_palette_entry( int idx, float r, float g, float b, float a )
{
	if( !l.palette_buffer_ || idx < 0 || idx >= 16 ) return;
	float c[4] = { r, g, b, a };
	wgpuQueueWriteBuffer( l.queue_, l.palette_buffer_, idx * 16, c, sizeof( c ) );
}

// Re-pull PSI base colours into palette slots 1..14. Call this from JS
// after PSI has been set up (its preload may run after ours) or after
// any SetBaseColor / theme swap so the GPU palette mirrors the live PSI
// theme. Cheap — one wgpuQueueWriteBuffer covers all 14 slots.
void webgpu_image_refresh_psi_palette( void )
{
	if( !l.palette_buffer_ ) return;
	float slots[14][4];
	for( int i = 0; i < 14; i++ ) {
		CDATA c = sack::PSI::GetBaseColor( (INDEX)i );
		float r = (float)( ( c >> 16 ) & 0xFF ) / 255.0f;   // CDATA = AARRGGBB
		float g = (float)( ( c >>  8 ) & 0xFF ) / 255.0f;
		float b = (float)( ( c       ) & 0xFF ) / 255.0f;
		float a = (float)( ( c >> 24 ) & 0xFF ) / 255.0f;
		if( a == 0.0f ) { r = g = b = a = 1.0f; }   // unset → opaque white fallback
		slots[i][0] = r; slots[i][1] = g; slots[i][2] = b; slots[i][3] = a;
	}
	wgpuQueueWriteBuffer( l.queue_, l.palette_buffer_, 1 * 16, slots, sizeof( slots ) );
	// (palette[0] = transparent and palette[15] = magenta sentinel are
	//  left untouched.)
	l.palette_generation_++;
}

void webgpu_image_set_normal_map( Image diffuse, Image normal )
{
	if( !diffuse ) return;
	struct webgpu_per_image *pi = webgpu_per_image_get( diffuse );
	if( pi ) {
		pi->normal_image_ = normal;
		// Invalidate any cached normal bind group.
		if( pi->normal_bg_ ) {
			wgpuBindGroupRelease( pi->normal_bg_ );
			pi->normal_bg_ = NULL;
		}
		pi->normal_bg_for_image_ = NULL;
	}
}

// ----------------------------------------------------------------------
// Source-texture upload + per-source bind groups.
// ----------------------------------------------------------------------

// Walk to the topmost parent. Subimages share their parent's underlying
// pixmap (src->image points into the parent's bytes at the subimage's
// row 0); only the topmost parent has its own buffer. The GPU texture
// always covers the whole atlas — subimages just sample a UV sub-rect
// at draw time (see blot_record's atlas-relative coord conversion).
static Image image_root( Image img )
{
	while( img && img->pParent )
		img = img->pParent;
	return img;
}

WGPUTexture webgpu_image_ensure_src_texture( Image src )
{
	if( !src )
		return NULL;
	// Texture, view, and bind-group cache always live on the root image
	// (the actual pixmap owner). Subimages reuse the same texture.
	Image root = image_root( src );
	if( !root || !root->image )
		return NULL;
	if( !webgpu_image_ensure_init() )
		return NULL;

	struct webgpu_per_image *pi = webgpu_per_image_get( root );
	if( !pi )
		return NULL;

	uint32_t want_w = (uint32_t)root->real_width;
	uint32_t want_h = (uint32_t)root->real_height;
	if( !want_w || !want_h )
		return NULL;

	// If existing texture mismatches dimensions, drop and recreate.
	if( pi->src_texture_ ) {
		uint32_t cur_w = wgpuTextureGetWidth ( pi->src_texture_ );
		uint32_t cur_h = wgpuTextureGetHeight( pi->src_texture_ );
		if( cur_w != want_w || cur_h != want_h ) {
			if( pi->src_view_ )    { wgpuTextureViewRelease( pi->src_view_ );    pi->src_view_ = NULL; }
			wgpuTextureRelease( pi->src_texture_ ); pi->src_texture_ = NULL;
			// Bind groups bound the old view — invalidate.
			if( pi->diffuse_bg_ ) { wgpuBindGroupRelease( pi->diffuse_bg_ ); pi->diffuse_bg_ = NULL; }
			if( pi->normal_bg_  ) { wgpuBindGroupRelease( pi->normal_bg_  ); pi->normal_bg_  = NULL; }
			pi->src_upload_generation_ = 0;
			// Bundles already recorded hold the old bind group (the old,
			// smaller texture). UVs are in texels, so they stay right; the
			// bundles just need re-recording against the new view.
			l.font_atlas_generation_++;
		}
	}

	if( !pi->src_order_ ) {
		// Not loaded through our loader wrappers (JS ImageObject loads via the
		// plain image interface; CPU-built images, the font atlas): take the
		// decoders' current mode, which JS loads leave switched on.
		PIMAGE_INTERFACE cpu = webgpu_image_get_cpu();
		pi->src_order_ = ( cpu && cpu->bGLColorMode && cpu->bGLColorMode[0] ) ? 1 : 2;
	}
	WGPUTextureFormat want_fmt = ( pi->src_order_ == 1 ) ? WGPUTextureFormat_RGBA8Unorm
	                                                     : WGPUTextureFormat_BGRA8Unorm;
	if( pi->src_texture_ && pi->src_format_ != want_fmt ) {
		if( pi->src_view_ )   { wgpuTextureViewRelease( pi->src_view_ ); pi->src_view_ = NULL; }
		wgpuTextureRelease( pi->src_texture_ ); pi->src_texture_ = NULL;
		if( pi->diffuse_bg_ ) { wgpuBindGroupRelease( pi->diffuse_bg_ ); pi->diffuse_bg_ = NULL; }
		if( pi->normal_bg_  ) { wgpuBindGroupRelease( pi->normal_bg_  ); pi->normal_bg_  = NULL; }
		pi->src_upload_generation_ = 0;
	}

	if( !pi->src_texture_ ) {
		pi->src_format_ = want_fmt;
		WGPUTextureDescriptor td = {};
		td.usage         = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
		td.dimension     = WGPUTextureDimension_2D;
		td.size.width    = want_w;
		td.size.height   = want_h;
		td.size.depthOrArrayLayers = 1;
		// The format describes the bytes we upload, so it follows the
		// image's own byte order (src_order_), NOT the swapchain format.
		// sack_image_module turns bGLColorMode on before JS loads (RGBA), but
		// PSI's own loads and CPU-drawn images can be native BGRA; sampling
		// through the matching format makes both read as RGB in the shader.
		td.format        = want_fmt;
		td.mipLevelCount = 1;
		td.sampleCount   = 1;
		pi->src_texture_ = wgpuDeviceCreateTexture( l.device_, &td );

		WGPUTextureViewDescriptor vd = {};
		vd.format          = want_fmt;
		vd.dimension       = WGPUTextureViewDimension_2D;
		vd.mipLevelCount   = 1;
		vd.arrayLayerCount = 1;
		pi->src_view_ = wgpuTextureCreateView( pi->src_texture_, &vd );
	}

	// Upload from the root image's bytes (not the subimage's — src->image
	// for a subimage already points into root's pixmap at an offset, but
	// we always upload the whole parent atlas).
	if( pi->src_upload_generation_ == 0 || ( root->flags & IF_FLAG_UPDATED ) ) {
		WGPUTexelCopyTextureInfo dst = {};
		dst.texture  = pi->src_texture_;
		dst.aspect   = WGPUTextureAspect_All;
		WGPUTexelCopyBufferLayout layout = {};
		layout.offset       = 0;
		layout.bytesPerRow  = root->pwidth * 4;
		layout.rowsPerImage = want_h;
		WGPUExtent3D ext = { want_w, want_h, 1 };
		size_t bytes = (size_t)root->pwidth * 4 * want_h;
		if( root->flags & IF_FLAG_INVERTED ) {
			// Bottom-up pixmap: upload it flipped, so the GPU copy is always
			// top-down and blot UVs (texels) never depend on the height --
			// a font atlas that grows taller must not move recorded glyphs.
			size_t row = (size_t)root->pwidth * 4;
			uint8_t *tmp = (uint8_t *)AllocateEx( bytes DBG_SRC );
			const uint8_t *s = (const uint8_t *)root->image;
			for( uint32_t r = 0; r < want_h; r++ )
				MemCpy( tmp + r * row, s + ( want_h - 1 - r ) * row, row );
			wgpuQueueWriteTexture( l.queue_, &dst, tmp, bytes, &layout, &ext );
			Release( tmp );
		} else
			wgpuQueueWriteTexture( l.queue_, &dst, root->image, bytes, &layout, &ext );
		root->flags &= ~IF_FLAG_UPDATED;
		pi->src_upload_generation_++;
	}

	return pi->src_texture_;
}

WGPUBindGroup webgpu_image_get_diffuse_bg( Image src )
{
	WGPUTexture tex = webgpu_image_ensure_src_texture( src );
	if( !tex ) return NULL;
	// Cache lives on the root image (same place the texture is stored).
	Image root = image_root( src );
	struct webgpu_per_image *pi = webgpu_per_image_get( root );
	if( !pi || !pi->src_view_ ) return NULL;
	if( pi->diffuse_bg_ )
		return pi->diffuse_bg_;
	WGPUBindGroupEntry e[2] = {};
	e[0].binding     = 0;
	e[0].sampler     = l.sampler_linear_;
	e[1].binding     = 1;
	e[1].textureView = pi->src_view_;
	WGPUBindGroupDescriptor bgd = {};
	bgd.layout     = l.bgl_texture_;
	bgd.entryCount = 2;
	bgd.entries    = e;
	pi->diffuse_bg_ = wgpuDeviceCreateBindGroup( l.device_, &bgd );
	return pi->diffuse_bg_;
}

WGPUBindGroup webgpu_image_get_normal_bg( Image src )
{
	if( !src ) return NULL;
	Image root = image_root( src );
	struct webgpu_per_image *pi = webgpu_per_image_get( root );
	if( !pi || !pi->normal_image_ ) return NULL;

	// Re-create if the linked normal image changed.
	if( pi->normal_bg_ && pi->normal_bg_for_image_ != pi->normal_image_ ) {
		wgpuBindGroupRelease( pi->normal_bg_ );
		pi->normal_bg_ = NULL;
	}
	if( pi->normal_bg_ )
		return pi->normal_bg_;

	WGPUTexture diff = webgpu_image_ensure_src_texture( src );
	WGPUTexture norm = webgpu_image_ensure_src_texture( pi->normal_image_ );
	struct webgpu_per_image *npi = webgpu_per_image_get( image_root( pi->normal_image_ ) );
	if( !diff || !norm || !pi->src_view_ || !npi || !npi->src_view_ )
		return NULL;

	WGPUBindGroupEntry e[3] = {};
	e[0].binding     = 0;
	e[0].sampler     = l.sampler_linear_;
	e[1].binding     = 1;
	e[1].textureView = pi->src_view_;
	e[2].binding     = 2;
	e[2].textureView = npi->src_view_;
	WGPUBindGroupDescriptor bgd = {};
	bgd.layout     = l.bgl_texture_normal_;
	bgd.entryCount = 3;
	bgd.entries    = e;
	pi->normal_bg_ = wgpuDeviceCreateBindGroup( l.device_, &bgd );
	pi->normal_bg_for_image_ = pi->normal_image_;
	return pi->normal_bg_;
}

void webgpu_image_set_surface_size( uint32_t w, uint32_t h )
{
	l.surface_w_ = w;
	l.surface_h_ = h;
}

IMAGE_NAMESPACE_END
