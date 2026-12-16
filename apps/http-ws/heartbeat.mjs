/*
  The websocket liveness heartbeat, in one place.

  It was written twice - the serving half inside server-protocol.mjs's
  WS.keepAlive, the answering half inside client-protocol.js's onmessage - with
  the wire constants duplicated and a comment on each copy telling the reader to
  keep it in step with the other.  Anything that does not use those two classes
  (the task manager drives openServer and a bare WebSocket itself) had no way to
  reach it at all.  Both halves are here now, as functions over a send/close
  pair, so the classes use them and so does anything holding a raw socket.

  These are ordinary data messages, NOT websocket ping/pong control frames: a
  browser's WebSocket API gives script no access to control frames (the user
  agent answers pings itself, with no event and no way to send one), so a
  control-frame ping can never tell a browser that the server has gone away.
  sack's own sockets can send one with ws.ping(), but there is no event for the
  pong, so the answer cannot be waited on either.

  The server drives, socket.io style.  The answering side never originates
  traffic; it replies, and notices the absence of a ping it was promised.  The
  cadence rides along in the ping itself, so no client is configured separately
  and a server that sends no pings never trips any watchdog - which is what
  keeps older peers working unchanged.

  NOTE 🏓 is U+1F3D3, ABOVE the BMP, so it is a surrogate PAIR in a JS string:
  "🏓".length === 2 and msg[0] is only the high surrogate.  ⚪ is U+26AA and IS
  in the BMP, so it is one code unit - the asymmetry is why an index test
  appears to half-work.  Compare code points; index with [...msg].
*/

export const PING = "🏓"; // server -> client (the serve)
export const PONG = "⚪"; // client -> server (the ball comes back)
export const PING_CP = PING.codePointAt( 0 );
export const PONG_CP = PONG.codePointAt( 0 );

export const DEFAULT_PING_INTERVAL = 25000; // how often the server serves
export const DEFAULT_PING_TIMEOUT = 20000;  // extra grace before declaring the peer gone

/*
  The cadence rides along as code points, biased into the astral planes so the
  value can never land in the surrogate block (U+D800-U+DFFF): a lone surrogate
  is not valid UTF-8 and comes back as U+FFFD, which would silently mangle any
  interval between 55296 and 57343 ms.  Biasing also keeps every payload
  character a surrogate pair, so decoding by code point is uniform.
*/
export const HB_BIAS = 0x10000;
export const hbEncode = ( ms )=>String.fromCodePoint( ms + HB_BIAS );

// first code point of a message, without spreading it - [...msg] is O(length)
// and would allocate an element per character of a 200KB body just to look at
// its first one.
export function firstCodePoint( msg ) {
	return ( "string" === typeof msg && msg.length ) ? msg.codePointAt( 0 ) : -1;
}

export function isHeartbeat( msg ) {
	const cp = firstCodePoint( msg );
	return cp === PING_CP || cp === PONG_CP;
}

/*
  The serving half: sends a ping every `interval` and calls `close` once the
  peer has been silent for interval+timeout.

  `send` writes a string.  `close( code, reason )` closes the socket; whatever
  the caller does on close (drop the client, forget the system) then runs.
  `interval: 0` or false means no heartbeat at all - still a responder, never a
  sender, which is how a socket opts out without opting out of answering.

  Returns { receive, stop, idle }.  Hand every raw incoming message to
  `receive` before parsing it: it returns true when the message was the
  heartbeat's own and the caller should go no further.  Every other message
  counts as proof the peer is talking, so a busy socket is never closed over
  one lost ping.
*/
export function serveHeartbeat( { send, close, interval, timeout, name = "", debug = false } = {} ) {
	interval = ( interval === undefined ) ? DEFAULT_PING_INTERVAL : interval;
	timeout  = ( timeout  === undefined ) ? DEFAULT_PING_TIMEOUT  : timeout;

	let last = Date.now();
	let timer = null;
	const serve = PING + hbEncode( interval ) + hbEncode( timeout );

	function stop() {
		if( timer ) { clearInterval( timer ); timer = null; }
	}

	if( interval > 0 ) {
		timer = setInterval( ()=>{
			if( ( Date.now() - last ) > ( interval + timeout ) ) {
				debug && console.log( "heartbeat:", name || "peer", "missed it; closing" );
				stop();
				// `ws.close()` here used to be a free variable that resolved to
				// nothing in the WS class, so it threw a ReferenceError straight
				// into the surrounding catch: the timer stopped, no close was
				// ever sent, and the dead socket stayed on every list it was on.
				try { if( close ) close( 1001, "no response to heartbeat" ); }
				catch( err ) { }
				return;
			}
			try { send( serve ); } catch( err ) { }
		}, interval );
		// never the reason a process will not exit
		if( timer && timer.unref ) timer.unref();
	}

	return {
		receive( msg ) {
			last = Date.now();
			const cp = firstCodePoint( msg );
			if( cp === PONG_CP ) return true;
			// a peer that serves as well (two managers watching each other) is
			// answered rather than ignored
			if( cp === PING_CP ) { try { send( PONG ); } catch( err ) {} return true; }
			return false;
		},
		stop,
		get idle() { return Date.now() - last; },
	};
}

/*
  The answering half: replies to a ping and watches for the next one.

  The watchdog is only ever armed by receiving a ping, so a server that sends
  none never trips it.  On a miss, `close` is called - the caller's own close
  handling (reconnect, reset the page) then runs, rather than this pretending
  the socket is still good.

  Returns { receive, stop }; `receive` takes the raw message and returns true
  when it was heartbeat traffic.
*/
export function answerHeartbeat( { send, close, name = "", debug = false } = {} ) {
	let timer = null;

	function clear() {
		if( timer ) { clearTimeout( timer ); timer = null; }
	}

	function arm( interval, timeout ) {
		clear();
		const budget = ( interval || DEFAULT_PING_INTERVAL ) + ( timeout || DEFAULT_PING_TIMEOUT );
		timer = setTimeout( ()=>{
			timer = null;
			debug && console.log( "heartbeat:", name || "server", "missed its ping; closing" );
			try { if( close ) close( 1001, "no heartbeat from server" ); }
			catch( err ) { }
		}, budget );
		if( timer && timer.unref ) timer.unref();
	}

	return {
		receive( msg ) {
			const cp = firstCodePoint( msg );
			if( cp === PING_CP ) {
				try { send( PONG ); } catch( err ) { }
				// spread to index by character - the ping and both payload
				// values are surrogate pairs, so msg[1]/msg[2] would land
				// mid-pair.  Only here, where the string is three characters.
				const parts = [ ...msg ];
				arm( parts[1] ? parts[1].codePointAt( 0 ) - HB_BIAS : 0
				   , parts[2] ? parts[2].codePointAt( 0 ) - HB_BIAS : 0 );
				return true;
			}
			if( cp === PONG_CP ) return true; // our own ping answered
			return false;
		},
		stop: clear,
		get armed() { return !!timer; },
	};
}
