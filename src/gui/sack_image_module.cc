#define DEFINE_GLOBAL
#include "../global.h"

// Resolve which IMAGE_INTERFACE this ImageObject's JS draw methods route
// through. Per-object override (ImageObject::pii) takes precedence; falls
// back to the global g.pii (= the registered "image" interface). Lets the
// surface ImageObject for a webgpu-backed renderer route drawing through
// webgpu.image while other ImageObjects keep using the global default.
#define IMG_INTF(io) ((io)->pii ? (PIMAGE_INTERFACE)(io)->pii : g.pii)


void InitInterfaces( int opengl, int vulkan ) {
#if 0
	if( !g.pii ) {
		if( vulkan ) {
#ifdef _WIN32
			LoadFunction( "bag.image.vulkan.dll", NULL );
			LoadFunction( "bag.video.vulkan.dll", NULL );
#endif
#ifdef __LINUX__
			LoadFunction( "libbag.image.vulkan.so", NULL );
			LoadFunction( "libbag.video.vulkan.so", NULL );
#endif
			RegisterClassAlias(  "system/interfaces/vulkan.render"   , "system/interfaces/render" );
			RegisterClassAlias( "system/interfaces/vulkan.image"     ,"system/interfaces/image" );
			RegisterClassAlias( "system/interfaces/vulkan.render.3d" ,"system/interfaces/render.3d" );
			RegisterClassAlias( "system/interfaces/vulkan.image.3d"  ,"system/interfaces/image.3d" );
		} else {
#ifdef _WIN32
			LoadFunction( "bag.image.dll", NULL );
			LoadFunction( "bag.video.dll", NULL );
#endif
#ifdef __LINUX__
			LoadFunction( "libbag.image.so", NULL );
			LoadFunction( "libbag.video.so", NULL );
#endif
			RegisterClassAlias( "system/interfaces/sack.render", "system/interfaces/render" );
			RegisterClassAlias( "system/interfaces/sack.image", "system/interfaces/image" );
		}

	} else {
	}
#endif
}

/*
Persistent<Function> ImageObject::constructor;
Persistent<FunctionTemplate> ImageObject::tpl;
Persistent<Function> FontObject::constructor;
Persistent<Function> ColorObject::constructor;
Persistent<FunctionTemplate> ColorObject::tpl;
Persistent<Function> fontResult;
Persistent<Function> imageResult;
Persistent<Object> priorThis;
*/

static struct imageLocal {
	CDATA color;
	SFTFont fontResult;
}imageLocal;

// Checked unwraps. Each is the one place that knows which template belongs to
// which class; everything else just tests the result for NULL.
ImageObject *ImageObject::Unwrap( Isolate *isolate, Local<Value> v ) {
	return unwrapInstance<ImageObject>( isolate, v, getConstructors( isolate )->ImageObject_tpl );
}
ImageObject *ImageObject::Unwrap( Local<Value> v ) {
	return Unwrap( Isolate::GetCurrent(), v );
}
FontObject *FontObject::Unwrap( Isolate *isolate, Local<Value> v ) {
	return unwrapInstance<FontObject>( isolate, v, getConstructors( isolate )->FontObject_tpl );
}
FontObject *FontObject::Unwrap( Local<Value> v ) {
	return Unwrap( Isolate::GetCurrent(), v );
}
ColorObject *ColorObject::Unwrap( Isolate *isolate, Local<Value> v ) {
	return unwrapInstance<ColorObject>( isolate, v, getConstructors( isolate )->ColorObject_tpl );
}
ColorObject *ColorObject::Unwrap( Local<Value> v ) {
	return Unwrap( Isolate::GetCurrent(), v );
}

static Local<Object> makeColor( Isolate *isolate, CDATA color ) {
	Local<Value> argv[1] = { Uint32::New( isolate, color ) };
	class constructorSet* c = getConstructors( isolate );
	Local<Function> cons = Local<Function>::New( isolate, c->ColorObject_constructor );
	Local<Object> cObject = cons->NewInstance( isolate->GetCurrentContext(), 1, argv ).ToLocalChecked();
	return cObject;
}

static void imageAsyncmsg_( v8::Isolate* isolate, Local<Context> context, class constructorSet*c ) {
	// Called by UV in main thread after our worker thread calls uv_async_send()
	//    I.e. it's safe to callback to the CB we defined in node!
	if( !c->imageResult.IsEmpty() )
	{
		Local<Function> cb = Local<Function>::New( isolate, c->imageResult );
		Local<Object> _this = c->priorThis.Get( isolate );
		Local<Value> argv[1] = { ColorObject::makeColor( isolate, imageLocal.color ) };
		cb->Call( context, _this, 1, argv );
		if( !c->ivm_holder)
			uv_close( (uv_handle_t*)&c->colorAsync, NULL );
		c->imageResult.Reset();
	}
	if( !c->fontResult.IsEmpty() ) {
		Local<Function> cb = Local<Function>::New( isolate, c->fontResult );
		// Reset before the call: the callback may open another dialog.
		c->fontResult.Reset();
		if( !c->ivm_holder)
			uv_unref( (uv_handle_t*)&c->fontAsync );
		Local<Value> argv[1];
		if( imageLocal.fontResult ) {
			Local<Function> cons = Local<Function>::New( isolate, c->FontObject_constructor );
			Local<Object> result = cons->NewInstance( isolate->GetCurrentContext(), 0, NULL ).ToLocalChecked();
			FontObject *fo = FontObject::Unwrap( isolate, result );
			fo->font = imageLocal.fontResult;
			argv[0] = result;
		} else
			argv[0] = Null( isolate );   // cancelled
		imageLocal.fontResult = NULL;
		cb->Call( context, c->priorThis.Get( isolate ), 1, argv );
	}
	//lprintf( "done calling message notice." );
}

static void imageAsyncmsg( uv_async_t* handle ) {
	v8::Isolate* isolate = v8::Isolate::GetCurrent();
	HandleScope scope( isolate );
	Local<Context> context = isolate->GetCurrentContext();
	class constructorSet* c = getConstructors( isolate );
	imageAsyncmsg_( isolate, context, c );//(class constructorSet*)handle->data );
	{
		class constructorSet* c = getConstructors( isolate );
		if( !c->ThreadObject_idleProc.IsEmpty() ) {
			Local<Function>cb = Local<Function>::New( isolate, c->ThreadObject_idleProc );
			cb->Call( isolate->GetCurrentContext(), Null( isolate ), 0, NULL );
		}
	}
}

struct imageAsyncTask: SackTask {
	class constructorSet *c;
	imageAsyncTask( class constructorSet *c ) : c( c ) {}
	void Run2( Isolate *isolate, Local<Context> context ) {
		imageAsyncmsg_( isolate, context, c );
	}
};

// The font dialog doesn't block: it shows and returns at once. Its update
// callback is for live previews; the result comes through the done callback
// (PickScaledFontWithDone) -- the font on OK, NULL on Cancel. It used to be
// run on a thread of its own with no callback, so JS got the immediate
// return (no choice yet) and the dialog's drawing ran off the JS thread.
// Now it's opened here, on the JS thread, and the done callback (fired from
// OK/Cancel, which PSI input delivers on the JS thread too) posts the result
// back through the existing async path.
static POINTER pickFontData;       // handleStatus writes these unconditionally
static size_t  pickFontDataSize;   // on one path, so they can't be NULL

static void CPROC fontPicked( uintptr_t psv, SFTFont font ) {
	class constructorSet* c = (class constructorSet*)psv;
	imageLocal.fontResult = font;
	if( c->ivm_holder )
		c->ivm_post( c->ivm_holder, std::make_unique<imageAsyncTask>( c ) );
	else
		uv_async_send( &c->fontAsync );
}

static void pickFont( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	if( args.Length() < 1 || !args[0]->IsFunction() ) {
		isolate->ThrowException( Exception::TypeError( localStringExternal( isolate,
			"sack.Image.Font.dialog( callback( font | null ) )" ) ) );
		return;
	}
	if( !c->fontResult.IsEmpty() ) {
		isolate->ThrowException( Exception::Error( localStringExternal( isolate,
			"sack.Image.Font.dialog: a font dialog is already open" ) ) );
		return;
	}
	extern void psiSetExtraInitConstructors( class constructorSet* c );
	psiSetExtraInitConstructors( c );
	c->priorThis.Reset( isolate, args.This() );
	c->fontResult.Reset( isolate, Local<Function>::Cast( args[0] ) );
	// Initialised once, here on the loop thread (libuv requires it). Ref'd
	// while a dialog is open so the loop waits for the answer, unref'd after.
	if( !c->ivm_holder ) {
		if( !c->fontAsyncActive ) {
			uv_async_init( uv_default_loop(), &c->fontAsync, imageAsyncmsg );
			c->fontAsyncActive = TRUE;
		}
		uv_ref( (uv_handle_t*)&c->fontAsync );
	}
	enableEventLoop( c );
	// No preview callback (preview fonts are temporary -- not safe to hand to
	// JS); fontPicked is the done callback: once, on OK or Cancel.
	PickScaledFontWithDone( 0, 0, NULL, NULL, &pickFontDataSize, &pickFontData, NULL
	                      , NULL, 0, fontPicked, (uintptr_t)c );
}

static void getColor( uintptr_t psv, CDATA color, LOGICAL ok ){
	class constructorSet* c = (class constructorSet* )psv;
	if( ok ){
		imageLocal.color = color;
		if( c->ivm_holder )
			c->ivm_post( c->ivm_holder, std::make_unique<imageAsyncTask>( c ) );
		else
			uv_async_send( &c->colorAsync );
	}
}

static uintptr_t colorPickThread( PTHREAD thread ) {
	return 0;
}

static void pickColor( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	c->priorThis.Reset( isolate, args.This() );
	c->imageResult.Reset( isolate, Local<Function>::Cast( args[0] ) );
	c->colorAsync.data = c;
	if( !c->colorAsyncActive) {
		c->colorAsyncActive = TRUE;
		if( !c->ivm_holder)
			uv_async_init( uv_default_loop(), &c->colorAsync, imageAsyncmsg );
	}
	PickColor( NULL, 0, NULL, getColor, (uintptr_t)c );

	ThreadTo( colorPickThread, (uintptr_t)c );
}


