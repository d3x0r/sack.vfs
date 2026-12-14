"use strict";

// Where the built addon lives and which configuration to take it from is the same
// search for both entry points; it is in sack-native.cjs, shared with vfs_ivm.mjs.
const loadNative = require( './sack-native.cjs' );

const { sack, isGUI } = loadNative( {
	require: require,
	dirname: __dirname,
	process: process,
	onFail: function( errors ) {
		// If a host has put a log() in scope, let it have the errors before we throw.
		if( "undefined" !== typeof log ) log( errors.join( ',' ) );
	},
} );

module.exports=exports=sack;

// Provide DateNS before anything that might revive one.  Object storage hands back
// file times as DateNS, and that must not depend on the JSOX layer having run.
sack.DateNS = require( "./sack-datens.cjs" ).DateNS;

require( "./sack-jsox.cjs" )(sack);

// log() formats like node util.format(); see sack-log.cjs.
require( "./sack-log.cjs" )(sack);

//const r = ( require( "./object-storage.mjs" ).default )( sack );
//require( "./object-storage-cb.cjs" )(sack);

//if( process.platform === "win32" )
//	require( "./service-object.cjs" )(sack);

/*
process.on('exit', ()=>{
	console.log( "exit in sack.vfs addon" );
} );
process.on('beforeExit', ()=>{
	console.log( "beforeExit in sack.vfs addon" );
} );
*/

// this allowed ctrl-C to be a graceful exit...
// not sure why it wasn't without this though... 
if(isGUI)
process.on('SIGINT', ()=>{
	//console.log( "sigint (early?) in sack.vfs addon" );
	sack.sigint();
	//process.emit( "exit" );
	//process.exit(0);
} )

// needed to dispatch promise resolutions that have been created in callbacks.
if (process._tickDomainCallback || process._tickCallback)
    sack.Thread(process._tickDomainCallback || process._tickCallback);


