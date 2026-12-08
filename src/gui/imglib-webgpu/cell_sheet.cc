// sack-gui imglib-webgpu -- fixed-cell glyph sheet.
//
// A font rendered into a uniform grid: every glyph in a cell of the same
// size (widest ASCII advance x font height), so a glyph's place on the sheet
// is just its slot number -- (slot % cols, slot / cols) * cell. A shader
// drawing a character grid (console / tile layer) indexes the sheet directly;
// there is no per-glyph UV table to pass.
//
// Slots: 0..127 are ASCII by identity (32..126 pre-rendered, the rest blank).
// Other code points get the next free slot the first time they are asked
// for; the rune -> slot map lives here. Capacity is fixed at creation so the
// texture (and any bind group holding it) never changes: a full sheet hands
// back '?' for new code points.
//
// Glyphs are drawn white on transparent with the CPU font renderer into a
// CPU image (each into a sub-image of its own cell, so an oversize glyph is
// clipped rather than spilling into a neighbour), and each new cell is
// uploaded on its own. Colour comes from the shader; the sheet carries
// coverage in alpha. Byte order therefore doesn't matter.

#include "local.h"

IMAGE_NAMESPACE

struct webgpu_cell_sheet {
	uint32_t    refs;
	SFTFont     font;
	uint32_t    cell_w, cell_h;
	uint32_t    cols, rows, capacity;
	Image       cpu;          // cols*cell_w x rows*cell_h
	WGPUTexture tex;
	WGPUTextureView view;
	// rune -> slot, open addressing; key 0 = empty (rune 0 is never stored)
	uint32_t   *keys, *vals, hash_size;
	uint32_t    next;         // next free slot for non-ASCII
};

static size_t utf8_encode( uint32_t c, char out[4] )
{
	if( c < 0x80 )    { out[0] = (char)c; return 1; }
	if( c < 0x800 )   { out[0] = (char)( 0xC0 | ( c >> 6 ) ); out[1] = (char)( 0x80 | ( c & 0x3F ) ); return 2; }
	if( c < 0x10000 ) { out[0] = (char)( 0xE0 | ( c >> 12 ) ); out[1] = (char)( 0x80 | ( ( c >> 6 ) & 0x3F ) );
	                    out[2] = (char)( 0x80 | ( c & 0x3F ) ); return 3; }
	out[0] = (char)( 0xF0 | ( c >> 18 ) ); out[1] = (char)( 0x80 | ( ( c >> 12 ) & 0x3F ) );
	out[2] = (char)( 0x80 | ( ( c >> 6 ) & 0x3F ) ); out[3] = (char)( 0x80 | ( c & 0x3F ) ); return 4;
}

// Render one glyph into its cell and upload just that cell.
static void render_slot( struct webgpu_cell_sheet *s, uint32_t slot, uint32_t rune )
{
	PIMAGE_INTERFACE cpu = webgpu_image_get_cpu();
	if( !cpu ) return;
	int32_t x = (int32_t)( ( slot % s->cols ) * s->cell_w );
	int32_t y = (int32_t)( ( slot / s->cols ) * s->cell_h );
	Image cell = cpu->_MakeSubImageEx( s->cpu, x, y, s->cell_w, s->cell_h DBG_SRC );
	if( !cell ) return;
	cpu->_BlatColor( cell, 0, 0, s->cell_w, s->cell_h, 0 );
	char u[4];
	size_t n = utf8_encode( rune, u );
	cpu->_PutStringFontEx( cell, 0, 0, (int32_t)s->cell_h, 0xFFFFFFFF, 0, u, n, s->font );
	cpu->_UnmakeImageFileEx( cell DBG_SRC );

	// Copy the cell out top-down (the pixmap may be stored bottom-up).
	uint32_t *tmp = (uint32_t *)AllocateEx( (size_t)s->cell_w * s->cell_h * 4 DBG_SRC );
	const CDATA *pix = (const CDATA * )s->cpu->image;
	uint32_t H = (uint32_t)s->cpu->real_height;
	int inverted = ( s->cpu->flags & IF_FLAG_INVERTED ) ? 1 : 0;
	for( uint32_t r = 0; r < s->cell_h; r++ ) {
		uint32_t vy  = (uint32_t)y + r;
		uint32_t row = inverted ? ( H - 1 - vy ) : vy;
		MemCpy( tmp + (size_t)r * s->cell_w, pix + (size_t)row * s->cpu->pwidth + x, s->cell_w * 4 );
	}
	WGPUTexelCopyTextureInfo dst = {};
	dst.texture  = s->tex;
	dst.origin.x = (uint32_t)x;
	dst.origin.y = (uint32_t)y;
	dst.aspect   = WGPUTextureAspect_All;
	WGPUTexelCopyBufferLayout layout = {};
	layout.bytesPerRow  = s->cell_w * 4;
	layout.rowsPerImage = s->cell_h;
	WGPUExtent3D ext = { s->cell_w, s->cell_h, 1 };
	wgpuQueueWriteTexture( l.queue_, &dst, tmp, (size_t)s->cell_w * s->cell_h * 4, &layout, &ext );
	Release( tmp );
}

