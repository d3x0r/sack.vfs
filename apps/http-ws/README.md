
# Http-ws application

This is a shell static web resource server, and websocket endpoint.
Environment variables `SSL_PATH` and `SSL_HOST` are used to enable HTTPS.  `SSL_PATH` specifies
the root directory to find 'fullchain.pem' and 'privkey.pem' which are standard names Lets Encrypt 
uses at this time.  `SSL_HOST` specifies a list of tilde(~) separated names in the certificate.  
If `SSL_HOST` is not set, the names are taken from the certificate itself.

To serve several certificates (one per site) both variables may be JSOX arrays; `SSL_HOST` is
positional with `SSL_PATH`, and an omitted entry is again filled from that certificate:

```
export "SSL_PATH=['/etc/letsencrypt/live/app.d3x0r.org','/etc/letsencrypt/live/sideplayr.com']"
export "SSL_HOST=['app.d3x0r.org','www.sideplayr.com']"
```

An omitted or empty `SSL_HOST` entry takes its names from that certificate.  An entry of `*` or
`null` means *match anything*: the certificate is registered without a name, and is used whenever
the requested server name matches nothing, or the client sends no server name at all (e.g. a bare
IP address).  Here the first certificate answers only its own names and the second answers
everything else:

```
export "SSL_HOST=['','*']"
```

The certificate presented is chosen by the server name (SNI) the client sends.  Without a default
entry, a request for an unknown name is rejected during the TLS handshake.

More advanced configurations are possible, the server can specify multiple hosts strings each with
their own certificates and keys.  The server will switch to use one that matches the server requested
in the initial TLS request; otherwise the connection will be terminated.

The default is to read this project's root directory + `certgen` + cert_chain.pem and rootkeynopass.prv. 
Should go without saying this should only be done for local testing purposes.

## Usage


``` js
import {openServer} from "/node_modules/sack.vfs/apps/http-ws/server.mjs";
//import {openServer} from "sack.vfs/http-ws";
import {JSOX} from "/node_modules/jsox/lib/jsox.mjs";  

const server = openServer( { /* options */ }, accept, connect );

function accept(ws ) {
	/* `this` is the server socket handle.
    */
	const proto = ws.headers['Sec-WebSocket-Protocol'] || (ws.headers['Sec-Websocket-Protocol'] /* horray for heroku*/);
	if( 'Sec-Websocket-Protocol' in ws.headers )
		setTimeout( ()=>keepAlive( ws ), 15000 ); // keep alive for heroku

	// check protocol(s) to see if this should be accepted.
	this.accept();
	// this.reject(); // do not accept; reject gracefully with an HTTP response.
}

function connect(ws) {
	ws.onopen = opened;
	ws.onmessage = handleMessage;

	function opened() {
		// this is a good place for the server to announce the current state.
		const msg = { op: "init" /*, extra:"parameters" */ };
		ws.send( JSOX.stringify( msg ) );
	}

	function handleMessage( msg ) {

		// if msg is a string, it was text.
		// if msg is an ArrayBuffer, it was a binary message.

		const parsed = JSOX.parse( msg );
		switch( parsed.op ) {
		default:
			console.log( "Unhandled message:", parsed );
			break;
		}
	}
}


```

### Server Options