void ImageObject::Init( Local<Object> exports ) {
	InitInterfaces( SACK_GetProfileInt( NULL, "SACK/Video Render/Use OpenGL 2", 0 )
					, SACK_GetProfileInt( NULL, "SACK/Video Render/Use Vulkan", 0 ) );
	Isolate* isolate = Isolate::GetCurrent();
	class constructorSet* c = getConstructors( isolate );
	Local<Context> context = isolate->GetCurrentContext();
	Local<FunctionTemplate> imageTemplate;

	// Prepare constructor template
	imageTemplate = FunctionTemplate::New( isolate, New );
	imageTemplate->SetClassName( localStringExternal( isolate, "sack.Image" ) );
	imageTemplate->InstanceTemplate()->SetInternalFieldCount( 1 ); // 1 required for wrap

	// Prototype
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "Image", ImageObject::NewSubImage );

	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "reset", ImageObject::reset );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "fill", ImageObject::fill );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "fillOver", ImageObject::fillOver );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "line", ImageObject::line );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "lineOver", ImageObject::lineOver );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "plot", ImageObject::plot );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "plotOver", ImageObject::plotOver );

	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "drawImage", ImageObject::putImage );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "drawImageOver", ImageObject::putImageOver );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "drawImageMS", ImageObject::putImageMultiShaded );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "imageSurface", ImageObject::imageData );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "text", ImageObject::text );
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "putString", ImageObject::text );  // alias
	NODE_SET_PROTOTYPE_METHOD( imageTemplate, "drawShader", ImageObject::drawShader );

	imageTemplate->PrototypeTemplate()->SetAccessorProperty( localStringExternal( isolate, "png" )
		, FunctionTemplate::New( isolate, ImageObject::getPng )
		, Local<FunctionTemplate>(), (PropertyAttribute)(ReadOnly|DontDelete) );
	imageTemplate->PrototypeTemplate()->SetAccessorProperty( localStringExternal( isolate, "jpg" )
		, FunctionTemplate::New( isolate, ImageObject::getJpeg )
		, Local<FunctionTemplate>(), (PropertyAttribute)(ReadOnly | DontDelete) );
	imageTemplate->PrototypeTemplate()->SetAccessorProperty( localStringExternal( isolate, "jpgQuality" )
		, FunctionTemplate::New( isolate, ImageObject::getJpegQuality )
		, FunctionTemplate::New( isolate, ImageObject::setJpegQuality ), DontDelete );
	imageTemplate->PrototypeTemplate()->SetAccessorProperty( localStringExternal( isolate, "width" )
		, FunctionTemplate::New( isolate, ImageObject::getWidth )
		, Local<FunctionTemplate>(), (PropertyAttribute)(ReadOnly | DontDelete) );
	imageTemplate->PrototypeTemplate()->SetAccessorProperty( localStringExternal( isolate, "height" )
		, FunctionTemplate::New( isolate, ImageObject::getHeight )
		, Local<FunctionTemplate>(), (PropertyAttribute)(ReadOnly | DontDelete) );
	imageTemplate->PrototypeTemplate()->SetAccessorProperty(localStringExternal(isolate, "inverted")
		, FunctionTemplate::New(isolate, ImageObject::getInverted)
		, FunctionTemplate::New(isolate, ImageObject::setInverted), (PropertyAttribute)(DontDelete));

	c->ImageObject_tpl.Reset( isolate, imageTemplate );
	c->ImageObject_constructor.Reset( isolate, imageTemplate->GetFunction(context).ToLocalChecked() );
	SET_READONLY( exports, "Image", imageTemplate->GetFunction( context ).ToLocalChecked() );
	InitImageShader( isolate, exports );

	Local<FunctionTemplate> fontTemplate;
	fontTemplate = FunctionTemplate::New( isolate, FontObject::New );
	fontTemplate->SetClassName( localStringExternal( isolate, "sack.Image.Font" ) );
	fontTemplate->InstanceTemplate()->SetInternalFieldCount( 4+1 );

	// Prototype
	NODE_SET_PROTOTYPE_METHOD( fontTemplate, "measure", FontObject::measure );
	NODE_SET_PROTOTYPE_METHOD( fontTemplate, "save", FontObject::save );

	SET_READONLY_METHOD( fontTemplate->GetFunction(context).ToLocalChecked(), "load", FontObject::load );

	Local<FunctionTemplate> colorTemplate;

	// Prepare constructor template
	colorTemplate = FunctionTemplate::New( isolate, ColorObject::New );
	colorTemplate->SetClassName( localStringExternal( isolate, "sack.Image.Color" ) );
	colorTemplate->InstanceTemplate()->SetInternalFieldCount( 1 ); // 1 required for wrap

	NODE_SET_PROTOTYPE_METHOD( colorTemplate, "toString", ColorObject::toString );
#define SetAccessor(b,c,d) SetAccessorProperty( b, FunctionTemplate::New( isolate, c ), FunctionTemplate::New( isolate, d ), DontDelete )
	colorTemplate->PrototypeTemplate()->SetAccessor( localStringExternal( isolate, "r" )
		, ColorObject::getRed, ColorObject::setRed );
	colorTemplate->PrototypeTemplate()->SetAccessor( localStringExternal( isolate, "g" )
		, ColorObject::getGreen, ColorObject::setGreen );
	colorTemplate->PrototypeTemplate()->SetAccessor( localStringExternal( isolate, "b" )
		, ColorObject::getBlue, ColorObject::setBlue );
	colorTemplate->PrototypeTemplate()->SetAccessor( localStringExternal( isolate, "a" )
		, ColorObject::getAlpha, ColorObject::setAlpha );
	c->ColorObject_tpl.Reset( isolate, colorTemplate );
	c->ColorObject_constructor.Reset( isolate, colorTemplate->GetFunction(context).ToLocalChecked() );


	c->FontObject_tpl.Reset( isolate, fontTemplate );
	c->FontObject_constructor.Reset( isolate, fontTemplate->GetFunction(context).ToLocalChecked() );
	SET_READONLY( imageTemplate->GetFunction(context).ToLocalChecked(), "Font", fontTemplate->GetFunction(context).ToLocalChecked() );
	SET_READONLY_METHOD( fontTemplate->GetFunction(context).ToLocalChecked(), "dialog", pickFont );

	Local<Object> colors = Object::New( isolate );
	if( !g.pii ) g.pii = GetImageInterface();
	if( g.pii ) {
		SET_READONLY( colors, "white", makeColor( isolate, BASE_COLOR_WHITE ) );
		SET_READONLY( colors, "black", makeColor( isolate, BASE_COLOR_BLACK ) );
		SET_READONLY( colors, "green", makeColor( isolate, BASE_COLOR_GREEN ) );
		SET_READONLY( colors, "blue", makeColor( isolate, BASE_COLOR_BLUE ) );
		SET_READONLY( colors, "red", makeColor( isolate, BASE_COLOR_RED ) );
		SET_READONLY( colors, "darkBlue", makeColor( isolate, BASE_COLOR_DARKBLUE ) );
		SET_READONLY( colors, "cyan", makeColor( isolate, BASE_COLOR_CYAN ) );
		SET_READONLY( colors, "brown", makeColor( isolate, BASE_COLOR_BROWN ) );
		SET_READONLY( colors, "lightBrown", makeColor( isolate, BASE_COLOR_LIGHTBROWN ) );
		SET_READONLY( colors, "magenta", makeColor( isolate, BASE_COLOR_MAGENTA ) );
		SET_READONLY( colors, "lightGrey", makeColor( isolate, BASE_COLOR_LIGHTGREY ) );
		SET_READONLY( colors, "darkGrey", makeColor( isolate, BASE_COLOR_DARKGREY ) );
		SET_READONLY( colors, "lightBlue", makeColor( isolate, BASE_COLOR_LIGHTBLUE ) );
		SET_READONLY( colors, "lightGreen", makeColor( isolate, BASE_COLOR_LIGHTGREEN ) );
		SET_READONLY( colors, "lightCyan", makeColor( isolate, BASE_COLOR_LIGHTCYAN ) );
		SET_READONLY( colors, "lightRed", makeColor( isolate, BASE_COLOR_LIGHTRED ) );
		SET_READONLY( colors, "lightMagenta", makeColor( isolate, BASE_COLOR_LIGHTMAGENTA ) );
		SET_READONLY( colors, "yellow", makeColor( isolate, BASE_COLOR_YELLOW ) );
		SET_READONLY( colors, "orange", makeColor( isolate, BASE_COLOR_ORANGE ) );
		SET_READONLY( colors, "niceOrange", makeColor( isolate, BASE_COLOR_NICE_ORANGE ) );
		SET_READONLY( colors, "purple", makeColor( isolate, BASE_COLOR_PURPLE ) );
		SET_READONLY( colors, "transparent", makeColor( isolate, 0 ) );
		SET_READONLY( colors, "clear", makeColor( isolate, 0 ) );
	}
	Local<Function> i = imageTemplate->GetFunction(context).ToLocalChecked();
	SET_READONLY( i, "colors", colors );
	SET_READONLY( i, "Color", colorTemplate->GetFunction(context).ToLocalChecked() );
	SET_READONLY_METHOD( colorTemplate->GetFunction(context).ToLocalChecked(), "dialog", pickColor );

}
void ImageObject::getPng( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get( isolate );
	if( tpl->HasInstance( args.This() ) ) {
		ImageObject *obj = ObjectWrap::Unwrap<ImageObject>( args.This() );
		uint8_t *buf;
		size_t size;
		if( PngImageFile( obj->image, &buf, &size ) )
		{
#if ( NODE_MAJOR_VERSION >= 14 )
			//lprintf( "png backing store for:%p", buf );
			std::shared_ptr<BackingStore> bs = ArrayBuffer::NewBackingStore( (POINTER)buf, size, dontReleaseBufferBackingStore, NULL );
			Local<ArrayBuffer> arrayBuffer = ArrayBuffer::New( isolate, bs );
#else
			Local<ArrayBuffer> arrayBuffer = ArrayBuffer::New( isolate, buf, size );
#endif

			PARRAY_BUFFER_HOLDER holder = GetHolder();
			holder->o.Reset( isolate, arrayBuffer );
			holder->o.SetWeak<ARRAY_BUFFER_HOLDER>( holder, releaseBuffer, WeakCallbackType::kParameter );
			//lprintf( "(2)png backing store for:%p", buf );
			holder->buffer = buf;

			args.GetReturnValue().Set( arrayBuffer );
		}
	}
}
void ImageObject::getJpeg( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get( isolate );
	if( tpl->HasInstance( args.This() ) ) {

		ImageObject *obj = ObjectWrap::Unwrap<ImageObject>( args.This() );
		if (!obj->image) return;
		uint8_t *buf;
		size_t size;
		if( JpgImageFile( obj->image, &buf, &size, obj->jpegQuality ) )
		{
#if ( NODE_MAJOR_VERSION >= 14 )
			//lprintf( "jpg backing store for:%p", buf );
			std::shared_ptr<BackingStore> bs = ArrayBuffer::NewBackingStore( (POINTER)buf, size, dontReleaseBufferBackingStore, NULL );
			Local<ArrayBuffer> arrayBuffer = ArrayBuffer::New( isolate, bs );
#else
			Local<ArrayBuffer> arrayBuffer = ArrayBuffer::New( isolate, buf, size );
#endif
			PARRAY_BUFFER_HOLDER holder = GetHolder();
			holder->o.Reset( isolate, arrayBuffer );
			holder->o.SetWeak<ARRAY_BUFFER_HOLDER>( holder, freeBuffer, WeakCallbackType::kParameter );
			//lprintf( "(2)jpg backing store for:%p", buf );
			holder->buffer = buf;
			args.GetReturnValue().Set( arrayBuffer );
		}
	}
}

