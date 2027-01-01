'use strict';
const { expect } = require( 'chai' );
const sack = require( '../' );
const { JSOX } = sack;

// At the root there are no brackets framing a value, so whitespace ends the token there
// outright; inside a container the separators say where a value ends and a tag may stand
// apart from its payload.  An unquoted token took its whitespace in the token collector
// rather than at the whitespace case, which is where a closing quote ends up, so the root
// completion that case does was never reached for one: the string stayed held and the next
// character took it for a class tag.  `a "b"` was the single token "b" where jsox.js gives
// two, and parse() -- which returns the first token and does not read on -- handed back the
// second.  A quoted tag was never affected, `"a" "b"` having always been two tokens.

const tokens = ( text ) => {
	const seen = [];
	const parser = JSOX.begin( v => seen.push( v ) );
	parser.write( text );
	return seen;
};

describe( 'Added in 1.3.135 - whitespace at the root of a JSOX document', function () {

	it( 'ends an unquoted token before a string', function () {
		expect( JSOX.parse( 'a "b"' ) ).to.equal( 'a' );
		expect( tokens( 'a "b"' ) ).to.deep.equal( [ 'a', 'b' ] );
	} );

	it( 'ends an unquoted token before an object', function () {
		expect( JSOX.parse( 'a {x:1}' ) ).to.equal( 'a' );
		expect( tokens( 'a {x:1}' ) ).to.deep.equal( [ 'a', { x: 1 } ] );
	} );

	it( 'ends an unquoted token before an array', function () {
		expect( JSOX.parse( 'a [1]' ) ).to.equal( 'a' );
		expect( tokens( 'a [1]' ) ).to.deep.equal( [ 'a', [ 1 ] ] );
	} );

	it( 'ends it on any of the line terminators too, not just a space', function () {
		expect( JSOX.parse( 'a\n"b"' ) ).to.equal( 'a' );
		expect( JSOX.parse( 'a\t"b"' ) ).to.equal( 'a' );
		expect( JSOX.parse( 'a\r\n"b"' ) ).to.equal( 'a' );
		expect( JSOX.parse( 'a  "b"' ) ).to.equal( 'a' );
	} );

	it( 'ends a quoted token the same way, as it always did', function () {
		expect( JSOX.parse( '"a" "b"' ) ).to.equal( 'a' );
		expect( JSOX.parse( '"a" {x:1}' ) ).to.equal( 'a' );
		expect( tokens( '"a" "b"' ) ).to.deep.equal( [ 'a', 'b' ] );
	} );

	// With nothing between them the two are one token: the tag and its payload.  This is
	// the only way to write a typed-string at the root, which is what `color"#649614"`
	// -- what stringify() writes for a registered type -- relies on.
	it( 'is what separates a root tag from its payload', function () {
		expect( JSOX.parse( 'a"b"' ) ).to.equal( 'b' );
		expect( JSOX.parse( 'a{x:1}' ) ).to.deep.equal( { x: 1 } );
		expect( JSOX.parse( 'a[1]' ) ).to.deep.equal( [ 1 ] );
		expect( tokens( 'a"b"' ) ).to.deep.equal( [ 'b' ] );
	} );

	// A typed-string at the root has no brackets of its own, so the tag and its payload
	// must touch -- which is exactly what stringify() writes for a registered type.
	it( 'still revives a registered type written at the root', function () {
		function RootColor() {}
		JSOX.addType( 'rootcolor', RootColor, function ( s ) {
			const c = new RootColor();
			c.text = s;
			return c;
		} );
		expect( JSOX.parse( 'rootcolor"#649614"' ) ).to.be.an.instanceOf( RootColor );
		// with a space it is two tokens again, and the first is the tag's own text
		expect( JSOX.parse( 'rootcolor "#649614"' ) ).to.equal( 'rootcolor' );
	} );
} );

describe( 'Added in 1.3.135 - whitespace inside a JSOX container', function () {

	// Inside brackets the separators already say where a value ends, so a tag may stand
	// apart from its payload; none of this changed.
	it( 'still lets a tag stand apart from its payload', function () {
		expect( JSOX.parse( '[a "b"]' ) ).to.deep.equal( [ 'b' ] );
		expect( JSOX.parse( '[a {x:1}]' ) ).to.deep.equal( [ { x: 1 } ] );
		expect( JSOX.parse( '{k:a "b"}' ) ).to.deep.equal( { k: 'b' } );
	} );

	it( 'still collects a payload of any shape as a string', function () {
		expect( JSOX.parse( '[a 1]' ) ).to.deep.equal( [ '1' ] );
		expect( JSOX.parse( '[a true]' ) ).to.deep.equal( [ 'true' ] );
		expect( JSOX.parse( '[a thing]' ) ).to.deep.equal( [ 'thing' ] );
	} );

	it( 'still ends a class definition at the tag, so the body may stand apart', function () {
		expect( JSOX.parse( 'vec{x,y} [vec{0,0}, vec{1,1}]' ) )
			.to.deep.equal( [ { x: 0, y: 0 }, { x: 1, y: 1 } ] );
	} );
} );
