// PSI frames on the webgpu surface -- one on the HUD, one posed in the 3D scene.
//
// Needs nodeapp.interface.conf in this folder to set
//   SACK/PSI/Render Interface = webgpu.render
//   SACK/PSI/Image Interface  = webgpu.image
// (read once when sack-gui loads; equivalently sack.DB.so( ... ) before it).
//
// What to look for:
//   1. HUD frame, top-left: a button and a label. Clicking the button bumps
//      the count -- PSI drew it (bundles), got the click (doMouse dispatch),
//      and repainted (deferred Redraw).
//   2. World frame: a panel tilted in the scene, swinging slowly about Y. The
//      cube sits in front of its middle, so the cube must HIDE part of the
//      panel (depth test against three's buffer). Its button is clickable
//      through the 3D ray (ctx.dispatchRay); hits are logged.
//   3. Clicking empty space is NOT consumed (logged as "scene").
//
// Run:  node --import sack.vfs/import psi-frame-webgpu.mjs   (from this folder)

import "./shell/document.mjs"
import { sack } from "@d3x0r/sack-gui"
import { CellConsole } from "@d3x0r/sack-gui/cell-console"
import { TextScreen } from "@d3x0r/sack-gui/tui"
import * as THREE from 'three/webgpu';

const canvas = document.createElement( "canvas", { width: 1920, height: 1080 } );
const { ctx, device } = await canvas.configured;

// ---- three.js scene ------------------------------------------------------
// DIRECT = the canvas pass is the scene pass (linear output, no tone mapping,
// no antialias: our HUD bundles are single-sample). Default false: three's
// offscreen path, where world panels go into its scene pass instead.
const DIRECT = false;
const scene  = new THREE.Scene();
const camera = new THREE.PerspectiveCamera( 75, window.innerWidth / window.innerHeight, 0.1, 1000 );
camera.position.z = 5;

const renderer = new THREE.WebGPURenderer( { domElement: canvas, context: ctx, device, antialias: !DIRECT } );
await renderer.init( { device, context: ctx } );
renderer.setClearColor( 0x000000, 0.25 );
// three's defaults (sRGB output, antialias): the scene renders into an
// offscreen float MSAA target and a copy pass reaches the canvas. World
// panels draw into the scene pass (the driver picks it up at its end and
// matches its format / sample count); the HUD goes on the canvas pass.
if( DIRECT ) {
	renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
	renderer.toneMapping = THREE.NoToneMapping;
}
// Our bundles must match three's depth attachment -- and world panels test
// against it.
ctx.setSurfaceDepthFormat( 'depth24plus' );
renderer.setSize( window.innerWidth, window.innerHeight );
document.body.appendChild( renderer.domElement );

const cube = new THREE.Mesh( new THREE.BoxGeometry( 1, 1, 1 ),
                             new THREE.MeshStandardMaterial( { color: 0x00ff00 } ) );
scene.add( cube );
const light = new THREE.PointLight( 0xffffff, 4, 50 );
light.position.set( 0, 0, 3 );
scene.add( light );
// Fixed reference so orbiting reads as the camera moving, not the cube turning.
const grid_helper = new THREE.GridHelper( 10, 10, 0x8888ff, 0x444466 );
grid_helper.position.y = -1.5;
scene.add( grid_helper );
scene.add( new THREE.AxesHelper( 2 ) );

// ---- PSI frames (only after the canvas is configured: they need the surface)

// A custom-shader op: one quad, our fragment code. Its uniform is rewritten
// every frame (animate()) without the control repainting -- the bundle reads
// the buffer each frame.
const plasma = new sack.ImageShader( `
struct U { time : f32, p0 : f32, p1 : f32, p2 : f32, };
@group(2) @binding(0) var<uniform> u : U;
fn shade( in : CustomIn ) -> vec4<f32> {
	let p = in.uv * 6.0;
	let t = u.time;
	let v = 0.25 * ( sin( p.x + t ) + sin( p.y * 1.3 - t * 0.7 )
	               + sin( ( p.x + p.y ) * 0.7 + t * 1.3 )
	               + sin( length( p - vec2<f32>( 3.0 ) ) * 1.5 - t * 2.0 ) );
	let a = 3.14159 * v;
	return vec4<f32>( 0.5 + 0.5 * sin( a ), 0.5 + 0.5 * sin( a + 2.094 ),
	                  0.5 + 0.5 * sin( a + 4.189 ), 1.0 );
}`, { uniformSize: 16 } );
const plasmaU = new Float32Array( 4 );
sack.PSI.Registration( {
	name: "plasma",
	width: 100, height: 100,
	border: 0,
	create() { return true; },
	draw( image ) {
		image.drawShader( plasma, 0, 0, image.width, image.height );
		return true;
	},
} );

