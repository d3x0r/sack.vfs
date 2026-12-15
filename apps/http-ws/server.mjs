
//const sack = require( "sack.vfs" );
//const path = require( "path" );

import {sack} from "sack.vfs";
import {Events} from "../events/events.mjs";
import {uExpress} from "./uexpress.mjs";
//import path from "path";


const disk = sack.Volume();

const myPath = import.meta.url.split(/\/|\\/g);
const tmpPath = myPath.slice();
tmpPath.splice( 0, 3 );
tmpPath.splice( tmpPath.length-1, 1 );
const parentRoot = (process.platform==="win32"?"":'/')+tmpPath.slice(0,-2).join( '/' );

let packageRoot = null;
{
	let here = (sack.Volume.cwd||".").split(/[\/\\]/);
	let leader = here.length;
	while( !packageRoot && leader > 0 ) {
		const root = here.slice(0,leader--).join('/');
		if( disk.exists( root + "/package.json" ) ) {
			if( disk.isDir( root + "/node_modules" ) ) {
				packageRoot = root;
				break;
			}
		}
	}
}

const path = {
	basename(path) {
		const lastDot = path.lastIndexOf( "." );
		if( lastDot > 0 ) return path.substring( 0, lastDot );
		return path;
		
	},
	dirname(path) {
		const lastSlash = path.lastIndexOf( '/' );
		if( lastSlash > 0 ) return path.substring(0,lastSlash);
		return "";
	},
	extname(path) {
		const lastDot = path.lastIndexOf( "." );
		if( lastDot > 0 ) return path.substring( lastDot );
		return "";
	}
}


function read( name ) {
	try {
		const data = sack.Volume.readAsString( name );
		return data;
	} catch(err) {
		console.log( "Failed to load cert:", name );
		return undefined;
	}
}

// SSL_PATH and SSL_HOST may be a plain string (one certificate) or a JSOX
// array of strings, e.g.
//    SSL_PATH="['/etc/letsencrypt/live/a.org','/etc/letsencrypt/live/b.com']"
//    SSL_HOST="['a.org','www.b.com']"
// SSL_HOST is positional with SSL_PATH.  Within one entry names may be
// tilde(~) separated as before.  An omitted or empty entry takes the names
// from that certificate.  An entry of "*" or null registers the certificate
// with no name at all, which the TLS layer uses as the catch-all: it answers
// any SNI that matches nothing, and any connection that sends no SNI.
function envList( name ) {
	const val = process.env[name];
	if( !val ) return [];
	const trimmed = val.trim();
	if( trimmed[0] === '[' ) {
		try {
			const parsed = sack.JSOX.parse( trimmed );
			if( parsed instanceof Array ) return parsed.map( v=>( v === null || v === undefined ) ? null : String( v ) );
		} catch( err ) {
			console.log( "Failed to parse", name, "as a JSOX array:", err.message );
		}
	}
	return [ val ];
}

// resolve one SSL_HOST entry against its certificate; returns null for the default host.
function resolveHost( host, cert, from ) {
	// "*" and null both mean "match anything": register the certificate with no
	// name, and the TLS layer falls back to it for any name it cannot match.
	if( host === null || host === "*" ) return null;
	if( !host ) {
		host = sack.TLS.hosts( cert ).join( "~" );
		if( host )
			console.log( "Using certificate hosts for", from, ":", host );
		else {
			console.log( "No hosts in certificate", from, "; using it as the default host" );
			return null;
		}
	}
	return host;
}

