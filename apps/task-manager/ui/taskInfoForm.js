import {Popup,popups} from "/node_modules/@d3x0r/popups2/popups.js"
import {PagedFrame} from "/node_modules/@d3x0r/popups2/controls/paged-frame.js"
import {TextInput} from "/node_modules/@d3x0r/popups2/controls/text-input.js"
import {Button} from "/node_modules/@d3x0r/popups2/controls/button.js"
import {DataGrid} from "/node_modules/@d3x0r/popups2/controls/data-grid.js"
import {Checkbox} from "/node_modules/@d3x0r/popups2/controls/checkbox.js"
import {ChoiceInput} from "/node_modules/@d3x0r/popups2/controls/choice-input.js"
import {createSimpleForm} from "/node_modules/@d3x0r/popups2/forms/simple-form.js"
import {JSOX} from "/node_modules/jsox/lib/jsox.mjs"
import {local} from "./local.js"
import {config as protocolConfig, protocol} from "./protocol.js"

export class TaskInfoEditor extends Popup {
	
	argVal = [];
	envKeys = [];
	page = 0;
	// `group` is the task list this editor was opened from - `local` for this
	// service manager, or a System for one of the upstreamed ones.  Without it
	// a create or an update always landed on the local system.
	constructor( taskId, task_, group ) {
		super( "Task Config Editor", document.body, { suffix:"-task-config", shadowFrame: true, enableClose: true });
		// so a dropped connection can close this - the task id it is editing does
		// not survive the reconnect.
		local.dialogs.add( this );
		this.on("captionClose", ()=>{
			//console.log( "This sort of close? turn into remove?" );
			this.on( "close", true );
			this.remove();
		})
		this.hide();
		// injects...
		const styles = [popups.utils.addStyleSheetSrc( this, "/css/styles.css" )
		  ,popups.utils.addStyleSheetSrc( this, "/css/task-config.css" )];
		Promise.all( styles ).then( ()=>{
			this.show();
			this.positionEditor();
		})
		const task = Object.assign( {}, task_ );
		// hidden/minimized/maximized are mutually exclusive on the launch side (they all end up
		// as a single wShowWindow value), so the form drives them from one selection.
		const showStates = [ { text:"Normal",    value:"normal" }
		                   , { text:"Minimized", value:"minimized" }
		                   , { text:"Maximized", value:"maximized" }
		                   , { text:"Hidden",    value:"hidden" }
		                   ];
		function getShowState( t ) {
			if( t.hidden ) return "hidden";
			if( t.minimized ) return "minimized";
			if( t.maximized ) return "maximized";
			return "normal";
		}
		function setShowState( t, state ) {
			// always write all three; task.update() only copies keys that are present, so a
			// missing key would leave the previous state set in the stored config.
			t.hidden    = state === "hidden";
			t.minimized = state === "minimized";
			t.maximized = state === "maximized";
		}
		const taskOpts = {
			moveToEnable : false,
			showState : getShowState( task ),
		}
		// { name, checked } per selectable task; filled in on the Dependencies
		// page below, read back by processForm().
		const depRows = [];
		const flexFrame = document.createElement( "div" );
		flexFrame.className = "task-config-flex-frame";
		const buttonFrame = document.createElement( "div" );
		buttonFrame.className = "task-config-buttons";
		const headerContainer = document.createElement( "div" );
		headerContainer.className = "task-config-header";
		const headerTitleContainer = document.createElement( "div" );
		headerTitleContainer.className = "task-config-header-title";
		const headerTitle = document.createElement( "div" );
		headerTitle.className = "task-config-header-title-text";
		headerTitle.textContent = task.name || "New Task";
		headerTitleContainer.appendChild( headerTitle );
		headerContainer.appendChild( headerTitleContainer );
		headerContainer.appendChild( buttonFrame);
		this.appendChild( headerContainer );

		// this.appendChild( buttonFrame );

		this.appendChild( flexFrame );

		this.pageFrame =new PagedFrame( flexFrame );
		const page1 = this.pageFrame.addPage( "General" );
		page1.tooltip = "General settings for the task";
		const page2 = this.pageFrame.addPage( "Options" );
		page2.tooltip = "Options to control how and where the task runs";
		const page3 = this.pageFrame.addPage( "Arguments" );
		page3.tooltip = "Arguments to pass to the task";
		const page4 = this.pageFrame.addPage( "Environment" );
		page4.tooltip = "Environment variables to set for the task";
		const page5 = this.pageFrame.addPage( "Dependencies" );
		page5.tooltip = "Other tasks this one needs started first";

		// driven off the list rather than a branch per page, so adding one does
		// not mean editing two parallel switches
		const pages = [ page1, page2, page3, page4, page5 ];
		this.pageFrame.on( "activate", (page)=>{
			const at = pages.indexOf( page );
			if( at >= 0 ) {
				this.page = at;
				updateNav();
			}
		})

		if( task_) {
			this.create = new Button( buttonFrame, "Save", ()=>{
				processForm(false);
						this.on( "close", true );
				this.remove();
			} )
			this.create.tooltip = "Update this current task with the new settings";
		}

		// The Name field on the form is the name now, so there is normally
		// nothing left to ask for - only fall back to the prompt when the name
		// would still collide with the task this editor opened on, or when a
		// new task hasn't been given one.  A new task has nothing to save "as",
		// so its button is just Save.
		const originalName = task_ ? task_.name : null;
		this.saveAs = new Button( buttonFrame, task_ ? "Save As" : "Save", ()=>{
			if( task.name && task.name !== originalName ) {
				processForm(true);
				this.on( "close", true );
				this.remove();
				return;
			}
			// getter, not a value: the Name field above may have been edited
			// since this editor opened.
			const form = createSimpleForm( "Save As", "Name", ()=>task.name, (name)=>{
				task.name = name;
				processForm(true);
				this.on( "close", true );
				form.remove();
				this.remove();
			} );
			form.show();
		} )
		this.saveAs.tooltip = task_ ? "Save these settings as a new task, under the name above"
		                            : "Create this task with these settings";

		// the task as text, both ways: copy it out to paste into another
		// manager, or paste one in from elsewhere.  Apply reopens this editor
		// on the pasted config rather than trying to refresh every bound
		// control in place.
		this.jsox = new Button( buttonFrame, "JSOX", ()=>{
			const form = new JsoxForm( collectTask(), (imported)=>{
				form.remove();
				this.on( "close", true );
				this.remove();
				new TaskInfoEditor( taskId, imported, group );
			} );
		} );
		this.jsox.tooltip = "Show this task's configuration as JSOX to copy, or paste one in to apply";

		if( !task ) {
			return;
		}
		this.group1 = document.createElement( "div" );
		this.group1.className = "task-config-group1"
		page1.appendChild( this.group1 );
		// the name is what the task list shows and what loadTask() matches on,
		// so editing it here and saving is a rename; without this field the only
		// way to change a name was Save As, which leaves the original behind.
		this.taskName = new TextInput( this.group1, task, "name", "Name" );
		this.taskName.tooltip = "Name of the task; changing this renames the task";
		this.taskName.on( "change", ()=>{
			headerTitle.textContent = task.name || "New Task";
		} );
		this.bin = new TextInput( this.group1, task, "bin", 'Program');
		this.altbin = new TextInput( this.group1, task, "altbin", 'Alternate Program');
		this.work = new TextInput( this.group1, task, "work", "Start In Path" );
		// the tooltips on these carry what the service manager would actually
		// use: the work directory made absolute, a relative program resolved
		// against it, and a bare program name looked up on PATH.  Refreshed a
		// moment after typing stops.
		const pathTips = { bin: "Program to run for this task.  Leave blank for a task that runs nothing: with a port under 'Ready when' it probes that port (a service this manager does not run), otherwise it is a placeholder others can depend on"
		                 , altbin: "Alternate Program to run for this task (if bin fails to run)"
		                 , work: "This is the directory this task starts in." };
		const describe = ( resolved )=>{
			if( !resolved ) return "";
			if( !resolved.path ) return "\nNot found on PATH";
			return "\n" + resolved.path + ( resolved.exists ? "" : "  (does not exist)" );
		};
		let pathTimer = null;
		const refreshPathTips = ()=>{
			if( pathTimer ) clearTimeout( pathTimer );
			pathTimer = setTimeout( async ()=>{
				pathTimer = null;
				const paths = await protocol.resolvePaths( group, { bin: task.bin, altbin: task.altbin, work: task.work
				                                                  , prePath: task.prePath, postPath: task.postPath } );
				if( !local.dialogs.has( this ) ) return; // closed while waiting
				this.bin.tooltip = pathTips.bin + describe( paths.bin );
				this.altbin.tooltip = pathTips.altbin + describe( paths.altbin );
				this.work.tooltip = pathTips.work + describe( paths.work );
			}, 300 );
		};
		this.bin.tooltip = pathTips.bin;
		this.altbin.tooltip = pathTips.altbin;
		this.work.tooltip = pathTips.work;
		this.bin.on( "change", refreshPathTips );
		this.altbin.on( "change", refreshPathTips );
		this.work.on( "change", refreshPathTips );
		refreshPathTips();
		this.programName = new TextInput( this.group1, task, "programName", "Program Name", false, false, false, "" );
		this.programName.tooltip = "Program name used for 'use signal'";

		this.groupContainer = document.createElement( "div" );
		this.groupContainer.className = "task-config-group-container";

		this.groupOpts = document.createElement( "div" );
		this.groupOpts.className = "task-config-group-opts"
		
		this.groupContainer.appendChild( this.groupOpts );
		page2.appendChild( this.groupContainer );
		let c;
		c = new Checkbox( this.groupOpts, task, "noAutoRun", "No Auto Run" );
		c.tooltip = "Do not automatically run this task when the service manager starts";
		c = new Checkbox( this.groupOpts, task, "restart", "Restart" );
		c.tooltip = "Automatically restart this task if it stops";
		c = new Checkbox( this.groupOpts, task, "noKill", "No Auto Kill" );
		c.tooltip = "Do not automatically kill this task when the service manager stops";
		c = new Checkbox( this.groupOpts, task, "useSignal", "Use Signal" );
		c.tooltip = "Use a signal to stop this task";
		c = new Checkbox( this.groupOpts, task, "newGroup", "New Group" );
		c.tooltip = "Run this task in a new process group";
		c = new Checkbox( this.groupOpts, task, "newConsole", "New Console" );
		c.tooltip = "Run this task in a new console";
		c = new Checkbox( this.groupOpts, task, "usePty", "Use PTY (WIN32)" );
		c.tooltip = "Run this task through a pseudo terminal instead of plain pipes";
		c = new Checkbox( this.groupOpts, task, "useBreak", "Use Break (WIN32)" );
		c.tooltip = "Use a break signal to stop this task";
		c = new Checkbox( this.groupOpts, task, "noInheritStdio", "Own Standard IO" );
		c.tooltip = "The task keeps its own stdin/stdout/stderr - required for 'New Console' to show anything, but its output will not appear in Show Log";
		c = new ChoiceInput( this.groupOpts, taskOpts, "showState", showStates, "Window State"
		                   , { change: ()=>setShowState( task, taskOpts.showState ) } );
		// ChoiceInput has no tooltip setter; match what the other controls render.
		{
			const tip = document.createElement( "span" );
			tip.className = "tooltip-text";
			tip.textContent = "How the task's window is shown when it starts (WIN32)";
			c.el.appendChild( tip );
			c.el.classList.add( "has-tooltip" );
		}
		c = new TextInput( this.groupOpts, task, "style", "Style", false, false, true, "" );
		c.tooltip = "Style of the window (WIN32)"
		
		const moveOpts = document.createElement( "div" );
		moveOpts.className = "task-config-move-opts"
		this.groupContainer.appendChild( moveOpts );
		taskOpts.moveToEnable = !!task.moveTo;
		const checkMove = new Checkbox( moveOpts, taskOpts, "moveToEnable", "Enable Move" );
		checkMove.tooltip = "Enable moving the window to a specific location";
		const moveSubOpts = document.createElement( "div" );

		if( taskOpts.moveToEnable ) moveSubOpts.style.display = "";
		else 	moveSubOpts.style.display = "none";

		if( !task.moveOpts ) checkMove.checked = false;
		else checkMove.checked = true;
		moveOpts.appendChild( moveSubOpts );
		checkMove.on( "change", (evt)=>{
				if( taskOpts.moveToEnable ) {
					moveSubOpts.style.display = "";
				}else 	moveSubOpts.style.display = "none";
			})		
		c = new TextInput( moveSubOpts, task.moveTo, "timeout", "Timeout", false, false, true );
		c.tooltip = "Timeout for moving the window (some windows are stubborn)";
		c = new TextInput( moveSubOpts, task.moveTo, "display", "Display", false, false, true );
		c.tooltip = "Display to move the window to; 0 to ignore (0 for primary display? disable to ignore?)";
		c = new TextInput( moveSubOpts, task.moveTo, "monitor", "Monitor", false, false, true );
		c.tooltip = "Monitor to move the window to; 0 to ignore";
		const moveOptsXY = document.createElement( "div" );
		moveOptsXY.className = "task-config-move-opts-xy"
		moveSubOpts.appendChild( moveOptsXY );
		c = new TextInput( moveOptsXY, task.moveTo, "x", "X", false, false, true );
		c.tooltip = "X position to move the window to";
		c = new TextInput( moveOptsXY, task.moveTo, "y", "Y", false, false, true );
		c.tooltip = "Y position to move the window to";
		const moveOptsWH = document.createElement( "div" );
		moveOptsWH.className = "task-config-move-opts-wh"
		moveSubOpts.appendChild( moveOptsWH );
		c = new TextInput( moveOptsWH, task.moveTo, "width", "Width", false, false, true );
		c.tooltip = "Width to move the window to";
		c = new TextInput( moveOptsWH, task.moveTo, "height", "Height", false, false, true );
		c.tooltip = "Height to move the window to";
		

		this.group2 = document.createElement( "div" );
		this.group2.className = "task-config-group2"
		page3.appendChild( this.group2 );
		if( task.args)
			this.argVal = task.args.map( (val,key)=>({arg:val}) )
		this.args = new DataGrid( this.group2, this, "argVal", { noSort: true,
			columns: [
				{field:"arg", name:"Arguments", className: "argument-field", type:{edit:true} },
				{name: "", className: "-arg-up", type :{ suffix:" blue", text:"▲", click:(gridRow)=>{
					const row = gridRow.rowData;
					this.args.moveRowUp( row );
				}}},
				{name: "", className: "-arg-down", type :{suffix:" blue", text: "▼", click:(gridRow)=>{
					const row = gridRow.rowData;
					this.args.moveRowDown( row );
				}}},
				{name: "", className: "-arg-delete", type :{ suffix:" red", text:"X", click:(gridRow)=>{
					const row = gridRow.rowData;
					const arg = this.argVal.findIndex( (arg)=>arg===row );
					if( arg >= 0 ) this.argVal.splice( arg, 1 );
					this.args.deleteRow( row );
				}}},
			],
			onNewRow() {
				// initialize an empty record for this row
				// this is added to the array by the caller of this function
				return {arg:"" };
			}
		} )
		this.args.tooltip = "Click on a field below to edit arguments";
		this.group3 = document.createElement( "div" );
		this.group3.className = "task-config-group3"
		page4.appendChild( this.group3 );
		if( task.env )
			this.envKeys = Object.entries( task.env ).map( ent=>({key:ent[0],val:ent[1]}) );

		this.env = new DataGrid( this.group3, this, "envKeys", { noSort: true,
			columns: [
				{field:"key", name:"Key", className: "env-key", type:{edit:true} },
				{field:"val", name:"Value", className: "env-value", type:{edit:true} },
				{name: "", className: "-env-delete", type :{suffix:" red",  text:"X", click:(gridRow)=>{
					const row = gridRow.rowData;
					const envKey = this.envKeys.findIndex( (key)=>key===row );
					if( envKey >= 0 ) this.envKeys.splice( envKey, 1 );
					this.env.deleteRow( row );
				}}},
			],
			onNewRow() {
				// initialize an empty record for this row
				// this is added to the array by the caller of this function
				return {key:"",val:"" };
			}
		} )
		
		this.env.tooltip = "Click on a field below to set the environment variables";

		// Dependencies are stored as task names - that is what the config and
		// findTask() both key on - so the checkboxes are built from the names of
		// the other tasks on the same system.
		// "Ready" is what dependants actually wait for.  With neither of these set
		// a task is ready the moment it launches - which is the old behaviour,
		// where dependants started right behind it rather than after it was up.
		this.readyGroup = document.createElement( "div" );
		this.readyGroup.className = "task-config-ready"
		page5.appendChild( this.readyGroup );
		const readyLabel = document.createElement( "div" );
		readyLabel.className = "task-config-group-label";
		readyLabel.textContent = "Ready when";
		this.readyGroup.appendChild( readyLabel );
		c = new TextInput( this.readyGroup, task, "readyPort", "Listening on port", false, false, false, "" );
		c.tooltip = "Wait until something accepts a connection on this port before starting anything that depends on this task; blank to skip the check";
		c = new TextInput( this.readyGroup, task, "readyHost", "Probe host", false, false, false, "" );
		c.tooltip = "Host to probe for that port (default localhost)";
		c = new TextInput( this.readyGroup, task, "readyGreeting", "Wait for greeting (ms)", false, false, false, "" );
		c.tooltip = "After connecting, also wait this long for the server to send something first (MySQL, SSH, SMTP do).  For a tunnel (ssh -L), whose local port accepts before the far end is reached.  Blank: a connect is enough";
		c = new TextInput( this.readyGroup, task, "readyDelay", "Or after (ms)", false, false, false, "" );
		c.tooltip = "With no port, wait this long after launching before this task counts as ready";
		c = new TextInput( this.readyGroup, task, "readyTimeout", "Give up after (ms)", false, false, false, "" );
		c.tooltip = "How long to keep probing before giving up and letting dependants start anyway (default 30000).  Not used by a task with no program: that keeps probing until stopped";
		c = new TextInput( this.readyGroup, task, "readyRecheck", "Re-check every (ms)", false, false, false, "" );
		c.tooltip = "Task with no program only: once the port answers, how often to check it is still there (default 5000)";
		c = new TextInput( this.readyGroup, task, "readyMisses", "Lost after misses", false, false, false, "" );
		c.tooltip = "Task with no program only: this many failed re-checks in a row and the task goes down, taking dependants with it, then keeps probing for the port to come back (default 3)";
		c = new Checkbox( this.readyGroup, task, "readyOnExit", "Ready when it exits" );
		c.tooltip = "A pre-run step (e.g. kill stray browser processes): not ready while it runs; a clean exit starts what depends on it, and every later start of a dependant runs this step again first.  A non-zero exit starts nothing.  Restart is ignored";

		this.group4 = document.createElement( "div" );
		this.group4.className = "task-config-group4"
		page5.appendChild( this.group4 );
		const dependsLabel = document.createElement( "div" );
		dependsLabel.className = "task-config-group-label";
		dependsLabel.textContent = "Depends on";
		this.group4.appendChild( dependsLabel );
		const siblings = ( group && local.systems.indexOf( group ) >= 0 )
		               ? ( group.tasks || [] )
		               : ( local.taskData || [] );
		const already = Array.isArray( task.dependsOn ) ? task.dependsOn
		              : task.dependsOn ? [ task.dependsOn ] : [];

		// Does `fromName` already reach the task being edited?  If so, depending
		// on it would close a loop, and start() walks dependencies with nothing
		// to break one.
		function reaches( fromName, targetName, seen ) {
			if( fromName === targetName ) return true;
			if( seen.has( fromName ) ) return false;
			seen.add( fromName );
			const row = siblings.find( test=>test.name === fromName );
			if( !row || !row.dependsOn ) return false;
			for( const next of row.dependsOn )
				if( reaches( next, targetName, seen ) ) return true;
			return false;
		}

		for( const sibling of siblings ) {
			if( !sibling.name ) continue;
			if( taskId && sibling.id === taskId ) continue; // never itself
			if( depRows.find( row=>row.name === sibling.name ) ) continue;
			// bound on "checked" rather than on the name: a name with a dot in it
			// would be read as a path by the control's value binding.
			const row = { name: sibling.name, checked: already.indexOf( sibling.name ) >= 0 };
			depRows.push( row );
			const dep = new Checkbox( this.group4, row, "checked", sibling.name, {left:true} );
			if( originalName && reaches( sibling.name, originalName, new Set() ) ) {
				row.checked = false;
				dep.control.checked = false;
				dep.disabled = true;
				dep.el.classList.add( "dependency-cycle" );
				dep.el.title = "\"" + sibling.name + "\" already depends on this task"
				             + " - depending on it back would be a loop";
			} else
				dep.tooltip = "Start \"" + sibling.name + "\" before this task";
		}
		if( !depRows.length ) {
			const empty = document.createElement( "div" );
			empty.className = "task-config-empty";
			empty.textContent = "There are no other tasks on this system to depend on.";
			this.group4.appendChild( empty );
		}

		const footer = document.createElement( "div" );
		footer.className = "task-config-footer";
		const prevButton = new Button( footer, "Prev", ()=>{
			--this.page;
			showPage();
		}, { suffix: "-prev" } )
		const nextButton = new Button( footer, "Next", ()=>{
			++this.page;
			showPage();
		}, { suffix: "-next" } )
		this.appendChild( footer );

		//this.center();
		const this_ = this;		
		// pull the grid-backed pages (args, env, dependencies) into `task` so it
		// is the whole configuration as the form currently has it
		function collectTask() {
			//Object.assign( task_, task );
			task.args = this_.argVal.map( arg=>arg.arg );
			setShowState( task, taskOpts.showState );
			task.env = {};
			for( let key of this_.envKeys ){
				task.env[key.key] = key.val;
			}
			// always sent, including as [] - Task.update() replaces the set, and
			// an omitted key would leave the old dependencies in place.
			task.dependsOn = depRows.filter( row=>row.checked ).map( row=>row.name );
			return task;
		}
		function processForm(create) {
			collectTask();
			if( create)
				protocol.createTask( group, task );
			else protocol.updateTask( group, taskId, task );
		}
		function updateNav() {
			prevButton.style.visibility = this_.page > 0 ? 'visible' : 'hidden';
			nextButton.style.visibility = this_.page < pages.length - 1 ? 'visible' : 'hidden';
		}
		function showPage() {
			this_.pageFrame.activate( pages[this_.page] );
			updateNav();
		}
		showPage();
	};

