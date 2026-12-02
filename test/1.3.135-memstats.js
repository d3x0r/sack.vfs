'use strict';
const { expect } = require( 'chai' );
const SACK = require( '..' );

// `system.memStats()` -- the four aggregates the allocator keeps a walk away, which
// `dumpMemory` logged or wrote to a file but nothing could read back from JS.
describe( 'Added in 1.3.135 - system.memStats', function () {
	it( 'reports the four aggregates', function () {
		const s = SACK.system.memStats();
		for( const key of [ 'free', 'used', 'chunks', 'freeChunks', 'usedChunks' ] )
			expect( s[key], key ).to.be.a( 'number' );
	} );
	it( 'counts every chunk as either used or free', function () {
		const s = SACK.system.memStats();
		expect( s.chunks ).to.be.above( 0 );
		expect( s.freeChunks ).to.be.at.most( s.chunks );
		expect( s.usedChunks ).to.equal( s.chunks - s.freeChunks );
	} );
	it( 'sees an allocation', function () {
		// something big enough that it cannot come out of slack in an existing chunk
		const before = SACK.system.memStats();
		let hold = SACK.Volume( null, null ); // an in-memory volume
		expect( SACK.system.memStats().used ).to.be.above( before.used );
		hold = null;
	} );
	it( 'shows work that does not leak as not growing', function () {
		// What the gauge is for: a leak of one allocation per parse would put the chunk
		// count up by the number of parses.  The pools the parser reuses grow for a
		// while first, and the rest of the process is allocating too, so this is a
		// bound rather than a flat line -- 5000 parses adding under a hundred chunks is
		// nothing like one each.
		const text = '{a:1,b:[1,2,3],c:"x"}';
		const round = () => { for( let i = 0; i < 5000; i++ ) SACK.JSOX.parse( text ); };
		round();
		round();
		const settled = SACK.system.memStats().usedChunks;
		round();
		expect( SACK.system.memStats().usedChunks - settled ).to.be.below( 100 );
	} );
} );
