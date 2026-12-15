
import {sack} from "sack.vfs"
import {openServer} from "./server.mjs"
import {Events} from "../events/events.mjs";
import {serveHeartbeat, isHeartbeat} from "./heartbeat.mjs"
const JSOX = sack.JSOX;
const debug_ = false;

// The heartbeat lives in ./heartbeat.mjs, so the serving side here, the
// answering side in client-protocol.js and anything driving a raw socket all
// speak the one wire format instead of three copies of it.
function loopBack( that, to ) {

	return function f( ws ) {
		to.call(that, this, ws);
	}
}

export class Protocol extends Events {
	protocol = null;
	server = null;
	#opts = null;
	get opts() { return this.#opts }
	#keepAlive = false;
	#closed = [];
	static #WS = null;
	/** 
	 * @param {object} opts - options for the protocol
	 */ 
	constructor( opts ) {
		super();
		this.#opts = opts|| { resourcePath:"ui", port:Number(process.env.PORT)||4321 };
		// resource path is from current working directory (where it ran from)
		if( opts && opts.protocol ) Protocol.protocol = opts.portocol;
		/*
		 * A subclass may define fileHeaders( req, res, headers, info ) to set the
		 * headers sent with each static file (caching, for one).  Change
		 * `headers` in place; return false after answering the request itself.
		 * Without it, files go out as they always have, with no cache headers.
		 */
		if( typeof this.fileHeaders === "function" && !this.#opts.fileHeaders )
			this.#opts.fileHeaders = ( ...args )=>this.fileHeaders( ...args );
		if( "WS" in this.#opts ) {
			Protocol.#WS = opts.WS;
		}
		this.server = openServer( this.#opts 
					, loopBack( this, this.#accept ), loopBack( this, this.#connect ) );
		//this.on( "close", )
	}

	#accept( server, ws ) {
		//console.log( "this, server, ws", this, server, ws );
		const results = this.on( "accept", ws );
		if( results && results.length > 0 ) {
			if( results.includes( true ) ) server.accept();
			else server.reject();
			return;			
		}
		const protocol = ws.headers['Sec-WebSocket-Protocol'] || (ws.headers['Sec-Websocket-Protocol'] /* horray for heroku*/);
		if( this.protocol && protocol != this.protocol ) {
			console.log( "protocol failed:", protocol. Protocol.protocol );
			this.reject();
			return;
		}

		server.accept();
	}

	#connect(ws) {
		const myWS = Protocol.#WS?new Protocol.#WS(ws, this) : new WS( ws, this );
		const this_ = this;
		//console.log( "--------------- NEW CONNECTION ------------------" );
		const results = this.on( "connect", [ws, myWS] );
		ws.onmessage = handleMessage;
		ws.onclose = handleClose;

		const parser = sack.JSOX.begin( 
			(object)=>Protocol.#dispatchMessage(this_, myWS,object) );

		if( results && results.length ) {
			// assume the on-connect provdies its own open/close handlers
			if( results.includes( true ) ) return;
		}

		function handleClose(code, reason) {
			myWS.timeout = false;
			if (!this_.#closed.length) {
				setTimeout(() => {
					this_.#closed.forEach((c) => {
						try {
							this_.on("close", [c.ws, c.code, c.reason]);
							c.ws.on("close", [c.code, c.reason]);
						} catch (err) {
							console.error("Error handling deffered close event:", err);
						}
					});
					this_.#closed.length = 0;
				}, 5);
			}
			this_.#closed.push({ ws: myWS, code, reason });
		}

		function handleMessage( msg ) {
			// the heartbeat has to be told about every message, not just its
			// own: these branches return before parser.write(), so nothing
			// else reaches #dispatchMessage, and a socket carrying nothing but
			// app traffic would otherwise be closed at interval+timeout.
			if( myWS.beat && myWS.beat.receive( msg ) ) return;
			const result = this_.on( "message", [ws,msg])
			//console.log( "handle message:", result, msg );
			if( !result || ! result.reduce( (acc,val)=>acc|=!!val, false ) ) {
				const res2 = myWS.on("message",[ws,msg]);
				//console.log( "socket handler?", res2, msg )
				if( !res2 || ! res2.reduce( (acc,val)=>acc|=!!val, false ) )
					parser.write( msg );
			}
		}
	}
	static #dispatchMessage(protocol, ws, msg ) {
		// heartbeats are intercepted in handleMessage before the parser ever sees
		// them, so nothing heartbeat-shaped reaches here; msg is a parsed object.
		debug_ && console.log( "invoking handler for:", msg.op, msg )
		protocol.on( msg.op, [ws, msg] );
	}
	addFileHandler( ) {
		//console.log( "Adding websocket handler for 'get'" );
		this.on( "get", (myWS,msg)=>{
			let response = {
				headers:null,
				content:null,
				status : 0,
				statusText : "Ok",
			}
			// this gets passed to 
			const url = new URL( msg.url );
			debug_ && console.log( "url parts:", url, url.message );
			this.server.handleEvent ( {url:url.pathname,
						connection: {
							headers:{}, remoteAddress:"myRemote" }
				}, {
				set statusText(val) {
					response.statusText = val;
				},
				get statusText() {
					return response.statusText;
				},
				writeHead(A,B) {
					response.status = A;
					response.headers = B;
				},
				end( content ) {
					response.content = content;
					//console.log( "Reply with got and content?", response );
					myWS.send( { op:"got", id:msg.id, response } );
				},
			} );
		} );
	}
}




