'use strict';
const { expect } = require( 'chai' );
const { JSOX } = require( '../' );

// A `Map` entry whose key is an empty string was dropped, and nothing said so (#32).  The
// `map` reviver is called once per entry and then once more with no field at all to hand
// back the finished Map; it told those apart with `if( field )`, so an empty key looked
// like the final call and the entry never arrived.  A plain object has never had trouble
// with `{"":2}`.
describe( 'Added in 1.3.135 - an empty string as a Map key', function () {
	it( 'reads back the value, not the map', function () {
		const back = JSOX.parse( JSOX.stringify( new Map( [ [ '', 2 ], [ 'a', 1 ] ] ) ) );
		expect( back ).to.be.instanceOf( Map );
		expect( back.get( '' ) ).to.equal( 2 );
		expect( back.get( 'a' ) ).to.equal( 1 );
		expect( back.size ).to.equal( 2 );
	} );
	it( 'reads an empty key written by hand', function () {
		const back = JSOX.parse( 'map{"":2}' );
		expect( back.get( '' ) ).to.equal( 2 );
		expect( back.size ).to.equal( 1 );
	} );
	it( 'keeps the entries around an empty key', function () {
		const back = JSOX.parse( 'map{a:1,"":2}' );
		expect( back.get( 'a' ) ).to.equal( 1 );
		expect( back.get( '' ) ).to.equal( 2 );
		expect( back.size ).to.equal( 2 );
	} );
	it( 'takes an empty key as the only key', function () {
		const back = JSOX.parse( JSOX.stringify( new Map( [ [ '', { x:1 } ] ] ) ) );
		expect( back.get( '' ) ).to.deep.equal( { x:1 } );
	} );
	it( 'still gives an empty Map for map{}', function () {
		const back = JSOX.parse( 'map{}' );
		expect( back ).to.be.instanceOf( Map );
		expect( back.size ).to.equal( 0 );
	} );
	it( 'leaves a plain object with an empty key alone', function () {
		expect( JSOX.parse( '{"":2}' ) ).to.deep.equal( { '':2 } );
	} );
} );
