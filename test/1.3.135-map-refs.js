'use strict';
const { expect } = require( 'chai' );
const { JSOX } = require( '../' );

// The addon resolves a reference to a container that is still open in a second pass, for
// the same reason the JS parser does -- the container's revive may hand back a different
// object than the accumulator the path found.  Both ends of that pass worked on
// properties alone, and `map`'s `from` handler stores a field with set(), so a reference
// held as a Map entry came back as the placeholder object itself.  A path step into a Map
// that had not reached the key yet gave up instead of deferring, which stopped the build
// outright and left the whole Map empty (#30).
describe( 'Added in 1.3.135 - references stored in a Map', function () {
	it( 'resolves a Map that holds itself', function () {
		const back = JSOX.parse( 'map{self:ref[]}' );
		expect( back ).to.be.instanceOf( Map );
		expect( back.get( 'self' ) ).to.equal( back );
	} );
	it( 'resolves a Map entry pointing at the object around it', function () {
		const back = JSOX.parse( '{m:map{up:ref[]}}' );
		expect( back.m.get( 'up' ) ).to.equal( back );
	} );
	it( 'resolves a forward reference between two Map entries', function () {
		const back = JSOX.parse( 'map{a:ref["b"],b:{x:1}}' );
		expect( back.size ).to.equal( 2 );
		expect( back.get( 'a' ) ).to.equal( back.get( 'b' ) );
		expect( back.get( 'b' ) ).to.deep.equal( { x:1 } );
	} );
	it( 'follows a reference path through a Map', function () {
		const back = JSOX.parse( '{m:map{k:{x:1}},r:ref["m","k"]}' );
		expect( back.r ).to.equal( back.m.get( 'k' ) );
	} );
	it( 'stores a nested value as an entry only, not as a property too', function () {
		for( const text of [ 'map{k:{x:1}}', 'map{k:map{j:1}}', 'map{k:[1,2]}' ] ) {
			const m = JSOX.parse( text );
			expect( m.size, text ).to.equal( 1 );
			expect( Object.keys( m ), text ).to.deep.equal( [] );
			expect( JSOX.stringify( m ), text ).to.equal( text );
		}
	} );
} );
