/**
 * System.setTasks - replacing a reporting box's task list in place.
 *
 * The data grid on the page was handed the System object and the field name
 * "tasks", so it renders whatever array is there now; swapping in a new array
 * leaves it drawing the old one.  Hence: same array, refilled, and the grid
 * rebuilt rather than refreshed, because rows may have come or gone.
 */
import { System } from "../ui/system.mjs";

let pass = 0, fail = 0;
const check = ( n, c, x ) => c ? ( pass++, console.log( "  ok   " + n ) )
                               : ( fail++, console.log( "  FAIL " + n, x === undefined ? "" : JSON.stringify( x ) ) );

const a = { id: "a", name: "probe-a", running: false };
const b = { id: "b", name: "probe-b", running: false };
const system = new System( { address: "" }, "sys1", 9999, "test-box", [ a, b ] );
const rendered = system.tasks;
let rebuilt = 0, refreshed = 0;
system.dataGrid = { reinit(){ rebuilt++; }, fill(){}, refresh(){ refreshed++; } };

console.log( "-- the box reports again --" );
const a2 = { id: "a", name: "probe-a", running: true };
const c  = { id: "c", name: "probe-c", running: true };
system.setTasks( [ a2, c ] );
check( "the array the grid was given is the one that changed", system.tasks === rendered );
check( "it holds what the box just said", system.tasks.length === 2
	&& system.tasks[0] === a2 && system.tasks[1] === c, system.tasks );
check( "the grid is rebuilt, not just refreshed", rebuilt === 1 && refreshed === 0, { rebuilt, refreshed } );

console.log( "-- and the map behind it --" );
system.updateTask( "a", { running: false } );
check( "a task from the new list can be updated by id", a2.running === false, a2 );
system.deleteTask( "c" );
check( "and deleted by id", system.tasks.length === 1 && system.tasks[0] === a2, system.tasks );
check( "a task that is no longer there is not updated"
	, ( system.updateTask( "b", { running: true } ), b.running === false ), b );

console.log( "-- nothing to report --" );
system.setTasks( null );
check( "an empty report empties the list, it does not throw", system.tasks.length === 0 );

console.log( `\n${pass} passed, ${fail} failed` );
process.exit( fail ? 1 : 0 );
