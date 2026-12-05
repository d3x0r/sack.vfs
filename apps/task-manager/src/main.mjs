

const myPath = import.meta.url.split(/\/|\\/g);
const tmpPath = myPath.slice();
tmpPath.splice( 0, 3 );
tmpPath.splice( tmpPath.length-1, 1 );
const appRoot = (process.platform==="win32"?"":'/')+tmpPath.slice(0,-1).join( '/' );
const parentRoot = (process.platform==="win32"?"":'/')+tmpPath.slice(0,-2).join( '/' );

import {System} from "../ui/system.mjs"
import {serveHeartbeat, answerHeartbeat} from "../../http-ws/heartbeat.mjs"
import {local} from "./local.mjs"
import {isTopLevel} from "sack.vfs/isTopLevel" 
import {Events} from "sack.vfs/Events2" 

import os from "os";
import {sack} from "sack.vfs"
const disk = sack.Volume();
const JSOX = sack.JSOX;

export const pwdBare = process.cwd();
let firstLoad = true;

import {openServer} from "../../http-ws/server.mjs"
import {setupRest} from "./main.rest.mjs"

import {reloadConfig} from "./cfg.mjs"
export const config = await reloadConfig();

import {config as taskConfig, Task, closeAllTasks, resolveTaskPaths} from "./task.mjs"
taskConfig.pwdBare = pwdBare;
taskConfig.send = send;
taskConfig.config = config;
taskConfig.local = local;
local.addTask = addTask;



sack.system.programName = config.programName || "sack.vfs Default Task Manager";
if( "enableExitSignal" in sack.system ) {
	sack.system.enableExitSignal( ()=>{
		//console.log( "Got exit signal... so generate exit?" );
		closeAllTasks().then( ()=>{
			//console.log( "Took some time to shut down tasks?" );
			//process.emit( "SIGINT" );
			process.exit(0);
		});
	} );
}


const serverOpts = {resourcePath:process.env.RESOURCE_PATH || (appRoot+"/ui")
	, npmPath:process.env.NPM_PATH || (parentRoot+"/..")
	// extra packages this manager's pages may load from /node_modules/ (the
	// server always allows @d3x0r, jsox and sack.vfs/apps).  e.g. the login
	// form's on-screen keyboard needs allowModules:["simple-keyboard"].
	, allowModules: config.allowModules
	, port:Number(process.env.PORT) || config.port || 8080};
// start server...
console.log( "Serve on port:", serverOpts.port );
export const server = openServer( serverOpts, accept, connect );

export function on( taskName, event, data ) {
	// find task by name, and 	
	const task = local.tasks.find( task=>task.name===taskName );
	if( task ) {
		task.on( event, data );
		if( "function" === typeof data ) switch( event ) {
		case "ready":
			data( task[event] );
			break;
		}
	}
}

setupRest( server );

/*
  The two sibling apps a page here imports from.  /events is the event mixin
  every one of these modules extends; /http-ws is where the liveness heartbeat
  lives, the same file the server half of this manager uses, so the two ends
  cannot drift apart.

  A relative "../../http-ws/..." in a served module cannot reach them: the
  browser resolves it against the URL the module was served from, not the file
  it came from, and collapses the leading "../.." at the root - so it asks for
  /http-ws/... in any case.  The rewrite is what makes that resolve, and it is
  deliberately two names rather than serving the whole apps directory.

  A page on another origin (the Tessera Trellis task manager view) imports
  ui/protocol.js from here, and the absolute paths inside it resolve against
  THIS origin, because a module specifier resolves against the importing
  module's URL and not against the document's.  So these rewrites serve that
  page too, and the trellis does not have to carry copies.
*/
server.addHandler( (req,res)=>{
	if( req.url.startsWith( "/events/" ) || req.url.startsWith( "/http-ws/" ) ){
		req.url = "/../.." + req.url;
	}
	return false;
})


// Plugins.  An ordered list of { name, function, options }, run in sequence:
// with a `function` the next one waits for it, without one the module is just
// imported for its side effects and the list moves straight on.
const waitInit = ( config.extraModules ) ?
	new Promise( (res,rej)=>{
		loadModules( 0 );
		
		function loadModules( n ) {
			//console.log( "module is:", n );
			if( n >= config.extraModules.length ) {
				//console.log( "modules done... so .. resolve!")
				return res();
			}
			const plugin = config.extraModules[n];
			const next = ()=>loadModules( n+1 );
			return import( "file://"+pwdBare+"/"+plugin.name ).then( (module)=>{
				// no function named: importing it was the whole point
				//console.log( "Managed to import the thing?", module );
				if( !plugin.function ) return next();
				const entry = module[plugin.function];
				if( "function" !== typeof entry ) {
					console.log( "Plugin has no such export:", plugin.name, plugin.function );
					return next();
				}
				// a plugin that returns nothing is not an error - only wait when
				// there is something to wait on.  Calling .then() on whatever it
				// returned used to throw straight into the "Error loading" catch.
				return Promise.resolve( entry( plugin.options ) ).then( next, (err)=>{
					console.log( "Error running:", plugin.name, plugin.function, err );
					return next();
				} );
			} ).catch( (err)=>{
					console.log( "Error loading:", plugin.name, err );
					return next();
				} );
		}
	} ): Promise.resolve();

config.tasks.forEach( loadTask );
	
