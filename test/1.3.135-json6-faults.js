'use strict';
const { expect } = require( 'chai' );
const sack = require( '../' );
const JSON6 = sack.JSON6;

// These all came out of reading the C parser and json6.js side by side over the same
// documents.  Where the reference is named below it is `JSON6/lib/json6.js`, which these
// cases were checked against one at a time.

describe( 'Added in 1.3.135 - a value at the top of a JSON6 document', function () {

	// A string was finished at its closing quote, which broke out of the parse with the
	// rest of the document unread; every other kind of value waits for the check at the
	// end of the buffer and so sees what follows it.
	it( 'does not swallow a number written against it', function () {
		expect( () => JSON6.parse( '"a"1' ) ).to.throw( Error, /Two values with no separator/ );
	} );

	it( 'does not swallow a second string written against it', function () {
		expect( () => JSON6.parse( '"a""b"' ) ).to.throw( Error, /String unexpected/ );
	} );

	it( 'does not swallow an object written against it', function () {
		expect( () => JSON6.parse( '"a"{}' ) ).to.throw( Error, /Two values with no separator/ );
	} );

	it( 'does not swallow an array written against it', function () {
		expect( () => JSON6.parse( '"a"[]' ) ).to.throw( Error, /Unexpected array open after previous value/ );
	} );

	it( 'does not swallow a word written against it', function () {
		expect( () => JSON6.parse( '"a"x' ) ).to.throw( Error, /fault parsing/ );
	} );

	it( 'does not swallow a comma written against it', function () {
		expect( () => JSON6.parse( '"a",' ) ).to.throw( Error, /excessive commas/ );
	} );

	// The other half of the same rule: a value with whitespace after it is still the one
	// value the document is, and what follows the whitespace is not read.  This is what
	// json6.js does too, for every kind of value.
	it( 'is still the whole answer when whitespace follows it', function () {
		expect( JSON6.parse( '"a" 1' ) ).to.equal( 'a' );
		expect( JSON6.parse( '"a" "b"' ) ).to.equal( 'a' );
		expect( JSON6.parse( '1 2' ) ).to.equal( 1 );
		expect( JSON6.parse( 'true false' ) ).to.equal( true );
	} );

	it( 'is still the whole answer on its own', function () {
		expect( JSON6.parse( '"a"' ) ).to.equal( 'a' );
	} );
} );

describe( 'Added in 1.3.135 - a JSON6 number sign', function () {

	// '+' was the first character of the number token rather than a sign, so anything but
	// a digit after it faulted inside the number gatherer, and a radix prefix was no
	// longer at the start of the token it was being looked for in.
	it( 'may be + before a number', function () {
		expect( JSON6.parse( '+1' ) ).to.equal( 1 );
		expect( JSON6.parse( '+.5' ) ).to.equal( 0.5 );
	} );

	it( 'may be + before a number in another radix', function () {
		expect( JSON6.parse( '+0x10' ) ).to.equal( 16 );
	} );

	it( 'may repeat, as it may with -', function () {
		expect( JSON6.parse( '++1' ) ).to.equal( 1 );
		expect( JSON6.parse( '+-1' ) ).to.equal( -1 );
		expect( JSON6.parse( '-+1' ) ).to.equal( -1 );
		expect( JSON6.parse( '+-+-1' ) ).to.equal( 1 );
	} );

	it( 'may stand apart from its number', function () {
		expect( JSON6.parse( '+ 1' ) ).to.equal( 1 );
	} );

	// Only '-' carries a value; '+' is read and dropped, as it is in json6.js.
	it( 'does not make a + into a minus', function () {
		expect( JSON6.parse( '+1' ) ).to.equal( 1 );
		expect( JSON6.parse( '-1' ) ).to.equal( -1 );
		expect( JSON6.parse( '--1' ) ).to.equal( 1 );
	} );

	it( 'is dropped ahead of NaN and Infinity, as - is', function () {
		expect( JSON6.parse( '+NaN' ) ).to.satisfy( Number.isNaN );
		expect( JSON6.parse( '+Infinity' ) ).to.equal( Infinity );
	} );

	it( 'still wants a number after it', function () {
		expect( () => JSON6.parse( '+' ) ).to.throw( Error, /Sign with no number following/ );
		expect( () => JSON6.parse( '++' ) ).to.throw( Error, /Sign with no number following/ );
	} );
} );

