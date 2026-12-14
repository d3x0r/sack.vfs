"use strict";

// Finding the built addon was written out twice, once in vfs_module.cjs and once in
// vfs_ivm.mjs, in about seventy near-identical lines each.  This is that search, once.
//
// Everything it needs is handed in, so this module makes no assumptions about how it was
// itself loaded: `require` is the caller's own, which keeps "./build/..." and
// "./package.json" resolving relative to the caller exactly as they did when the code sat
// there, and `process` is the caller's too -- vfs_ivm.mjs runs where there may be no such
// global and supplies a stand in of its own.

// The gui build is the same source tree under a different package name; build.mjs decides
// which one it is building by reading package.json, so read the same thing here rather
// than guessing from what happens to be on disk.  An install of the gui package has no
// sack_vfs.node to find, and this is how we know not to go looking for one first.
const GUI_PACKAGE = "@d3x0r/sack-gui";

function addonOrder( req ) {
	let gui = false;
	try {
		gui = req( "./package.json" ).name === GUI_PACKAGE;
	} catch( err ) {
		// No package.json to read (some hosts cannot require one); fall back to trying
		// both, vfs first, which is what this did before it read the name at all.
	}
	// The other one is still tried afterwards: a tree can have both built.
	return gui ? [ true, false ] : [ false, true ];
}

// Which configurations to try, best first.
function configOrder( proc ) {
	if( proc.platform === 'browser' ) // electron, which ships release built
		return [ "Release", "RelWithDebInfo", "Debug" ];
	if( proc.platform !== 'win32' )
		return [ "RelWithDebInfo", "Debug", "Release" ];
	// On windows the addon and node itself have to agree about the C runtime -- there
	// were node and CRT versions where a debug addon in a release node did not survive
	// being loaded, which is why node itself used to be rebuilt as Debug to use one -- so
	// node's own configuration goes first here and a mismatched build is a last resort
	// rather than, as it used to be, the first thing tried.
	let debugNode = false;
	try {
		debugNode = proc.config.target_defaults.default_configuration === 'Debug';
	} catch( err ) {
		// No process.config at all: treat it as a release node, which it almost certainly
		// is, and let the Debug build be the last thing tried.
	}
	return debugNode
		? [ "Debug", "RelWithDebInfo", "Release" ]
		: [ "RelWithDebInfo", "Release", "Debug" ];
}

// One attempt, for one configuration of one of the two addons.
function attempt( state, config, gui ) {
	try {
		// Only the GUI build needs its dlls and plugins found, and only on windows,
		// where state.basePath is set.
		if( gui && state.basePath )
			state.process.env.PATH = state.basePath
				+ ";" + state.dirname + "\build\\" + config + "\bin"
				+ ";" + state.dirname + "\build\\" + config + "\share\SACK\plugins";
		state.sack = state.require( "./build/" + config + "/"
			+ ( gui ? "sack_gui.node" : "sack_vfs.node" ) );
		state.isGUI = gui;
	} catch( err ) {
		state.errors.push( err );
	}
}

// options.require  - the caller's require, used for "./build/...", "./package.json", "util"
// options.dirname  - the package directory ( the caller's __dirname )
// options.process  - the process object to read platform, config and env from
// options.onFail   - called with the collected errors before the throw, for a last log
// Returns { sack, isGUI, errors }; throws if no configuration matched, with the same
// message both entry points used to build for themselves.
function loadNative( options ) {
	const proc = options.process;
	const state = {
		require: options.require,
		dirname: options.dirname,
		process: proc,
		basePath: ( proc.platform === "win32" ) ? proc.env.PATH : null,
		sack: null,
		isGUI: false,
		errors: [],
	};
	const configs = configOrder( proc );
	for( const gui of addonOrder( state.require ) ) {
		for( const config of configs ) {
			attempt( state, config, gui );
			if( state.sack ) return { sack: state.sack, isGUI: state.isGUI
				, errors: state.errors };
		}
	}
	if( options.onFail ) options.onFail( state.errors );
	const util = state.require( 'util' );
	throw new Error( util.format( "Failed to match configuration:"
		, proc && proc.config && proc.config.target_defaults
			&& proc.config.target_defaults.default_configuration
		, "\n", state.errors.join( ',' ) ) );
}

module.exports = exports = loadNative;
exports.loadNative = loadNative;
