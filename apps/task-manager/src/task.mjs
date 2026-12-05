
import {local} from "./local.mjs"
import {sack} from "sack.vfs"
import {Events} from "sack.vfs/Events2"
import path from "path"
import fs from "fs"
const JSOX = sack.JSOX;
const disk = sack.Volume();

export const config = {
	pwdBare:null, config:null, send:null, local : null
}

let pendingDepends = [];

// True while closeAllTasks() is sweeping.  Stopping tasks one at a time races
// its own cascade: a dependant torn down before the sweep reaches it still has
// its own restart pending, fires it, and its start() drags the dependency back
// up - which is how things came back just as the manager was exiting.
let stoppingAll = false;

// lines of output retained per task; a long lived service would otherwise grow
// #log without bound.  Override per task with `maxLogLines` in the task config.
const DEFAULT_MAX_LOG_LINES = 5000;
const DEFAULT_MAX_MASTER_LOG_LINES = 5000;
// trim in chunks - splicing the front on every line is O(n) per line.
const LOG_TRIM_SLACK = 1024;

// how long a task gets to exit on its own before it is force-killed, and the
// hard cap after which a shutdown stops waiting for it at all rather than
// hanging the whole process on one task that will not die.
const TASK_STOP_KILL_MS = 1500;
const TASK_STOP_GIVEUP_MS = 15000;

// Readiness.  A task is "ready" as soon as it is running unless it says
// otherwise with readyPort (wait for something to accept a connection there) or
// readyDelay (just wait).  Dependants hold off until then - without it,
// dependsOn only ordered the launches, it did not space them.
const READY_POLL_MS = 250;
const READY_TIMEOUT_MS = 30000;

// A task with no `bin` launches nothing; it IS its readiness check.  With a
// readyPort it is a probe on something this manager does not run (a remote
// service, say), ready while the port answers.  Once ready it keeps checking,
// and after enough misses in a row it goes down the way a process exit does -
// dependants cascade - and resumes probing until the port is back.  With no
// port at all it is a plain placeholder: ready as soon as it is started, which
// makes a name several tasks can depend on.  Override per task with
// readyRecheck (ms between checks) and readyMisses.
const READY_RECHECK_MS = 5000;
const READY_MISSES = 3;

// `readyOnExit`: a pre-run step, such as killing the stray browser processes
// that stop a fresh instance from coming up.  It is never ready while it runs;
// a clean exit is the ready edge that starts its dependants, and ready drops
// again at once, so the next start of a dependant runs this again first.  A
// non-zero exit starts nothing.  Finishing is not dying, so dependants are not
// cascaded down, and `restart` is ignored - it would only loop.

// `greeting` (ms, 0 = off): a connect is not enough - something must also SAY
// something within that long.  A forwarding tunnel (ssh -L) accepts on its
// local port before the far end is reached, so a bare connect passes while the
// tunnel is dead; a server that speaks first (MySQL, SSH, SMTP...) only gets
// its greeting through when the whole path is up.
function probePort( host, port, maxWait = 1000, greeting = 0 ) {
	return new Promise( ( resolve )=>{
		let settled = false;
		let timeout;
		const done = ( open )=>{
			if( settled ) return;
			settled = true;
			clearTimeout( timeout );
			socket.close();
			resolve( open );
		};
		const socket = sack.Network.TCP( { toAddress:host, toPort:port, timeout:maxWait
			, connect:()=>{
				if( !greeting ) return done( true );
				clearTimeout( timeout );
				timeout = setTimeout( ()=>done( false ), greeting );
			}
			, message:( buf )=>{ if( buf && ( buf.length || buf.byteLength ) ) done( true ); }
			, error:()=>done( false )
			, close:()=>done( false )
		} );
		timeout = setTimeout( ()=>done( false ), maxWait );
	} );
}

// readyGreeting: true means a 2 second wait for the greeting, a number is ms
function greetingOf( task ) {
	const g = task.readyGreeting;
	if( g === true ) return 2000;
	return Number( g ) > 0 ? Number( g ) : 0;
}

function getLogPage( log, logBase, from = logBase + log.length, length = 20 ) {
	const lineCount = Math.max( 0, Math.floor( length ) || 0 );
	const start = Math.max( from - lineCount, logBase );
	const end   = Math.max( from, logBase );
	const atFloor = start <= logBase && logBase > 0;
	return { at: atFloor?0:start
	       , truncated: atFloor
	       , log: log.slice( start - logBase, end - logBase ) };
}

export function getMasterLog( from, length ) {
	return getLogPage( local.masterLog, local.masterLogBase, from, length );
}

function addMasterLogEntry( task, logEntry ) {
	local.masterLog.push( { taskId:task.id, taskName:task.name, log:logEntry } );
	const maxLog = config.config?.maxMasterLogLines || DEFAULT_MAX_MASTER_LOG_LINES;
	if( local.masterLog.length > maxLog + LOG_TRIM_SLACK ) {
		const drop = local.masterLog.length - maxLog;
		local.masterLog.splice( 0, drop );
		local.masterLogBase += drop;
	}
}

function taskWorkPath( work ) {
	return work ? path.resolve( config.pwdBare || process.cwd(), work ) : ( config.pwdBare || process.cwd() );
}

function resolveTaskBin( task, bin ) {
	if( !bin || !/[\\/]/.test( bin ) ) return bin;
	if( path.isAbsolute( bin ) ) return path.normalize( bin );

	const resolved = path.resolve( taskWorkPath( task.work ), bin );
	if( disk.exists( resolved ) ) return resolved;

	return bin;
}

