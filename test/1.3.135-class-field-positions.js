'use strict';
const { expect } = require( 'chai' );
const { JSOX } = require( '../' );

// A class instance writes its values by position, against the field list the definition
// gave.  Two ways of losing count, each silent:
//
//  - the writer left a field with no value out entirely, so every value after it slid one
//    name to the left; and for an instance matched by its prototype it went by the
//    object's own keys, so a field the instance did not have did the same (#33).
//  - the parser did not take a field for an empty position, only for a value, so reading
//    that same form slid the names the other way: `rec{a,b}rec{,5}` gave `{a:5}`.  The two
//    together made the empty position unusable as the way to say "no value here".
describe( 'Added in 1.3.135 - positional class values keep their place', function () {

	function recStringifier() {
		const s = JSOX.stringifier();
		s.defineClass( 'user', { id:0, name:'', z:0 } );
		return s;
	}

	describe( 'writing a field with no value (#33)', function () {
		const cases = [
			[ 'first',  { id:undefined, name:'a', z:1 }, { name:'a', z:1 } ],
			[ 'middle', { id:1, name:undefined, z:1 },   { id:1, z:1 } ],
			[ 'last',   { id:1, name:'a', z:undefined }, { id:1, name:'a' } ],
			[ 'two',    { id:undefined, name:'a', z:undefined }, { name:'a' } ],
			[ 'all',    { id:undefined, name:undefined, z:undefined }, {} ],
		];
		for( const [ label, obj, expected ] of cases ) {
			it( 'keeps the names when the ' + label + ' field has no value', function () {
				const back = JSOX.parse( recStringifier().stringify( obj ) );
				expect( back ).to.deep.equal( expected );
			} );
			it( 'keeps the names with an indent, ' + label, function () {
				const back = JSOX.parse( recStringifier().stringify( obj, null, '   ' ) );
				expect( back ).to.deep.equal( expected );
			} );
		}
		it( 'treats a function value the same way', function () {
			const back = JSOX.parse( recStringifier().stringify( { id:()=>1, name:'a', z:2 } ) );
			expect( back ).to.deep.equal( { name:'a', z:2 } );
		} );
		it( 'writes a complete instance unchanged', function () {
			expect( recStringifier().stringify( { id:1, name:'a', z:2 } ) )
				.to.equal( 'user{id,name,z}user{1,a,2}' );
		} );
		it( 'still drops the field from a plain object', function () {
			expect( JSOX.stringify( { a:undefined, b:1 } ) ).to.equal( '{b:1}' );
		} );
	} );

	describe( 'writing an instance matched by its prototype (#33)', function () {
		class User { constructor() { this.id = 1; this.name = 'a'; this.z = 2; } }
		function protoStringifier() {
			const s = JSOX.stringifier();
			s.defineClass( 'user', new User() );
			return s;
		}
		it( 'writes a complete instance by position', function () {
			expect( protoStringifier().stringify( new User() ) )
				.to.equal( 'user{id,name,z}user{1,a,2}' );
		} );
		for( const field of [ 'id', 'name', 'z' ] ) {
			it( 'keeps the names when the instance has no own ' + field, function () {
				const u = new User();
				delete u[field];
				const expected = { id:1, name:'a', z:2 };
				delete expected[field];
				expect( JSOX.parse( protoStringifier().stringify( u ) ) ).to.deep.equal( expected );
			} );
		}
		it( 'writes an instance carrying an extra key as a plain object', function () {
			const u = new User();
			u.extra = 9;
			const text = protoStringifier().stringify( u );
			// Positions cannot carry a field the class does not list; written among them the
			// reader faulted, or mis-named everything in silence when a listed field was
			// missing too.  The class name is given up, the fields are not.
			expect( text ).to.not.match( /user\{extra/ );
			expect( JSOX.parse( text ) ).to.deep.equal( { id:1, name:'a', z:2, extra:9 } );
		} );
	} );

	describe( 'reading an empty position', function () {
		const cases = [
			[ 'rec{a,b}rec{,5}',       { b:5 } ],
			[ 'rec{a,b,c}rec{,2,3}',   { b:2, c:3 } ],
			[ 'rec{a,b,c}rec{1,,3}',   { a:1, c:3 } ],
			[ 'rec{a,b,c}rec{1,2,}',   { a:1, b:2 } ],
			[ 'rec{a,b,c}rec{,,3}',    { c:3 } ],
			[ 'rec{a,b,c}rec{,,}',     {} ],
			[ 'rec{a,b}rec{,}',        {} ],
			[ 'rec{a,b,c}rec{,[1,2],3}', { b:[ 1, 2 ], c:3 } ],
			[ 'rec{a,b,c}rec{,{y:2},3}', { b:{ y:2 }, c:3 } ],
		];
		for( const [ text, expected ] of cases ) {
			it( 'reads ' + text, function () {
				expect( JSOX.parse( text ) ).to.deep.equal( expected );
			} );
		}
		it( 'still faults on a value past the end of the definition', function () {
			// an empty position consumes a field, so this is the fourth value for two fields
			expect( function () { JSOX.parse( 'rec{a,b}rec{,,5}' ); } ).to.throw( Error );
			expect( function () { JSOX.parse( 'rec{a,b}rec{1,2,3}' ); } ).to.throw( Error );
		} );
		it( 'leaves a named class body alone', function () {
			expect( JSOX.parse( 'rec{a:1,b:5}' ) ).to.deep.equal( { a:1, b:5 } );
		} );
	} );

	describe( 'reading an array in a positional value', function () {
		const cases = [
			[ 'rec{a,b,c}rec{[1,2],2,3}',   { a:[ 1, 2 ], b:2, c:3 } ],
			[ 'rec{a,b,c}rec{1,[1,2],3}',   { a:1, b:[ 1, 2 ], c:3 } ],
			[ 'rec{a,b,c}rec{1,2,[1,2]}',   { a:1, b:2, c:[ 1, 2 ] } ],
			[ 'rec{a,b,c}rec{[],[],[]}',    { a:[], b:[], c:[] } ],
			[ 'rec{a,b,c}rec{[1],2,[3]}',   { a:[ 1 ], b:2, c:[ 3 ] } ],
			[ 'rec{a,b,c,d}rec{[1],2,3,4}', { a:[ 1 ], b:2, c:3, d:4 } ],
			[ 'rec{a,b}rec{[[1,[2]]],5}',   { a:[ [ 1, [ 2 ] ] ], b:5 } ],
			[ 'rec{a,b,c}rec{[1],{y:2},3}', { a:[ 1 ], b:{ y:2 }, c:3 } ],
		];
		for( const [ text, expected ] of cases ) {
			it( 'reads ' + text, function () {
				expect( JSOX.parse( text ) ).to.deep.equal( expected );
			} );
		}
		it( 'revives a tagged array in a positional value', function () {
			const back = JSOX.parse( 'rec{a,b}rec{u8[AQI=],5}' );
			expect( back.a ).to.be.instanceOf( Uint8Array );
			expect( Array.from( back.a ) ).to.deep.equal( [ 1, 2 ] );
			expect( back.b ).to.equal( 5 );
		} );
		it( 'reads an array inside a nested class record', function () {
			expect( JSOX.parse( 'rec{a,b}inner{x,y}rec{inner{1,[2,3]},9}' ) )
				.to.deep.equal( { a:{ x:1, y:[ 2, 3 ] }, b:9 } );
		} );
	} );
} );
