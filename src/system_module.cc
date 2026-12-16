
#include "global.h"

static struct system_local {
	LOGICAL enabledExit;
	
}local;

#ifdef WIN32

void isElevated( const v8::FunctionCallbackInfo<Value>& args );
void beginWindowsShell( const v8::FunctionCallbackInfo<Value>& args );
void setShell( const v8::FunctionCallbackInfo<Value>& args );
void disableTaskManager( const v8::FunctionCallbackInfo<Value>& args );

#endif

static void logMemory( const v8::FunctionCallbackInfo<Value>& args ) {
	if( args.Length() > 0 )
		SetAllocateLogging( args[0]->TOBOOL( args.GetIsolate() ) );
}

static void debugMemory( const v8::FunctionCallbackInfo<Value>& args ) {
	if( args.Length() > 0 )
		SetAllocateDebug( args[0]->TOBOOL( args.GetIsolate() ) );
}

static void openMemory( const v8::FunctionCallbackInfo<Value>& args ) {
  Isolate* isolate = args.GetIsolate();
  int hasWhat = args.Length() > 0;
  int hasWhere = args.Length() > 1;
  String::Utf8Value what( args.GetIsolate(), hasWhat ? args[0]->ToString( isolate->GetCurrentContext() ).ToLocalChecked() : Null( isolate )->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
  String::Utf8Value where( args.GetIsolate(), hasWhere ? args[1]->ToString( isolate->GetCurrentContext() ).ToLocalChecked() : Null( isolate )->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
  size_t size = 0;
  POINTER p = OpenSpace( hasWhat ? *what : NULL, hasWhere ? *where : NULL, &size );
  if( p ) {
#if ( NODE_MAJOR_VERSION >= 14 )
    std::shared_ptr<BackingStore> bs = makeReleasableBackingStore( p, size );
    Local<Object> arrayBuffer = ArrayBuffer::New( isolate, bs );
#else
    Local<Object> arrayBuffer = ArrayBuffer::New( isolate, p, size );
    PARRAY_BUFFER_HOLDER holder = GetHolder();
    holder->o.Reset( isolate, arrayBuffer );
    holder->o.SetWeak<ARRAY_BUFFER_HOLDER>( holder, releaseBuffer, WeakCallbackType::kParameter );
    holder->buffer = p;
#endif
    args.GetReturnValue().Set( arrayBuffer );
  }
  else {
    args.GetReturnValue().Set( Null( isolate ) );
  }
}


static void createMemory( const v8::FunctionCallbackInfo<Value>& args ) {
  Isolate* isolate = args.GetIsolate();
  int hasWhat = args.Length() > 0;
  int hasWhere = args.Length() > 1;
  String::Utf8Value what( args.GetIsolate(), hasWhat ? args[0]->ToString( isolate->GetCurrentContext() ).ToLocalChecked() : Null( isolate )->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
  String::Utf8Value where( args.GetIsolate(), hasWhere ? args[1]->ToString( isolate->GetCurrentContext() ).ToLocalChecked() : Null( isolate )->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
  size_t size = args.Length() > 2 ? args[2]->ToInt32( isolate->GetCurrentContext() ).ToLocalChecked()->Value() : 0;
  POINTER p = size ? OpenSpace( hasWhat ? *what : NULL, hasWhere ? *where : NULL, &size ) : NULL;
  if( p ) {
#if ( NODE_MAJOR_VERSION >= 14 )
    std::shared_ptr<BackingStore> bs = makeReleasableBackingStore( p, size );
    Local<Object> arrayBuffer = ArrayBuffer::New( isolate, bs );
#else
    Local<Object> arrayBuffer = ArrayBuffer::New( isolate, p, size );
    PARRAY_BUFFER_HOLDER holder = GetHolder();
    holder->o.Reset( isolate, arrayBuffer );
    holder->o.SetWeak<ARRAY_BUFFER_HOLDER>( holder, releaseBuffer, WeakCallbackType::kParameter );
    holder->buffer = p;
#endif
    args.GetReturnValue().Set( arrayBuffer );
  }
  else {
    args.GetReturnValue().Set( Null( isolate ) );
  }
}

static void dumpNames( const v8::FunctionCallbackInfo<Value>& args ) {
  int hasWhat = args.Length() > 0;
  Isolate* isolate = args.GetIsolate();
  String::Utf8Value what( args.GetIsolate(), hasWhat ? args[0]->ToString( isolate->GetCurrentContext() ).ToLocalChecked()  : Null( isolate )->ToString( isolate->GetCurrentContext() ).ToLocalChecked()  );
  if( hasWhat )
    DumpRegisteredNamesFrom( (PCLASSROOT)*what );
  else
    DumpRegisteredNames();
}


static void enableThreadFS( const v8::FunctionCallbackInfo<Value>& args ) {
	sack_filesys_enable_thread_mounts();
}

static void allowSpawn( const v8::FunctionCallbackInfo<Value>& args ) {
	if( sack_system_allow_spawn() )
		args.GetReturnValue().Set( True( args.GetIsolate() ) );
	args.GetReturnValue().Set( False( args.GetIsolate() ) );

}

static void disallowSpawn( const v8::FunctionCallbackInfo<Value>& args ) {
	sack_system_disallow_spawn();
}

static void do_reboot( const char *mode ) {
#ifdef WIN32
	HANDLE hToken, hProcess;
	TOKEN_PRIVILEGES tp;

	if( DuplicateHandle( GetCurrentProcess(), GetCurrentProcess()
							 , GetCurrentProcess(), &hProcess, 0
							 , FALSE, DUPLICATE_SAME_ACCESS  ) )
	{
		if( OpenProcessToken( hProcess, TOKEN_ADJUST_PRIVILEGES, &hToken ) )
		{
			tp.PrivilegeCount = 1;
			if( LookupPrivilegeValue( NULL
													 , SE_SHUTDOWN_NAME
													 , &tp.Privileges[0].Luid ) )
			{
				tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
				AdjustTokenPrivileges( hToken, FALSE, &tp, 0, NULL, NULL );
				// PTEXT temp;
				// DECLTEXT( msg, "Initiating system shutdown..." );
				// EnqueLink( &ps->Command->Output, &msg );
				// if( !(temp = GetParam( ps, &param ) ) )
            if( stricmp( mode, "shutdown" ) == 0 )
					ExitWindowsEx( EWX_SHUTDOWN|EWX_FORCE, 0 );
            else if( stricmp( mode, "reboot" ) == 0 )
					ExitWindowsEx( EWX_REBOOT|EWX_FORCE, 0 );
				else
               lprintf( "Mode specified invalid! (reboot/shutdown)\n" );
			}
			else
			{
				lprintf( "Failed to find privilege for shutdown:%d", GetLastError() );
			}
			CloseHandle( hToken );
		}
		else
		{
			lprintf( "Failed to open process token for reboot:%d", GetLastError() );
		}
		CloseHandle( hProcess );
	}
	else
		lprintf( "Failed to duplicate handle for reboot:%d", GetLastError() );
#endif
}

static void reboot( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	if( args.Length() > 0 )  {
	  String::Utf8Value mode( isolate, args[0]->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
		do_reboot( *mode );
	}else 
		do_reboot( "reboot" );
}


static void dumpMemory( const v8::FunctionCallbackInfo<Value>& args ) {
	LOGICAL verbose = FALSE;
	if( args.Length() > 0 )  {
		verbose = args[0]->TOBOOL( args.GetIsolate() );
	}
	if( args.Length() > 1 ) {
		// The filename is the second argument.  This read args[0] -- the verbose flag --
		// and stringified it, so `dumpMemory( false, "heap.txt" )` wrote the dump to a
		// file named "false" in the working directory and the name passed in was never
		// used.  (It also kept the Utf8Value on the heap for good.)  DebugDumpHeapMemFile
		// has no verbose of its own, so the flag only applies to the logged form.
		String::Utf8Value filename( args.GetIsolate(), args[1] );
		DebugDumpHeapMemFile( NULL, *filename );
	}
	else
		DebugDumpHeapMemEx( NULL, verbose );
}

static void memStats( const v8::FunctionCallbackInfo<Value>& args ) {
	// The four aggregates the allocator already keeps a walk away: byte totals for
	// owned and unowned chunks, and the counts of each.  This is what to poll when the
	// question is only whether something is growing -- `dumpMemory()` logs the same
	// numbers, and `dumpMemory( path )` writes a line per chunk, which was 1.4MB of
	// addresses for a 5500-chunk heap.  Neither could be read back from JS.
	//
	// `used` and `free` are bytes of chunk payload, so they do not add up to the
	// arena's size: every chunk also costs a header, which `chunks * CHUNK_SIZE` is.
	//
	// Under _DEBUG the walk is also a consistency check -- it validates each block's
	// tag, size and prior link, and breaks into the debugger on a bad one -- so this
	// is not free, and in that build it is not purely a read either.
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	size_t free = 0, used = 0, chunks = 0, freeChunks = 0;
	GetHeapMemStats( NULL, &free, &used, &chunks, &freeChunks );
	Local<Object> result = Object::New( isolate );
	// a double carries an exact integer to 2^53, which is past any arena these count
	SET( result, "free", Number::New( isolate, (double)free ) );
	SET( result, "used", Number::New( isolate, (double)used ) );
	SET( result, "chunks", Number::New( isolate, (double)chunks ) );
	SET( result, "freeChunks", Number::New( isolate, (double)freeChunks ) );
	// the number the caller actually watches; a NULL slot is a free one
	SET( result, "usedChunks", Number::New( isolate, (double)( chunks - freeChunks ) ) );
	args.GetReturnValue().Set( result );
}

CRITICALSECTION cs;
//volatile int xx[32];


namespace sack {
	namespace timers {
		LOGICAL LeaveCriticalSecNoWakeEx( PCRITICALSECTION pcs DBG_PASS );
	}
}

#ifdef _WIN32
#if 0
static void create( const v8::FunctionCallbackInfo<Value>& args ) {
	STARTUPINFO si;
	PROCESS_INFORMATION pi;
	memset( &si, 0, sizeof( STARTUPINFO ) );
	si.cb = sizeof( STARTUPINFO );
	memset( &pi, 0, sizeof( PROCESS_INFORMATION ) );

	BOOL a = CreateProcess( NULL
		, (LPSTR)"taskkill.exe /?" // is an in variable only
		, NULL, NULL, TRUE
		, 0
		//                            | CREATE_NO_WINDOW
		//                            | DETACHED_PROCESS
		//                            | CREATE_NEW_PROCESS_GROUP
		, NULL
		, NULL
		, &si
		, &pi );
	printf( "Status:%d  %d", a, GetLastError() );
}
#endif

HCURSOR hCursor;
#define ALL_CURSORS 17
int oldCursors[ALL_CURSORS] = {
 (int)(uintptr_t)IDC_ARROW,
 (int)(uintptr_t)IDC_IBEAM,
 (int)(uintptr_t)IDC_WAIT,
 (int)(uintptr_t)IDC_CROSS,
 (int)(uintptr_t)IDC_UPARROW,
 (int)(uintptr_t)IDC_SIZE,  /* OBSOLETE: use IDC_SIZEALL */
 (int)(uintptr_t)IDC_ICON,  /* OBSOLETE: use IDC_ARROW */
 (int)(uintptr_t)IDC_SIZENWSE,
 (int)(uintptr_t)IDC_SIZENESW,
 (int)(uintptr_t)IDC_SIZEWE,
 (int)(uintptr_t)IDC_SIZENS,
 (int)(uintptr_t)IDC_SIZEALL,
 (int)(uintptr_t)32647, /*not in win3.1 */
 (int)(uintptr_t)IDC_NO, /*not in win3.1 */
 (int)(uintptr_t)IDC_HAND,
 (int)(uintptr_t)IDC_APPSTARTING, /*not in win3.1 */
 (int)(uintptr_t)IDC_HELP,
};
HCURSOR hOldCursors[ALL_CURSORS];
int isHidden = 0;
int cursorSize = 32;

#undef CopyCursor
#define CopyCursor(icon) (HCURSOR)CopyImage( icon,IMAGE_CURSOR,0, 0,0)

ATEXIT( ResetCursor ) {
	if( isHidden ) {
		for( int i = 0; i < ALL_CURSORS; i++ )
			SetSystemCursor( hOldCursors[i], oldCursors[i]);
	}
}

/*
void GetCursorInfo( void ) {
	DWORD dwStatus;
	HKEY hTemp;
	DWORD dwRetType;
	char pValue[512];
	DWORD dwBufSize;

	dwStatus = RegOpenKeyEx( HKEY_CURRENT_USER,
		"Control Panel\\Cursors", 0,
		KEY_READ, &hTemp );
	dwBufSize = 512;
	dwStatus = RegQueryValueEx( hTemp, "CursorBaseSize", 0
		, &dwRetType
		, (PBYTE)&pValue
		, &dwBufSize );
	if( dwRetType == REG_DWORD ) {
		DWORD size = ((DWORD*)pValue)[0];
		cursorSize = size;
		lprintf( "size:%d", size );
	}
}
*/

uintptr_t hideCursorThread( PTHREAD thread ) {
	int *timeout = (int*)GetThreadParam( thread );
	int64_t now = timeGetTime();
	POINT oldPoint;
	POINT newPoint;
	GetCursorPos( &oldPoint );
	while( 1 ) {
		int64_t newNow = timeGetTime();
		GetCursorPos( &newPoint );
		if( ( newPoint.x != oldPoint.x ) || ( newPoint.y != oldPoint.y ) ) {
			if( isHidden ) {
				for( int i = 0; i < ALL_CURSORS; i++ )
					SetSystemCursor( CopyCursor( hOldCursors[i] ), oldCursors[i] );

				//HCURSOR hPass = CopyCursor( hOldCursor );
				//SetSystemCursor( hPass, 32512/*OCR_NORMAL*/ );
				isHidden = FALSE;
			}
			oldPoint = newPoint;  // update the point position.
			now = newNow;
		} else

		if( ( newNow - now ) > timeout[0] ) {
			if( !isHidden ) {
				for( int i = 0; i < ALL_CURSORS; i++ )
					SetSystemCursor( CopyCursor( hCursor ), oldCursors[i] );
				//HCURSOR hPass = CopyCursor( hCursor );
				//SetSystemCursor( hPass, 32512/*OCR_NORMAL*/ );
				isHidden = TRUE;
			}
			now = newNow;
		}
		WakeableSleep( (uint32_t)( timeout[0] / 10 ) );
	}
}

static void initBlankCursor( void ) {

	BYTE ANDmaskCursor[] =
	{
		0xff, 0xff, 0xff, 0xff,   // line 1 
		0xff, 0xff, 0xff, 0xff,   // line 2 
		0xff, 0xff, 0xff, 0xff,   // line 3 
		0xff, 0xff, 0xff, 0xff,   // line 4 

		0xff, 0xff, 0xff, 0xff,   // line 5 
		0xff, 0xff, 0xff, 0xff,   // line 6 
		0xff, 0xff, 0xff, 0xff,   // line 7 
		0xff, 0xff, 0xff, 0xff,   // line 8 

		0xff, 0xff, 0xff, 0xff,   // line 9 
		0xff, 0xff, 0xff, 0xff,   // line 10 
		0xff, 0xff, 0xff, 0xff,   // line 11 
		0xff, 0xff, 0xff, 0xff,   // line 12 

		0xff, 0xff, 0xff, 0xff,   // line 13 
		0xff, 0xff, 0xff, 0xff,   // line 14 
		0xff, 0xff, 0xff, 0xff,   // line 15 
		0xff, 0xff, 0xff, 0xff,   // line 16 

		0xff, 0xff, 0xff, 0xff,   // line 17 
		0xff, 0xff, 0xff, 0xff,   // line 18 
		0xff, 0xff, 0xff, 0xff,   // line 19 
		0xff, 0xff, 0xff, 0xff,   // line 20 

		0xff, 0xff, 0xff, 0xff,   // line 21 
		0xff, 0xff, 0xff, 0xff,   // line 22 
		0xff, 0xff, 0xff, 0xff,   // line 23 
		0xff, 0xff, 0xff, 0xff,   // line 24 

		0xff, 0xff, 0xff, 0xff,   // line 25 
		0xff, 0xff, 0xff, 0xff,   // line 26 
		0xff, 0xff, 0xff, 0xff,   // line 27 
		0xff, 0xff, 0xff, 0xff,   // line 28 

		0xff, 0xff, 0xff, 0xff,   // line 29 
		0xff, 0xff, 0xff, 0xff,   // line 30 
		0xff, 0xff, 0xff, 0xff,   // line 31 
		0xff, 0xff, 0xff, 0xff    // line 32 
	};

	// Yin-shaped cursor XOR mask 

	BYTE XORmaskCursor[] =
	{
		0, 0, 0, 0,   // line 1 
		0, 0, 0, 0,   // line 2 
		0, 0, 0, 0,   // line 3 
		0, 0, 0, 0,   // line 4 

		0, 0, 0, 0,   // line 5 
		0, 0, 0, 0,   // line 6 
		0, 0, 0, 0,   // line 7 
		0, 0, 0, 0,   // line 8 

		0, 0, 0, 0,   // line 9 
		0, 0, 0, 0,   // line 10 
		0, 0, 0, 0,   // line 11 
		0, 0, 0, 0,   // line 12 

		0, 0, 0, 0,   // line 13 
		0, 0, 0, 0,   // line 14 
		0, 0, 0, 0,   // line 15 
		0, 0, 0, 0,   // line 16 

		0, 0, 0, 0,   // line 17 
		0, 0, 0, 0,   // line 18 
		0, 0, 0, 0,   // line 19 
		0, 0, 0, 0,   // line 20 

		0, 0, 0, 0,   // line 21 
		0, 0, 0, 0,   // line 22 
		0, 0, 0, 0,   // line 23 
		0, 0, 0, 0,   // line 24 

		0, 0, 0, 0,   // line 25 
		0, 0, 0, 0,   // line 26 
		0, 0, 0, 0,   // line 27 
		0, 0, 0, 0,   // line 28 

		0, 0, 0, 0,   // line 29 
		0, 0, 0, 0,   // line 30 
		0, 0, 0, 0,   // line 31 
		0, 0, 0, 0    // line 32 
	};

	// Create a custom cursor at run time. 
	//return ;
	{
		//int x = SystemParametersInfo( )
		//int x = GetSystemMetrics( SM_CXCURSOR );
		//int y = GetSystemMetrics( SM_CYCURSOR );
		//GetCursorInfo();
		//SystemParametersInfo( )
		//lprintf( "cursor is %d %d", x, y );
		//hOldCursor = CopyCursor( LoadCursor( NULL, IDC_ARROW ) );
		for( int i = 0; i < ALL_CURSORS; i++ ) {
			//if( i == 0 )
			//	hOldCursors[i] = LoadCursorFromFile( "C:\\Users\\d3x0r\\AppData\\Local\\Microsoft\\Windows\\Cursors\\arrow_eoa.cur");
			//else
			hOldCursors[i] = CopyCursor( LoadCursor( NULL, (LPCSTR)(uintptr_t)oldCursors[i] ) );
		}
			//hOldCursors[i] = CopyCursor( LoadImage( NULL, (LPCSTR)(uintptr_t)oldCursors[i], IMAGE_CURSOR, 0, 0, LR_DEFAULTSIZE ) );
	}
	//lprintf( "Cursors: %p %p", hOldCursor, hOldCursor2 );
	hCursor = CreateCursor( GetModuleHandle( NULL ),   // app. instance 
		19,                // horizontal position of hot spot 
		2,                 // vertical position of hot spot 
		32,                // cursor width 
		32,                // cursor height 
		ANDmaskCursor,     // AND mask 
		XORmaskCursor );   // XOR mask 

	return;
}

static void lockStation( const v8::FunctionCallbackInfo<Value> &args ) { LockWorkStation(); }

static void hideCursor( const v8::FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	static PTHREAD hideThread;
	static int defaultTimeout = 15000;

	if( !hCursor ) initBlankCursor();
	if( (args.Length() > 0) && args[0]->IsNumber() ) {
		// should be reset to empty when not in use...
		defaultTimeout = (int)args[0]->IntegerValue( isolate->GetCurrentContext() ).FromMaybe( 0 );
	}
	if( !hideThread )
		hideThread = ThreadTo( hideCursorThread, (uintptr_t)&defaultTimeout);
}


#endif


static void setProgramName( Local<Name> name, Local<Value> value, const v8::PropertyCallbackInfo<void> &args ) {
	Isolate *isolate = args.GetIsolate();
	String::Utf8Value what( isolate, value->ToString( isolate->GetCurrentContext() ).ToLocalChecked() );
	SetProgramName( StrDup( *what ) );
}

static void getProgramName( Local<Name> name, const v8::PropertyCallbackInfo<Value> &args ) {
	Isolate *isolate = args.GetIsolate();
	Local<String> what( String::NewFromUtf8( isolate, GetProgramName() ).ToLocalChecked() );
	args.GetReturnValue().Set( what );
}

static void exitAsyncMsg_( Isolate *isolate, Local<Context> context, constructorSet * c );
struct exitAsyncTask : SackTask {
	constructorSet *c;
	exitAsyncTask( constructorSet *c )
	    : c( c ) {}
	void Run2( Isolate *isolate, Local<Context> context ) { exitAsyncMsg_( isolate, context, c ); }
};

static int exitEvent( uintptr_t psv ) {
	class constructorSet *c = (class constructorSet *)psv;
	if( c->ivm_holder )
		c->ivm_post( c->ivm_holder, std::make_unique<exitAsyncTask>( c ) );
	uv_async_send( &c->exitAsync );
	return 1; // don't exit yet; dispatch the event instead.
}

void exitAsyncMsg_( Isolate *isolate, Local<Context> context, constructorSet * c ) {
	if( !c->exitCallback.IsEmpty() ) {
		c->exitCallback.Get( c->isolate )->Call( context, Null( c->isolate ), 0, NULL );
	}
}

static void exitAsyncMsg( uv_async_t *handle ) {
	class constructorSet *c = (class constructorSet *)handle->data;
	HandleScope scope( c->isolate );
	exitAsyncMsg_( c->isolate, c->isolate->GetCurrentContext(), c );
}

static void enableExitEvent( const v8::FunctionCallbackInfo<Value> &args ) {
	Isolate *isolate = args.GetIsolate();
	if( !local.enabledExit ) {
#ifdef _WIN32
		EnableExitEvent();
#endif
		local.enabledExit = TRUE;
	}
	// lprintf( "Setting callback with isolate:%p", isolate );
	class constructorSet *c = getConstructors( isolate );
	AddKillSignalCallback( exitEvent, (uintptr_t)c );
	if( c->ivm_holder ) {
		; // all information is in `c` and that's what's used as argument
	} else
		uv_async_init( c->loop, &c->exitAsync, exitAsyncMsg );
	c->exitAsync.data = c;
	if( args.Length() > 0 )
		c->exitCallback.Reset( isolate, Local<Function>::Cast( args[ 0 ] ) );
}

void SystemInit( Isolate* isolate, Local<Object> exports )
{
  Local<Context> context = isolate->GetCurrentContext();
  Local<Object> systemInterface = Object::New( isolate );

  //regInterface->Set( String::NewFromUtf8Literal( isolate, "get" ),

  SET_READONLY_METHOD( systemInterface, "enableThreadFileSystem", enableThreadFS );
  SET_READONLY_METHOD( systemInterface, "allowSpawn", allowSpawn );
  SET_READONLY_METHOD( systemInterface, "disallowSpawn", disallowSpawn );
  SET_READONLY_METHOD( systemInterface, "openMemory", openMemory );
  SET_READONLY_METHOD( systemInterface, "logMemory", logMemory );
  SET_READONLY_METHOD( systemInterface, "debugMemory", debugMemory );
  SET_READONLY_METHOD( systemInterface, "createMemory", createMemory );
  SET_READONLY_METHOD( systemInterface, "dumpRegisteredNames", dumpNames );
  SET_READONLY_METHOD( systemInterface, "reboot", reboot );
  SET_READONLY_METHOD( systemInterface, "dumpMemory", dumpMemory );
  SET_READONLY_METHOD( systemInterface, "memStats", memStats );
  // used for name of event 'enableExitSignal'
  // and to somehow distinguish between 'node' and 'node'
  //NODE_SET_METHOD( systemInterface, "setProgramName", setProgramName );
  SET_READONLY_METHOD( systemInterface, "enableExitSignal", enableExitEvent );
#ifdef _WIN32
  //SET_READONLY_METHOD( systemInterface, "createConsole", create );
  SET_READONLY_METHOD( systemInterface, "hideCursor", hideCursor );
  SET_READONLY_METHOD( systemInterface, "isElevated", isElevated );
  SET_READONLY_METHOD( systemInterface, "triggerLogin", beginWindowsShell );
  SET_READONLY_METHOD( systemInterface, "setShell", setShell );
  SET_READONLY_METHOD( systemInterface, "lock", lockStation );
  SET_READONLY_METHOD( systemInterface, "disableTaskManager", disableTaskManager );
#endif

  systemInterface->SetNativeDataProperty(
	    context, String::NewFromUtf8Literal( isolate, "programName" ), getProgramName, setProgramName
	    , Local<Value>(), PropertyAttribute::None, SideEffectType::kHasSideEffect, SideEffectType::kHasSideEffect );


  SET( exports, "system", systemInterface );

}