// PATH as a task's child would see it (prePath/postPath applied), or null when
// the task uses the manager's own PATH unchanged.
function taskPathEnv( task ) {
	const sep = process.platform === "win32" ? ";" : ":";
	let p = null;
	if( task.prePath ) p = task.prePath + sep + process.env.PATH;
	if( task.postPath ) p = ( p || process.env.PATH ) + sep + task.postPath;
	return p;
}

// Bare program names looked up on PATH, keyed by name and PATH, so the editor
// asking after every keystroke doesn't spawn `where`/`which` each time.  A miss
// is forgotten after a while in case the program gets installed.
const binLookups = new Map();
const BIN_MISS_TTL = 30000;

function findOnPath( name, pathEnv ) {
	const key = name + "\0" + ( pathEnv || "" );
	let pending = binLookups.get( key );
	if( pending ) return pending;
	pending = new Promise( (res)=>{
		let out = "";
		const win = process.platform === "win32";
		try {
			const opts = { // a full path so stdout is captured on windows
			               bin: win ? path.join( process.env.SystemRoot || "C:\\Windows", "System32", "where.exe" ) : "/usr/bin/which"
			             , args: [ name ]
			             , firstArgIsArg: true
			             , hidden: true
			             , input( buffer ) { out += buffer; }
			             , errorInput() {}
			             , end() {
				const first = out.split( /\r?\n/ ).map( line=>line.trim() ).find( line=>line );
				res( first || null );
			} };
			// only when overriding: sack.Task reads `env` as an object whenever the
			// key is present, and an undefined value crashes it.
			if( pathEnv ) opts.env = Object.assign( {}, process.env, { PATH: pathEnv } );
			sack.Task( opts );
		} catch( err ) {
			console.log( "Failed to look up", name, "on PATH:", err );
			res( null );
		}
	} );
	binLookups.set( key, pending );
	pending.then( found=>{ if( !found ) setTimeout( ()=>binLookups.delete( key ), BIN_MISS_TTL ); } );
	return pending;
}

// What a task's bin/altbin/work would resolve to if it were started now; the
// editor shows these so a relative path or bare program name can be checked
// before saving.  Each is { path, exists }, or null when the field is unset.
export async function resolveTaskPaths( task ) {
	const work = taskWorkPath( task.work );
	const pathEnv = taskPathEnv( task );
	async function resolveBin( bin ) {
		if( !bin ) return null;
		if( /[\\/]/.test( bin ) ) {
			// same rule as resolveTaskBin(), but always report the absolute form so
			// a missing relative program still shows where it was looked for
			const resolved = path.isAbsolute( bin ) ? path.normalize( bin ) : path.resolve( work, bin );
			return { path: resolved, exists: disk.exists( resolved ) };
		}
		// a bare name is left to the system's search, so report what PATH finds
		const found = await findOnPath( bin, pathEnv );
		return { path: found, exists: !!found };
	}
	return { work: { path: work, exists: disk.exists( work ) }
	       , bin: await resolveBin( task.bin )
	       , altbin: await resolveBin( task.altbin )
	       };
}

function getPtySize( task ) {
	const ptySize = task.ptySize || task.pty || {};
	return {
		cols: ptySize.cols || ptySize.columns || 80,
		rows: ptySize.rows || ptySize.lines || 30,
		width: ptySize.width || 0,
		height: ptySize.height || 0,
	};
}

export class Task extends Events {
	started = new Date(0);
	starting = false;
	// wants to run, but a dependency is not ready yet - #startDependants will
	// start it when that clears.  Distinct from `starting`, which has to go back
	// to false while waiting or the dependency-ready path refuses to start it.
	waiting = false;
	ended = new Date();
	running = false;
	failed = false;
	id = sack.Id();
	name = null;
	stopped = false;
	stopping = false;
	// serialized out to clients: the graph they need to spot dependency loops,
	// and whether this task has satisfied its readiness check yet.
	dependsOn = [];
	ready = false;
	// Stopped by hand, as opposed to stopped because something it needed went
	// away.  A held task stays down: nothing may start it as a side effect of
	// starting something else.  Cleared when it is started or restarted.
	held = false;

	#autoEndBatch = false;
	#log = [];
	#logBase = 0; // lines discarded off the front of #log; `at` stays absolute
	#task = null; // task definition
	#run = null;  // running service instance handle
	#exitCode = null; // set before clearing #run
	#ws = []; // task definition
	#restart = false;
	#ranOnce = false;
	#dependsOn = [];
	#dependants = [];
	#killed = false;
	#path = null;
	#stopTimer = null;
	#stopWaiters = []; // resolvers waiting for this task to actually stop
	#readyRun = 0; // generation, so a restart abandons the previous probe

