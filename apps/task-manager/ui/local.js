export const local = {
	tasks : {},
	systemMap : {},
	ws : null,
	logs : {},
	taskData : null,
	display : null,
	statusDisplay : null,
	fillStatusDisplay : false,
	pendingShowTasks : [],
	pendingSystems : [], // systems that arrived before the Display existed
	statusTimer: 0,
	systems: [],
	refresh : null,
	taskInfo: {},
	activePage : null, // which page is currently active to default to main
	pageFrame : null, // page control for systems.
	firstPage : null, // the first status has a page itself...
	login : null,
	dialogs : new Set(), // per-task dialogs that are open right now
	reset() {
		// a dropped connection invalidates every task id these are editing, and
		// the reconnect rebuilds the lists behind them - so close them instead
		// of leaving them floating over state that no longer exists.
		for( const dialog of Array.from( local.dialogs ) ) dialog.remove();
		local.dialogs.clear();
		if( local.statusDisplay )
			local.statusDisplay.remove();
		const tasks = Object.keys( local.tasks );
		local.pageFrame.activate( local.firstPage	);
		for( let task of tasks ) {
			if( task in local.logs )
				local.logs[task].logFrame.remove();
			delete local.logs[task];
			delete local.tasks[task];
			// systemMap keyed these to systems that are about to be dropped;
			// left behind, a stale id still resolved to a page that was gone
			delete local.systemMap[task];
		}
		for( let system of local.systems )  {
			system.page.remove();
		}
		local.systems.length = 0;

	}
};