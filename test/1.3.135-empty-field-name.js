'use strict';
const { expect } = require( 'chai' );
const sack = require( '../' );
const { JSOX } = sack;
const JSON6 = sack.JSON6;
const JSONp = sack.JSON;

// A field name is held as a pointer, and a null one is how an element with no name of its
// own is marked -- an array element, or a positional class value.  A colon with nothing
// gathered in front of it left the name null, so the value went in under the element's
// index: `{:1}` came back as {"0":1} and `{:1,:2}` as two keys.  JSOX and JSON6 allow
// unquoted names, so an absent one is the empty identifier; JSON does not allow them at
// all, so there it is a fault.  A quoted `{"":1}` was never affected, since an empty
// string still has a pointer.

describe( 'Added in 1.3.135 - a JSOX object field with an empty name', function () {

	it( 'reads as the empty string, not as the element index', function () {
		expect( JSOX.parse( '{:1}' ) ).to.deep.equal( { '': 1 } );
	} );

	it( 'is one key, so a second such field replaces the first', function () {
		expect( JSOX.parse( '{:1,:2}' ) ).to.deep.equal( { '': 2 } );
	} );

	it( 'sits among named fields without disturbing them', function () {
		expect( JSOX.parse( '{:1,a:2}' ) ).to.deep.equal( { '': 1, a: 2 } );
		expect( JSOX.parse( '{a:1,:2}' ) ).to.deep.equal( { a: 1, '': 2 } );
	} );

	it( 'reads the same with a space either side of the colon', function () {
		expect( JSOX.parse( '{ :1}' ) ).to.deep.equal( { '': 1 } );
		expect( JSOX.parse( '{: 1}' ) ).to.deep.equal( { '': 1 } );
	} );

	it( 'takes an object or an array for its value', function () {
		expect( JSOX.parse( '{:[1]}' ) ).to.deep.equal( { '': [ 1 ] } );
		expect( JSOX.parse( '{:{a:1}}' ) ).to.deep.equal( { '': { a: 1 } } );
	} );

	it( 'nests', function () {
		expect( JSOX.parse( '{:{:1}}' ) ).to.deep.equal( { '': { '': 1 } } );
		expect( JSOX.parse( '[{:1}]' ) ).to.deep.equal( [ { '': 1 } ] );
	} );

	// The other half of the empty-key work in this release: a Map keyed on "" now arrives
	// whether the key was written with quotes or without.
	it( 'keys a Map the same as a quoted empty name does', function () {
		expect( [ ...JSOX.parse( 'map{:1}' ) ] ).to.deep.equal( [ [ '', 1 ] ] );
		expect( [ ...JSOX.parse( 'map{"":1}' ) ] ).to.deep.equal( [ [ '', 1 ] ] );
	} );

	it( 'reads the same written with quotes', function () {
		expect( JSOX.parse( '{"":1}' ) ).to.deep.equal( { '': 1 } );
	} );
} );

describe( 'Added in 1.3.135 - a JSON object field with an empty name', function () {

	// JSON has no unquoted field names -- `{a:1}` faults on the 'a' -- so a colon with
	// nothing in front of it is a fault too, as it is for JSON.parse().
	it( 'is refused, as an unquoted name is', function () {
		expect( () => JSONp.parse( '{:1}' ) ).to.throw( Error, /object field name is missing/ );
		expect( () => JSONp.parse( '{:1,:2}' ) ).to.throw( Error, /object field name is missing/ );
	} );

	it( 'is still read when it is written with quotes', function () {
		expect( JSONp.parse( '{"":1}' ) ).to.deep.equal( { '': 1 } );
		expect( JSONp.parse( '{"a":1,"":2}' ) ).to.deep.equal( { a: 1, '': 2 } );
	} );
} );

describe( 'Added in 1.3.135 - an empty field name across the three parsers', function () {

	it( 'reads alike in JSOX and JSON6', function () {
		expect( JSOX.parse( '{:1}' ) ).to.deep.equal( JSON6.parse( '{:1}' ) );
		expect( JSOX.parse( '{:1}' ) ).to.deep.equal( { '': 1 } );
	} );
} );
