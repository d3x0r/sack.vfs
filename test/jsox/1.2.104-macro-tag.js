'use strict';
const SACK=require("../.." );
const JSOX = SACK.JSOX;

/*
process.on("beforeExit", ()=>{ console.log( "EXITING" ) } );
process.on("uncaughtException",(a,b)=>{
	console.log( "test", a, b );
} );

function describe(a,b) { return b() };
function it(a,b) { return b() };
let threw = null;
function expect(a) { if( "function" === typeof a ) { try { threw = null; a(); } catch(err){threw=err}; }
					 return ({ to: {deep:{  equal(b) { console.log( "did",a,"=",b);  } }
					, equal(b) { console.log( "did",a,"=",b); }
				  , throw(a) {console.log( "Success:error?", threw ) } } }); }

*/

describe('Added in 1.2.104 Macro Tags', function () {
	it( 'handles macro tags', function() {
                const object = JSOX.parse( "vec{x,y} [vec{0,0}, vec{1,1}]" );
                //console.log( "object is:", object);//[{0,0},{1,1}]
                expect(object).to.deep.equal( [{x:0,y:0},{x:1,y:1}] );

	} );

	// The space breaks the macro tag: at the root, whitespace ends a token outright,
	// so `vec` is the first token and `{x,y}` begins a second one -- which is a fault,
	// being an object of field names with no values.  parse() returns the first token
	// and does not read on, so the fault is only visible through begin().  This used to
	// assert the array, and passed only because this parser carried the tag across the
	// space; the test said as much itself ("This is a false success").  jsox.js parses
	// the whole input before returning, so there it throws instead -- its own copy of
	// this test asserts that.  Both agree the space breaks the tag; they differ in
	// whether parse() looks past the value it returns.
	it( 'handles macro tags (with space)', function() {
                expect( JSOX.parse( "vec {x,y} [vec{0,0}, vec{1,1}]" ) ).to.equal( "vec" );
                const seen = [];
                expect( function() {
                        const parser = JSOX.begin( v => seen.push( v ) );
                        parser.write( "vec {x,y} [vec{0,0}, vec{1,1}]" );
                } ).to.throw( Error );
                expect( seen ).to.deep.equal( [ "vec" ] );

	} );

	it( 'handles stringifies to macro tags', function() {
        	const objectType = { face:null, suit:null };
                JSOX.defineClass( "card", objectType );

		const str = JSOX.stringify( [{face:0,suit:0},{face:1,suit:1}] ) 
		expect(str).to.equal( "card{face,suit}[card{0,0},card{1,1}]");
	} );

} );
