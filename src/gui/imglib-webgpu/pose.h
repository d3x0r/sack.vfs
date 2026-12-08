#ifndef WEBGPU_IMGLIB_POSE_H
#define WEBGPU_IMGLIB_POSE_H

// A window pose in 6 floats: position p, and rotation vector r whose
// direction is the axis and whose length is the angle (radians).
// r == 0 is the identity -- no rotation -- so the HUD is simply a zero pose.
//
// Matrices are column-major (WGSL / three.js layout): m[col*4 + row].
//
// Window-local space: pixel (x,y), +x right, +y DOWN (PSI convention),
// origin at the window's top-left. `scale` is world units per pixel. The
// pose places that top-left at p; the panel faces +Z in its own frame.

#ifdef __cplusplus
extern "C" {
#endif

struct webgpu_pose {
	float p[3];
	float r[3];
	float scale;   // world units per pixel; 1 for the HUD
};

// rotate v by r (Rodrigues); out may alias v
void pose_r3_apply( const float r[3], const float v[3], float out[3] );
// 3x3 rotation, column-major
void pose_r3_to_mat3( const float r[3], float m[9] );
// window pixel -> world:  T(p) * R(r) * S(scale, -scale, scale)
void pose_to_mat4( const struct webgpu_pose *pose, float m[16] );

// world point -> window pixel (inverse pose); returns the local z too
void pose_world_to_pixel( const struct webgpu_pose *pose, const float world[3],
                          float *x, float *y, float *z );

// Intersect a world ray with the panel plane. Returns 0 if the ray is parallel
// or the hit is behind the origin; else writes the window pixel coordinate
// and (if t is non-NULL) the ray parameter of the hit, in units of |dir|.
int pose_ray_to_pixel( const struct webgpu_pose *pose,
                       const float origin[3], const float dir[3],
                       float *x, float *y, float *t );

#ifdef __cplusplus
}
#endif

#endif
