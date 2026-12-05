

import {JSOX} from "/node_modules/jsox/lib/jsox.mjs"
import {Events} from "/events/events.mjs"
import {System} from "./system.mjs"
import {answerHeartbeat} from "/http-ws/heartbeat.mjs"



export const config = {
	local : { tasks: {},
			refresh : ()=>{},
			reset : ()=>{},
		systems : [],
		systemMap : {},
	},
}


/*
  The single state a row shows.  `running` alone could not say whether a task was
  on its way up or on its way down, so a task waiting on a dependency looked
  simply "Stopped" - indistinguishable from one nobody had asked to run.
*/
export function taskState( task ) {
	if( !task ) return "stopped";
	if( task.failed ) return "failed";
	if( task.stopping ) return "stopping";
	// `running` only says the child exists.  A manager that reports `ready`
	// keeps `starting` set while the readiness probe (readyPort/readyDelay)
	// is still pending, and the row stays "Starting" until it clears - showing
	// "Running" at spawn hid the whole probe.  An older manager never sends
	// `ready`, so running alone still means running there.
	if( task.running ) return ( task.starting && task.ready === false ) ? "starting" : "running";
	if( task.waiting ) return "waiting";
	if( task.starting ) return "starting";
	return "stopped";
}

function applyStatus( task, msg ) {
	if( msg.failed ) task.running = 0;
	else task.running = msg.running;
	task.ended = msg.ended;
	task.started = msg.started;
	// only present on newer managers; leaving them undefined just means the row
	// falls back to running/stopped as before.
	task.starting = msg.starting;
	task.waiting  = msg.waiting;
	task.stopping = msg.stopping;
	task.failed   = msg.failed;
	if( "ready" in msg ) task.ready = msg.ready;
	// a task with no program (see Task.isProbe); shows as Starting while it
	// probes and Running once its port answers, same as a spawned task.
	if( "probe" in msg ) task.probe = msg.probe;
	task.state = taskState( task );
}

export class MySystem extends System {
	constructor(msg) {
		super( {address:""}, msg.id, msg.port, msg.system, msg.tasks )
		this.disallowUpstreamTaskManagment = !!msg.disallowUpstreamTaskManagment;
		// the rows come with their flags but no `state`; the master's own list
		// computes it as it is loaded, and a system that connects later (or is in
		// the first `tasks` message) has to get the same, or its status column
		// stays blank until each task next changes
		if( this.tasks ) for( const task of this.tasks ) task.state = taskState( task );
		// Key the ids to this system, the way the master's page does for the
		// list it loads.  The status handler finds a box's task through
		// systemMap, so a page that did not do this itself - the trellis health
		// page - answered every status from a box with "unknown task" and
		// showed it at whatever state it had when it first reported.
		this.#index();
	}

	// ids -> this system, for the status handler and getTaskInfo
	#index() {
		if( !this.tasks ) return;
		for( const task of this.tasks ) {
			config.local.tasks[task.id] = task;
			config.local.systemMap[task.id] = this;
		}
	}

	addTask( id, task ) {
		// keep the id->system map in step the way AddSystem does for the initial
		// list; getTaskInfo() addresses the owning system through it, so without
		// this a task added after load was asked for from the master instead.
		config.local.tasks[id] = task;
		config.local.systemMap[id] = this;
		super.addTask( id, task );
	}
	// The peer reported its list again: it reconnected, or its tasks changed.
	// This used to only log, so the rows on the page stayed as they were when
	// the box went away - a task caught mid-start showed Starting for ever and
	// none of them showed as running, while pressing Start reached a task that
	// had been up the whole time and answered "Already started".
	updateTasks( tasks ) {
		const list = Array.isArray( tasks ) ? tasks : [];
		for( const task of list ) task.state = taskState( task );
		// ids that are not in the new list are gone; they resolve to this
		// system through systemMap, so a control aimed at one would be sent to
		// a task the peer no longer has
		if( this.tasks ) for( const old of this.tasks ) {
			if( list.find( task=>task.id === old.id ) ) continue;
			delete config.local.tasks[old.id];
			delete config.local.systemMap[old.id];
		}
		this.setTasks( list );
		this.#index();
	}
}

export class Protocol extends Events {
	static displayRequests = [];
	static taskRequests = [];
	static pluginRequests = [];
	static pathRequests = [];
	ws = null;