// 1. HUD frame.
let hudClicks = 0;
const hud = sack.PSI.Frame( "HUD frame", 40, 40, 300, 120 );
const hudLabel = hud.Control( "TextControl", "clicks: 0", 10, 50, 280, 20 );
const hudButton = hud.Control( "Button", "Click me (HUD)", 10, 10, 160, 28 );
hudButton.on( "click", () => {
	hudLabel.text = "clicks: " + ( ++hudClicks );
	console.log( "HUD button clicked", hudClicks );
} );
hud.Control( "plasma", 180, 10, 110, 70 );
hud.show();

const loadedFont = sack.Image.Font.load( "webgpu.font" )
// The picked font goes to the console (1c): it re-maps its cells to a sheet
// in the new font; onChange (below) resizes and repaints its control.
sack.Image.Font.dialog( (font)=>{
		console.log( "font dialog ->", font );
		if( !font ) return;   // cancelled
		font.save( "webgpu.font" );
		con.setFont( font );
	} );
//sack.PSI.


// 1b. Fixed-cell glyph sheet, shown through a grid shader: slots 0..159,
// 16 per row, each cell read straight from the sheet texture. ASCII is
// slots 32..126; the non-ASCII below land in 128.. as they're first used.
const sheet = new sack.CellSheet();
const extra = sheet.slots( "äöüß€£✓→←↑↓★☺日本語" );
console.log( "cell sheet", sheet.cellWidth, "x", sheet.cellHeight, "cols", sheet.cols,
             "rows", sheet.rows, "capacity", sheet.capacity, "used", sheet.used, "extra", extra );
const grid = new sack.ImageShader( `
struct U { cell : vec2<f32>, cols : f32, p0 : f32, };
@group(2) @binding(0) var<uniform> u : U;
@group(2) @binding(2) var sheet : texture_2d<f32>;
fn shade( in : CustomIn ) -> vec4<f32> {
	let g = in.uv * vec2<f32>( 16.0, 10.0 );
	let cell = floor( g );
	let f = g - cell;
	let slot = u32( cell.y ) * 16u + u32( cell.x );
	let cols = u32( u.cols );
	let base = vec2<f32>( f32( slot % cols ), f32( slot / cols ) ) * u.cell;
	let a = textureLoad( sheet, vec2<i32>( base + f * u.cell ), 0 ).a;
	return mix( vec4<f32>( 0.05, 0.05, 0.12, 1.0 ), vec4<f32>( 1.0, 1.0, 0.6, 1.0 ), a );
}`, { uniformSize: 16, sheet } );
grid.writeUniform( new Float32Array( [ sheet.cellWidth, sheet.cellHeight, sheet.cols, 0 ] ) );
sack.PSI.Registration( {
	name: "sheet grid",
	width: 100, height: 100,
	border: 0,
	create() { return true; },
	draw( image ) {
		image.drawShader( grid, 0, 0, image.width, image.height );
		return true;
	},
} );
const gridW = 16 * sheet.cellWidth, gridH = 10 * sheet.cellHeight;
const sheetFrame = sack.PSI.Frame( "Cell sheet", 40, 180, gridW + 20, gridH + 50 );
sheetFrame.Control( "sheet grid", 10, 10, gridW, gridH );
sheetFrame.show();

// 1c. Cell console: one shader quad over a storage buffer of cell words.
// Text changes are buffer writes -- the control never repaints for them.
// The console hosts a TUI screen: text windows with borders, titles,
// shadows, scrollback, z-order, mouse (drag a window by its top edge) and
// keys to the selected window.
const con = new CellConsole( { cols: 60, rows: 20, ...( loadedFont ? { font: loadedFont } : { sheet } ) } );
const screen = new TextScreen( con, { fill: "░", fillFg: 1, fillBg: 0 } );
const K = sack.PSI.keys;
con.setFont( loadedFont );