waitInit.then( ()=>{
	//console.log( "Wait init finished so we can start tasks?");
	//console.log( "uhh started tasks? setup opts?");
	if( config.useUpstream )
		connectToCore();

})

// optional expect handler, otherwise use getUser on the key....
// default expect handler (null for last callback)
// does this same operation.


class Connection {
	ws = null;
	logStreams = [];
	remote = null;
	address = null;
	system = null;
	authed = false;
	beat = null;   // liveness for this socket; see connect()
	constructor( ws ) {
		this.ws = ws;
		this.address = ws.connection.remoteAddress;
	}
}

function handleStart( ws, msg, msg_ ) {
	if( (!("system" in msg ) ) || msg.system === local.id ){
		const task = local.taskMap[msg.id];
		if( !task ) {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		} else {
			// an explicit start clears a hold, so its dependants may run again
			task.held = false;
			task.start();
		}
	} else {
		// `remote.connection` was read before the test below, so a command
		// aimed at a system that has gone threw here instead of answering with
		// the `delete` that tells the asker its row is stale - and a page
		// pressing a button on a box that just went away is the ordinary case,
		// not a strange one.
		const remote = local.systems.find( system=>system.id === msg.system );
		if( remote && remote.connection && remote.connection.ws )
			remote.connection.ws.send( msg_ );
		else {
			console.log( "Told to", msg.op, "on a system I can't reach:", msg.system );
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		}
	}

}

function handleRestart( ws, msg, msg_ ) {
	if( (!("system" in msg ) ) || msg.system === local.id ){
		const task = local.taskMap[msg.id];
		if( !task ) {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		} else {
			/*
			 * An explicit one-shot bounce, not `restart = true`.
			 *
			 * That assignment arms the restart-on-exit POLICY, which the
			 * setter only applies when the task's configuration permits it --
			 * so on a running task with that box unticked it did nothing, and
			 * the only way left to bounce it was Stop then Start.  For the
			 * game proxy that is a trap: stopping it drops the login this very
			 * page authenticates with, so the Start click never arrives.
			 */
			console.log( "Restarting task:", task.name, "- running:", task.running );
			task.restartNow();
		}
	} else {
		// `remote.connection` was read before the test below, so a command
		// aimed at a system that has gone threw here instead of answering with
		// the `delete` that tells the asker its row is stale - and a page
		// pressing a button on a box that just went away is the ordinary case,
		// not a strange one.
		const remote = local.systems.find( system=>system.id === msg.system );
		if( remote && remote.connection && remote.connection.ws )
			remote.connection.ws.send( msg_ );
		else {
			console.log( "Told to", msg.op, "on a system I can't reach:", msg.system );
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		}
	}
}


function handleStop( ws, msg, msg_ ) {
	if( (!("system" in msg ) ) || msg.system === local.id ){
		const task = local.taskMap[msg.id];
		if( !task ) {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		} else {
			// asked for by hand: it means stop, and stay stopped.  Without this a
			// dependant torn down by the cascade restarts from its own config and
			// drags this one back up with it.
			task.held = true;
			task.restart = false;
			task.stop();
		}
	} else {
		const remote = local.systems.find( system=>system.id === msg.system );
		if( remote ) remote.connection.ws.send( msg_ );
		else {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
			ws.send( JSOX.stringify( {op:"deleteSystem", id: msg.system } ) );
		}
	}
}


function handleInput( ws, msg, msg_ ) 
{ 
	if( (!("system" in msg ) ) || msg.system === local.id ){
		const task = local.taskMap[msg.id];
		//console.log( "Log request:", msg_ );
		if( !task ) {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		} else {
			task.run.write( msg.data );
		}
	}
	else {
		const remote = local.systems.find( system=>system.id === msg.system );
		//console.log( "found remote system:", remote, msg_ );
		if( remote ) {
				remote.connection.ws.send( msg_ );
		}
		else {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
			ws.send( JSOX.stringify( {op:"deleteSystem", id: msg.system } ) );
		}
	}
}


function handleLog( ws, msg, msg_ ) 
{ 
	if( (!("system" in msg ) ) || msg.system === local.id ){
		const task = local.taskMap[msg.id];
		//console.log( "Log request:", msg_ );
		if( !task ) {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
		} else if( !msg.at ) {
			// this adds the socket, and sends the initial log for the task..
			task.ws = ws;
			// this will generate 'log' as new messages happen.
		} else {
			const backlog = task.getLog( msg.at );
			const backLogMsg = { op:"backlog", system: local.id, id:task.id, backlog };
			//console.log( "Sending backlog", backLogMsg );
			ws.send( JSOX.stringify( backLogMsg ))
		}
	}
	else {
		const remote = local.systems.find( system=>system.id === msg.system );
		//console.log( "found remote system:", remote, msg_ );
		if( remote ) {
				remote.connection.ws.send( msg_ );
				// who to relay this task's log back to.  This used to be stashed
				// in local.taskMap, which holds Task objects keyed by local id -
				// local.logRelays was declared for it and never used.
				if( local.logRelays[msg.id] ) {
					if( local.logRelays[msg.id].indexOf( ws ) < 0 )
						local.logRelays[msg.id].push( ws );
				} else
					local.logRelays[msg.id] = [ ws ];
			}
		else {
			ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
			ws.send( JSOX.stringify( {op:"deleteSystem", id: msg.system } ) );
		}
	}
}