	stopTask( group, task ) {
		if( !task ) return;
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"stop", system:system.id, id:task.id } ) );
		else			
			this.ws.send( JSOX.stringify( {op:"stop", id:task.id } ) );
	}
	startTask( group, task ) {
		if( !task ) return;
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"start", system:system.id, id:task.id } ) );
		else			
			this.ws.send( JSOX.stringify( {op:"start", id:task.id } ) );
	}
	restartTask( group, task ) {
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"restart", system:system.id, id:task.id } ) );
		else			
			this.ws.send( JSOX.stringify( {op:"restart", id:task.id } ) );
	}
	showLog( group, task ) {
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"log", system:system.id, id:task.id } ) );
		else			
			this.ws.send( JSOX.stringify( {op:"log", id:task.id } ) );
	}

	// stop the stream when the viewer closes the window; showLog() starts it
	// again, backlog and all
	closeLog( group, task ) {
		if( !task ) return;
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"closeLog", system:system.id, id:task.id } ) );
		else
			this.ws.send( JSOX.stringify( {op:"closeLog", id:task.id } ) );
	}

	setTaskMonitor( task, monitor ) {
		this.ws.send( JSOX.stringify( {op:"updateDisplay", id:task.id, monitor:monitor}));
	}
	setTaskDisplay( task, display ) {
		this.ws.send( JSOX.stringify( { op:"updateDisplay", id:task.id, display:display}));
	}

	async getDisplays( ) {
		const p = new Promise( (res,rej)=>{
			Protocol.displayRequests.push( res );
			this.ws.send( "{op:getDisplays}" );
		})
		return p;
	}
	async getTaskInfo( task ) {
		const p = new Promise( (res,rej)=>{
			const system = config.local.systemMap[task];
			Protocol.taskRequests.push( {id:task,res} );
			//console.log("We are here in Get Task Info with "+task);
			this.ws.send( JSOX.stringify(  {op:"getTaskInfo", system:(system?system.id:config.local.system), id:task} ));
		});//.then( (obj)=>{/*obj is .task and .title which is task.title*/ /*console.log( "Got Data ?", task );*/  return obj;} );
		return p;
	}

	createTask( group, task ) {
		// event comes back as an addTask
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"createTask", system:system.id, task} ) );
		else
			this.ws.send( JSOX.stringify( {op:"createTask", task} ) );
	}

	updateTask( group, id, task ) {
		// event comes back as updateTask
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"updateTask", system:system.id, id, task} ) );
		else
			this.ws.send( JSOX.stringify( {op:"updateTask", id, task} ) );
	}

	// resolves with { plugins, settings } for that service manager
	async getPlugins( group ) {
		const system = config.local.systems.find( system=>system === group );
		const id = system ? system.id : config.local.system;
		const p = new Promise( (res,rej)=>{
			Protocol.pluginRequests.push( { id, res } );
			this.ws.send( JSOX.stringify( { op:"getPlugins", system:id } ) );
		} );
		return p;
	}

	// ask a service manager what a task's bin/altbin/work would resolve to;
	// resolves with { bin, altbin, work } of { path, exists } (or null if unset)
	resolvePaths( group, task ) {
		const system = config.local.systems.find( system=>system === group );
		const id = "paths-" + Math.random().toString( 36 ).slice( 2 );
		return new Promise( (res)=>{
			Protocol.pathRequests.push( { id, res } );
			this.ws.send( JSOX.stringify( { op:"resolvePaths", system:system ? system.id : config.local.system, id, task } ) );
		} );
	}

	setPlugins( group, plugins, settings ) {
		const system = config.local.systems.find( system=>system === group );
		const id = system ? system.id : config.local.system;
		this.ws.send( JSOX.stringify( { op:"setPlugins", system:id, plugins, settings } ) );
	}

	// stop the service manager itself (and everything it launched)
	shutdownLauncher( group ) {
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"shutdown", system:system.id } ) );
		else
			this.ws.send( JSOX.stringify( {op:"shutdown" } ) );
	}

	deleteTask( group, task ) {
		// delete comes back as deleteTask
		if( !task ) return;
		const system = config.local.systems.find( system=>system === group );
		if( system )
			this.ws.send( JSOX.stringify( {op:"deleteTask", system:system.id, id:task.id } ) );
		else
			this.ws.send( JSOX.stringify( {op:"deleteTask", id:task.id } ) );
	}

	// The login token this page holds (from /internal/requestService.js); its
	// svc.key is presented to the server as `auth`.  A key is one-shot on the
	// server side, so a login that happens again replaces it and is re-sent.
	#token = null;
	login( token ) {
		this.#token = token;
		this.#sendAuth();
	}
	#sendAuth() {
		const key = this.#token && this.#token.svc && this.#token.svc.key;
		if( !key || !this.ws || this.ws.readyState !== 1 ) return;
		this.ws.send( JSOX.stringify( { op:"auth", uid: key } ) );
	}

 	connect( to ) {
		to = to || location.protocol.replace( "http", "ws" )+"//"+location.host+"/";
		const ws = new WebSocket( to, "tasks");
		config.local.ws = this.ws = ws;
		// a reconnect leaves the previous socket's watchdog armed
		if( this.beat ) this.beat.stop();
		// A page left open on a service manager that then went away (powered
		// off, network pulled) never heard a close, so it sat showing the task
		// list as it last was - the worst failure a health display has, because
		// a frozen list reads as a healthy one.  The heartbeat ends that: the
		// manager serves a ping, this answers it and watches for the next, and
		// a ping that never comes closes the socket, which runs onclose below -
		// reset the page and start reconnecting, as for a clean disconnect.
		const beat = answerHeartbeat( { name: to
		      , send: ( msg )=>ws.send( msg )
		      , close: ( code, reason )=>{
				try { ws.close( code, reason ); } catch( err ) {}
				// a far end that is already gone never answers the close
				// frame either, so do not wait to be told
				if( ws.onclose ) ws.onclose();
			}
		      } );
		this.beat = beat;
		ws.onopen = ()=>{
			// a key minted while the socket was down is presented now
			this.#sendAuth();
		};
		ws.onmessage = function (evt) { 
				const received_msg = evt.data; 
			// the heartbeat is a bare string, not JSOX; answered here and it
			// goes no further, so the parser never sees it
			if( beat.receive( received_msg ) ) return;
			processMessage( JSOX.parse( received_msg ) );
		};
		ws.onclose = function() { 
			console.log( "Got a disconnect... should reconnect" );
			// the dead path calls this itself, so make it the once it was
			ws.onclose = null;
			beat.stop();
			config.local.reset();
			setTimeout( ()=>protocol.connect( to ), 5000 );
			// websocket is closed. 
		};

		function processMessage( msg ) {
			switch( msg.op ) {
			case "tasks":
				  // this would come in as extern.tasks ?
				if( "systems" in msg )
					for( let system of msg.systems ) {
						//console.log( "System:", system );
						system = new MySystem( system );
						protocol.on( "addSystem", system );
					}
				config.local.system = msg.system;
				config.local.taskData = msg.tasks;
				for( let task of msg.tasks ) {
					task.state = taskState( task );
					protocol.on( "addTask",  [task.id,task] );
					config.local.tasks[task.id] = task;
					config.local.systemMap[task.id] = {id:msg.system,tasks:msg.tasks};
				}
				// this should publish an event; but this was tied into the UI.
				protocol.on( "addTaskList", [ config.local.firstPage, config.local,  "taskData" ])

				break;
			case "addTask":
				if( msg.task ) msg.task.state = taskState( msg.task );
				if( msg.system && msg.system !== config.local.system) {
					for( let system of config.local.systems ) {
						if( system.id === msg.system ) {
							system.addTask( msg.id, msg.task );
							return;
						}
					}
				}
				else {
					config.local.tasks[msg.id] = msg.task;
					config.local.taskData.push( msg.task );
					protocol.on("addTask", [msg.id, msg.task] );
				}
				break;
			case "updateTask":
				protocol.on( "updateTask", [msg.id, msg.task] );
				break;
			case "deleteTask":
				// route it the way addTask is routed - a remote task lives in
				// that system's own list and grid, not in the master's.
				if( msg.system && msg.system !== config.local.system ) {
					for( let system of config.local.systems ) {
						if( system.id === msg.system ) {
							system.deleteTask( msg.id );
							break;
						}
					}
				}
				protocol.on( "deleteTask", msg.id );
				break;
			case "extern.tasks":
				protocol.on( "extern.task", msg );
				break;
			case "deleteSystem":
				protocol.on( "deleteSystem", msg.id );
				break;
			case "delete":
				{
					const task = config.local.tasks[msg.id];
					config.local.statusDisplay.deleteRow( task );
					for( let t = 0; t < config.local.taskData.length; t++ ) {
						if( config.local.taskData[t].id === msg.id ) {
							config.local.taskData.splice( t, 1 );
							break;
						}
					}
				}
				break;
			case "backlog":
				{
					const log = config.local.logs[msg.id];
					protocol.on( "insertBackLog", [log, msg.backlog] );
				}
				break;
			case "log":
				{
					const log = config.local.logs[msg.id];
					const task = config.local.tasks[msg.id];
					if( task && !log ) {
						protocol.on( "addTaskLog", [ task, msg.log ] );
					} else {
						//log.logFrame.show();
						//debugger;
						if( "at" in msg ) 
							;//insertBackLog( msg )
						else
							log.add( msg.log );
					}
				}
				break;
			case "stopping":
				protocol.on( "stopping", msg.task );			
				break;
			case "stop":
				protocol.on( "stop", msg.task );			
				break;
			case "status":
				
				{
					const task = config.local.tasks[msg.id];
					const system = config.local.systemMap[msg.id];
					if( task && !system )
					{
						applyStatus( task, msg );
						config.local.refresh();
						//console.log( "Replacing status?  need to update statuses" );
						return;
					} else if( system ) {
						// no system means the task is gone - stopping a task as
						// part of deleting it reports its status after the
						// delete was broadcast, so this arrives for a row that
						// has already been dropped.
						{
							let task = null;
							for( task of system.tasks ) {
								if( task.id === msg.id ) {
									applyStatus( task, msg );
									config.local.refresh();
									break;
								}
							}
							if( task) break;
						}
					}
				}
				console.log( "Status for unknown task" );
				break;
			case "displays":
				{
					const request = Protocol.displayRequests.shift();
					request( msg.displays );
				}
				break;
			case "plugins":
				{
					// a broadcast after someone saved has no request waiting
					for( let r = 0; r < Protocol.pluginRequests.length; r++ ) {
						const request = Protocol.pluginRequests[r];
						if( request.id === msg.system ) {
							request.res( { plugins: msg.plugins || [], settings: msg.settings || {} } );
							Protocol.pluginRequests.splice( r, 1 );
							break;
						}
					}
				}
				break;
			case "resolvedPaths":
				{
					const at = Protocol.pathRequests.findIndex( request=>request.id === msg.id );
					if( at >= 0 ) Protocol.pathRequests.splice( at, 1 )[0].res( msg.paths || {} );
				}
				break;
			case "taskInfo":
				{
					for( let r = 0; r < Protocol.taskRequests.length; r++ ) {
						const request = Protocol.taskRequests[r];
						if( request.id === msg.id ) {
							request.res( {task: msg.task, title: msg.title } );
							Protocol.taskRequests.splice( r, 1 );
							break;
						}
					}
				}
				break;
			case "login":
				protocol.on( "login", null )

				break;
			case "auth":
				// the server's answer to the key sent in connect(): whether this
				// socket may manage things now
				protocol.on( "auth", msg );
				break;
			}
		}
	}
}

