
#include "global.h"
#include <math.h>

//#define DEBUG_INPUT
//#define DEBUG_REVIVAL_CALLBACKS
//#define DEBUG_REFERENCE_FOLLOW
//#define DEBUG_SET_FIELDCB
//#define JSOX_USE_TIMING

static void buildObject( PNVDATALIST msg_data, Local<Object> o, struct reviver_data *revive );
static Local<Value> makeValue( struct jsox_value_container *val, struct reviver_data *revive );
static LOGICAL isStillOpen( struct reviver_data* revive, Local<Value> obj );
static Local<Value> deferReference( struct reviver_data* revive, PNVDATALIST path );
static Local<Value> resolveDeferredRefs( struct reviver_data* revive, Local<Value> root );
static LOGICAL getRefField( struct reviver_data* revive, Local<Object> o, Local<String> key
	, struct jsox_value_container* pathVal, Local<Value>* out );
static Local<Value> ParseJSOX( const char *utf8String, size_t len, struct reviver_data *revive, struct jsox_parse_state *state );

#if defined( JSOX_USE_TIMING )
static struct timings {
	uint64_t start;
	uint64_t deltas[10];
}timings;
#endif

static void escapeJSOX( const v8::FunctionCallbackInfo<Value>& args );
static void parseJSOX( const v8::FunctionCallbackInfo<Value>& args );
static void setFromPrototypeMap( const v8::FunctionCallbackInfo<Value>& args );
#if defined(JSOX_USE_TIMING)
static void showTimings( const v8::FunctionCallbackInfo<Value>& args );
#endif

class JSOXRefObject : public node::ObjectWrap {
	
public:

	JSOXRefObject() {}
	~JSOXRefObject() {}

	static void New( const v8::FunctionCallbackInfo<Value>& args ) {
		Isolate* isolate = args.GetIsolate();
		int argc = args.Length();
		if( argc == 0 ) {
			isolate->ThrowException( Exception::Error( String::NewFromUtf8Literal( isolate, "Must callback to read into." ) ) );
			return;
		}

		if( args.IsConstructCall() ) {
			// Invoked as constructor: `new MyObject(...)`
			JSOXRefObject* obj = new JSOXRefObject();

			if( args.Length() > 1 && !args[1]->IsUndefined() ) {
				SET_READONLY( args.This(), "o", args[0] );
				SET_READONLY( args.This(), "f", args[1] );
			}
			obj->Wrap( args.This() );
			args.GetReturnValue().Set( args.This() );
		}
		else {
			// Invoked as plain function `MyObject(...)`, turn into construct call.
			int argc = args.Length();
			Local<Value>* argv = new Local<Value>[argc];
			for( int n = 0; n < argc; n++ )
				argv[n] = args[n];
			class constructorSet* c = getConstructors( isolate );
			Local<Function> cons = Local<Function>::New( isolate, c->jsoxRefConstructor );
			args.GetReturnValue().Set( cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked() );
			delete[] argv;
		}

	}

};
//Persistent<Function> JSOXObject::constructor;

void InitJSOX( Isolate *isolate, Local<Object> exports ){
	Local<Context> context = isolate->GetCurrentContext();

	Local<Object> o2 = Object::New( isolate );
	SET_READONLY_METHOD( o2, "parse", parseJSOX );
	SET_READONLY_METHOD( o2, "setFromPrototypeMap", setFromPrototypeMap );
	SET_READONLY_METHOD( o2, "escape", escapeJSOX );
#if defined(JSOX_USE_TIMING)
	//SET_READONLY_METHOD( o2, "timing", showTimings );
#endif
	SET_READONLY( exports, "JSOX", o2 );

	{
		Local<FunctionTemplate> parseTemplate;
		parseTemplate = FunctionTemplate::New( isolate, JSOXObject::New );
		parseTemplate->SetClassName( String::NewFromUtf8Literal( isolate, "sack.core.jsox_parser" ) );
		parseTemplate->InstanceTemplate()->SetInternalFieldCount( 1 );  // need 1 implicit constructor for wrap
		NODE_SET_PROTOTYPE_METHOD( parseTemplate, "write", JSOXObject::write );
		NODE_SET_PROTOTYPE_METHOD( parseTemplate, "parse", JSOXObject::parse );
		NODE_SET_PROTOTYPE_METHOD( parseTemplate, "reset", JSOXObject::reset );
		NODE_SET_PROTOTYPE_METHOD( parseTemplate, "currentRef", JSOXObject::getCurrentRef );
		NODE_SET_PROTOTYPE_METHOD( parseTemplate, "setFromPrototypeMap", JSOXObject::setFromPrototypeMap );
		NODE_SET_PROTOTYPE_METHOD( parseTemplate, "setPromiseFromPrototypeMap", JSOXObject::setPromiseFromPrototypeMap );

		class constructorSet *c = getConstructors( isolate );
		c->jsoxConstructor.Reset( isolate, parseTemplate->GetFunction(isolate->GetCurrentContext()).ToLocalChecked() );

		if( c->dateCons.IsEmpty() ) {
			Local<Date> tmp = Local<Date>::Cast( Date::New( context, 0 ).ToLocalChecked() );
			Local<Function> cons = Local<Function>::Cast(
				tmp->Get( context, String::NewFromUtf8Literal( isolate, "constructor" ) ).ToLocalChecked()
			);
			c->dateCons.Reset( isolate, cons );
		}

		//SET_READONLY( o2, "begin", parseTemplate->GetFunction(isolate->GetCurrentContext()).ToLocalChecked() );
		SET( o2, "begin", parseTemplate->GetFunction(isolate->GetCurrentContext()).ToLocalChecked() );

		Local<FunctionTemplate> refTemplate;
		refTemplate = FunctionTemplate::New( isolate, JSOXRefObject::New );
		refTemplate->SetClassName( String::NewFromUtf8Literal( isolate, "sack.core.jsox_object_ref" ) );
		refTemplate->InstanceTemplate()->SetInternalFieldCount( 1 );  // need 1 implicit constructor for wrap

		SET( o2, "Ref", refTemplate->GetFunction( isolate->GetCurrentContext() ).ToLocalChecked() );

		c->jsoxRefConstructor.Reset( isolate, refTemplate->GetFunction( isolate->GetCurrentContext() ).ToLocalChecked() );
	}

}


JSOXObject::JSOXObject() {
	state = jsox_begin_parse();
	prototypes = NULL;
}

JSOXObject::~JSOXObject() {
	jsox_parse_dispose_state( &state );
	this->reviver.Reset();
	this->readCallback.Reset();
}

#define logTick(n) do { uint64_t tick = GetCPUTick(); if( n >= 0 ) timings.deltas[n] += tick-timings.start; timings.start = tick; } while(0)

void ReportException( v8::Isolate* isolate, v8::TryCatch* handler ) {
}

const char* ToCString( const v8::String::Utf8Value& value ) {
	return *value ? *value : "<string conversion failed>";
}

void JSOXObject::reset( const v8::FunctionCallbackInfo<Value>& args ) {
	JSOXObject* parser = ObjectWrap::Unwrap<JSOXObject>( getFCIHolder(args) );
	jsox_parse_clear_state( parser->state );
}

void JSOXObject::getCurrentRef( const v8::FunctionCallbackInfo<Value>& args ) {
	JSOXObject* parser = ObjectWrap::Unwrap<JSOXObject>( getFCIHolder(args) );
	Isolate* const isolate = args.GetIsolate();
	// currentReviver;
	//parser->reviver
	//jsox_parse_clear_state( parser->state );
	{
		class constructorSet* c = getConstructors( isolate );
		Local<Function> cons = Local<Function>::New( isolate, c->jsoxRefConstructor );
		Local<Value> args_[2] = { parser->currentReviver->refObject, parser->currentReviver->fieldName };
		MaybeLocal<Object> newRef = cons->NewInstance( isolate->GetCurrentContext(), 2, args_ );
		if( !newRef.IsEmpty() )
			args.GetReturnValue().Set( newRef.ToLocalChecked() );
		else
			lprintf("Constructor threw exception: JSOXReference" );
	}

}