struct webgpu_cell_sheet *webgpu_cell_sheet_create( SFTFont font, uint32_t capacity )
{
	PIMAGE_INTERFACE cpu = webgpu_image_get_cpu();
	if( !cpu || !webgpu_image_ensure_init() || !l.device_ )
		return NULL;
	if( !font ) font = cpu->_GetDefaultFont();
	if( !capacity ) capacity = 4096;
	if( capacity < 128 ) capacity = 128;

	// Cell: widest printable-ASCII advance, font height.
	uint32_t cw = 1, ch = cpu->_GetFontHeight( font );
	for( uint32_t c = 32; c < 127; c++ ) {
		char s1[1] = { (char)c };
		uint32_t w = 0, h = 0;
		cpu->_GetStringSizeFontEx( s1, 1, &w, &h, font );
		if( w > cw ) cw = w;
		if( h > ch ) ch = h;
	}
	// A font that measures nothing (failed load, bad saved data) would give
	// 1x1 cells -- a console a few pixels across. Refuse it.
	if( ch < 2 || cw < 2 )
		return NULL;

	// Up to 256 columns, no wider than 8192; rows to hold the capacity,
	// no taller than 8192 (capacity shrinks to fit).
	uint32_t cols = 8192 / cw;
	if( cols > 256 ) cols = 256;
	if( cols < 1 ) cols = 1;
	uint32_t max_rows = 8192 / ch;
	uint32_t rows = ( capacity + cols - 1 ) / cols;
	if( rows > max_rows ) rows = max_rows;
	capacity = rows * cols;

	struct webgpu_cell_sheet *s = (struct webgpu_cell_sheet *)AllocateEx( sizeof( *s ) DBG_SRC );
	MemSet( s, 0, sizeof( *s ) );
	s->refs = 1;
	s->font = font;
	s->cell_w = cw; s->cell_h = ch;
	s->cols = cols; s->rows = rows; s->capacity = capacity;
	s->cpu = cpu->_MakeImageFileEx( cols * cw, rows * ch DBG_SRC );
	if( !s->cpu ) { Release( s ); return NULL; }
	cpu->_BlatColor( s->cpu, 0, 0, cols * cw, rows * ch, 0 );

	WGPUTextureDescriptor td = {};
	td.usage         = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
	td.dimension     = WGPUTextureDimension_2D;
	td.size.width    = cols * cw;
	td.size.height   = rows * ch;
	td.size.depthOrArrayLayers = 1;
	td.format        = WGPUTextureFormat_BGRA8Unorm;   // alpha is what's used
	td.mipLevelCount = 1;
	td.sampleCount   = 1;
	s->tex  = wgpuDeviceCreateTexture( l.device_, &td );   // zero-initialised
	s->view = wgpuTextureCreateView( s->tex, NULL );

	s->hash_size = 1;
	while( s->hash_size < capacity * 2 ) s->hash_size <<= 1;
	s->keys = (uint32_t *)AllocateEx( s->hash_size * 4 DBG_SRC );
	s->vals = (uint32_t *)AllocateEx( s->hash_size * 4 DBG_SRC );
	MemSet( s->keys, 0, s->hash_size * 4 );
	s->next = 128;

	for( uint32_t c = 32; c < 127; c++ )
		render_slot( s, c, c );
	return s;
}

void webgpu_cell_sheet_addref( struct webgpu_cell_sheet *s )
{
	if( s ) LockedIncrement( &s->refs );
}

void webgpu_cell_sheet_release( struct webgpu_cell_sheet *s )
{
	if( !s || LockedDecrement( &s->refs ) ) return;
	PIMAGE_INTERFACE cpu = webgpu_image_get_cpu();
	if( s->view ) wgpuTextureViewRelease( s->view );
	if( s->tex )  wgpuTextureRelease( s->tex );
	if( s->cpu && cpu ) cpu->_UnmakeImageFileEx( s->cpu DBG_SRC );
	Release( s->keys );
	Release( s->vals );
	Release( s );
}

uint32_t webgpu_cell_sheet_slot( struct webgpu_cell_sheet *s, uint32_t rune )
{
	if( !s ) return 0;
	if( rune < 128 ) return rune;
	uint32_t mask = s->hash_size - 1;
	uint32_t h = ( rune * 2654435761u ) & mask;
	while( s->keys[h] ) {
		if( s->keys[h] == rune ) return s->vals[h];
		h = ( h + 1 ) & mask;
	}
	if( s->next >= s->capacity )
		return '?';   // full
	uint32_t slot = s->next++;
	s->keys[h] = rune;
	s->vals[h] = slot;
	render_slot( s, slot, rune );
	return slot;
}

void webgpu_cell_sheet_info( struct webgpu_cell_sheet *s, uint32_t *cell_w, uint32_t *cell_h,
                             uint32_t *cols, uint32_t *rows, uint32_t *capacity, uint32_t *used )
{
	if( !s ) return;
	if( cell_w )   *cell_w   = s->cell_w;
	if( cell_h )   *cell_h   = s->cell_h;
	if( cols )     *cols     = s->cols;
	if( rows )     *rows     = s->rows;
	if( capacity ) *capacity = s->capacity;
	if( used )     *used     = s->next;
}

WGPUTextureView webgpu_cell_sheet_view( struct webgpu_cell_sheet *s )
{
	return s ? s->view : NULL;
}

Image webgpu_cell_sheet_image( struct webgpu_cell_sheet *s )
{
	return s ? s->cpu : NULL;
}

IMAGE_NAMESPACE_END
