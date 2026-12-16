'use strict';
const { expect } = require( 'chai' );
const SACK = require( '..' );

// An allocation just under the heap's unit size.  A fresh region spends part of
// itself on its own bookkeeping, so it hands out less than it maps -- but the
// allocator compared the request against the unit size itself.  A request inside
// that overhead asked for a region of exactly one unit, got one whose free chunk
// was smaller than the request, failed the search and came back to map another,
// over and over, until the system refused: `Failed to expand space by 524288`.
// Before the fix the first size here never returned at all.
describe( 'Added in 1.3.135 - an allocation near the heap unit size', function () {
	const UNIT = 0x10000 * 8; // the default heap unit, 512K

	// just inside the overhead, the unit itself, and either side of it
	for( const delta of [ -208, -150, -48, -8, 0, 8, 200 ] ) {
		const n = UNIT + delta;
		it( 'parses a ' + n + ' byte string', function () {
			this.timeout( 20000 );
			const value = SACK.JSOX.parse( '"' + 'a'.repeat( n ) + '"' );
			expect( value ).to.be.a( 'string' );
			expect( value.length ).to.equal( n );
		} );
	}

	it( 'does not take a region per attempt', function () {
		this.timeout( 20000 );
		const n = UNIT - 100;
		SACK.JSOX.parse( '"' + 'a'.repeat( n ) + '"' ); // let the pools settle
		const before = SACK.system.memStats();
		SACK.JSOX.parse( '"' + 'a'.repeat( n ) + '"' );
		const after = SACK.system.memStats();
		// one region would add its whole unit to the total; the runaway added many
		expect( after.used + after.free - ( before.used + before.free ) )
			.to.be.below( UNIT );
	} );
} );
