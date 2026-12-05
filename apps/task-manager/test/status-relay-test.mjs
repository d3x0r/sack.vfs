/**
 * A box reporting to a master, over the actual wire.
 *
 * The master keeps a copy of every reporting system's task list, and that copy
 * is what a page loaded later is handed.  So a status from below has to say
 * which system it is about, and the master has to fold the whole state in - not
 * just `running`.  When it did neither, a box that had just come back showed
 * the state it had at the moment it connected: a task stuck at Starting, none
 * of them running, and a Start button that reached a task already up.
 *
 * Two managers are launched - a master and a downstream reporting to it - with
 * probe tasks (no `bin`: nothing is spawned, "running" means the check is live)
 * so the test does not depend on anything being installed.
 */

import { spawn } from "node:child_process";
import { writeFileSync, mkdirSync, rmSync } from "node:fs";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";
import { sack } from "sack.vfs";
import { answerHeartbeat, isHeartbeat } from "../../http-ws/heartbeat.mjs";

const JSOX = sack.JSOX;
const WebSocket = sack.WebSocket.Client;
const app = dirname( dirname( fileURLToPath( import.meta.url ) ) );
const main = join( app, "src", "main.mjs" );
// Each manager is launched with the temp directory as its cwd - that is how it
// finds its config (see cfg.mjs).  So the loader cannot be named as
// "sack.vfs/import", which would be resolved from there; point at the file.
const loader = new URL( "../../../import.mjs", import.meta.url ).href;

let pass = 0, fail = 0;
const check = ( n, c, x ) => c ? ( pass++, console.log( "  ok   " + n ) )
                               : ( fail++, console.log( "  FAIL " + n, x === undefined ? "" : JSOX.stringify( x ) ) );

const MASTER = 18200, DOWN = 18201;
// Inside the package, not the system temp directory: a manager is launched with
// its own directory as cwd, and its config is imported from there - a .jsox
// outside this package cannot resolve "sack.vfs" to import.
const root = join( app, "test", "run-" + process.pid );
mkdirSync( root, { recursive: true } );

function manager( name, config ) {
	const dir = join( root, name );
	mkdirSync( dir );
	writeFileSync( join( dir, "config.run.jsox" ), JSOX.stringify( config ), "utf8" );
	const proc = spawn( process.execPath, [ "--import", loader, main ],
		{ cwd: dir, stdio: [ "ignore", "pipe", "pipe" ] } );
	const out = { text: "" };
	proc.stdout.on( "data", d=>{ out.text += d; } );
	proc.stderr.on( "data", d=>{ out.text += d; } );
	return { proc, out, dir };
}

const master = manager( "master", { port: MASTER, hostname: "test-master", tasks: [] } );
const down = manager( "down", { port: DOWN, hostname: "test-down"
	, useUpstream: true, upstreamServer: "localhost:" + MASTER
	// probes, and nothing starts by itself: the point is to watch one come up
	, tasks: [ { name: "probe-a", noAutoRun: true }, { name: "probe-b", noAutoRun: true } ] } );

const wait = ( ms )=>new Promise( res=>setTimeout( res, ms ) );

