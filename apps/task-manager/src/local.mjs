
import {sack} from "#sack"

export const local = {
	tasks : [],
	taskMap : {},
	replyMap : {},
	connections: [],
	systems : [],
	upstreamWS : null,
	id : sack.Id(),
	logRelays : {},
	masterLog : [],
	masterLogBase : 0,
	addTask : null,
}