void JSOXObject::write( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	JSOXObject *parser = ObjectWrap::Unwrap<JSOXObject>( getFCIHolder(args) );
	int argc = args.Length();

	String::Utf8Value *data_ = NULL;
	void* data;
	size_t datalen;
	if( argc > 0 ) {
		char* bufData;
		size_t bufLen;
		if( GetBufferBytes( args[0], &bufData, &bufLen ) ) {
			data = bufData;
			datalen = bufLen;
		} else {
			data_ = new String::Utf8Value( isolate, args[0]->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
			data = *data_[0];
			datalen = data_[0].length();
		}

	}
	else {
		data = NULL;
		datalen = 0;
	}
	int result;
	//Local<Function> cb = Local<Function>::New( isolate, parser->readCallback );
	Local<Context> context = isolate->GetCurrentContext();
	Local<Value> global = context->Global();
#ifdef DEBUG_INPUT
	lprintf( "Parse:%.*s", data_[0].length(), *data_[0] );
#endif
	for( result = jsox_parse_add_data( parser->state, (const char*)data, datalen );
		result > 0;
		result = jsox_parse_add_data( parser->state, NULL, 0 )
		) {
		struct jsox_value_container * val;
		PDATALIST elements = jsox_parse_get_data( parser->state );
		//Local<Object> o;
		//Local<Value> v;// = Object::New( isolate );

		Local<Value> argv[1];
		val = (struct jsox_value_container *)GetDataItem( &elements, 0 );
		if( val ) {
			struct reviver_data r;
			r.failed = FALSE;
	r.needsThrow = FALSE;
			if( !parser->reviver.IsEmpty() ) {
				r.revive = TRUE;
				r.reviver = parser->reviver.Get( isolate );
				r._this = getFCIHolder(args);
			}
			else {
				r.revive = FALSE;
			}
			r.isolate = isolate;
			r.reviveStack = NULL;
			r.context = r.isolate->GetCurrentContext();
			r.parser = parser;
			parser->currentReviver = &r;
			{
				// Same boundary as ParseJSOX (see the MEASURED note there): revival
				// raises by throwing and setting `failed`, but a pending exception is
				// NOT delivered to JS when this callback returns normally -- it has to
				// be observed and re-thrown explicitly.  Without this the streaming
				// path swallowed every revival error and handed the half-built value
				// to the read callback as if it had succeeded, while JSOX.parse() on
				// the identical text threw.
				v8::TryCatch tc( isolate );
				argv[0] = convertMessageToJS2( elements, &r );
				parser->currentReviver = NULL;
				if( tc.HasCaught() || r.failed ) {
					// do not run the read callback -- calling into JS with an exception
					// already pending is the double-throw case.
					// Nothing caught means nothing was raised, so this failure still owes
					// JS an error; returning quietly here would be the swallow again.
					if( !tc.HasCaught() )
						isolate->ThrowException( Exception::Error( String::NewFromUtf8( isolate
							, TranslateText( "Revival failed" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
					jsox_dispose_message( &elements );
					if( data_ )
						delete data_;
					if( tc.HasCaught() )
						tc.ReThrow();
					return;
				}
			}
			if( r.revive ) {
				Local<Value> args[2] = { String::NewFromUtf8Literal( r.isolate, "" ) , argv[0] };
				MaybeLocal<Value> res = r.reviver->Call( r.context, r._this, 2, args );
				if( !res.IsEmpty() )
					argv[0] = res.ToLocalChecked();

			}
			{
				Local<Function> cb = Local<Function>::New( isolate, parser->readCallback );
				MaybeLocal<Value> cbResult = cb->Call( context, global, 1, argv );
				if( cbResult.IsEmpty() ) {
					lprintf( "Callback failed." );
					if( data_ )
						delete data_;
					return;
				}
			}
		}
		jsox_dispose_message( &elements );
		if( result < 2 )
			break;
	}
	if( data_ )
		delete data_;
	if( result < 0 ) {
		PTEXT error = jsox_parse_get_error( parser->state );
		if( error ) {
			isolate->ThrowException( Exception::Error( String::NewFromUtf8( isolate, GetText( error ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
			LineRelease( error );
		} else
			isolate->ThrowException( Exception::Error( String::NewFromUtf8( isolate, "No Error Text" STRSYM(__LINE__), v8::NewStringType::kNormal ).ToLocalChecked() ) );
		jsox_parse_clear_state( parser->state );
		return;
	}

}

void JSOXObject::New( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	int argc = args.Length();
	if( argc == 0 ) {
		isolate->ThrowException( Exception::Error( String::NewFromUtf8Literal( isolate, "Must callback to read into." ) ) );
		return;
	}

	if( args.IsConstructCall() ) {
		// Invoked as constructor: `new MyObject(...)`
		JSOXObject* obj = new JSOXObject();
		if( args[0]->IsFunction() ) {
			obj->readCallback.Reset( isolate, Local<Function>::Cast( args[0] ) );
		}
		if( args.Length() > 1 && !args[1]->IsUndefined() ) {
			Local<Function> arg1 = Local<Function>::Cast( args[1] );
			obj->reviver.Reset( isolate, arg1 );
		}
		obj->Wrap( args.This() );
		args.GetReturnValue().Set( args.This() );
	}
	else {
		// Invoked as plain function `MyObject(...)`, turn into construct call.
		int argc = args.Length();
		Local<Value> *argv = new Local<Value>[argc];
		for( int n = 0; n < argc; n++ )
			argv[n] = args[n];

		class constructorSet *c = getConstructors( isolate );
		Local<Function> cons = Local<Function>::New( isolate, c->jsoxConstructor );
		MaybeLocal<Object> resObj = cons->NewInstance( context, argc, argv );
		if(!resObj.IsEmpty() )
			args.GetReturnValue().Set( resObj.ToLocalChecked() );
		else
			lprintf("Constructor threw exception: JSOX");
		delete[] argv;
	}

}


Local<Object> getObject( struct reviver_data* revive, struct jsox_value_container* val ) {
	Local<Object> sub_o;
	revive->fieldCb.Clear();
	if( val->className ) {
		//Local<Function> cb;

		MaybeLocal<Value> mprotoDef;
		Local<Object> protoDef;
		Local<String> className = String::NewFromUtf8( revive->isolate, val->className, v8::NewStringType::kNormal, (int)val->classNameLen ).ToLocalChecked();
		/*
		if( revive->parser && !revive->parser->promiseFromPrototypeMap.IsEmpty() )
			mprotoDef = revive->parser->promiseFromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );
		if( !mprotoDef->IsEmpty() ) {
			protoDef = mprotoDef->ToLocalChecked();

			struct PromiseWrapper *pw = makePromise( revive->context, revive->isolate );
			Local<Value> args[] = { pw->resolve.Get( revive->isolate ), pw->reject.Get( revive->isolate) };
			sub_o = cb->Call( revive->context, sub_o, 2, args ).ToLocalChecked().As<Object>();

			Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8( revive->isolate, "protoDef", v8::NewStringType::kNormal, (int)val->classNameLen ).ToLocalChecked() )->ToLocalChecked();
			Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8( revive->isolate, "cb", v8::NewStringType::kNormal, (int)val->classNameLen ).ToLocalChecked() )->ToLocalChecked();
			cb = f.As<Function>();
			Local<Object> po = p.As<Object>();
			sub_o->SetPrototype( revive->context, po );
		}
		*/
#ifdef DEBUG_REVIVAL_CALLBACKS
		lprintf( "lookup up classname:%.*s", (int)val->classNameLen, val->className );
#endif
		if( mprotoDef.IsEmpty() && revive->parser && !revive->parser->fromPrototypeMap.IsEmpty() ) {
			mprotoDef = revive->parser->fromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );
			if( !mprotoDef.IsEmpty() && !mprotoDef.ToLocalChecked()->IsUndefined() ) {
				if( !mprotoDef.ToLocalChecked()->IsObject() ) {
					String::Utf8Value data( revive->isolate, mprotoDef.ToLocalChecked()->ToString( revive->isolate->GetCurrentContext() ).ToLocalChecked() );
					lprintf( "Expected prototype definition object... failed. %s", *data );
				}
				else {
					protoDef = mprotoDef.ToLocalChecked().As<Object>();
					Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "protoCon" ) ).ToLocalChecked();
					Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "cb" ) ).ToLocalChecked();
					if( !f.IsEmpty() && f->IsFunction() ) {
#ifdef DEBUG_SET_FIELDCB
						lprintf( "Setting fieldCB" );
#endif
						revive->fieldCb = f.As<Function>();
					}
					if( p->IsFunction() ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
						lprintf( "New instance in get Object(2)" );
#endif
						MaybeLocal<Object> mo = p.As<Function>()->NewInstance( revive->context, 0, NULL );
						if( !mo.IsEmpty() ) {
							sub_o = mo.ToLocalChecked();
							//lprintf( "Return constructed object...");
						}
						else {
//#ifdef DEBUG_REVIVAL_CALLBACKS
							lprintf( "Constructor threw exception: %.*s", (int)val->classNameLen, val->className );
//#endif
							revive->failed = TRUE;
						}
						//else lprintf( "constructor might have failed.");
					}
				}
			}
		}
		if( mprotoDef.IsEmpty() || ( mprotoDef.ToLocalChecked()->IsUndefined() ) ) {
			class constructorSet* c = getConstructors( revive->isolate );
			mprotoDef = c->fromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );
			if( !mprotoDef.IsEmpty() && !mprotoDef.ToLocalChecked()->IsUndefined() ) {
				if( !mprotoDef.ToLocalChecked()->IsObject() ) {
					lprintf( "Expected prototype definition object... failed." );
				}
				else {
					protoDef = mprotoDef.ToLocalChecked().As<Object>();
					Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "protoCon" ) ).ToLocalChecked();
					Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "cb") ).ToLocalChecked();
					if( f->IsFunction() ) {
						revive->fieldCb = f.As<Function>();
					}
					if( p->IsFunction() ) {
						//lprintf( "New instance in object..." );
						MaybeLocal<Object> mo = p.As<Function>()->NewInstance( revive->context, 0, NULL );
						if (!mo.IsEmpty())
							sub_o = mo.ToLocalChecked();
						else {
//#ifdef DEBUG_REVIVAL_CALLBACKS
							lprintf( "Making a new instance threw an exception." );
//#endif
							revive->failed = TRUE;
						}
					}
				}
			}
		}

		if( sub_o.IsEmpty() ) {
			INDEX index;
			struct prototypeHolder* holder;
			// named, but there was no constructor, maybe just tagged input
			// and all of those share the same (empty) prototype....
			LIST_FORALL( revive->parser->prototypes, index, struct prototypeHolder*, holder ) {
				if( memcmp( holder->className, val->className, val->classNameLen ) == 0 ) {
					break;
				}
			}
			if( !holder ) {
				holder = NewPlus( struct prototypeHolder, 0 );
				holder->cls = new Persistent<Value>();
				holder->cls[0].Reset( revive->isolate, Object::New( revive->isolate ) );
				holder->className = DupCStrLen( val->className, val->classNameLen );
				AddLink( &revive->parser->prototypes, holder );
			}
			sub_o = Object::New( revive->isolate );
			SETPROTO( revive->context, sub_o, holder->cls[0].Get( revive->isolate ) );
			//sub_o->SetPrototype( revive->context, holder->cls[0].Get( revive->isolate ) );
		}
	}
	else {
		sub_o = Object::New( revive->isolate );
	}

	return sub_o;
}

// Store one parsed field on its object.
//
// Object::Set() is an ordinary assignment, and for the one name Object.prototype carries
// an accessor for -- '__proto__' -- that sets the object's prototype instead of making a
// field.  So `{"__proto__":{"isAdmin":true}}` parsed to an object whose field was gone
// from Object.keys() and from JSOX.stringify(), while a plain read of it still returned
// the document's value; a primitive there was dropped outright, the setter ignoring a
// non-object.  JSON.parse() makes an own property of it, so CreateDataProperty (which
// defines rather than sets) is used for that name.
//
// Only for that name: every other inherited name is a plain data property that assignment
// already shadows correctly, and defining every field unconditionally measured about five
// times the cost of an assignment.  The length test keeps even the string compare off all
// but nine-character keys.  Once the own property exists, a later Set() of it updates the
// field, so the deferred-reference pass needs no separate case.
static void setParsedField( Local<Object> o, Isolate* isolate, Local<Context> context, Local<Value> key, Local<Value> value ) {
	if( key->IsString() ) {
		Local<String> name = key.As<String>();
		if( name->Length() == 9
		 && name->StringEquals( String::NewFromUtf8Literal( isolate, "__proto__",
		                                                    NewStringType::kInternalized ) ) ) {
			(void)o->CreateDataProperty( context, name, value );
			return;
		}
	}
	(void)o->Set( context, key, value );
}

static Local<Value> getArray( struct reviver_data* revive, struct jsox_value_container* val ) {
	Local<Value> sub_o;
#ifdef DEBUG_SET_FIELDCB
	lprintf( "Clear Field CB Here... what about where we came from?" );
#endif
	revive->fieldCb.Clear();
	if( val->className ) {
		MaybeLocal<Value> mprotoDef;
		Local<Object> protoDef;
		//lprintf( "value has a classname: %.*s", val->classNameLen, val->className );
		Local<String> className = String::NewFromUtf8( revive->isolate, val->className, v8::NewStringType::kNormal, (int)val->classNameLen ).ToLocalChecked();

		if( mprotoDef.IsEmpty() && revive->parser && !revive->parser->fromPrototypeMap.IsEmpty() ) {
			mprotoDef = revive->parser->fromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );
			//lprintf( "protodef1?");
			if( !mprotoDef.IsEmpty() && !mprotoDef.ToLocalChecked()->IsUndefined() ) {
				if( !mprotoDef.ToLocalChecked()->IsObject() ) {
					String::Utf8Value data( revive->isolate, mprotoDef.ToLocalChecked()->ToString( revive->isolate->GetCurrentContext() ).ToLocalChecked() );
					lprintf( "Expected prototype definition object... failed. %s", *data );
				}
				else {
					protoDef = mprotoDef.ToLocalChecked().As<Object>();
					Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "protoCon" ) ).ToLocalChecked();
					Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "cb" ) ).ToLocalChecked();
					if( f->IsFunction() ) {
#ifdef DEBUG_SET_FIELDCB
						lprintf( "Set protocon callback as field callback" );
#endif
						revive->fieldCb = f.As<Function>();
					}
					else
						revive->fieldCb.Clear();
					if( p->IsFunction() ) {
						//lprintf( "Create a new instance of the thing...null, null");
						MaybeLocal<Object> mo = p.As<Function>()->NewInstance( revive->context, 0, NULL );
						if( !mo.IsEmpty() )
							sub_o = mo.ToLocalChecked();
						else
							lprintf("Constructor threw exception: %.*s", (int)val->classNameLen, val->className);
					}
				}
			}
		}
		if( mprotoDef.IsEmpty() || ( mprotoDef.ToLocalChecked()->IsUndefined() ) ) {
			class constructorSet* c = getConstructors( revive->isolate );
			mprotoDef = c->fromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );
			if( !mprotoDef.IsEmpty() && !mprotoDef.ToLocalChecked()->IsUndefined() ) {
				if( !mprotoDef.ToLocalChecked()->IsObject() ) {
					lprintf( "Expected prototype definition object... failed." );
				}
				else {
					protoDef = mprotoDef.ToLocalChecked().As<Object>();
					Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "protoCon" ) ).ToLocalChecked();
					Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "cb" ) ).ToLocalChecked();
					if( f->IsFunction() ) {
#ifdef DEBUG_SET_FIELDCB
						lprintf( "Set protocon callback as field callback" );
#endif
						revive->fieldCb = f.As<Function>();
					}
					else
						revive->fieldCb.Clear();
					if( p->IsFunction() ) {
						MaybeLocal<Object> mo = p.As<Function>()->NewInstance( revive->context, 0, NULL );
						if( !mo.IsEmpty() )
							sub_o = mo.ToLocalChecked();
						else
							lprintf( "Constructor threw exception: %.*s", (int)val->classNameLen, val->className);
					}
				}
			}
		}
	}
	else {
		revive->fieldCb.Clear();
	}
	// A class-tagged array accumulates positionally, so what the reviver is finally
	// handed has to be a real Array: `Array.isArray(this)` is how a reviver tells the
	// `Tag[...]` form from `Tag{...}`, and mapping element 0 onto a field name is only
	// possible from an indexable value.  Constructing the registered class here instead
	// made the elements land as numeric properties on an instance whose declared fields
	// were all still at their defaults.  The instance the reviver returns is the result;
	// the accumulator is not it.  With no reviver there is nobody to do that mapping, so
	// the constructed instance stays as-is.
	if( !revive->fieldCb.IsEmpty() && revive->fieldCb->IsFunction() )
		sub_o = Array::New( revive->isolate );
	if( sub_o.IsEmpty() ) {
		sub_o = Array::New( revive->isolate );
	}
	return sub_o;
}