// Log: 200 lines of scrollback behind a 8-line view; PgUp/PgDn/arrows scroll it.
const log = screen.open( { x: 1, y: 1, width: 36, height: 10, dataHeight: 200, title: "log",
                           border: true, shadow: true, fg: 7, bg: 1, cursor: false } );
log.write( "\x1b[1;33mTUI\x1b[0;37;44m on CellConsole " + con.cols + "x" + con.rows + "\n" );
log.write( "\x1b[32mgreen \x1b[31mred \x1b[30;47mblack-on-grey\x1b[37;44m\n" );
log.write( "unicode: äöüß €£ ✓→←↑↓★☺\n" );
log.onKey = ( e ) => {
	if( e.code === K.PGUP ) log.pageUp();
	else if( e.code === K.PGDN ) log.pageDown();
	else if( e.code === K.UP ) log.scrollUp();
	else if( e.code === K.DOWN ) log.scrollDown();
	else return false;
};
log.onMouse = ( x, y, b ) => { if( b & 1 ) log.writeln( `\x1b[36mclick at ${ x },${ y }\x1b[37m` ); };

// Input: a line editor; Enter sends the line to the log.
const input = screen.open( { x: 20, y: 12, width: 38, height: 5, title: "type here",
                             border: "double", shadow: true, fg: 15, bg: 6, borderFg: 14 } );
let line = "";
input.write( "> " );
input.onKey = ( e ) => {
	if( e.code === K.ENTER ) {
		log.writeln( "\x1b[1;37m" + line + "\x1b[0;37;44m" );
		line = ""; input.write( "\n> " );
	} else if( e.code === K.BACKSPACE ) {
		if( line.length ) { line = [ ...line ].slice( 0, -1 ).join( "" ); input.write( "\b \b" ); }
	} else if( e.code === K.ESCAPE ) input.sendToBack();
	else if( e.text && e.text >= " " ) { line += e.text; input.write( e.text ); }
	else return false;
};

// A small one to show icons: click its title to drag, F2 iconifies it.
const note = screen.open( { x: 40, y: 2, width: 18, height: 6, title: "note", border: true, fg: 0, bg: 7, borderBg: 7, borderFg: 0 } );
note.write( "Drag by the top\nedge. Esc sends\n'type here' back.\nF2: icon this." );
note.onKey = ( e ) => { if( e.code === K.F2 ) note.icon(); else return false; };

sack.PSI.Registration( {
	name: "cell console",
	width: 100, height: 100,
	border: 0,
	create() { return true; },
	draw( image ) { con.draw( image, 0, 0, image.width, image.height ); return true; },
	// Control-local pixels -> cells (0,0 = upper left), routed to windows.
	mouse( e ) { screen.mouse( e ); return true; },
	key( e ) {
		if( process.env.KEY_DEBUG ) console.log( "console key", e, "selected:", screen.selected?.title );
		return screen.key( e ) ? 1 : 0;
	},
} );
const conFrame = sack.PSI.Frame( "Console", 360, 40, con.width + 30, con.height + 50 );
const conControl = conFrame.Control( "cell console", 10, 10, con.width, con.height );
conFrame.show();
// After a font change: the cell size may differ, and the control's recorded
// draw still names the old shader -- resize, then repaint.
con.onChange = () => {
	conFrame.size = { width: con.width + 30, height: con.height + 50 };
	conControl.size = { width: con.width, height: con.height };
	conControl.redraw();
};
let ticks = 0;
setInterval( () => {
	log.write( `\x1b[${ 90 + ( ticks % 8 ) }mtick ${ ++ticks }\x1b[37m  ` );
	if( ticks % 4 === 0 ) log.write( "\n" );   // scrolls once the bottom of the plane is reached
}, 2000 );

