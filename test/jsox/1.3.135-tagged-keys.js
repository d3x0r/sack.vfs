'use strict';
const { expect } = require( 'chai' );
const SACK = require( '../..' );
const JSOX = SACK.JSOX;

// An object or array in a key position is copied out as text and parsed as a
// document of its own (1.3.134).  A *tag* ahead of that bracket is part of the same
// key -- `map{tag{a:1}:x}`, `map{ref[1]:x}`, `map{ab[AAA]:x}` -- but the gatherer
// only started on a bracket with nothing collected before it, so a tag defeated it
// and the bracket opened a value instead: `map{tag{a:1}:5}` failed as a duplicate
// colon, and `map{ref[1]:5}` and `map{ab[AAA]:5}` silently came back as empty Maps.
describe( 'Added in 1.3.135 - a tag on an object key', function () {
	it( 'takes a tagged object as a key', function () {
		expect( [ ...JSOX.parse( 'map{tag{a:1}:5}' ) ] ).to.deep.equal( [ [ { a:1 }, 5 ] ] );
	} );
	it( 'keeps two tagged keys apart', function () {
		expect( [ ...JSOX.parse( 'map{tag{a:1}:5,tag{a:2}:6}' ) ] )
			.to.deep.equal( [ [ { a:1 }, 5 ], [ { a:2 }, 6 ] ] );
	} );
	it( 'mixes with ordinary field names', function () {
		expect( [ ...JSOX.parse( 'map{a:1,tag{b:2}:3,c:4}' ) ] )
			.to.deep.equal( [ [ 'a', 1 ], [ { b:2 }, 3 ], [ 'c', 4 ] ] );
	} );
	it( 'takes a typed array as a key', function () {
		const [ [ key, value ] ] = [ ...JSOX.parse( 'map{ab[AAA]:5}' ) ];
		expect( key ).to.be.instanceOf( ArrayBuffer );
		expect( key.byteLength ).to.equal( 2 );
		expect( value ).to.equal( 5 );
	} );
	it( 'does not mistake a bracket inside the tagged key for the close', function () {
		expect( [ ...JSOX.parse( 'map{tag{a:"}"}:2}' ) ] ).to.deep.equal( [ [ { a:'}' }, 2 ] ] );
	} );
	it( 'still needs a type that can hold such a key', function () {
		expect( () => JSOX.parse( '{tag{a:1}:5}' ) )
			.to.throw( Error, /needs a type that accepts one/ );
	} );
	it( 'says so rather than dropping a reference used as a key', function () {
		// a reference key cannot work: the text is parsed as a document of its own,
		// and there is no outer document there for the path to point into
		expect( () => JSOX.parse( 'map{ref[1]:5}' ) ).to.throw( Error, /[Rr]eference/ );
	} );
	it( 'leaves a tag on a value alone', function () {
		expect( [ ...JSOX.parse( 'map{x:tag{a:1}}' ) ] ).to.deep.equal( [ [ 'x', { a:1 } ] ] );
	} );
	it( 'leaves a positional class value alone', function () {
		// `q{a,b}` is a definition, so the body after it is positional and a bracket
		// there is the value, not a key
		expect( JSOX.parse( 'q{a,b}q{tag{x:1},2}' ) ).to.deep.equal( { a:{ x:1 }, b:2 } );
	} );
	it( 'arrives the same way however the document is split', function () {
		for( const text of [ 'map{tag{id:1}:5} ', 'map{ab[AAA]:2} ', 'map{tag{a:[1,{b:2}]}:9} ' ] ) {
			const whole = JSOX.parse( text );
			for( let at = 1; at < text.length; at++ ) {
				/** @type {unknown[]} */
				const got = [];
				const parser = JSOX.begin( v => got.push( v ) );
				parser.write( text.slice( 0, at ) );
				parser.write( text.slice( at ) );
				expect( got.length, text + ' split at ' + at ).to.equal( 1 );
				expect( [ ...got[0] ], text + ' split at ' + at ).to.deep.equal( [ ...whole ] );
			}
		}
	} );
} );