void ImageObject::getJpegQuality( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get( isolate );
	if( tpl->HasInstance( args.This() ) ) {
		ImageObject *obj = ObjectWrap::Unwrap<ImageObject>( args.This() );
		args.GetReturnValue().Set( Integer::New( isolate, obj->jpegQuality ) );
	}
}

void ImageObject::setJpegQuality( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	ImageObject *obj = ObjectWrap::Unwrap<ImageObject>( args.This() );
	obj->jpegQuality = (int)args[0]->IntegerValue(isolate->GetCurrentContext()).ToChecked();
}

void ImageObject::getWidth( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get( isolate );
	if( tpl->HasInstance( args.This() ) ) {
		ImageObject *obj = ObjectWrap::Unwrap<ImageObject>( args.This() );
		if( obj->image )
			args.GetReturnValue().Set( Integer::New( args.GetIsolate(), (int)obj->image->width ) );
	}
}

void ImageObject::getInverted(const FunctionCallbackInfo<Value>& args) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors(isolate);
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get(isolate);
	if (tpl->HasInstance(args.This())) {
		ImageObject* obj = ObjectWrap::Unwrap<ImageObject>(args.This());
		if (obj->image)
			args.GetReturnValue().Set(obj->image->flags & IF_FLAG_INVERTED ? True(isolate) : False(isolate));
	}
}

void ImageObject::setInverted(const FunctionCallbackInfo<Value>& args) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors(isolate);
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get(isolate);
	bool yesno = args[ 0 ]->BooleanValue( isolate );
	if (tpl->HasInstance(args.This())) {
		ImageObject* obj = ObjectWrap::Unwrap<ImageObject>(args.This());
		if (obj->image)
			if( yesno ) {
				if( !( obj->image->flags & IF_FLAG_INVERTED ) ) {
					FlipImage( obj->image );
				}
			} else {
				if( obj->image->flags & IF_FLAG_INVERTED ) {
					FlipImage( obj->image );
				}
			}
	}
}

void ImageObject::getHeight( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	Local<FunctionTemplate> tpl = c->ImageObject_tpl.Get( isolate );
	if( tpl->HasInstance( args.This() ) ) {
		ImageObject *obj = ObjectWrap::Unwrap<ImageObject>( args.This() );
		if( obj->image )
			args.GetReturnValue().Set( Integer::New( args.GetIsolate(), (int)obj->image->height ) );
	}
}

// Byte order the DECODERS write into memory: 0 = native/BGR (the order a
// Windows GDI 32bpp DIB wants), 1 = GL/hardware RGB.
//
// It is a volatile int inside the image interface, read per-decode by whichever
// loader DecodeMemoryToImage dispatches to on the content bytes (ImagePngFile
// and friends -- note PngImageFile is the ENCODER and does not consult it at
// all). So it has to be set before each load rather than once at startup:
// anything else sharing the process may have moved it in between.
//
// GL mode unconditionally. The compiled-in default splits on platform -- 1
// under _OPENGL_DRIVER, 0 otherwise -- which pairs with how each platform
// presents: a Windows GDI layered window blits an HBITMAP and needs BGR, while
// puregl2/Wayland hand bytes to the GPU and want RGB. This addon presents
// through the GPU, so there is no HBITMAP in the path and nothing wants native
// order.
//
// The consequence is deliberate and it is not local: imageSurface() now yields
// RGBA on every platform instead of BGRA-on-Windows. Anything that was
// compensating for the Windows order -- a swizzle in a shader, a channel flip
// when copying pixels out -- is now wrong and has to drop it. See also the
// image texture format in imglib-webgpu/driver_pipelines.cc, which still takes
// its format from the swapchain (BGRA on Windows) rather than from this flag.
static void setLoadColorMode( void ) {
	if( !g.pii ) g.pii = GetImageInterface();
	if( g.pii && g.pii->bGLColorMode )
		g.pii->bGLColorMode[0] = 1;
}

ImageObject::ImageObject( uint8_t *buf, size_t len ) {
	setLoadColorMode();
	image = DecodeMemoryToImage( buf, len );
}

ImageObject::ImageObject( const char *filename )  {
	setLoadColorMode();
	image = LoadImageFile( filename );
}

ImageObject::ImageObject( Image image ) {
	this->image = image;
}

ImageObject::ImageObject( int x, int y, int w, int h, ImageObject * within )  {
	// Inherit pii from the container — a sub-image on a webgpu-backed
	// surface should itself be webgpu-backed. (Top-level images default
	// to NULL = global interface.)
	pii = within ? within->pii : NULL;
	if( within )
	{
		container = within;
		image = MakeSubImage( within->image, x, y, w, h );
	}
	else {
		container = NULL;
		image = MakeImageFile( w, h );
	}
}

ImageObject::~ImageObject(void) {
	if( !external ) {
		lprintf( "Image has been garbage collected." );
		UnmakeImageFile( image );
	}
}

void ImageObject::New( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	class constructorSet* c = getConstructors( isolate );
	if( args.IsConstructCall() ) {

		int x = 0, y = 0, w = 1024, h = 768;
		ImageObject *parent = NULL;
		char *filename = NULL;
		ImageObject* obj = NULL;
		int argc = args.Length();
		if( argc > 0 ) {
			if( args[0]->IsUint8Array() ) {
				Local<Uint8Array> u8arr = args[0].As<Uint8Array>();
				Local<ArrayBuffer> myarr = u8arr->Buffer();
#if ( NODE_MAJOR_VERSION >= 14 )
				obj = new ImageObject( (uint8_t*)myarr->GetBackingStore()->Data(), myarr->ByteLength() );
#else				
				obj = new ImageObject( (uint8_t*)myarr->GetContents().Data(), myarr->ByteLength() );
#endif				
			} else if( args[0]->IsTypedArray() ) {
				Local<TypedArray> u8arr = args[0].As<TypedArray>();
				Local<ArrayBuffer> myarr = u8arr->Buffer();
#if ( NODE_MAJOR_VERSION >= 14 )
				obj = new ImageObject( (uint8_t*)myarr->GetBackingStore()->Data(), myarr->ByteLength() );
#else				
				obj = new ImageObject( (uint8_t*)myarr->GetContents().Data(), myarr->ByteLength() );
#endif				
			} else if( args[0]->IsArrayBuffer() ) {
				Local<ArrayBuffer> myarr = args[0].As<ArrayBuffer>();
#if ( NODE_MAJOR_VERSION >= 14 )
				obj = new ImageObject( (uint8_t*)myarr->GetBackingStore()->Data(), myarr->ByteLength() );
#else				
				obj = new ImageObject( (uint8_t*)myarr->GetContents().Data(), myarr->ByteLength() );
#endif				
			} else if( args[0]->IsNumber() )
				w = (int)args[0]->NumberValue(context).ToChecked();
			else if (args[0]->IsUndefined()) {
				isolate->ThrowException(Exception::Error(localStringExternal(isolate, "Bad argument to image width:undefined.")));
				return;
			} else {
				String::Utf8Value fName( isolate, args[0]->ToString(context).ToLocalChecked() );
				filename = StrDup( *fName );
			}
		}
		if( !filename && !obj ) {
			if( argc > 1 ) {
				h = (int)args[1]->NumberValue(context).ToChecked();
			}
			if( argc > 2 ) {
				parent = ImageObject::Unwrap( isolate, args[2] );
			}
			if( argc > 3 ) {
				x = (int)args[3]->NumberValue(context).ToChecked();
			}
			if( argc > 4 ) {
				y = (int)args[4]->NumberValue(context).ToChecked();
			}
		}
		// Invoked as constructor: `new MyObject(...)`
		if( !obj ) {
			if( filename )
				obj = new ImageObject( filename );
			else
				obj = new ImageObject( x, y, w, h, parent );
		}
		obj->_this.Reset( isolate, args.This() );
		obj->Wrap( args.This() );
		args.GetReturnValue().Set( args.This() );

	}
	else {
		// Invoked as plain function `MyObject(...)`, turn into construct call.
		int argc = args.Length();
		Local<Value> *argv = new Local<Value>[argc];
		for( int n = 0; n < argc; n++ )
			argv[n] = args[n];

		Local<Function> cons = Local<Function>::New( isolate, c->ImageObject_constructor );
		args.GetReturnValue().Set( cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked() );
		delete[] argv;
	}
}

