"use strict";

// Finding the built addon was written out twice, once in vfs_module.cjs and once in
// vfs_ivm.mjs, in about seventy near-identical lines each.  This is that search, once.
//
// Everything it needs is handed in, so this module makes no assumptions about how it was
// itself loaded: `require` is the caller's own, which keeps "./build/..." resolving
// relative to the caller exactly as it did when the code sat there, and `process` is the
// caller's too -- vfs_ivm.mjs runs where there may be no such global and supplies a stand
// in of its own.

// One attempt.  `force` re-requires even when something has already loaded, which the
// win32/Release order relies on; see includeNative() below.
function attempt( state, config, gui, force ) {
	if( state.sack && !force ) return;
	try {
		// Only the GUI build needs its dlls and plugins found, and only on windows,
		// where state.basePath is set.
		if( gui && state.basePath )
			state.process.env.PATH = state.basePath
				+ ";" + state.dirname + "\build\\" + config + "\bin"
				+ ";" + state.dirname + "\build\\" + config + "\share\SACK\plugins";
		state.sack = state.require( "./build/" + config + "/"
			+ ( gui ? "sack_gui.node" : "sack_vfs.node" ) );
	} catch( err ) {
		state.errors.push( err );
	}
}

function nodeMajor( proc ) {
	return Number( proc.version.split( '.' )[ 0 ].split( 'v' )[ 1 ] );
}

function includeNative( state, gui ) {
	state.isGUI = gui;
	if( state.sack ) return;
	if( state.process.platform === 'browser' ) { // electron
		attempt( state, "Release", gui );
		attempt( state, "Debug", gui );
		attempt( state, "RelWithDebInfo", gui );
	} else if( state.process.platform === 'win32' ) {
		let config;
		try {
			config = state.process.config.target_defaults.default_configuration;
			if( config === 'Debug' || nodeMajor( state.process ) >= 16
			    || nodeMajor( state.process ) < 12 )
				attempt( state, "Debug", gui, true );
		} catch( err ) {
			state.errors.push( err );
		}
		if( config === 'Release' ) {
			// Deliberately unguarded: under node 16 and up Debug is tried first whatever
			// the configuration says, and a Release install that also has a stale Debug
			// build lying about wants the RelWithDebInfo one to win.
			attempt( state, "RelWithDebInfo", gui, true );
			attempt( state, "Release", gui );
		}
	} else {
		attempt( state, "RelWithDebInfo", gui );
		attempt( state, "Debug", gui );
		attempt( state, "Release", gui );
	}
	// Nothing for the plain build; the GUI build carries the same addon surface.
	if( !state.sack && !gui ) includeNative( state, true );
}

// options.require  - the caller's require, used for "./build/..." and for "util"
// options.dirname  - the package directory ( the caller's __dirname )
// options.process  - the process object to read platform, config, version and env from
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
	includeNative( state, false );
	if( !state.sack ) {
		if( options.onFail ) options.onFail( state.errors );
		const util = state.require( 'util' );
		throw new Error( util.format( "Failed to match configuration:"
			, proc && proc.config && proc.config.target_defaults
				&& proc.config.target_defaults.default_configuration
			, "\n", state.errors.join( ',' ) ) );
	}
	return { sack: state.sack, isGUI: state.isGUI, errors: state.errors };
}

module.exports = exports = loadNative;
exports.loadNative = loadNative;
