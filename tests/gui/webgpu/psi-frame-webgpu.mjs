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
import * as THREE from 'three/webgpu';

const canvas = document.createElement( "canvas", { width: 1280, height: 720 } );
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
const grid = new THREE.GridHelper( 10, 10, 0x8888ff, 0x444466 );
grid.position.y = -1.5;
scene.add( grid );
scene.add( new THREE.AxesHelper( 2 ) );

// ---- PSI frames (only after the canvas is configured: they need the surface)

// 1. HUD frame.
let hudClicks = 0;
const hud = sack.PSI.Frame( "HUD frame", 40, 40, 300, 120 );
const hudLabel = hud.Control( "TextControl", "clicks: 0", 10, 50, 280, 20 );
const hudButton = hud.Control( "Button", "Click me (HUD)", 10, 10, 160, 28 );
hudButton.on( "click", () => {
	hudLabel.text = "clicks: " + ( ++hudClicks );
	console.log( "HUD button clicked", hudClicks );
} );
hud.show();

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
	const nav = e.b & ( 2 | 4 );
	if( nav ) {
		if( dragging ) {
			const dx = e.x - lastX, dy = e.y - lastY;
			if( e.b & 4 ) dist = Math.max( 1, dist + dy * 0.02 );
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
	if( e.b ) console.log( used ? "panel took" : "scene", e.x, e.y, e.b );
} );

// ---- frame loop ----------------------------------------------------------
const timer = new THREE.Timer();
function animate() {
	requestAnimationFrame( animate );
	timer.update();
	const t = timer.getElapsed();

	cube.rotation.x += 0.01;
	cube.rotation.y += 0.01;

	// Swing the panel about the world Y axis through its top-left corner.
	worldRenderer.setPose( panelPos, [ 0, Math.sin( t * 0.5 ) * 0.6, 0 ], SCALE );

	// Hand the camera to the driver before rendering; the world pass draws
	// at the end of three's pass.
	camera.updateMatrixWorld();
	camera.matrixWorldInverse.copy( camera.matrixWorld ).invert();
	ctx.setWorldCamera( camera.projectionMatrix.elements, camera.matrixWorldInverse.elements );

	renderer.render( scene, camera );
}
animate();
canvas.show();
