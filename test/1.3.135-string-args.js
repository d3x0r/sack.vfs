'use strict';
const { expect } = require( 'chai' );
const SACK = require( '..' );

// Every path, name and key argument used to be handed straight to String::Utf8Value,
// which converts whatever it is given: `mkdir( 5 )` made a directory called "5", a
// variable that was never set read the file "undefined", and an object arrived as
// "[object Object]".  Several of these had no check at all, so a call with no arguments
// worked on "undefined" and said nothing about it.
describe( 'Added in 1.3.135 - a path is a string or it is an error', function () {
	const vol = SACK.Volume();
	it( 'refuses a number where a path belongs', function () {
		expect( () => vol.read( 5 ) ).to.throw( /must be a string/ );
		expect( () => vol.exists( 5 ) ).to.throw( /must be a string/ );
		expect( () => vol.isDir( 5 ) ).to.throw( /must be a string/ );
		expect( () => vol.mkdir( 5 ) ).to.throw( /must be a string/ );
		expect( () => vol.dir( 5 ) ).to.throw( /must be a string/ );
		expect( () => vol.rename( 5, 'x' ) ).to.throw( /must be a string/ );
		expect( () => vol.rename( 'x', 5 ) ).to.throw( /must be a string/ );
		expect( () => vol.unlink( 5 ) ).to.throw( /must be a string/ );
	} );
	it( 'refuses an object, which used to arrive as its toString', function () {
		expect( () => vol.read( {} ) ).to.throw( /must be a string/ );
		expect( () => vol.read( [ 'a' ] ) ).to.throw( /must be a string/ );
	} );
	it( 'says so when the argument is missing, instead of reading "undefined"', function () {
		expect( () => vol.exists() ).to.throw( /must be a string/ );
		expect( () => vol.unlink() ).to.throw( /must be a string/ );
		expect( () => vol.rename() ).to.throw( /must be a string/ );
	} );
	it( 'refuses a volume key that is not a string', function () {
		// Checked before the volume is decrypted, so a bad key cannot leave it open in
		// the clear with no key set on it.
		expect( () => vol.rekey( 5 ) ).to.throw( /key must be a string/ );
		expect( () => vol.rekey( 'ok', 5 ) ).to.throw( /key must be a string/ );
	} );
	it( 'refuses a number where data or a key belongs', function () {
		expect( () => SACK.b64xor( 5, 'k' ) ).to.throw( /must be a string/ );
		expect( () => SACK.b64xor( 'abc', 5 ) ).to.throw( /must be a string/ );
		expect( () => SACK.u8xor( 5, { key:'k', step:0 } ) ).to.throw( /must be a string/ );
		expect( () => SACK.u8xor( 'abc', { key:5, step:0 } ) ).to.throw( /must be a string/ );
		expect( SACK.b64xor( 'abc', 'k' ) ).to.be.a( 'string' );
		expect( SACK.u8xor( 'abc', { key:'k', step:0 } ) ).to.be.a( 'string' );
	} );
	it( 'says a key object is missing instead of taking the process down', function () {
		// Only the first argument was counted, so no key at all reached
		// ToLocalChecked() on an empty handle and aborted the process.
		expect( () => SACK.u8xor( 'abc' ) ).to.throw( /must be an object/ );
		expect( () => SACK.u8xor( 'abc', 'k' ) ).to.throw( /must be an object/ );
	} );
	it( 'refuses a module name that is not a string', function () {
		expect( () => SACK.import.force( 5 ) ).to.throw( /must be a string/ );
		expect( () => SACK.import.force() ).to.throw( /must be a string/ );
		expect( () => SACK.import.forget( 5 ) ).to.throw( /must be a string/ );
	} );
	it( 'still spells a value out for log(), which is what it is for', function () {
		expect( () => SACK.log( 5 ) ).to.not.throw();
		expect( () => SACK.log( 'text' ) ).to.not.throw();
	} );
	it( 'still takes the arguments it always did', function () {
		expect( vol.exists( 'package.json' ) ).to.be.true;
		expect( vol.read( 'package.json' ).byteLength ).to.be.above( 0 );
		expect( vol.dir( '.' ) ).to.be.an( 'array' );
		// a path these take as optional stays optional
		expect( vol.dir() ).to.be.an( 'array' );
	} );
} );
