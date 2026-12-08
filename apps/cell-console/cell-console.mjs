// CellConsole -- a fixed-cell text grid drawn by one custom shader.
//
// The whole console is one quad: the shader finds which cell a pixel is in,
// reads that cell's word from a storage buffer, and samples the glyph from a
// CellSheet. Text is never rasterized per frame and never goes through the
// image layer's PutString; changing text is a buffer write, not a repaint.
//
// Cell word (u32):  bits 0..15 sheet slot | 16..23 fg index | 24..31 bg index
// Storage buffer:   [ palette: 256 x u32 0xAARRGGBB ][ cells: cols*rows x u32 ]
// Uniform:          cell size (px), sheet columns, console cols, rows
//
// Updates are whole-buffer: every change marks the console dirty and the
// buffer goes to the GPU once, on the next microtask (or flush()). Scrolling
// is a copyWithin on the CPU mirror -- no ring buffer.
//
//   import { CellConsole } from "@d3x0r/sack-gui/cell-console";
//   const con = new CellConsole( { cols: 80, rows: 25, font } );
//   con.write( "hello \x1b[31mred\x1b[0m world\n" );   // or con.color = 0x0C
//   con.put( 0, 5, "at a spot", 14, 1 );
//   // in a PSI control's draw( image ):  con.draw( image, 0, 0 );

import sack from "../../vfs_module.mjs";

const WGSL = `
// cursor: cell index, or >= cols*rows for none. cstyle: 0 block (swaps fg/bg),
// 1 underline, 2 bar. cshow: 0 off (hidden or the off phase of a blink).
struct U { cell : vec2<f32>, sheet_cols : u32, cols : u32, rows : u32, cursor : u32, cstyle : u32, cshow : u32, };
@group(2) @binding(0) var<uniform> u : U;
@group(2) @binding(1) var<storage, read> buf : array<u32>;
@group(2) @binding(2) var sheet : texture_2d<f32>;

fn unpack( c : u32 ) -> vec4<f32> {
	return vec4<f32>( f32( ( c >> 16u ) & 0xFFu ), f32( ( c >> 8u ) & 0xFFu ),
	                  f32( c & 0xFFu ), f32( ( c >> 24u ) & 0xFFu ) ) / 255.0;
}

fn shade( in : CustomIn ) -> vec4<f32> {
	let g    = in.uv * vec2<f32>( f32( u.cols ), f32( u.rows ) );
	let cell = min( vec2<u32>( floor( g ) ), vec2<u32>( u.cols - 1u, u.rows - 1u ) );
	let word = buf[ 256u + cell.y * u.cols + cell.x ];
	let slot = word & 0xFFFFu;
	var fg   = unpack( buf[ ( word >> 16u ) & 0xFFu ] );
	var bg   = unpack( buf[ ( word >> 24u ) & 0xFFu ] );
	// Whole texels: the glyph is read exactly, never filtered.
	let inCell = min( floor( fract( g ) * u.cell ), u.cell - vec2<f32>( 1.0 ) );
	let base   = vec2<f32>( f32( slot % u.sheet_cols ), f32( slot / u.sheet_cols ) ) * u.cell;
	let a      = textureLoad( sheet, vec2<i32>( base + inCell ), 0 ).a;
	if( u.cshow != 0u && cell.y * u.cols + cell.x == u.cursor ) {
		if( u.cstyle == 0u ) { let t = fg; fg = bg; bg = t; fg.a = 1.0; }
		else if( ( u.cstyle == 1u && inCell.y >= u.cell.y - 2.0 )
		      || ( u.cstyle == 2u && inCell.x < 2.0 ) ) { return vec4<f32>( fg.rgb, 1.0 ); }
	}
	return mix( bg, fg, a * fg.a );
}`;

