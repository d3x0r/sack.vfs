// sack-gui imglib-webgpu — webgpu.render virtual renderer impl.
//
// A "virtual renderer" is a sub-image on the active webgpu surface plus
// the callbacks PSI installed via SetMouseHandler / SetRedrawHandler etc.
// PSI treats it as if it were a regular display; we treat it as a node in
// the surface image tree that our frame walker draws naturally.
//
// Mouse / key / redraw events arrive at the OS-level renderer (handled in
// sack_render_module.cc). For those to reach PSI's controls hosted on a
// virtual renderer, sack_render_module needs to call
// webgpu_render_dispatch_{mouse,key,redraw,close} before firing its own
// JS-side callbacks. Those dispatch helpers walk the virtual renderer
// list in z-order and fire each one's stored callback whose surface
// area contains the cursor (mouse), holds focus (key), is dirty (redraw),
// etc. A non-zero return from the dispatcher means "consumed — don't
// also fire the OS renderer's JS callback."
//
// This is the absolute-minimum subset. Many RENDER_INTERFACE entries are
// NULL on registration; PSI's frame path may surface NULL crashes as we
// exercise it. Fill in incrementally as needed.

#include <math.h>
#include "local.h"

static void drain_input( void );   // input marshalling, defined below the dispatchers

IMAGE_NAMESPACE

// ----------------------------------------------------------------------
// Virtual renderer structure.
// ----------------------------------------------------------------------
struct webgpu_virtual_renderer
{
	struct webgpu_virtual_renderer *next;   // simple linked list for now;
	                                        // upgrade to z-order PLIST later

	Image surface;        // sub-image on the host surface root
	int32_t x, y;         // position on host
	uint32_t w, h;        // size

	LOGICAL valid;        // FALSE once CloseDisplay has been called
	LOGICAL visible;      // hide/show

	// Placement in 3-space: position + rotation vector + world units per
	// pixel. Zero pose (scale 1) = the HUD -- the window stays a plain
	// sub-image of the surface root at (x,y). A non-zero pose makes it a
	// world-space panel, drawn by the world pass and hit by dispatch_ray.
	struct webgpu_pose pose;
	LOGICAL world;        // pose is in effect (set_pose), vs. HUD placement
	LOGICAL redraw_wanted;   // Redraw() requested; run at the next surface pass
	// World panels: beyond max_dist (world units, 0 = the global default) or
	// outside the view, a panel is culled -- not drawn, not ray-hit, and its
	// redraw waits (redraw_wanted stays set) until it is visible again.
	float   max_dist;
	LOGICAL culled;

	// PSI-installed event callbacks. uintptr_t psv accompanies each.
	CloseCallback     close_cb;     uintptr_t close_psv;
	MouseCallback     mouse_cb;     uintptr_t mouse_psv;
	RedrawCallback    redraw_cb;    uintptr_t redraw_psv;
	KeyProc           key_cb;       uintptr_t key_psv;
	LoseFocusCallback losefocus_cb; uintptr_t losefocus_psv;
};

static struct webgpu_virtual_renderer *g_virtual_list = NULL;
// World panel holding the mouse while a button is down (like puregl2's
// hVirtualCaptured): drags keep going to it even off its surface.
static struct webgpu_virtual_renderer *g_ray_captured = NULL;
// The mouse ray, kept in CAMERA space -- i.e. it is the screen position --
// and re-cast every frame through the current camera (ray_cast). Panels or
// the camera moving under a still mouse then produce events; only changes
// (panel, pixel, buttons) are sent.
static int      g_ray_valid;
static float    g_ray_origin[3], g_ray_dir[3];   // camera space
static uint32_t g_ray_b;
static struct webgpu_virtual_renderer *g_ray_last;  // panel the last event went to
static int32_t  g_ray_x, g_ray_y;// Keyboard focus: the panel (HUD or world) that last took a button press.
// NULL = keys belong to the host/JS.
static struct webgpu_virtual_renderer *g_focus = NULL;
// HUD panel holding the mouse while a button is down (the HUD counterpart of
// g_ray_captured). Written on the JS thread; the window thread only tests it.
static struct webgpu_virtual_renderer *volatile g_hud_captured = NULL;
// Set when a press lands outside every HUD panel: the host owns the drag
// until all buttons are up, so panels it crosses get nothing.
static volatile int g_host_captured = 0;

// Z-order: g_virtual_list head is the topmost HUD panel. Hit-testing walks it
// head first and webgpu_render_hud_panels hands it to the drawer bottom
// first, so what is seen on top is what gets the mouse.
static void raise_virtual( struct webgpu_virtual_renderer *v )
{
	if( g_virtual_list == v )
		return;
	struct webgpu_virtual_renderer **pp = &g_virtual_list;
	while( *pp && *pp != v ) pp = &(*pp)->next;
	if( !*pp )
		return;
	*pp = v->next;
	v->next = g_virtual_list;
	g_virtual_list = v;
}