|Name|Type|Default|Description|
|---|---|---|---|
| resourcePath | string | "." | Where static reousrce base path is |
| npmPath | string | "." | Where node_modules for this project can be found |
| port | number | process.env.PORT or 8080 | port to open server on |
| - see also - |  |  | [core websocket server options](../../README_WSS.md#server-options) |


## CJS loading

Alternatively using require syntax, replace the imports at the top of the script.

``` js

const openServer = require( "sack.vfs/apps/server.js" );
const JSOX = require( "jsox" );

```

## Protocol

A simple protocol, as put forth by Mozilla's sample application https://hacks.mozilla.org/2012/03/browserquest, is described below.

The first thing one needs is a message identifier. Something short like 'op' for the operation the message is 
carying.  Could be 'do' or whatever, but 'op' is a nice standard that rarely conflicts with optional parameters.

In addition to an operation, there are often additional parmeters associated with a request.  These additional parameters
can be built into the message object, below is a sample.

``` js

const msg = { op: "doSomething",
	delay: 5000,
   text: "Hello World!" };

```

So for a command/event 'doSomething' it is probably expecting 2 arguments `delay` and `text` such that maybe that turns into
a command to echo a string on the server.

``` js

switch( msg.op ) {
case "doSomething":
	setTimeout( ()=>console.log( msg.text ), msg.delay );
	break;
/* and your typical default handler */
}

```

This might be encoded for transport using JSON, but a more complex object might use JSOX which can tranport `Date()` and, 
binary buffers, along with a variety of other types that self revive as appropriate core JS objects; additional
user encoding/decoding can be registered to revive application specific classes directly.


## Client

This is an example client; the browser side code can of course take any form you desire, this is just a 
quick summary that would work.

### Client Protocol

The protocol field can be any string; it can also be an array of strings. There are edge cases between what browsers
encode for the argument and what the server receives. A string works on all browsers; while null, and arrays containing
empty and null members might not work as expected(?).

See also [JSOX](https://github.com/d3x0r/jsox#readme), which is an extended JSON and accepts any JSON, or JSON(5,6).
Stringify encodes additional native tyeps like Date(); which should exist as a primitive.

``` js

import {JSOX} from "/node_modules/jsox/lib/jsox.mjs"

const local = {
 	ws: null;
}

// this starts a local connection
function connect() {
	// this works generally to replace the http source with a ws source preserving the port.
	// "Tasks" 
  	const ws = new WebSocket(location.protocol.replace( "http", "ws" )+"//"+location.host+"/", "Protocol");
	local.ws = ws;
	ws.onopen = function() {
    // Web Socket is connected. You can send data by send() method.
    //ws.send("message to send"); 
    //ws.send( JSOX.stringify( { op: "subscribe", group:"lobby" } ) );
	};
	ws.onmessage = function (evt) { 
  		const received_msg = evt.data; 
		processMessage( JSOX.parse( received_msg ) );
	};
	ws.onclose = function(evt) { 
		// evt has 'code' and 'reason'
		setTimeout( ()=>connect(), 5000 );  // reconnect after 5 seconds.
		// websocket is closed. 
	};

	function processMessage( msg ) {
		switch( msg.op ) {
		default:
			console.log( "Unhandled operation:", msg.op, "with details:", msg );
		}
	}


}
connect();

```

## Micro Express

Includes a simple router which can be applied to a server mentioned above.

Supports only most basic express-like interface.  Route matching can be done by String or RexExp.
`use()` handlers match a path prefix and `all()` handlers match a route for any HTTP method.
When a matching handler calls `next()`, routing falls through to the next matching handler or the static resource handler.

``` js
import {uExpress} from "sack.vfs/http-ws/uexpress.mjs"

const app = uExpress();
app.get( "/Token", (req,res)=>{
	console.log( "Mapped reqeust to handler." );
		res.writeHead( 200 );
		res.end( "<HTML><HEAD><title>200</title></HEAD><BODY>Routed Successfully.</BODY></HTML>");

	//res.send();
} );

```

## Websocket quick service (server/node side)

Importing protocol.mjs

This defaults to using location.origin as where to connect back to. 
Protocol supports 'on' events, and then the protocol can just implement send and receive events.

See also apps/http-ws/protocol-example

```
import {Protocol} from "sack.vfs/client-protocol";

class MyProtocol extends Protocol {
	constructor(  ) {
		super( "MyProtocol" );
	}
}

class MyOtherProtocol extends Protocol {
	constructor(  ) {
		// alternatively a location to connect to may be specified...
		// the Protocol module defaults to the location that served the client-protocol script
		// (from import.meta.url)
		super( "MyProtocol", "http://otherhost:5541/url" );
	}
}


```

Server...

```
import {Protocol} from "sack.vfs/protocol";

class MyProtocol extends Protocol {
	constructor( opts ) {
		super( opts );

		// optional message handler handle messages...
		// messages will be handled this, and will not be routed further
		// if this returns a non falsy value; otherwise they will be routed 
		// directly to registered `on` handlers.
		// ws.ws is the real websocket handle
		this.on( "message", (ws,msg)=>{
			
		} )

		// optional connection handler; the ws is the bare object, WS as the second parameter
		// is a wrapped 'ws' object that provides 'send()' and 'emit()' methods.
		// the second, WS object is what is sent to message handlers.
		// WS.ws is the real websocket handle
		this.on( "connect", (ws,WS)=>{
			
		} )

		const closeEvent = this.on( "close", (ws,code,reason)=>{
			// handle close  on the socket ; ws is wrapped ws object...
			// ws.ws is the real websocket handle.
		})
	}
}


//const protocol = new MyProtocol( {port:5252 } );

// otherwise users of 
protocol can use protocol.on( "msgtype" ) where "msgtype" will be the command of 'op' contained in a mesage.

```

There are several ways one can send a message.  The builtin protocol routes replies on the
message content `op` field.  Emit can be used to abstract the requirment of knowing that.

``` js

const protocol = new MyProtocol( {port:1234, protocol:"protocol", resourcePath:"../ui" });

protocol.on( "asdf", (ws,msg)=>{
	/* process asdf event message */
	ws.emit( "asdfReply", {message:"data"}); // sends {op:"asdfReply", message:"data"}
	ws.emit( "asdfReply", "data");           // sends {op:"asdfReply", asdfReply:"data" }
	ws.send( {op:"asdfReply", ok:true });    // sends JSOX formatted object literal.
})

```
