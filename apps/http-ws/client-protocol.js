
import {Events} from "../events/events.mjs"
import {JSOX} from "/node_modules/jsox/lib/jsox.mjs"
import {answerHeartbeat} from "./heartbeat.mjs"

// The heartbeat lives in ./heartbeat.mjs, shared with the serving side in
// server-protocol.mjs and with anything driving a raw socket.  This side only
// answers, and watches for the next ping it was promised - that watchdog is
// what lets a browser notice a server that went away without closing.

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
		const source = new URL( import.meta.url ).origin
		ThisProtocol.ws = new WebSocket( this_.server, protocol );
		if( this_.beat ) this_.beat.stop();
		this_.beat = answerHeartbeat( { name: this_.server, debug: Protocol.debug
			, send: ( msg )=>this_.send( msg )
			, close: ( code, reason )=>{
				const ws = this_.ready ? ThisProtocol.ws : null;
				if( ws ) ws.close( code, reason );
			} } );
		ThisProtocol.ws.onmessage = (evt)=>Protocol.onmessage.call( this_, evt) ;
		ThisProtocol.ws.onclose = (evt)=>Protocol.onclose.call( this_, evt) ;
		ThisProtocol.ws.onerror = (evt)=>Protocol.onerror.call( this_, evt) ;
		ThisProtocol.ws.onopen = (evt)=>Protocol.onopen.call( this_, evt) ;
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

	static onopen( evt ) {
		const ThisProtocol = Object.getPrototypeOf( this ).constructor;
		ThisProtocol.on( "open", true );
		this.on( "open", true );
	}

	static onclose( evt ){
		// the subclass holds ws; the private statics live on Protocol itself and aren't inherited,
		// so they're called on Protocol, never on the subclass
		const ThisProtocol = Object.getPrototypeOf( this ).constructor;
		if( this.beat ) { this.beat.stop(); this.beat = null; }
		Protocol.debug && console.log( "close?", this, evt );
		const event = this.on( "close", [evt.code, evt.reason] );
		ThisProtocol.ws = null;
		if( evt.code === 1000 ) this.connect();
		else setTimeout( this.connect.bind(this), 5000 );
	}

	static onerror( evt ){
		Protocol.debug && console.log( "error?", this, evt );
		//const event = this.on( "close", [evt.code, evt.reason] );
		//Protocol.ws = null;
		//if( evt.code === 1000 ) this.connect();
		//else setTimeout( this.connect.bind(this), 5000 );
	}

	static onmessage( evt ) {
		Protocol.debug && console.log( "got:", this, evt );
		// answered and re-armed there; the cadence comes from the server so
		// this side needs no configuration of its own, and heartbeat traffic is
		// never dispatched to the app.
		if( this.beat && this.beat.receive( evt.data ) ) return;

		const msg = JSOX.parse( evt.data );
		if( !this.on( msg.op, msg ) ){
			Protocol.debug && console.log( "Unhandled message:", msg );
		}
	}

	send( msg ) {
		const ws = this.#Protocol.ws;
		if( ws && ws.readyState ) {
			if( "object" === typeof msg ) {
				ws.send( JSOX.stringify(msg) ); 
			} else
				ws.send( msg );	
		} else {
			Protocol.debug && console.log( "Protocol socket is still connecting readystate", ws.readyState );
		}
	}
	close( code, reason ) {
		return this.ws.close( code, reason );
	}

} 