// The viewer closed the log window.  Without this a log requested once kept
// streaming for the life of the connection - leave one open for a week on a
// thin client and it is the client that pays.
function handleCloseLog( ws, msg, msg_ ) {
	if( (!("system" in msg ) ) || msg.system === local.id ){
		const task = local.taskMap[msg.id];
		if( task ) {
			const left = task.stopLog( ws );
			console.log( "Log window closed for", task.name, "-", left, "viewer(s) left" );
		}
		return;
	}
	const watching = local.logRelays[msg.id];
	if( watching ) {
		const at = watching.indexOf( ws );
		if( at >= 0 ) watching.splice( at, 1 );
		// other viewers here may still be watching the same remote task; only
		// tell the system that owns it to stop once none are.
		if( watching.length ) return;
		delete local.logRelays[msg.id];
	}
	const remote = local.systems.find( system=>system.id === msg.system );
	if( remote ) remote.connection.ws.send( msg_ );
}

function handleTaskInfo( ws, msg, msg_ ) {
	//console.log( "handleTaskInfo:", msg_ );
	if( msg.system === local.id ) {
		const task = local.taskMap[msg.id];
		if( task ){
			ws.send( JSOX.stringify( {op:"taskInfo", id:task.id, task:task.task, title:task.title }));
		}else
			// `task` is what was just found to be missing - reading its .id threw
			// out of the message handler, so the request never got any reply and
			// the editor sat waiting on the promise forever.
			ws.send( JSOX.stringify( {op:"taskInfo", id:msg.id, task:null }));
	} else {
		const remote = local.systems.find( system=>system.id === msg.system );
		if( remote ) {
			if( local.replyMap[msg.id] ) {
				local.replyMap[msg.id].push( ws );
			} else local.replyMap[msg.id] = [ws];
			remote.connection.ws.send( msg_ );
		}
	}

}

// What an upstream that may not manage this system gets to see of a task:
// identity, state and times.  Not its dependencies, holds or auto-run flags,
// and (through the getTaskInfo refusal below) never its configuration.
function upstreamView( task ) {
	return { id: task.id, name: task.name
	       , running: task.running, starting: task.starting, waiting: task.waiting
	       , stopping: task.stopping, stopped: task.stopped, failed: task.failed
	       , ready: task.ready, probe: task.isProbe
	       , started: task.started, ended: task.ended };
}

// Fold a status report from a system below into the copy of its task list kept
// here.  Every state field, not just `running`: a task that failed, is
// stopping, or is waiting on a dependency is not the same as one that is simply
// not running, and the times are what the Changed and Run Time columns read.
function applyRemoteStatus( msg ) {
	const STATE = [ "running", "starting", "waiting", "stopping", "stopped"
	              , "failed", "ready", "probe", "started", "ended" ];
	const systems = msg.system
		? local.systems.filter( system=>system.id === msg.system )
		: local.systems;   // an older downstream names no system
	for( const system of systems ) {
		if( !system.tasks ) continue;
		for( const task of system.tasks ) {
			if( task.id !== msg.id ) continue;
			for( const field of STATE )
				if( field in msg ) task[field] = msg[field];
			return true;
		}
	}
	return false;
}

// The message as upstream should see it.  With disallowUpstreamTaskManagment
// every task carried in a message is reduced to its upstreamView; otherwise
// the message goes as is.  Only object messages are inspected - the string
// form is used for status lines, which carry no task.
function forUpstream( msg ) {
	if( !config.disallowUpstreamTaskManagment || "string" === typeof msg ) return msg;
	if( msg.tasks ) msg = Object.assign( {}, msg, { tasks: msg.tasks.map( upstreamView ) } );
	if( msg.task && ( msg.op === "addTask" || msg.op === "updateTask" ) )
		msg = Object.assign( {}, msg, { task: upstreamView( msg.task ) } );
	return msg;
}

function connectToCore() {
	console.log( "Connecting upstream...");
	const ws = sack.WebSocket.Client( "ws://"+(config.upstreamServer|| "localhost:8089"), "task-proxy");
	ws.onopen = ()=>{
		//console.log( "Sending initial tasks", local.tasks );
		ws.send( JSOX.stringify( forUpstream( {op:"extern.tasks", tasks:local.tasks
		      , system:config.hostname || os.hostname()
		      , id : local.id
		      , port:serverOpts.port
		      // tell upstream not to offer controls it will not be allowed to use
		      , disallowUpstreamTaskManagment: !!config.disallowUpstreamTaskManagment
		      }
		) ) )
		local.upstreamWS = ws;
	}
	// A master that goes away without closing (reboot, network pulled) leaves
	// this socket open forever, so this manager keeps writing status into a
	// hole and never reconnects to the master that came back.  The master
	// serves the ping; this answers it and watches for the next one.
	let beat = null;
	ws.onmessage = (msg_)=>{
		// a bare string, not JSOX - handled before anything tries to parse it
		if( beat && beat.receive( msg_ ) ) return;
		handleMessage(ws,msg_);
	};
	// A close frame sent down a socket whose far end is already gone is never
	// answered either, and onclose can be minutes behind it, so the heartbeat
	// does the whole teardown rather than waiting to be told.
	let gone = false;
	function lost( why ) {
		if( gone ) return;
		gone = true;
		if( beat ) beat.stop();
		console.log( "Disconnected from upstream:", why );
		if( local.upstreamWS === ws ) local.upstreamWS = null;
		try { ws.close( 4000, why ); } catch( err ) {}
		setTimeout( connectToCore, 5000 );
	}
	beat = answerHeartbeat( { name: "upstream " + (config.upstreamServer||"localhost:8089")
	      , send: ( msg )=>ws.send( msg )
	      , close: ()=>lost( "No heartbeat" )
	      } );
	ws.onclose = (code,reason)=>lost( reason || "closed" );
}

