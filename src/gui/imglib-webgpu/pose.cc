// Window pose math: rotation vector (axis * angle) + position + pixel scale.
// See pose.h for conventions.

#include <math.h>
#include "pose.h"

// Below this angle the rotation is the identity; skip the trig.
#define POSE_ANGLE_EPS 1e-8f

static float pose_angle( const float r[3], float k[3] ) {
	float th = sqrtf( r[0]*r[0] + r[1]*r[1] + r[2]*r[2] );
	if( th < POSE_ANGLE_EPS ) return 0;
	k[0] = r[0] / th; k[1] = r[1] / th; k[2] = r[2] / th;
	return th;
}

extern "C" void pose_r3_apply( const float r[3], const float v[3], float out[3] ) {
	float k[3];
	float th = pose_angle( r, k );
	if( !th ) {
		out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
		return;
	}
	float c = cosf( th ), s = sinf( th );
	float kv = k[0]*v[0] + k[1]*v[1] + k[2]*v[2];
	float kxv[3] = { k[1]*v[2] - k[2]*v[1],
	                 k[2]*v[0] - k[0]*v[2],
	                 k[0]*v[1] - k[1]*v[0] };
	float t = kv * ( 1 - c );
	float o0 = v[0]*c + kxv[0]*s + k[0]*t;
	float o1 = v[1]*c + kxv[1]*s + k[1]*t;
	float o2 = v[2]*c + kxv[2]*s + k[2]*t;
	out[0] = o0; out[1] = o1; out[2] = o2;
}

extern "C" void pose_r3_to_mat3( const float r[3], float m[9] ) {
	float k[3];
	float th = pose_angle( r, k );
	if( !th ) {
		m[0] = 1; m[1] = 0; m[2] = 0;
		m[3] = 0; m[4] = 1; m[5] = 0;
		m[6] = 0; m[7] = 0; m[8] = 1;
		return;
	}
	float c = cosf( th ), s = sinf( th ), C = 1 - c;
	// R = c I + s [k]x + C k k^T ; column-major m[col*3+row]
	m[0] = c + C*k[0]*k[0];       m[3] = C*k[0]*k[1] - s*k[2]; m[6] = C*k[0]*k[2] + s*k[1];
	m[1] = C*k[1]*k[0] + s*k[2];  m[4] = c + C*k[1]*k[1];      m[7] = C*k[1]*k[2] - s*k[0];
	m[2] = C*k[2]*k[0] - s*k[1];  m[5] = C*k[2]*k[1] + s*k[0]; m[8] = c + C*k[2]*k[2];
}

extern "C" void pose_to_mat4( const struct webgpu_pose *pose, float m[16] ) {
	float R[9];
	pose_r3_to_mat3( pose->r, R );
	float sx = pose->scale, sy = -pose->scale, sz = pose->scale; // pixel +y is down
	m[0]  = R[0]*sx; m[1]  = R[1]*sx; m[2]  = R[2]*sx; m[3]  = 0;
	m[4]  = R[3]*sy; m[5]  = R[4]*sy; m[6]  = R[5]*sy; m[7]  = 0;
	m[8]  = R[6]*sz; m[9]  = R[7]*sz; m[10] = R[8]*sz; m[11] = 0;
	m[12] = pose->p[0]; m[13] = pose->p[1]; m[14] = pose->p[2]; m[15] = 1;
}

// world -> panel frame (rotated/translated, not yet scaled)
static void to_panel( const struct webgpu_pose *pose, const float w[3], float out[3], int is_dir ) {
	float d[3] = { w[0], w[1], w[2] };
	if( !is_dir ) { d[0] -= pose->p[0]; d[1] -= pose->p[1]; d[2] -= pose->p[2]; }
	float inv[3] = { -pose->r[0], -pose->r[1], -pose->r[2] };
	pose_r3_apply( inv, d, out );
}

extern "C" void pose_world_to_pixel( const struct webgpu_pose *pose, const float world[3],
                                     float *x, float *y, float *z ) {
	float l[3];
	to_panel( pose, world, l, 0 );
	float s = pose->scale ? pose->scale : 1;
	if( x ) *x =  l[0] / s;
	if( y ) *y = -l[1] / s;
	if( z ) *z =  l[2] / s;
}

extern "C" int pose_ray_to_pixel( const struct webgpu_pose *pose,
                                  const float origin[3], const float dir[3],
                                  float *x, float *y, float *t_out ) {
	float o[3], d[3];
	to_panel( pose, origin, o, 0 );
	to_panel( pose, dir, d, 1 );
	if( fabsf( d[2] ) < 1e-12f ) return 0;   // parallel to the panel
	float t = -o[2] / d[2];
	if( t < 0 ) return 0;                    // panel is behind the ray
	if( t_out ) *t_out = t;                  // rotation preserves |dir|
	float s = pose->scale ? pose->scale : 1;
	if( x ) *x =  ( o[0] + t*d[0] ) / s;
	if( y ) *y = -( o[1] + t*d[1] ) / s;
	return 1;
}
