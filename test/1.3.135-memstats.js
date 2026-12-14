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
		// This asked for `used` to rise, and it does -- but by as little as 56 bytes once
		// the pools have warmed, while anything the rest of the suite drops in between
		// subtracts from the same figure.  The test failed intermittently on that race
		// rather than on anything about the gauge.  What it is really here to show is that
		// an allocation reaches these numbers at all, so it asks for movement, and for the
		// arena's own totals -- which only grow -- not to go backwards.
		// A streaming parser, because it holds C-side memory for as long as this does
		// and nothing else in the process owns it.  This used to call `Volume( null, null )`
		// and that throws "Volume failed to open" -- not every time, which is what made
		// the test look flaky.  Two nulls are not the same call as no arguments at all:
		// VolumeObject::New() branches on argc, and anything but zero generates a mount
		// name rather than using the default mount.  Either way, opening a volume was
		// never what this test needed.
		const before = SACK.system.memStats();
		let hold = SACK.JSOX.begin( () => {} );
		const after = SACK.system.memStats();
		// `used + free` is chunk payload and is NOT monotonic: splitting a chunk to satisfy
		// a request adds a header, and those bytes leave the payload totals -- that pair
		// was seen going 1014304 -> 1014208 across a single allocation.  Nor does every
		// request make a chunk: a free block too small to leave a remainder behind is
		// handed over whole, so the counts can hold still while the bytes move.  Between
		// them, something has to move, and the arena's own count must not go backwards.
		expect( after.chunks, 'chunk count never shrinks' ).to.be.at.least( before.chunks );
		expect( after.used !== before.used || after.chunks !== before.chunks
		      , 'the allocation shows up somewhere in the numbers' ).to.be.true;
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