// HUD panel surfaces, bottom of the stack first (draw order). Returns the
// count written (at most max).
extern "C" int webgpu_render_hud_panels( Image *out, int max )
{
	int n = 0;
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next )
		if( v->valid && v->surface && !v->world ) n++;
	if( n > max ) n = max;
	int i = n;
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v && i; v = v->next )
		if( v->valid && v->surface && !v->world ) out[--i] = v->surface;
	return n;
}

// Move keyboard focus, telling PSI both sides. Its LoseFocus callback
// (FrameFocusProc) takes `loss` non-NULL = this frame lost focus (to that
// renderer), NULL = it gained focus. Without this every frame believed it
// had focus (HasFocus said TRUE) and none ever saw it change.
static void set_focus( struct webgpu_virtual_renderer *v )
{
	if( v == g_focus )
		return;
	struct webgpu_virtual_renderer *old = g_focus;
	g_focus = v;
	if( old && old->valid && old->losefocus_cb )
		// Focus went to `v`, or out to the host (no panel): any non-NULL
		// renderer means "lost"; use the old one itself for the host case.
		old->losefocus_cb( old->losefocus_psv, (PRENDERER)( v ? v : old ) );
	if( v && v->losefocus_cb )
		v->losefocus_cb( v->losefocus_psv, NULL );
}

// Is `r` one of ours? A PRENDERER handed in from JS may belong to the OS
// render interface; never cast one of those to a virtual renderer.
static struct webgpu_virtual_renderer *find_virtual( void *r )
{
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next )
		if( (void *)v == r )
			return v;
	return NULL;
}
static int32_t  g_last_mouse_x = 0;
static int32_t  g_last_mouse_y = 0;
static uint32_t g_last_mouse_b = 0;

#define V(prend)  ((struct webgpu_virtual_renderer *)(prend))

// ----------------------------------------------------------------------
// Open / close.
// ----------------------------------------------------------------------

// The surface root is owned by driver.cc; we get it via the accessor.
extern Image webgpu_image_get_surface_root( void );

PRENDERER CPROC wgpu_OpenDisplaySizedAt( uint32_t attr, uint32_t w, uint32_t h,
                                         int32_t x, int32_t y )
{
	(void)attr;
	Image host = webgpu_image_get_surface_root();
	if( !host ) {
		lprintf( "webgpu.render: OpenDisplay with no surface root -- open frames after the canvas is configured" );
		return NULL;
	}
	// -1 means "default" (OpenDisplay(a) passes -1 for all four): the whole
	// surface, at the origin.
	if( w == (uint32_t)-1 ) w = (uint32_t)host->real_width;
	if( h == (uint32_t)-1 ) h = (uint32_t)host->real_height;
	if( x == -1 ) x = 0;
	if( y == -1 ) y = 0;

	PIMAGE_INTERFACE pii = webgpu_image_get_cpu();
	if( !pii || !pii->_MakeSubImageEx )
		return NULL;

	struct webgpu_virtual_renderer *v =
		(struct webgpu_virtual_renderer *)AllocateEx( sizeof( *v ) DBG_SRC );
	MemSet( v, 0, sizeof( *v ) );

	v->x = x;  v->y = y;  v->w = w;  v->h = h;
	v->valid   = TRUE;
	v->visible = TRUE;
	v->pose.scale = 1.0f;   // p = r = 0: identity
	v->redraw_wanted = TRUE; // first paint, once PSI has set its handler
	v->surface = pii->_MakeSubImageEx( host, x, y, w, h DBG_SRC );
	if( v->surface ) {
		// Mark it as a GPU target so wgpu_BlatColor / wgpu_BlotImage etc.
		// record into bundles when PSI's controls draw onto it.
		v->surface->flags |=  IF_FLAG_FINAL_RENDER;
		v->surface->flags &= ~IF_FLAG_IN_MEMORY;
	}

	v->next = g_virtual_list;
	g_virtual_list = v;
	return (PRENDERER)v;
}

PRENDERER CPROC wgpu_OpenDisplayAboveSizedAt( uint32_t attr, uint32_t w, uint32_t h,
                                               int32_t x, int32_t y, PRENDERER above )
{
	(void)above;   // z-order plumbing deferred — we keep insertion order
	               // for now. When a real ListBox or modal frame surfaces
	               // the need we'll switch g_virtual_list to a PLIST and
	               // honor the "above" argument.
	return wgpu_OpenDisplaySizedAt( attr, w, h, x, y );
}

// What PSI actually calls to open a frame (control_physical.c). Without it
// PSI got NULL and no frame ever existed. above/under are z-order hints;
// insertion order for now, as with OpenDisplayAboveSizedAt.
PRENDERER CPROC wgpu_OpenDisplayAboveUnderSizedAt( uint32_t attr, uint32_t w, uint32_t h,
                                                    int32_t x, int32_t y,
                                                    PRENDERER above, PRENDERER under )
{
	(void)above; (void)under;
	return wgpu_OpenDisplaySizedAt( attr, w, h, x, y );
}