#if ( defined( _DEBUG ) && defined( DEBUG_REFERENCE_FOLLOW ) )
#  define LogObject(o)  LogObjectEx(revive->isolate, o DBG_SRC )
void LogObjectEx( Isolate *isolate, Local<Value> o DBG_PASS ) {
	if( o->IsUndefined() )
		_lprintf( DBG_RELAY )( "Is undefined %p", o );
	else if( o->IsNull() )
		_lprintf( DBG_RELAY )( "Is NULL %p", o );
	else if( o->IsArray() )
		_lprintf( DBG_RELAY )( "Is Array %p", o );
	else if( o->IsObject() )
		_lprintf(DBG_RELAY)( "Is Object %p", o );
	else if( o->IsNumber() )
		_lprintf( DBG_RELAY )( "Is Number(unexpected) %p", o );
	else if( o->IsBoolean() )
		_lprintf( DBG_RELAY )( "Is Bool(unexpected) %p", o );
	else if( o->IsString() ){
		String::Utf8Value tmp( USE_ISOLATE( isolate ) o );
		_lprintf( DBG_RELAY )( "Is String(unexpected) %p %s", o, *tmp );
	}else {
		String::Utf8Value tmp( USE_ISOLATE( isolate ) o );
		_lprintf( DBG_RELAY )( "Unhandeld type.  Value:%s", *tmp );
	}
}
#else 
#  define LogObject(o) 
#endif
#define MODE NewStringType::kNormal
//#define MODE NewStringType::kInternalized

