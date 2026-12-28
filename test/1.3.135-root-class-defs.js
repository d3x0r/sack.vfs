'use strict';
const { expect } = require( 'chai' );
const { JSOX } = require( '../' );

// The class definitions go out once, in front of the document.  The writer decided it was
// at the document's root by `key===""`, which is also true of a real empty string key, so
// an object under one carried a second copy of every definition and the text would not
// parse (#34).  `depth` is now counted in the value writer itself, so the root is the one
// value at depth 1.
describe( 'Added in 1.3.135 - an object under an empty string key', function () {
	function stringifier() {
		const s = JSOX.stringifier();
		s.defineClass( 'user', { id:0, name:'', z:0 } );
		return s;
	}
	it( 'writes the class definition once', function () {
		const text = stringifier().stringify( { '':{ id:1, name:'a', z:2 }, b:1 } );
		expect( text.match( /user\{id,name,z\}/g ) ).to.have.lengthOf( 1 );
	} );
	it( 'reads that text back', function () {
		const text = stringifier().stringify( { '':{ id:1, name:'a', z:2 }, b:1 } );
		expect( JSOX.parse( text ) ).to.deep.equal( { '':{ id:1, name:'a', z:2 }, b:1 } );
	} );
	it( 'writes a string under an empty key once as well', function () {
		const text = stringifier().stringify( { '':'abc', b:1 } );
		expect( text.match( /user\{id,name,z\}/g ) ).to.have.lengthOf( 1 );
		expect( JSOX.parse( text ) ).to.deep.equal( { '':'abc', b:1 } );
	} );
	it( 'still puts the definition in front of a real root', function () {
		const text = stringifier().stringify( { id:1, name:'a', z:2 } );
		expect( text ).to.equal( 'user{id,name,z}user{1,a,2}' );
		expect( JSOX.parse( text ) ).to.deep.equal( { id:1, name:'a', z:2 } );
	} );
	it( 'writes an empty key nested in the document once', function () {
		const text = stringifier().stringify( { outer:{ '':{ id:1, name:'a', z:2 } } } );
		expect( text.match( /user\{id,name,z\}/g ) ).to.have.lengthOf( 1 );
		expect( JSOX.parse( text ) ).to.deep.equal( { outer:{ '':{ id:1, name:'a', z:2 } } } );
	} );
} );
