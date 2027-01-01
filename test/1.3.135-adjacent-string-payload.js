'use strict';
const { expect } = require( 'chai' );
const sack = require( '../' );
const { JSOX } = sack;

// A closing quote ends the token as surely as a space does, so whatever follows it with
// nothing in between is that string's payload -- the same class tag and payload the spaced
// form gives.  The quote leaves the word at JSOX_WORD_POS_END, though, which the tag/payload
// block does not recognise, so the character fell past it to the generic collector -- which
// writes at output->pos, already past the string's own terminator: `["a"1]` came back as
// ["a\0" + "1"], the nul left inside the value.  (jsox.js, where nothing terminates a string,
// concatenated instead: ["a1"].)  Widening that block to the word itself is not the same
// thing -- END is where keywords, numbers and closed containers land too -- so a flag that
// reaches exactly one character says it instead.
describe( 'Added in 1.3.135 - a string adjacent to its payload', function () {
	it( 'reads `["a"1]` as the tag and payload `["a" 1]` is', function () {
		expect( JSOX.parse( '["a"1]' ) ).to.deep.equal( [ "1" ] );
		expect( JSOX.parse( '["a" 1]' ) ).to.deep.equal( [ "1" ] );
	} );
	it( 'does the same in a field value', function () {
		expect( JSOX.parse( '{k:"a"1}' ) ).to.deep.equal( { k: "1" } );
		expect( JSOX.parse( '{k:"a" 1}' ) ).to.deep.equal( { k: "1" } );
	} );
	it( 'does the same at the root of the document', function () {
		// there is no spaced form to compare against here: whitespace at the root ends the
		// token outright, so `"a" 1` is two tokens and parse() gives the first.  With
		// nothing between them there is one token, a tag and its payload.
		expect( JSOX.parse( '"a"1' ) ).to.equal( "1" );
		expect( JSOX.parse( '"a"x' ) ).to.equal( "x" );
	} );
	it( 'takes a keyword or a signed number as payload text', function () {
		// a payload is always text; `["a" true]` is the string "true" too
		expect( JSOX.parse( '["a"true]' ) ).to.deep.equal( [ "true" ] );
		expect( JSOX.parse( '["a"-1]' ) ).to.deep.equal( [ "-1" ] );
	} );
	it( 'leaves no nul in the value', function () {
		for( const text of [ '["a"1]', '["a"x]', '["a"true]', '{k:"a"1}', '"a"1' ] )
			expect( JSON.stringify( JSOX.parse( text ) ) ).to.not.contain( '\u0000' );
	} );
	it( 'ends the value at the separator that follows', function () {
		expect( JSOX.parse( '["a"1,2]' ) ).to.deep.equal( [ "1", 2 ] );
		expect( JSOX.parse( '{k:"a"1,j:2}' ) ).to.deep.equal( { k: "1", j: 2 } );
	} );
	it( 'revives a registered tag through the adjacent form', function () {
		class Hue { constructor( v ) { this.v = v; } }
		JSOX.addType( 'hue', Hue, v=>new Hue( v ) );
		expect( JSOX.parse( '"hue"123' ) ).to.be.an.instanceof( Hue );
		expect( JSOX.parse( '["hue"123]' )[0] ).to.be.an.instanceof( Hue );
		// the forms it already had, for comparison
		expect( JSOX.parse( 'hue"123"' ) ).to.be.an.instanceof( Hue );
		expect( JSOX.parse( '[hue 123]' )[0] ).to.be.an.instanceof( Hue );
	} );
	it( 'takes a solitary solidus as the payload\'s first character', function () {
		// `/` only opens a comment when '*' or '/' follows it, so it is an ordinary token
		// character otherwise -- and the token ahead of it has ended, so it begins the
		// payload.  recoverIdent() appends it before the character after it is dispatched,
		// which is why the promote has to happen first.
		expect( JSOX.parse( '"a"/x' ) ).to.equal( "/x" );
		expect( JSOX.parse( '["a"/x]' ) ).to.deep.equal( [ "/x" ] );
		expect( JSOX.parse( '{k:"a"/x}' ) ).to.deep.equal( { k: "/x" } );
		// the spaced forms, which say the same thing
		expect( JSOX.parse( '["a" /x]' ) ).to.deep.equal( [ "/x" ] );
		expect( JSOX.parse( '[a /b]' ) ).to.deep.equal( [ "/b" ] );
	} );
	it( 'leaves a solidus inside a token alone', function () {
		expect( JSOX.parse( 'a/x' ) ).to.equal( "a/x" );
		expect( JSOX.parse( '[a/b]' ) ).to.deep.equal( [ "a/b" ] );
		expect( JSOX.parse( 'www.example.com/file.name' ) ).to.equal( "www.example.com/file.name" );
	} );
	it( 'faults on a solidus payload in a field name', function () {
		// as `{"a" b:2}` does -- a field name is one token
		expect( ()=>JSOX.parse( '{"a"/x:2}' ) ).to.throw( Error );
		expect( ()=>JSOX.parse( '{"a" /x:2}' ) ).to.throw( Error );
		expect( ()=>JSOX.parse( '{a /b:1}' ) ).to.throw( Error );
	} );
	it( 'is a comment, not a token, between the two', function () {
		expect( JSOX.parse( '"a"/*c*/1' ) ).to.equal( "1" );
	} );
	it( 'still allows only two in a row', function () {
		expect( ()=>JSOX.parse( '["a""b""c"]' ) ).to.throw( Error );
		expect( ()=>JSOX.parse( '["a"1"b"]' ) ).to.throw( Error );
	} );
	it( 'is a fault in a field name, as the spaced form is', function () {
		// a field name is one token; there is no payload for it to carry
		expect( ()=>JSOX.parse( '{"a"1:2}' ) ).to.throw( Error );
		expect( ()=>JSOX.parse( '{"a" 1:2}' ) ).to.throw( Error );
	} );
	it( 'leaves a solitary quote-ended string alone', function () {
		expect( JSOX.parse( '["a"]' ) ).to.deep.equal( [ "a" ] );
		expect( JSOX.parse( '["a","b"]' ) ).to.deep.equal( [ "a", "b" ] );
		expect( JSOX.parse( '{a:"b"}' ) ).to.deep.equal( { a: "b" } );
		expect( JSOX.parse( '"a"' ) ).to.equal( "a" );
	} );
	it( 'holds the reach across a write() that splits the string', function () {
		// the closing quote arrives in one chunk and the payload in the next
		const seen = [];
		const parser = JSOX.begin( v => seen.push( v ) );
		parser.write( '["a' );
		parser.write( '"1]' );
		expect( seen ).to.deep.equal( [ [ "1" ] ] );
	} );
} );