/** A client page: answers the heartbeat, and waits for the op it wants. */
function client() {
	return new Promise( ( res, rej )=>{
		const ws = new WebSocket( "ws://127.0.0.1:" + MASTER, "tasks" );
		const seen = [];
		const waiters = [];
		const beat = answerHeartbeat( { send: ( m )=>ws.send( m ), close: ()=>{} } );
		ws.onopen = ()=>res( {
			/** a message with this op that answers `pred`, past or future */
			when( op, pred = ()=>true, ms = 8000 ) {
				const had = seen.find( m=>m.op === op && pred( m ) );
				if( had ) return Promise.resolve( had );
				return new Promise( ( ok )=>{
					const timer = setTimeout( ()=>{
						waiters.splice( waiters.indexOf( want ), 1 );
						ok( { op: "(timeout)" } );
					}, ms );
					const want = ( m )=>{
						if( m.op !== op || !pred( m ) ) return false;
						clearTimeout( timer ); ok( m ); return true;
					};
					waiters.push( want );
				} );
			},
			/** the next message with this op, or one already seen */
			next( op, ms = 8000 ) {
				const had = seen.find( m=>m.op === op );
				if( had ) return Promise.resolve( had );
				return new Promise( ( ok )=>{
					const timer = setTimeout( ()=>{
						waiters.splice( waiters.indexOf( want ), 1 );
						ok( { op: "(timeout)" } );
					}, ms );
					const want = ( m )=>{
						if( m.op !== op ) return false;
						clearTimeout( timer ); ok( m ); return true;
					};
					waiters.push( want );
				} );
			},
			send( msg ) { ws.send( JSOX.stringify( msg ) ); },
			close() { try { ws.close(); } catch( err ) {} },
		} );
		ws.onerror = ( e )=>rej( e );
		ws.onmessage = ( buf )=>{
			const text = String( buf );
			if( isHeartbeat( text ) ) { beat.receive( text ); return; }
			let m; try { m = JSOX.parse( text ); } catch( err ) { return; }
			seen.push( m );
			for( let i = 0; i < waiters.length; i++ )
				if( waiters[i]( m ) ) { waiters.splice( i, 1 ); return; }
		};
	} );
}

function listening( who, ms ) {
	const until = Date.now() + ms;
	return new Promise( ( res, rej )=>{
		( function poll() {
			if( /Listening on|listening on|Task manager|server started/i.test( who.out.text ) ) return res();
			if( who.proc.exitCode !== null )
				return rej( new Error( "manager exited " + who.proc.exitCode + "\n" + who.out.text ) );
			if( Date.now() > until ) return res( "assumed" );  // it may simply not say so
			setTimeout( poll, 150 );
		} )();
	} );
}

try {
	await listening( master, 4000 );
	// the downstream has to come up and report; its connect is retried, so give
	// it room rather than racing the first attempt
	await wait( 4000 );

	console.log( "-- the master knows the box --" );
	const page = await client();
	const tasks = await page.next( "tasks" );
	check( "a page is sent the task list", tasks.op === "tasks", tasks );
	const systems = tasks.systems || [];
	const box = systems.find( s=>s.system === "test-down" );
	check( "with the box that reports to it", !!box, systems.map( s=>s.system ) );
	if( !box ) throw new Error( "no downstream system to test with:\n" + master.out.text + "\n" + down.out.text );
	check( "and both of its tasks", box.tasks && box.tasks.length === 2, box.tasks );
	const probe = box.tasks.find( t=>t.name === "probe-a" );
	check( "none of them running yet", box.tasks.every( t=>!t.running ), box.tasks );

	console.log( "-- a task on the box comes up --" );
	page.send( { op: "start", system: box.id, id: probe.id } );
	const status = await page.when( "status", m=>m.id === probe.id && m.running, 8000 );
	check( "the master relays a status for it", status.op === "status", status );
	check( "and it says which system it is from", status.system === box.id, status );

	console.log( "-- a page that loads now sees the same thing --" );
	await wait( 500 );
	const later = await client();
	const list = await later.next( "tasks" );
	const sameBox = ( list.systems || [] ).find( s=>s.system === "test-down" );
	const sameProbe = sameBox && sameBox.tasks.find( t=>t.name === "probe-a" );
	check( "the master's own copy of the box tracked it"
	     , !!( sameProbe && sameProbe.running ), sameProbe );
	check( "and the task that was not started is still down"
	     , !!sameBox && !sameBox.tasks.find( t=>t.name === "probe-b" ).running
	     , sameBox && sameBox.tasks );

	page.close(); later.close();
} catch( err ) {
	fail++;
	console.log( "  FAIL harness:", err.message );
} finally {
	master.proc.kill();
	down.proc.kill();
	// kill() returns before the process is gone, and Windows will not remove a
	// directory a live process has as its cwd - so give it a moment, and a few
	// tries, rather than leaving a run directory behind in the tree
	for( let tries = 0; tries < 20; tries++ ) {
		await wait( 100 );
		try { rmSync( root, { recursive: true, force: true } ); break; }
		catch( err ) { if( tries === 19 ) console.log( "  (left behind:", root, ")" ); }
	}
}

console.log( `\n${pass} passed, ${fail} failed` );
process.exit( fail ? 1 : 0 );