	constructor(task) {
		super();
		this.#task = task;
		this.name = task.name;
		this.noAutoRun = task.noAutoRun;
		this.#autoEndBatch = task.autoEndBatch || false;
		if( task.moveTo ) {
			task.moveTo.cb = (yesno)=>{
				if( !yesno ) {
					console.log( "Timed out move... trying move again:", this.name );
					this.move();
				} else {
					console.log( "Moved task:", this.name );
					setTimeout( ()=>this.clickWindow(), 2000 );
				}
			}
		}
		if( task.style ) {
			task.style.cb = (stylesSet)=>{
				if( stylesSet !== 7 ) {
					console.log( "Timed out styles... trying style again:", this.name );
					this.style();
				} else {
					console.log( "Styled task:", this.name );
					//setTimeout( ()=>this.clickWindow(), 2000 );
				}
			}
		}
		//if( task.work && ( task.work[0] !== '/' && task.work[1] !== ':' )  )
		//	this.work = config.pwdBare + "/" + task.work;
		//else this.work = task.work;
		this.#restart = task.restart || false;
		if( task.prePath ) {
			if( process.platform === "win32" )
				this.#path = task.prePath + ";" + process.env.PATH;
			else
				this.#path = task.prePath + ":" + process.env.PATH;

		}
		if( task.postPath ) {
			if( process.platform === "win32" )
				this.#path = process.env.PATH + ";" + task.postPath;
			else
				this.#path = process.env.PATH + ":" + task.postPath;
		}

		if( task.dependsOn ) this.#setDeps( task.dependsOn );
		for( let p = 0; p < pendingDepends.length; p++ ) {
			const pd = pendingDepends[p];
			if( pd.dep === this.name ) {
				if( !pd.task.#dependsOn.find( t=>t === this ) )
					pd.task.#dependsOn.push( this );
				this.#dependants.push( pd.task );
				pendingDepends.splice( p, 1 );
				p--;
			}
		}
	}

	clickWindow() {
		let x, y;
		if( "connector" in this.#task.moveTo || "display" in this.#task.moveTo || "monitor" in this.#task.moveTo) {
			const displays = sack.Task.getDisplays();
			let dev;
			// click on the connector, display or monitor the task is supposed to be at
			// otherwise use the expected position of the window to find where to click.
			for( let device of displays.device ) {
				if( device.connector === this.#task.moveTo.connector ) {
					dev = device;
				}
				else if( device.display === this.#task.moveTo.display ) {
					dev = device;
				}
				// fixup monitor links, join records.
				for( let monitor of displays.monitor ) {
					if( monitor.display === device.display ) {
						device.monitorName = device.monitor;
						device.monitor = monitor;
						monitor.device = device;
						break;
					}
				}
			}
			
			//console.log( "Dev?", dev, this.#task.moveTo.display );
			if( dev ) {
				x = dev.monitor.x + dev.monitor.width/2;
				y = dev.monitor.y + dev.monitor.width/2;
			} else {
				console.log( "Failed to match display..." );
				return;
			}
		} else {
			x = this.#task.moveTo.x + this.#task.moveTo.width/2;
			y = this.#task.moveTo.y + this.#task.moveTo.height/2;
		}
		//console.log( "Generate click after move:", this.name, x, y );
		sack.Mouse.clickAt( x, y );
	}

	// every status broadcast carries the same shape, so a client can tell a task
	// that is coming up from one that is running from one that is going down.
	sendStatus( extra ) {
		// `system` names where the task is, and upstream needs it: a manager
		// this one reports to keeps a copy of our task list, and it can only
		// find the row to update by system id.  Without it every status a
		// downstream sent was dropped there, so its cached list stayed at
		// whatever the last full report said - a page opened later showed a box
		// frozen at the state it had when it connected, while pressing Start
		// reached the task that was running all along.  Our own clients key off
		// `id` alone and do not mind it being here.
		config.send( Object.assign( { op:"status", system: config.local && config.local.id, id:this.id
		    , running: this.running
		    , started: this.started, ended: this.ended
		    , starting: this.starting, waiting: this.waiting
		    , stopping: this.stopping, failed: this.failed
		    , ready: this.ready, probe: this.isProbe }, extra ) );
	}

	// no program to run: this task is only its readiness check (see the
	// READY_RECHECK_MS comment above).
	get isProbe() {
		return !this.#task.bin;
	}
	// ready is the clean exit, not the launch (see the readyOnExit comment above)
	get readyOnExit() {
		return !!this.#task.readyOnExit && !this.isProbe;
	}

	get task() {
		// get the original task configuration
		return this.#task;
	}
	get title() {
		// get current task title of main window
		if( this.#run && "windowTitle" in this.#run)
			return this.#run.windowTitle();
		return "no title";
	}

	set autoEndBatch( val ) {
		// this was automatic code, but shouldn't
		// really be done, except on demenad....
		// nothing demands it.
		this.autoEndBatch = val;
	}

	get run() {
		// get run handle
		return this.#run;
	}
	get killed() {
		// get run handle
		return this.#killed;
	}

	get hasDepends() {
		return !!this.#dependsOn.length;
	}
	set restart(val) {
		if( !val ) this.#restart = val;

		if( val && this.#task.restart ) {
			// only enable restart if task configuration allows it
			this.#restart = val;
			if( this.running ) this.stop();
			else if( !this.running ) this.start();
		} else if( val && !this.running ) this.start();
	}

	get restart() {
		return this.#restart;
	}

	/**
	 * Bounce this task ONCE, now, whatever its configuration says.
	 *
	 * `restart = true` is not this.  That setter arms the standing
	 * restart-on-exit POLICY, and it only acts at all when the task's own
	 * configuration permits that policy -- so asking it to restart a RUNNING
	 * task whose "restart automatically" box is unticked falls through every
	 * branch and does nothing at all.  Right for a policy, wrong for a button:
	 * the services people most want to bounce by hand are exactly the ones
	 * they have told the launcher not to bounce on its own.
	 *
	 * That dead button is worse than it sounds for anything this manager's own
	 * page authenticates through -- the game proxy -- because the only way
	 * left to bounce it was Stop followed by Start, and the Stop takes the
	 * login with it, so the Start can never be clicked.
	 *
	 * Deliberately does not TOUCH the restart policy: pressing a button once
	 * should not quietly leave a task set to come back for ever after, which
	 * is what routing it through the setter did.  `held` is cleared for the
	 * same reason an explicit start clears it -- somebody asked for this by
	 * hand, so this task's dependants are allowed to run again too.
	 *
	 * @returns {Promise<void>} resolves once it has been started again
	 */
	restartNow() {
		this.held = false;
		if( !this.running ) { this.start(); return Promise.resolve(); }
		// stop() resolves when the process is actually gone; starting on top of
		// one that has not exited yet is how you end up with two of them
		return Promise.resolve( this.stop() ).then( ()=>{
			// a task configured restart:true may have come back on its own
			// while we waited; do not bounce it a second time
			if( !this.running ) this.start();
		} );
	}

	get log() {
		const total = this.#logBase + this.#log.length;
		if( this.#log.length > 20 )
			return { at:total-20, log:this.#log.slice( this.#log.length - 20 ) };
		else return { at:this.#logBase, log: this.#log.slice() };
	}

	// `from` is an absolute line index - the oldest line the client holds.
	// Returns the requested lines before it, clamped to what is still retained.
	// `at:0` tells the client to stop asking; `truncated` says why.
	getLog( from = this.#logBase + this.#log.length, length = 20 ) {
		//console.log( "reading log from:", from, from - lineCount, from  );
		return getLogPage( this.#log, this.#logBase, from, length );
	}

	set ws( val) {
		if( this.#ws.indexOf( val ) < 0 ) this.#ws.push( val );
		// This used to do `val.onclose = close` to prune itself, which clobbered
		// the connection's own handler (main.mjs sets ws.onclose = handleClose,
		// so a client that opened any log stopped being cleaned up on
		// disconnect), and only ever pruned whichever task subscribed last.
		// handleClose walks the tasks instead.
		// log is a getter that returns the tail of the log really
		const log = JSOX.stringify( {op:"log", system: local.id, id:this.id, log:this.log } );
		//console.log( "ws sends:", log );
		val.send( log );
	}

	stopLog( ws ) {
		// don't send log to this socket anymore
		// (`this_` here was undefined - this threw, and nothing called it)
		const wsid = this.#ws.findIndex( val=>ws===val );
		if( wsid > -1 ) this.#ws.splice( wsid, 1 );
		return this.#ws.length;
	}

	get noKill() { return this.#task.noKill || false }

	set stopTimer( val ) { this.#stopTimer = val; }
	get stopTimer() { return this.#stopTimer; }
	// timeoutTaskStop() lives outside the class and needs to register itself
	get stopWaiters() { return this.#stopWaiters; }

	start() {
		if( stoppingAll ) {
			console.log( "Not starting", this.name, "- stopping all tasks" );
			return;
		}
		this.stopped = false;
		if( this.running ) {
			console.log( "Already started:", this.#task.name );
			return;
		}
		// these track the state of a single run instance; a new #run gets a
		// clean slate, otherwise a forced kill in one run leaves #killed set
		// and timeoutTaskStop() will never escalate to kill() again.
		this.#killed = false;
		this.stopping = false;
		this.failed = false;
		const work = this.#task.work && taskWorkPath( this.#task.work );
		if( work && !disk.isDir( work ) ){
			// log where the directory was actually looked for: a relative path
			// such as ../src resolves against the manager's cwd, not where the
			// config was written, and that is the usual surprise here.
			const why = `Working directory doesn't exist: ${this.#task.work} -> ${work}`;
			console.log( "Task not available:", this.name, "-", why );
			// into the task's own log too: that is where somebody looks when a
			// task shows Failed, and it used to be empty for this case.
			this.#send( { time:new Date(), error:true, line:why } );
			this.running = false;
			this.failed = true;
			this.starting = false;
			this.waiting = false;
			this.sendStatus();
			return;
		}

		// set starting to prevent dependancies from starting dependants
		this.starting = true;
		this.sendStatus();
		for( let dep of this.#dependsOn ) {
			if( dep.running ) continue;
			// a readyOnExit step is ready precisely when it is NOT running - this
			// is being started from its ready edge; running it again would run
			// the step twice for every launch
			if( dep.ready ) continue;
			if( dep.held ) {
				// somebody stopped this one deliberately; starting a dependant is
				// not a reason to bring it back up behind their back.
				console.log( "Not starting held dependency:", dep.name, "for", this.name );
				continue;
			}
			dep.start();
		}
		// Anything not ready yet will start this task itself once it is (see
		// #startDependants) - launching now would race ahead of it, which is how
		// a restarting dependant used to come up before its dependency was
		// listening.  A held dependency is not going to become ready, so an
		// explicit start of this task still goes ahead without it.
		const waiting = this.#dependsOn.filter( dep=>!dep.ready && !dep.held );
		if( waiting.length ) {
			console.log( "Holding", this.name, "until ready:"
			           , waiting.map( dep=>dep.name ).join( ", " ) );
			this.starting = false;
			this.waiting = true;
			this.sendStatus();
			return;
		}
		this.waiting = false;
		if( this.isProbe ) {
			// nothing to spawn; "running" here means the check is live.  #run
			// stays null, which is how stop()/kill() tell this apart from a child.
			console.log( "Starting probe:", this.#task.name );
			this.running = true;
			this.started = new Date();
			this.sendStatus();
			this.#beginReady();
			return;
		}
		let bin;
		if( process.platform === "linux" ) {
			bin = this.#task.bin; // linux will scan path for name
		}else if( !this.#task.bin.includes( ":" ) )
			bin = resolveTaskBin( this.#task, this.#task.bin );
		else {
			if( this.#task.altbin ) {
				if( disk.exists( this.#task.bin ) )
					bin = resolveTaskBin( this.#task, this.#task.bin );
				else bin = resolveTaskBin( this.#task, this.#task.altbin );
			} else
				bin = resolveTaskBin( this.#task, this.#task.bin ); // linux will scan path for name
		}
		if( this.#run ) this.#run.end();
		const this_ = this;
		console.log( "Starting:", this.#task.name );
		//console.log( "Starting:", bin, this );
		const env = Object.assign( {}, this.#task.env );
		if( this.#path ) env.PATH = this.#path;
		// Passing input/errorInput is what makes the launcher hand the child
		// pipes for stdout and stderr - so a `newConsole` task got a console
		// window with nothing routed to it, and cmd.exe's own banner and prompt
		// went to the log instead of the screen.  `noInheritStdio` is the switch
		// for "this task owns its stdio"; honour it by not capturing at all.
		// The cost is real and unavoidable: such a task has no Show Log output,
		// because output can go to the console or to us, not both.
		const ownStdio = !!this.#task.noInheritStdio;
		//env.PATH = this.#path;
		this.#run = sack.Task( {
		  work:this.#task.work,
		  bin:bin,
		  args:this.#task.args,
		  firstArgIsArg: this.#task.firstArgIsArg ?? true,
		  end: stop,
		  env,
		  input: ownStdio ? undefined : log,
		  errorInput: ( ownStdio || this.#task.usePty ) ? undefined : log2,
		hidden: this.#task.hidden,
		minimized: this.#task.minimized,
		maximized: this.#task.maximized,
			newGroup: this.#task.newGroup,
			noKill: this.#task.noKill,
			noWait: this.#task.noWait,
			newConsole : this.#task.newConsole,
			usePty : this.#task.usePty,
			useSignal : this.#task.useSignal,
			useBreak : this.#task.useBreak,
			moveTo : this.#task.moveTo,
			style : this.#task.style,
			noInheritStdio : this.#task.noInheritStdio,
			programName : this.#task.programName,
		} );
		//console.log( "Task:", this.#task );
		if( this.#run ) {
			if( this.#task.usePty && ( this.#task.ptySize || this.#task.pty ) && typeof this.#run.setPtySize === "function" ) {
				const ptySize = getPtySize( this.#task );
				this.#run.setPtySize( ptySize.cols, ptySize.rows, ptySize.width, ptySize.height );
			}
			this.running = true;
			this.started = new Date();
			this_.sendStatus();
			// `starting` spans process creation through readiness.  `running`
			// only says that the child exists; dependants still wait for ready.
			this.#beginReady();
		}else { 
			this.starting = false;
			this.failed = true;
			this.sendStatus();
			console.log( 'failed to start? try altbin?' );
		}

		function log(buffer) {
			//console.log( "Adding stdout log:", buffer );
			if( this_.#autoEndBatch ) {
				if( buffer === "Terminate batch job (Y/N)? " ) this_.#run.write( "y\n" );
			}
			// strip newlines - attempts to line gather...
			if( buffer.endsWith("\n" ) ) 
				buffer = buffer.slice( 0, -1 );

			const msg = { time:new Date(), error: false, line:buffer};
			this_.#send( msg );
			if( !this_.#task.temporary ) {
				const saneBuffer = buffer.replaceAll( '\r\r\n', '\n' ).replaceAll( "\r\n", "\n" );
				const lines = saneBuffer.split('\n' );
				for( let line of lines ) 
					console.log( this_.#task.name, ":", line );
			}
		}
		function log2(buffer) {
			//console.log( "stderr log:", buffer );
			if( buffer.endsWith("\n" ) ) 
				buffer = buffer.slice( 0, -1 );
			const msg = { time:new Date(), error: true, line:buffer};
			this_.#send( msg );
			if( !this_.#task.temporary ) {
				const saneBuffer = buffer.replaceAll( '\r\r\n', '\n' ).replaceAll( "\r\n", "\n" );
				const lines = saneBuffer.split('\n' );
				for( let line of lines ) 
					console.log( this_.#task.name, ":", line );
			}
		}
		/* this is the low level task end callback
         the native code has ended. */
		function stop() {
			// exitCode can be null/undefined; #ended copes with that.
			this_.#ended( this_.#run ? this_.#run.exitCode : this_.#exitCode );
		}
		if( this.#task.multiStart ) {
			const sameConfig = local.tasks.find( t=>t.#task === this.#task );
			const unstarted = local.tasks.find( t=>t.#task === this.#task && !t.#run && !t.running && !t.starting );
			if( !unstarted ) {
				const noAutoRun = this.#task.noAutoRun;
				this.#task.noAutoRun = true;
				const nextTask = new Task( this.#task );
				this.#task.noAutoRun = noAutoRun;
				//config.tasks.push( task );
				local.tasks.push( nextTask );
				local.taskMap[nextTask.id] = nextTask;
				if( local.addTask ) local.addTask( nextTask.id, nextTask );
			}
		}
	}

	#send( buffer ) {
		this.#log.push( buffer );
		addMasterLogEntry( this, buffer );
		const maxLog = this.#task.maxLogLines || DEFAULT_MAX_LOG_LINES;
		if( this.#log.length > maxLog + LOG_TRIM_SLACK ) {
			const drop = this.#log.length - maxLog;
			this.#log.splice( 0, drop );
			this.#logBase += drop;
		}
		if( !this.#ws.length )
			return;
		const msg = { op:"log", system:local.id, id:this.id, log: buffer };
		const msg_ = JSOX.stringify( msg ) ;
		//console.log( "msg to send:", msg_ );
		// a socket that went away without being pruned would throw here
		this.#ws.forEach( ws=>(ws.readyState === 1) && ws.send( msg_ ) );
	}
	// This run is over - the child exited, or a probe was stopped or lost its
	// port.  One path for all of them so dependants cascade and restart rules
	// apply the same way whether or not there was ever a process.
	#ended( exitCode ) {
		// a pre-run step that finished on its own, cleanly: this exit is what
		// its dependants have been waiting for
		const finished = this.readyOnExit && !this.stopped && !this.#killed
		               && ( exitCode ?? 0 ) === 0;
		this.ended = new Date();
		this.running = false;
		this.starting = false;
		if( finished ) {
			this.ready = true;
			this.on( "ready", true );
		} else {
			if( this.readyOnExit && !this.stopped && !this.#killed ) {
				console.log( "Pre-run step failed:", this.name, "- not starting what depends on it" );
				this.failed = true;
			}
			this.ready = false;
			this.on( "ready", false );
		}
		this.#readyRun++; // abandon any readiness probe still polling
		if( this.#stopTimer) {
			clearTimeout ( this.#stopTimer )
			this.#stopTimer = 0;
		}
		// Settle everyone waiting on this task from the end event itself.
		// There is only one #stopTimer slot, so with more than one wait
		// outstanding the clearTimeout above would cancel the only armed
		// tick and orphan the promise a shutdown was waiting on.
		this.#stopWaiters.splice( 0 ).forEach( resolve=>resolve( true ) );
		this.stopping = false;
		console.log( "Task ended:", this.name, this.ended, exitCode
		           , (exitCode??0).toString(16) );
		this.#ranOnce = true;
		this.#exitCode = exitCode;
		this.#run = null;
		if( finished ) {
			// the edge: kick dependants while ready reads true, then drop it
			// (silently - nobody needs a false for a step that succeeded) so
			// the next start of a dependant runs this step again first.
			this.waiting = false;
			this.sendStatus();
			this.#startDependants();
			this.ready = false;
			this.sendStatus();
			return;
		}
		if( !this.readyOnExit ) for( let dep of this.#dependants ) {
			dep.stop();
			dep.#ranOnce = false;
		}
		if( !this.#stopTimer && !this.readyOnExit ) {
			if( this.#restart && this.dependenciesHeld ) {
				// this was torn down because something it depends on was
				// stopped by hand.  Restarting now would run it without that
				// dependency, and its start() would try to drag the held task
				// back up.  Wait to be started when that one comes back.
				console.log( "Not restarting", this.name
				           , "- a dependency is stopped:", this.heldDependencies.join(", ") );
			} else if( this.#restart ) {
				//console.log( "doing resume timeout", this.#task.restartDelay)
				console.log( "this should restart?" );
				if( this.#task.restartDelay )
					setTimeout( ()=>this.start(), this.#task.restartDelay );
				else
					setTimeout( ()=>this.start(), 200 );
			} else if( this.isProbe && !this.stopped && !this.held && !this.#killed ) {
				// a probe that lost its port was not asked to go away; keep
				// watching for the port to come back, whatever `restart` says
				const recheck = Number( this.#task.readyRecheck ) || READY_RECHECK_MS;
				setTimeout( ()=>this.start(), recheck );
			}
		}
		//console.log( "stopped:", this.#task.name );
		this.waiting = false;
		this.sendStatus();
	}

	kill() {
		this.#killed = true;
		if( this.#run )
			this.#run.terminate();
		else if( this.running )
			this.#ended( 0 ); // a probe: there is no process, so end it here
	}
	stop() {
		//console.log( "Stop command: ", this.stopped, this.#run, this.stopped );
		if( this.stopped )
			// already asked to stop once - the caller still needs something to
			// wait on, and returning undefined here made closeAllTasks() fall
			// back to starting a second, competing wait loop.
			return this.running ? timeoutTaskStop( this ) : Promise.resolve( true );
		//console.trace( "STOPPED?", this.stopped, this.#run );
		if( this.#run )
			this.#run.end();
		else if( this.running ) {
			// a probe has no end event coming; end it now so timeoutTaskStop()
			// finds it down on its first tick instead of escalating to a kill
			// of nothing and waiting out the give-up cap.  `stopped` first, so
			// #ended knows this was asked for and does not resume probing.
			this.stopped = true;
			this.#ended( 0 );
		}
		// stop things this depends on.
		for( let dep of this.#dependants ) {
			if( dep.#run ) {
				//console.log( "dep running: ", dep.name );
				if( !dep.stopped ) {
					dep.stopped = true;
					dep.#run.end();
					timeoutTaskStop( dep );
				}
			} else if( dep.waiting ) {
				// held on this task becoming ready - which it now never will.
				// It would otherwise show "Waiting" forever; treat it like the
				// running dependants and take it down with us.
				dep.waiting = false;
				dep.stopped = true;
				dep.sendStatus();
			}
			dep.#ranOnce = false;
		}
		const p = timeoutTaskStop( this );
		this.stopped = true;
		return p;
	}

	update( task ) {
		const keys = Object.keys( task );
		// update existing internal task config
		for( let key of keys ) {
			if( this.#task[key] !== task[key]){
				switch( key ) {
				case "bin":
					break;
				case "altbin":
					break;
				}
				this.#task[key] = task[key];
			}
		}
		this.noAutoRun = task.noAutoRun;
		// `name` is a public field of the Task itself - that is what gets
		// serialized into the client's task list - so writing it into #task
		// alone would leave every display on the old name until a restart.
		if( "name" in task ) this.name = task.name;
		//if( ( task.work[0] !== '/' && task.work[1] !== ':' )  )
		//	this.work = config.pwdBare + "/" + task.work;
		//else this.work = task.work;

		this.#restart = task.restart || false;
		// only when the caller actually said something about them - loadTask()
		// re-runs update() for configs that never mention dependsOn.
		if( "dependsOn" in task ) this.#setDeps( task.dependsOn );
	}
	// Replace the dependency set.  This used to only ever add: editing a task
	// could not remove a dependency, and saving the same task twice pushed the
	// same entry into #dependsOn again.
	#setDeps( deps ) {
		this.dependsOn = deps ? ( ( "object" === typeof deps && deps.length !== undefined )
		                          ? deps.slice() : [ deps ] )
		                      : [];
		for( const old of this.#dependsOn ) {
			const at = old.#dependants.indexOf( this );
			if( at >= 0 ) old.#dependants.splice( at, 1 );
		}
		this.#dependsOn.length = 0;
		// a task that no longer depends on anything is startable on its own
		// again, so drop any queued lookups that would re-link it later.
		for( let p = pendingDepends.length - 1; p >= 0; p-- )
			if( pendingDepends[p].task === this ) pendingDepends.splice( p, 1 );
		if( !deps ) return;
		const list = ( "object" === typeof deps && deps.length !== undefined ) ? deps : [ deps ];
		for( const dep of list ) this.#addDep( dep );
	}
	#addDep( dep ){
		const oldTask = findTask( dep );
		if( oldTask ) {
			if( !oldTask.#dependants.find( t=>t === this )) {
				oldTask.#dependants.push( this );
			}
			if( !this.#dependsOn.find( t=>t === oldTask ) )
				this.#dependsOn.push( oldTask );
		} else {
			// not loaded yet (or not any more); pick it up when it appears
			console.log( "Dependant task is not found:", dep, "for", this.name );
			pendingDepends.push( { task:this, dep } );
		}
	}

	// Every dependency satisfied?  A dependant can have more than one, and the
	// one that just became ready is not necessarily the last.
	get depsReady() {
		return this.#dependsOn.every( dep=>dep.ready );
	}

	// something this task needs was stopped by hand
	get dependenciesHeld() {
		return this.#dependsOn.some( dep=>dep.held );
	}
	get heldDependencies() {
		return this.#dependsOn.filter( dep=>dep.held ).map( dep=>dep.name );
	}

	#startDependants() {
		if( stoppingAll ) return;
		for( let dep of this.#dependants ) {
			if( dep.held ) {
				// stopped by hand; coming back up is not this task's call
				console.log( "Dependant is stopped, leaving it down:", dep.name );
				continue;
			}
			if( dep.running || dep.starting ) {
				console.log( "Dependant task is still running:", dep.name, dep.starting, dep.running );
				continue;
			}
			if( !dep.depsReady ) {
				console.log( "Dependant still waiting on another dependency:", dep.name );
				continue;
			}
			console.log( "Task ready, starting Dep:", dep.name );
			dep.start();
		}
	}

	#setReady( run ) {
		if( run !== this.#readyRun || !this.running ) return; // superseded, or gone
		this.ready = true;
		this.on( "ready", true );
		this.starting = false;
		this.sendStatus();
		this.#startDependants();
	}

	#beginReady() {
		const run = ++this.#readyRun;
		if( this.readyOnExit ) {
			// nothing to wait for while it runs; #ended() supplies the ready edge
			this.starting = false;
			this.sendStatus();
			return;
		}
		const port = Number( this.#task.readyPort ) || 0;
		const delay = Number( this.#task.readyDelay ) || 0;
		if( !port && !delay ) return this.#setReady( run ); // launched is ready

		if( !port ) {
			setTimeout( ()=>this.#setReady( run ), delay );
			return;
		}

		const host = this.#task.readyHost || "localhost";
		const limit = Number( this.#task.readyTimeout ) || READY_TIMEOUT_MS;
		const probe = this.isProbe;
		const started = Date.now();
		console.log( "Waiting for", this.name, "to listen on", host + ":" + port );
		const poll = ()=>{
			if( run !== this.#readyRun || !this.running ) return; // restarted or stopped
			probePort( host, port, 1000, greetingOf( this.#task ) ).then( ( open )=>{
				if( run !== this.#readyRun || !this.running ) return;
				if( open ) {
					console.log( "Task ready:", this.name, "-", host + ":" + port, "is listening" );
					this.#setReady( run );
					if( probe ) this.#watchPort( run, host, port );
					return;
				}
				// A process that never listens is let through so the chain is not
				// blocked outright.  A probe has nothing to let through: the port
				// answering is the whole task, so it keeps asking until stopped.
				if( !probe && Date.now() - started > limit ) {
					console.log( "Task never listened on", host + ":" + port
					           , "- continuing without it:", this.name );
					return this.#setReady( run );
				}
				setTimeout( poll, probe ? ( Number( this.#task.readyRecheck ) || READY_RECHECK_MS ) : READY_POLL_MS );
			} );
		};
		// give it a moment before the first attempt; a just-spawned process has
		// not had time to bind, and a refused connect is only noise.  A probe has
		// nothing to wait for, so it asks straight away.
		setTimeout( poll, probe ? 0 : READY_POLL_MS );
	}

	// A ready probe stays ready only while its port keeps answering.  Enough
	// misses in a row and it ends like a process exit would; #ended then
	// resumes probing (see the isProbe branch there) so it comes back on its
	// own once the port does.
	#watchPort( run, host, port ) {
		const recheck = Number( this.#task.readyRecheck ) || READY_RECHECK_MS;
		const maxMisses = Number( this.#task.readyMisses ) || READY_MISSES;
		let misses = 0;
		const check = ()=>{
			if( run !== this.#readyRun || !this.running ) return; // restarted or stopped
			probePort( host, port, 1000, greetingOf( this.#task ) ).then( ( open )=>{
				if( run !== this.#readyRun || !this.running ) return;
				if( open ) misses = 0;
				else if( ++misses >= maxMisses ) {
					console.log( "Probe lost:", this.name, "-", host + ":" + port
					           , "stopped answering (" + misses + " misses)" );
					return this.#ended( 1 );
				}
				setTimeout( check, recheck );
			} );
		};
		setTimeout( check, recheck );
	}

	move() {
		this.#run.moveWindow( this.#task.moveTo );
	}
	style() {
		this.#run.styleWindow( this.#task.style );
	}

}

function findTask( name ) {
	for( let testTask of config.local.tasks ) {
		if( testTask.name === name ){
			return testTask;
		}
	}
	return null;
}


export function terminateTasks() {
	const local = config.local;
	local.tasks.forEach( task=>{
		if (task.running && !task.noKill){
			task.restart = false;
		  	task.kill()
		};
	} );
}

export function closeAllTasks( ws ) {
	const local = config.local;
	const waits = [];

	// held first, and for every task rather than only the running ones: the
	// sweep below stops them one at a time, and each stop cascades into
	// dependants that the sweep has not reached yet.
	stoppingAll = true;
	local.tasks.forEach( task=>{
		if( task.noKill ) return;
		task.held = true;
		task.restart = false;
	} );
	local.tasks.forEach( task=>{
		if( task.noKill ) return;
		if (task.running){
			// wait on the promise stop() already returns.  Pushing a second
			// timeoutTaskStop() here ran two tick loops per task through one
			// shared stopTimer slot: the first killed the task, the second only
			// ever logged "waiting for end", and the end callback then cancelled
			// the one armed tick - so this Promise.all never settled and the
			// shutdown hung with every task already reporting "Task ended:".
			waits.push( task.stop() );
		} } );

	return Promise.all( waits ).then( (waits)=>{
		// stopAll leaves the manager running, so this has to lift - the tasks
		// stay held until something explicitly starts them.
		stoppingAll = false;
		//console.log( "Reply with a close?", ws );
		if( ws ) ws.close( 1000, "Tasks Stopped" );
		return waits;
	}, (err)=>{
		stoppingAll = false;
		throw err;
	} );


}

function timeoutTaskStop( task ) {
	const started = Date.now();
	task.stopping = true;
	// the existing {op:"stopping"} below is a separate event with the whole task
	// on it; the status broadcast is what drives the state column.
	task.sendStatus();
	//console.log( "A stop started... and now we wait on", task.name );
	config.local.connections.forEach( (conn)=>
		{
			// a socket that has not logged in (main.mjs Connection.authed) is
			// told nothing, the same as the status broadcasts
			if( conn.authed === false ) return;
			if( conn.ws.readyState == 1 ) {
				try {
					conn.ws.send( JSOX.stringify( {op:"stopping", task } ) )
				} catch(err) {
					console.log ("Send to connection error:", err );
				}
			}
			else console.log( "Connection is still in list but closed:", conn );
		});

	return new Promise( ( resolve )=>{
		// The end event is what really settles this - see Task's end callback.
		// The tick below only escalates to a kill and enforces the hard cap.
		task.stopWaiters.push( resolve );
		tick();

		function settle( stopped ) {
			const waiting = task.stopWaiters.indexOf( resolve );
			if( waiting >= 0 ) task.stopWaiters.splice( waiting, 1 );
			if( task.stopTimer ) {
				clearTimeout( task.stopTimer );
				task.stopTimer = null;
			}
			resolve( stopped );
		}

		function tick() {
			task.stopTimer = null;
			if( !task.running ) {
				// never spawned (held on a dependency, or already down): there is no
				// end event coming to clear these, so the row sat on "Stopping".
				task.stopping = false;
				task.waiting = false;
				task.starting = false;
				task.sendStatus();
				return settle( true );
			}

			const del = Date.now() - started;
			if( del > TASK_STOP_KILL_MS && !task.killed ) {
				console.log( "Task is stubborn - forcing kill:", task.name );
				task.kill();
			}
			if( del > TASK_STOP_GIVEUP_MS ) {
				// it was killed and still has not gone; stop holding the
				// shutdown hostage to it.
				console.log( "Task will not end; stopped waiting for it:", task.name );
				return settle( false );
			}
			task.stopTimer = setTimeout( tick, 300 );
		}
	} );

}