export const protocol = new Protocol();
export default protocol;

/*
  Login.

  The page does not know which provider its server has - the sideplayr employee
  login, the d3x0r user database, or none - and it should not: the server's
  login plugin serves /internal/requestService.js, a module with one call,
  requestService( domain, service, cb ), that puts its own form over the page
  and hands cb a token.  Domain and service are null here so the served module
  fills in its own defaults; a page that wants a specific service names it.  No
  plugin means a 404, which is the read-only "No User Server" page.

  The token's `svc.key` is what this page's own server can turn into a person;
  see Protocol.connect(), which sends it as `auth` on the tasks socket.

  This is a CALL and not something importing this module does, because the form
  it draws is the server's own HTML and this module is no longer only used by
  this server's own pages: the Tessera Trellis health view imports it
  cross-origin, and a trellis page with a foreign login box floating over it is
  neither service's layout.  A page that already holds a credential calls
  `protocol.login( token )` instead and never asks for the form - see
  `hostedLogin` below, which this manager's own index.js calls.
*/
export function hostedLogin() {
	return import( "/internal/requestService.js" ).then( (module)=>{
		module.requestService( null, null, (token)=>{
			protocol.login( token );
			return protocol.on( "login", token );
		} );
		return module;
	} ).catch( (err)=>{
		console.log( "No login provider on this server (no /internal/requestService.js):", err.message || err );
		setTimeout( ()=>{
			protocol.on( "login", "No User Server" );
		}, 25 );
	} );
}

/*
  Present a key this page got from somewhere else - a ticket another service
  vouched for, say - rather than asking the server's provider for a form.  It
  is the same `auth` either way; what differs is who collected it.
*/
export function loginWithKey( key ) {
	if( !key ) return;
	protocol.login( { svc: { key } } );
}