void CPROC wgpu_CloseDisplay( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( !v ) return;
	if( v->close_cb )
		v->close_cb( v->close_psv );
	// Unlink from list.
	struct webgpu_virtual_renderer **pp = &g_virtual_list;
	while( *pp && *pp != v ) pp = &(*pp)->next;
	if( *pp ) *pp = v->next;
	if( g_ray_captured == v ) g_ray_captured = NULL;
	if( g_hud_captured == v ) g_hud_captured = NULL;
	if( g_ray_last == v ) g_ray_last = NULL;
	if( g_focus == v ) g_focus = NULL;
	// Release the sub-image via the CPU interface; that fires our
	// wgpu_UnmakeImageFileEx which cleans the GPU per-image side-table
	// entry.
	if( v->surface ) {
		// An image with sub-images still alive is only marked IF_FLAG_FREE and
		// stays linked under the root until its last child goes; hide it so
		// the walker stops drawing the closed frame meanwhile.
		v->surface->flags |= IF_FLAG_HIDDEN;
		PIMAGE_INTERFACE pii = webgpu_image_get_cpu();
		if( pii && pii->_UnmakeImageFileEx )
			pii->_UnmakeImageFileEx( v->surface DBG_SRC );
		v->surface = NULL;
	}
	v->valid = FALSE;
	Release( v );
}

// ----------------------------------------------------------------------
// Geometry.
// ----------------------------------------------------------------------

void CPROC wgpu_GetDisplayPosition( PRENDERER r, int32_t *x, int32_t *y,
                                     uint32_t *w, uint32_t *h )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( !v ) return;
	if( x ) *x = v->x;
	if( y ) *y = v->y;
	if( w ) *w = v->w;
	if( h ) *h = v->h;
}

void CPROC wgpu_MoveDisplay( PRENDERER r, int32_t x, int32_t y )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( !v || !v->surface ) return;
	v->x = x; v->y = y;
	v->surface->real_x = x; v->surface->real_y = y;
	// No dirty: vertices are window-local, so the walker just writes a new
	// mvp into the image's Draw uniform on the next pass.
}

void CPROC wgpu_MoveDisplayRel( PRENDERER r, int32_t dx, int32_t dy )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( !v ) return;
	wgpu_MoveDisplay( r, v->x + dx, v->y + dy );
}

void CPROC wgpu_SizeDisplay( PRENDERER r, uint32_t w, uint32_t h )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( !v || !v->surface ) return;
	v->w = w; v->h = h;
	// The sub-image's effective dimensions follow.
	v->surface->real_width  = w;
	v->surface->real_height = h;
	webgpu_image_mark_dirty( v->surface );
	v->redraw_wanted = TRUE;   // layout depends on size; PSI must repaint
}

void CPROC wgpu_MoveSizeDisplay( PRENDERER r, int32_t x, int32_t y, int32_t w, int32_t h )
{
	wgpu_MoveDisplay( r, x, y );
	wgpu_SizeDisplay( r, (uint32_t)w, (uint32_t)h );
}

Image CPROC wgpu_GetDisplayImage( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = V( r );
	return v ? v->surface : NULL;
}

// ----------------------------------------------------------------------
// Update / redraw bookkeeping. PSI calls these to request a redraw of
// (a portion of) its display; on our path that translates to "mark the
// retained bundle dirty so the walker re-records on next frame."
// ----------------------------------------------------------------------

void CPROC wgpu_UpdateDisplayPortionEx( PRENDERER r, int32_t x, int32_t y,
                                         uint32_t w, uint32_t h DBG_PASS )
{
	(void)x; (void)y; (void)w; (void)h;
	struct webgpu_virtual_renderer *v = V( r );
	if( v && v->surface )
		webgpu_image_mark_dirty( v->surface );
}

void CPROC wgpu_UpdateDisplayEx( PRENDERER r DBG_PASS )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( v && v->surface )
		webgpu_image_mark_dirty( v->surface );
}

void CPROC wgpu_MarkDisplayUpdated( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( v && v->surface )
		webgpu_image_mark_dirty( v->surface );
}

// PSI asks for its redraw callback to be run. Deferred, not called inline:
// PSI issues this from inside its own drawing and event paths, and the
// callback would re-enter it. webgpu_render_run_pending_redraws() runs it
// at the start of the next surface pass, before the bundles are walked, so
// whatever it draws is recorded and shown that same frame.
void CPROC wgpu_Redraw( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = find_virtual( r );
	if( v ) v->redraw_wanted = TRUE;
}

// view = [R | t], column-major: cam = R*world + t, world = R^T (cam - t).
static void world_to_cam( const float *m, const float w[3], float c[3], int point )
{
	for( int i = 0; i < 3; i++ )
		c[i] = m[i]*w[0] + m[4+i]*w[1] + m[8+i]*w[2] + ( point ? m[12+i] : 0.0f );
}
static void cam_to_world( const float *m, const float c[3], float w[3], int point )
{
	float d[3];
	for( int i = 0; i < 3; i++ ) d[i] = c[i] - ( point ? m[12+i] : 0.0f );
	for( int j = 0; j < 3; j++ )
		w[j] = m[j*4+0]*d[0] + m[j*4+1]*d[1] + m[j*4+2]*d[2];
}