describe( 'Added in 1.3.135 - a JSON6 object field with an empty name', function () {

	// A name is held as a pointer, and a null one is how an element with no name of its
	// own is marked, so a field name nothing was gathered for took the element's index.
	it( 'reads as the empty string, not as the element index', function () {
		expect( JSON6.parse( '{:1}' ) ).to.deep.equal( { '': 1 } );
	} );

	it( 'reads the same with a space either side of the colon', function () {
		expect( JSON6.parse( '{ :1}' ) ).to.deep.equal( { '': 1 } );
		expect( JSON6.parse( '{: 1}' ) ).to.deep.equal( { '': 1 } );
	} );

	it( 'is one key, so a second such field replaces the first', function () {
		expect( JSON6.parse( '{:1,:2}' ) ).to.deep.equal( { '': 2 } );
	} );

	it( 'sits among named fields without disturbing them', function () {
		expect( JSON6.parse( '{:1,a:2}' ) ).to.deep.equal( { '': 1, a: 2 } );
		expect( JSON6.parse( '{a:1,:2}' ) ).to.deep.equal( { a: 1, '': 2 } );
	} );

	it( 'takes an object or an array for its value', function () {
		expect( JSON6.parse( '{:[1]}' ) ).to.deep.equal( { '': [ 1 ] } );
		expect( JSON6.parse( '{:{a:1}}' ) ).to.deep.equal( { '': { a: 1 } } );
	} );

	it( 'still wants a value', function () {
		expect( () => JSON6.parse( '{:}' ) ).to.throw( Error, /close with no value/ );
	} );

	it( 'reads the same written with quotes', function () {
		expect( JSON6.parse( '{"":1}' ) ).to.deep.equal( { '': 1 } );
	} );
} );

describe( 'Added in 1.3.135 - a JSON6 fault', function () {

	// The tail was `at <n>  <line>:<col>`: no snippet, and the line and column outside the
	// brackets, so no message matched the one json6.js gives for the same document.
	it( 'shows the text around the character it stopped on', function () {
		expect( () => JSON6.parse( '{a:1 b:2}' ) ).to.throw( Error,
			/unexpected at 6 \(near '[^']*\[b\][^']*'\) \[1:6\]/ );
	} );

	// The snippet used to begin one character late, so once there were more than four
	// characters in front of the fault it showed two of them and the faulting character
	// again.  Here the fault is on the 'a' at 9, so the three in front of it are '678'.
	it( 'shows the three characters in front of it, not two and itself', function () {
		expect( () => JSON6.parse( '12345678abcdefghijklmnop' ) ).to.throw( Error, /\(near '678\[a\]/ );
	} );

	// It used to run to the end of the buffer; json6.js stops at ten.  Fifteen characters
	// follow the 'a' in this one.
	it( 'shows at most ten characters after it', function () {
		expect( () => JSON6.parse( '12345678abcdefghijklmnop' ) ).to.throw( Error, /\[a\]bcdefghijk'\)/ );
	} );

	// Two checks ran whether or not a fault had already been recorded and appended a
	// second sentence to the same message.
	it( 'is reported once for a half-spelled keyword', function () {
		expect( () => JSON6.parse( 'truX' ) ).to.throw( Error, /^fault parsing 'X'[^;]*\[1:4\]$/ );
	} );

	it( 'is reported once for a malformed number', function () {
		expect( () => JSON6.parse( '1e++2' ) ).to.throw( Error, /^fault while parsing number; [^;]*\[1:4\]$/ );
	} );

	it( 'names the string it could not finish', function () {
		expect( () => JSON6.parse( '"unterminated' ) ).to.throw( Error, /Incomplete string at 13 \[1:13\]/ );
	} );

	it( 'names which kind of escape the closing quote cut short', function () {
		expect( () => JSON6.parse( '"\\u{00F"' ) ).to.throw( Error, /Incomplete long unicode sequence/ );
		expect( () => JSON6.parse( '"\\u12"' ) ).to.throw( Error, /Incomplete unicode sequence/ );
		expect( () => JSON6.parse( '"\\x1"' ) ).to.throw( Error, /Incomplete hexidecimal sequence/ );
	} );

	it( 'names the escape it was reading the hex of', function () {
		expect( () => JSON6.parse( '"\\ug"' ) ).to.throw( Error, /parsing hex of \\u/ );
		expect( () => JSON6.parse( '"\\xg"' ) ).to.throw( Error, /parsing hex of \\x/ );
	} );
} );