void ImageObject::NewSubImage( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	if( args.IsConstructCall() ) {

		int x = 0, y = 0, w = 1024, h = 768;
		ImageObject *parent = ObjectWrap::Unwrap<ImageObject>( args.This() );
		int argc = args.Length();
		int arg_ofs = 0;
		if( argc > 0 ) {
			if( args[0]->IsObject() ) {
				ImageObject *argParent = ImageObject::Unwrap( isolate, args[0] );
				if( argParent ) parent = argParent;
				arg_ofs = 1;
			}
		if( (argc+arg_ofs) > 0 )
			x = (int)args[0+arg_ofs]->NumberValue(context).ToChecked();
		}
		if( (argc + arg_ofs) > 1 ) {
			y = (int)args[1 + arg_ofs]->NumberValue(context).ToChecked();
		}
		if( (argc + arg_ofs) > 2 ) {
			w = (int)args[2 + arg_ofs]->NumberValue(context).ToChecked();
		}
		if( (argc + arg_ofs) > 3 ) {
			h = (int)args[3 + arg_ofs]->NumberValue(context).ToChecked();
		}

		// Invoked as constructor: `new MyObject(...)`
		ImageObject* obj;
		obj = new ImageObject( x, y, w, h, parent );

		obj->Wrap( args.This() );
		args.GetReturnValue().Set( args.This() );
	}
	else {
		// Invoked as plain function `MyObject(...)`, turn into construct call.
		int argc = args.Length();
		Local<Value> *argv = new Local<Value>[argc+1];
		int n;
		for( n = 0; n < argc; n++ )
			argv[n+1] = args[n];
		argv[0] = args.This();

    class constructorSet* c = getConstructors( isolate );
    Local<Function> cons = Local<Function>::New( isolate, c->ImageObject_constructor );
		args.GetReturnValue().Set( cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked() );
		delete[] argv;
	}
}


Local<Object> ImageObject::NewImage( Isolate*isolate, Image image, LOGICAL external ) {
	return NewImage( isolate, image, external, NULL );
}

Local<Object> ImageObject::NewImage( Isolate*isolate, Image image, LOGICAL external,
                                      struct image_interface_tag *pii )
{
	ImageObject* obj;
	int argc = 0;
	Local<Value> *argv = new Local<Value>[argc];
	class constructorSet* c = getConstructors( isolate );
	Local<Function> cons = Local<Function>::New( isolate, c->ImageObject_constructor );
	Local<Object> lo = cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked();
	obj = ObjectWrap::Unwrap<ImageObject>( lo );
	obj->image    = image;
	obj->external = external;
	obj->pii      = pii;
	delete[] argv;
	return lo;
}

ImageObject * ImageObject::MakeNewImage( Isolate*isolate, Image image, LOGICAL external ) {
	// Invoked as constructor: `new MyObject(...)`
	ImageObject* obj;

	int argc = 0;
	Local<Value> *argv = new Local<Value>[argc];
	class constructorSet* c = getConstructors( isolate );
	Local<Function> cons = Local<Function>::New( isolate, c->ImageObject_constructor );
	Local<Object> lo = cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked();
	obj = ObjectWrap::Unwrap<ImageObject>( lo );
	obj->image = image;
	obj->external = external;
	return obj;
}


void ImageObject::reset( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	PIMAGE_INTERFACE pii = IMG_INTF(io);
	// Prefer the dedicated ResetImageBuffers entry — for the webgpu
	// driver it invalidates the cached bundle and clears the op-list,
	// which is what "reset" actually means. Fall back to BlatColor with
	// 0 if the active driver doesn't implement reset (the puregl2 /
	// CPU sack.image cases). With premultiplied output that's a no-op
	// blit, but it matches the historical semantics there.
	if( pii->_ResetImageBuffers )
		pii->_ResetImageBuffers( io->image, FALSE );
	else
		pii->_BlatColor( io->image, 0, 0, io->image->width, io->image->height, 0 );
}

void ImageObject::fill( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int argc = args.Length();
	int x = 0, y = 0, w = io->image->width, h = io->image->height, c = BASE_COLOR_BLACK;
	if( argc == 1 ) {
		if( args[0]->IsObject() ) {
			ColorObject *co = ColorObject::Unwrap( isolate, args[0] );
			if( co ) c = co->color;
		} else if( args[0]->IsUint32() )
			c = (int)args[0]->Uint32Value(context).ToChecked();
		else if( args[0]->IsNumber() )
			c = (int)args[0]->NumberValue(context).ToChecked();
		else
			c = 0;
		x = 0;
		y = 0;
		w = io->image->width;
		h = io->image->height;
	} else {
		if( argc > 0 ) {
			x = (int)args[0]->NumberValue(context).ToChecked();
		}
		if( argc > 1 ) {
			y = (int)args[1]->NumberValue(context).ToChecked();
		}
		if( argc > 2 ) {
			w = (int)args[2]->NumberValue(context).ToChecked();
		}
		if( argc > 3 ) {
			h = (int)args[3]->NumberValue(context).ToChecked();
		}
		if( argc > 4 ) {
			if( args[4]->IsObject() ) {
				ColorObject *co = ColorObject::Unwrap( isolate, args[4] );
				if( co ) c = co->color;
			} else if( args[4]->IsUint32() )
				c = (int)args[4]->Uint32Value(context).ToChecked();
			else if( args[4]->IsNumber() )
				c = (int)args[4]->NumberValue(context).ToChecked();
			else
				c = 0;
		}
	}
	IMG_INTF(io)->_BlatColor( io->image, x, y, w, h, c );
}

// surface.text( str, x, y[, color[, font[, background[, height]]]] )
//
// Routes through PutStringFontEx on the per-image pii. On a webgpu-bound
// surface (renderer has a webgpu context), this fires sack's font cache
// machinery: AllocateCharacterSpace allocates a cell on the per-font atlas,
// the glyph is rasterized into the cell via the CPU code path, and the
// terminal BlotImage routes back through the image's reverse_interface
// (= our webgpu driver) to record a textured quad sampling the atlas.
void ImageObject::text( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int argc = args.Length();
	if( argc < 1 || !args[ 0 ]->IsString() ) {
		isolate->ThrowException( Exception::TypeError( localStringExternal(
			isolate, "text(str, x, y, color?, font?, background?, height?)" ) ) );
		return;
	}
	String::Utf8Value str( isolate, args[ 0 ] );
	int     x         = ( argc > 1 ) ? (int)args[ 1 ]->IntegerValue( context ).FromMaybe( 0 ) : 0;
	int     y         = ( argc > 2 ) ? (int)args[ 2 ]->IntegerValue( context ).FromMaybe( 0 ) : 0;
	CDATA   color     = 0xFFFFFFFFu;   // opaque white default
	CDATA   background = 0;            // transparent default
	SFTFont font      = NULL;          // resolved → GetDefaultFont() below
	int     height    = 0;             // 0 = use font's natural height

	if( argc > 3 ) {
		if( args[ 3 ]->IsObject() ) {
			ColorObject *cobj = ColorObject::Unwrap( isolate, args[ 3 ] );
			if( cobj ) color = cobj->color;
		} else {
			color = (CDATA)args[ 3 ]->Uint32Value( context ).FromMaybe( color );
		}
	}
	if( argc > 4 ) {
		FontObject *fobj = FontObject::Unwrap( isolate, args[ 4 ] );
		if( fobj ) font = fobj->font;
	}
	if( argc > 5 ) {
		if( args[ 5 ]->IsObject() ) {
			ColorObject *bobj = ColorObject::Unwrap( isolate, args[ 5 ] );
			if( bobj ) background = bobj->color;
		} else {
			background = (CDATA)args[ 5 ]->Uint32Value( context ).FromMaybe( background );
		}
	}
	if( argc > 6 )
		height = (int)args[ 6 ]->IntegerValue( context ).FromMaybe( 0 );

	PIMAGE_INTERFACE pii = IMG_INTF(io);
	if( !font ) font = pii->_GetDefaultFont();
	if( !height ) height = (int)pii->_GetFontHeight( font );
	pii->_PutStringFontEx( io->image, x, y, height, color, background,
		(CTEXTSTR)*str, (size_t)str.length(), font );
}

void ImageObject::fillOver( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	int argc = args.Length();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int x = 0, y = 0, w = io->image->width, h = io->image->height, c = BASE_COLOR_BLACK;
	if( argc > 0 ) {
		x = (int)args[0]->NumberValue(context).ToChecked();
	}
	if( argc > 1 ) {
		y = (int)args[1]->NumberValue(context).ToChecked();
	}
	if( argc > 2 ) {
		w = (int)args[2]->NumberValue(context).ToChecked();
	}
	if( argc > 3 ) {
		h = (int)args[3]->NumberValue(context).ToChecked();
	}
	if( argc > 4 ) {
		if( args[4]->IsObject() ) {
			ColorObject *co = ColorObject::Unwrap( isolate, args[4] );
			if( co ) c = co->color;
		}
		else if( args[4]->IsUint32() )
			c = (int)args[4]->Uint32Value(context).ToChecked();
		c = (int)args[4]->NumberValue(context).ToChecked();
	}
	IMG_INTF(io)->_BlatColorAlpha( io->image, x, y, w, h, c );
}

void ImageObject::plot( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	int argc = args.Length();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int x = 0, y = 0, c = BASE_COLOR_BLACK;
	if( argc > 0 ) {
		x = (int)args[0]->NumberValue(context).ToChecked();
	}
	if( argc > 1 ) {
		y = (int)args[1]->NumberValue(context).ToChecked();
	}
	if( argc > 2 ) {
		if( args[2]->IsObject() ) {
			ColorObject *co = ColorObject::Unwrap( isolate, args[2] );
			if( co ) c = co->color;
		}
		else if( args[2]->IsUint32() )
			c = (int)args[2]->Uint32Value(context).ToChecked();
		else
			c = (int)args[2]->NumberValue(context).ToChecked();
	}
	IMG_INTF(io)->_plot( io->image, x, y, c );
}

void ImageObject::plotOver( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	int argc = args.Length();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int x = 0, y = 0, c = BASE_COLOR_BLACK;
	if( argc > 0 ) {
		x = (int)args[0]->NumberValue(context).ToChecked();
	}
	if( argc > 1 ) {
		y = (int)args[1]->NumberValue(context).ToChecked();
	}
	if( argc > 2 ) {
		if( args[2]->IsObject() ) {
			ColorObject *co = ColorObject::Unwrap( isolate, args[2] );
			if( co ) c = co->color;
		}
		else if( args[2]->IsUint32() )
			c = (int)args[2]->Uint32Value(context).ToChecked();
		else
			c = (int)args[2]->NumberValue(context).ToChecked();
	}
	IMG_INTF(io)->_plotalpha( io->image, x, y, c );
}