// Cast the stored mouse ray through the current camera. A captured panel
// (button held) takes it even off its surface; otherwise the nearest hit.
// When the target changes, the panel left gets one last event at the ray's
// projection onto its plane (outside it) so PSI sees the mouse leave.
// `force` sends even if nothing changed (a real mouse event).
// Returns the panel that got the event, or NULL.
static struct webgpu_virtual_renderer *ray_cast( int force )
{
	if( !g_ray_valid || !l.world_camera_valid_ ) return NULL;
	float origin[3], dir[3];
	cam_to_world( l.world_view_, g_ray_origin, origin, 1 );
	cam_to_world( l.world_view_, g_ray_dir,    dir,    0 );
	uint32_t b = g_ray_b;

	struct webgpu_virtual_renderer *hit = NULL;
	float hx = 0, hy = 0;
	if( g_ray_captured ) {
		if( !pose_ray_to_pixel( &g_ray_captured->pose, origin, dir, &hx, &hy, NULL ) )
			return g_ray_captured;   // parallel/behind: keep capture, send nothing
		hit = g_ray_captured;
	} else {
		float best_t = 0;
		for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next ) {
			if( !v->valid || !v->visible || !v->world || v->culled || !v->mouse_cb ) continue;
			float x, y, t;
			if( !pose_ray_to_pixel( &v->pose, origin, dir, &x, &y, &t ) ) continue;
			if( x < 0 || y < 0 || x >= (float)v->w || y >= (float)v->h ) continue;
			if( !hit || t < best_t ) { hit = v; best_t = t; hx = x; hy = y; }
		}
	}

	// Left a panel: tell it, with coords off its surface.
	struct webgpu_virtual_renderer *last = g_ray_last;
	if( last && last != hit ) {
		g_ray_last = NULL;
		float lx, ly;
		if( last->valid && last->mouse_cb
		 && pose_ray_to_pixel( &last->pose, origin, dir, &lx, &ly, NULL ) )
			last->mouse_cb( last->mouse_psv, (int32_t)floorf( lx ), (int32_t)floorf( ly ), b );
	}
	if( !hit ) return NULL;

	int32_t ix = (int32_t)floorf( hx ), iy = (int32_t)floorf( hy );
	if( !force && hit == last && ix == g_ray_x && iy == g_ray_y )
		return hit;   // nothing changed
	g_ray_last = hit; g_ray_x = ix; g_ray_y = iy;
	g_last_mouse_x = ix; g_last_mouse_y = iy; g_last_mouse_b = b;
	if( hit->mouse_cb ) hit->mouse_cb( hit->mouse_psv, ix, iy, b );
	return hit;
}

// Default far limit for world panels, world units; 0 = no limit. A panel's
// own max_dist (setPose's 4th argument) overrides it.
static float world_max_dist_default( void )
{
	static int loaded;
	static float d;
	if( !loaded ) {
		loaded = 1;
		d = (float)SACK_GetProfileInt( GetProgramName(),
		        "SACK/Image Library/WebGPU/World panel max distance", 0 );
	}
	return d;
}

// Per frame, before redraws / ray / draw: mark world panels culled when past
// their far limit or entirely outside the view frustum (all four corners
// beyond the same clip plane).
static void update_world_culling( void )
{
	float cam[3];
	if( !webgpu_image_world_camera_pos( cam ) ) return;
	float pv[16];
	{	// proj * view, column-major
		const float *a = l.world_proj_, *b = l.world_view_;
		for( int c = 0; c < 4; c++ )
			for( int r = 0; r < 4; r++ )
				pv[c*4+r] = a[0*4+r]*b[c*4+0] + a[1*4+r]*b[c*4+1]
				          + a[2*4+r]*b[c*4+2] + a[3*4+r]*b[c*4+3];
	}
	float def = world_max_dist_default();
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next ) {
		if( !v->world ) { v->culled = FALSE; continue; }
		// Corners: pixel -> pose -> world.
		float wc[4][3];
		float px[4] = { 0, (float)v->w, 0, (float)v->w };
		float py[4] = { 0, 0, (float)v->h, (float)v->h };
		for( int i = 0; i < 4; i++ ) {
			float local[3] = { px[i] * v->pose.scale, -py[i] * v->pose.scale, 0 };
			pose_r3_apply( v->pose.r, local, wc[i] );
			for( int k = 0; k < 3; k++ ) wc[i][k] += v->pose.p[k];
		}
		LOGICAL cull = FALSE;
		float md = v->max_dist > 0 ? v->max_dist : def;
		if( md > 0 ) {
			// Distance to the nearest corner -- close enough to the nearest
			// point for a far limit, and never culls a panel you stand by.
			float best = -1;
			for( int i = 0; i < 4; i++ ) {
				float dx = wc[i][0]-cam[0], dy = wc[i][1]-cam[1], dz = wc[i][2]-cam[2];
				float d2 = dx*dx + dy*dy + dz*dz;
				if( best < 0 || d2 < best ) best = d2;
			}
			if( best > md * md ) cull = TRUE;
		}
		if( !cull ) {
			// Frustum: outcode per corner; culled if they share a bit.
			unsigned all = 0x3F;
			for( int i = 0; i < 4; i++ ) {
				float c[4];
				for( int r = 0; r < 4; r++ )
					c[r] = pv[0*4+r]*wc[i][0] + pv[1*4+r]*wc[i][1] + pv[2*4+r]*wc[i][2] + pv[12+r];
				unsigned code = 0;
				if( c[0] < -c[3] ) code |= 1;
				if( c[0] >  c[3] ) code |= 2;
				if( c[1] < -c[3] ) code |= 4;
				if( c[1] >  c[3] ) code |= 8;
				if( c[2] <  0    ) code |= 16;   // WebGPU depth 0..w
				if( c[2] >  c[3] ) code |= 32;
				all &= code;
			}
			if( all ) cull = TRUE;
		}
		v->culled = cull;
	}
}

