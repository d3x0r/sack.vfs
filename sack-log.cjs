"use strict";
const util = require( 'util' );

// log() is the addon's diagnostic sink; it writes through sack's own
// _xlprintf( LOG_NOISE ).  The native side takes one finished line, so it used to
// stringify args[0] and drop the rest: `log( 'x:', 5 )` printed only "x:" and
// `log( { a:1 } )` printed "[object Object]".  node already has the whole of
// util.format -- specifiers, inspection of objects, circular references -- so the
// formatting is done here rather than reimplemented in C++, and the native printer
// stays underneath as `logString` for anything wanting the unformatted line.

// The text one log() call should print.
function formatLog( args ) {
	// A lone string is handed over untouched, so an existing log( 'done 100%%' )
	// still reaches the log byte for byte; util.format would fold the %% there.
	if( args.length === 1 && typeof args[ 0 ] === 'string' ) return args[ 0 ];
	return util.format( ...args );
}

// Replace sack.log with the formatting version.  The native `log` export is set
// writable for this; `logString` is the same function, read-only, kept raw.
function installLog( sack ) {
	const native = sack.logString || sack.log;
	const log = function log( ...args ) {
		return native( formatLog( args ) );
	};
	log.native = native;
	try {
		sack.log = log;
	} catch( err ) {
		// An older native layer still exports log as read-only; leave it be rather
		// than take the module down over a logger.
		return sack;
	}
	return sack;
}

module.exports = exports = installLog;
exports.installLog = installLog;
exports.formatLog = formatLog;
