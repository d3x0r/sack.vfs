// sack-gui imglib-webgpu — internal pipeline shaders.
//
// MUST match kImglibWGSL in driver_pipelines.cc (the copy actually compiled).
//
// Four pipelines:
//   solid     : pos + per-vertex color                    — lines, rects, BlatColor*
//   textured  : pos + uv + per-vertex tint                — BlotImage COPY / SHADED
//   multi     : pos + uv + 3× per-vertex shade channels   — BlotImage MULTISHADE
//   normal    : pos + uv + tint, normal-mapped + lit      — bordered/framed images
//
// Vertex positions are image-local PIXELS. The per-image Draw uniform maps
// them to clip space and carries the clip rect, so a bundle replays
// unchanged when its image moves, resizes, or is posed in 3-space.
//
// Bind groups:
//   @group(0) binding(0) : palette uniform   (16 × vec4<f32>, RGBA 0..1)
//   @group(0) binding(1) : lighting uniform  (used by normal pipeline)
//   @group(1) binding(0) : Draw uniform      (per image: mvp + clip rect)
//   @group(2) binding(0) : sampler           (textured pipelines)
//   @group(2) binding(1) : diffuse texture   (textured pipelines)
//   @group(2) binding(2) : normal  texture   (normal pipeline only — distinct
//                                              bind-group-layout from textured/multi)
//
// Color encoding in vertices (u32 packed RGBA):
//   - high byte (alpha) == 0  →  low 4 bits index palette, rest reserved.
//   - high byte (alpha) != 0  →  literal RGBA, byte values as-is.
//
// All fragment outputs are premultiplied (blend: One, OneMinusSrcAlpha).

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