void webgpu_render_run_pending_redraws( void )
{
	// Input queued by the window thread is delivered here, on the JS thread,
	// so PSI only ever runs on one thread.
	::drain_input();
	update_world_culling();
	// First, so a repaint the move asks for is drawn this frame.
	ray_cast( 0 );
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next ) {
		if( !v->redraw_wanted || !v->valid || !v->visible || !v->redraw_cb ) continue;
		if( v->world && v->culled ) continue;   // stays wanted until visible
		v->redraw_wanted = FALSE;   // cleared first: the callback may ask again
		v->redraw_cb( v->redraw_psv, (PRENDERER)v );
	}
}

// ----------------------------------------------------------------------
// Event callback storage.
// ----------------------------------------------------------------------

void CPROC wgpu_SetCloseHandler   ( PRENDERER r, CloseCallback     cb, uintptr_t psv )
{ struct webgpu_virtual_renderer *v = V( r ); if( v ) { v->close_cb     = cb; v->close_psv     = psv; } }

void CPROC wgpu_SetMouseHandler   ( PRENDERER r, MouseCallback     cb, uintptr_t psv )
{ struct webgpu_virtual_renderer *v = V( r ); if( v ) { v->mouse_cb     = cb; v->mouse_psv     = psv; } }

void CPROC wgpu_SetRedrawHandler  ( PRENDERER r, RedrawCallback    cb, uintptr_t psv )
{ struct webgpu_virtual_renderer *v = V( r ); if( v ) { v->redraw_cb    = cb; v->redraw_psv    = psv; } }

void CPROC wgpu_SetKeyboardHandler( PRENDERER r, KeyProc           cb, uintptr_t psv )
{ struct webgpu_virtual_renderer *v = V( r ); if( v ) { v->key_cb       = cb; v->key_psv       = psv; } }

void CPROC wgpu_SetLoseFocusHandler( PRENDERER r, LoseFocusCallback cb, uintptr_t psv )
{ struct webgpu_virtual_renderer *v = V( r ); if( v ) { v->losefocus_cb = cb; v->losefocus_psv = psv; } }

// ----------------------------------------------------------------------
// State queries / visibility.
// ----------------------------------------------------------------------

LOGICAL CPROC wgpu_HasFocus( PRENDERER r )
{
	// The panel that last took a press (set_focus).
	return ( g_focus && (void *)g_focus == (void *)r ) ? TRUE : FALSE;
}

LOGICAL CPROC wgpu_DisplayIsValid( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = V( r );
	return v && v->valid;
}

void CPROC wgpu_HideDisplay( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( v ) {
		v->visible = FALSE;
		if( v->surface ) {
			v->surface->flags |= IF_FLAG_HIDDEN;
			webgpu_image_mark_dirty( v->surface );
		}
	}
}

void CPROC wgpu_RestoreDisplay( PRENDERER r )
{
	struct webgpu_virtual_renderer *v = V( r );
	if( v ) {
		v->visible = TRUE;
		v->redraw_wanted = TRUE;
		if( v->surface ) {
			v->surface->flags &= ~IF_FLAG_HIDDEN;
			webgpu_image_mark_dirty( v->surface );
		}
	}
}

// ----------------------------------------------------------------------
// Mouse pointer.
// ----------------------------------------------------------------------

void CPROC wgpu_GetMousePosition( int32_t *x, int32_t *y )
{
	if( x ) *x = g_last_mouse_x;
	if( y ) *y = g_last_mouse_y;
}

void CPROC wgpu_GetDisplaySize( uint32_t *w, uint32_t *h )
{
	if( w ) *w = l.surface_w_;
	if( h ) *h = l.surface_h_;
}

// ----------------------------------------------------------------------
// World pass: every posed panel, back-to-front by distance from the camera
// to the panel's centre. No depth writes (see make_depth_stencil_state),
// so this order is what makes overlapping panels composite correctly.
// ----------------------------------------------------------------------

