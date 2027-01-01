# sack.vfs

[![Join the chat at https://gitter.im/sack-vfs/Lobby](https://badges.gitter.im/sack-vfs/Lobby.svg)](https://gitter.im/sack-vfs/Lobby?utm_source=badge&utm_medium=badge&utm_campaign=pr-badge&utm_content=badge) 

[![buddy pipeline](https://app.buddy.works/d3ck0r-1/sack-vfs/pipelines/pipeline/492336/badge.svg?token=60065f4e65bb4060abba4ed78e886e269a135fdbc7f1ae03ccc0e79af3cffe76 "buddy pipeline")](https://app.buddy.works/d3ck0r-1/sack-vfs/pipelines/pipeline/492336)


Quick summary of features/subsystems.

- WebSocket/HTTP/HTTPS network library.  UDP sockets (`http`,`UDP` replacment).
- JSON/[JSON6](https://github.com/d3x0r/JSON6) (stream)parser,
- [JSOX](https://github.com/d3x0r/JSOX) (streaming) parser,
- Node addon for a custom virtual and physical file system interface (fs replacement).
- USB keyboard raw input (windows)
- Graph Database and Object Storage.
- Primitive Natural Language tokenizer, and attributed text type.
- OpenSSL/LibreSSL Certificate Generation (https, wss).
- Salty Random Generator - procedural random content generator.
- Simple Play a Sound. (windows, but can port to openAl and cross platform)
- Process control; launch and control tasks launched.
- Sqlite/ODBC database driver; minimal SQL interface, `open` and `do`.
- Option/Configuration Database support using sqlite/odbc interface; stores in a heirarchy of options per program and global.
- Monitor filesystem for changes to files (caching server update).
- Configuration file parser/log analyzer based on word token matches.
- opt-out per-worker access to tasks and filesystem access.


## Requirements

### All Systems
  * Node.
  * `npm install -g node-gyp`
  * a working build environment
     * (win32) `npm install -g windows-build-tools` - if these are not initially installed, it will require a system restart, without any visible notice; but the install will not complete until restarted.
     * ninja, gcc 
  * (opt) `npm install -g cmake-js` and `cmake`.


### ODBC and uuid support. (can be disabled)

ODBC connectivity is provided as an alternative to the sqlite interface, providing connectivity with all existing databases.  It is not required; Sqlite itself is not 'required' but special steps have to be taken to disable it.  When enabled, the [SACK](https://github.com/d3x0r/sack) library uses it to configure some runtime options.  Options may be controlled by an 'interface.conf' configuration file.

#### Various Linux

 *  yum install gcc-c++ libuuid-devel unixodbc-devel
    * (uuid/uuid.h sql.h)
 *  apt-get install uuid-dev unixodbc-dev 
    * (uuid/uuid.h sql.h)
 *  pacman -S unixodbc util-linux
    * (sql.h uuid/uuid.h(probably already available, fs2util) )
 *  (?)emerge unixodbc

#### Mac

  *  (ODBC might be optioned out; just uses sqlite typically)
  *  brew (brew install unixODBC)

#### Windows

  * None additional


# Usage

``` js
const sack = require( 'sack.vfs' );

```

``` mjs
import {SACK} from "sack.vfs";


```

## Overview of SACK Namespace Object


```
{
    ComPort(comport) - access to com ports.
    JSOX - A jsox parser. (JSON5/6 input compatible)
        parse(string) - result with a V8 object created from the json string.  
        stringify(obj [,stringifer [,formatter])
        begin( cb ) - begin parsing JSOX stream; callback is called as each value is completed.
        stringifier() - create a reusable stringifier which can be used for custom types
    JSON6 - A json6 parser. (JSON5 input compatible)
        parse(string [,reviver]) - result with a V8 object created from the json string.  
        begin( cb ) - begin parsing JSON6 stream; callback is called as each value is completed.
        stringify(obj [,stringifer [,formatter])
    JSON - A json parser.
        parse(string) - result with a V8 object created from the json string.  
        begin( cb ) - begin parsing JSON stream; callback is called as each value is completed.
    Sqlite(dbName) - an interface to sqlite which can open databases in the volume.
            parameters - ( databaseName )
                databaseName maybe a simple ODBC name; if the name ends with .db, it is assumed to be 
                a sqlite database.  If ODBC is not available, it may be assumed that the name will 
                just be a sqlite database name. Extra syntax - if the name starts with a $, then the 
                next word after $ and before the next @ or $ is used to select a sqlite vfs name.
                ( https://sqlite.org/vfs.html )  
                if the name is 'sack' then after @ and before the next $ is specified a mounted filesystem name.
        Sqlite has methods available on it to access native program options.
        Sqlite.op( opName, defaultValue ) - read/write default option database option.
        Sqlite.so( opName, newValue ) - write new value to default option database.
    ObjectStorage( fileName [, version] ) - open a JS object storage database. 
    Volume([mountName,]fileName[,version]) - a virtual disk partition that holds files.
          mountName - the mount name used to mount to volume as a filesystem; it may be referenced 
                later in the string passed to Sqlite.  It may be `null` if it is anonymous mount.
          if no parameters are passed, a Volume object representing the native filesystem is returned.
    Volume.mkdir(pathname) - utility function to make directories which might not exist before volume does; 
            (Volume() auto creates directories now if specified path to filename does not exist)
            parameters - (pathname)
                path to create- will created missing parent path parts too.
    Volume.readAsString( filename ) - memory map map a file from native filesystem as a utf8 string.
    Volume.mapFile( filename, loaded_callback ) - memory map map a file from native filesystem as an arrayBuffer.
            if loaded callback is specified, a thread is created that touches every page in the file, when it's done
            the callback is called with no parameters.
    File - some native filsystem utility methods(?)
    FileMonitor - receive event notifications when files change
    SaltyRNG(feed salt callback) - creates a random number generator
    TLS - namespace for utilities to generate certificates/keys
        genkey( length [,password]) - Generates a keypair
        pubkey( {options} ) - gets public key of a keypair or certificate
        gencert( { options } ) - Generates a self signed certificate.
        genreq( {options} ) - Generates a certification request
        signcert( {options} ) - uses a certificate to sign a certificate request
        validate( {options} ) - validate a certificate against a certificate chain.
        expiration( certificate ) - gets the expiration of a certificate as a Date().     
    WebSocket - Websocket interface
        Client( ... ) - create a websocket client
        Server( ... ) - create a websocket server        
        Thread - Helper functions to transport accepted clients to other threads.
            post( accepted_socket, unique_destination_string ) - posts a socket to another thread
            accept( unique_destination_string, ( newSocket )=>{} ) - receives posted accepted sockets
    HTTP - HTTP Request Method
        get( {options} ) - synchronous http request
    HTTPS - HTTPS Request Method
        get( {options} ) - synchronous https request
    Network - Raw network utilities
        Address( address [,port] ) - holder for network addresses.
        UDP( ... ) - UDP Socket to send/received datagrams.
    Config - Process configuration files; also streaming text parsing
        (methods)[#Config_Methods]
    ComPort - (see below)
    System - Namespace for SACK system interface routines (The above methods should be moved into this namespace)
        createMemory(name,byte size) - creates a named memory region; memory regions by name are shared on the system.
        openMemory(name) - opens an existing names region; returns an ArrayBuffer which can be mapped to a typed array by application.
        enableThreadFileSystem() - enables mounting file systems specifically for this thread
        allowSpawn() - returns task allowed state
        disallowSpawn() - disble task spawns for this thread
        dumpRegisteredNames() - dumps internal procedure/interface registry
        reboot() - on windows, trigger a reboot.
    Task(options) - an interface for createing and monitoring tasks.
        Task constructor takes an option object.
        end() - cause a task to exit..
        write() - send something to a task.
        send() - send something to a task.
        terminate() - terminate created task.
    // windows only
    registry - an interface to windows registry options
        set( path, value ) - set a new value in the registry
        get( path )  - get a value from the registry.
    hid - raw keyboard interface, allows identification of different physical keyboard devices.


    log(string) - log a string.
    memDump() - log memory stats (track module memory leaks)
    mkdir() - make a directory in the current path; handles recursive directory creation.
    u8xor(s,k) - utility function to apply a string mask.
    b64xor(s,k) - utility function to just xor a value into a base64 string without expanding the values.
    id() - generate a unique ID (256 bits, 32 bytes, 44chars, trailing '=').
    Id() - generate a short unique ID (12 bytes, 16chars).
    loadComplete() - Indicate to SACK system that this is completed loading (task summoner support;linux;deprecated)

    /* if( isolated )... */
    setTimeout(fn,delay ) - same as JS function of same name (on sack object)  (returns a number ID)
    setInterval(fn,delay) - same as JS function of same name  (returns a number ID)
    clearTimeout( timeout_id )    
    clearInterval( timeout_id )
}	
```

## Interfaces


 - [Volume](https://github.com/d3x0r/sack.vfs/blob/master/README_Volume.md#volume-interface)
 - [SQLite](https://github.com/d3x0r/sack.vfs/blob/master/README_Sqlite.md#sqlite-interface)
 - [Object Storage](https://github.com/d3x0r/sack.vfs/blob/master/README_ObjectStorage.md#object-storage)
 - [JSON/JSON6/JSOX](https://github.com/d3x0r/sack.vfs/blob/master/README_JSOX.md#jsox-and-json-json6----json-and-json6-compatible-processor)
 - [Websocket Server](https://github.com/d3x0r/sack.vfs/blob/master/README_WSS.md#websocket-server-interface)
    - [HTTP Server](https://github.com/d3x0r/sack.vfs/blob/master/README_WSS.md#http-fallback)
 - [Websocket Client](https://github.com/d3x0r/sack.vfs/blob/master/README_WSC.md#http-request-interface--httphttps-)
 - [HTTP Requests](https://github.com/d3x0r/sack.vfs/blob/master/README_HTTP.md)
 - [UDP](https://github.com/d3x0r/sack.vfs/blob/master/README_UDP.md) - Low level system UDP sockets. 
 - [TCP](https://github.com/d3x0r/sack.vfs/blob/master/README_TCP.md) - Low level system TCP sockets.
 - [ICMP](https://github.com/d3x0r/sack.vfs/blob/master/README_UDP.md) - ICMP interface (name lookup and ping)
 - [TLS](https://github.com/d3x0r/sack.vfs/blob/master/README_Misc.md) - certificate creation and validation
 - [Task](https://github.com/d3x0r/sack.vfs/blob/master/README_Task.md) - Process creation/control/information
 - [SSH](https://github.com/d3x0r/sack.vfs/blob/master/README_SSH.md) - SSH connection interface
 - [ComPort](https://github.com/d3x0r/sack.vfs/blob/master/README_Misc.md) - COM port IO
 - [File Changes](https://github.com/d3x0r/sack.vfs/blob/master/README_Misc.md) - Monitors files for changes
 - [Sound](https://github.com/d3x0r/sack.vfs/blob/master/README_sound.md) - sound device and playback interface
 - [Misc...](https://github.com/d3x0r/sack.vfs/blob/master/README_Misc.md) - Other

### GUI Interfaces

  These are available when building the GUI version.  
  
 - [PSI](https://github.com/d3x0r/sack.vfs/blob/master/README_PSI.md); Image, Image.Color, Render, Intershell, Frame, Registration.



## Quick App Helpers

 - [Http/Websocket](apps/http-ws) - simple script to handle basic resource requests, and provide a websocket endpoint interface.  User supplies `accept()` and `connect()` callbacks.  Also includes basic express-like interface addon.

 - PRNG - Small seedable RNGs.
 - Events - Small event subscription/dispatch class
 - dbUtil - database utilities to read schema from database; builds JS objects representing table structures which can be queried for structure.
 - summoner - (experimental/example) this launches and tracks other tasks.  
 - task-manager - Runs tasks, provides a simple UI which can get the tasks' logs and control run state of tasks.

 
## Node JS Loader Support

Node loader hooks for [`.json6`](https://github.com/d3x0r/json6) and [`.jsox`](https://github.com/d3x0r/JSOX) file types.
This loader does an import of `sack.vfs` and sets `globalThis.SACK` with the result; and then also assigns 
`globalThis.JSOX` and `globalThis.JSON6`.  

The loader hooks are loaded with the option

```
    --experimental-loader=node_modules/sack.vfs/import.mjs
```

Previously support for `.json6` and `.jsox` were only provided for `require()`.

Loading either JS version of [JSON6](https://github.com/d3x0r/json6) or [JSOX](https://github.com/d3x0r/jsox) should be done after this, allowing them to replace the globalThis versions.
The sack.vfs version is still available via `SACK.JSOX` or `SACK.JSON6`.

Performance-wise the JS versions have advantages if the information to parse is sourced in JS, while the SACK versions
can operate directly on the array buffers loaded from SACK databases, Volumes and files.  Which limits the copy one side; otherwise
there's a conversion to string from binary and a copy of that string from JS to C potentially.

Loader also supports fetching files over `HTTP://` and `HTTPS://` (or `http://` and `https://`).  This performs a request, and then sends the result as the loaded module.

As a further feature, since web files often just use `.js` as the extension for modules, and everything loaded from a `type="module"` script is loaded as a module,
the loader supports loading from `module://./` (the '.' is important, since really the host is always this computer, and becomes part of the requests when a module loads another module).
The `module://./` prefix is substituted, and uses environment variables `RESOURCE_PATH` for where to load default files, if the file path starts with `/common` then `COMMON_PATH` environment
variable is prepended to the file, and `/node_modules` file prefix uses `NODE_MODULE_PATH` environment variable to load modules; native modules will probably not load this way, but typical 
javascript modules can be loaded this way.

There is a race condition, if `http(s)://` is used from the local server, then the loading might stall waiting for the server to become available; this is the reason
that `module://` support was added.  TODO: Fix stall, workaround, use `module://` instead of `http(s)://` for local files loaded from a self contained server.


---

## Changelog
- 1.3.135
   - JSOX: a reference can no longer be followed out of the document and onto what its data inherits.  `{a:{},b:ref["a","constructor","prototype"]}` parsed, and `b` was the live `Object.prototype`; parsing changed nothing by itself, but a program that went on to write into the result wrote into every object in the process.  An inherited `__proto__`, `constructor` or function is now treated as a path with nothing there.  A document's own field of any name still resolves, and so does one a class keeps behind an accessor.  Same fault and fix as the JS library's 1.2.135 (GHSA-cxhg-vp88-8ghw).
   - JSOX: fixed a `Map` entry whose key is an empty string being dropped -- `map{"":2}` came back as an empty Map and `map{a:1,"":2}` held only `a`.  The `map` reviver is called once per entry and once more with no field at all to hand back the finished Map, and it told those apart by whether there was a field rather than whether one was given.  A plain object has never had trouble with `{"":2}`.
   - JSOX: `stringify` now writes the class definitions once.  It decided it was at the document's root by `key===""`, which is just as true of a real empty string key, so `{"":{...}}` carried a second copy of every definition and the text it produced would not parse back.  How deep the walk is is now counted in the value writer itself, so the root is the one value at depth 1.  A nested `stringify()` -- what a custom `toJSOX` makes -- also no longer throws away the classes the walk around it is still writing against.
   - JSOX: `stringify` now writes an empty position for a class field with no value, which is how the parser already reads "no value here".  A class instance writes its values by position, and the field was left out entirely, so every value after it slid one name to the left: `{id:undefined,name:"a",z:1}` came back as `{id:"a",name:1}`.  An instance matched by its prototype was written against its own keys, which say nothing about the class's shape, so a field the instance did not have did the same (`delete u.id` wrote `user{a,2}`).  Such an object is now written against the class's field list; one carrying a key the class does not list cannot be written by position at all, so it is written as a plain object instead -- the class name is lost, the fields and the document are not.  A plain object still drops the field, as before.
   - JSOX: the parser now takes a class field for an empty position as well as for a value.  The field index only moved when a value was pushed, so a gap merely skipped the comma and every value after it slid one name the other way: `rec{a,b}rec{,5}` gave `{a:5}` where the JS library gives `{b:5}`.  With the writer's change above, this is the half that lets that text be read back.  A value landing past the end of the definition still faults, so `rec{a,b}rec{,,5}` is refused as it is there.
   - JSOX: read an object or array used as an object key -- `map{{id:1}:x}`, `map{[1,2]:x}`.  The parser hands the key's text up with a new `bNameIsComplex` flag and the addon parses it as a document of its own; previously `map{{id:1}:x}` came back as a circular `Map(0)` and `map{[1,2]:x}` was rejected, so a Map the JS library wrote could not be read back here.  A type that accepts such a key is required -- a plain object would turn it into `[object Object]`, which is what the syntax exists to replace.
   - JSOX: fixed an array as the value under a key in a `map` arriving empty (`map{x:[7,8]}` gave `'x' => []`); the elements were filled in after the array had been read back out of the Map by property name, which a Map entry is not.
   - JSOX: fixed `Tag{}` -- a tag with nothing between the brackets -- producing no value.  An empty body cannot be a class definition, since a definition with no fields names nothing, so it is read as a tagged object with no fields: `map{}` (how an empty Map is written) came back as "Pending value could not complete", and in a stream `foo{a:1} foo{}` quietly delivered only the first value.
   - JSOX: `stringify` now writes a `Map` key that has no text form of its own -- an object, an array, a boolean, a BigInt -- instead of failing in the field-name code.
   - JSOX: a tag ahead of an object or array used as a key is part of that key: `map{tag{a:1}:x}`, `map{ref[1]:x}`, `map{ab[AAA]:x}`.  The key's text is collected from the bracket, and the bracket alone started it, so a tag defeated it and the bracket opened a value instead -- `map{tag{a:1}:5}` failed as a duplicate colon, and the other two silently came back as empty Maps.  A reference used as a key now says so: the text is parsed as a document of its own, and there is no outer document there for the path to point into.
   - Lists grow by doubling instead of by a fixed 8 slots, so a list that keeps growing is reallocated and copied O(log n) times rather than every 8 items.  A list that never passes 8 items -- most of them -- is unchanged.
   - JSON6: fixed a parse state leaked by every `JSON6.parse()`.  The parser is kept with the message it produced and released by `json6_dispose_message()`, but `json_dispose_message()` was called instead, which frees the message and leaves the parser pending -- so a loop of parses accumulated one parse state each, until `Create view of file for memory access failed` / `Failed to expand space`.  The number benchmarks could not finish; they now run in full.  Also disposes the message on the `Multiple values would result` path, which disposed nothing at all.
   - JSON6: a fault now shows the text it stopped on.  Every fault `json6.js` raises for a character reads `<leader> '<c>' unexpected at <n> (near '<3 before>[<c>]<10 after>') [<line>:<col>]`; here the tail was `at <n>  <line>:<col>` -- no snippet, the line and column outside the brackets -- so the same document described itself two ways depending on which parser read it, and nothing said what the parser had in hand.  Three faults in the string gatherer already wrote the snippet; the other 47 now do.  The one that did started it a character too late, so once the document was long enough the snippet included the faulting character itself, and it ran to the end of the buffer where `json6.js` stops at ten.
   - JSON6: two faults reported themselves twice.  The end-of-document check for a half-spelled keyword, and the terminator that validates a gathered number, both ran whether or not a fault had already been recorded and appended a second sentence to the first: `truX` said `fault parsing 'X' ... Incomplete keyword at 4` and `1e++2` said `... Invalid number '1e+' at 3`.
   - JSON6: an unterminated string at the end of a whole document said `End of string fail.`, which named neither the problem nor a position; it is now `Incomplete string at <n>`, as `json6.js` has it.  The messages written when a document simply has no value in it -- an open comment, a string still being gathered -- carried no position at all, and the `/* *` case shared the `/*` case's wording.
   - JSON6: a string at the top of a document no longer swallows what follows it.  Every other kind of value is finished by the check at the end of the buffer, but a string was finished at its closing quote, which broke out of the parse with the rest of the document unread: `"a"1`, `"a""b"`, `"a"{}` and `"a"x` all came back as just `"a"`.  A value followed by whitespace is still the one value the document is, as it is in `json6.js` -- `"a" 1` and `1 2` are unchanged.
   - JSON6: `+` is a sign, as `-` already was.  It was the first character of the number token instead, so anything but a digit after it faulted inside the number gatherer -- `+true`, `+[1]`, `+NaN`, `++1`, `+-1` and `+ 1` all did -- and `+0x10` could not be read at all, the radix prefix no longer being at the start of the token.
   - JSON6: fixed an unquoted empty field name taking the element's index for its key.  A name is held as a pointer and nothing was gathered for `{:1}`, so it stayed null, which is how an element with no name of its own is marked: `{:1}` came back as `{"0":1}` where `json6.js` gives `{"":1}`, and `{:1,:2}` as two keys rather than one.  A quoted `{"":1}` has never had trouble.  (The name's length was also computed off the null pointer.)
   - JSOX: the same for a payload that starts with a solidus.  A `/` opens a comment only when `*` or `/` follows it, so it is an ordinary token character otherwise, and the token ahead of it has already ended -- but it is appended by `recoverIdent()` before the character after it is dispatched, so the promote never got the chance to run and the nul stayed in the middle: `"a"/x` gave `"a\0/x"` (the JS library concatenated, `"a/x"`) and the spaced `["a" /x]` and `[a /b]` went the same way.  Both now give the payload, `"/x"`, and a solidus inside a token is untouched -- `a/x` and `www.example.com/file.name` are still one string each.  A field name is one token, so `{"a"/x:2}` and `{"a" /x:2}` fault as `{"a" b:2}` already did; the JS library had been dropping the name and keeping `{"/x":2}`.
   - JSOX: a string adjacent to its payload no longer runs on into it.  A closing quote ends the token as surely as a space does, so whatever follows with nothing in between is that string's payload -- the same class tag and payload the spaced form gives -- but the quote leaves the word at `JSOX_WORD_POS_END`, which the tag/payload block does not recognise, so the character fell past it to the generic collector.  That collector writes at the output position, already past the string's own terminator, so `["a"1]` came back as `["a\0" + "1"]` with the nul inside the value, and `["a"true]`, `["a"-1]`, `{k:"a"1}` and `"a"1` the same way; the JS library, where nothing terminates a string, concatenated instead and gave `["a1"]`.  Both now read `["a"1]` as `["1"]`, exactly as `["a" 1]` does, and a registered tag revives through the adjacent form.  Widening that block to the word itself is not the same thing -- `END` is where keywords, numbers and closed containers land too, and doing that broke the tagged-object and reference forms -- so a flag that reaches exactly one character says it instead.  A field name is one token and has no payload to carry, so `{"a"1:2}` faults as `{"a" 1:2}` already did.
   - JSOX: whitespace now ends a token at the root of a document, as it does in the JS library.  There are no brackets framing a value there, so a space ends it outright; inside a container the separators already say where a value ends and a tag may stand apart from its payload.  An unquoted token took its whitespace in the token collector rather than at the whitespace case, which is where a closing quote ends up, so the root completion that case does was never reached for one: the string stayed held and the next character took it for a class tag.  `a "b"` was the single token `"b"` where the JS library gives two, and `parse()` -- which returns the first token and does not read on -- handed back the second; `a {x:1}` and `a [1]` went the same way.  A quoted tag was never affected, `"a" "b"` having always been two tokens, and `a"b"`, `a{x:1}` and `a[1]` still pair a tag with its payload, which is the only way to write a typed-string at the root.  `vec {x,y} [...]` -- a macro tag held across a space -- was the one test relying on this, and said so itself ("This is a false success"); it now reads as the token `"vec"` followed by a fault, which is where the JS library has always put it.
   - JSOX: fixed an unquoted empty field name taking the element's index for its key, the same fault as the JSON6 one below and in the same place -- `{:1}` came back as `{"0":1}` where the JS library gives `{"":1}`, and `{:1,:2}` as two keys rather than one.  An unquoted name is ordinary in JSOX, so an absent one is the empty identifier rather than a fault.  `map{:1}` now keys a `Map` on `""` as `map{"":1}` already did.
   - JSON: an object field with no name at all is now refused.  JSON has no unquoted field names -- `{a:1}` faults on the `a` -- but a colon with nothing in front of it was read as a field whose name was never set, so `{:1}` came back as `{"0":1}` and `{:1,:2}` as two keys, where `JSON.parse()` rejects both.  A quoted `{"":1}` is a real name and still reads.
   - JSOX: removed two NUL bytes that had been written into comments in `jsox_parser.c` (as `"1<NUL>"` and `"5n<NUL>"` where `\0` was meant), which made `grep` and `diff` treat the whole file as binary.
   - JSON6: the remaining fault wording is spelled as `json6.js` spells it -- no trailing semicolon on `Object field name with no value`, `Two values with no separator between them` or `bad context %d; fault while parsing`; `Unexpected comma after object field name`; `Unexpected array open after previous value`; `Fault while parsing field value, close with no value`; and the two colon faults drop a second `unexpected` ahead of the one the formatter writes.  Across 210 documents the two parsers now give the same answer for 202; of the rest, five differ only in whether a run of dots faults on the character or on the token, and three are `json6.js` leaking a pending sign into an array (`-[1]` is `[-1]` there, `[1]` here).
   - JSON, JSON6, JSOX and VESL: a parse state taken from the pool now clears the string gatherer's own state -- the escape, hex, unicode-wide and octal flags that have to live across a `write()` that splits a string.  A document that ended part-way through an escape poisoned the next parse to reuse that state, so a plain `"\n\r"` could come back as the fault `parsing hex of \x`.  Nothing showed this while a finished state was never returned to the pool, since every parse then got untouched memory.
   - `json6_get_message_parser()` returned the list node cast to a parse state, where the node's first member is the message rather than the state.  It has never had a caller.
   - JSON, JSON6, JSOX and VESL: fixed a leak of one accumulator per unclosed container level in a document that fails to parse.  A document that ends inside an object or array leaves the enclosing levels' accumulators parked on their parse contexts, since the close that would have restored them never came; the dispose popped those contexts without freeing them, so `{a:{a:{a:` leaked three datalists every time it was parsed.  50,000 failed parses cost 62MB (JSON6), 51MB (JSON) and 42MB (JSOX) and climbed without limit; memory now plateaus.
   - New `system.memStats()` returns the allocator's four aggregates -- `{ free, used, chunks, freeChunks, usedChunks }`, bytes for the first two and chunk counts for the rest -- which is what to poll when the question is only whether something is growing.  `dumpMemory()` logged the same numbers and `dumpMemory( path )` wrote a line per chunk (1.4MB of addresses for a 5500-chunk heap), and neither could be read back from JS.  `used` and `free` do not add up to the arena's size: each chunk also costs a header, which `chunks * CHUNK_SIZE` accounts for.  Under a `_DEBUG` build the walk doubles as a consistency check, so it is not free there; outside one it is only run when asked.
   - Fixed an allocation just under the heap's unit size never completing.  A fresh region spends part of itself on its own tracking, so it hands out less than it maps, but the allocator compared the request against the unit size itself: a request inside that overhead -- about 524080 to 524288 bytes with the default 512K unit -- asked for a region of exactly one unit, got one whose free chunk was smaller than the request, failed the search and came back to map another, until the system refused with `Failed to expand space by 524288`.  Parsing a JSOX document holding a 524080-byte string never returned.  `InitHeap` also refuses a region too small to track itself, where the unsigned size used to wrap and leave the root chunk claiming memory that was never mapped.
   - The memory stats are reported in `size_t` rather than `uint32_t`.  `GetHeapMemStatsEx` counted bytes in a `uintptr_t` and cast both totals down on the way out, so a heap over 4GB reported a wrapped figure, and the chunk counters were plain `int`.
   - `system.dumpMemory( verbose, filename )` reads the filename from the second argument.  It read the first -- the verbose flag -- and stringified it, so `dumpMemory( false, "heap.txt" )` wrote the dump to a file named `false` in the working directory and the name given was never used.  The `Utf8Value` holding it was also never released.
- 1.3.134
   - Took some time to stress test and debug corner cases in networking.
   - Implemented HTTP 1.1 streaming request API.
   - Improved performance; enabled TCP no delay on websocket connections; cache alignment and spin lock scheduling improvements on concurrent HTTP requests.
   - Fixed task manager failure to kill a second time on windows.
   - Fixed HTTP responses with no body (a bare `res.end()`, including redirects) never completing on a keep-alive connection; they now send `Content-Length: 0`.
   - Fixed `res.end( statusCode )` throwing "Headers have already been set" on keep-alive connections; the implicit head is now written before any other header.
   - HTTP responses now carry the real reason phrase (`404 Not Found`) instead of `OK` for every status.
   - Added `res.statusCode`, settable; a response whose handler never called `writeHead()` now gets a status line from it instead of going out with none.
   - Report the size of library-owned ArrayBuffers to V8 (`AdjustAmountOfExternalAllocatedMemory`), so file reads, mapped files, query blobs and socket messages create collection pressure instead of accumulating invisibly.  New `makeReleasableBackingStore()` replaces every `NewBackingStore(...,releaseBufferBackingStore,NULL)`.
   - Update JSOX parsing to align more with the standard - NBSP is a non-breaking space, allowed in unquoted strings.  Allow '/' in unquoted strings.
   - SSH channels: `send()` queues data the remote's window can't take instead of dropping it; `eof()`/`close()` wait for queued data.  Added `bufferedAmount`, `drain(cb)`, `pause()` and `resume()` for flow control.  `reverse(addr, port, cb)` delivers raw channels.  Fixed a deadlock when calling SSH methods from JS while the session's network thread was delivering data.
   - Added `apps/ssh-relay`, which joins a remote listener on one SSH server to `direct-tcpip` channels through another.
   - Windows builds of libssh2 now use the bundled LibreSSL instead of WinCNG; WinCNG offered no key exchange current OpenSSH (10.x) accepts and could not load OpenSSH-format RSA keys.
   - Fixed SSH receive-buffer rotation that duplicated a buffer and overwrote unread data once more than one read was queued (corrupted streams, then a 100% CPU spin); a session read error no longer spins.
   - Fixed SSH sessions leaving received bytes unprocessed until more data arrived (libssh2 was fed one 4K read at a time, and stops after a short read); the end of a stream - last data, EOF, close - could stall indefinitely, especially with chacha20-poly1305.
   - Fixed escaped carriage return as a escaped newline JSON6 and JSOX.
- 1.3.133
   - Added `getRoot` export utility that can find the root package.json.
   - Added program name to task information in task manager.  Program name support is used for process exit signal generation.
   - Added user database login support to default task manager app.
   - Added environment configuration for task manager configuration files.
   - Added reset ability to windows sound device support module.
   - Added `rollback()` function to SQL module; internally transaction sets up tracking states.
   - VFS initialization failed if same context and isolate was used but a new export object; fixed so it doesn't crash; not a completed solution. (check uv async event registrations)
   - Added `bytes` field to content response for HTTP requests.
- 1.3.132
   - Improve handling when there's no COM ports.
   - Fix CMake build to support PSEUDOCON option on windows.
   - Change build to build libressl and libssh as separate libraries.
- 1.3.131
   - (WIN32) Added sound device support; get devices, set default, set/get volume
   - Reoganized object storage facility; moved to extra module, does not auto load.
   - make node/native client websocket protocol more similar to web client websocket module.
   - enableExitSignal() deadlocks on linux; bypass feature.  Process control signals are better handled in other ways on not-Windows.
   - throw exception when socket open fails (instead of just logging state)
   - improve JSOX error reporting.
- More in [CHANGELOG.md](CHANGELOG.md)
