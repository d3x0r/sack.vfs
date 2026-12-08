#ifndef __SACK_GUI_RENDER_MODULE_H
#define __SACK_GUI_RENDER_MODULE_H

#include <unordered_set>

class RenderObject : public node::ObjectWrap{

public:
	PRENDERER r; // this control
	PTHREAD  eventThread;
	//int drawn;
	int updated;
	int closed;
	// True once getContext("webgpu") has run. Drives whether the surface
	// ImageObject built for the draw callback is bound to webgpu.image
	// rather than the global default — i.e. whether JS-side surface.fill()
	// etc. record into render bundles or mutate the CPU pixmap.
	int has_webgpu_context;
	// Per-object render interface override, like ImageObject::pii. NULL →
	// the global g.pdi (OS windows). Set to webgpu.render when this object
	// wraps a webgpu.render virtual renderer -- e.g. a PSI frame's
	// renderer from frame.renderer -- whose PRENDERER is not an OS window
	// and must never reach the OS interface. See RINTF/RCALL in the .cc.
	struct render_interface_tag *pri;
	Persistent<Object> surface; // used to pass to draw callback
	Persistent<Object> this_;

public:

	static void Init( Local<Object> exports );
	static void sigint( void );
	RenderObject( int attr, const char *caption, int w, int h, int x, int y, RenderObject *parent );
	void setRenderer( PRENDERER r );

	static void New( const FunctionCallbackInfo<Value>& args );

	static void getCoordinate( const FunctionCallbackInfo<Value>& args );
	static void setCoordinate( const FunctionCallbackInfo<Value>& args );

	static void show( const FunctionCallbackInfo<Value>& args );

	static void hide( const FunctionCallbackInfo<Value>& args );
	static void reveal( const FunctionCallbackInfo<Value>& args );
	static void redraw( const FunctionCallbackInfo<Value>& args );
	static void update( const FunctionCallbackInfo<Value>& args );

	static void setDraw( const FunctionCallbackInfo<Value>& args );
	static void setMouse( const FunctionCallbackInfo<Value>& args );
	static void setTouch( const FunctionCallbackInfo<Value> &args );
	static void setPen( const FunctionCallbackInfo<Value> &args );
	static void setKey( const FunctionCallbackInfo<Value> &args );
	static void close( const FunctionCallbackInfo<Value>& args );
	void do_close( void );
	static void on( const FunctionCallbackInfo<Value>& args );
	static void off(const FunctionCallbackInfo<Value>& args);
	static void getContext(const FunctionCallbackInfo<Value>& args);
	static void getImage( const FunctionCallbackInfo<Value>& args );
	static void setPose( const FunctionCallbackInfo<Value>& args );
	static void getDisplay( const FunctionCallbackInfo<Value>& args );
	static void is3D( const FunctionCallbackInfo<Value>& args );
	static void lockMouse(const FunctionCallbackInfo<Value>& args);
	static void unlockMouse(const FunctionCallbackInfo<Value>& args);
	static void showMouse(const FunctionCallbackInfo<Value>& args);
	static void hideMouse(const FunctionCallbackInfo<Value>& args);


   ~RenderObject();

    bool ivm_hosted;
	class constructorSet *c;
	uv_async_t async; // keep this instance around for as long as we might need to do the periodic callback

	//1) Expose a function in the addon to allow Node to set the Javascript cb that will be periodically called back to :
	PERSISTENT_FUNCTION cbInitEvent; // event callback        ()  // return true/false to allow creation
	PERSISTENT_FUNCTION cbMouse; // event callback        ()  // return true/false to allow creation
	PERSISTENT_FUNCTION cbTouch;     // event callback        ()  // return true/false to allow creation
	PERSISTENT_FUNCTION cbPen; // event callback        ()  // return true/false to allow creation
	PERSISTENT_FUNCTION cbKey;   // event callback        ()  // return true/false to allow creation
	PERSISTENT_FUNCTION cbDraw; // event callback        ()  // return true/false to allow creation

	// Browser-shaped events. Each is its own slot so JS code can mix
	// existing "mouse"/"key" handlers with new "mouseDown" etc. without
	// stepping on each other.
	PLIST cbMouseDown_listeners = nullptr;
	PLIST cbMouseUp_listeners = nullptr;
	PLIST cbMouseMove_listeners = nullptr;
	PLIST cbWheel_listeners = nullptr;
	PLIST cbKeyDown_listeners = nullptr;
	PLIST cbKeyUp_listeners = nullptr;

	// Per-renderer state for synthesizing browser-shaped events from
	// sack's "current bitmask" model.
	uint32_t lastMouseButtons_ = 0;
	int32_t  lastMouseX_       = 0;
	int32_t  lastMouseY_       = 0;
	bool     hasLastMousePos_  = false;
	// Set while pointer lock is held. vidlib then delivers deltas rather than
	// positions, so the movement below must not be derived by subtracting --
	// differentiating a delta cancels real motion against the recentre.
	bool     mouseRelative_    = false;
	std::unordered_set<uint32_t> keysHeld_;


	PLINKQUEUE receive_queue;
	Isolate* isolate;


};


#endif