function loadCerts() {
	//SSLCertificateFile /etc/letsencrypt/live/d3x0r.org/fullchain.pem
	//SSLCertificateKeyFile /etc/letsencrypt/live/d3x0r.org/privkey.pem
	const sslPaths = envList( "SSL_PATH" );
	const sslHosts = envList( "SSL_HOST" );
	const result = [];
	if( !sslPaths.length ) {
		const from = parentRoot + "/certgen";
		const cert = read( from + "/cert-chain.pem" );
		if( !cert ) return result;
		const key = read( from + "/rootkeynopass.prv" );
		result.push( { host: resolveHost( sslHosts[0], cert, from ), cert, key } );
		return result;
	}
	for( let n = 0; n < sslPaths.length; n++ ) {
		const sslPath = sslPaths[n];
		if( !sslPath ) continue;
		const cert = read( sslPath + "/fullchain.pem" );
		if( !cert ) continue;
		const key = read( sslPath + "/privkey.pem" );
		result.push( { host: resolveHost( sslHosts[n], cert, sslPath ), cert, key } );
	}
	return result;
}

const sslCerts = loadCerts();
// first (or only) certificate; kept for callers that override cert/key in serverOpts.
const certChain = sslCerts.length ? sslCerts[0].cert : undefined;
const certKey = sslCerts.length ? sslCerts[0].key : undefined;

const encMap = {
		'.gz':'gzip'
};

const extMap = { '.js': 'text/javascript'
              ,  '.mjs':'text/javascript'
              ,  '.css':'text/css'
              ,'.json':'text/javascript'
              ,'.png':'image/png'
              ,'.html':'text/html'
              ,'.htm':'text/html'
              ,'.jpg':'image/jpg'
              ,'.webm':'video/webm'
              ,'.mp4':'video/mp4'
              ,'.svg':'image/svg+xml'
              ,'.wav':'audio/wav'
              ,'.crt':'application/x-x509-ca-cert'
              ,'.pem':'application/x-pem-file'
              ,'.wasm': 'application/wasm'
              , '.asm': 'application/wasm' 
              , '.bat':'application/x-msdownload'
              , '.dll':'application/x-msdownload'
              , '.exe':'application/x-msdownload'
              , '.cmd':'application/x-msdownload'
              , '.com':'application/x-msdownload'
              , '.msi':'application/x-msdownload'
              , ".gltf":"model/gltf+json"
              , ".glb":"model/gltf+binary"
              , ".obj":"model/obj"
              , ".bin":"application/octet-stream"
              , ".mtl":"model/mtl"
		}

const requests = [];
let reqTimeout = 0;
let lastFilePath = null;
function logRequests() {
	const log = requests.join(', ');
	requests.length = 0;
	console.log( "Requests:", log );
}

function decodeRequestURI( uri ) {
	try {
		return decodeURI( uri );
	} catch( err ) {
		return uri;
	}
}


/**
 * What fileHeaders() is told about a file it is about to serve.
 * `written` (Date) and `length` come from the directory entry, so a hook can
 * build Last-Modified / ETag without reading the file.
 */
function fileInfo( filePath, contentType, url ) {
	const slash = Math.max( filePath.lastIndexOf( "/" ), filePath.lastIndexOf( "\\" ) );
	const entry = disk.dir( filePath.substring( 0, slash ) || ".", filePath.substring( slash + 1 ) )
		.find( e=>!e.folder );
	return { url, filePath, contentType
	       , written: entry ? new Date( entry.written ) : null
	       , length: entry ? entry.length : -1 };
}