static void panel_centre( const struct webgpu_virtual_renderer *v, float out[3] )
{
	// Centre in pixels -> pose space (y down = world -y) -> world.
	float half[3] = { 0.5f * v->w * v->pose.scale, -0.5f * v->h * v->pose.scale, 0.0f };
	pose_r3_apply( v->pose.r, half, out );
	for( int i = 0; i < 3; i++ ) out[i] += v->pose.p[i];
}

void webgpu_render_draw_world( WGPURenderPassEncoder pass )
{
	float cam[3];
	static int logged_nocam;
	if( !webgpu_image_world_camera_pos( cam ) ) {
		if( !logged_nocam++ ) lprintf( "webgpu.render: world pass skipped -- no camera (setWorldCamera)" );
		return;
	}
	struct item { struct webgpu_virtual_renderer *v; float d2; };
	struct item items[64];   // panels in the scene; more are skipped (logged)
	int n = 0;
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next ) {
		if( !v->valid || !v->visible || !v->world || v->culled || !v->surface ) continue;
		if( n == 64 ) { lprintf( "imglib-webgpu: >64 world panels; extras not drawn" ); break; }
		float c[3];
		panel_centre( v, c );
		float dx = c[0] - cam[0], dy = c[1] - cam[1], dz = c[2] - cam[2];
		items[n].v  = v;
		items[n].d2 = dx*dx + dy*dy + dz*dz;
		n++;
	}
	// Insertion sort, far first -- n is small.
	for( int i = 1; i < n; i++ ) {
		struct item t = items[i];
		int j = i - 1;
		while( j >= 0 && items[j].d2 < t.d2 ) { items[j+1] = items[j]; j--; }
		items[j+1] = t;
	}
	for( int i = 0; i < n; i++ )
		webgpu_image_draw_posed( pass, items[i].v->surface, &items[i].v->pose );
}

// ----------------------------------------------------------------------
// Pose. Six floats + scale; see pose.h. Exposed with C linkage for the JS
// binding / sack_render_module. Setting a pose doesn't dirty the bundle --
// it only changes the matrix the walker writes (the walker re-records once
// when the panel switches between the HUD and world pipelines).
// ----------------------------------------------------------------------

IMAGE_NAMESPACE_END

// Is `r` a webgpu.render virtual renderer? Lets callers holding a bare
// PRENDERER (RenderObject::setRenderer) pick the matching interface.
extern "C" int webgpu_render_is_virtual( void *r )
{
	using namespace sack::image;
	return find_virtual( r ) ? 1 : 0;
}

// p == NULL && rot == NULL returns the panel to the HUD. Returns 0 if `r`
// isn't a webgpu.render virtual renderer.
extern "C" int webgpu_render_set_pose( void *r, const float p[3], const float rot[3], float scale )
{
	using namespace sack::image;
	struct webgpu_virtual_renderer *v = find_virtual( r );
	if( !v ) return 0;
	for( int i = 0; i < 3; i++ ) {
		v->pose.p[i] = p   ? p[i]   : 0.0f;
		v->pose.r[i] = rot ? rot[i] : 0.0f;
	}
	v->pose.scale = scale > 0 ? scale : 1.0f;
	v->world = ( p || rot ) ? TRUE : FALSE;
	if( v->surface ) {
		struct webgpu_per_image *pi = webgpu_per_image_get( v->surface );
		if( pi ) pi->world_ = v->world ? 1 : 0;
	}
	if( !v->world && g_ray_captured == v )
		g_ray_captured = NULL;
	if( v->world && g_hud_captured == v )
		g_hud_captured = NULL;
	return 1;
}

// Far limit for one world panel, world units; 0 = the global default
// (SACK/Image Library/WebGPU/World panel max distance; itself 0 = none).
extern "C" int webgpu_render_set_max_distance( void *r, float d )
{
	using namespace sack::image;
	struct webgpu_virtual_renderer *v = find_virtual( r );
	if( !v ) return 0;
	v->max_dist = d > 0 ? d : 0;
	return 1;
}

// Returns 1 if posed (outputs filled), 0 if on the HUD or not ours.
extern "C" int webgpu_render_get_pose( void *r, float p[3], float rot[3], float *scale )
{
	using namespace sack::image;
	struct webgpu_virtual_renderer *v = find_virtual( r );
	if( !v ) return 0;
	for( int i = 0; i < 3; i++ ) {
		if( p )   p[i]   = v->pose.p[i];
		if( rot ) rot[i] = v->pose.r[i];
	}
	if( scale ) *scale = v->pose.scale;
	return v->world ? 1 : 0;
}