void ImageObject::line( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	int argc = args.Length();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int x = 0, y = 0, xTo = 100, yTo = 100, c = BASE_COLOR_BLACK;
	if( argc > 0 ) {
		x = (int)args[0]->NumberValue(context).ToChecked();
	}
	if( argc > 1 ) {
		y = (int)args[1]->NumberValue(context).ToChecked();
	}
	if( argc > 2 ) {
		xTo = (int)args[2]->NumberValue(context).ToChecked();
	}
	if( argc > 3 ) {
		yTo = (int)args[3]->NumberValue(context).ToChecked();
	}
	if( argc > 4 ) {
		if( args[4]->IsObject() ) {
			ColorObject *co = ColorObject::Unwrap( isolate, args[4] );
			if( co ) c = co->color;
		}
		else if( args[4]->IsUint32() )
			c = (int)args[4]->Uint32Value(context).ToChecked();
		else
			c = (int)args[4]->NumberValue(context).ToChecked();
	}
	if( x == xTo )
		IMG_INTF(io)->_do_vline( io->image, x, y, yTo, c );
	else if( y == yTo )
		IMG_INTF(io)->_do_hline( io->image, y, x, xTo, c );
	else
		IMG_INTF(io)->_do_line( io->image, x, y, xTo, yTo, c );
}

void ImageObject::lineOver( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int argc = args.Length();
	int x = 0, y = 0, xTo = 100, yTo = 100, c = BASE_COLOR_BLACK;
	if( argc > 0 ) {
		x = (int)args[0]->NumberValue(context).ToChecked();
	}
	if( argc > 1 ) {
		y = (int)args[1]->NumberValue(context).ToChecked();
	}
	if( argc > 2 ) {
		xTo = (int)args[2]->NumberValue(context).ToChecked();
	}
	if( argc > 3 ) {
		yTo = (int)args[3]->NumberValue(context).ToChecked();
	}
	if( argc > 4 ) {
		if( args[4]->IsObject() ) {
			ColorObject *co = ColorObject::Unwrap( isolate, args[4] );
			if( co ) c = co->color;
		}
		else if( args[4]->IsUint32() )
			c = (int)args[4]->Uint32Value(context).ToChecked();
		else
			c = (int)args[4]->NumberValue(context).ToChecked();
	}
	if( x == xTo )
		IMG_INTF(io)->_do_vlineAlpha( io->image, x, y, yTo, c );
	else if( y == yTo )
		IMG_INTF(io)->_do_hlineAlpha( io->image, y, x, xTo, c );
	else
		IMG_INTF(io)->_do_lineAlpha( io->image, x, y, xTo, yTo, c );
}

// {x, y output
// w, h} output
// {x, y input
// w, h} input
void ImageObject::putImage( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int argc = args.Length();
	ImageObject *ii;// = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int x = 0, y = 0, xAt = 0, yAt = 0;
	int w = io->image->width, h = io->image->height;
	if( argc > 0 ) {
		ii = ImageObject::Unwrap( isolate, args[0] );
		if( !ii || !ii->image ) {
			lprintf( "Bad First parameter, must be an image to put? got a non Image" );
			return;
		}
		else {
			w = ii->image->width;
			h = ii->image->height;
		}
	}
	else {
		lprintf("Bad First parameter, must be an image to put? not enough arguments" );
		// throw error ?
		return;
	}
	if( argc > 2 ) {
		x = (int)args[1]->NumberValue(context).ToChecked();
		y = (int)args[2]->NumberValue(context).ToChecked();
	}
	else {
		x = 0;
		y = 0;
		//isolate->ThrowException( Exception::Error( localStringExternal( isolate, "Required parameters for position missing." ) ) );
		//return;
	}
	if( argc > 3 ) {
		xAt = (int)args[3]->NumberValue(context).ToChecked();

		if( argc > 4 ) {
			yAt = (int)args[4]->NumberValue(context).ToChecked();
		}
		else {
			isolate->ThrowException( Exception::Error( localStringExternal( isolate, "Required parameters for position missing." ) ) );
			return;
		}
		if( argc > 5 ) {
			w = (int)args[5]->NumberValue(context).ToChecked();
			if( argc > 6 ) {
				h = (int)args[6]->NumberValue(context).ToChecked();
			}
			if( argc > 7 ) {
				int ow, oh;
		
				ow = xAt;
				oh = yAt;
				xAt = w;
				yAt = h;
				if( argc > 7 ) {
					w = (int)args[7]->NumberValue(context).ToChecked();
					if( w < 0 ) w = ii->image->width;
				}
				if( argc > 8 ) {
					h = (int)args[8]->NumberValue(context).ToChecked();
					if( h < 0 ) h = ii->image->height;
				}
				if( ow && oh && w && h )
					IMG_INTF(io)->_BlotScaledImageSizedEx( io->image, ii->image, x, y, ow, oh, xAt, yAt, w, h, 1, BLOT_COPY );
			}
			else
				IMG_INTF(io)->_BlotImageSizedEx( io->image, ii->image, x, y, xAt, yAt, w, h, 0, BLOT_COPY );
		}
		else  {
			w = xAt; 
			h = yAt;
			IMG_INTF(io)->_BlotImageSizedEx( io->image, ii->image, x, y, 0, 0, w, h, 0, BLOT_COPY );
		}
	}
	else
		IMG_INTF(io)->_BlotImageEx( io->image, ii->image, x, y, 0, BLOT_COPY );
}

void ImageObject::putImageOver( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	ImageObject *ii;// = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int argc = args.Length();
	int x = 0, y = 0, xAt, yAt, w, h;
	if( argc > 0 ) {
		ii = ImageObject::Unwrap( isolate, args[0] );
		if( !ii || !ii->image ) {
			lprintf( "Bad first parameter, must be an image to put" );
			return;
		}
	}
	if( argc > 1 ) {
		x = (int)args[1]->NumberValue(context).ToChecked();
	}
	if( argc > 2 ) {
		y = (int)args[2]->NumberValue(context).ToChecked();
	}
	if( argc > 3 ) {
		xAt = (int)args[ 3 ]->NumberValue( context ).ToChecked();

		if( argc > 4 ) {
			yAt = (int)args[ 4 ]->NumberValue( context ).ToChecked();
		} else {
			isolate->ThrowException(
			     Exception::Error( localStringExternal( isolate, "Required parameters for position missing." ) ) );
			return;
		}
		if( argc > 5 ) {
			w = (int)args[ 5 ]->NumberValue( context ).ToChecked();
			if( argc > 6 ) {
				h = (int)args[ 6 ]->NumberValue( context ).ToChecked();
			}
			if( argc > 7 ) {
				int ow, oh;

				ow  = xAt;
				oh  = yAt;
				xAt = w;
				yAt = h;
				if( argc > 7 ) {
					w = (int)args[ 7 ]->NumberValue( context ).ToChecked();
					if( w < 0 )
						w = ii->image->width;
				}
				if( argc > 8 ) {
					h = (int)args[ 8 ]->NumberValue( context ).ToChecked();
					if( h < 0 )
						h = ii->image->height;
				}
				if( ow && oh && w && h )
					IMG_INTF(io)->_BlotScaledImageSizedEx( io->image, ii->image, x, y, ow, oh, xAt, yAt, w, h, ALPHA_TRANSPARENT
					                      , BLOT_COPY );
			} else
				IMG_INTF(io)->_BlotImageSizedEx( io->image, ii->image, x, y, xAt, yAt, w, h, ALPHA_TRANSPARENT, BLOT_COPY );
		} else {
			w = xAt;
			h = yAt;
			IMG_INTF(io)->_BlotImageSizedEx( io->image, ii->image, x, y, 0, 0, w, h, ALPHA_TRANSPARENT, BLOT_COPY );
		}
	}
	else
		IMG_INTF(io)->_BlotImageEx( io->image, ii->image, x, y, ALPHA_TRANSPARENT, BLOT_COPY );
}

// {x, y output
// w, h} output
// {x, y input
// w, h} input
void ImageObject::putImageMultiShaded( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int argc = args.Length();
	ImageObject *ii;// = ObjectWrap::Unwrap<ImageObject>( args.This() );
	int x = 0, y= 0, xAt, yAt;
	int w, h;
	if( argc > 3 ) {
		ii = ImageObject::Unwrap( isolate, args[0] );
		if( !ii || !ii->image ) {
			lprintf( "Bad First paraemter, must be an image to put?" );
			return;
		}
		else {
			w = ii->image->width;
			h = ii->image->height;
		}
	}
	else {
		// throw error ?
		return;
	}
	if( argc > 5 ) {
		x = (int)args[1]->NumberValue(context).ToChecked();
		y = (int)args[2]->NumberValue(context).ToChecked();
	}
	else {
		x = 0;
		y = 0;
		//isolate->ThrowException( Exception::Error( localStringExternal( isolate, "Required parameters for position missing." ) ) );
		//return;
	}

	int r = args[argc-3]->Int32Value(context).ToChecked();
	int grn = args[ argc - 2 ]->Int32Value( context ).ToChecked();
	int b   = args[ argc - 1 ]->Int32Value( context ).ToChecked();

	if( argc > 6 ) {
		xAt = (int)args[3]->NumberValue(context).ToChecked();

		if( argc > 7 ) {
			yAt = (int)args[4]->NumberValue(context).ToChecked();
		}
		else {
			isolate->ThrowException( Exception::Error( localStringExternal( isolate, "Required parameters for position missing." ) ) );
			return;
		}
		if( argc > 8 ) {
			w = (int)args[5]->NumberValue(context).ToChecked();
			if( argc > 9 ) {
				h = (int)args[6]->NumberValue(context).ToChecked();
			}
			if( argc > 10 ) {
				int ow, oh;
		
				ow = xAt;
				oh = yAt;
				xAt = w;
				yAt = h;
				if( argc > 10 ) {
					w = (int)args[ 7 ]->NumberValue( context ).ToChecked();
					if( w < 0 )
						w = ii->image->width;
				} else
					w = ii->image->width;
				if( argc > 11 ) {
					h = (int)args[ 8 ]->NumberValue( context ).ToChecked();
					if( h < 0 )
						h = ii->image->height;
				} else
					h = ii->image->height;
				if( ow && oh && w && h )
					IMG_INTF(io)->_BlotScaledImageSizedEx( io->image, ii->image, x, y, ow, oh, xAt, yAt, w, h, ALPHA_TRANSPARENT, BLOT_MULTISHADE, r, grn, b );
			}
			else
				IMG_INTF(io)->_BlotImageSizedEx( io->image, ii->image, x, y, xAt, yAt, w, h, ALPHA_TRANSPARENT, BLOT_MULTISHADE, r, grn
				                , b );
		}
		else  {
			w = xAt; 
			h = yAt;
			IMG_INTF(io)->_BlotImageSizedEx( io->image, ii->image, x, y, 0, 0, w, h, ALPHA_TRANSPARENT, BLOT_MULTISHADE, r, grn, b );
		}
	}
	else
		IMG_INTF(io)->_BlotImageEx( io->image, ii->image, x, y, ALPHA_TRANSPARENT, BLOT_MULTISHADE, r, grn, b );
}


