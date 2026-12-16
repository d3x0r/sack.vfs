'use strict';
const { expect } = require( 'chai' );
const path = require( 'path' );
const { execFileSync } = require( 'child_process' );
const SACK = require( '..' );
const { formatLog } = require( '../sack-log.cjs' );

// log() handed args[0] to String::Utf8Value and ignored the rest, so `log( 'x:', 5 )`
// printed only "x:" and `log( { a:1 } )` printed "[object Object]".  The formatting is
// now done in JS (sack-log.cjs) with util.format, because node already has all of it;
// the native printer is kept, unformatted, as logString().
//
// The line itself is written by sack's _xlprintf( LOG_NOISE ) on fd 1 from C, so it
// cannot be captured by hooking process.stdout.  Most of this tests formatLog(), the
// function that decides the text; one case spawns a child node and reads its real
// output to show that the text does reach the log.
describe( 'Added in 1.3.135 - log() formats like util.format()', function () {
	it( 'leaves a lone string exactly as it was given', function () {
		expect( formatLog( [ 'plain' ] ) ).to.equal( 'plain' );
		// util.format would fold this to one '%'; nothing watching the log should see
		// a line change shape just because log() grew arguments.
		expect( formatLog( [ 'done 100%%' ] ) ).to.equal( 'done 100%%' );
		expect( formatLog( [ '%s and %d' ] ) ).to.equal( '%s and %d' );
	} );
	it( 'appends the arguments it used to drop', function () {
		expect( formatLog( [ 'x:', 5 ] ) ).to.equal( 'x: 5' );
		expect( formatLog( [ 'a', 'b', 'c' ] ) ).to.equal( 'a b c' );
	} );
	it( 'spells an object out instead of [object Object]', function () {
		expect( formatLog( [ { a:1 } ] ) ).to.equal( '{ a: 1 }' );
		expect( formatLog( [ 'v:', { a:1, b:[ 2 ] } ] ) ).to.equal( 'v: { a: 1, b: [ 2 ] }' );
	} );
	it( 'honours the format specifiers', function () {
		expect( formatLog( [ '%s', 'a' ] ) ).to.equal( 'a' );
		expect( formatLog( [ '%d %i %f', 3.7, 3.7, 3.7 ] ) ).to.equal( '3.7 3 3.7' );
		expect( formatLog( [ '%j', { a:1 } ] ) ).to.equal( '{"a":1}' );
		expect( formatLog( [ '%o', [ 1 ] ] ) ).to.contain( '1' );
		expect( formatLog( [ '%O', { a:1 } ] ) ).to.equal( '{ a: 1 }' );
		expect( formatLog( [ '%c', 'color:red' ] ) ).to.equal( '' );
		expect( formatLog( [ '%% %s', 'a' ] ) ).to.equal( '% a' );
	} );
	it( 'does not eat a % that has no argument after it', function () {
		expect( formatLog( [ 'ratio %s', ] ) ).to.equal( 'ratio %s' );
		expect( formatLog( [ '%d done', ] ) ).to.equal( '%d done' );
		expect( formatLog( [ '50%', 'x' ] ) ).to.equal( '50% x' );
	} );
	it( 'does not throw on a circular object', function () {
		const c = { name:'c' };
		c.self = c;
		expect( () => formatLog( [ c ] ) ).to.not.throw();
		expect( formatLog( [ c ] ) ).to.contain( 'Circular' );
		expect( () => SACK.log( 'circular:', c ) ).to.not.throw();
	} );
	it( 'still takes a string, and anything else, without throwing', function () {
		expect( () => SACK.log( 'text' ) ).to.not.throw();
		expect( () => SACK.log( 5 ) ).to.not.throw();
		expect( () => SACK.log() ).to.not.throw();
		expect( () => SACK.log( 'x:', 5, { a:1 }, null, undefined ) ).to.not.throw();
	} );
	it( 'keeps the unformatted native printer reachable', function () {
		expect( SACK.logString ).to.be.a( 'function' );
		expect( SACK.log.native ).to.equal( SACK.logString );
		expect( () => SACK.logString( 'raw' ) ).to.not.throw();
	} );
	it( 'writes the formatted text to the log', function () {
		// _xlprintf writes on fd 1 from C, so the only way to read it is from outside.
		const out = execFileSync( process.execPath,
			[ '-e', 'const s=require(process.argv[1]);s.log("pair:",5);s.log({a:1});',
				path.resolve( __dirname, '..' ) ],
			{ encoding:'utf8' } ).replace( /\0/g, '' );
		expect( out ).to.contain( 'pair: 5' );
		expect( out ).to.contain( '{ a: 1 }' );
		expect( out ).to.not.contain( '[object Object]' );
	} );
} );