// World-space mouse: a ray (e.g. three.js Raycaster.ray, already in world
// space) hits the nearest posed panel; the hit becomes a window pixel and
// goes to PSI's ordinary mouse callback. While a button is held the panel
// that took the press keeps the mouse (coords may fall outside it), the
// same capture rule as puregl2's OpenGLMouse. Returns non-zero if a panel
// consumed the event.
extern "C" int webgpu_render_dispatch_ray( const float origin[3], const float dir[3], uint32_t b )
{
	using namespace sack::image;
	if( !l.world_camera_valid_ ) return 0;
	// Store the ray in camera space (= the screen position); ray_cast and the
	// per-frame re-cast take it back through whatever the camera is then.
	world_to_cam( l.world_view_, origin, g_ray_origin, 1 );
	world_to_cam( l.world_view_, dir,    g_ray_dir,    0 );
	g_ray_b = b;
	g_ray_valid = 1;
	// A real mouse event: always delivered. A release still goes to the
	// captured panel (capture cleared after).
	struct webgpu_virtual_renderer *hit = ray_cast( 1 );
	if( MAKE_SOMEBUTTONS( b ) ) {
		if( hit ) {
			if( !g_ray_captured ) g_ray_captured = hit;
			set_focus( hit );
		}
		// A press that misses every world panel takes focus off a world
		// panel (HUD focus is dispatch_mouse's business).
		else if( g_focus && g_focus->world )
			set_focus( NULL );
	} else
		g_ray_captured = NULL;
	return hit ? 1 : 0;
}

IMAGE_NAMESPACE

// ----------------------------------------------------------------------
// External dispatchers — called by sack_render_module.cc's doMouse /
// doKey / doRedraw before its own JS-side callback fires. Returns
// non-zero if a virtual renderer consumed the event.
// ----------------------------------------------------------------------

IMAGE_NAMESPACE_END

// ----------------------------------------------------------------------
// Input marshalling. Mouse and key events arrive on SACK's window thread,
// but PSI repaints inside its mouse/key/focus handlers -- and the JS thread
// is meanwhile running PSI redraws and recording/submitting bundles. Two
// threads in PSI and imglib at once crashed both ways (glyph plot into an
// image being resized; submit of a destroyed buffer). So the window thread
// only hit-tests (to answer "consumed?" for vidlib) and queues the event;
// the JS thread delivers it at the start of the next pass
// (webgpu_render_run_pending_redraws).
// ----------------------------------------------------------------------
struct queued_input { uint8_t key; int32_t x, y; uint32_t b; char text[16]; };

// Key text is read on the window thread when the key arrives (it depends on
// live keyboard state: shift, dead keys, layout) and handed back through
// GetKeyText while that key is being delivered on the JS thread.
extern "C" const TEXTCHAR *webgpu_os_key_text( int key );
static uint32_t    g_delivering_key;
static const char *g_delivering_text;
extern "C" const char *webgpu_render_delivering_key_text( int key )
{
	return ( g_delivering_text && (uint32_t)key == g_delivering_key ) ? g_delivering_text : NULL;
}
#define INPUT_QUEUE_SIZE 256
static struct queued_input g_inq[INPUT_QUEUE_SIZE];
static uint32_t g_inq_head, g_inq_tail;   // head = next write, tail = next read
static uint32_t g_inq_lock;

static void inq_push( const struct queued_input &e )
{
	while( LockedExchange( &g_inq_lock, 1 ) ) Relinquish();
	uint32_t next = ( g_inq_head + 1 ) % INPUT_QUEUE_SIZE;
	if( next == g_inq_tail ) {
		// Full: a stalled render loop. Collapse a move onto the newest event
		// rather than drop a button change.
		uint32_t last = ( g_inq_head + INPUT_QUEUE_SIZE - 1 ) % INPUT_QUEUE_SIZE;
		if( !e.key && !g_inq[last].key && g_inq[last].b == e.b )
			g_inq[last] = e;
		g_inq_lock = 0;
		return;
	}
	// Consecutive moves with the same buttons collapse into one.
	if( !e.key && g_inq_head != g_inq_tail ) {
		uint32_t last = ( g_inq_head + INPUT_QUEUE_SIZE - 1 ) % INPUT_QUEUE_SIZE;
		if( !g_inq[last].key && g_inq[last].b == e.b ) {
			g_inq[last] = e;
			g_inq_lock = 0;
			return;
		}
	}
	g_inq[g_inq_head] = e;
	g_inq_head = next;
	g_inq_lock = 0;
}

static int deliver_mouse( int32_t x, int32_t y, uint32_t b );
static int deliver_key( uint32_t key );

static void drain_input( void )
{
	for( ;; ) {
		struct queued_input e;
		while( LockedExchange( &g_inq_lock, 1 ) ) Relinquish();
		if( g_inq_tail == g_inq_head ) { g_inq_lock = 0; return; }
		e = g_inq[g_inq_tail];
		g_inq_tail = ( g_inq_tail + 1 ) % INPUT_QUEUE_SIZE;
		g_inq_lock = 0;
		if( e.key ) {
			g_delivering_key = e.b; g_delivering_text = e.text;
			deliver_key( e.b );
			g_delivering_text = NULL;
		}
		else        deliver_mouse( e.x, e.y, e.b );
	}
}