void ImageObject::imageData( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );

	//Context::Global()
	size_t length;
#if ( NODE_MAJOR_VERSION >= 14 )
	//lprintf( "IMAGE backing store for:%p", (POINTER)GetImageSurface( io->image ) );
	std::shared_ptr<BackingStore> bs = ArrayBuffer::NewBackingStore( (POINTER)GetImageSurface( io->image ), length=io->image->height * io->image->pwidth * sizeof(CDATA), dontReleaseBufferBackingStore, NULL);
	Local<ArrayBuffer> ab =
		ArrayBuffer::New( isolate, bs );
#else	
	Local<ArrayBuffer> ab =
		ArrayBuffer::New( isolate,
			GetImageSurface( io->image ),
			length = io->image->height * io->image->pwidth * sizeof( CDATA ) );
#endif				

	Local<Uint8Array> ui = Uint8Array::New( ab, 0, length );

	args.GetReturnValue().Set( ui );
}



FontObject::~FontObject() {
}

FontObject::FontObject( const char *filename, int w, int h, int flags ) {
   font = InternalRenderFontFile( filename, w, h, NULL, NULL, flags );
}

FontObject::FontObject(  ) {
	font = NULL;
}

void FontObject::New( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	if( args.IsConstructCall() ) {

		int w = 24, h = 24;
		int flags = 0;   // was uninitialized: without a 4th arg, stack garbage became style bits (bold/italic/...)
		char *filename = NULL;

		int argc = args.Length();

		if( argc > 0 ) {
			String::Utf8Value fName( isolate, args[0]->ToString(context).ToLocalChecked() );
			filename = StrDup( *fName );
		} else {
			FontObject* obj;
			obj = new FontObject();
			obj->Wrap( args.This() );
			args.GetReturnValue().Set( args.This() );
			return;
		}

		if( argc > 1 ) {
			w = (int)args[1]->NumberValue(context).ToChecked();
		}
		if( argc > 2 ) {
			h = (int)args[2]->NumberValue(context).ToChecked();
		}
		if( argc >3 ) {
			flags = (int)args[3]->NumberValue(context).ToChecked();
		}
		else
			flags = 3;

		// Invoked as constructor: `new MyObject(...)`
		FontObject* obj;
		if (filename) {
			obj = new FontObject(filename, w, h, flags);

			obj->Wrap(args.This());
			args.GetReturnValue().Set(args.This());
		}

	}
	else {
		// Invoked as plain function `MyObject(...)`, turn into construct call.
		int argc = args.Length();
		Local<Value> *argv = new Local<Value>[argc];
		for( int n = 0; n < argc; n++ )
			argv[n] = args[n];

		class constructorSet* c = getConstructors( isolate );
		Local<Function> cons = Local<Function>::New( isolate, c->FontObject_constructor );
		args.GetReturnValue().Set( cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked() );
		delete[] argv;
	}
}


void FontObject::measure( const FunctionCallbackInfo<Value> &args ) {
	//Isolate *isolate = args.GetIsolate();
	//FontObject *fo   = ObjectWrap::Unwrap<FontObject>( args.This() );
	//int argc         = args.Length();
	lprintf( "Font measure is incomplete.." );
}

void FontObject::save( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	FontObject *fo = ObjectWrap::Unwrap<FontObject>( args.This() );
	String::Utf8Value fName( isolate, args[0]->ToString(context).ToLocalChecked() );
	size_t dataLen;
	POINTER data;
	GetFontRenderData( fo->font, &data, &dataLen );
	if( data && dataLen ) {
		FILE *out = sack_fopen( 0, *fName, "wb" );
		if( out ) {
			sack_fwrite( data, dataLen, 1, out );
			sack_fclose( out );
		}
	}
}

void FontObject::load( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	String::Utf8Value fName( isolate, args[0]->ToString(context).ToLocalChecked() );
	//int argc = args.Length();

	size_t dataLen;
	PFONTDATA data = NULL;
	FILE *out = sack_fopen( 0, *fName, "rb" );
	if( !out ) return;   // undefined: no saved font
	dataLen = sack_fsize( out );
	// The saved data is the dialog's text description ("pick,..."), written
	// without its terminator; parse it from a NUL-terminated copy.
	data = (PFONTDATA)NewArray( uint8_t, dataLen + 1 );
	sack_fread( data, dataLen, 1, out );
	sack_fclose( out );
	((uint8_t*)data)[dataLen] = 0;

	FRACTION one = { 1,1 };
	// Not released: the renderer may keep this as the font's description
	// (what save() writes back).
	SFTFont font = RenderScaledFontData( data, &one, &one );
	if( !font || !GetFontHeight( font ) ) return;   // undefined: unreadable / unrenderable

	class constructorSet* c = getConstructors( isolate );
	Local<Function> cons = Local<Function>::New( isolate, c->FontObject_constructor );
	Local<Object> result;
	args.GetReturnValue().Set( result = cons->NewInstance( isolate->GetCurrentContext(), 0, NULL ).ToLocalChecked() );

	FontObject *fo = ObjectWrap::Unwrap<FontObject>( result );
	fo->font = font;

}




ColorObject::~ColorObject() {
}
ColorObject::ColorObject() {
	color = 0xFFCCFFFF;
}
ColorObject::ColorObject( int r,int grn, int b, int a ) {
	color = MakeAlphaColor( r, grn, b, a );
}
ColorObject::ColorObject( CDATA r ) {
	color = r;
}

bool ColorObject::isColor( Isolate *isolate, Local<Object> object ) {
	class constructorSet* c = getConstructors( isolate );
	Local<FunctionTemplate> colorTpl = c->ColorObject_tpl.Get( isolate );
	return colorTpl->HasInstance( object );
}

CDATA ColorObject::getColor( Local<Object> object ) {
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( object );
	return co->color;
}

Local<Object> ColorObject::makeColor( Isolate *isolate, CDATA rgba ) {
	class constructorSet* c = getConstructors( isolate );
	Local<Function> cons = Local<Function>::New( isolate, c->ColorObject_constructor );
	Local<Object> _color = cons->NewInstance( isolate->GetCurrentContext(), 0, NULL ).ToLocalChecked();
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( _color );
	co->color = rgba;
	return _color;
}

void ColorObject::toString( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
	char buf[128];
	snprintf( buf, 128, "{r:%d,g:%d,b:%d,a:%d}", RedVal( co->color ), GreenVal( co->color ), BlueVal( co->color ), AlphaVal( co->color ) );
	args.GetReturnValue().Set( localStringExternal( isolate, buf ) );
}