static inline Local<Value> makeValue( struct jsox_value_container *val, struct reviver_data *revive ) {
	Local<Function> fieldCb; // save what the fieldCb was... getArray clears it.
	Local<Value> result;
	Local<Script> script;
	class constructorSet *c = getConstructors( revive->isolate );
	//lprintf( "Saving the callback... did it get cleared?" );
	//lprintf("handling:%d  %.*s %.*s", val->value_type
	//		, val->nameLen, val->name? val->name:"<NONAME>"
	//		, val->stringLen, val->string?val->string:"<NOSTRING>");
	switch( val->value_type ) {
	case JSOX_VALUE_UNDEFINED:
		result = Undefined( revive->isolate );
		break;
	default:
		if( val->value_type >= JSOX_VALUE_TYPED_ARRAY && val->value_type <= JSOX_VALUE_TYPED_ARRAY_MAX ) {
			Local<ArrayBuffer> ab;
			//lprintf( "Typed array makeValue...%d", val->value_type - JSOX_VALUE_TYPED_ARRAY );
			if( val->value_type < JSOX_VALUE_TYPED_ARRAY_MAX ) {
#if ( NODE_MAJOR_VERSION >= 14 )
				std::shared_ptr<BackingStore> bs = ArrayBuffer::NewBackingStore( revive->isolate, val->stringLen );
				memcpy( bs->Data(), val->string, val->stringLen );
				ab = ArrayBuffer::New( revive->isolate, bs );
#else
				ab = ArrayBuffer::New( revive->isolate, val->string, val->stringLen, ArrayBufferCreationMode::kExternalized );
#endif
			}
			switch( val->value_type - JSOX_VALUE_TYPED_ARRAY ) {
			case 0:
				result = ab;
				break;
			case 1: // "u8"
				result = Uint8Array::New( ab, 0, val->stringLen );
				break;
			case 2:// "cu8"
				result = Uint8ClampedArray::New( ab, 0, val->stringLen );
				break;
			case 3:// "s8"
				result = Int8Array::New( ab, 0, val->stringLen );
				break;
			case 4:// "u16"
				result = Uint16Array::New( ab, 0, val->stringLen/2 );
				break;
			case 5:// "s16"
				result = Int16Array::New( ab, 0, val->stringLen / 2 );
				break;
			case 6:// "u32"
				result = Uint32Array::New( ab, 0, val->stringLen/4 );
				break;
			case 7:// "s32"
				result = Int32Array::New( ab, 0, val->stringLen / 4 );
				break;
			//case 8:// "u64"
			//	result = Uint64Array::New( ab, 0, val->stringLen/ 8 );
			//	break;
			//case 9:// "s64"
			//	result = Int64Array::New( ab, 0, val->stringLen/ 8 );
			//	break;
			case 10:// "f32"
				result = Float32Array::New( ab, 0, val->stringLen / 4 );
				break;
			case 11:// "f64"
				result = Float64Array::New( ab, 0, val->stringLen/ 8 );
				break;
			case 12:// "ref"
				//lprintf( "THIS should have a container? %p", val->contains );
#ifdef DEBUG_REFERENCE_FOLLOW
				lprintf( "Resolving a ref....%d %d", val->contains->Cnt, revive->reviveStack->Top );
#endif
				{
					struct jsox_value_container *pathVal;
					INDEX idx;
					// Every reference is a path from the document root, so there has to be
					// a document root -- a reference has to name something that already
					// exists.  A whole document that is nothing but `ref[...]` has nothing
					// before it to name.  Without this the empty rootObject handle flowed
					// on and surfaced as an unrelated "Cannot convert undefined or null to
					// object" from V8.
					if( revive->rootObject.IsEmpty() ) {
						revive->isolate->ThrowException( Exception::Error( String::NewFromUtf8( revive->isolate
							, TranslateText( "Reference at the document root has nothing to refer to" )
							, v8::NewStringType::kNormal ).ToLocalChecked() ) );
						revive->failed = TRUE;
						return Undefined( revive->isolate );
					}
					LOGICAL off_stack = FALSE; // the root object is technically on-stack...
					Local<Object> refObj = revive->rootObject;
					// What the path has landed on so far.  The walk descends through
					// containers, so every element but the last has to be one; the last
					// may be any value at all -- ref["a"] where a is 1 is a reference to
					// 1, not a malformed path.  Chasing 'elements' to the end and then
					// expecting to step into something is what faulted here.
					Local<Value> refValue = revive->rootObject;
					const INDEX pathCount = val->contains->Cnt;
					//lprintf( "Ref Object is the root object...");
					DATA_FORALL( val->contains, idx, struct jsox_value_container *, pathVal ) {
						if( revive->failed ) return Undefined( revive->isolate );
#ifdef DEBUG_REFERENCE_FOLLOW
						lprintf( "get reference:%d %s %d %s %u", idx, off_stack?"OFF":"ON", pathVal->value_type, pathVal->string, (uint32_t)pathVal->result_n );
#endif
						LogObject( refObj );
						
						if( pathVal->value_type == JSOX_VALUE_NUMBER ) {
							MaybeLocal<Value> mbArrayMember = refObj->Get( revive->context, (uint32_t)pathVal->result_n );
							if( !mbArrayMember.IsEmpty() ) {
								Local<Value> arraymember = mbArrayMember.ToLocalChecked();
#ifdef DEBUG_REFERENCE_FOLLOW
								MaybeLocal<String> mbString = arraymember->ToString(revive->context);
								if( !mbString.IsEmpty() ) {
									String::Utf8Value tmp( USE_ISOLATE( revive->isolate ) mbString.ToLocalChecked() );
									//if( StrCmp( *tmp, "[object Object]" ) == 0 )DebugBreak();
									lprintf( "Array member is : %s", *tmp );
								}
#endif
								if( arraymember->IsUndefined() ) {
									//MaybeLocal<Object> maybeRefObj = arraymember->ToObject( revive->isolate->GetCurrentContext() );
									{

										// same guard as the string-path case below: no stack, or an
										// index past its top, means "not on the stack" rather than
										// a fault.
										struct reviveStackMember* member = ( revive->reviveStack && idx < revive->reviveStack->Top )
											? (struct reviveStackMember*)PeekLinkEx( &revive->reviveStack, revive->reviveStack->Top - idx - 1 )
											: NULL;
										if( member && member->index == (uint32_t)pathVal->result_n ) {
											LogObject( member->object );
											if( member->object->IsObject() ) {
												refValue = member->object;
												refObj = member->object.As<Object>();
												off_stack = FALSE;
											} else
												lprintf( "Unexpected value from member..." );

										} else {
											lprintf( "Referenced array member is not an object!. " );
										}
									} 
									//else
									//	refObj = maybeRefObj.ToLocalChecked();
								} else {
									LogObject( arraymember );
									off_stack = TRUE;
									refValue = arraymember;
									if( arraymember->IsObject() )
										refObj = arraymember.As<Object>();
									else if( ( idx + 1 ) < pathCount ) {
										revive->isolate->ThrowException( Exception::TypeError(
											String::NewFromUtf8( revive->isolate, TranslateText( "Expected an object reference but path lookup failed" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
										revive->failed = TRUE;
										return Undefined( revive->isolate );
									}
								}
							}
						}
						else if( pathVal->value_type == JSOX_VALUE_STRING ) {
							Local<Value> val_temp;
							if( refObj->IsMap() ) {
								//Local<Map> map = refObj.As<Map>();
								Local<Function> mapGetter = refObj->Get( revive->context, localStringExternal( revive->isolate, "get" ) ).ToLocalChecked().As<Function>();
								Local<Value> args[] = { localStringExternal( revive->isolate, pathVal->string, (int)pathVal->stringLen ) };
								val_temp = mapGetter->Call( revive->context, refObj, 1, args ).ToLocalChecked();
								off_stack = TRUE;
								LogObject( val_temp );
								// An entry that isn't there yet is a reference forward, not a
								// dead end -- the plain-object path below says the same thing by
								// falling back to the container being filled.  Without this the
								// undefined flowed out as the field's value and buildObject()
								// stopped on it, so `map{a:ref["b"],b:{x:1}}` came back as an
								// empty Map with "Reference failed to resolve?" on the console.
								if( val_temp->IsUndefined() ) {
									val_temp = revive->refObject;
									off_stack = FALSE;
								}
							}
							else {
								Local<String> pathval = String::NewFromUtf8(revive->isolate
									, pathVal->string
									, NewStringType::kNormal
									, (int)pathVal->stringLen).ToLocalChecked();
								//lprintf( "path is:%s", pathVal->string);
								{
									// if it's in the stack, prefer that value which is more current.
									// reviveStack is NULL until something is pushed onto it, and
									// Top - idx - 1 underflows when idx reaches it -- either one
									// used to fault here rather than simply meaning "not on the
									// stack", which is what a reference to a plain value is.
									struct reviveStackMember* member = ( revive->reviveStack && idx < revive->reviveStack->Top )
										? (struct reviveStackMember*)PeekLinkEx( &revive->reviveStack, revive->reviveStack->Top - idx - 1 )
										: NULL;
									if( !off_stack && member ) {
#ifdef DEBUG_REFERENCE_FOLLOW
										lprintf( "Looking at reviveStack...  %d %d  %.*s %p", off_stack
											, (int)member->nameLen
											, (int)member->nameLen
											, member->name, member->name );
#endif
										if( ( member->nameLen == pathVal->stringLen )
											&& ( StrCmpEx( pathVal->string, member->name, pathVal->stringLen ) == 0 )
											) {
											val_temp = member->object;
											off_stack = FALSE;
										} else {
											if( getRefField( revive, refObj, pathval, pathVal, &val_temp ) ) {
												off_stack = TRUE; // probably was offstack too
											} else if( revive->failed ) {
												return Undefined( revive->isolate );
											} else {

												revive->isolate->ThrowException( Exception::TypeError(
													String::NewFromUtf8( revive->isolate, TranslateText( "bad path specified with reference" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
												//#ifdef DEBUG_REVIVAL_CALLBACKS
												lprintf( "(5)Error at high level parse - throw it to JS..." );
												//#endif
												revive->failed = TRUE;
												return Undefined( revive->isolate );
											}
										}
									}
									// no stack at all means nothing is open above us, which is the
									// same situation as having walked past its top.
									if( !revive->reviveStack || idx >= revive->reviveStack->Top || (off_stack) /*|| ( member->object != refObj )*/ ) {
										if( getRefField( revive, refObj, pathval, pathVal, &val_temp ) ) {
#ifdef DEBUG_REFERENCE_FOLLOW
											lprintf ( "object already has path, use that." );
#endif
											off_stack = TRUE;
										} else if( revive->failed ) {
											return Undefined( revive->isolate );
										} else {
#ifdef DEBUG_REFERENCE_FOLLOW
											lprintf( "This fell off the stack, am assuming it's the current reference object..." );
#endif
											val_temp = revive->refObject;
											off_stack = FALSE;
										}
									} 
								}
							}
							LogObject( val_temp );
							refValue = val_temp;
							if( val_temp->IsObject() ) {
								refObj = val_temp.As<Object>();
#ifdef DEBUG_REFERENCE_FOLLOW
								{
									MaybeLocal<String> mbString = refObj->ToString( revive->context );
									String::Utf8Value tmp( USE_ISOLATE( revive->isolate ) mbString.ToLocalChecked() );
									const char* tmp2 = *tmp;
									if( tmp2[0] == 0 ) DebugBreak();
									lprintf( "Changed to new object: %s", *tmp );
									if( !mbString.IsEmpty() ) {
										String::Utf8Value tmp( USE_ISOLATE( revive->isolate ) mbString.ToLocalChecked() );
										//if( StrCmp( *tmp, "[object Object]" ) == 0 )DebugBreak();
										lprintf( "Array member is : %s", *tmp );
									}
								}
#endif
							}  else if( ( idx + 1 ) < pathCount ) {
								// only a fault when there is more path to walk; landing on a
								// plain value at the end is the whole point of the reference.
								revive->isolate->ThrowException( Exception::TypeError(
									String::NewFromUtf8( revive->isolate, TranslateText( "Expected an object reference but path lookup failed" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
//#ifdef DEBUG_REVIVAL_CALLBACKS
								lprintf( "(6)Error at high level parse - throw it to JS..." );
//#endif
								revive->failed = TRUE;
								return Undefined( revive->isolate );
							}
						}
						//lprintf( "%d %s", pathVal->value_type, pathVal->string );
					}
					// The walk found where the reference points, but "where" is not the
					// same question as "what".  If it landed on a container that is still
					// being built, the value sitting there now is an accumulator whose
					// revive has not run -- and that revive may return a different object,
					// leaving this slot holding something that is about to stop being the
					// answer.  Hand back a placeholder and settle it in a second pass,
					// once the document is complete and every identity is final.
					if( isStillOpen( revive, refValue ) )
						result = deferReference( revive, val->contains );
					else
						result = refValue;
				}
				break;
			default:
				result = Undefined( revive->isolate );
			}
		}
		else {
			lprintf( "Parser faulted; should never have a uninitilized value." );
			result = Undefined( revive->isolate );
		}
		break;
	case JSOX_VALUE_NULL:
		result = Null( revive->isolate );
		break;
	case JSOX_VALUE_TRUE:
		result = True( revive->isolate );
		break;
	case JSOX_VALUE_FALSE:
		result = False( revive->isolate );
		break;
	case JSOX_VALUE_EMPTY:
		result = Undefined(revive->isolate);
		break;
	case JSOX_VALUE_ARRAY:
		fieldCb = revive->fieldCb;
		result = getArray( revive, val );
		if( !result->IsUndefined() ) {

		if(0) {
	case JSOX_VALUE_STRING:
			fieldCb = revive->fieldCb;
			result = String::NewFromUtf8( revive->isolate, val->string, MODE, (int)val->stringLen ).ToLocalChecked();
		}
		if( val->className ) {
			MaybeLocal<Value> valmethod;
			Local<Function> protoCon;
			Local<Function> cb;
			Local<String> className = String::NewFromUtf8( revive->isolate, val->className, v8::NewStringType::kNormal, (int)val->classNameLen ).ToLocalChecked();
#ifdef DEBUG_REVIVAL_CALLBACKS
			lprintf( "Class name is what? %.*s", (int)val->classNameLen, val->className );
#endif
			if( revive->parser && !revive->parser->promiseFromPrototypeMap.IsEmpty() ) {
				valmethod = revive->parser->promiseFromPrototypeMap.Get( revive->isolate )->
					Get( revive->context, className );
					//lprintf( "method1? %d", valmethod.IsEmpty());
				if( !valmethod.IsEmpty() && !valmethod.ToLocalChecked()->IsUndefined() ) {
					Local<Value> args[] = { result };
					cb = valmethod.ToLocalChecked().As<Function>();
					result = cb->Call( revive->context, revive->_this, 1, args ).ToLocalChecked();
					LogObject( result );
					if( result.IsEmpty() ) {
						return Null( revive->isolate );
					}
#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "Result should still get pushed?" );
#endif
				}
				//lprintf( "Maybe it wasn't found? %d", valmethod.IsEmpty() );
			}
			{
				if( revive->parser && ( valmethod.IsEmpty() || (valmethod.ToLocalChecked()->IsUndefined()) ) && !revive->parser->fromPrototypeMap.IsEmpty() ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "method2?");
#endif
					valmethod = revive->parser->fromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );

					if( !valmethod.IsEmpty() && !valmethod.ToLocalChecked()->IsUndefined() ){
#ifdef DEBUG_REVIVAL_CALLBACKS
						lprintf( "ya... method2." );
#endif
						Local<Object> protoDef;
						protoDef = valmethod.ToLocalChecked().As<Object>();
						//lprintf( "valMethod is an object though...");
						Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "protoCon" ) ).ToLocalChecked();
						Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "cb" ) ).ToLocalChecked();
						protoCon = p.As<Function>();
						cb = f.As<Function>();
						//cb = valmethod.ToLocalChecked().As<Function>();
					}
				}
				if( valmethod.IsEmpty() || (valmethod.ToLocalChecked()->IsUndefined()) ) {
					valmethod = c->fromPrototypeMap.Get( revive->isolate )->Get( revive->context, className );

#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "method3? %d %d", valmethod.IsEmpty(), valmethod.ToLocalChecked()->IsUndefined()  );
#endif
					if( !valmethod.IsEmpty() && !valmethod.ToLocalChecked()->IsUndefined() ){
#ifdef DEBUG_REVIVAL_CALLBACKS
						lprintf( "ya... method3..." );
#endif
						Local<Object> protoDef;
						protoDef = valmethod.ToLocalChecked().As<Object>();
						//lprintf( "valMethod is an object though...");
						Local<Value> p = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "protoCon" ) ).ToLocalChecked();
						Local<Value> f = protoDef->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "cb" ) ).ToLocalChecked();
						protoCon = p.As<Function>();
						cb = f.As<Function>();
					}
				}
#ifdef DEBUG_REVIVAL_CALLBACKS
				lprintf( "Check protocon: %d %d", !protoCon.IsEmpty(), !protoCon.IsEmpty()?protoCon->IsFunction():0 );
#endif
				if( !protoCon.IsEmpty() && protoCon->IsFunction() ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "method4 constructor passresing associatiated string?");
#endif
					if( val->value_type == JSOX_VALUE_STRING ) {
						// `Tag"payload"` with a registered type: the constructor is always handed
						// the payload, so a class that consumes it (RegExp, a reference type that
						// resolves an id) is built from it.  The reviver is then called on that
						// instance with no field and the payload as the value -- the same final
						// revive call `Tag{...}` gets -- so a class whose constructor ignores its
						// argument still sees the string, and the reviver may keep `this` or return
						// a replacement.  (Same contract as lib/jsox.mjs in the jsox package.)
						Local<Value> payload = result;
						Local<Value> args[] = { payload };
						MaybeLocal<Object> mo = protoCon.As<Function>()->NewInstance( revive->context, 1, args );
						if( !mo.IsEmpty() ) {
							result = mo.ToLocalChecked();
							LogObject( result );
						}
						else
							lprintf( "Constructor threw exception: %.*s", (int)val->classNameLen, val->className );
						if( !cb.IsEmpty() && cb->IsFunction() ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
							lprintf( "method4a?");
#endif
							Local<Value> cbArgs[] = { Undefined( revive->isolate ), payload };
							MaybeLocal<Value> mv = cb->Call( revive->context, result, 2, cbArgs );
							if( !mv.IsEmpty() && !mv.ToLocalChecked()->IsUndefined() )
								result = mv.ToLocalChecked();
							LogObject( result );
						}
					}
				}
				else
					if( val->value_type == JSOX_VALUE_STRING )
						// this is done when this returns.
						if( !fieldCb.IsEmpty() && fieldCb->IsFunction() ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
							lprintf( "method4z?");
#endif
							//Local<Value> args[] = { result };
							MaybeLocal<Value> mv = fieldCb->Call( revive->context, result, 0, NULL );
							if( !mv.IsEmpty() )
								result = mv.ToLocalChecked();
							LogObject( result );

						}

			}
		}
		}
		break;
	case JSOX_VALUE_NUMBER:
		if( val->float_result )
			result = Number::New( revive->isolate, val->result_d );
		else
			result = Number::New( revive->isolate, (double)val->result_n );
		break;
	case JSOX_VALUE_OBJECT:
		result = getObject( revive, val );
		break;
	case JSOX_VALUE_NEG_NAN:
		result = Number::New(revive->isolate, -NAN);
		break;
	case JSOX_VALUE_NAN:
		result = Number::New(revive->isolate, NAN);
		break;
	case JSOX_VALUE_NEG_INFINITY:
		result = Number::New(revive->isolate, -INFINITY);
		break;
	case JSOX_VALUE_INFINITY:
		result = Number::New(revive->isolate, INFINITY);
		break;
	case JSOX_VALUE_BIGINT:
		{
		// The value comes over as text and is compiled, there being no integer here
		// wide enough to hold it.  Every step of that can fail, and each one used to
		// end in ToLocalChecked(): text V8 would not accept aborted the whole process
		// -- "FATAL ERROR: v8::ToLocalChecked Empty MaybeLocal" -- instead of raising
		// anything a caller could catch.  `[5n]` did exactly that, because the length
		// handed in counted the terminating nul and "5n " is not a BigInt literal
		// (fixed in the parser as well).  Parsing a document must not be able to take
		// the process down, whatever the document says, so each step is checked and
		// the failure is reported as an error on the parse.
		v8::TryCatch tc( revive->isolate );
		MaybeLocal<String> mbSource = String::NewFromUtf8( revive->isolate, val->string, NewStringType::kNormal, (int)val->stringLen );
		Local<String> source;
		MaybeLocal<Script> mbScript;
		Local<Value> bigValue;
		if( mbSource.ToLocal( &source ) )
			mbScript = Script::Compile( revive->context, source
#if ( V8_MAJOR_VERSION >= 13 || ( V8_MAJOR_VERSION == 12 && V8_MINOR_VERSION >= 9 ) )
				, new ScriptOrigin(String::NewFromUtf8Literal(revive->isolate, "BigIntFormatter")));
#elif ( NODE_MAJOR_VERSION >= 16 )
				, new ScriptOrigin( revive->isolate, String::NewFromUtf8Literal( revive->isolate, "BigIntFormatter" ) ) );
#else
				, new ScriptOrigin( String::NewFromUtf8Literal( revive->isolate, "BigIntFormatter" ) ) );
#endif
		if( !mbScript.ToLocal( &script ) || !script->Run( revive->context ).ToLocal( &bigValue ) ) {
			if( tc.HasCaught() ) tc.ReThrow();
			else revive->isolate->ThrowException( Exception::Error( String::NewFromUtf8( revive->isolate
				, TranslateText( "Bad BigInt value in document" )
				, v8::NewStringType::kNormal ).ToLocalChecked() ) );
			revive->failed = TRUE;
			return Undefined( revive->isolate );
		}
		result = bigValue;
		//result = BigInt::New( revive->isolate, 0 );
		}
		break;
	case JSOX_VALUE_DATE:
		{
			class constructorSet* c = getConstructors( revive->isolate );
			char* dot = StrChr( val->string, '.' );
			char numdigits[16];
			int digit = 0;
			int nsVal = 0;
			if( dot ) {
				dot++;
				while( digit < 3 && dot[0] >= '0' && dot[0] <= '9' ) {
					dot++;
					digit++;
				}
				digit = 0;
				while( dot[0] >= '0' && dot[0] <= '9' && digit < 6 ) {
					// only have space for millions...
					numdigits[digit++] = (dot++)[0];
				}
				
				if( digit < 6 ) {
					numdigits[digit] = 0;
					nsVal = atoi( numdigits );
					while( digit < 6 ) {
						digit++; nsVal *= 10;
					}
				} else {
					numdigits[6] = 0;
					nsVal = atoi( numdigits );
				}
			}
			// val->string.matches( /\.( \d{ 6 }) / ) ) {
			Local<Value> argv[2] = { String::NewFromUtf8( revive->isolate, val->string, NewStringType::kNormal, (int)val->stringLen ).ToLocalChecked()
					, Number::New( revive->isolate, nsVal ) };
			Local<Object> tmpResult;
			if( nsVal )
				tmpResult = c->dateNsCons.Get( revive->isolate )->NewInstance( revive->context, 2, argv ).ToLocalChecked();
			else 
				tmpResult = c->dateCons.Get( revive->isolate )->NewInstance( revive->context, 1, argv ).ToLocalChecked();
		
#if 0
			MaybeLocal<Value> valid = tmpResult->Get( revive->context, String::NewFromUtf8Literal( revive->isolate, "getTime" ) );
			if( !valid.IsEmpty() ) {
				Local<Function> getTime = valid.ToLocalChecked().As<Function>();
				MaybeLocal<Value> timeVal = getTime->Call( revive->context, tmpResult, 0, NULL );
				Maybe<double> d = timeVal.ToLocalChecked()->NumberValue( revive->context );
				double dval;
				if( isnan(dval = d.FromMaybe( NAN ) ) ) {
					revive->isolate->ThrowException( Exception::TypeError(
						String::NewFromUtf8( revive->isolate, TranslateText( "Bad Number Conversion" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
//#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "(8)Error at high level parse - throw it to JS..." );
//#endif
					revive->failed = TRUE;
				}
			}
			result = tmpResult.As<Value>();
#endif
			result = tmpResult;
		}
		break;
	}
	if( revive->revive && !revive->fieldName.IsEmpty() ) {
		Local<Value> args[2] = { revive->fieldName, result };
		MaybeLocal<Value> r = revive->reviver->Call( revive->context, revive->_this, 2, args );
		if( !r.IsEmpty() )
			result = r.ToLocalChecked();
		LogObject( result );
	}
	return result;
}
// An object or array written as an object key -- `map{{id:1}:x}`, `map{[1,2]:x}`.
// The parser hands such a key up as the text it found, with bNameIsComplex set,
// because nothing about the characters says whether `{id:1}` was a key written as
// an object or a quoted field name spelled out of those same characters.  The
// text is a complete JSOX document, so it is parsed as one here and the value it
// yields becomes the key.
//
// A fresh parse state is used, not the document's own: a key is resolved during
// revival, after the outer document's values have been taken out of its state,
// and re-entering that state would clear what is still being walked.  So a tag
// defined in the enclosing document is not in scope inside a key -- the same
// limitation the JS implementation has, which parses a key with a pooled parser
// of its own.
static Local<Value> parseComplexName( struct reviver_data *revive, struct jsox_value_container *val ) {
	struct reviver_data sub;
	struct reviver_data *outerReviver;
	struct jsox_parse_state *keyState;
	Local<Value> key;

	sub.isolate = revive->isolate;
	sub.context = revive->context;
	sub.parser = revive->parser;
	sub.revive = FALSE;

	// ParseJSOX hangs the reviver it is given off the parser for the duration;
	// the one being unwound has to be put back afterwards.
	outerReviver = revive->parser->currentReviver;
	keyState = jsox_begin_parse();
	key = ParseJSOX( val->name, val->nameLen, &sub, keyState );
	jsox_parse_dispose_state( &keyState );
	revive->parser->currentReviver = outerReviver;

	if( sub.failed ) {
		// ParseJSOX has already thrown for the key; nothing further is owed
		revive->failed = TRUE;
		revive->needsThrow = FALSE;
		return Undefined( revive->isolate );
	}
	return key;
}

static void buildObject( PNVDATALIST msg_data, Local<Object> o, struct reviver_data *revive ) {
	Isolate* isolate = revive->isolate;
	Local<Context> context = revive->context;
	struct jsox_value_container *val;
	Local<Value> sub_v;
	INDEX idx;
	int index = 0;
	int currentIndex;
	Local<Value> priorRefField = revive->fieldName;
	Local<Object> priorRefObject = revive->refObject;
	if( revive->failed ) {
		lprintf( "Stopping build, revival already failed.");
		return;
	}
	//if (isolate.has_scheduled_exception()) {

	//}
	revive->refObject = o;
	//lprintf( "... ENTER BUILD OBJECT" );
	Local<Function> cb = revive->fieldCb;

	DATA_FORALL( msg_data, idx, struct jsox_value_container*, val )
	{
		Local<Value> sub_o_orig;
#ifdef DEBUG_REFERENCE_FOLLOW
		lprintf( "value name is : %d %.*s", val->value_type, (int)val->nameLen, val->name ? val->name : "(NULL)" );
#endif
		if( val->name ) {
			if( val->bNameIsComplex ) {
				// Only a type whose reviver takes a key can hold one.  A plain object has
				// nowhere to put an object: it would turn the key into '[object Object]',
				// which is the behaviour this syntax exists to replace, and two different
				// keys would collide there silently.
				if( cb.IsEmpty() ) {
					revive->isolate->ThrowException( Exception::TypeError(
						String::NewFromUtf8( revive->isolate
						                   , TranslateText( "an object or array key needs a type that accepts one, as `map` does" )
						                   , v8::NewStringType::kNormal ).ToLocalChecked() ) );
					revive->failed = TRUE;
					revive->needsThrow = FALSE;
					return;
				}
				revive->fieldName = parseComplexName( revive, val );
				if( revive->failed ) return;
			}
			else
				revive->fieldName = String::NewFromUtf8( revive->isolate, val->name, MODE, (int)val->nameLen ).ToLocalChecked();
		}
		else
			revive->fieldName = Number::New( isolate, currentIndex = index++ );
		switch( val->value_type ) {
		case JSOX_VALUE_EMPTY: // only occurs in arrays...
			SETN( o, currentIndex, Undefined(isolate) );
			o->Delete( revive->context, currentIndex );
			break;
		default:
#ifdef DEBUG_REVIVAL_CALLBACKS
			lprintf( "Should be issuing a revive callback with a fieldname %d", val->value_type );
#endif
			if( !cb.IsEmpty() ) {
				Local<Value> args[] = { revive->fieldName, makeValue( val, revive ) };
				if (revive->failed) return;
				// use the custom reviver to assign the field.
#ifdef DEBUG_REVIVAL_CALLBACKS
				lprintf( "Call reviver here with something...%d", val->value_type );
#endif
				if (args[1]->IsUndefined()) {
					lprintf("Reference failed to resolve?");
					return;
				}
				MaybeLocal<Value> newObj = cb->Call( revive->context, o, 2, args );
				if( !newObj.IsEmpty() ) {
					Local<Value> zObj = newObj.ToLocalChecked();
					LogObject( zObj );
					if (zObj->IsObject()) {
						sub_v = zObj;
					}
					if( !zObj->IsUndefined() ) {
						if( val->name )
							setParsedField( o, isolate, context, revive->fieldName, zObj );
						else
							SETN( o, currentIndex, zObj );
					}
				}
				else {
					lprintf( "Callback threw an error" );
				}

			} else {
				Local<Value> tmp = makeValue( val, revive );
#if defined( DEBUG_REFERENCE_FOLLOW ) || defined( DEBUG_REVIVAL_CALLBACKS )
				if( val->name )
					lprintf( "set value to fieldname: %.*s", (int)val->nameLen, val->name );
				else
					lprintf( "set value to index: %d", currentIndex );
				
#endif
				if( val->value_type == JSOX_VALUE_UNDEFINED || !tmp->IsUndefined() ) {
					setParsedField( o, isolate, revive->context, revive->fieldName, tmp );
				}
			}
			break;
		case JSOX_VALUE_ARRAY:
			sub_v = getArray( revive, val );
			if (revive->failed) return;
			if( !cb.IsEmpty() ) {
				// getArray() hands back the array still empty; its elements are filled in
				// below, so whatever ends up in the container has to be this same array.
				Local<Value> accumulator = sub_v;
				Local<Value> args[] = { revive->fieldName
				                      , sub_v };
				// use the custom reviver to assign the field.
#ifdef DEBUG_REVIVAL_CALLBACKS
				lprintf( "Calling revive function.. in Array for something?" );
#endif
				MaybeLocal<Value> newObj = cb->Call( revive->context, o, 2, args );
				if( !newObj.IsEmpty() ) {
					sub_v = newObj.ToLocalChecked();
					LogObject( sub_v );

					if( !sub_v->IsUndefined() )
						setParsedField( o, isolate, revive->context, revive->fieldName, newObj.ToLocalChecked() );
					else
						// undefined means the callback filed the value itself, so the array it
						// was handed is still the one to fill.  This used to read the value
						// back out of `o` by field name, which only works when `o` is a plain
						// object: a Map entry is not a property, so the read came back
						// undefined, the elements were filled into nothing, and
						// `map{x:[7,8]}` revived as `Map(1) { 'x' => [] }`.
						sub_v = accumulator;
				}
				else {
					isolate->ThrowException( Exception::Error(
					        localString( isolate, TranslateText( "Already pending exception?" ) ) ) );
//#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "(9)Error at high level parse - throw it to JS..." );
//#endif
					revive->failed = TRUE;
				}

#ifdef DEBUG_REFERENCE_FOLLOW
				lprintf( "called callback to set array value %.*s", (int)val->nameLen, val->name );
#endif
			}
			else {
				setParsedField( o, isolate, revive->context, revive->fieldName, sub_v );
			}
#ifdef DEBUG_REVIVAL_CALLBACKS
			lprintf( "to build subobject( array ) isUndefined?...%d", o.IsEmpty()?0:o->IsUndefined() );
#endif
			struct reviveStackMember* member;member = new struct reviveStackMember();
			member->object = sub_v;
			if( val->name ) {
				member->isArray = false;
				member->fieldName = revive->fieldName;
				member->name = val->name;
				member->nameLen = val->nameLen;
			} else {
				member->isArray = true;
				member->index = currentIndex;
			}
			PushLink( &revive->reviveStack, member );

			if( !revive->fieldCb.IsEmpty() )
			{
				Local<Function> save = revive->fieldCb;
				revive->fieldCb.Clear();
				lprintf( "Cleared callback (FOR ARRAY)" );
				if( sub_v->IsObject() )
					buildObject( val->contains, sub_v.As<Object>(), revive );
				else
					lprintf( "current container is not an object, cannot build sub-object into it" );
				revive->fieldCb = save;
				sub_o_orig = sub_v;
			}else{
				if( sub_v->IsObject() ) {
					// this isn't assigned yet....
					buildObject( val->contains, sub_v.As<Object>(), revive );
				}
				sub_o_orig = sub_v;
			}
			delete (struct reviveStackMember*)PopLink( &revive->reviveStack );

			if( revive->failed ) {
				lprintf( "Revival is already failed..." );
			}
			// this is the call, 1 time after an object completes, with NULL arguments
			// this allows a flush/entire substituion of the 'this' object.

			if( !revive->fieldCb.IsEmpty() && revive->fieldCb->IsFunction() ) {
				//lprintf( "Call with null parameters here?" );
				sub_v = revive->fieldCb->Call( revive->context, sub_v, 0, NULL ).ToLocalChecked();
				LogObject( sub_v );

			}

			if( revive->revive ) {
				Local<Value> args[2] = { revive->fieldName, sub_v };
				sub_v = revive->reviver->Call( revive->context, revive->_this, 2, args ).ToLocalChecked();
				LogObject( sub_v );

			}

			if( sub_v != sub_o_orig ) {
				if( !cb.IsEmpty() ) {

					MaybeLocal<Value> newObj;
#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "Call field callback..." );
#endif
					if( val->name ) {
						// revive->fieldName is this value's key, worked out above and held
						// across the nested build; rebuilding it from the text here would
						// hand a complex key to the reviver as a string
						Local<Value> args[] = { revive->fieldName, sub_v };
						// use the custom reviver to assign the field.
						newObj = cb->Call( revive->context, o, 2, args );
						LogObject( newObj.ToLocalChecked() );

					}
					else {
						Local<Value> args[] = { Number::New(revive->isolate, 0), sub_v };
						// use the custom reviver to assign the field.
						newObj = cb->Call( revive->context, o, 2, args );
						LogObject( newObj.ToLocalChecked() );

					}
					if( !newObj.IsEmpty() ) {
						//lprintf( "This didn't auto set..." );
						sub_v = newObj.ToLocalChecked();

						if( !sub_v->IsUndefined() ) {
							if( val->name )
								setParsedField( o, isolate, context, revive->fieldName, sub_v );
							else
								SETN( o, currentIndex, sub_v );
						}
					}
				}
				else if( val->name ) {
					setParsedField( o, isolate, context, revive->fieldName, sub_v );
				}
				else {
					SETN( o, currentIndex, sub_v );
				}
			}
			break;
		case JSOX_VALUE_OBJECT:
			{
				//lprintf( "Setting CB callback(Object)?", revive->fieldCb.IsEmpty() );
				//cb = revive->fieldCb; // used again later in a loop
				// fieldCb is set in getObject to the new class value
				// so we need to save what the current is in CB.
				// it should already be in CB?

				// this will change cb potentially.
				sub_v = getObject( revive, val );
				{
					struct reviveStackMember* member; member = new struct reviveStackMember();
					member->object = sub_v;
					if( val->name ) {
						member->isArray = false;
						member->fieldName = revive->fieldName;
						member->name = val->name;
						member->nameLen = val->nameLen;
					} else {
						member->isArray = true;
						member->index = currentIndex;
					}
					PushLink( &revive->reviveStack, member );
				}
				Local<Function> finalCb = revive->fieldCb;

				if( sub_v->IsObject() )
					buildObject( val->contains, sub_v.As<Object>(), revive );
				else
					lprintf( "Failed to build sub object, current value is not an object" ); // should not happen.

				delete (struct reviveStackMember*)PopLink( &revive->reviveStack );
#ifdef DEBUG_REVIVAL_CALLBACKS
				if( revive->failed ) {
					lprintf( "Revival is already failed..." );
				}
#endif
#if 0
				// this uses old callback instead of new one.
				if( !cb.IsEmpty() ) {
					// expect the callback to set the field.
					Local<Value> args[] = { revive->fieldName, sub_v };
					lprintf( "Dispatch a thing:" );
					MaybeLocal<Value> result = cb->Call( revive->context, o, 2, args );
					if (!result.IsEmpty()) {
						if (!result.ToLocalChecked()->IsUndefined()) {
							sub_v = result.ToLocalChecked();
						}
					}
					else {
						lprintf("Excception from call.");
					}
#if defined( DEBUG_REFERENCE_FOLLOW ) || defined( DEBUG_REVIVAL_CALLBACKS )
					lprintf( "called callback to set object value %.*s", (int)val->nameLen, val->name );
#endif
				}
				else { 
#if defined( DEBUG_REFERENCE_FOLLOW ) || defined( DEBUG_REVIVAL_CALLBACKS )
					if( val->name )
						lprintf( "Set object value %.*s:", (int)val->nameLen, val->name );
					else
						lprintf( "set value to index: %d", currentIndex );
#endif
					setParsedField( o, isolate, context, revive->fieldName, sub_v );
				}
#endif
#ifdef DEBUG_REVIVAL_CALLBACKS
				lprintf( "OLD BUILD3?" );
#endif
				sub_o_orig = sub_v;
				// this is the call, 1 time after an object completes, with NULL arguments
				// this allows a flush/entire substituion of the 'this' object.
				if( !finalCb.IsEmpty() ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "Revive with empty parameters here" );
#endif
					MaybeLocal<Value> r = finalCb->Call( revive->context, sub_v, 0, NULL );
					if( !r.IsEmpty() ) {
						sub_v = r.ToLocalChecked();
						// There was a `pdlSubsts` pass here that repointed slots which had
						// captured this object before its revive replaced it.  It is gone for
						// two reasons.  It targeted the wrong list -- this object's own stack
						// member was popped and deleted just above, so PeekLink returned the
						// *enclosing* member and wrote this object's value into slots that had
						// captured the enclosing one.  `{outer:A{a:ref["outer"],b:B{...},c:3}}`
						// came out with `outer.a` holding the B.  And it is now redundant: a
						// reference that lands on a still-open object defers, and
						// resolveDeferredRefs() repoints it from the finished document, where
						// every identity is final.  Keeping a second, earlier mechanism that
						// writes a different answer into the same slot could only race it.
					} else {
//#ifdef DEBUG_REVIVAL_CALLBACKS
						lprintf( "Callback threw an exception" );
//#endif
						revive->failed = true;
					}
				}

#ifdef DEBUG_SET_FIELDCB
				lprintf( "Set protocon callback as field cb" );
#endif
				revive->fieldCb = cb; // restore fieldCb for remainder of this object's fields.

				{
					if( !cb.IsEmpty() ) {
						Local<Value> args[] = { revive->fieldName, sub_v };
						// use the custom reviver to assign the field.
#ifdef DEBUG_REVIVAL_CALLBACKS
						lprintf( "This finally sets the built value to the object" );
#endif
						MaybeLocal<Value> r = cb->Call(revive->context, o, 2, args);
						if (r.IsEmpty()) {
//#ifdef DEBUG_REVIVAL_CALLBACKS
							lprintf("Callback threw an exception");
//#endif
							revive->failed = true;
						} else
							sub_v = r.ToLocalChecked();
					}
				}

				if( revive->revive ) {
					Local<Value> args[2] = { revive->fieldName, sub_v };
					MaybeLocal<Value> r = revive->reviver->Call( revive->context, revive->_this, 2, args );
					if( !r.IsEmpty() )
						sub_v = r.ToLocalChecked();
					else {
//#ifdef DEBUG_REVIVAL_CALLBACKS
						lprintf( "Callback threw an exception" );
//#endif
						revive->failed = true;
					}
				}
				if( revive->failed )
					return;
				if( !sub_v->IsUndefined() ) {
					if( val->name ) {
						setParsedField( o, isolate, context, revive->fieldName, sub_v );
					}
					else {
						SETN( o, currentIndex, sub_v );
					}
				}
			}
			break;
		}
	}
	//lprintf( "isUndefined?...%d", o.IsEmpty()?0:o->IsUndefined() );
	revive->fieldName = priorRefField;
	revive->refObject = priorRefObject;
}

// ---- deferred references -------------------------------------------------------
//
// A reference names a path from the document root, so once the document is complete
// every one of them resolves by plain traversal, with nothing to guess about.  The
// only references that need to wait are the ones that pointed at a container which
// had not been revived yet: what sits in that slot during the build is an accumulator,
// and the revive may hand back a different object entirely.  Those get a placeholder
// and are settled here, after the root's identity is final.

// Read one named step of a reference path.  FALSE means the path has nothing there;
// revive->failed is also set if reading it threw.
//
// The path came out of the document, so it must not lead out of the document's own data:
// `{a:{},b:ref["a","constructor","prototype"]}` used to hand back the live
// Object.prototype, and whoever wrote into `b` wrote into every object there is.  A
// document's own field of any name is data.  What is inherited is refused when it is one
// of the two names that lead to a prototype, or a function (`ref["a","push"]`).  Other
// inherited names still resolve, because a class may keep a field behind an accessor on
// its prototype, and stringify() writes references through those.
static LOGICAL getRefField( struct reviver_data* revive, Local<Object> o, Local<String> key
	, struct jsox_value_container* pathVal, Local<Value>* out ) {
	if( !o->Has( revive->context, key ).FromMaybe( false ) ) return FALSE;
	const bool own = o->HasOwnProperty( revive->context, key ).FromMaybe( false );
	if( !own
	    && ( ( pathVal->stringLen == 9 && MemCmp( pathVal->string, "__proto__", 9 ) == 0 )
	      || ( pathVal->stringLen == 11 && MemCmp( pathVal->string, "constructor", 11 ) == 0 ) ) )
		return FALSE;
	Local<Value> v;
	if( !o->Get( revive->context, key ).ToLocal( &v ) ) {
		revive->failed = TRUE; // an accessor threw; its exception is already pending.
		return FALSE;
	}
	if( !own && v->IsFunction() ) return FALSE;
	*out = v;
	return TRUE;
}

// Is this value one of the containers currently being filled?  That is the accumulator
// being filled right now, plus every enclosing container saved on the revive stack,
// plus the root -- which is never a stack entry, because nothing is pushed for it.
static LOGICAL isStillOpen( struct reviver_data* revive, Local<Value> obj ) {
	if( obj.IsEmpty() || !obj->IsObject() ) return FALSE;
	if( !revive->rootObject.IsEmpty() && obj->SameValue( revive->rootObject ) ) return TRUE;
	if( !revive->refObject.IsEmpty() && obj->SameValue( revive->refObject ) ) return TRUE;
	if( revive->reviveStack ) {
		INDEX n;
		for( n = 0; n < revive->reviveStack->Top; n++ ) {
			struct reviveStackMember* member = (struct reviveStackMember*)PeekLinkEx( &revive->reviveStack, n );
			if( member && !member->object.IsEmpty() && obj->SameValue( member->object ) )
				return TRUE;
		}
	}
	return FALSE;
}

static Local<Value> deferReference( struct reviver_data* revive, PNVDATALIST path ) {
	struct deferredRef d;
	if( !revive->pdlDeferred )
		revive->pdlDeferred = CreateDataList( sizeof( struct deferredRef ) );
	// borrowed from the parse tree, which is disposed only after the conversion returns
	d.path = path;
	// a fresh object nothing else can name, so identity alone marks the slot
	d.placeholder = Object::New( revive->isolate );
	d.owner = revive->refObject;
	d.state = 0;
	AddDataItem( &revive->pdlDeferred, &d );
	return d.placeholder;
}

// Which deferred reference is this value the placeholder for?  INVALID_INDEX if none.
static INDEX findPlaceholder( struct reviver_data* revive, Local<Value> v ) {
	INDEX idx;
	struct deferredRef* d;
	if( v.IsEmpty() || !v->IsObject() || !revive->pdlDeferred ) return INVALID_INDEX;
	DATA_FORALL( revive->pdlDeferred, idx, struct deferredRef*, d )
		if( v->SameValue( d->placeholder ) ) return idx;
	return INVALID_INDEX;
}

static Local<Value> resolveDeferredOne( struct reviver_data* revive, Local<Value> root, INDEX which );

// A path may pass through a slot that is itself a pending reference, so step through
// any placeholder before continuing the walk.
static Local<Value> derefDeferred( struct reviver_data* revive, Local<Value> root, Local<Value> v ) {
	INDEX which = findPlaceholder( revive, v );
	if( which == INVALID_INDEX ) return v;
	return resolveDeferredOne( revive, root, which );
}

static void failReference( struct reviver_data* revive, const char* text ) {
	revive->isolate->ThrowException( Exception::Error( String::NewFromUtf8( revive->isolate
		, TranslateText( text ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
	revive->failed = TRUE;
}

static Local<Value> resolveDeferredOne( struct reviver_data* revive, Local<Value> root, INDEX which ) {
	// `d` points into the list's storage and is held across the recursion below.  That is
	// safe only because nothing adds to the list once the build is over -- deferral only
	// happens while parsing.  If that ever changes, re-fetch after recursing.
	struct deferredRef* d = (struct deferredRef*)GetDataItem( &revive->pdlDeferred, which );
	if( d->state == 2 ) return d->resolved;
	if( d->state == 1 ) {
		failReference( revive, "Reference path is circular through other references" );
		return Undefined( revive->isolate );
	}
	d->state = 1;

	Local<Value> at = derefDeferred( revive, root, root );
	INDEX idx;
	struct jsox_value_container* pathVal;
	DATA_FORALL( d->path, idx, struct jsox_value_container*, pathVal ) {
		if( revive->failed ) return Undefined( revive->isolate );
		if( at.IsEmpty() || !at->IsObject() ) {
			failReference( revive, "Reference did not resolve; path steps into a value that is not a container" );
			return Undefined( revive->isolate );
		}
		Local<Object> o = at.As<Object>();
		MaybeLocal<Value> next;
		if( pathVal->value_type == JSOX_VALUE_NUMBER )
			next = o->Get( revive->context, (uint32_t)pathVal->result_n );
		else {
			Local<String> key = String::NewFromUtf8( revive->isolate, pathVal->string
				, NewStringType::kNormal, (int)pathVal->stringLen ).ToLocalChecked();
			if( o->IsMap() ) {
				Local<Value> getter = o->Get( revive->context, localStringExternal( revive->isolate, "get" ) ).ToLocalChecked();
				Local<Value> args[] = { key };
				next = getter.As<Function>()->Call( revive->context, o, 1, args );
			}
			else {
				Local<Value> field;
				if( !getRefField( revive, o, key, pathVal, &field ) ) {
					if( !revive->failed )
						failReference( revive, "bad path specified with reference" );
					return Undefined( revive->isolate );
				}
				next = field;
			}
		}
		if( next.IsEmpty() ) {
			failReference( revive, "bad path specified with reference" );
			return Undefined( revive->isolate );
		}
		at = derefDeferred( revive, root, next.ToLocalChecked() );
	}
	if( revive->failed ) return Undefined( revive->isolate );
	if( at.IsEmpty() || at->IsUndefined() ) {
		failReference( revive, "bad path specified with reference" );
		return Undefined( revive->isolate );
	}
	d->state = 2;
	d->resolved = at;
	return at;
}

// Write each resolved value back wherever its placeholder was stored.  `seen` keeps
// this terminating on exactly the cycles these references exist to create.
static void substituteDeferred( struct reviver_data* revive, Local<Value> node, Local<Set> seen ) {
	if( node.IsEmpty() || !node->IsObject() ) return;
	Local<Object> o = node.As<Object>();
	if( seen->Has( revive->context, o ).FromMaybe( false ) ) return;
	if( seen->Add( revive->context, o ).IsEmpty() ) return;

	// A Map's entries are not properties, so the property walk below went straight past
	// them -- and `map`'s `from` handler stores a field with set(), which is exactly
	// where a placeholder lands when a Map entry holds the reference.  `map{self:ref[]}`
	// handed back the placeholder object itself (#30).  AsArray() is a snapshot
	// (key, value, key, value, ...), so writing back while walking it is safe.
	if( o->IsMap() ) {
		Local<Map> m = o.As<Map>();
		Local<Array> entries = m->AsArray();
		uint32_t i, entryCount = entries->Length();
		for( i = 0; ( i + 1 ) < entryCount; i += 2 ) {
			MaybeLocal<Value> mEntryKey = entries->Get( revive->context, i );
			MaybeLocal<Value> mEntryVal = entries->Get( revive->context, i + 1 );
			if( mEntryKey.IsEmpty() || mEntryVal.IsEmpty() ) { revive->failed = TRUE; return; }
			Local<Value> entryKey = mEntryKey.ToLocalChecked();
			Local<Value> entryVal = mEntryVal.ToLocalChecked();
			INDEX whichEntry = findPlaceholder( revive, entryVal );
			if( whichEntry != INVALID_INDEX ) {
				struct deferredRef* d = (struct deferredRef*)GetDataItem( &revive->pdlDeferred, whichEntry );
				if( m->Set( revive->context, entryKey, d->resolved ).IsEmpty() ) { revive->failed = TRUE; return; }
			}
			else
				substituteDeferred( revive, entryVal, seen );
			// A Map key may be an object of its own -- `map{{a:1}:v}` -- holding a
			// reference inside it.  A key that *is* a reference is not swapped here: a
			// complex key never arrives as a placeholder, so that would be untested code
			// standing in for a case that does not happen.
			substituteDeferred( revive, entryKey, seen );
		}
		return;
	}

	MaybeLocal<Array> mKeys = o->GetOwnPropertyNames( revive->context );
	if( mKeys.IsEmpty() ) return;
	Local<Array> keys = mKeys.ToLocalChecked();
	uint32_t n, count = keys->Length();
	for( n = 0; n < count; n++ ) {
		MaybeLocal<Value> mKey = keys->Get( revive->context, n );
		if( mKey.IsEmpty() ) return;
		Local<Value> key = mKey.ToLocalChecked();
		// reading a property can run a getter, which can throw; stop rather than walk
		// on with an exception pending, and let the entry point report it.
		MaybeLocal<Value> mVal = o->Get( revive->context, key );
		if( mVal.IsEmpty() ) { revive->failed = TRUE; return; }
		Local<Value> v = mVal.ToLocalChecked();
		INDEX which = findPlaceholder( revive, v );
		if( which != INVALID_INDEX ) {
			struct deferredRef* d = (struct deferredRef*)GetDataItem( &revive->pdlDeferred, which );
			setParsedField( o, revive->isolate, revive->context, key, d->resolved );
		}
		else
			substituteDeferred( revive, v, seen );
	}
}

static Local<Value> resolveDeferredRefs( struct reviver_data* revive, Local<Value> root ) {
	INDEX idx;
	struct deferredRef* d;
	if( !revive->pdlDeferred || !revive->pdlDeferred->Cnt ) return root;

	DATA_FORALL( revive->pdlDeferred, idx, struct deferredRef*, d ) {
		resolveDeferredOne( revive, root, idx );
		if( revive->failed ) return Undefined( revive->isolate );
	}

	Local<Set> seen = Set::New( revive->isolate );
	substituteDeferred( revive, root, seen );
	// A custom reviver may have stored the value on an object it built itself rather
	// than on the accumulator, and the root may expose its contents through accessors
	// the walk above cannot see through -- so also scan from the accumulator each
	// reference was read under.
	DATA_FORALL( revive->pdlDeferred, idx, struct deferredRef*, d )
		substituteDeferred( revive, d->owner, seen );

	// the document itself can be nothing but a reference
	return derefDeferred( revive, root, root );
}

Local<Value> convertMessageToJS2( PNVDATALIST msg, struct reviver_data *revive ) {
	Local<Object> o;

	struct jsox_value_container *val = (struct jsox_value_container *)GetDataItem( &msg, 0 );
	revive->fieldName = String::NewFromUtf8Literal( revive->isolate, "" );
	// `contains` is not the same question as "is a container".  A typed array carries its
	// bracket payload there too -- `u8[...]`, `ab[...]`, and `ref[...]` are all written
	// with brackets -- so testing `contains` alone sent those down the build-an-object
	// path, where makeValue() built the right value and then buildObject() walked the
	// very same payload again and assigned it as properties.  On an ArrayBuffer that
	// showed up as a stray '0'; on a real typed array the raw token was coerced to a
	// number and silently overwrote element 0 (`u8[$_$_]` decoded to 0,255,191 at the
	// top level and 251,255,191 anywhere else).  Only objects and arrays get built into.
	if( val && val->contains
	    && ( val->value_type == JSOX_VALUE_OBJECT || val->value_type == JSOX_VALUE_ARRAY ) ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
		lprintf( "makeValue3" );
#endif
		LOGICAL wantRevive = revive->revive;
		revive->revive = FALSE;
		Local<Value> root = makeValue( val, revive );
		revive->revive = wantRevive;
		o = root.As<Object>();

		revive->rootObject = o;
#ifdef DEBUG_REVIVAL_CALLBACKS
		lprintf( "Oldest thing" );
#endif
		Local<Function> cb;
		cb = revive->fieldCb;
		if( val->value_type == JSOX_VALUE_ARRAY ) {
			cb = revive->fieldCb;
			revive->fieldCb.Clear();
		}
		buildObject( val->contains, o, revive );
		if( revive->failed ) {
			lprintf( "Revival is already failed..." );
		}
		if( !revive->failed && val->className ) {
			MaybeLocal<Value> valmethod;

			// although at this time, this layer should always be empty(?)
			// this is the call, 1 time after an object completes, with NULL arguments
			// this allows a flush/entire substituion of the 'this' object.
			if( !cb.IsEmpty() && cb->IsFunction() ) {
				//lprintf( "Calling FINAL class reviver" );
				MaybeLocal<Value> retval = cb->Call( revive->context, o, 0, NULL );
				if( retval.IsEmpty() ) {
					//lprintf( "THIS FAILED BEFORE!? - THrew?" );
					return o;
				}
				//lprintf( "Had a field calllback, returning new object" );
				// This is the root's final identity -- and the root has no revive-stack
				// entry, so nothing else in the build ever gets to repoint a slot that
				// captured it.  Settling the deferred references has to happen here,
				// after this call, for the same reason it happens at all.
				o = retval.ToLocalChecked().As<Object>();
				return resolveDeferredRefs( revive, o );
			}
			//else lprintf( "no field callback on this type..." );
			return resolveDeferredRefs( revive, o );
		}
		return resolveDeferredRefs( revive, o.As<Value>() );
	}
	if( val ) {
#ifdef DEBUG_REVIVAL_CALLBACKS
		lprintf( "makeValue4" );
#endif
		return makeValue( val, revive );
	}
	return Undefined( revive->isolate );
}



#if defined(JSOX_USE_TIMING)
void showTimings( const v8::FunctionCallbackInfo<Value>& args ) {
     uint32_t val;
#define LOGVAL(n) val = ConvertTickToMicrosecond( timings.deltas[n] ); printf( #n " : %d.%03d\n", val/1000, val%1000 );
LOGVAL(0);
LOGVAL(1);
LOGVAL(2);
LOGVAL(3);
LOGVAL(4);
LOGVAL(5);
LOGVAL(6);
LOGVAL(7);
	{
		int n;for(n=0;n<10;n++) timings.deltas[n] = 0;
	}
	logTick(-1);
}
#endif

void escapeJSOX( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = Isolate::GetCurrent();
	if( args.Length() == 0 ) {
		isolate->ThrowException( Exception::TypeError(
			String::NewFromUtf8( isolate, TranslateText( "Missing parameter, string to escape" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
		return;
	}
	char *msg;
	String::Utf8Value tmp( isolate,  args[0] );
	size_t outlen;
	msg = jsox_escape_string_length( *tmp, tmp.length(), &outlen );
	args.GetReturnValue().Set( String::NewFromUtf8( isolate, msg, NewStringType::kNormal, (int)outlen ).ToLocalChecked() );
	Release( msg );
}


static Local<Value> ParseJSOX(  const char *utf8String, size_t len, struct reviver_data *revive, struct jsox_parse_state *state ) {
	PDATALIST parsed = NULL;
#ifdef DEBUG_INPUT
	lprintf("Parse:%.*s", (int)len, utf8String );
#endif
	int result = jsox_parse_add_data( state, utf8String, len );
	if( !result )
		result = jsox_parse_add_data( state, NULL, 0 ); // expecting only a single object; go ahead and flush.
	//if( jxpsd._state ) jsox_parse_dispose_state( &jxpsd._state );
	if( result <= 0 || result > 1 ) { // 0 is 'no completed object.  1 is 'completed and no further' 2 is 'completed, and there's still data left.'
		//PTEXT error = jsox_parse_get_error( parser->state );
		//lprintf( "Failed to parse data..." );
		do {
			PTEXT error = jsox_parse_get_error( state );
			if( error ) {
				revive->isolate->ThrowException( Exception::Error( String::NewFromUtf8( revive->isolate, GetText( error ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
//#ifdef DEBUG_REVIVAL_CALLBACKS
				lprintf( "Error at high level parse - throw it to JS..." );
//#endif
				revive->failed = TRUE;
			} else {
				if( result > 1 ) {
					//lprintf( "WARNING: Extra data after JSOX message; Single message parse expects a closed, complete message." );
					break; // goto return anyway.
				}
				else {
					revive->isolate->ThrowException(Exception::Error(String::NewFromUtf8(revive->isolate, result > 1 ? "Extra data after message" : "Pending value could not complete", v8::NewStringType::kNormal ).ToLocalChecked() ));
//#ifdef DEBUG_REVIVAL_CALLBACKS
					lprintf( "(2)Error at high level parse - throw it to JS..." );
//#endif
					revive->failed = TRUE;
				}
			}
			LineRelease( error );
			return Undefined( revive->isolate );
		} while( 0 );
	}

	if( parsed && parsed->Cnt > 1 ) {
		lprintf( "Multiple values would result, invalid parse." );
		return Undefined(revive->isolate);
		// outside should always be a single value
	}
	parsed = jsox_parse_get_data( state ); // resulting message is removed from the parser.
	//logTick(3);
	Local<Value> value;

	revive->parser->currentReviver = revive;
	{
		// Revival raises errors by throwing and setting `failed`, then unwinding.  The
		// unwind used to hand the half-built value back as if nothing happened, and the
		// pending exception was lost on the way out -- a bad reference inside a revived
		// type silently dropped the whole property instead of failing.  Catch it here,
		// at the one exit, and forward it exactly once.
		// MEASURED 2026-08-09: a pending exception is NOT delivered to JS when this
		// callback returns normally after GetReturnValue().Set() -- a TryCatch here
		// reports HasCaught() at both this frame and the outermost one, yet with no
		// TryCatch at all the throw never reaches JS and the half-built value is
		// returned as if it succeeded.  So the exception has to be observed and
		// re-thrown explicitly; ambient propagation cannot be relied on.  The same
		// applies to any native entry that lets a JS callback throw.
		v8::TryCatch tc( revive->isolate );
		value = convertMessageToJS2( parsed, revive );
		jsox_dispose_message( &parsed );
		if( tc.HasCaught() ) {
			tc.ReThrow();
			return Undefined( revive->isolate );
		}
		// failed without anything raised: the handler still owes JS an error.
		if( revive->failed && revive->needsThrow ) {
			revive->isolate->ThrowException( Exception::Error(
				String::NewFromUtf8( revive->isolate, TranslateText( "Revival failed" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
			return Undefined( revive->isolate );
		}
	}
	//logTick(5);
	//lprintf( "RETURN REAL VALUE? %d %d", value.IsEmpty(), value.IsEmpty()?0:value->IsObject() );
	return value;
}

void JSOXObject::parse( const v8::FunctionCallbackInfo<Value>& args ){
	//logTick(0);
	struct reviver_data r;
	r.isolate = Isolate::GetCurrent();
	r.reviveStack = NULL;
	r.failed = FALSE;
	r.needsThrow = FALSE;
	if( args.Length() == 0 ) {
		r.isolate->ThrowException( Exception::TypeError(
			String::NewFromUtf8( r.isolate, TranslateText( "Missing parameter, data to parse" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
		return;
	}
	const char *msg;
	String::Utf8Value *tmp;
	Local<ArrayBuffer> ab;
	size_t len;
	if( args[0]->IsArrayBuffer() ) {
		tmp = NULL;
		ab = Local<ArrayBuffer>::Cast( args[0] );
#if ( NODE_MAJOR_VERSION >= 14 )
		msg = (const char*)ab->GetBackingStore()->Data();
#else
		msg = (const char*)ab->GetContents().Data();
#endif
		len = ab->ByteLength();
	}
	else {
		tmp = new String::Utf8Value( USE_ISOLATE( r.isolate ) args[0] );
		len = tmp[0].length();
		msg = *tmp[0];
	}
	r.parser = NULL;
	if( args.Length() > 1 ) {
		if( args[1]->IsFunction() ) {
			r._this = getFCIHolder(args);
			r.revive = TRUE;
			r.reviver = Local<Function>::Cast( args[1] );
		}
		else {
			r.isolate->ThrowException( Exception::TypeError(
				String::NewFromUtf8( r.isolate, TranslateText( "Reviver parameter is not a function." ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
//#ifdef DEBUG_REVIVAL_CALLBACKS
			lprintf( "(3)Error at high level parse - throw it to JS..." );
//#endif
			r.failed = TRUE;
			return;
		}
	}
	else
		r.revive = FALSE;

        //logTick(1);
	r.context = r.isolate->GetCurrentContext();
	r.parser = ObjectWrap::Unwrap<JSOXObject>( getFCIHolder(args) );
	struct jsox_parse_state *state = r.parser->state;
	args.GetReturnValue().Set( ParseJSOX( msg, len, &r, state ) );

	if( tmp )
		delete tmp;
	
}



void parseJSOX( const v8::FunctionCallbackInfo<Value>& args )
{
	//logTick(0);
	struct reviver_data r;
	r.isolate = Isolate::GetCurrent();
	r.reviveStack = NULL;
	r.failed = FALSE;
	r.needsThrow = FALSE;
	if( args.Length() == 0 ) {
		r.isolate->ThrowException( Exception::TypeError(
			String::NewFromUtf8( r.isolate, TranslateText( "Missing parameter, data to parse" ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
		return;
	}
	const char *msg;
	String::Utf8Value *tmp;
	Local<ArrayBuffer> ab;
	size_t len;
	if( args[0]->IsArrayBuffer() ) {
		tmp = NULL;
		ab = Local<ArrayBuffer>::Cast( args[0] );
#if ( NODE_MAJOR_VERSION >= 14 )
		msg = (const char*)ab->GetBackingStore()->Data();
#else
		msg = (const char*)ab->GetContents().Data();
#endif
		len = ab->ByteLength();
	}
	else {
		tmp = new String::Utf8Value( USE_ISOLATE( r.isolate ) args[0] );
		len = tmp[0].length();
		msg = *tmp[0];
	}
	r.parser = new JSOXObject();
	if( args.Length() > 1 ) {
		if( args[1]->IsFunction() ) {
			r._this = getFCIHolder(args);
			r.revive = TRUE;
			r.reviver = Local<Function>::Cast( args[1] );
		}
		else {
			r.isolate->ThrowException( Exception::TypeError(
				String::NewFromUtf8( r.isolate, TranslateText( "Reviver parameter is not a function." ), v8::NewStringType::kNormal ).ToLocalChecked() ) );
//#ifdef DEBUG_REVIVAL_CALLBACKS
			lprintf( "(4)Error at high level parse - throw it to JS..." );
//#endif
			r.failed = TRUE;
			return;
		}
	}
	else
		r.revive = FALSE;

	//logTick(1);
	r.context = r.isolate->GetCurrentContext();

	struct jsox_parse_state *state = r.parser->state;
	args.GetReturnValue().Set( ParseJSOX( msg, len, &r, state ) );
	//jsox_parse_dispose_state( &state ); // this is fairly cheap...
	if( tmp )
		delete tmp;
	delete r.parser;
}

void setFromPrototypeMap( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet *c = getConstructors( isolate );
	//lprintf( "Setting protomap from external...");
	c->fromPrototypeMap.Reset( args.GetIsolate(), args[0].As<Map>() );
	{
		//Local<Context> context = isolate->GetCurrentContext();
		class constructorSet* c = getConstructors( isolate );
		if( c->dateNsCons.IsEmpty() ) {
			c->dateNsCons.Reset( isolate, args[1].As<Function>() );
		}
	}
}

void JSOXObject::setFromPrototypeMap( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	JSOXObject *parser = ObjectWrap::Unwrap<JSOXObject>( getFCIHolder(args) );
	parser->fromPrototypeMap.Reset( isolate, args[0].As<Map>() );
}
void JSOXObject::setPromiseFromPrototypeMap( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	JSOXObject *parser = ObjectWrap::Unwrap<JSOXObject>( getFCIHolder(args) );
	parser->promiseFromPrototypeMap.Reset( isolate, args[0].As<Map>() );
}
