"use strict";

// DateNS lives in the loader (sack.DateNS) so there is one definition of it; see
// sack-datens.cjs.
const sackDateNS = require( "./sack-datens.cjs" );
const { DateNS, toISO, toISONS } = sackDateNS;

module.exports = function(sack) {

sack.JSON6.stringify = JSON.stringify;
sack.JSON.stringify = JSON.stringify;

try {
	var disk = sack.Volume();
	require.extensions['.json6'] = function (module, filename) {
		var content = disk.read(filename).toString();
		module.exports = sack.JSON6.parse(content);
	};

	require.extensions['.jsox'] = function (module, filename) {
		var content = disk.read(filename).toString();
		module.exports = sack.JSOX.parse(content);
	};
} catch(err) {
	console.log( "JSOX Module could not register require support..." );
}

const _DEBUG_STRINGIFY_TIMING = false;
const _DEBUG_STRINGIFY = false;
const DEBUG_STRINGIFY_OUTPUT = _DEBUG_STRINGIFY|| false;
let toProtoTypesByName = new Map();
let toProtoTypes = new WeakMap();
let toProtoTypeRegistrations = []; // external registrations may need to be updated too....
let toObjectTypes = new Map();
let fromProtoTypes = new Map();
let commonClasses = [];
// The same classes, indexed for matchObject(), which scanned both lists with
// Array.prototype.find once per object serialized (twice, when nothing matched by
// prototype).  First write wins, as find() did.
let commonClassesByProto = new Map();
let commonClassesByTag = new Map();
// How deep the value writer is into the document.  The class definitions go in front of
// the one value the document is, and that was decided by `key===""`, which is just as
// true of a real empty string key: an object under one carried a second copy of every
// definition and the text would not parse back.  Kept out here rather than in
// stringify_() so that a re-entrant stringify() -- what a custom toJSOX does -- still
// finds it non-zero and leaves the shared state alone.
let depth = 0;

function indexCommonClass( cls ) {
	if( cls.proto && !commonClassesByProto.has( cls.proto ) ) commonClassesByProto.set( cls.proto, cls );
	if( !commonClassesByTag.has( cls.tag ) ) commonClassesByTag.set( cls.tag, cls );
}

sack.JSOX.fromProtoType = fromProtoTypes;

sack.JSOX.reset = initPrototypes;

function pushToProto(p,a) {
    if( !toProtoTypesByName.get( p.constructor.name ) )
	    toProtoTypesByName.set( p.constructor.name, a );
    else
        console.log( "duplicating...", p );
    toProtoTypes.set( p, a );
}

/**
 * Provide minimal escapes for a string to be encapsulated as a JSOX string in quotes.
 *
 * The caller supplies the quotes, and may append the result in segments, so this
 * cannot know which of the three quote characters will end up delimiting it; all
 * three are escaped regardless.  A parser accepts a foreign quote unescaped -- and
 * a raw newline in any quote style -- so this is conservative, not required.
 *
 * @param {string} string
 * @returns {string}
 */
function escape(string) {
	let n;
	let output = '';
	if( !string ) return string;
	//console.log( "escape:", string );
	for( n = 0; n < string.length; n++ ) {
		if( ( string[n] == '"' ) || ( string[n] == '\\' ) || ( string[n] == '`' )|| ( string[n] == '\'' )) {
			output += '\\';
		}
		output += string[n];
	}
	return output;
}

sack.JSOX.DateNS = DateNS;

initPrototypes();
function initPrototypes()
{
    	//console.log( "Doing setup of classes:", toProtoTypes.get( Object.getPrototypeOf( [] ) ) );
	// hook module native code to JS interface.


	toProtoTypesByName = new Map();
	toProtoTypes = new WeakMap();
	toProtoTypeRegistrations = []; // external registrations may need to be updated too....
	toObjectTypes = new Map();
	fromProtoTypes = new Map();
	commonClasses = [];
	commonClassesByProto = new Map();
	commonClassesByTag = new Map();

	sack.JSOX.setFromPrototypeMap( fromProtoTypes, DateNS );
	pushToProto( Object.prototype, { external:false, name:Object.prototype.constructor.name, cb:null } );

	function this_value() {_DEBUG_STRINGIFY&&console.log( "this:", this, "valueof:", this&&this.valueOf() ); return this&&this.valueOf(); }
	// function https://stackoverflow.com/a/17415677/4619267
	pushToProto( Date.prototype, { external:false,
		name : null, // this doesn't get a tag name, it returns a literal.
		cb() { return toISO( this ) }
	} );
	pushToProto( DateNS.prototype, { external:false,
		name : null, // this doesn't get a tag name, it returns a literal.
		cb() { return toISONS(this) }
	} );
	pushToProto( Boolean.prototype, { external:false, name:null, cb:this_value  } );
	pushToProto( Number.prototype, { external:false, name:null
	    , cb:function(){
			if( isNaN(this) )  return "NaN";
			return (isFinite(this))
				? String(this)
				: (this<0)?"-Infinity":"Infinity";
		}
	} );
	pushToProto( String.prototype, { external:false
	                                    , name : null
	                                    , cb:function(){ return '"' + escape(this_value.apply(this)) + '"' } } );
	if( typeof BigInt === "function" )
		pushToProto( BigInt.prototype
		                , { external:false, name:null, cb:function() { console.log( "BIGINT TOSTR"); return this + 'n' } } );
	const useQuote = '"';
	function getIdentifier(s) {
		if( ( "string" === typeof s ) && s === '' ) return useQuote+useQuote;
		if( ( "number" === typeof s ) && !isNaN( s ) ) {
			return ["'",s.toString(),"'"].join('');
		}
		// should check also for if any non ident in string...
		if( s.includes( "\u{FEFF}" ) ) return (useQuote + escape(s) +useQuote);
		return ( ( s in keywords /* [ "true","false","null","NaN","Infinity","undefined"].find( keyword=>keyword===s )*/
			|| /([0-9-])/.test(s[0])
			|| /[\n\r\t #\[\]{}()<>\~!+*/.:,\-"'`]/.test( s ) )?(useQuote + escape(s) +useQuote):s )
	}

	pushToProto( ArrayBuffer.prototype, { external:true, name:"ab"
		, cb:function() { return "["+getIdentifier(base64ArrayBuffer(this))+"]" }
	} );

	pushToProto( Uint8Array.prototype, { external:true, name:"u8"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Uint8ClampedArray.prototype, { external:true, name:"cu8"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Int8Array.prototype, { external:true, name:"s8"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Uint16Array.prototype, { external:true, name:"u16"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Int16Array.prototype, { external:true, name:"s16"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Uint32Array.prototype, { external:true, name:"u32"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Int32Array.prototype, { external:true, name:"s32"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	if( typeof Uint64Array !== "undefined" )
		pushToProto( Uint64Array.prototype, { external:true, name:"u64"
			, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
		} );
	if( typeof Int64Array !== "undefined" )
		pushToProto( Int64Array.prototype, { external:true, name:"s64"
			, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
		} );
	pushToProto( Float32Array.prototype, { external:true, name:"f32"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );
	pushToProto( Float64Array.prototype, { external:true, name:"f64"
		, cb:function() { return "["+getIdentifier(base64ArrayView(this))+"]" }
	} );

	pushToProto( Symbol.prototype, { external:true, name:"sym"
		, cb:function() { return '"'+this.description+'"' }
	} );

	pushToProto( RegExp.prototype, { external:true, name:"regex"
	    , cb:function(o,stringifier){
			// No flags: emit the bare source (the pre-1.2.129 encoding, readable by
			// older parsers).  With flags: /source/flags.  Unambiguous because
			// RegExp.prototype.source always escapes '/', so a bare source can never
			// begin with '/'.
			if( !this.flags )
				return "'"+escape(this.source)+"'";
			return "'/"+escape(this.source)+'/'+escape(this.flags)+"'";
		}
	} );
	fromProtoTypes.set( "regex", { protoCon:RegExp, cb:function (field,val){
		const match = /^\/((?:\\.|[^\\/])*)\/([a-z]*)$/i.exec(val);
		return match?new RegExp( match[1], match[2] ):new RegExp( val );
	} } );


	pushToProto( Map.prototype, mapToJSOX = { external:true, name:"map"
		, cb:null
	} );
	fromProtoTypes.set("map", {
		protoCon: Map.prototype.constructor, cb:function(field, val) {
			// The end of the entries is signalled by no field at all, which is not the same
			// as a field that is empty: `map{"":2}` took the empty key for the final call, so
			// the entry was dropped and `map{a:1,"":2}` came back holding only `a`.  A plain
			// object has never had trouble with `{"":2}`.
			if( field === undefined ) return this;
			this.set( field,val );
	} } );
	
	pushToProto( Array.prototype, arrayToJSOX = { external:false, name:Array.prototype.constructor.name
		, cb: null
	} );
}

sack.JSOX.defineClass = function( name, obj ) {
	var cls;
	var denormKeys = Object.keys(obj);
	for( var i = 1; i < denormKeys.length; i++ ) {
		var a, b;
		if( ( a = denormKeys[i-1] ) > ( b = denormKeys[i] ) ) {
			denormKeys[i-1] = b;
			denormKeys[i] = a;
			if( i ) i-=2; // go back 2, this might need to go further pack.
			else i--; // only 1 to check.
		}
	}
	//console.log( "normalized:", denormKeys );
	commonClasses.push( cls = { name : name
		   , tag:denormKeys.toString()
		   , proto : Object.getPrototypeOf(obj)
		   , fields : Object.keys(obj) } );
	for(var n = 1; n < cls.fields.length; n++) {
		if( cls.fields[n] < cls.fields[n-1] ) {
			let tmp = cls.fields[n-1];
			cls.fields[n-1] = cls.fields[n];
			cls.fields[n] = tmp;
			if( n > 1 )
				n-=2;
		}
	}
	if( cls.proto === Object.getPrototypeOf( {} ) ) cls.proto = null;
	indexCommonClass( cls );
}

sack.JSOX.registerToJSOX = function( name, prototype, f ) {
	_DEBUG_STRINGIFY &&
	        console.log( "Register prototype:", prototype, prototype.prototype );
	if( !prototype.prototype || prototype.prototype !== Object.prototype ) {
		if( toProtoTypes.get(prototype.prototype) ) {
                    console.trace( "Duplicated definition of toJSOX for", name );
                    //throw new Error( "Existing toJSOX has been registered for prototype" );
                }else {
		_DEBUG_STRINGIFY && console.log( "PUSH PROTOTYPE" );
		pushToProto( prototype.prototype, { external:true, name:(name===undefined)?f.prototype.constructor.name:name, cb:f } );
                }
	} else {
		var key = Object.keys( prototype ).toString();
		if( toObjectTypes.get(key) ) throw new Error( "Existing toJSOX has been registered for object type" );
		_DEBUG_STRINGIFY && console.log( "TEST SET OBJECT TYPE:", key );
		toObjectTypes.set( key, { external:true, name:name, cb:f } );
	}
}

sack.JSOX.updateContext = function() {
    if( toProtoTypes.get( Map.prototype ) ) return;
    console.log( "Do init protoypes for new context objects..." );
    initPrototypes();
}
sack.JSOX.toJSOX = sack.JSOX.registerToJSOX;
sack.JSOX.registerFromJSOX = function (prototypeName, o, f) {
	throw new Error("registerFromJSOX  was deprecated, please update to use 'fromJSOX'");
}

sack.JSOX.fromJSOX = function( prototypeName, o, f ) {
	//console.log( "Registration:", prototypeName, o );
	if( fromProtoTypes.get(prototypeName) ) throw new Error( "Existing fromJSOX has been registered for prototype" );
	if( o && !("constructor" in o )) {
		throw new Error( "Please pass a proper prototype...." );
	}
	var z;
	fromProtoTypes.set(prototypeName, z = { protoCon: o && o.prototype.constructor, cb: f });
        //console.log( "registered", z );
}
sack.JSOX.registerToFrom = function( prototypeName, prototype, to, from ) {
	//console.log( "INPUT:", prototype );
	sack.JSOX.registerToJSOX( prototypeName, prototype, to );
	sack.JSOX.fromJSOX( prototypeName, prototype, from );
}
sack.JSOX.addType = function( prototypeName, prototype, to, from ) {
	sack.JSOX.toJSOX( prototypeName, prototype, to );
	sack.JSOX.fromJSOX( prototypeName, prototype, from );
}

var JSOXBegin = sack.JSOX.begin;

sack.JSOX.begin = function(cb, reviver) {
	var parser = JSOXBegin( cb, reviver );
	var localFromProtoTypes = new Map();;
	var localPromiseFromProtoTypes = new Map();;
	parser.localFromProtoTypes = localFromProtoTypes;
	parser.setFromPrototypeMap( localFromProtoTypes );
	parser.setPromiseFromPrototypeMap( localPromiseFromProtoTypes );
	parser.registerFromJSOX = function (prototypeName, o, f) {
		throw new Error("registerFromJSOX  was deprecated, please update to use 'fromJSOX'");
	}
	parser.fromJSOX = function( prototypeName, o, f ) {
                const existed = !! localFromProtoTypes.get(prototypeName);

		if(o && !("constructor" in o))
			throw new Error("Please pass a prototype like object...");
		localFromProtoTypes.set( prototypeName, { protoCon:o && o.prototype.constructor, cb:f } );
                return existed;
	}
	parser.registerPromiseFromJSOX = function( prototypeName, o, f ) {
		throw new Error( "Deprecated 'registerPromiseFromJSOX', pluse use fromJSOX has been registered for prototype" );
	}
	return parser;
}

var arrayToJSOX;
var mapToJSOX;

const keywords = {	["true"]:true,["false"]:false,["null"]:null,["NaN"]:NaN,["Infinity"]:Infinity,["undefined"]:undefined }
var id = 1;
sack.JSOX.stringifierActive = null;
let timeIn = 0;
let timeOut = 0;
let lastTick = Date.now();
let lastLog = Date.now();

sack.JSOX.stringifier = function() {
	var classes = [];
	// and the same two indexes over them, for matchObject() below
	var classesByProto = new Map();
	var classesByTag = new Map();
	var useQuote = '"';
	var sortFields = true; // see the `sort` accessor below

	var fieldMap = new WeakMap();
	var path = [];
	var encoding = [];
	var objectToJSOX = null;
	var localToProtoTypes = new WeakMap();
	localToProtoTypes.id = id++;
	var localToObjectTypes = new Map();
	const stringifying = []; // things that have been stringified through external toJSOX; allows second pass to skip this toJSOX pass and encode 'normally'
	var ignoreNonEnumerable = false;

	return {
		defineClass(name,obj) {
			var cls;
			var denormKeys = Object.keys(obj);
			for( var i = 1; i < denormKeys.length; i++ ) {
				var a, b;
				if( ( a = denormKeys[i-1] ) > ( b = denormKeys[i] ) ) {
					denormKeys[i-1] = b;
					denormKeys[i] = a;
					if( i ) i-=2; // go back 2, this might need to go further pack.
					else i--; // only 1 to check.
				}
			}
			classes.push( cls = { name : name
				   , tag:denormKeys.toString()
				   , proto : Object.getPrototypeOf(obj)
				   , fields : Object.keys(obj) } );
			for(var n = 1; n < cls.fields.length; n++) {
				if( cls.fields[n] < cls.fields[n-1] ) {
					let tmp = cls.fields[n-1];
					cls.fields[n-1] = cls.fields[n];
					cls.fields[n] = tmp;
					if( n > 1 )
						n-=2;
				}
			}
			if( cls.proto === Object.getPrototypeOf( {} ) ) cls.proto = null;
			if( cls.proto && !classesByProto.has( cls.proto ) ) classesByProto.set( cls.proto, cls );
			if( !classesByTag.has( cls.tag ) ) classesByTag.set( cls.tag, cls );
		},
		setDefaultObjectToJSOX( cb ) { objectToJSOX = cb },
		isEncoding(o) {
			//console.log( "is object encoding?", encoding.length, o, encoding );
			return !!encoding.find( (eo,i)=>eo===o && i < (encoding.length-1) )
		},
		encodeObject(o) {
			if( objectToJSOX ) 
				return objectToJSOX.apply(o, [this]);
			return o;
		},
		stringify(o,r,s,as) { return stringify(this, o,r,s,as) },
		// Emit an object's fields in insertion order instead of sorted.  The standard
		// does not require canonical ordering -- only this implementation sorts.
		// Class matching still normalizes key order regardless; see defineClass().
		get sort() { return sortFields; },
		set sort(v) { sortFields = !!v; },
		get quote() { return useQuote; },
		set quote(q) { useQuote = q; },
		setQuote(q) {
			console.log( "JSOX: setQuote() is deprecated, use `stringifier.quote = ...` instead." );
			useQuote = q;
		},
		toJSOX( name,proto,f) { return this.registerToJSOX( name,proto,f) },
		registerToJSOX( name, ptype, f ) {
			if( ptype.prototype && ptype.prototype !== Object.prototype ) {
				if( localToProtoTypes.get(ptype) ) throw new Error( "Existing toJSOX has been registered for prototype" );
				_DEBUG_STRINGIFY && console.log( "Adding prototype to  local objects:", name, ptype.prototype, localToProtoTypes );
				const newThing = { external:true, name:(name===undefined)?f.prototype.constructor.name:name, cb:f };
				localToProtoTypes.set( ptype.prototype, newThing );
			} else {
				_DEBUG_STRINGIFY && console.log( "This is set by key?!" );
				var key = Object.keys( ptype ).toString();
				if( localToObjectTypes.get(key) ) throw new Error( "Existing toJSOX has been registered for object type" );
				localToObjectTypes.set( key, { external:true, name:name, cb:f } );
			}
		},
		getReference: getReference,
		get ignoreNonEnumerable() { return ignoreNonEnumerable; },
		set ignoreNonEnumerable(val) { ignoreNonEnumerable = val; },
	}

	function getReference( here ) {
		if( here === null ) return undefined;
		var field = fieldMap.get( here );
		_DEBUG_STRINGIFY && console.trace( "get reference path:", here, sack.JSON.stringify(path), field );
		if( !field ) {
			fieldMap.set( here, sack.JSON.stringify(path) );
			return undefined;
		}
		return 'ref'+field;
	}

	function getIdentifier(s) {
		if( ( "string" === typeof s ) && s === '' ) return useQuote+useQuote;
		if( ( "number" === typeof s ) && !isNaN( s ) ) {
			return ["'",s.toString(),"'"].join('');
		}
		// should check also for if any non ident in string...
		if( s.includes( "\u{FEFF}" ) ) return (useQuote + escape(s) +useQuote);
		return ( ( s in keywords /* [ "true","false","null","NaN","Infinity","undefined"].find( keyword=>keyword===s )*/
			|| /([0-9-])/.test(s[0])
			|| /[\n\r\t #\[\]{}()<>\~!+*/.:,\-"'`]/.test( s ) )?(useQuote + escape(s) +useQuote):s )
	}


	function matchObject(o,useK) {
		var k;
		var cls;
		var prt = Object.getPrototypeOf(o);
		if( prt ) {
			cls = classesByProto.get( prt ) || commonClassesByProto.get( prt );
			if( cls ) return cls;
		}

		if( classes.length || commonClasses.length ) {
			if( useK )  {
				useK = useK.map( v=>{ if( typeof v === "string" ) return v; else return undefined; } );
				k = useK.toString();
			} else {
				var denormKeys = Object.keys(o);
				for( var i = 1; i < denormKeys.length; i++ ) {
					var a, b;
					if( ( a = denormKeys[i-1] ) > ( b = denormKeys[i] ) ) {
						denormKeys[i-1] = b;
						denormKeys[i] = a;
						if( i ) i-=2; // go back 2, this might need to go further pack.
						else i--; // only 1 to check.
					}
				}
				k = denormKeys.toString();
			}
			cls = classesByTag.get( k );
			if( !cls ) cls = commonClassesByTag.get( k );
		}
		return cls;
	}


	function stringify( stringifier, object, replacer, space, asField ) {
		if( object === undefined ) return "undefined";
		if( object === null ) return "null";

		// stringify( value, { replacer, pretty, sort, quote } ) -- an options object in
		// the replacer slot.  A replacer is only ever a function or an array, so there is
		// nothing to disambiguate.  Saves the `stringify( o, null, '\t' )` dance.
		var restoreSort;
		var restoreQuote;
		if( replacer && "object" === typeof replacer && !Array.isArray( replacer ) ) {
			const opts = replacer;
			replacer = opts.replacer;
			if( space === undefined )
				space = ( opts.pretty !== undefined ) ? opts.pretty : opts.space;
			if( opts.sort !== undefined ) {
				restoreSort = sortFields;
				sortFields = !!opts.sort;
			}
			// the quote to prefer where one is needed; `'` or a backtick emit valid JSOX
			// that is no longer valid JSON.  Only picks the delimiter -- escape() still
			// escapes all three quotes, since it cannot know which one wraps its result.
			if( opts.quote !== undefined ) {
				restoreQuote = useQuote;
				useQuote = opts.quote;
			}
		}
		try {
			return stringify_( stringifier, object, replacer, space, asField );
		} finally {
			if( restoreSort !== undefined ) sortFields = restoreSort;
			if( restoreQuote !== undefined ) useQuote = restoreQuote;
		}
	}

	function stringify_( stringifier, object, replacer, space, asField ) {
		var gap;
		var indent;
		var rep;
		if( _DEBUG_STRINGIFY_TIMING ) {
			let now = Date.now();
			timeOut += now - lastTick;
			lastTick = now;
		}
	
		var i;
		const spaceType = typeof space;
		const repType = typeof replacer;
		gap = "";
		indent = "";
		const stringifier_ = sack.JSOX.stringifierActive;
		sack.JSOX.stringifierActive = stringifier;

		const pathBase = path.length;
		if( !asField ) {
			asField = "";
		}else {
			path.push( asField );
			encoding[pathBase] = object;
		}

		if( "object" === typeof object && stringifier_ ) {
			var ref = stringifier_.getReference( object );
                        //console.log("This added object as ref", ref, object );
			if( ref ) {
				if( !(path.length = encoding.length = pathBase ) ) fieldMap = new WeakMap();
				return ref;
			}else { //if( asField )
				fieldMap.delete(object)
				//console.log( "Deleting object reference from fieldMap" );
			}
		}

		// If the space parameter is a number, make an indent string containing that
		// many spaces.
		if (spaceType === "number") {
			for (i = 0; i < space; i += 1) {
				indent += " ";
			}

		// If the space parameter is a string, it will be used as the indent string.
		} else if (spaceType === "string") {
			indent = space;
		}

		// If there is a replacer, it must be a function or an array.
		// Otherwise, throw an error.
		rep = replacer;
		if( replacer && repType !== "function"
		    && ( repType !== "object"
		       || typeof replacer.length !== "number"
		   )) {
			throw new Error("JSOX.stringify");
		}
		
		const r  = str( asField, {[asField]:object} );

		sack.JSOX.stringifierActive = stringifier_;
		// depth is back to zero by the time the outermost str() returns, so a nested
		// stringify() -- one a custom toJSOX made -- no longer throws away the classes the
		// walk around it is still writing against.
		if( !depth ) {
			commonClasses.length = 0;
			commonClassesByProto = new Map();
			commonClassesByTag = new Map();
		}
		if( !(path.length = encoding.length = pathBase ) ){
			fieldMap = new WeakMap();
		}else{
			//console.log( "Stringifier is still in a stack?", path);
		}
		DEBUG_STRINGIFY_OUTPUT && console.log( "Stringify Result:", object, "=",r );
		if(_DEBUG_STRINGIFY_TIMING) {
			let now = Date.now();
			timeIn += now - lastTick;
			lastTick = now;
			if( now - lastLog > 250 ) {
				console.log( "stringify profile:", timeIn, timeOut );
				lastLog = now;
			}
		}
		return r;


		function str(key, holder) {
			var mind = gap;
			const doArrayToJSOX_ = arrayToJSOX.cb;
			const mapToObject_ = mapToJSOX.cb;		 
			arrayToJSOX.cb = doArrayToJSOX;
			mapToJSOX.cb = mapToObject;
			// see the note on `depth` above: this is what tells the document's own value
			// apart from a value under a real empty string key.  The restores below had no
			// protection against a throw from str_(), and now neither does the count, so
			// both are in a finally.
			depth++;
			let v;
			try {
				v = str_(key,holder);
			} finally {
				depth--;
				arrayToJSOX.cb = doArrayToJSOX_;
				mapToJSOX.cb = mapToObject_;
			}
			return v;

			function doArrayToJSOX() {
				var v;
				var partial = [];
				const thisNodeNameIndex = path.length;
				{
					// The value is an array. Stringify every element. Use null as a placeholder
					// for non-JSOX values.
					gap += indent;
					for (let i = 0; i < this.length; i += 1) {
						path[thisNodeNameIndex] = i;
						partial[i] = str(i, this) || "null";
					}
					path.length = thisNodeNameIndex;
					//console.log( "remove encoding item", thisNodeNameIndex, encoding.length);
					encoding.length = thisNodeNameIndex;
					// Join all of the elements together, separated with commas, and wrap them in
					// brackets.
					v = ( partial.length === 0
						? "[]"
						: gap
							? [
								"[\n"
								, gap
								, partial.join(",\n" + gap)
								, "\n"
								, mind
								, "]"
							].join("")
							: "[" + partial.join(",") + "]" );
					gap = mind;
					return v;
				}
			}

			function mapToObject(){
				var tmp = {tmp:null};
				var keyHolder = {key:null};
				var out = '{'
				var first = true;
				//console.log( "CONVERT:", map);
				for (var [key, value] of this) {
					if( key === undefined ) {
						console.log( "Found a key 'undefined' in this?", this );
						continue;
					}
					//if( "function" === typeof value ) continue;
					//console.log( "er...", key, value )
					// A Map takes any value as a key, and getIdentifier() wants a field name.
					// A boolean, a bigint or NaN has a text form that reads back as itself, so
					// it is written as that text.  An object or an array has none, and used to
					// reach getIdentifier() anyway: an object key died there with
					// "s.includes is not a function", and an array key was spelled out as its
					// elements, which made `[1,2]` and `[12]` the same key "12" and silently
					// lost one of the two entries.  Those are written as the value itself --
					// `map{{id:1}:x}` -- which the parser reads back as the key.
					var keyText = null;
					if( typeof key === 'boolean' || typeof key === 'bigint'
					  || ( typeof key === 'number' && isNaN( key ) ) )
						key = String( key );
					else if( key !== null && typeof key === 'object' ) {
						keyHolder.key = key;
						keyText = str( "key", keyHolder );
					}
					else if( typeof key !== 'string' && typeof key !== 'number' )
						throw new TypeError( "JSOX.stringify: a Map key must be a string, number,"
							+ " boolean, bigint, object or array; a "
							+ ( key === null ? "null" : typeof key )
							+ " key has nothing to write that reads back as itself" );
					tmp.tmp = value;
					const thisNodeNameIndex = path.length;
					path[thisNodeNameIndex] = key;
					out += (first?"":",") + ( keyText === null ? getIdentifier(key) : keyText )
						+':' + str("tmp", tmp);
					path.length = thisNodeNameIndex;
					first = false;
				}
				out += '}';
				return out;
			}



			// from https://github.com/douglascrockford/JSON-js/blob/master/json2.js#L181
			// (highly modified since then)
			function str_(key, holder) {
				//console.trace( "-------------------------------------- STR -----------------------", key, holder );
				//console.log( "Encode object:", holder[key], "field:", key );

				// Produce a string from holder[key].
				var i;          // The loop counter.
				var k;          // The member key.
				var v;          // The member value.
				var length;
				var partialClass;
				var partial;
				const thisNodeNameIndex = path.length;
				var value = holder[key];
				let isObject = (typeof value === "object");
				if( "string" === typeof value ) value = getIdentifier( value );
				_DEBUG_STRINGIFY &&
					console.log( "Prototype lists:", localToProtoTypes.length, value && localToProtoTypes.get( Object.getPrototypeOf( value ) )
						, value && Object.getPrototypeOf( value ), value && value.constructor.name
						);

				if( isObject && ( value !== null ) ) {
					if( objectToJSOX ){
						_DEBUG_STRINGIFY &&
							console.log( "doing generic object conversion phase..." );
						if( !stringifying.find( val=>val===value ) ) {
							stringifying.push( value );
							encoding[thisNodeNameIndex] = value;
							value = objectToJSOX.apply(value, [stringifier]);
							_DEBUG_STRINGIFY &&
									console.log( "Value should still be value:", value );
							/*
							if( value !== encoding[thisNodeNameIndex] )
								console.log( "Converted by object lookup -it's now a different type"
									, Object.getPrototypeOf(encoding[thisNodeNameIndex])
									, Object.getPrototypeOf(value )
									, protoConverter, objectConverter );
							*/
							stringifying.pop();
							encoding.length = thisNodeNameIndex;
							isObject = (typeof value === "object");
						}
					}				
				}
				var protoConverter = (value !== undefined && value !== null)
					&& ( localToProtoTypes.get( Object.getPrototypeOf( value ) )
					|| toProtoTypes.get( Object.getPrototypeOf( value ) )
									|| ( Object.getPrototypeOf(value) && toProtoTypesByName.get( Object.getPrototypeOf( value ).constructor.name ))
					|| null )
				var objectConverter = !protoConverter && (value !== undefined && value !== null)
					&& ( localToObjectTypes.get( Object.keys( value ).toString() )
					|| toObjectTypes.get( Object.keys( value ).toString() )
					|| null )

				// If we were called with a replacer function, then call the replacer to
				// obtain a replacement value.

				if (typeof rep === "function") {
					value = rep.call(holder, key, value);
				}

				var toJSOX = ( protoConverter && protoConverter.cb )
							|| ( objectConverter && objectConverter.cb )
							//|| ( isObject && objectToJSOX )
							;
				// If the value has a toJSOX method, call it to obtain a replacement value.
				_DEBUG_STRINGIFY && console.log( "type:", typeof value, protoConverter, !!toJSOX, path, isObject );

				if( value !== undefined
					&& value !== null
					&& typeof value === "object"
					&& typeof toJSOX === "function"
				) {
					// is encoding?
					if( !stringifying.find( val=>val===value ) ) {
						if( typeof value === "object" ) {
							v = getReference( value );
							if( v )	return v;
						}

						stringifying.push( value );
						encoding[thisNodeNameIndex] = value;
						value = toJSOX.call(value, stringifier);
						stringifying.pop();
						if( protoConverter && protoConverter.name ) {
							// stringify may return a unquoted string
							// which needs an extra space betwen its tag and value.
							if( "string" === typeof value 
								&& value[0] !== '"'
								&& value[0] !== '\'' 
								&& value[0] !== '`' 
								&& value[0] !== '[' 
								&& value[0] !== '{' 
								){
								value = ' ' + value;
							}
						}
						//console.log( "Value converted:", value );
						encoding.length = thisNodeNameIndex;
					} else {
						v = getReference( value );
					}
				} else
					if( typeof value === "object" ) {
						v = getReference( value );
					}

				_DEBUG_STRINGIFY && console.log( "Protoconverter leftover: ", protoConverter );

				// What happens next depends on the value's type.
				switch (typeof value) {
				case "bigint":
					return value + 'n';
				case "string":
					{
						let c = '';
						//console.log( "outputting string result:", value, c );
						if( key==="" && depth===1 ) {
							c = classes.map( cls=> cls.name+"{"+cls.fields.join(",")+"}" ).join(gap?"\n":"")+(gap?"\n":"")
								|| commonClasses.map( cls=> cls.name+"{"+cls.fields.join(",")+"}" ).join(gap?"\n":"")+(gap?"\n":"");
						}
						if( protoConverter && protoConverter.external ){
							//  && protoConverter.proto === Object.getPrototypeOf(value) && protoConverter.name
							return c + protoConverter.name + value;
						}
						if( objectConverter && objectConverter.external ) 
							return c + objectConverter.name + value;
						return c + value;//useQuote+JSOX.escape( value )+useQuote;
					}
				case "number":
				case "boolean":
				//case "null":
					// If the value is a number, boolean or null, convert it to a string. Note:
					// typeof null does not produce "null". The case is included here in
					// the remote chance that this gets fixed someday.
					return String(value);

					// If the type is "object", we might be dealing with an object or an array or
					// null.

				case "object":

					_DEBUG_STRINGIFY && console.log( "ENTERING OBJECT EMISSION WITH:", v, value );
					if( v ) return v;

					// Due to a specification blunder in ECMAScript, typeof null is "object",
					// so watch out for that case.
					if (!value) {
						return "null";
					}

					// Make an array to hold the partial results of stringifying this object value.

					gap += indent;
					partialClass = null;
					partial = [];

					// If the replacer is an array, use it to select the members to be stringified.
					if (rep && typeof rep === "object") {
						length = rep.length;
						_DEBUG_STRINGIFY && console.log( "Working through replacer" );
						partialClass = matchObject( value, rep );
						for (i = 0; i < length; i += 1) {
							if (typeof rep[i] === "string") {
								k = rep[i];
								path[thisNodeNameIndex] = k;
								//console.log( "set encoding item", thisNodeNameIndex, encoding.length);
								encoding[thisNodeNameIndex] = value;
								v = str(k, value);
								if (v) {
									if( partialClass ) {
										partial.push(v);
								} else
										partial.push(getIdentifier(k) + (
											(gap)
												? ": "
												: ":"
										) + v);
								} else if( partialClass ) {
									// A class-matched object writes its values by position, so a field with
									// no value still has to take up its place.  Left out, every value after
									// it slid one name to the left: `{id:undefined,name:"a",z:1}` came back
									// as `{id:"a",name:1}`.  An empty position is what the parser reads for
									// that -- `user{,a,1}` gives `{name:"a",z:1}` -- and it goes out only
									// where a class is matched, so a plain object still drops the field.
									partial.push("");
								}
							}
						}
						path.length = thisNodeNameIndex;
						//console.log( "remove encoding item", thisNodeNameIndex, encoding.length);
						encoding.length = thisNodeNameIndex;
					} else {

						// Otherwise, iterate through all of the keys in the object.
						partialClass = matchObject( value );
						var keys = [];
						if( partialClass ) {
							// An own key the class does not list cannot be written by position at
							// all: it used to go out among the rest, leaving the reader to fault
							// ("class field has no matching field definitions") or, with a listed
							// field missing as well, to mis-name everything in silence.  Whatever
							// its prototype says, that object is not of this shape, so it is
							// written as a plain object instead: the class name is lost, the fields
							// and the document are not.
							for (k in value) {
								if( ignoreNonEnumerable
									&& !Object.prototype.propertyIsEnumerable.call( value, k ) ) continue;
								if( !Object.prototype.hasOwnProperty.call( value, k ) ) continue;
								if( !partialClass.fields.includes( k ) ) { partialClass = null; break; }
							}
						}
						// A class-matched object is written against the class's field list, not its
						// own keys.  Matching by prototype says nothing about which fields an
						// instance actually has, so going by its own keys made a missing one simply
						// vanish and slid every value after it one name to the left: `delete u.id`
						// wrote `user{a,2}`, read back as `{id:"a",name:2}`.  Tag matching goes by
						// the key list itself and normalizes it the same way defineClass() does, so
						// for those this is the same list in the same order as before.
						if( partialClass ) keys = partialClass.fields.slice();
						else
						for (k in value) {
							_DEBUG_STRINGIFY && console.log( "Ya...", k );
							if( ignoreNonEnumerable )
								if( !Object.prototype.propertyIsEnumerable.call( value, k ) ){
									_DEBUG_STRINGIFY && console.log( "skipping non-enuerable?", k );
									continue;
								}

							// sort properties into keys.
							if (Object.prototype.hasOwnProperty.call(value, k)) {
								if( !sortFields ) { keys.push(k); continue; }
								var n;
								for( n = 0; n < keys.length; n++ )
									if( keys[n] > k ) {
										keys.splice(n,0,k );
										break;
									}
								if( n === keys.length )
									keys.push(k);
							}
						}
						_DEBUG_STRINGIFY && console.log( "Expanding object keys:", v, keys );
						for(let k of keys ) {
							// keys came from the class above, so a field the object lacks is still
							// written -- str() gives undefined for it and an empty position goes out.
							if (partialClass || Object.prototype.hasOwnProperty.call(value, k)) {
								path[thisNodeNameIndex] = k;
								encoding[thisNodeNameIndex] = value;
								v = str(k, value);
								if (v) {
									if( partialClass ) {
										partial.push(v);
									} else
										partial.push(getIdentifier(k)+ (
											(gap)
												? ": "
												: ":"
										) + v);
								} else if( partialClass ) {
									// the empty position; see the note in the replacer loop above
									partial.push("");
								}
							}
						}
						path.length = thisNodeNameIndex;
						//console.log( "remove encoding item", thisNodeNameIndex, encoding.length);
						encoding.length = thisNodeNameIndex;
					}

					// Join all of the member texts together, separated with commas,
					// and wrap them in braces.
					_DEBUG_STRINGIFY && console.log( "partial:", partial, protoConverter )
					{
						let c;
						if( key==="" && depth===1 )
							c = classes.map( cls=> cls.name+"{"+cls.fields.join(",")+"}" ).join(gap?"\n":"")+(gap?"\n":"")
								|| commonClasses.map( cls=> cls.name+"{"+cls.fields.join(",")+"}" ).join(gap?"\n":"")+(gap?"\n":"");
						else
							c = '';

						if( protoConverter && protoConverter.external ) {
							c = c + getIdentifier( protoConverter.name );
						}

						var ident = null;
						if( partialClass )
							ident = getIdentifier( partialClass.name );
						v = c +
							( partial.length === 0
							? "{}"
							: gap
									? (partialClass?ident:"")+"{\n" + gap + partial.join(",\n" + gap) + "\n" + mind + "}"
									: (partialClass?ident:"")+"{" + partial.join(",") + "}"
							);
					}
					gap = mind;
					_DEBUG_STRINGIFY && console.log(" Resulting phrase from this part is:", v );
					return v;
				}
			}
		}

	}



}

	// Converts an ArrayBuffer directly to base64, without any intermediate 'convert to string then
	// use window.btoa' step. According to my tests, this appears to be a faster approach:
	// http://jsperf.com/encoding-xhr-image-data/5
	// doesn't have to be reversable....
	const encodings = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789$_'
	const decodings = { '=':-1, '+':62, '/':63, '.':62, ',':63 };

	for( var x = 0; x < 256; x++ ) {
		if( x < 64 ) {
			decodings[encodings[x]] = x;
		}
	}

	// base64 of just the bytes a typed array view covers.  The converters below passed
	// view.buffer, so a view of part of a buffer came back as the whole array it was cut
	// from: new Uint8Array([10,20,30,40]).subarray(1,3) stringified as all four bytes.
	function base64ArrayView(view) {
		return base64ArrayBuffer( new Uint8Array( view.buffer, view.byteOffset, view.byteLength ) );
	}

	function base64ArrayBuffer(arrayBuffer) {
		var base64    = ''

		var bytes	 = (arrayBuffer instanceof Uint8Array)?arrayBuffer:new Uint8Array(arrayBuffer)
		var byteLength    = bytes.byteLength
		var byteRemainder = byteLength % 3
		var mainLength    = byteLength - byteRemainder

		var a, b, c, d
		var chunk
		//throw "who's using this?"
		//console.log( "buffer..", arrayBuffer )
		// Main loop deals with bytes in chunks of 3
		for (var i = 0; i < mainLength; i = i + 3) {
			// Combine the three bytes into a single integer
			chunk = (bytes[i] << 16) | (bytes[i + 1] << 8) | bytes[i + 2]

			// Use bitmasks to extract 6-bit segments from the triplet
			a = (chunk & 16515072) >> 18 // 16515072 = (2^6 - 1) << 18
			b = (chunk & 258048)   >> 12 // 258048   = (2^6 - 1) << 12
			c = (chunk & 4032)     >>  6 // 4032     = (2^6 - 1) << 6
			d = chunk & 63               // 63       = 2^6 - 1

			// Convert the raw binary segments to the appropriate ASCII encoding
			base64 += encodings[a] + encodings[b] + encodings[c] + encodings[d]
		}

		// Deal with the remaining bytes and padding
		if (byteRemainder == 1) {
			chunk = bytes[mainLength]
			a = (chunk & 252) >> 2 // 252 = (2^6 - 1) << 2
			// Set the 4 least significant bits to zero
			b = (chunk & 3)   << 4 // 3   = 2^2 - 1
			base64 += encodings[a] + encodings[b] + '=='
		} else if (byteRemainder === 2) {
			chunk = (bytes[mainLength] << 8) | bytes[mainLength + 1]
			a = (chunk & 64512) >> 10 // 64512 = (2^6 - 1) << 10
			b = (chunk & 1008)  >>  4 // 1008  = (2^6 - 1) << 4
			// Set the 2 least significant bits to zero
			c = (chunk & 15)    <<  2 // 15    = 2^4 - 1
			base64 += encodings[a] + encodings[b] + encodings[c] + '='
		}
		//console.log( "dup?", base64)
		return base64
	}


	function DecodeBase64( buf )
	{
		//console.log( "length:", buf.length, (((buf.length+3)/4)|0), (buf[buf.length-1]==='='?1:0), (buf[buf.length-2]==='='?1:0) )
		var ab = new ArrayBuffer( (3*(((buf.length+3)>>2)|0)) - ((buf[buf.length-1]==='='?1:0) + (buf[buf.length-2]==='='?1:0)) );
		//console.log( "LENGHT:", (3*(((buf.length+3)/4)|0)) - ((buf[buf.length-1]==='='?1:0) + (buf[buf.length-2]==='='?1:0)) );
		var out = new Uint8Array(ab);
		{
			var n;
			var l = (buf.length+3)>>2;
			for( n = 0; n < l; n++ )
			{
				var index0 = decodings[buf[n*4]];
				var index1 = decodings[buf[n*4+1]];
				var index2 = decodings[buf[n*4+2]];
				var index3 = decodings[buf[n*4+3]];

				out[n*3+0] = (( index0 ) << 2 | ( index1 ) >> 4);
				if( index2 >= 0 )
					out[n*3+1] = (( index1 ) << 4 | ( ( ( index2 ) >> 2 ) & 0x0f ));
				if( index3 >= 0 )
					out[n*3+2] = (( index2 ) << 6 | ( ( index3 ) & 0x3F ));
			}
		}
		return ab;
	}


sack.JSOX.stringify = function( object, replacer, space ) {
	var stringifier = sack.JSOX.stringifier();
	return stringifier.stringify( object, replacer, space );
}

const nonIdent =
[ [ 0,264,[ 0xffd9ff,0xff6aff,0x1fc00,0x380000,0x0,0xfffff8,0xffffff,0x7fffff,0x800000,0x0,0x80 ] ] ].map( row=>{ return{ firstChar : row[0], lastChar: row[1], bits : row[2] }; } );

}