void ColorObject::New( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	if( args.IsConstructCall() ) {
		int r, grn, b, a;
		int argc = args.Length();

		ColorObject* obj;
		if( argc == 1 ) {
			if( args[0]->IsObject() ) {
				Local<Object> o = args[0].As<Object>();  // IsObject() tested above
				r = (int)o->Get( context, localStringExternal( isolate, "r" ) ).ToLocalChecked()->NumberValue(context).ToChecked();
				grn = (int)o->Get( context, localStringExternal( isolate, "g" ) ).ToLocalChecked()->NumberValue(context).ToChecked();
				b = (int)o->Get( context, localStringExternal( isolate, "b" ) ).ToLocalChecked()->NumberValue(context).ToChecked();
				a = (int)o->Get( context, localStringExternal( isolate, "a" ) ).ToLocalChecked()->NumberValue(context).ToChecked();
				obj = new ColorObject( r,grn,b,a );

			}
			else if( args[0]->IsUint32() ) {
				r = (int)args[0]->Uint32Value(context).ToChecked();
				obj = new ColorObject( r );
			}
			else if( args[0]->IsNumber() ) {
				r = (int)args[0]->NumberValue(context).ToChecked();
				obj = new ColorObject( SetAlpha( r, 255 ) );
			}
			else if( args[0]->IsString() ) {
				// parse string color....
				//Config
				isolate->ThrowException(Exception::Error(localStringExternal(isolate, "String parameter to color constructor isn't handled yet...")));
				return;

			} else {
				isolate->ThrowException( Exception::Error(
				     localStringExternal( isolate, "Parameter to color constructor isn't handled yet..." ) ) );
				return;
			}


		}
		else if( argc == 4 ) {
			r = (int)args[0]->NumberValue(context).ToChecked();
			grn = (int)args[1]->NumberValue(context).ToChecked();
			b = (int)args[2]->NumberValue(context).ToChecked();
			a = (int)args[3]->NumberValue(context).ToChecked();
			obj = new ColorObject( r, grn, b, a );
		}
		else {
			obj = new ColorObject();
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

		class constructorSet* c = getConstructors( isolate );
		Local<Function> cons = Local<Function>::New( isolate, c->ColorObject_constructor );
		args.GetReturnValue().Set( cons->NewInstance( isolate->GetCurrentContext(), argc, argv ).ToLocalChecked() );
		delete[] argv;
	}
}


void ColorObject::getRed( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	if( c->ColorObject_tpl.Get( isolate )->HasInstance( args.This() ) ) {
		ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
		args.GetReturnValue().Set( Integer::New( isolate, RedVal( co->color ) ) );
	}
}
void ColorObject::getGreen( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	if( c->ColorObject_tpl.Get( isolate )->HasInstance( args.This() ) ) {
		ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
		args.GetReturnValue().Set( Integer::New( isolate, GreenVal( co->color ) ) );
	}
}
void ColorObject::getBlue( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	//Local<Context> context = isolate->GetCurrentContext();
	class constructorSet* c = getConstructors( isolate );
	if( c->ColorObject_tpl.Get( isolate )->HasInstance( args.This() ) ) {
		ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
		args.GetReturnValue().Set( Integer::New( isolate, BlueVal( co->color ) ) );
	}
}
void ColorObject::getAlpha( const FunctionCallbackInfo<Value>& args ) {
	Isolate* isolate = args.GetIsolate();
	class constructorSet* c = getConstructors( isolate );
	//Local<Context> context = isolate->GetCurrentContext();
	if( c->ColorObject_tpl.Get( isolate )->HasInstance( args.This() ) ) {
		ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
		args.GetReturnValue().Set( Integer::New( isolate, AlphaVal( co->color ) ) );
	}
}
void ColorObject::setRed( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
	double val = args[0]->NumberValue(context).ToChecked();
	if( val < 0 ) val = 0;
	else if( val > 255 ) val = 255;
	if( val > 0 && val < 1.0 ) val = 255 * val;
	co->color = SetRedValue( co->color, (COLOR_CHANNEL)val );
}
void ColorObject::setGreen( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
	double val = args[0]->NumberValue(context).ToChecked();
	if( val < 0 ) val = 0;
	else if( val > 255 ) val = 255;
	if( val > 0 && val < 1.0 ) val = 255 * val;
	co->color = SetGreenValue( co->color, (COLOR_CHANNEL)val );
}
void ColorObject::setBlue( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
	double val = args[0]->NumberValue(context).ToChecked();
	if( val < 0 ) val = 0;
	else if( val > 255 ) val = 255;
	if( val > 0 && val < 1.0 ) val = 255 * val;
	co->color = SetBlueValue( co->color, (COLOR_CHANNEL)val );
}
void ColorObject::setAlpha( const FunctionCallbackInfo<Value>&  args ) {
	Isolate* isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ColorObject *co = ObjectWrap::Unwrap<ColorObject>( args.This() );
	double val = args[0]->NumberValue(context).ToChecked();
	if( val < 0 ) val = 0;
	else if( val > 255 ) val = 255;
	if( val > 0 && val <= 1.0 ) val = 255 * val;
	co->color = SetAlphaValue( co->color, (COLOR_CHANNEL)val );
}


void ImageObject::shutdown( class constructorSet* c ) {
	if( c->ivm_holder ) {

	}else {
		if( c->colorAsyncActive )
			uv_close( (uv_handle_t*)&c->colorAsync, NULL );
		if( c->fontAsyncActive )
			uv_close( (uv_handle_t*)&c->fontAsync, NULL );
	}

}

//-------------------------------------------------------
// sack.ImageShader -- a custom-shader op for webgpu-drawn images.
//
//   const sh = new sack.ImageShader( wgsl, { uniformSize: 16, storageSize: 0 } );
//   sh.writeUniform( float32Array [, byteOffset] );
//   sh.writeStorage( uint32Array  [, byteOffset] );
//   image.drawShader( sh, x, y, w, h );      // inside that image's draw
//
// The WGSL defines fn shade( in : CustomIn ) -> vec4<f32>; see
// imglib-webgpu/local.h. Writes need no repaint: the bundle reads the
// buffers every frame.
//-------------------------------------------------------

#include <string>
#include <vector>

namespace sack { namespace image {
	struct webgpu_custom_shader;
	struct webgpu_custom_shader *webgpu_custom_shader_create( const char *wgsl,
	                                                          uint32_t uniform_size,
	                                                          uint32_t storage_size,
	                                                          struct webgpu_cell_sheet *sheet,
	                                                          char *err, size_t errlen );
	struct webgpu_cell_sheet *webgpu_cell_sheet_create( SFTFont font, uint32_t capacity );
	void     webgpu_cell_sheet_release( struct webgpu_cell_sheet *s );
	uint32_t webgpu_cell_sheet_slot   ( struct webgpu_cell_sheet *s, uint32_t rune );
	void     webgpu_cell_sheet_info   ( struct webgpu_cell_sheet *s, uint32_t *cell_w, uint32_t *cell_h,
	                                    uint32_t *cols, uint32_t *rows, uint32_t *capacity, uint32_t *used );
	Image    webgpu_cell_sheet_image  ( struct webgpu_cell_sheet *s );
	void webgpu_custom_shader_release( struct webgpu_custom_shader *s );
	void webgpu_custom_shader_write_uniform( struct webgpu_custom_shader *s, uint32_t offset,
	                                         const void *data, size_t len );
	void webgpu_custom_shader_write_storage( struct webgpu_custom_shader *s, uint32_t offset,
	                                         const void *data, size_t len );
	void webgpu_image_draw_custom( Image dest, int32_t x, int32_t y, uint32_t w, uint32_t h,
	                               struct webgpu_custom_shader *shader );
}}

class ImageShaderObject : public node::ObjectWrap {
public:
	struct sack::image::webgpu_custom_shader *shader = NULL;
	void wrap( Local<Object> o ) { Wrap( o ); }   // Wrap is protected
	~ImageShaderObject() {
		if( shader ) sack::image::webgpu_custom_shader_release( shader );
	}
};

// Type check by a tag in internal field 1 (ObjectWrap owns field 0), not by
// FunctionTemplate::HasInstance against a static Persistent: if the image
// module initializes more than once, the static is re-pointed at a new
// template while the read-only export keeps the first constructor, and every
// real instance then fails HasInstance.
static int imageShaderTag, cellSheetTag;
static void *unwrapTagged( Local<Value> v, int *tag ) {
	if( !v->IsObject() ) return NULL;
	Local<Object> o = v.As<Object>();
	if( o->InternalFieldCount() < 2 ) return NULL;
	if( o->GetAlignedPointerFromInternalField( 1 ) != tag ) return NULL;
	return o->GetAlignedPointerFromInternalField( 0 );
}

//-------------------------------------------------------
// sack.CellSheet( [font] [, capacity] ) -- a fixed-cell glyph sheet.
//   .cellWidth .cellHeight .cols .rows .capacity .used
//   .slot( codePoint | string )  -> slot of one code point (assigned on first use)
//   .slots( string )             -> Uint32Array, one slot per code point
//   .image                       -> the CPU copy, as a sack.Image (for viewing)
// Bind it to an ImageShader with { sheet } (texture at @binding(2), nearest
// sampler at @binding(3)). Slot N sits at ( N % cols, N / cols ) * cell.
//-------------------------------------------------------

class CellSheetObject : public node::ObjectWrap {
public:
	struct sack::image::webgpu_cell_sheet *sheet = NULL;
	void wrap( Local<Object> o ) { Wrap( o ); }
	~CellSheetObject() {
		if( sheet ) sack::image::webgpu_cell_sheet_release( sheet );
	}
};

static CellSheetObject *unwrapCellSheet( Isolate *isolate, Local<Value> v ) {
	return unwrapTagged( v, &cellSheetTag )
		? node::ObjectWrap::Unwrap<CellSheetObject>( v.As<Object>() ) : NULL;
}

static void CellSheet_New( const FunctionCallbackInfo<Value>& args ) {
	Isolate *isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	if( !args.IsConstructCall() ) {
		isolate->ThrowException( Exception::TypeError( localStringExternal( isolate,
			"new sack.CellSheet( [font] [, capacity] )" ) ) );
		return;
	}
	SFTFont font = NULL;
	uint32_t capacity = 0;
	for( int i = 0; i < args.Length(); i++ ) {
		if( args[i]->IsNumber() ) capacity = (uint32_t)args[i]->NumberValue( context ).FromMaybe( 0 );
		else if( args[i]->IsObject() ) {
			FontObject *fo = FontObject::Unwrap( isolate, args[i] );
			if( fo ) font = fo->font;
		}
	}
	struct sack::image::webgpu_cell_sheet *s = sack::image::webgpu_cell_sheet_create( font, capacity );
	if( !s ) {
		isolate->ThrowException( Exception::Error( localStringExternal( isolate,
			"CellSheet: no WebGPU device yet (create it after the canvas is configured),"
			" or the font has no size (failed to load?)" ) ) );
		return;
	}
	CellSheetObject *obj = new CellSheetObject();
	obj->sheet = s;
	obj->wrap( args.This() );
	args.This()->SetAlignedPointerInInternalField( 1, &cellSheetTag );
	args.GetReturnValue().Set( args.This() );
}

static void CellSheet_info( const FunctionCallbackInfo<Value>& args, int which ) {
	CellSheetObject *obj = unwrapCellSheet( args.GetIsolate(), args.This() );
	if( !obj ) return;
	uint32_t v[6] = {};
	sack::image::webgpu_cell_sheet_info( obj->sheet, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5] );
	args.GetReturnValue().Set( v[which] );
}
static void CellSheet_cellWidth ( const FunctionCallbackInfo<Value>& a ) { CellSheet_info( a, 0 ); }
static void CellSheet_cellHeight( const FunctionCallbackInfo<Value>& a ) { CellSheet_info( a, 1 ); }
static void CellSheet_cols      ( const FunctionCallbackInfo<Value>& a ) { CellSheet_info( a, 2 ); }
static void CellSheet_rows      ( const FunctionCallbackInfo<Value>& a ) { CellSheet_info( a, 3 ); }
static void CellSheet_capacity  ( const FunctionCallbackInfo<Value>& a ) { CellSheet_info( a, 4 ); }
static void CellSheet_used      ( const FunctionCallbackInfo<Value>& a ) { CellSheet_info( a, 5 ); }

// Code points of a JS string (UTF-16, surrogate pairs joined).
static void forEachCodePoint( Isolate *isolate, Local<String> s, std::vector<uint32_t> &out ) {
	int n = s->Length();
	std::vector<uint16_t> u( n );
	s->Write( isolate, u.data(), 0, n, String::NO_NULL_TERMINATION );
	for( int i = 0; i < n; i++ ) {
		uint32_t c = u[i];
		if( c >= 0xD800 && c < 0xDC00 && i + 1 < n && u[i+1] >= 0xDC00 && u[i+1] < 0xE000 ) {
			c = 0x10000 + ( ( c - 0xD800 ) << 10 ) + ( u[i+1] - 0xDC00 );
			i++;
		}
		out.push_back( c );
	}
}