//console.log( "Upstream?", config.useUpstream, config.upstreamServer )
export function beginScheduler() {
	//console.log( "So still waiting for plugin init?", waitInit)
	startTasks();
}

if( isTopLevel(import.meta.url) ) beginScheduler();

// The form always sends the readiness fields, blank included, because
// Task.update() only copies keys that are present - a missing one would leave
// the old value set.  Blank means "not set", so drop them here instead of
// writing readyPort:"" into every task that was ever saved.
function tidyTask( task ) {
	if( !task ) return task;
	for( const key of [ "readyPort", "readyDelay", "readyTimeout", "readyHost", "readyRecheck", "readyMisses", "readyGreeting" ] )
		if( key in task && !task[key] ) delete task[key];
	return task;
}

function loadTask( task ) {
	const oldTask = local.tasks.find( oldTask=>oldTask.name === task.name );
	if( !oldTask ) {
		const newTask = new Task( task );
		if( !config.tasks.find( oldTask=>oldTask.name === task.name )){
			config.tasks.push( task );
		}
		local.tasks.push( newTask );
		local.taskMap[newTask.id] = newTask;
		return newTask;
	}else {
		oldTask.update( task );
		return oldTask;
	}
}

function onStopAll( n ) {
	if( !config.onStopAll || n >= config.onStopAll.length )
		return;
	// this used to chain to loadModules(), which is local to the extraModules
	// block above and not in scope here - so the second hook onward never ran,
	// and the ReferenceError went nowhere.
	const hook = config.onStopAll[n];
	const next = ()=>onStopAll( n+1 );
	return import( hook.name ).then( (module)=>{
		if( !hook.function ) return next();
		const entry = module[hook.function];
		if( "function" !== typeof entry ) {
			console.log( "Stop hook has no such export:", hook.name, hook.function );
			return next();
		}
		return Promise.resolve( entry( hook.options ) ).then( next, (err)=>{
			console.log( "Error running stop hook:", hook.name, hook.function, err );
			return next();
		} );
	} ).catch( (err)=>{
			console.log( "Error loading stop hook:", hook.name, err );
			return next();
		} );
}



function startTasks() {
	waitInit.then( ()=>{
		local.tasks.forEach( task=>{
			if (!task.running 
					&& !task.hasDepends 
			&& !task.noAutoRun){
				task.start() 
			}} );
	})
}
// start client interface to server.
//sack.Task( { work:programRoot+"/../ui", bin:"cmd", args:["/C", "start", "http://localhost:8080/index.html" ] } );

//setTimeout( ()=>{console.log( "Timeout closing" )}, 5000 );

export function send( msg_ ) {
	// Messages that name a task say which system it is on themselves (see
	// sendStatus, and the addTask/updateTask/deleteTask calls below); this does
	// not stamp one on, because a message relayed from a system below has to
	// keep the id of the system it came from.
	// broadcasts reach only sockets that may see state (see authorized()), and
	// upstream sees a task only as much as forUpstream() lets it
	if( "string" === typeof msg_ ) {
		if( local.upstreamWS && local.upstreamWS.readyState === 1 ) local.upstreamWS.send( msg_ );
		local.connections.forEach( conn=>(conn.ws.readyState == 1) && authorized( conn ) && conn.ws.send( msg_ ) );
	} else {
		const msg = JSOX.stringify( msg_ );
		if( local.upstreamWS && local.upstreamWS.readyState === 1 ) {
			const up = forUpstream( msg_ );
			local.upstreamWS.send( up === msg_ ? msg : JSOX.stringify( up ) );
		}
		local.connections.forEach( conn=>(conn.ws.readyState == 1) && authorized( conn ) && conn.ws.send( msg ) );
	}
}

function accept( ws ) {
	this.accept();
}



/*
  Every system that reached this manager through `gone` - at any depth, since a
  system that reports to a system that reports to us is still only reachable
  over that one socket.  They are dropped from local.systems and returned so
  the caller can tell the pages about each of them.
*/
function removeSystemsUnder( gone ) {
	const dropped = [];
	let found = true;
	const lost = [ gone ];
	while( found ) {
		found = false;
		for( let n = local.systems.length - 1; n >= 0; n-- ) {
			const system = local.systems[n];
			if( lost.indexOf( system.upstream ) < 0 ) continue;
			local.systems.splice( n, 1 );
			lost.push( system );
			dropped.push( system );
			found = true;
		}
	}
	return dropped;
}

