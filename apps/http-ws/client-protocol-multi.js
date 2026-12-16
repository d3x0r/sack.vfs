
import {Events} from "../events/events.mjs"
import {JSOX} from "/node_modules/jsox/lib/jsox.mjs"
import {answerHeartbeat} from "./heartbeat.mjs"

// The heartbeat lives in ./heartbeat.mjs, shared with the serving side in
// server-protocol.mjs.  Here the watchdog hangs off each socket rather than off
// the protocol object: this variant binds its handlers per socket, so one timer
// on `this_` was shared by every socket it had open and the last ping to arrive
// on any of them kept all of them looking alive.

export class Protocol extends Events {
	static debug = false;
	protocol = null;
	server = new URL(import.meta.url).origin.replace("http","ws") || location.origin.replace("http","ws");
	#Protocol = Protocol; // this is the proper class container of the implemented protocol
	get debug() {
		return Protocol.debug;
	}
	set debug(val) {
		Protocol.debug = val;
	}
	// server defaults to location this script ws loaded from
	// normally only have to specify the protocol.
	constructor( protocol, server ){
		super();
		if( server ) this.server = server.replace("http","ws");
		this.#Protocol = Object.getPrototypeOf( this ).constructor;
		this.#Protocol.ws = null; // allocate static ws member.
		this.protocol = protocol;
		if( protocol )
			Protocol.connect(protocol, this);
	}

	static connect(protocol, this_) {
		const ThisProtocol = this_.#Protocol;//Object.getPrototypeOf( this ).constructor;
		ThisProtocol.ws = new WebSocket( this_.server, protocol );
		ThisProtocol.ws.onmessage = Protocol.onmessage.bind( this_, ThisProtocol.ws );
		ThisProtocol.ws.onclose = Protocol.onclose.bind( this_, ThisProtocol.ws );
		ThisProtocol.ws.onopen = Protocol.onopen.bind( this_, ThisProtocol.ws );
		{
			const ws = ThisProtocol.ws;
			ws.beat = answerHeartbeat( { name: this_.server, debug: Protocol.debug
				, send: ( msg )=>this_.send( msg )
				, close: ( code, reason )=>{
					if( ws.readyState === 1 ) ws.close( code, reason );
				} } );
		}
		return ThisProtocol.ws;
	}

	get ready() {
		if( this.#Protocol.ws )
			if( this.#Protocol.ws.readyState == 1 ) return true;
		return false;
	}
	
	connect() {
		return Protocol.connect( this.protocol, this );
	}

	static onopen( ws, evt ) {
		const ThisProtocol = Object.getPrototypeOf( this ).constructor;
		ThisProtocol.on( "open", true );
		this.on( "open", true );
	}

	static onclose( ws, evt ){
		const Protocol = Object.getPrototypeOf( this ).constructor;
		if( ws && ws.beat ) { ws.beat.stop(); ws.beat = null; }
		Protocol.debug && console.log( "close?", this, evt );
		const event = this.on( "close", [ws, evt.code, evt.reason] );
		Protocol.ws = null;
		if( evt.code === 1000 ) this.connect();
		else setTimeout( this.connect.bind(this), 5000 );
	}

	static onmessage( ws, evt ) {
		Protocol.debug && console.log( "got:", this, evt );
		// answered and re-armed there; the cadence comes from the server, so
		// this side needs no configuration of its own and heartbeat traffic is
		// never dispatched to the app.
		if( ws && ws.beat && ws.beat.receive( evt.data ) ) return;
		const msg = JSOX.parse( evt.data );
		if( !this.on( msg.op, [ws, msg] ) ){
			Protocol.debug && console.log( "Unhandled message:", msg );
		}
	}

	send( msg ) {
		const ws = this.#Protocol.ws;
		if( ws && ws.readyState === 1 ) {
			if( "object" === typeof msg ) {
				ws.send( JSOX.stringify(msg) ); 
			} else
				ws.send( msg );	
		} else {
			Protocol.debug && console.log( "Protocol socket is not in open readystate", ws.readyState );
		}
	}
	close( code, reason ) {
		return this.ws.close( code, reason );
	}

} 