static void CellSheet_slot( const FunctionCallbackInfo<Value>& args ) {
	Isolate *isolate = args.GetIsolate();
	CellSheetObject *obj = unwrapCellSheet( isolate, args.This() );
	if( !obj || args.Length() < 1 ) return;
	uint32_t rune = 0;
	if( args[0]->IsString() ) {
		std::vector<uint32_t> cps;
		forEachCodePoint( isolate, args[0].As<String>(), cps );
		if( cps.size() ) rune = cps[0];
	} else if( args[0]->IsNumber() )
		rune = (uint32_t)args[0].As<Number>()->Value();
	args.GetReturnValue().Set( sack::image::webgpu_cell_sheet_slot( obj->sheet, rune ) );
}

static void CellSheet_slots( const FunctionCallbackInfo<Value>& args ) {
	Isolate *isolate = args.GetIsolate();
	CellSheetObject *obj = unwrapCellSheet( isolate, args.This() );
	if( !obj || args.Length() < 1 || !args[0]->IsString() ) return;
	std::vector<uint32_t> cps;
	forEachCodePoint( isolate, args[0].As<String>(), cps );
	Local<ArrayBuffer> ab = ArrayBuffer::New( isolate, cps.size() * 4 );
	uint32_t *dst = (uint32_t *)ab->GetBackingStore()->Data();
	for( size_t i = 0; i < cps.size(); i++ )
		dst[i] = sack::image::webgpu_cell_sheet_slot( obj->sheet, cps[i] );
	args.GetReturnValue().Set( Uint32Array::New( ab, 0, cps.size() ) );
}

static void CellSheet_image( const FunctionCallbackInfo<Value>& args ) {
	Isolate *isolate = args.GetIsolate();
	CellSheetObject *obj = unwrapCellSheet( isolate, args.This() );
	if( !obj ) return;
	Image img = sack::image::webgpu_cell_sheet_image( obj->sheet );
	if( img ) args.GetReturnValue().Set( ImageObject::NewImage( isolate, img, TRUE ) );
}

static void InitCellSheet( Isolate *isolate, Local<Object> exports ) {
	Local<Context> context = isolate->GetCurrentContext();
	Local<FunctionTemplate> tpl = FunctionTemplate::New( isolate, CellSheet_New );
	tpl->SetClassName( localStringExternal( isolate, "sack.CellSheet" ) );
	tpl->InstanceTemplate()->SetInternalFieldCount( 2 );
	NODE_SET_PROTOTYPE_METHOD( tpl, "slot",  CellSheet_slot );
	NODE_SET_PROTOTYPE_METHOD( tpl, "slots", CellSheet_slots );
	Local<ObjectTemplate> proto = tpl->PrototypeTemplate();
#define CS_GETTER( name, fn ) proto->SetAccessorProperty( localStringExternal( isolate, name ), \
		FunctionTemplate::New( isolate, fn ), Local<FunctionTemplate>(), (PropertyAttribute)( ReadOnly | DontDelete ) )
	CS_GETTER( "cellWidth",  CellSheet_cellWidth );
	CS_GETTER( "cellHeight", CellSheet_cellHeight );
	CS_GETTER( "cols",       CellSheet_cols );
	CS_GETTER( "rows",       CellSheet_rows );
	CS_GETTER( "capacity",   CellSheet_capacity );
	CS_GETTER( "used",       CellSheet_used );
	CS_GETTER( "image",      CellSheet_image );
#undef CS_GETTER
	SET_READONLY( exports, "CellSheet", tpl->GetFunction( context ).ToLocalChecked() );
}

static ImageShaderObject *unwrapImageShader( Isolate *isolate, Local<Value> v ) {
	return unwrapTagged( v, &imageShaderTag )
		? node::ObjectWrap::Unwrap<ImageShaderObject>( v.As<Object>() ) : NULL;
}

static uint32_t optUint( Isolate *isolate, Local<Object> o, const char *name ) {
	Local<Context> context = isolate->GetCurrentContext();
	Local<Value> v;
	if( o->Get( context, String::NewFromUtf8( isolate, name ).ToLocalChecked() ).ToLocal( &v )
	    && v->IsNumber() )
		return (uint32_t)v.As<Number>()->Value();
	return 0;
}

static void ImageShader_New( const FunctionCallbackInfo<Value>& args ) {
	Isolate *isolate = args.GetIsolate();
	if( !args.IsConstructCall() || args.Length() < 1 || !args[0]->IsString() ) {
		isolate->ThrowException( Exception::TypeError( localStringExternal( isolate,
			"new sack.ImageShader( wgsl, { uniformSize, storageSize } )" ) ) );
		return;
	}
	String::Utf8Value code( isolate, args[0] );
	uint32_t usize = 0, ssize = 0;
	struct sack::image::webgpu_cell_sheet *sheet = NULL;
	if( args.Length() > 1 && args[1]->IsObject() ) {
		Local<Object> o = args[1].As<Object>();
		usize = optUint( isolate, o, "uniformSize" );
		ssize = optUint( isolate, o, "storageSize" );
		Local<Value> sv;
		if( o->Get( isolate->GetCurrentContext(), localStringExternal( isolate, "sheet" ) ).ToLocal( &sv )
		    && !sv->IsNullOrUndefined() ) {
			CellSheetObject *cs = unwrapCellSheet( isolate, sv );
			if( !cs ) {
				isolate->ThrowException( Exception::TypeError( localStringExternal( isolate,
					"ImageShader: sheet must be a sack.CellSheet" ) ) );
				return;
			}
			sheet = cs->sheet;
		}
	}
	char err[2048];
	struct sack::image::webgpu_custom_shader *s =
		sack::image::webgpu_custom_shader_create( *code, usize, ssize, sheet, err, sizeof( err ) );
	if( !s ) {
		if( err[0] ) {
			std::string msg = std::string( "ImageShader WGSL:\n" ) + err;
			isolate->ThrowException( Exception::SyntaxError(
				String::NewFromUtf8( isolate, msg.c_str() ).ToLocalChecked() ) );
		} else
			isolate->ThrowException( Exception::Error( localStringExternal( isolate,
				"ImageShader: no WebGPU device yet -- create it after the canvas is configured" ) ) );
		return;
	}
	ImageShaderObject *obj = new ImageShaderObject();
	obj->shader = s;
	obj->wrap( args.This() );
	args.This()->SetAlignedPointerInInternalField( 1, &imageShaderTag );
	args.GetReturnValue().Set( args.This() );
}

// (bufferSource [, byteOffset]) -> bytes from a TypedArray / DataView / ArrayBuffer.
static void ImageShader_write( const FunctionCallbackInfo<Value>& args, int storage ) {
	Isolate *isolate = args.GetIsolate();
	ImageShaderObject *obj = unwrapImageShader( isolate, args.This() );
	if( !obj || !obj->shader || args.Length() < 1 ) return;
	const uint8_t *data = NULL;
	size_t len = 0;
	if( args[0]->IsArrayBufferView() ) {
		Local<ArrayBufferView> v = args[0].As<ArrayBufferView>();
		data = (const uint8_t *)v->Buffer()->GetBackingStore()->Data() + v->ByteOffset();
		len  = v->ByteLength();
	} else if( args[0]->IsArrayBuffer() ) {
		Local<ArrayBuffer> b = args[0].As<ArrayBuffer>();
		data = (const uint8_t *)b->GetBackingStore()->Data();
		len  = b->ByteLength();
	} else {
		isolate->ThrowException( Exception::TypeError( localStringExternal( isolate,
			"ImageShader write: expected a TypedArray or ArrayBuffer" ) ) );
		return;
	}
	uint32_t offset = ( args.Length() > 1 && args[1]->IsNumber() )
		? (uint32_t)args[1].As<Number>()->Value() : 0;
	if( storage ) sack::image::webgpu_custom_shader_write_storage( obj->shader, offset, data, len );
	else          sack::image::webgpu_custom_shader_write_uniform( obj->shader, offset, data, len );
}
static void ImageShader_writeUniform( const FunctionCallbackInfo<Value>& args ) { ImageShader_write( args, 0 ); }
static void ImageShader_writeStorage( const FunctionCallbackInfo<Value>& args ) { ImageShader_write( args, 1 ); }

void InitImageShader( Isolate *isolate, Local<Object> exports ) {
	Local<Context> context = isolate->GetCurrentContext();
	Local<FunctionTemplate> tpl = FunctionTemplate::New( isolate, ImageShader_New );
	tpl->SetClassName( localStringExternal( isolate, "sack.ImageShader" ) );
	tpl->InstanceTemplate()->SetInternalFieldCount( 2 );
	NODE_SET_PROTOTYPE_METHOD( tpl, "writeUniform", ImageShader_writeUniform );
	NODE_SET_PROTOTYPE_METHOD( tpl, "writeStorage", ImageShader_writeStorage );
	SET_READONLY( exports, "ImageShader", tpl->GetFunction( context ).ToLocalChecked() );
	InitCellSheet( isolate, exports );
}

void ImageObject::drawShader( const FunctionCallbackInfo<Value>& args ) {
	Isolate *isolate = args.GetIsolate();
	Local<Context> context = isolate->GetCurrentContext();
	ImageObject *io = ObjectWrap::Unwrap<ImageObject>( args.This() );
	ImageShaderObject *sh = args.Length() > 0 ? unwrapImageShader( isolate, args[0] ) : NULL;
	if( !io || !io->image || !sh ) {
		isolate->ThrowException( Exception::TypeError( localStringExternal( isolate,
			"image.drawShader( shader, x, y, w, h )" ) ) );
		return;
	}
	int32_t  x = args.Length() > 1 ? (int32_t)args[1]->NumberValue( context ).FromMaybe( 0 ) : 0;
	int32_t  y = args.Length() > 2 ? (int32_t)args[2]->NumberValue( context ).FromMaybe( 0 ) : 0;
	uint32_t w = args.Length() > 3 ? (uint32_t)args[3]->NumberValue( context ).FromMaybe( 0 ) : io->image->width;
	uint32_t h = args.Length() > 4 ? (uint32_t)args[4]->NumberValue( context ).FromMaybe( 0 ) : io->image->height;
	sack::image::webgpu_image_draw_custom( io->image, x, y, w, h, sh->shader );
}