function connect( ws ) {
	//console.log( "Connect ws:", ws.headers );
	const connection = new Connection( ws );
	// an open manager (no login provider) treats every socket as authed from
	// the start, so `authed` alone answers "may this socket see state" anywhere
	// a Connection is in hand - task.mjs's stopping broadcast included
	connection.authed = !server.login;
	const protocol = ws.headers["Sec-WebSocket-Protocol"];
	// Every socket here gets a heartbeat.  For a reporting manager it is the
	// only thing that ever notices the machine is gone - without it the system
	// stayed in local.systems with its last known task states, and the master's
	// page kept a tab for a box that was powered off.  For a page it keeps the
	// log relays and connection list from filling with sockets nobody is at.
	const beat = serveHeartbeat( { name: protocol + " " + connection.address
	      // the cadence is this manager's own: these sockets are a liveness
	      // display, so the default 25s+20s would leave a dead box looking
	      // healthy for the better part of a minute.
	      , interval: ( "pingInterval" in config ) ? config.pingInterval : 5000
	      , timeout:  ( "pingTimeout"  in config ) ? config.pingTimeout  : 5000
	      , send: ( msg )=>{ if( ws.readyState === 1 ) ws.send( msg ); }
	      , close: ( code, reason )=>{
			console.log( "No heartbeat from", protocol, connection.address );
			try { ws.close( code, reason ); } catch( err ) {}
			// onclose is not reliable for a far end that is already gone
			handleClose( code, reason );
		}
	      } );
	connection.beat = beat;
	if( protocol === "task-proxy" ) {
		//console.log( "Remote system connection..." );
		// handleMessage() guards itself; this one did not, so a throw mid-case
		// skipped the upstream/downstream forwarding at the end of the case.
		ws.onmessage = (msg_)=>{
			try {
				if( beat.receive( msg_ ) ) return;
				handleProxyMessage( msg_ );
			} catch( err ) {
				console.log( "Error handling proxy message:", err );
			}
		};
	} else if( protocol === "tasks" ) { // client UI
		ws.onmessage = (msg)=>{
			if( beat.receive( msg ) ) return;
			handleMessage(ws,msg);
		};
		console.log( "Adding task info connection...");
		local.connections.push( connection );
		// With a login provider installed (server.login, from a setupLogin
		// plugin) a page gets nothing until its key has been resolved: the task
		// list is sent from the auth handler instead, and send() skips the
		// socket until then.  Without one the manager is open, as it always was.
		if( !server.login ) sendTasks();
	} else {
		ws.close( 1020, "Bad Protocol" );
		return;
	}
	ws.onclose = handleClose;

	// this is from a peer connecting to upstream
	function handleProxyMessage( msg_ ) {
		const msg = JSOX.parse( msg_ );
		//console.log( "Received (from proxy):", msg );
		switch( msg.op ) {
		case "resolvedPaths":
		case "taskInfo":
			const replyTo = local.replyMap[msg.id];
			//console.log( "Info reply should rely to:", replyTo, local.replyMap );
			if( replyTo ) {
				replyTo.forEach( ws=>(ws.readyState===1) && ws.send( msg_ ) );
				delete local.replyMap[msg.id];
			} else {
				//ws.send( JSOX.stringify( {op:"remote disappeared?"}))
			}
			break;
		case "log": {
			// relay log forward... someone asked for logging
			// to which connections?
			const sendTo = local.logRelays[msg.id];
			if( sendTo ) {
				sendTo.forEach( ws=>(ws.readyState===1) && ws.send( msg_ ) );
			} else {
				//ws.send( JSOX.stringify( {op:"remote disappeared?"}))
			}

		}
		break;
		case "backlog": {
			const sendTo = local.logRelays[msg.id];
			if( sendTo ) {
				sendTo.forEach( ws=>(ws.readyState===1) && ws.send( msg_ ) );
			}else {
				//ws.send( JSOX.stringify( {op:"remote disappeared?"}))
			}
		}break;
		// These three relay a remote system's own change on to this system's
		// clients.  They all used to drop `id` on the way out, which is what
		// every one of those clients keys the task off; and send() already
		// relays upstream, so the extra upstreamWS.send was a duplicate.
		case "addTask": {
			// received from creating a remote task
			connection.system.addTask( msg.id, msg.task );
			send( {op:msg.op, system:connection.system.id, id:msg.id, task:msg.task});
		}
		break;
		case "updateTask": {
			// received from updating a remote task
			connection.system.updateTask( msg.id, msg.task );
			send( {op:msg.op, system:connection.system.id, id:msg.id, task:msg.task});
		}
		break;
		case "deleteTask": {
			// received from deleting a remote task
			connection.system.deleteTask( msg.id );
			send( {op:msg.op, system:connection.system.id, id:msg.id});
		}
		break;
		case "status": {
			// Update this manager's own copy of that system's list.  It is what
			// a page loaded later is handed (see sendTasksTo), so a status that
			// does not land here is a row that is wrong for everyone who was
			// not already watching.
			//
			// Only `running` used to be copied, and only when msg.system
			// matched - which it never did, because a downstream's status
			// carried no system id at all until sendStatus() started sending
			// one.  An older downstream still sends none, so fall back to
			// finding the task by id: an id is unique across systems here.
			applyRemoteStatus( msg );
			// and on to everything watching here, unchanged: it names the
			// system it came from, so a page can place it without knowing
			// which socket carried it
			if( local.upstreamWS ) local.upstreamWS.send( msg_ );
			send( msg_ );
			break;
		}
		case "extern.tasks": {
				let n;
				let system = null;
				//console.log( "Got external tasks...", msg );
				//console.log( "looking at systems:", local.systems );
				//console.log( "Connection system?", connection.system );
				// local.systems indexes every known system at any depth, so it is
				// the authoritative lookup by id - the old per-connection scans
				// missed reconnects and read a `connection.systems` that Connection
				// has never had.
				for( n = 0; n < local.systems.length; n++ ) {
					const testSystem = local.systems[n];
					if( testSystem.id === msg.id ){
						system = testSystem;
						break;
					}
				}
				if( system ){
					// re-report: a reconnect, or the peer's task list changed.
					// Refresh in place so the id keeps resolving to one object.
					//console.log( "Found existing system to replace tasks." );
					system.connection = connection;
					system.tasks = msg.tasks;
					system.disallowUpstreamTaskManagment = !!msg.disallowUpstreamTaskManagment;
					// the create path below sets this; reconnects need it too or
					// later addTask/updateTask deref a null connection.system.
					if( !connection.system ) connection.system = system;
				}
				if( !system ){
					//console.log( "Make a new system", msg.tasks );
					// this is the connection that the system can be reached on...
					system = new System( connection, msg.id, msg.port, msg.system, msg.tasks);
					system.disallowUpstreamTaskManagment = !!msg.disallowUpstreamTaskManagment;
					// if this already heard tasks, this is probably a chlid system of the remote
					// which will go under that system's systems.
					if( connection.system ){
						system.upstream = connection.system;
						connection.system.systems.push( system );
					}
					else {
						connection.system = system;
						// upstream is self. (null) 
						// another level above me would have this upstream as me...
					}
					// every remote sys in local.systems.
					local.systems.push( system );
				}
				if( local.upstreamWS ) {
					local.upstreamWS.send( msg_ );
				}
				send( msg_ );
			}
			break;
		}
	}


	function sendTasks() {
		sendTasksTo( ws );
	}


	let closed = false;
	function handleClose( code, reason ) {
		// the heartbeat calls this directly as well as the socket closing
		if( closed ) return;
		closed = true;
		beat.stop();
		if( protocol === "task-proxy"){
			// need to forget this system.
			const systemindex = local.systems.findIndex( system=>system.connection === connection );
			//console.log( "did we find proxy connection?", systemindex);
			if( systemindex >= 0 ) {
				const gone = local.systems.splice( systemindex, 1 )[0];
				//console.log( "connection to:", connection.system );
				// Everything that reported to that system is reached only
				// through it, so it is gone too.  They were left in
				// local.systems with their tabs on every page, and the ids kept
				// resolving, so a control aimed at one was sent into a socket
				// that no longer went anywhere.
				for( const below of removeSystemsUnder( gone ) )
					send( {op:"deleteSystem", id: below.id});
				send( {op:"deleteSystem", id: gone.id});
			}
		}
		console.log( "Client disconnect:", code, reason );
		// drop it from every log it was watching.  The Task used to hook
		// ws.onclose for this, which replaced this very handler.
		local.tasks.forEach( task=>task.stopLog( ws ) );
		for( const id of Object.keys( local.logRelays ) ) {
			const watching = local.logRelays[id];
			const at = watching.indexOf( ws );
			if( at >= 0 ) watching.splice( at, 1 );
			if( !watching.length ) delete local.logRelays[id];
		}
		const id = local.connections.findIndex( conn=>conn.ws===ws );
		//console.log( "Did we find the connection?", id );
		if( id >=0 ) local.connections.splice( id, 1 );
	}

}


	// send() already relays to local.upstreamWS, and it stringifies first; the
	// extra send of the raw object each of these used to do reached upstream as
	// "Unhandled message format", so an upstream master never saw these at all.
	function addTask( id, task ) {
		send( {op:"addTask", system:local.id, id, task } );
	}
	function updateTask( id, task ) {
		send( {op:"updateTask", system:local.id, id, task } );
	}
	function deleteTask( id ) {
		send( {op:"deleteTask", system:local.id, id } );
	}