// 2. World frame -- same PSI, then posed into 3-space.
let worldClicks = 0;
const PANEL_W = 320, PANEL_H = 200;
const SCALE = 0.01;                       // world units per pixel: 3.2 x 2.0
const world = sack.PSI.Frame( "World frame", 0, 0, PANEL_W, PANEL_H );
const worldLabel = world.Control( "TextControl", "world clicks: 0", 10, 60, 300, 20 );
const worldButton = world.Control( "Button", "Click me (3D)", 10, 10, 160, 32 );
worldButton.on( "click", () => {
	worldLabel.text = "world clicks: " + ( ++worldClicks );
	console.log( "WORLD button clicked", worldClicks );
} );
world.font = loadedFont;
world.Control( "plasma", 180, 10, 130, 150 );
world.show();

const worldRenderer = world.renderer;
// Top-left corner of the panel; it extends +x and -y from here. z = -0.5 puts
// it behind the cube (which spans z -0.5..0.5), centred on it.
const panelPos = [ -PANEL_W * SCALE / 2, PANEL_H * SCALE / 2, -0.5 ];
if( !worldRenderer.setPose( panelPos, [ 0, 0, 0 ], SCALE ) )
	console.log( "setPose failed -- the frame is not on webgpu.render. Check the",
	             "SACK/PSI/Render Interface option in nodeapp.interface.conf." );

// ---- mouse: world panels via the camera ray ------------------------------
// HUD panels get the mouse natively (doMouse); world panels need the ray.
const raycaster = new THREE.Raycaster();
const ndc = new THREE.Vector2();
// Navigation: right-drag orbits the origin, middle-drag (or shift+right)
// dollies. Left button stays with the panels.
let yaw = 0, pitch = 0, dist = 5, lastX = 0, lastY = 0, dragging = 0;
function placeCamera() {
	camera.position.set( dist * Math.sin( yaw ) * Math.cos( pitch ),
	                     dist * Math.sin( pitch ),
	                     dist * Math.cos( yaw ) * Math.cos( pitch ) );
	camera.lookAt( 0, 0, 0 );
}
placeCamera();
canvas.on( "mouse", ( e ) => {
	// sack MK_ bits: left 0x01, right 0x02, middle 0x10.
	const nav = e.b & ( 0x02 | 0x10 );
	if( nav ) {
		if( dragging ) {
			const dx = e.x - lastX, dy = e.y - lastY;
			if( e.b & 0x10 ) dist = Math.max( 1, dist + dy * 0.02 );
			else {
				yaw -= dx * 0.005;
				pitch = Math.max( -1.5, Math.min( 1.5, pitch + dy * 0.005 ) );
			}
			placeCamera();
		}
		dragging = 1; lastX = e.x; lastY = e.y;
		return;
	}
	dragging = 0;
	ndc.set( ( e.x / window.innerWidth ) * 2 - 1, -( e.y / window.innerHeight ) * 2 + 1 );
	raycaster.setFromCamera( ndc, camera );
	const used = ctx.dispatchRay( raycaster.ray.origin.toArray(),
	                              raycaster.ray.direction.toArray(), e.b );
	//if( e.b ) console.log( used ? "panel took" : "scene", e.x, e.y, e.b );
	return used;
} );

// ---- frame loop ----------------------------------------------------------
const timer = new THREE.Timer();
function animate() {
	requestAnimationFrame( animate );
	timer.update();
	const t = timer.getElapsed();

	plasmaU[0] = t;
	plasma.writeUniform( plasmaU );

	cube.rotation.x += 0.01;
	cube.rotation.y += 0.01;

	// Swing the panel about the world Y axis through its top-left corner.
	// 4th arg: far limit -- middle-drag back past ~10 units and the panel
	// stops drawing (and taking the mouse).
	worldRenderer.setPose( panelPos, [ 0, Math.sin( t * 0.5 ) * 0.6, 0 ], SCALE, 10 );

	// Hand the camera to the driver before rendering; the world pass draws
	// at the end of three's pass.
	camera.updateMatrixWorld();
	camera.matrixWorldInverse.copy( camera.matrixWorld ).invert();
	ctx.setWorldCamera( camera.projectionMatrix.elements, camera.matrixWorldInverse.elements );

	renderer.render( scene, camera );
}
animate();
canvas.show();
