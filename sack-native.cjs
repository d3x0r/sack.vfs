"use strict";

// Finding the built addon: which of the two addons this package is, and which
// configuration to take it from.  This was written out at length in vfs_module.cjs, and a
// second time in vfs_ivm.mjs before that file was dropped.

// The gui build is the same source tree under a different package name; build.mjs decides
// which one it is building by reading package.json, so read the same thing here rather
// than guessing from what happens to be on disk.  An install of the gui package has no
// sack_vfs.node to find, and this is how we know not to go looking for one first.
const GUI_PACKAGE = "@d3x0r/sack-gui";

// Which addon to try, best first; the other is still tried, as a tree can have both built.
function addonOrder() {
	let gui = false;
	try {
		gui = require( "./package.json" ).name === GUI_PACKAGE;
	} catch( err ) {
		// No package.json to read: an install that filtered it out, or a bundler that
		// did not keep it.  Try the vfs addon first, as this did before it read the
		// name at all; a gui install then finds its addon on the second pass instead
		// of not being looked for at all.
	}
	return gui ? [ true, false ] : [ false, true ];
}

// Which configurations to try, best first.
function configOrder() {
	if( process.platform === 'browser' ) // electron, which ships release built
		return [ "Release", "RelWithDebInfo", "Debug" ];
	if( process.platform !== 'win32' )
		return [ "RelWithDebInfo", "Debug", "Release" ];
	// On windows the addon and node itself have to agree about the C runtime -- there
	// were node and CRT versions where a debug addon in a release node did not survive
	// being loaded, which is why node itself used to be rebuilt as Debug to use one -- so
	// node's own configuration is what the order is built from, and a mismatched build is
	// a last resort rather than, as it long was, the first thing tried.
	return process.config.target_defaults.default_configuration === 'Debug'
		? [ "Debug", "RelWithDebInfo", "Release" ]
		: [ "RelWithDebInfo", "Release", "Debug" ];
}

// The GUI build needs its dlls and plugins found, and only on windows.  Each attempt
// builds on the PATH as it was, so several attempts cannot stack up on each other.
const basePath = ( process.platform === "win32" ) ? process.env.PATH : null;
function addGuiPath( config ) {
	if( !basePath ) return;
	// Prepended, not appended: these directories have to win over anything
	// already on PATH. The GUI addon loads its own d3dcompiler and SACK
	// plugins, and a system copy earlier in the search order gets picked up
	// instead -- which fails at runtime, far from here.
	//
	// Note every separator is "\\": a single backslash in a JS string is an
	// escape, so "\build" is a backspace followed by "uild", "\bin" is a
	// backspace followed by "in", and "\share\SACK\plugins" silently loses
	// its separators entirely to become "shareSACKplugins".
	process.env.PATH = __dirname + "\\build\\" + config + "\\bin"
		+ ";" + __dirname + "\\build\\" + config + "\\share\\SACK\\plugins"
		+ ";" + basePath;
}

// Returns { sack, isGUI }; throws if nothing loaded, naming the configurations tried.
function loadNative() {
	const errors = [];
	const configs = configOrder();
	for( const gui of addonOrder() ) {
		for( const config of configs ) {
			try {
				if( gui ) addGuiPath( config );
				return { sack: require( "./build/" + config + "/"
						+ ( gui ? "sack_gui.node" : "sack_vfs.node" ) )
					, isGUI: gui };
			} catch( err ) {
				errors.push( err );
			}
		}
	}
	// If a host has put a log() in scope, let it have the errors before we throw.
	if( "undefined" !== typeof log ) log( errors.join( ',' ) );
	throw new Error( require( 'util' ).format( "Failed to match configuration:"
		, process.config.target_defaults.default_configuration
		, "\n", errors.join( ',' ) ) );
}

module.exports = exports = loadNative;
exports.loadNative = loadNative;