// The 16 classic console colours (VGA order), then a 6x6x6 cube and a grey
// ramp -- the xterm 256 layout, so SGR 38;5;n / 48;5;n index it directly.
function defaultPalette() {
	const p = new Uint32Array( 256 );
	const vga = [ 0x000000, 0xAA0000, 0x00AA00, 0xAA5500, 0x0000AA, 0xAA00AA, 0x00AAAA, 0xAAAAAA,
	              0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF ];
	for( let i = 0; i < 16; i++ ) p[i] = 0xFF000000 | vga[i];
	const lv = [ 0, 95, 135, 175, 215, 255 ];
	for( let i = 0; i < 216; i++ ) {
		const r = lv[ ( i / 36 ) | 0 ], g = lv[ ( ( i / 6 ) | 0 ) % 6 ], b = lv[ i % 6 ];
		p[16 + i] = ( 0xFF000000 | ( r << 16 ) | ( g << 8 ) | b ) >>> 0;
	}
	for( let i = 0; i < 24; i++ ) {
		const v = 8 + i * 10;
		p[232 + i] = ( 0xFF000000 | ( v << 16 ) | ( v << 8 ) | v ) >>> 0;
	}
	return p;
}

// SGR colour numbers 30..37 / 40..47 are in ANSI order (R=1, G=2, B=4); the
// palette's first 16 are VGA order (B=1, G=2, R=4).
const ANSI_TO_VGA = [ 0, 4, 2, 6, 1, 5, 3, 7 ];

// SGR (ESC[...m) parameters applied to anything with fg/bg colour indices:
// 0 reset, 1/22 bright on/off, 30-37/90-97, 40-47/100-107, 38;5;n / 48;5;n,
// 39, 49. Shared with the TUI windows.
export function applySGR( st, params ) {
	const p = params.length ? params.split( ";" ).map( Number ) : [ 0 ];
	for( let i = 0; i < p.length; i++ ) {
		const v = p[i];
		if( v === 0 ) { st.fg = 7; st.bg = 0; }
		else if( v === 1 ) { if( st.fg < 8 ) st.fg += 8; }
		else if( v === 22 ) { if( st.fg >= 8 && st.fg < 16 ) st.fg -= 8; }
		else if( v >= 30 && v <= 37 ) st.fg = ANSI_TO_VGA[v - 30];
		else if( v >= 90 && v <= 97 ) st.fg = ANSI_TO_VGA[v - 90] + 8;
		else if( v >= 40 && v <= 47 ) st.bg = ANSI_TO_VGA[v - 40];
		else if( v >= 100 && v <= 107 ) st.bg = ANSI_TO_VGA[v - 100] + 8;
		else if( v === 39 ) st.fg = 7;
		else if( v === 49 ) st.bg = 0;
		else if( ( v === 38 || v === 48 ) && p[i + 1] === 5 && i + 2 < p.length ) {
			if( v === 38 ) st.fg = p[i + 2] & 255; else st.bg = p[i + 2] & 255;
			i += 2;
		}
	}
}

export class CellConsole {
	#sheet; #shader; #words; #pal; #buf; #dirty = false;
	#esc = null;   // partial escape sequence carried between write() calls

	cols; rows;
	fg = 7; bg = 0;        // current colour indices

