'use strict';
const { expect } = require( 'chai' );
const { JSOX } = require( '../' );

// A reference path was followed with a plain property read at each step, so it could
// walk off the document's data and onto what that data inherits.  Parsing changed
// nothing by itself, but the result held a live Object.prototype, and a consumer that
// wrote into it wrote into every object in the process.  Same fault as the JS library
// had (GHSA-cxhg-vp88-8ghw).
describe( 'Added in 1.3.135 - a reference stays inside the document', function () {
	const refused = [
		'{a:{},b:ref["a","constructor","prototype"]}',
		'{a:{},b:ref["a","constructor"]}',
		'{a:{},b:ref["a","__proto__"]}',
		'{a:{},b:ref["__proto__"]}',
		'{b:ref["a","__proto__"],a:{}}',
		'{a:{b:ref["__proto__"]}}',
		'{a:[],b:ref["a","__proto__"]}',
		'{a:[1],b:ref["a","constructor","prototype"]}',
		'{a:T{x:1},b:ref["a","__proto__","__proto__"]}',
		'{a:2020-01-01T00:00:00Z,b:ref["a","__proto__"]}',
		'{a:map{x:1},b:ref["a","__proto__"]}',
		'[{},ref[0,"constructor","prototype"]]',
		'{a:[1],b:ref["a","push"]}',
		'{a:{},b:ref["a","toString"]}',
	];
	for( const text of refused )
		it( 'refuses ' + text, function () {
			expect( () => JSOX.parse( text ) ).to.throw();
		} );

	it( 'still follows ordinary references', function () {
		for( const text of [ '{a:{c:{}},b:ref["a","c"]}', '{b:ref["a","c"],a:{c:{}}}' ] ) {
			const o = JSOX.parse( text );
			expect( o.b, text ).to.be.an( 'object' );
			expect( o.b, text ).to.equal( o.a.c );
		}
		const self = JSOX.parse( '{a:{b:ref[]}}' );
		expect( self.a.b ).to.equal( self );
		const map = JSOX.parse( '{a:map{k:{x:1}},b:ref["a","k"]}' );
		expect( map.b ).to.equal( map.a.get( 'k' ) );
	} );

	it( 'still follows a field of the document that has one of those names', function () {
		for( const text of [ '{a:{constructor:{x:1}},b:ref["a","constructor"]}'
		                   , '{b:ref["a","constructor"],a:{constructor:{x:1}}}' ] ) {
			const c = JSOX.parse( text );
			expect( c.b, text ).to.equal( c.a.constructor );
			expect( c.b, text ).to.deep.equal( { x:1 } );
		}
		const p = JSOX.parse( '{a:{"__proto__":{x:1}},b:ref["a","__proto__"]}' );
		expect( p.b ).to.equal( Object.getOwnPropertyDescriptor( p.a, '__proto__' ).value );
		expect( p.b ).to.deep.equal( { x:1 } );
	} );

	it( 'still follows a field a class keeps behind an accessor', function () {
		class Holder {
			#items;
			get items() { return this.#items; }
			put( v ) { this.#items = v; }
		}
		let back;
		const parser = JSOX.begin( v => back = v );
		parser.fromJSOX( 'Holder', Holder, function ( field, value ) {
			if( field === undefined ) return this;
			this.put( value );
			return undefined;
		} );
		parser.write( '{a:Holder{items:[{x:1}]},b:ref["a","items",0]}' );
		expect( back.a ).to.be.instanceOf( Holder );
		expect( back.b ).to.equal( back.a.items[0] );
	} );
} );