// The initial state a UI connection gets: on connect when the manager is open,
// or once its login key has resolved when a provider is installed.
function sendTasksTo( ws ) {
	const msg = {op:"tasks", system:local.id, tasks: local.tasks, systems: local.systems };
	ws.send( JSOX.stringify( msg ) );
}

// Whether a UI socket may be told or asked anything but `auth`.  Only a
// provider makes this false; the upstream socket has no Connection and is
// governed by disallowUpstreamTaskManagment instead.
function authorized( connection ) {
	return !connection || connection.authed;
}

function handleMessage( ws, msg_ ) {
	try {
		const msg = JSOX.parse( msg_ );
		const connection = local.connections.find( (c)=>c.ws===ws );
		if( msg.op !== "auth" && !authorized( connection ) ) {
			// nothing is answered before a login, reads included: the task list
			// itself is what a login is for
			ws.send( JSOX.stringify( { op:"error", reason:"Unauthorized", was: msg.op } ) );
			return;
		}
		// `disallowUpstreamTaskManagment` in the config makes this system refuse
		// to have its task list edited by whoever it reports to.  Upstream is
		// told about the setting when we connect, so its UI hides the controls;
		// this is the enforcement behind that, for anything that gets sent
		// anyway.  It deliberately covers only the task edits - shutdown and
		// stopAll/startAll are still honoured.
		if( config.disallowUpstreamTaskManagment
		 && local.upstreamWS && ws === local.upstreamWS ) {
			// updateDisplay is deliberately not here: moving a task's window is a
			// runtime control like start/stop, not an edit of its definition
			if( msg.op === "createTask" || msg.op === "updateTask" || msg.op === "deleteTask"
			 || msg.op === "setPlugins" ) {
				console.log( "Refused upstream task management:", msg.op, msg.id || (msg.task && msg.task.name) );
				return;
			}
			// The reads that only exist to feed the editor answer empty rather
			// than not at all, so the requesting page's promise settles.  A task's
			// configuration (bin, args, env, paths) and the plugin settings are
			// exactly what this option keeps off the wire.
			if( msg.op === "getTaskInfo" ) { ws.send( JSOX.stringify( { op:"taskInfo", id:msg.id, task:null } ) ); return; }
			if( msg.op === "resolvePaths" ) { ws.send( JSOX.stringify( { op:"resolvedPaths", id:msg.id, paths:{} } ) ); return; }
			if( msg.op === "getPlugins" ) { ws.send( JSOX.stringify( { op:"plugins", system:local.id, plugins:[], settings:{} } ) ); return; }
		}
		switch( msg.op ) {
		case "auth": {
			const login = server.login;
			if( !login || !connection ) {
				ws.send( JSOX.stringify( { op:"auth", ok:false, reason: login ? "not a UI connection" : "no login provider" } ) );
				break;
			}
			login.getUser( msg.uid ).then( ( user )=>{
				const wasAuthed = connection.authed;
				connection.authed = !!user;
				connection.grants = user ? user.permissions : null;   // keep the grants, drop the identity
				connection.who    = user ? user.name : null;
				ws.send( JSOX.stringify( { op:"auth", ok: connection.authed, name: connection.who } ) );
				// the deferred initial send; a re-auth on a socket that already
				// has the list (the page logged in again) does not repeat it
				if( connection.authed && !wasAuthed && ws.readyState === 1 ) sendTasksTo( ws );
			} );
			break;
		}
		case "shutdown": {
			if( msg.system && msg.system !== local.id ) {
				// aimed at one of the systems reporting to this one
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) remote.connection.ws.send( msg_ );
				else console.log( "Told to shut down a system I can't reach:", msg.system );
				break;
			}
			console.log( "received shutdown request" );
			closeAllTasks(msg.close?ws:null).then( ()=>{
				console.log( "Close resulted, and we're exiting now." );
				setTimeout( ()=>{process.exit(msg.stop?1:0);}, 1000 );
			} );
			break;
		}
		case "stopAll": {
			console.log( "Stopping all tasks", msg.close );
			if( msg.close )
				closeAllTasks( ws ).then( onStopAll );
			else 
				closeAllTasks().then( onStopAll );
			break;
		}
		case "startAll": {
			console.log( "Start all tasks" );
			// explicit start-everything lifts the holds a stopAll left behind,
			// the same way the per-task Start button does
			local.tasks.forEach( task=>{ task.held = false; } );
			startTasks();
			if( msg.close )
				ws.close( 1000, "Starting Tasks" );
			break;
		}
		case "task_logging":
			for( let task of local.tasks ) {
				if( task.id === msg.id ) {
					task.ws = ws;
					break;
				}
			}
			break;
		case "start":
			handleStart( ws, msg, msg_ );
			break;
		case "stop":
			handleStop( ws, msg, msg_ );
			break;
		case "restart":
			handleRestart( ws, msg, msg_ );
			break;
		case "log":
			handleLog( ws, msg, msg_ );
			break;
		case "closeLog":
			handleCloseLog( ws, msg, msg_ );
			break;
		case "send":
			handleInput( ws, msg, msg_ );
			break;
		case "createTask": {
			// same as the delete case: the local system's identity is local.id,
			// so a create addressed to this system by name fell through to the
			// remote lookup and was dropped.
			if( !msg.system || msg.system === local.id ) {
				const task = loadTask( tidyTask( msg.task ) );
				if( !msg.task.temporary )
					saveRunConfig();
				addTask( task.id, task ); // sends new task
				if( !task.noAutoRun ) task.start();
			} else {
				// forward to the system that owns it, the same way
				// handleStart/handleStop do.  (System.createTask() sends through
				// the Connection itself, which has no send().)
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) remote.connection.ws.send( msg_ );
				else console.log( "Told to create a task on a system I can't reach:", msg );
			}
			}
			break;
		case "updateTask": {
			if( !msg.system || msg.system === local.id ) {
				const task = local.taskMap[msg.id];
				if( task )
				{
					const taskInfo = task.task;
					task.update( msg.task );
					tidyTask( taskInfo );
					for( let t = 0; t < config.tasks; t++ ) {
						if( config.task[t] === taskInfo ) {
							const keys = Object.keys( msg.task );
							for( let key of keys ) {
								taskInfo[key] = msg.task[key];
							}
						}
						msg.task = taskInfo;
						msg_ = JSOX.stringify( msg );
					}
					saveRunConfig();
					updateTask( msg.id, task.task );
				}
			}else {
				// `connection` is the browser asking for the change, and its
				// .system is null - the update has to go to the system that
				// owns the task.
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) remote.connection.ws.send( msg_ );
				else console.log( "Told to update a task I don't know, and can't reach?", msg );
			}
		}
			break;
		case "deleteTask": {
			// `local.system` is not a field - the local system is `local.id`,
			// so a delete that named the local system never matched here.
			if( !msg.system || msg.system === local.id ) {
				const task = local.taskMap[msg.id];
				if( task ) {
					const taskInfo = task.task;
					// all of this used to be conditional on finding the task in
					// config.tasks, so a task that wasn't in the saved config
					// stayed in local.tasks and came back on the next task list.
					const cfgIdx = config.tasks.indexOf( taskInfo );
					if( cfgIdx >= 0 ) config.tasks.splice( cfgIdx, 1 );
					const taskIdx = local.tasks.indexOf( task );
					if( taskIdx >= 0 ) local.tasks.splice( taskIdx, 1 );
					delete local.taskMap[msg.id];
					if( task.running )
						task.stop();
					if( !taskInfo.temporary )
						saveRunConfig();
					deleteTask( msg.id );
				}
			} else {
				// forward to the system that owns it, the same way
				// handleStart/handleStop do.
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) remote.connection.ws.send( msg_ );
				else ws.send( JSOX.stringify( {op:"delete", id: msg.id } ) );
			}
			}
			break;
		case "getPlugins": {
			if( msg.system && msg.system !== local.id ) {
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) remote.connection.ws.send( msg_ );
				else console.log( "Told to list plugins on a system I can't reach:", msg.system );
				break;
			}
			ws.send( JSOX.stringify( { op:"plugins", system:local.id
			                         , plugins: config.extraModules || []
			                         , settings: getServiceSettings() } ) );
			break;
		}
		case "setPlugins": {
			if( msg.system && msg.system !== local.id ) {
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) remote.connection.ws.send( msg_ );
				else console.log( "Told to set plugins on a system I can't reach:", msg.system );
				break;
			}
			// only entries with a module name are worth keeping; `function` is
			// optional - such a plugin is imported and not waited on.
			config.extraModules = ( msg.plugins || [] ).filter( plugin=>plugin && plugin.name );
			if( msg.settings ) setServiceSettings( msg.settings );
			saveRunConfig();
			console.log( "Plugin list updated;", config.extraModules.length
			           , "plugin(s) - they load on the next start of this service manager." );
			send( { op:"plugins", system:local.id, plugins: config.extraModules
			      , settings: getServiceSettings() } );
			break;
		}
		case "getDisplays": {
				const displays = sack.Task.getDisplays();
				for( let device of displays.device ) {
					for( let monitor of displays.monitor ) {
						if( monitor.display === device.display ) {
							device.monitorName = device.monitor;
							device.monitor = monitor;
							monitor.device = device;
							break;
						}
					}
				}
				ws.send( JSOX.stringify( { op:"displays", displays: displays } ) );
			}
			break;
		case "getTaskInfo":
			handleTaskInfo( ws, msg, msg_ );
			break;
		case "resolvePaths": {
			// msg.id is the requester's own token; the reply carries it back.
			if( msg.system && msg.system !== local.id ) {
				const remote = local.systems.find( system=>system.id === msg.system );
				if( remote ) {
					( local.replyMap[msg.id] || ( local.replyMap[msg.id] = [] ) ).push( ws );
					remote.connection.ws.send( msg_ );
				}
				break;
			}
			resolveTaskPaths( msg.task || {} ).then( paths=>{
				if( ws.readyState === 1 )
					ws.send( JSOX.stringify( { op:"resolvedPaths", id:msg.id, paths } ) );
			} );
			break;
		}
		case "updateDisplay": {
				const task = local.taskMap[msg.id];
				if( !task ) {
					// task on a remote system?
				} else {
					const taskInfo = task.task;
					if( "moveTo" in taskInfo ) {
						if( "monitor" in msg ) {
							delete taskInfo.moveTo.display;
							taskInfo.moveTo.monitor = msg.monitor;
						} else {
							delete taskInfo.moveTo.monitor;
							taskInfo.moveTo.display = msg.display;
						}
					} else {
						taskInfo.moveTo = {
							display: msg.display,
							monitor: msg.monitor,
							timeout: 2500,
						};
					}
					task.move();
					saveRunConfig();
				}
			}
			break;
		}
	} catch( err ) {
		console.log( "Exception?", err );
	}
}