	remove() {
		local.dialogs.delete( this );
		super.remove();
	}

	positionEditor() {
		const frame = this.divShadow || this.divFrame;
		const rect = this.divFrame.getBoundingClientRect();
		const left = Math.max( 16, Math.round( ( window.innerWidth - rect.width ) / 2 ) );
		frame.style.left = left + "px";
		frame.style.top = "96px";
	}
}

// Keys the manager puts on a task at runtime (callbacks for moveTo/style);
// not configuration, and not something another manager should be handed.
function configOnly( task ) {
	const copy = JSOX.parse( JSOX.stringify( task ) );
	for( const key of [ "moveTo", "style" ] )
		if( copy[key] && "object" === typeof copy[key] ) delete copy[key].cb;
	return copy;
}

// A textarea with the task as JSOX.  Copy puts it on the clipboard; Apply
// parses whatever is in the box and hands it to `apply`.
class JsoxForm extends Popup {
	constructor( task, apply ) {
		super( "Task JSOX", document.body, { suffix:"-task-jsox", shadowFrame: true, enableClose: true } );
		local.dialogs.add( this );
		this.on( "captionClose", ()=>this.remove() );
		this.hide();
		const styles = [popups.utils.addStyleSheetSrc( this, "/css/styles.css" )
		  ,popups.utils.addStyleSheetSrc( this, "/css/task-config.css" )];

		const frame = document.createElement( "div" );
		frame.className = "task-jsox-frame";
		const text = document.createElement( "textarea" );
		text.className = "task-jsox-text";
		text.spellcheck = false;
		text.value = JSOX.stringify( configOnly( task ), null, "	" );
		frame.appendChild( text );
		const status = document.createElement( "div" );
		status.className = "task-jsox-status";
		frame.appendChild( status );
		const buttons = document.createElement( "div" );
		buttons.className = "task-config-buttons";
		frame.appendChild( buttons );
		this.appendChild( frame );

		const copy = new Button( buttons, "Copy", ()=>{
			// navigator.clipboard only exists on a secure origin (https or
			// localhost); a manager reached by plain http from another machine
			// has none, so go through the selection-based copy there, which
			// still works from a click.
			const done = ()=>{ status.textContent = "Copied to clipboard"; };
			const fallback = ()=>{
				text.focus(); text.select();
				let ok = false;
				try { ok = document.execCommand( "copy" ); } catch( err ) {}
				status.textContent = ok ? "Copied to clipboard"
				                        : ( window.isSecureContext
				                          ? "Could not copy automatically; the text is selected, press Ctrl+C"
				                          : "Clipboard access needs https (this page is http); the text is selected, press Ctrl+C" );
			};
			if( navigator.clipboard && navigator.clipboard.writeText )
				navigator.clipboard.writeText( text.value ).then( done, fallback );
			else fallback();
		} );
		copy.tooltip = "Copy this configuration to the clipboard";
		const applyButton = new Button( buttons, "Apply", ()=>{
			let imported;
			try {
				imported = JSOX.parse( text.value );
			} catch( err ) {
				status.textContent = "Not valid JSOX: " + err.message;
				return;
			}
			if( !imported || "object" !== typeof imported || Array.isArray( imported ) ) {
				status.textContent = "Expected a single task object";
				return;
			}
			apply( imported );
		} );
		applyButton.tooltip = "Load the configuration in the box into the editor (nothing is saved until you press Save)";
		const close = new Button( buttons, "Close", ()=>this.remove() );

		Promise.all( styles ).then( ()=>{
			this.show();
			this.center();
			text.focus();
			text.select();
		} );
	}
	remove() {
		local.dialogs.delete( this );
		super.remove();
	}
}