export class WS extends Events{
	ws = null;
	#protocol = null; 
	#keepAlive = false;
	beat = null;      // the serving heartbeat, while keepAlive is on
	constructor(ws,protocol){
		super();
		this.ws = ws;
		this.#protocol = protocol;
	}
	/**
	 * send a message - with automatic JSOX encoding if the message is an object.
	 * @param {*} msg - message to send to the server, if an object, it will be sent as a JSOX object, otherwise it will be sent as a literal string.
	 */
	send( msg ) {
		if( this.ws.readyState === 1 ) {
			if( "object" === typeof msg ) 
				this.ws.send( JSOX.stringify(msg) ); 
			else
				this.ws.send( msg );	
		} else {
			console.trace( "Would have written to a closed or accepting socket...", this.ws.readyState );
		}
	}
	/**
	 * emit an event to the server
	 * @param {*} cmd - string command to genereate
	 * @param {*} data - data to send with the command, if an object, it will be sent as a JSOX object,
	 *                   otherwise it will be sent as a JSOX object with the key being the command.
	 */
	emit( cmd, data ){
		if( "object" === typeof data ) {			
			this.ws.send( JSOX.stringify(Object.assign( {op:cmd}, data )) );
		} else
			this.ws.send( JSOX.stringify({ op:cmd, [cmd]:data }) );
	}


	set keepAlive( val ) {
		this.#keepAlive = val;
		if( this.beat ) { this.beat.stop(); this.beat = null; }
		if( !val ) return;
		// heartbeat; pingInterval:0 (or false) disables sending it entirely,
		// while answering a peer's ping still works.
		const opts = this.#protocol.opts || {};
		this.beat = serveHeartbeat( {
			  interval: ( "pingInterval" in opts ) ? opts.pingInterval : undefined
			, timeout:  ( "pingTimeout"  in opts ) ? opts.pingTimeout  : undefined
			, name: "client"
			, debug: debug_
			, send: ( msg )=>this.send( msg )
			, close: ( code, reason )=>this.ws.close( code, reason )
			} );
	}
	get keepAlive( ) {
		return this.#keepAlive;
	}
	// kept for anything that read it: when the peer was last heard from
	get lastPong( ) {
		return this.beat ? ( Date.now() - this.beat.idle ) : 0;
	}

}

//export const protocol = new Protocol();