//exports.getRequestHandler = getRequestHandler;
export function getRequestHandler( serverOpts ) {
	serverOpts = serverOpts || {};
	const resourcePath = serverOpts.resourcePath || process.env.RESOURCE_PATH || ".";
	const commonPath = serverOpts?.commonPath || process.env.COMMON_PATH || ".";
	const npm_path = serverOpts.npmPath || process.env.NPM_PATH || ".";
	// Which packages under npmPath may be served over /node_modules/.  The three
	// defaults are what this server has always allowed; `allowModules` (an array
	// of module names, or ALLOW_MODULES as a comma separated list) adds to them,
	// so an app can publish e.g. "simple-keyboard" to its pages without every
	// http-ws server having to.  Scoped names ("@scope") and subpaths
	// ("sack.vfs/apps") both work.
	const allowedModules = [ "@d3x0r", "jsox", "sack.vfs/apps" ].concat(
		  serverOpts.allowModules
		|| ( process.env.ALLOW_MODULES ? process.env.ALLOW_MODULES.split( "," ) : [] ) );
	const allowedModulePaths = allowedModules
		.map( name=>String(name).trim().replace( /^\/+|\/+$/g, "" ) )
		.filter( name=>name.length )
		.map( name=>"/node_modules/" + name );
	// match whole path segments, so "simple-keyboard" does not also allow
	// "simple-keyboard-something-else"
	function moduleAllowed( url ) {
		return allowedModulePaths.some( allowed=>
			   url === allowed
			|| url.startsWith( allowed + "/" ) );
	}
	//console.log( "basic handler:", resourcePath, npm_path );
	return function( req, res ) {

		if( typeof req.url === "undefined" ) {
			console.log( "Bad request:", req );
			return false;
		}
		if( typeof req.url === "null" ){
			console.log( "Bad request:", req );
			return false;
		}
		/*
			this is the request remote address if required....
		const ip = ( req.headers && req.headers['x-forwarded-for'] ) ||
			 req.connection.remoteAddress ||
			 req.socket.remoteAddress ||
			 req.connection.socket.remoteAddress;
		*/
		//const resource_path = serverOpts.resourcePath || ".";
		const paths = [];

		if( req.url[req.url.length-1] === "/" ) req.url += "index.html";

		if( req.url.startsWith( "/common/" ) ) {
			paths.push( commonPath );
			req.url = req.url.replace("/common", "" );
		} else if( req.url.startsWith( "/http-ws/" ) ) {
			paths.push( "." );
			req.url = req.url.replace("/http-ws", "" );
		} else if( req.url.startsWith( "/node_modules/" ) && moduleAllowed( req.url ) ) {
				if( npm_path instanceof Array ) paths.push( ...npm_path );
				else paths.push( npm_path );
		} else if( resourcePath instanceof Array ) paths.push(...resourcePath);
			else paths.push( resourcePath );
		lastFilePath = '';
		for( let rpath of paths ) {

			let filePath = rpath + decodeRequestURI(req.url);
			let extname = path.extname(filePath);		
			let contentEncoding = encMap[extname];
			if( contentEncoding ) {
				extname = path.extname(path.basename(filePath,extname));
			}
	   
			// if the name doesn't end in a slash, should generate a redirect to content... 
			if( disk.isDir( filePath ) ) {filePath += "/index.html"; extname = ".html"; }
	   
			const contentType = extMap[extname] || "text/plain";
			if( disk.exists( filePath ) ) {
				const headers = { 'Content-Type': contentType, 'Access-Control-Allow-Origin' : req.connection.headers.Origin };
				if( contentEncoding ) headers['Content-Encoding']=contentEncoding;
				// Let the application decide caching (and anything else) per file.
				// The hook may add to or change `headers`; returning false means it
				// answered the request itself (a 304, for instance) and the file is
				// not read at all.
				if( serverOpts.fileHeaders
				   && serverOpts.fileHeaders( req, res, headers, fileInfo( filePath, contentType, req.url ) ) === false )
					return true;
				const fc = disk.read(filePath );

				if( fc ) {
					res.writeHead(200, headers );
					if( req.CGI && req.CGI['🔧'] ) {
						const str = fc.toString();
						const content = str.replaceAll( /import([^\(]?\s+[^\(]?.*from\s+|)["']((?!\/|.\/|..\/)[^'"]*)["']/g, 'import$1"/$2?🔧=1+🔨=' + req.CGI['🔨'] +'"' )
						res.end( content );
					} else {
						res.end( fc );
					}
	   
					if( this.logRequests ) {
						if( requests.length !== 0 )
							clearTimeout( reqTimeout );
						reqTimeout = setTimeout( logRequests, 500 );
						requests.push( req.url + "("+filePath+")" );
					}
				} else {
					console.log( 'file exists, but reading it returned nothing?', filePath, fc );
					return false;
				}
				return true;
			} 
			lastFilePath = (lastFilePath?lastFilePath+" or ":"") + filePath;
		}
		{
			const foundModule = findModule( decodeRequestURI(req.url), req, res );
			if( foundModule ) {
				if( "object" === typeof  foundModule ) {
					const headers = { 'Content-Type': foundModule.contentType
							, 'Access-Control-Allow-Origin' : req.connection.headers.Origin
							, "Permissions-Policy": "identity-credentials-get" };
					if( contentEncoding ) headers['Content-Encoding']=contentEncoding;
					res.writeHead(200, headers );
					res.end( foundModule.content );
				   
					if( this.logRequests ) {
						if( requests.length !== 0 )
							clearTimeout( reqTimeout );
						reqTimeout = setTimeout( logRequests, 500 );
						requests.push( req.url );
					}
				}
				return true;
			}
			return false;
		}
	};
	function findModule( spec, req, res ) {
		const specPath = spec.substr( 1 ).split('/');
		let content = null;

		//console.log("Find module:", spec, leader, here );
		let n = 1;
		let a = "";
		while( n <= specPath.length && disk.isDir( a = packageRoot + "/node_modules" + "/" + specPath.slice(0,n++).join('/') ) )
			;//console.log( "still goood", a );
		const relPath = "/node_modules/" + specPath.slice(0,n-1).join('/') + "/";
		//console.log( "so we use:", a, relPath );
		//const filePart = specPath.slice(n-1);

		//console.log( "Even have node_modules..." );
		const modPath = packageRoot + relPath;
		//console.log( "Path:", modPath );
		const pkgDef = modPath + "package.json";
		if( disk.exists( pkgDef ) ) {
			const module = disk.readJSOX( pkgDef, (pkg)=>{
				res.writeHead( 301, {Location: relPath + pkg.module + "?🔧=1+🔨=" + relPath} );
						const modname = modPath + pkg.module;
							
							//content = disk.read( modname );
					} );
			res.end();
			return true;
		}
		if( content )
			return { contentType: "text/javascript", content };
		return null;
	}
}

function hookJSOX( serverOpts, server ) {
	const app = uExpress();
	server.addHandler( app.handle );

	server.app = app;
	app.get( /.*\.jsox|.*\.json6/, (req,res,next)=>{

		const headers = {
			'Content-Type': "text/javascript",
		}

		const paths = [];
		if( serverOpts.resourcePath instanceof Array ) paths.push(...serverOpts.resourcePath);
		else paths.push( serverOpts.resourcePath );
		for( let rpath of paths ) {
			let filePath;
			if( req.url.startsWith( "/common/" ) ) {
				filePath = commonPath + decodeRequestURI(req.url).replace( "/common", "" );
				paths.length =0;
			}else {
				filePath = rpath + req.url;
			}

			const config = disk.read( filePath );
			if( config ) {
				res.writeHead( 200, headers );
				// The file is pasted into a TEMPLATE LITERAL, so exactly three
				// things can break out of it: a backslash, a backtick, and ${.
				// A double quote cannot, and escaping it corrupted the data.
				// Each pattern must be a regex with /g -- a string pattern
				// replaces only the FIRST occurrence, so a file with two
				// backticks in it still produced a syntax error.
				// Backslashes go first, or the escapes added below get escaped.
				const safe = config.toString()
					.replace( /\\/g, "\\\\" )
					.replace( /`/g, "\\`" )
					.replace( /\$\{/g, "\\${" );
				const resultContent = "import {JSOX} from '/node_modules/jsox/lib/jsox.mjs';const config = JSOX.parse( `" + safe + "`);export default config;";
				res.end( resultContent );
				return;
			}
		}
		return next();
	} ) 
}

class Server extends Events {
	handlers = [];
	resourcePath = ".";
	npmPath = ".";
	app = null;
	logRequests = true; // default mode was true, but now can disable it.
	constructor( server, serverOpts, reqHandler ) {
		super();
		this.reqHandler = reqHandler;
		this.serverOpts = serverOpts;
		this.server = server;
	}
		server = null;
		//handleEvent( req, res ) {
		//	return eventHandler( req, res );
		//}
		setResourcePath( path ) {
			resourcePath = path;	
		}
		addHandler( handler ) {
			this.handlers.push( handler );
		}
		removeHandler( handler ) {
			const index = this.handlers.findIndex( h=>h===handler );
			if( index >= 0 )
				handlers.splice( index, 1 );
		}

	handleEvent(req,res) {
		try {
			for( let handler of this.handlers ) {
				if( handler( req, res, this.serverOpts ) ) {
					return true;
				}
			}
			if( !this.reqHandler( req,res ) ) {
				if( this.logRequests ) {
					if( requests.length !== 0 )
						clearTimeout( reqTimeout );
					reqTimeout = setTimeout( logRequests, 100 );
					requests.push( "Failed request: " + req.url + " as " + lastFilePath );
				}
				if( !this.on( "failedRequest", [req,res] ) ) {
					res.writeHead( 404, {'Access-Control-Allow-Origin' : req.connection.headers.Origin } );
					res.end( "<HTML><HEAD><title>404</title></HEAD><BODY>404<br>"+req.url+"</BODY></HTML>");
				}
			}
		} catch(err){
			console.log( "Handler exception:", err.message, err.stack );
		}
	}

}

//exports.open = openServer;
let eventHandler = null;
export function openServer( opts, cbAccept, cbConnect )
{
	let handlers = [];
	const serverOpts = opts || {};
	if( !("port" in serverOpts )) serverOpts.port = Number(process.env.PORT)||(process.argv.length > 2?Number(process.argv[2]):0) || 8080;
	if( sslCerts.length ) 
	{
		if( !serverOpts.hosts ) serverOpts.hosts = [];
		if( serverOpts.cert || serverOpts.key ) {
			// caller supplied an explicit certificate; use it for the first host only.
			serverOpts.hosts.push( {
				host: sslCerts[0].host,
				cert : serverOpts.cert || certChain,
				key : serverOpts.key || certKey
			});
		} else {
			for( let ssl of sslCerts )
				serverOpts.hosts.push( { host: ssl.host, cert: ssl.cert, key: ssl.key } );
		}
	}
	const server = sack.WebSocket.Server( serverOpts )
	//console.log( "serving on " + serverOpts.port, server );
	//console.log( "with:", disk.dir() );

	const srvr = new Server( server, serverOpts, getRequestHandler( opts ) );

	server.onrequest = srvr.handleEvent.bind( srvr );

	server.on( "lowError",function (error, address, buffer) {
		//console.log( "Low error:", error, address );
		if( error !== 1 && error != 6 ) 
			if( error === 7 ) {
				console.log( "Requested host not found:", address.remoteAddress, "requested:", buffer );
				return;
			}
			else console.log( "Low Error with:", error, address, buffer  );
			//if( buffer )
		//buffer = new TextDecoder().decode( buffer );
		if( error === 6 ) {
			console.log( "Received unsupported HTTP command (not GET,PUT,POST)")
		}
		else if( error === 1 )
			server.disableSSL(); // resume with non SSL
	} );

	server.onaccept = function ( ws ) {
		//console.log( "send accept?", cbAccept );
		if( cbAccept ) return cbAccept.call(this,ws);
		if( srvr.on( "accept", ws ) ) {
			this.accept();
			return;
		}
		
		if( process.env.DEFAULT_REJECT_WEBSOCKET == "1" )
			this.reject();
		else
			this.accept();
	};

	server.onconnect = function (ws) {
		try {
			if( cbConnect ) return cbConnect.call(this,ws);
		}catch( err){
			console.log( "onconnect callback failed (C++ isn't so good at catching exceptions...):", err );
			return;
		}
		ws.nodelay = true;
		if( !srvr.on( "connect", ws ) ) {
			ws.onmessage = function( msg ) {
				// echo message.
				// ws.send( msg );
				// parser.write( msg );
				// no message callback defined
			};
			ws.onclose = function() {
				console.log( "Remote closed" );
			};
		}
	};

	hookJSOX( serverOpts, srvr );
	return srvr;
}
