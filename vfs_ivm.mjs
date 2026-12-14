if( "undefined" === typeof process ) 
	var process = {
			platform : "ivm",
		}

// Finding the built addon is the same search vfs_module.cjs does; it lives in
// sack-native.cjs now.  `require` and `__dirname` are the host's -- this file is loaded
// somewhere that provides them -- and the "./build/..." paths resolve against this file
// just as they did when the search was written out here.
import loadNative from "./sack-native.cjs";

const { sack, isGUI } = loadNative( {
	require: require,
	dirname: __dirname,
	process: process,
} );

export default sack;
export {sack};

import jsoxHook from  "./sack-jsox.mjs";
import logHook from "./sack-log.cjs";
jsoxHook(sack);
logHook(sack);
import objStoreHook from "./object-storage.mjs" 
objStoreHook(sack);
import objStoreCbHook from "./object-storage-cb.mjs"
objStoreCbHook( sack );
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