// The service-level settings the Plugins dialog edits alongside the module
// list.  Like the plugins these are stored now and take effect on the next
// start; the port is already bound and the upstream link already made.
function getServiceSettings() {
	return { port: config.port || ""
	       , hostname: config.hostname || ""
	       , useUpstream: !!config.useUpstream
	       , upstreamServer: config.upstreamServer || ""
	       , disallowUpstreamTaskManagment: !!config.disallowUpstreamTaskManagment
	       // what each blank field falls back to; the dialog shows these as placeholders
	       , defaults: { port: Number( process.env.PORT ) || 8080
	                   , hostname: os.hostname()
	                   , upstreamServer: "localhost:8089" }
	       };
}

function setServiceSettings( settings ) {
	const port = Number( settings.port );
	// 0 (or blank) means "not set"; leave the key out so the default applies.
	if( port > 0 && port < 65536 ) config.port = port;
	else delete config.port;
	if( typeof settings.hostname === "string" && settings.hostname.trim() )
		config.hostname = settings.hostname.trim();
	else delete config.hostname;
	config.useUpstream = !!settings.useUpstream;
	if( typeof settings.upstreamServer === "string" )
		config.upstreamServer = settings.upstreamServer.trim().replace( /^wss?:\/\//, "" );
	config.disallowUpstreamTaskManagment = !!settings.disallowUpstreamTaskManagment;
}

function saveRunConfig() {
	const c = Object.assign( {}, config );
        c.tasks = c.tasks.reduce( (acc,task)=>{if( !task.temporary ) acc.push( task ); return acc;}, [] );
	const output = JSOX.stringify( c, null, "\t" );
	disk.write( process.env.TASK_MANAGER_RUN_CONFIG||"config.run.jsox", output );
}

