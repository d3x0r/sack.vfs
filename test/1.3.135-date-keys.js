'use strict';
const { expect } = require( 'chai' );
const { JSOX } = require( '../' );

// The C parser matched the JS one's fault with a date used as a key -- a ':' joined the
// number as soon as a '-' had been seen, so the ':' that ends the key was swallowed --
// and had two of its own besides: a date with no time was never typed as a date, so it
// came back as its year with the rest dropped, and the nul a self-completing value writes
// was counted into every numeric key's length (#28).
describe( 'Added in 1.3.135 - a date in key position', function () {
	it( 'reads back every form stringify can write', function () {
		for( const text of [ 'map{2026-01-02:x}'
		                   , 'map{2026-01-02T03:04:05:x}'
		                   , 'map{2026-01-02T03:04:05.000Z:x}'
		                   , 'map{2026-01-01T19:04:05.000-08:00:x}' ] ) {
			const m = JSOX.parse( text );
			expect( m, text ).to.be.instanceOf( Map );
			expect( [ ...m.values() ], text ).to.deep.equal( [ 'x' ] );
		}
	} );
	it( 'gives a key its own length, with no trailing nul', function () {
		// every numeric key carried one: `{1:2}` keyed on "1\0", which no lookup matches
		expect( [ ...JSOX.parse( 'map{1:x}' ).keys() ] ).to.deep.equal( [ '1' ] );
		expect( [ ...JSOX.parse( 'map{2026-01-02:x}' ).keys() ] ).to.deep.equal( [ '2026-01-02' ] );
		expect( JSOX.parse( '{1:2}' ) ).to.deep.equal( { '1': 2 } );
		expect( JSOX.parse( '{abc:2}' ) ).to.deep.equal( { abc: 2 } );
	} );
	it( 'types a date with no time as a date', function () {
		// this came back as 2026, the rest of the literal silently dropped
		const d = JSOX.parse( '2026-01-02' );
		expect( d ).to.be.instanceOf( Date );
		expect( d.toISOString() ).to.equal( '2026-01-02T00:00:00.000Z' );
	} );
	it( 'leaves dates with a time, and plain numbers, alone', function () {
		expect( JSOX.parse( '2026-01-02T03:04:05.000Z' ).toISOString() )
			.to.equal( '2026-01-02T03:04:05.000Z' );
		expect( JSOX.parse( '2026-01-01T19:04:05.000-08:00' ).toISOString() )
			.to.equal( '2026-01-02T03:04:05.000Z' );
		expect( JSOX.parse( '[1.5,-5,0xff,1e+5]' ) ).to.deep.equal( [ 1.5, -5, 255, 100000 ] );
	} );
} );

// matches jsox.mjs: a ':' at the top level has no field name to follow, and silently
// returning the leading number dropped the rest of the text
describe( 'Added in 1.3.135 - a stray colon at the top level', function () {
	it( 'faults instead of returning the leading number', function () {
		expect( () => JSOX.parse( '12:30' ) ).to.throw( /has no field name/ );
		expect( () => JSOX.parse( '03:04:05' ) ).to.throw( /has no field name/ );
	} );
	it( 'leaves a numeric key alone, which is where a colon does belong', function () {
		expect( JSOX.parse( '{12:30}' ) ).to.deep.equal( { '12': 30 } );
		expect( [ ...JSOX.parse( 'map{1:x}' ).entries() ] ).to.deep.equal( [ [ '1', 'x' ] ] );
	} );
} );
