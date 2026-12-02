'use strict';
const { expect } = require( 'chai' );
const SACK = require( '../..' );
const JSOX = SACK.JSOX;

// `Tag{}` -- a tag with nothing at all between the brackets.  The C parser cannot
// know which tags the consumer has registered, so an opening `Tag{` is read as the
// start of a class *definition* until something tells it otherwise; a ':' already
// made that call, and now so does the close.  A definition with no fields names
// nothing and could never be instantiated, so an empty body is not one -- it is a
// tagged object with no fields, which is exactly how `stringify` writes an empty
// Map.  Before this the close produced no value at all: `map{}` came back as
// "Pending value could not complete", and in a stream `foo{a:1} foo{}` quietly
// delivered only the first value.
describe( 'Added in 1.3.135 - a tagged object with no fields', function () {
	/** @param {string} text */
	function all( text ) {
		/** @type {unknown[]} */
		const got = [];
		const parser = JSOX.begin( v => got.push( v ) );
		parser.write( text + ' ' );
		return got;
	}

	it( 'parses an empty map', function () {
		const m = JSOX.parse( 'map{}' );
		expect( m ).to.be.instanceOf( Map );
		expect( m.size ).to.equal( 0 );
	} );
	it( 'round-trips an empty map', function () {
		expect( JSOX.stringify( new Map() ) ).to.equal( 'map{}' );
		expect( JSOX.parse( JSOX.stringify( new Map() ) ) ).to.deep.equal( new Map() );
	} );
	it( 'gives an object for a tag with nothing registered for it', function () {
		expect( all( 'foo{}' ) ).to.deep.equal( [ {} ] );
	} );
	it( 'stops swallowing what follows it', function () {
		// the close emitted nothing, so the value it should have produced stayed
		// pending and the next value in the stream overwrote it
		expect( all( 'foo{a:1} foo{}' ) ).to.deep.equal( [ { a:1 }, {} ] );
		expect( all( 'foo{} foo{a:1}' ) ).to.deep.equal( [ {}, { a:1 } ] );
		expect( all( 'foo{} 8' ) ).to.deep.equal( [ {}, 8 ] );
		expect( all( 'map{} map{}' ) ).to.deep.equal( [ new Map(), new Map() ] );
	} );
	it( 'leaves a definition with fields a definition', function () {
		// `p{a,b}` is a definition and a definition is not a value, so nothing is
		// delivered until a body fills it in
		expect( all( 'p{a,b}' ) ).to.deep.equal( [] );
		expect( all( 'p{a,b}p{1,2}' ) ).to.deep.equal( [ { a:1, b:2 } ] );
	} );
	it( 'leaves an untagged empty container alone', function () {
		expect( all( '{}' ) ).to.deep.equal( [ {} ] );
		expect( all( '[]' ) ).to.deep.equal( [ [] ] );
	} );
	it( 'leaves a tagged object with fields alone', function () {
		expect( [ ...JSOX.parse( 'map{a:1}' ) ] ).to.deep.equal( [ [ 'a', 1 ] ] );
		expect( [ ...JSOX.parse( 'map{{a:1}:2}' ) ] ).to.deep.equal( [ [ { a:1 }, 2 ] ] );
	} );
	it( 'arrives the same way however the document is split', function () {
		const text = 'map{} ';
		for( let at = 1; at < text.length; at++ ) {
			/** @type {unknown[]} */
			const got = [];
			const parser = JSOX.begin( v => got.push( v ) );
			parser.write( text.slice( 0, at ) );
			parser.write( text.slice( at ) );
			expect( got, 'split at ' + at ).to.deep.equal( [ new Map() ] );
		}
	} );
} );