	// Cursor: 0-based, upper left is 0,0 (ANSI's 1,1). x may equal cols --
	// the pending-wrap column after writing the last cell -- and is drawn at
	// the last column then.
	#cx = 0; #cy = 0;
	get x() { return this.#cx; }
	set x( v ) { this.#cx = v; this.#cursorMoved(); }
	get y() { return this.#cy; }
	set y( v ) { this.#cy = v; this.#cursorMoved(); }
	#saved = [ 0, 0 ];
	#ub = new ArrayBuffer( 32 );
	#udirty = false;
	#cursorVisible = true;
	#cursorStyle = 0;      // 0 block, 1 underline, 2 bar
	#blink = 0;            // ms per phase; 0 = steady
	#blinkTimer = null;
	#blinkOn = true;

	// Cell-space mouse: the last draw() rect maps pixels to cells.
	#drawn = { x: 0, y: 0, w: 0, h: 0 };
	#mouse = { x: -1, y: -1, b: 0 };
	onMouse = null;        // ( cx, cy, buttons, console ) => {}  on a change of cell or buttons

	#runes = new Map();   // sheet slot -> code point, for slots >= 128 (re-mapping on a font change)
	#capacity;
	onChange = null;      // ( console ) => {}  after setFont: size may differ, the control must repaint

	constructor( opts = {} ) {
		this.cols = opts.cols || 80;
		this.rows = opts.rows || 25;
		this.#capacity = opts.capacity;
		this.onChange = opts.onChange || null;
		this.onMouse  = opts.onMouse || null;
		if( "cursorStyle" in opts ) this.#cursorStyle = opts.cursorStyle;
		if( "cursorVisible" in opts ) this.#cursorVisible = !!opts.cursorVisible;
		const n = this.cols * this.rows;
		this.#buf   = new Uint32Array( 256 + n );
		this.#pal   = this.#buf.subarray( 0, 256 );
		this.#words = this.#buf.subarray( 256 );
		this.#pal.set( opts.palette || defaultPalette() );
		this.#bind( opts.sheet || this.#makeSheet( opts.font ) );
		this.clear();
		this.cursorBlink = opts.cursorBlink ?? 500;
	}

	// ---- cursor ----------------------------------------------------------
	get cursorVisible() { return this.#cursorVisible; }
	set cursorVisible( v ) { this.#cursorVisible = !!v; this.#uTouch(); }
	get cursorStyle() { return this.#cursorStyle; }
	set cursorStyle( v ) { this.#cursorStyle = v | 0; this.#uTouch(); }
	// Blink half-period in ms; 0 = steady. The blink only rewrites the
	// uniform -- no repaint of the control is involved.
	get cursorBlink() { return this.#blink; }
	set cursorBlink( ms ) {
		this.#blink = ms | 0;
		if( this.#blinkTimer ) { clearInterval( this.#blinkTimer ); this.#blinkTimer = null; }
		this.#blinkOn = true;
		if( this.#blink > 0 ) {
			this.#blinkTimer = setInterval( () => { this.#blinkOn = !this.#blinkOn; this.#writeUniform(); }, this.#blink );
			this.#blinkTimer.unref?.();
		}
		this.#uTouch();
	}
	// Move the cursor (0-based, clamped).
	gotoXY( x, y ) {
		this.#cx = Math.max( 0, Math.min( this.cols - 1, x | 0 ) );
		this.#cy = Math.max( 0, Math.min( this.rows - 1, y | 0 ) );
		this.#cursorMoved();
	}
	#cursorMoved() { this.#blinkOn = true; this.#uTouch(); }
	#uTouch() { this.#udirty = true; this.#touch(); }
	#writeUniform() {
		const f = new Float32Array( this.#ub ), w = new Uint32Array( this.#ub ), s = this.#sheet;
		f[0] = s.cellWidth; f[1] = s.cellHeight; w[2] = s.cols; w[3] = this.cols; w[4] = this.rows;
		const cx = Math.min( this.#cx, this.cols - 1 );
		w[5] = this.#cy * this.cols + cx;
		w[6] = this.#cursorStyle;
		w[7] = ( this.#cursorVisible && this.#blinkOn ) ? 1 : 0;
		this.#shader.writeUniform( this.#ub );
		this.#udirty = false;
	}

	// ---- mouse -----------------------------------------------------------
	// Pixel (in the coordinates draw() was given) -> cell, 0-based from the
	// upper left; null outside the grid.
	cellAt( px, py ) {
		const d = this.#drawn;
		if( !d.w || !d.h ) return null;
		const cx = Math.floor( ( px - d.x ) * this.cols / d.w );
		const cy = Math.floor( ( py - d.y ) * this.rows / d.h );
		if( cx < 0 || cy < 0 || cx >= this.cols || cy >= this.rows ) return null;
		return { x: cx, y: cy };
	}
	// Feed a control's mouse event (control-local pixels). Calls onMouse with
	// the cell when the cell or the buttons change; returns the cell or null.
	mouse( px, py, b ) {
		const c = this.cellAt( px, py );
		const cx = c ? c.x : -1, cy = c ? c.y : -1, m = this.#mouse;
		if( cx !== m.x || cy !== m.y || b !== m.b ) {
			m.x = cx; m.y = cy; m.b = b;
			if( this.onMouse ) this.onMouse( cx, cy, b, this );
		}
		return c;
	}

	// Stop the blink timer (the console can still be drawn).
	dispose() { this.cursorBlink = 0; }

	#makeSheet( font ) {
		return new sack.CellSheet( ...( font ? [ font ] : [] ),
		                           ...( this.#capacity ? [ this.#capacity ] : [] ) );
	}

	// The shader binds its sheet when it's created, so a new sheet means a
	// new shader.
	#bind( sheet ) {
		this.#sheet  = sheet;
		this.#shader = new sack.ImageShader( WGSL, { uniformSize: 32, storageSize: this.#buf.byteLength,
		                                             sheet } );
		this.#writeUniform();
		this.#dirty = false;
		this.#touch();
	}

	// Switch font (a sack.Image.Font) or sheet (a sack.CellSheet). The text,
	// colours and cursor stay; every cell is re-mapped to the new sheet's
	// slots. Cell size follows the font, so width/height may change --
	// onChange fires so the owner can resize and repaint its control (the
	// old shader is still in that control's recorded draw until it does).
	setFont( fontOrSheet ) {
		const sheet = ( fontOrSheet instanceof sack.CellSheet ) ? fontOrSheet : this.#makeSheet( fontOrSheet );
		const old = this.#runes;
		this.#runes = new Map();
		this.#sheet = sheet;
		const remap = new Map();
		const words = this.#words;
		for( let i = 0; i < words.length; i++ ) {
			const slot = words[i] & 0xFFFF;
			if( slot < 128 ) continue;   // ASCII is the same slot on every sheet
			let ns = remap.get( slot );
			if( ns === undefined ) {
				const cp = old.get( slot );
				ns = cp === undefined ? 63 /* ? */ : this.#slot( cp );
				remap.set( slot, ns );
			}
			words[i] = ( words[i] & 0xFFFF0000 ) | ns;
		}
		this.#bind( sheet );
		if( this.onChange ) this.onChange( this );
	}
	set font( f ) { this.setFont( f ); }

	// Slot lookups go through here so the slot -> code point map stays complete.
	#slot( ch ) {
		const cp = typeof ch === "number" ? ch : String( ch ).codePointAt( 0 );
		const s = this.#sheet.slot( cp );
		if( s >= 128 ) this.#runes.set( s, cp );
		return s;
	}
	#slots( text ) {
		const slots = this.#sheet.slots( text );
		let i = 0;
		for( const ch of text ) {
			if( slots[i] >= 128 ) this.#runes.set( slots[i], ch.codePointAt( 0 ) );
			i++;
		}
		return slots;
	}

	get sheet()  { return this.#sheet; }
	get shader() { return this.#shader; }
	get cellWidth()  { return this.#sheet.cellWidth; }
	get cellHeight() { return this.#sheet.cellHeight; }
	get width()  { return this.cols * this.#sheet.cellWidth; }    // pixels, at 1:1
	get height() { return this.rows * this.#sheet.cellHeight; }
	// Packed fg/bg, VGA style: low nibble fg, high nibble bg (0..15 only).
	get color() { return ( this.bg << 4 ) | this.fg; }
	set color( c ) { this.fg = c & 15; this.bg = ( c >> 4 ) & 15; }

	// Palette entry i as 0xAARRGGBB (alpha 0 = transparent: the scene shows through).
	setPalette( i, argb ) { this.#pal[i & 255] = argb >>> 0; this.#touch(); }
	getPalette( i ) { return this.#pal[i & 255]; }

	#word( slot, fg, bg ) { return ( slot & 0xFFFF ) | ( ( fg & 255 ) << 16 ) | ( ( bg & 255 ) << 24 ); }

	#touch() {
		if( this.#dirty ) return;
		this.#dirty = true;
		queueMicrotask( () => this.flush() );
	}

	// Send the buffer now (otherwise it goes on the next microtask).
	flush() {
		if( !this.#dirty ) return;
		this.#dirty = false;
		this.#shader.writeStorage( this.#buf );
		if( this.#udirty ) this.#writeUniform();
	}

	clear( fg = this.fg, bg = this.bg ) {
		this.#words.fill( this.#word( 32, fg, bg ) );
		this.x = this.y = 0;
		this.#touch();
	}

	// Write text at (x, y) without moving the cursor or interpreting control
	// characters. Clipped at the right edge.
	put( x, y, text, fg = this.fg, bg = this.bg ) {
		if( y < 0 || y >= this.rows ) return;
		const slots = this.#slots( String( text ) );
		let o = y * this.cols;
		for( let i = 0; i < slots.length; i++, x++ ) {
			if( x < 0 ) continue;
			if( x >= this.cols ) break;
			this.#words[o + x] = this.#word( slots[i], fg, bg );
		}
		this.#touch();
	}

	// One cell, by code point (or a one-character string). No cursor move.
	putCell( x, y, ch, fg = this.fg, bg = this.bg ) {
		if( x < 0 || y < 0 || x >= this.cols || y >= this.rows ) return;
		this.#words[y * this.cols + x] = this.#word( this.#slot( ch ), fg, bg );
		this.#touch();
	}

	// Change the colours of a rectangle, keeping its characters (shadows).
	recolor( x, y, w, h, fg, bg ) {
		const W = this.#words, C = this.cols;
		for( let r = Math.max( 0, y ); r < Math.min( this.rows, y + h ); r++ )
			for( let c = Math.max( 0, x ); c < Math.min( C, x + w ); c++ )
				W[r * C + c] = this.#word( W[r * C + c] & 0xFFFF, fg, bg );
		this.#touch();
	}

	// Fill a rectangle with one character.
	fill( x, y, w, h, ch = " ", fg = this.fg, bg = this.bg ) {
		const word = this.#word( this.#slot( ch ), fg, bg );
		for( let r = Math.max( 0, y ); r < Math.min( this.rows, y + h ); r++ ) {
			const o = r * this.cols;
			this.#words.fill( word, o + Math.max( 0, x ), o + Math.min( this.cols, x + w ) );
		}
		this.#touch();
	}

	// Scroll the whole grid up n lines; the new lines are blank in the current colours.
	scroll( n = 1 ) {
		if( n <= 0 ) return;
		const c = this.cols;
		if( n >= this.rows ) { this.#words.fill( this.#word( 32, this.fg, this.bg ) ); this.#touch(); return; }
		this.#words.copyWithin( 0, n * c );
		this.#words.fill( this.#word( 32, this.fg, this.bg ), ( this.rows - n ) * c );
		this.#touch();
	}

	// Terminal-style output at the cursor: \n \r \t \b, wrap, scroll, and the
	// SGR colour escapes (ESC[...m: 0, 1 bright, 30-37/90-97, 40-47/100-107,
	// 38;5;n / 48;5;n, 39, 49). Other escapes are swallowed.
	write( text ) {
		text = String( text );
		if( this.#esc !== null ) { text = this.#esc + text; this.#esc = null; }
		const slots = this.#slots( text );
		// slots[] is per code point; walk the string by code point alongside it.
		let si = 0;
		const cps = Array.from( text );
		for( let i = 0; i < cps.length; i++, si++ ) {
			const ch = cps[i];
			if( ch === "\x1b" ) {
				let j = i + 1;
				if( j >= cps.length ) { this.#esc = cps.slice( i ).join( "" ); break; }
				if( cps[j] === "[" ) {
					j++;
					while( j < cps.length && !/[@-~]/.test( cps[j] ) ) j++;
					if( j >= cps.length ) { this.#esc = cps.slice( i ).join( "" ); break; }
					this.#csi( cps.slice( i + 2, j ).join( "" ), cps[j] );
				} else if( cps[j] === "7" ) this.#saved = [ this.#cx, this.#cy ];
				else if( cps[j] === "8" ) this.gotoXY( ...this.#saved );
				si += j - i; i = j;
				continue;
			}
			if( ch === "\n" ) { this.x = 0; this.#lineFeed(); continue; }
			if( ch === "\r" ) { this.x = 0; continue; }
			if( ch === "\b" ) { if( this.x > 0 ) this.x--; continue; }
			if( ch === "\t" ) { this.x = Math.min( this.cols - 1, ( this.x + 8 ) & ~7 ); continue; }
			if( this.x >= this.cols ) { this.x = 0; this.#lineFeed(); }
			this.#words[this.y * this.cols + this.x] = this.#word( slots[si], this.fg, this.bg );
			this.x++;
		}
		this.#touch();
	}

	#lineFeed() {
		if( ++this.y >= this.rows ) { this.scroll( 1 ); this.y = this.rows - 1; }
	}

	// Control sequences (ESC [ params final). Coordinates in them are 1-based
	// as in ANSI; the API (gotoXY, put, cellAt) is 0-based.
	#csi( params, f ) {
		if( f === "m" ) return this.#sgr( params );
		if( params[0] === "?" ) {   // DEC private: ?25h / ?25l show/hide cursor
			if( params === "?25" && ( f === "h" || f === "l" ) ) this.cursorVisible = f === "h";
			return;
		}
		const p = params.length ? params.split( ";" ).map( v => v === "" ? NaN : Number( v ) ) : [];
		const n = ( i, d = 1 ) => Number.isFinite( p[i] ) && p[i] > 0 ? p[i] : d;
		const cx = Math.min( this.#cx, this.cols - 1 ), cy = this.#cy;
		const blank = this.#word( 32, this.fg, this.bg );
		const W = this.#words, C = this.cols;
		switch( f ) {
		case "A": this.gotoXY( cx, cy - n( 0 ) ); break;
		case "B": this.gotoXY( cx, cy + n( 0 ) ); break;
		case "C": this.gotoXY( cx + n( 0 ), cy ); break;
		case "D": this.gotoXY( cx - n( 0 ), cy ); break;
		case "E": this.gotoXY( 0, cy + n( 0 ) ); break;
		case "F": this.gotoXY( 0, cy - n( 0 ) ); break;
		case "G": this.gotoXY( n( 0 ) - 1, cy ); break;
		case "d": this.gotoXY( cx, n( 0 ) - 1 ); break;
		case "H": case "f": this.gotoXY( n( 1 ) - 1, n( 0 ) - 1 ); break;
		case "J": {   // erase in display: 0 to end, 1 to start, 2/3 all
			const m = p[0] || 0, at = cy * C + cx;
			if( m === 0 ) W.fill( blank, at );
			else if( m === 1 ) W.fill( blank, 0, at + 1 );
			else W.fill( blank );
			break;
		}
		case "K": {   // erase in line: 0 to end, 1 to start, 2 whole
			const m = p[0] || 0, o = cy * C;
			if( m === 0 ) W.fill( blank, o + cx, o + C );
			else if( m === 1 ) W.fill( blank, o, o + cx + 1 );
			else W.fill( blank, o, o + C );
			break;
		}
		case "S": this.scroll( n( 0 ) ); break;
		case "s": this.#saved = [ cx, cy ]; break;
		case "u": this.gotoXY( ...this.#saved ); break;
		}
	}

	#sgr( params ) { applySGR( this, params ); }

	// Draw into a sack.Image (a PSI control's surface, inside its draw()).
	// w/h default to 1:1 pixel size; other sizes scale the whole grid.
	draw( image, x = 0, y = 0, w = this.width, h = this.height ) {
		this.#drawn = { x, y, w, h };
		this.flush();
		image.drawShader( this.#shader, x, y, w, h );
	}
}

export default CellConsole;
