'use strict';
const sack = require( "../.." );
const JSON6 = sack.JSON6;
// Upstream JSON6 writes these as `const JSON = require( '..' )`, shadowing the global so
// that every `JSON.parse` in the file is JSON6's.  This copy renamed the import and left
// the call sites, so the whole file was testing V8's own JSON.parse -- which of course
// rejects `.123`, `+.123` and `0x1f`, the very extensions these cases exist to cover.

describe('Numbers', function () {
	it('Decimal', function () {
		const n = .123;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '.123' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});
	it('Positive decimal', function () {
		const n = +.123;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '+.123' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});

	it('Negative decimal', function () {
		const n = -.123;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '-.123' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});

	it('Decimal with scientific notation', function () {
		const n = .123e3;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '.123e3' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});

	it('Decimal ending prematurely (throws)', function () {
		expect(function () {
			JSON6.parse( '14g' );
		}).to.throw(Error);
	});

	it('Decimal with bad scientific notation (throws)', function () {
		expect(function () {
			JSON6.parse( '1ee' );
		}).to.throw(Error);
	});

	it('Decimal with positive scientific notation', function () {
		const n = .123e+3;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '.123e+3' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});

	it('Decimal with negative scientific notation', function () {
		const n = .123e-3;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '.123e-3' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});

	it('Hexadecimal', function () {
		const n = 0x123;
		//console.log( "typeof( n ) =", typeof n, n );

		const result = JSON6.parse( '0x123' );
		//console.log( "typeof( result ) =", typeof result, result );

		expect(result).to.equal(n);
	});

	function failSuccess( string ) {
		it('Fails with "' + string + '"', function () {
			expect(function () {
				JSON6.parse( string );
			}).to.throw(Error);
		});
	}

	failSuccess( ".123-45" );
	failSuccess( ".123e2-45" );
	failSuccess( ".123e--45" );
	failSuccess( ".123e+-45" );
	failSuccess( ".123e3-45" );
	failSuccess( ".05x23" );
	failSuccess( "0xx23" );
	failSuccess( "0x23.45" );
});
