'use strict';
const { expect } = require( 'chai' );
const SACK = require( '../..' );
const JSOX = SACK.JSOX;

// An object or array used as an object key -- `map{{id:1}:x}`, `map{[1,2]:x}`.
// The C parser lexes the key by treating the opening bracket as a quote whose
// mate is the matching close, and hands the text up with bNameIsComplex set; the
// addon parses that text as a document of its own and uses the value it gives as
// the key.  Until this existed the C parser read `map{{id:1}:x}` as a circular
// Map(0) and rejected `map{[1,2]:x}` outright, so a Map the JS library wrote
// could not be read back here.
describe( 'Added in 1.3.134 - an object or array as an object key', function () {
	describe( 'Reading one', function () {
		it( 'takes an object key', function () {
			const m = JSOX.parse( 'map{{id:1}:5}' );
			expect( m ).to.be.instanceOf( Map );
			expect( [ ...m ] ).to.deep.equal( [ [ { id:1 }, 5 ] ] );
		} );
		it( 'takes an array key, and keeps two apart that used to collide', function () {
			// spelled out as its elements, `[1,2]` and `[12]` both became the key "12"
			const m = JSOX.parse( 'map{[1,2]:5,[12]:6}' );
			expect( [ ...m ] ).to.deep.equal( [ [ [ 1, 2 ], 5 ], [ [ 12 ], 6 ] ] );
		} );
		it( 'takes a container as the value under such a key', function () {
			expect( [ ...JSOX.parse( 'map{{id:1}:{v:2}}' ) ] )
				.to.deep.equal( [ [ { id:1 }, { v:2 } ] ] );
			expect( [ ...JSOX.parse( 'map{{id:1}:[7,8]}' ) ] )
				.to.deep.equal( [ [ { id:1 }, [ 7, 8 ] ] ] );
		} );
		it( 'nests', function () {
			expect( [ ...JSOX.parse( 'map{{a:{b:[1,{c:2}]}}:9}' ) ] )
				.to.deep.equal( [ [ { a:{ b:[ 1, { c:2 } ] } }, 9 ] ] );
		} );
		it( 'mixes with ordinary field names', function () {
			expect( [ ...JSOX.parse( 'map{a:1,{b:2}:3,c:4}' ) ] )
				.to.deep.equal( [ [ 'a', 1 ], [ { b:2 }, 3 ], [ 'c', 4 ] ] );
		} );
		it( 'does not mistake a bracket inside a string for the close', function () {
			expect( [ ...JSOX.parse( 'map{{a:"}"}:2}' ) ] ).to.deep.equal( [ [ { a:'}' }, 2 ] ] );
			expect( [ ...JSOX.parse( 'map{["]"]:2}' ) ] ).to.deep.equal( [ [ [ ']' ], 2 ] ] );
		} );
		it( 'does not mistake a bracket inside a comment for the close', function () {
			expect( [ ...JSOX.parse( 'map{/*}*/{a:1}:2}' ) ] ).to.deep.equal( [ [ { a:1 }, 2 ] ] );
			expect( [ ...JSOX.parse( 'map{{a:1/*}*/}:2}' ) ] ).to.deep.equal( [ [ { a:1 }, 2 ] ] );
			expect( [ ...JSOX.parse( 'map{{a:1//}\n}:2}' ) ] ).to.deep.equal( [ [ { a:1 }, 2 ] ] );
		} );
		it( 'matches the bracket rather than counting depth', function () {
			// a plain depth count let a '}' close a '['
			expect( () => JSOX.parse( '{ [ my-key:3 } }' ) ).to.throw( Error, /mismatched bracket/ );
		} );
		it( 'needs a type that can hold such a key', function () {
			// a plain object would turn it into '[object Object]', which is what this
			// syntax exists to replace
			expect( () => JSOX.parse( '{{a:1}:2}' ) )
				.to.throw( Error, /needs a type that accepts one/ );
		} );
		it( 'arrives the same way however the document is split', function () {
			const text = 'map{{id:1,n:[2,3]}:5} ';
			for( let at = 1; at < text.length; at++ ) {
				/** @type {unknown[]} */
				const got = [];
				const parser = JSOX.begin( v => got.push( v ) );
				parser.write( text.slice( 0, at ) );
				parser.write( text.slice( at ) );
				expect( got.length, 'split at ' + at ).to.equal( 1 );
				expect( [ ...got[0] ], 'split at ' + at )
					.to.deep.equal( [ [ { id:1, n:[ 2, 3 ] }, 5 ] ] );
			}
		} );
	} );

	describe( 'Where one is not a key', function () {
		// JSOX_CONTEXT_OBJECT_FIELD covers a plain object, a class definition like
		// `p{a,b}` and a positional body like `p{{x:1},2}` alike; objectContext is what
		// tells them apart, and a tagged object is indistinguishable from a definition
		// until its first ':' arrives.
		it( 'leaves a positional class value alone', function () {
			// read as the key of the slot it was filling: `{ a: '{x:1}2' }`
			expect( JSOX.parse( 'q{a,b}q{{x:1},2}' ) ).to.deep.equal( { a:{ x:1 }, b:2 } );
			expect( JSOX.parse( 'q{a,b}q{[1,2],3}' ) ).to.deep.equal( { a:[ 1, 2 ], b:3 } );
		} );
		it( 'rejects a bracket where a definition wants a field name', function () {
			expect( () => JSOX.parse( 'p{{a:1},b}' ) ).to.throw( Error, /must be followed by/ );
		} );
	} );

	describe( 'Writing one', function () {
		it( 'writes an object or array key as the value itself', function () {
			expect( JSOX.stringify( new Map( [ [ { id:1 }, 5 ] ] ) ) ).to.equal( 'map{{id:1}:5}' );
			expect( JSOX.stringify( new Map( [ [ [ 1, 2 ], 5 ] ] ) ) ).to.equal( 'map{[1,2]:5}' );
		} );
		it( 'round-trips', function () {
			const m = new Map( [ [ { id:1 }, 5 ], [ [ 1, 2 ], 6 ], [ 'x', 7 ] ] );
			expect( [ ...JSOX.parse( JSOX.stringify( m ) ) ] ).to.deep.equal( [ ...m ] );
		} );
		it( 'round-trips a container under such a key', function () {
			const m = new Map( [ [ { a:{ b:1 } }, [ 7, 8 ] ] ] );
			expect( [ ...JSOX.parse( JSOX.stringify( m ) ) ] ).to.deep.equal( [ ...m ] );
		} );
		it( 'writes a key with no text form of its own as its text', function () {
			// a boolean, a bigint or NaN reads back as the string, which is what it
			// used to do for a number too; it no longer dies in the field-name code
			expect( JSOX.stringify( new Map( [ [ true, 1 ] ] ) ) ).to.equal( 'map{"true":1}' );
			expect( JSOX.stringify( new Map( [ [ 2n, 2 ] ] ) ) ).to.equal( 'map{"2":2}' );
		} );
	} );

	describe( 'An array value in a map', function () {
		// the field callback returning undefined means it filed the value itself, and
		// the array was then read back out of the Map by property name -- which found
		// nothing, so the elements were filled into undefined and the entry held []
		it( 'keeps its elements', function () {
			expect( [ ...JSOX.parse( 'map{x:[7,8]}' ) ] ).to.deep.equal( [ [ 'x', [ 7, 8 ] ] ] );
			expect( [ ...JSOX.parse( 'map{a:[1,[2,3]]}' ) ] )
				.to.deep.equal( [ [ 'a', [ 1, [ 2, 3 ] ] ] ] );
		} );
	} );
} );