// Window thread. Consumed = the cursor is over a HUD panel (PSI frames are
// opaque, so the host shouldn't also act on the click).
extern "C" int webgpu_render_dispatch_mouse( int32_t x, int32_t y, uint32_t b )
{
	using namespace sack::image;
	int hit = g_hud_captured ? 1 : 0;   // a drag in progress stays consumed
	// ...and a host drag crossing a panel stays the host's.
	int host = g_host_captured && MAKE_SOMEBUTTONS( b );
	for( struct webgpu_virtual_renderer *v = g_virtual_list; !hit && !host && v; v = v->next ) {
		if( !v->valid || !v->visible || !v->mouse_cb || v->world ) continue;
		if( x < v->x || y < v->y ) continue;
		if( x >= v->x + (int32_t)v->w || y >= v->y + (int32_t)v->h ) continue;
		hit = 1;
		break;
	}
	struct queued_input e = { 0, x, y, b, {0} };
	// Misses are queued too: a press outside every panel moves focus off.
	inq_push( e );
	return hit;
}

// Window thread: the host window lost OS focus. The OS drops its button state
// then without sending a release, and with a transparent host the next events
// may never come (the cursor is over nothing), so a held capture or a PSI drag
// would outlive the release. Queue a no-buttons event at the last position:
// it goes through the same path as a real release and clears all of it.
extern "C" void webgpu_render_release_mouse( void )
{
	using namespace sack::image;
	struct queued_input e = { 0, g_last_mouse_x, g_last_mouse_y, 0, {0} };
	inq_push( e );
}

// Window thread. Consumed = a panel has keyboard focus.
extern "C" int webgpu_render_dispatch_key( uint32_t key )
{
	using namespace sack::image;
	struct webgpu_virtual_renderer *v = g_focus;
	if( !v || !v->valid || !v->visible || !v->key_cb )
		return 0;
	struct queued_input e = { 1, 0, 0, key, {0} };
	const TEXTCHAR *t = webgpu_os_key_text( (int)key );
	if( t ) StrCpyEx( e.text, t, sizeof( e.text ) );
	inq_push( e );
	return 1;
}

// JS thread (from drain_input): the original synchronous dispatch.
static int deliver_mouse( int32_t x, int32_t y, uint32_t b )
{
	using namespace sack::image;
	uint32_t was = g_last_mouse_b;
	g_last_mouse_x = x; g_last_mouse_y = y; g_last_mouse_b = b;
	int consumed = 0;
	LOGICAL down = MAKE_SOMEBUTTONS( b ) ? TRUE : FALSE;
	LOGICAL pressed = down && !MAKE_SOMEBUTTONS( was );
	// A HUD panel that took the press keeps the mouse until every button is
	// up, so a drag that passes over (or behind) another panel stays with it.
	if( g_hud_captured ) {
		struct webgpu_virtual_renderer *v = g_hud_captured;
		if( !down ) g_hud_captured = NULL;
		if( v->valid && v->visible && v->mouse_cb ) {
			v->mouse_cb( v->mouse_psv, x - v->x, y - v->y, b );
			return 1;
		}
	}
	// A press that landed outside every panel belongs to the host until all
	// buttons are up: dragging into a panel must not hand it a held button.
	if( g_host_captured ) {
		if( !down ) g_host_captured = 0;
		else return 0;
	}
	struct webgpu_virtual_renderer *took = NULL;
	// Head of g_virtual_list is the top of the HUD stack (drawn last).
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next ) {
		if( !v->valid || !v->visible || !v->mouse_cb ) continue;
		if( v->world ) continue;   // posed panels take the mouse via dispatch_ray
		// Hit test: cursor inside the virtual renderer's host-space rect.
		if( x < v->x || y < v->y ) continue;
		if( x >= v->x + (int32_t)v->w || y >= v->y + (int32_t)v->h ) continue;
		// Translate to renderer-local coords for the callback.
		int32_t lx = x - v->x;
		int32_t ly = y - v->y;
		took = v;   // a press inside a panel focuses it, consumed or not
		if( pressed ) {
			raise_virtual( v );
			g_hud_captured = v;
		}
		v->mouse_cb( v->mouse_psv, lx, ly, b );
		// Panels are opaque: the topmost one under the cursor gets the event
		// and nothing below it does, whatever the callback returned.
		consumed = 1;
		break;
	}
	if( pressed && !took )
		g_host_captured = 1;
	// A press inside a HUD panel focuses it; a press anywhere else returns
	// keys to the host (unless a world panel takes it via dispatch_ray).
	// The ray dispatch (JS, after this) decides focus for world panels, so
	// a miss here leaves a focused world panel alone -- otherwise every
	// click on one would bounce its focus off and back on.
	if( down && ( took || !g_focus || !g_focus->world ) )
		set_focus( took );
	return consumed;
}

static int deliver_key( uint32_t key )
{
	using namespace sack::image;
	struct webgpu_virtual_renderer *v = g_focus;
	if( !v || !v->valid || !v->visible || !v->key_cb )
		return 0;
	return v->key_cb( v->key_psv, key ) ? 1 : 0;
}

extern "C" void webgpu_render_dispatch_redraw( void )
{
	using namespace sack::image;
	for( struct webgpu_virtual_renderer *v = g_virtual_list; v; v = v->next ) {
		if( !v->valid || !v->visible || !v->redraw_cb ) continue;
		v->redraw_cb( v->redraw_psv, (PRENDERER)v );
	}
}
