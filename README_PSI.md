


# GUI Interface objects

Building GUI extensions use 'npm run build-gui' or 'npm run build-gui-debug'  Which will download SACK from Github and build against the full library instead of a partial amalgamation.

```
var sack = require( 'sack.vfs' );
```

| Interface | Description |
|-----|------|
| Image | Handles loading, creating, and simple image manipulation methods. |
| Image.Color | namespace to create color objects to interact with display.  Internally, depending on the driver, format changes from ARGB to ABRG potentially. |
| Render | A way to open a window which can display images |
| Intershell | Interactive shell, higher level application thing that allows dynamic page layout configurations |
| Frame | Entry point for GUI controls |
| Registration | Namespace for defining new control types which can be created on Frames. |

## Image Methods

```
var imageFromFile = sack.Image( "image file.jpg" ); // handles bmp, gif, png, jpeg formats.
var imageFromBuffer = sack.Image( UInt8Array or TypedArray or ArrayBuffer ); // attempts to decompress image data contained in passed buffer.
var imageRaw = sack.Image( 100, 100 ); // creates a new image of specified width, height
var imageSubImage = sack.Image( 100, 100, otherImage, 10, 10 ); // creates new image of width, height starting at x, y in otherImage.

```

Image constructor can be passed either a string which is treated as a filename and the specified image is loaded.  It can be passed a binary buffer
which is treated as the contents of a file and is attempted to be decoded.  Specifying a width and height alone will create a new blank image.
A sub image can be created in another existing image by specifying the image and x, y position to start at.  This last operation can be done 
by using the Image method on an existing image also.


| Image Methods | arguments | description |
|-----|-----|----|
| Image | (x, y, width, height ) | Creates a image within the current image.  Operations on this image are clipped within the region specified |
| reset | () | Clear an image to transparent black (0,0,0,0). On a webgpu-bound surface this also releases the retained render bundle. |
| fill | ( x, y, width, height, color ) | fill a region of an image with a simple color.  |
| fillOver | ( x, y, width, height, color ) | fill a region of an image with a simple color; if color is semi-transparent applies color over existing image data.  |
| line | ( x1, y1, x2, y2, color ) | Draw a straight line in specified color.|
| lineOver | ( x1, y1, x2, y2, color ) | Draw a straight line in specified color.  If color is semi-transparent, applies color alpha over existing image data.|
| plot | ( x, y, color ) | set a pixel on the output image to specified color. |
| plotOver | (x, y, color ) | set a pixel on the output image to specified color.   If color is semi-transparent, applies color alpha over existing image data.|
| drawImage | ( image [, x, y [, xAt, yAt [,width, height]]] ) or ( image [, x, y, width, height, xAt, yAt , source_width, source_height ) | Sets the specified image into the 'this' image.  Draw at x, y (0,0 if not specified), starting at position (xAt, yAt) in the source IMage (0,0 if not specified), for a width and height specified (otherwise full image width, height.  If all parameters are specified, scales the portion of the source image to the target image.  )
| drawImageOver | (same as drawImage) | Same as drawImage, except applies alpha in source image to overlay the new image over the existin content in image. |
| imageSurface | () | Gets a uint8arry which is the underlaying image buffer.  PIxel format is typically [r,g,b,a].  If a lot of custom pixels are to be updated, this is far more efficient to update than using plot or plotOver methods.| 
| text / putString | ( str, x, y [, color [, font [, background [, height]]]] ) | Draw text onto the image at (x,y). Defaults: color = opaque white, font = `GetDefaultFont`, background = transparent, height = font's natural height. On a webgpu-bound surface this routes through sack's font cache → atlas → GPU texture sample. | 
| png | read-only accessor | Gets the image data as an ArrayBuffer, converted using PNG compression.  The quality of compression can be controlled using the jpgQuality accessor. |
| jpg | read-only accessor | Gets the image data as an ArrayBuffer, converted using JPEG compression.  The quality of compression can be controlled using the jpgQuality accessor. |
| jpegQuality | integer between 0-100, default is 78 | This controls the quality factor of jpeg compression |
| width | readonly accessor | Gets image width |
| height | readonly accessor | Gets image height |

### Color methods

```
var colorFromInteger = sack.Image.Color( 0xFF995522 ); //creates a color from specifed integer 0xAARRGGBB
var colorFromObject = sack.Image.Color( { a: 255, r:128, g: 64, b: 100 } ); // creates color from specified parts.  Clamped to 0-255.
var colorFromObjectFloat = sack.Image.Color( { a: 0.9, r:0.5, g: 0.25, b: 0.37 } ); // creates color from specified parts.  Clamped to 0-255.  The value 1, unfortunatly is treated as integer 1 for the above 0-255 value.
var colorFromString = sack.Image.Color( "Some string" ); // Unimplemented.
var colorFromDialog = sack.Image.Color.dialog( callback );  // callback is passed a color object representing the picked color
```

There are some constant colors already builtin in Image.colors.[color name]

| Color accessors | description |
|-----|-----|
| r | get/set red channel |
| g | get/set green channel |
| b | get/set blue channel |
| a | get/set alpha channel |

| Color Methods | arguments | description |
|---|---|---|
|  toString| () | gets color in a string format |


### Font methods

```
var font = sack.Image.Font.dialog( callback );  // callback is passed a font object represenging the font selected 
font.save( "Picked font" );
var font = sack.Image.Font( &lt;font name&gt;, width, height, render flags (0-3 for mono, 4bit, 8bit render) ); 

var font = sack.Image.Font.load( "Picked Font" );

```

When creating a font by name, it can either be the name of a font, or a filename that contains a font.

| Font Method | Parameters | Description | 
|----|-----|----|
| load  | (filename)  | Load a font from a file |


| Font Method | Parameters | Description | 
|----|-----|----|
| measure  | (string)  | /* unfinished; should result with some { width : xx, height: yy } type object */ |
| save  | (filename)  | Save font description to a file |


## Render Methods

Render constructor takes several optional parameters. 

( title [, x, y [, w, h [, parent Renderer]]] ) 

TItle is a text string set as the window's caption/title string.  X and Y control where the window is opened (-1, -1 uses a system default).
W and H control the width and height of the window (-1, -1 uses a system default).  parent renderer is a renderer that this one is opened over.
This should guarantee stacking order, and is semi-modal, that events will not be sent to the parent renderer while the child is open.

The full positional form is `( title, x, y, width, height, parent, attributes )`.  Defaults are
`x=0, y=0, width=1024, height=768, parent=null`, and `attributes` defaults to
`DISPLAY_ATTRIBUTE_LAYERED`.

Renderer can also be constructed with a single options-object argument: `new sack.Renderer({ title, x, y, width, height, flags, parent })` — equivalent to the positional form, just nicer to read.
`flags` and `style` are accepted as aliases for the same attribute word; pick whichever reads
better.  If the first argument is a non-string object this form is used and any further positional
arguments are ignored.

| Renderer Methods | Arguments | description |
|----|----|----|
| getImage | () | returns a sack.Image which is the surface of this renderer |
| getContext | (typeString) | WebGPU context creation. `'webgpu'` returns a [GPUCanvasContext](#webgpu-surface-integration) for this renderer. Side-effect: flags the display image as a GPU final-render target and installs the [imglib-webgpu](src/gui/imglib-webgpu/README_PSI_webgpu.md) driver as the surface's reverse interface so subsequent draws (including text via the font cache) record into render bundles instead of mutating CPU pixmap memory. |
| setDraw | ( callback ) | callback function is passed a sack.Image which can be drawn on.  Once this function returns, the content is updated to the display. |
| setMouse | (callback) | callback function is passed an event object containing { x, y, b } which is the mouse event x, y position within the surface of this renderer, and the button events.  Button values are defined in  sack.button.[left/right/middle/scroll_down/scroll_up].  This is the low-level single-callback form; for DOM-shaped events use `on("mousedown")` etc. below. |
| setKey | (callback) | callback function is passed an encoded integer value of the key.  (needs more work to improve interfacing)  For DOM-shaped events use `on("keydown")`/`on("keyup")`. |
| setTouch | (callback) | callback is passed an array of touch points for the surface. |
| setPen | (callback) | callback is passed pen/stylus events; the event object carries a `pressure` field in addition to position. |
| setPose | ( position[3] [, rotation[3] [, scale [, maxDistance]]] ) or ( null ) | Place this renderer's surface in 3D space as a virtual (in-world) panel — used for the WebGPU/XR panel path.  `rotation` defaults to `[0,0,0]` and `scale` to `1.0`.  A fourth argument sets the maximum interaction distance.  Pass `null` (or no arguments) to clear the pose and return the renderer to a flat host window.  Returns `true` on success. |
| show | () | show the renderer.  This must be called before the window will be displayed. |
| hide | () | hide the renderer.  Does not close the renderer, but stops showing it on the display. |
| reveal | () | reveal the renderer.   Meant to be used after hide() to restore it to the screen.  (might also be show()? ). |
| redraw | () | trigger an event to the renderer which will invoke the draw callback specified. |
| update | () or (x, y, width, height ) | Specify the position of the display which is meant to be updated.  Can be used within the draw callback function for partial updates.  If no arguments are specified, full display is updated.|
| close | () | Close the renderer.  Releases all resources for the renderer.  Ends event loop for display, so application can exit. |
| lockMouse | () | Capture the pointer to this renderer (pointer-lock); subsequent mouse events report `movementX`/`movementY` deltas rather than absolute motion.  `requestPointerLock()` in the DOM shim maps to this. |
| unlockMouse | () | Release a pointer lock taken by `lockMouse()`. |
| hideMouse | () | Hide the mouse cursor over this renderer. |
| showMouse | () | Restore a cursor hidden by `hideMouse()`. |
| on | ( eventName, callback ) | Add an event listener by name.  Accepts both the low-level single-slot names ("draw", "mouse", "touch", "pen", "key") and the DOM-shaped multi-listener names listed below. |
| off | ( eventName [, callback] ) | Remove a listener added with `on()`, matching the same names. |

### Events

`on()`/`off()` accept two families of names.  The low-level names — `"draw"`, `"mouse"`,
`"touch"`, `"pen"`, `"key"` — are the same single-callback slots as the matching `setX()` methods.
The DOM-shaped names keep a list of listeners and are passed an event object modelled on the
browser equivalent:

| Event name | aliases | event object |
|----|----|----|
| `mousedown` | `mouseDown` | mouse event (below) |
| `mouseup` | `mouseUp` | mouse event |
| `mousemove` | `mouseMove` | mouse event |
| `wheel` | `DOMMouseScroll`, `mousewheel` | mouse event, plus `deltaX`/`deltaY`/`deltaZ` and `deltaMode` (always `0` — pixels) |
| `keydown` | `keyDown` | key event (below) |
| `keyup` | `keyUp` | key event |

Mouse events carry `type`, `clientX`/`clientY`, `offsetX`/`offsetY` (both equal to the position
within this renderer's surface), `movementX`/`movementY`, `button`, `buttons`, and the
`shiftKey`/`ctrlKey`/`altKey`/`metaKey` modifier flags.  `metaKey` is currently always `false`.

Key events carry `type`, `keyCode` and `which` (Win32 VK numbers, per the DOM contract),
`key` (the named key, or the typed text for printable keys), `code` (physical key position),
`repeat`, and the same four modifier flags.  `metaKey` is always `false` here as well —
`VK_LWIN`/`VK_RWIN` tracking is not yet wired up.  On Linux `keyCode` still needs a
scancode→VK translation table, so it is only reliable on Windows at present.

### Accessor properties

| Property | description |
|----|----|
| width | Width of the renderer surface, in pixels.  Readable and writable. |
| height | Height of the renderer surface, in pixels.  Readable and writable. |
| size | Reads `{x, y, width, height}`; assigning takes `{width, height}` to resize without moving. |
| position | Reads `{x, y, width, height}`; assigning takes `{x, y}` to move without resizing. |
| layout | Reads `{x, y, width, height}`; assigning takes all four to move and resize in one step. |

### Static members

| Member | description |
|----|----|
| `sack.Renderer.is3D()` | Returns `true` when a 3D render interface is present in this build. |
| `sack.Renderer.getDisplay( [monitorIndex] )` | Returns `{x, y, width, height}` for the given monitor, or the primary display when no index is given. |
| `sack.Renderer.attributes` | Attribute constants to OR together for the constructor's `attributes`/`flags` argument (see below). |

### Display attributes

| Attribute | description |
|----|----|
| DISPLAY_ATTRIBUTE_LAYERED | `WS_EX_LAYERED` on Windows — the window is composited by the system rather than drawn directly. |
| DISPLAY_ATTRIBUTE_NO_REDIRECT | `WS_EX_NOREDIRECTIONBITMAP` on Windows — no redirection surface, so a GPU swapchain presents straight to the window.  Required for the WebGPU/Dawn path.  On Linux this suppresses the redirect window that composite managers interfere with. |
| DISPLAY_ATTRIBUTE_CHILD | Open as a child window of `parent`. |
| DISPLAY_ATTRIBUTE_TOPMOST | Keep the window above other windows. |
| DISPLAY_ATTRIBUTE_NO_MOUSE | `WS_EX_TRANSPARENT` — all mouse input passes through to whatever is underneath.  Whole-window, not per-pixel. |
| DISPLAY_ATTRIBUTE_NO_AUTO_FOCUS | Do not take focus when the window is shown. |
| PANEL_ATTRIBUTE_ALPHA | Surface keeps an alpha channel. |
| PANEL_ATTRIBUTE_HOLEY | Surface may contain fully transparent regions. |
| PANEL_ATTRIBUTE_EXCLUSIVE | Exclusive/fullscreen-style panel. |
| PANEL_ATTRIBUTE_INTERNAL | Panel is internal (virtual), not a host OS window. |

`DISPLAY_ATTRIBUTE_LAYERED` and `DISPLAY_ATTRIBUTE_NO_REDIRECT` are mutually exclusive in the
window style, and `NO_REDIRECT` wins when both are set.

#### Transparency and mouse hit-testing

A transparent window on Windows gets its mouse behaviour from the *window style*, not from the
renderer or the GPU backend, and the GPU-presented path has three working modes:

| Mode | Mouse behaviour |
|----|----|
| `LAYERED` | No mouse input at all, and `WM_NCHITTEST` never fires.  Clicks reach whatever is behind, including other processes. |
| `NO_REDIRECT`, answering `HTNOWHERE` for `bNoMouse` | No mouse input and no activation, so the window sinks behind others instead of coming forward — but clicks do *not* reach what is behind it. |
| `NO_REDIRECT` (plain) | All mouse input, across the whole window rectangle, whatever is transparent. |

Per-pixel click-through is not among them.  Why, and what it would take, is worth writing down
because several plausible-looking routes do not work.

**How a layered window is hit-tested.**  DWM resolves a layered window's hit-testing from the
*layered surface's* alpha, and it does so before the window is ever sent `WM_NCHITTEST` — so the
absence of that message under `LAYERED` is not a failure, it is the system reporting that it already
decided.  On the GPU path it decides "pass through" everywhere, because content is presented through
the swapchain (or a DirectComposition visual) and never reaches `UpdateLayeredWindow`, leaving that
surface empty and its alpha zero throughout.

So the per-pixel mechanism is real and already running — it is simply hit-testing an empty mask.
Nothing needs inventing; the only missing ingredient is getting alpha into that surface, and there
are two ways:

- **One window.**  `UpdateLayeredWindow` carries content *and* alpha together, so the bitmap has to
  be the full-size rendered frame read back from the GPU each time it changes.  This is what the old
  OpenGL path did — `PFD_DRAW_TO_BITMAP` when `bLayeredWindow` (opengl.c), pushed with
  `UpdateLayeredWindow` (vidlib.c) — which is why transparency with click-through worked there.  It
  costs direct GPU presentation, and a downscaled readback does not help, since the bitmap is what
  the user sees.
- **Two windows.**  A GPU content window with a layered window above it carrying only a hit mask:
  alpha 1 where solid (about 0.4% opaque, effectively invisible), 0 elsewhere.  Here a downscaled
  readback *is* enough, because the mask's resolution is a hit-testing question rather than a visual
  one.  The cost is plumbing — keeping z-order, position and size in step, and forwarding the events
  the mask window does catch down to the content window.

**Note that 2D needs none of this.**  A pure-PSI surface already has its alpha in CPU memory, so
`LAYERED` plus `UpdateLayeredWindow` gives per-pixel transparency and per-pixel hit-testing with no
readback at all.  Only GPU-rendered content has the problem, which is likely why desktop
applications that do this convincingly tend to be 2D.

**Dead ends, so they are not re-tried:**

- **`NO_MOUSE` without `LAYERED`.**  The flags are applied independently in vidlib, so
  `NO_REDIRECT | NO_MOUSE` really does produce `exStyle` `0x200030`
  (`WS_EX_NOREDIRECTIONBITMAP | WS_EX_TRANSPARENT`) — and the window still takes clicks.
  `WS_EX_TRANSPARENT`'s pass-through is a layered-window behaviour, as both MSDN and `vidstruc.h`
  say (*"when used with bLayeredWindow"*); on a non-layered window the style only affects paint
  order.  What `NO_MOUSE` does do regardless is suppress sack's cursor-*restore* path (vidlib.c), so
  the cursor vanishes while clicks keep landing.
- **`WM_NCHITTEST` returning `HTTRANSPARENT`.**  The hit tests do keep arriving — the system
  re-tests on every mouse move even while the answer stays transparent — but the documented search
  continues only *"to underlying windows in the same thread"*.  No other process ever sees the
  click, so this gives click-through between sack's own same-thread windows and nothing else.
- **`SetWindowRgn`** is not disproven, but is untested beyond the fact that the system accepts a
  region on a `NO_REDIRECT` window.  It would work across processes and keep GPU presentation, but it
  clips rendering as well as hit-testing, so a coarse region shows a coarse visible edge unless it
  is dilated outward; and changing the region of a large window every frame has its own cost.

One configuration trap: whether a window actually becomes layered also depends on the stored
`use layered windows` option, which drives `bLayeredWindowDefault` and has defaulted to 0 — so a
window can fail to be layered even where the code looks as though it asked for it.

## Frame Methods

These are higher level interface that creates a frame with a caption using Renderer and Image methods underneath.  First, create a frame...

```
var frame = sack.Frame( "Title", x, y, width, height );
```
Frame constructor requires a title.  If x, y are not specified, (0, 0) is used, and (1024,768) is used for width and height.

| Frame Methods | arguments | description |
|----|----|----|
| load | (filename) | Load a frame from a file |
| Border | (description object) | make a custom border to apply to a frame |

| Frame Methods | arguments | description |
|----|----|----|
| Frame | ( title, x, y, width, height ) | create a new frame over the existing frame.  This is a modal operation... that the existing frame will not get events until this frame is closed. |
| Control | ( controlType, x, y, width, height ) | Create a control within the frame, the controlType is a string specifying the type of the control to be created.  Control types are available in an array as `[sack.control.types](#sack.control.types))`. |
| show | () | show the Frame.  Frame is hidden allowing creating controls efficiently before showing the completed dialog. |
| hide | () | hide the frame.  Does not close the frame, just removes it from being displayed. |
| reveal | () | restore a frame.  (may be same as show()?) |
| close | () | close a frame. |
| border | accessor | Set border of frame | 
| font | accessor | Set Font of this control (and all child controls) | 
| focus | () | Set focus to this. |
| save | (filename) | Save this frame to a file |
| get | (control ID) | Get control by text ID | 
| edit | () | Enable/begin editing on thie dialog frame. | 
| close | () | Destroy/close a frame/control. | 
| color | ... | accessor container for all colors of this control (and all child controls |
| ... colors | 
| id | ( [source [, version]] ) | Version indicates which entropy generator to use internally |

| Control Methods | arguments | description |
|----|----|----|
| Control | (controlTypes, x, y, width, height ) | creates a control within this current control. |
| createControl | (controlTypes, x, y, width, height ) | creates a control within this current control. |
| createFrame | creates a new frame over the current control/frame.  Showing this will be modal. |
| show | () | show a control |
| hide | () | make a control hidden. |
| reveal | () | reveal a hidden control. |
| redraw | () | trigger an update to a control. |
| close | () | (missing) |
| focus | () | Set focus to this. |
| get | (control ID) | Get control by text ID | 
| close | () | Destroy/close a frame/control. | 
| color | ... | accessor container for all colors of this control (and all child controls |
|  |  |  |
| (other) | ... | Depending on the control created, various addtional methods may be added.  (A button will get a way to set click event, listbox will have methods to add list items, etc) |
| size | accessor | gets an object {width:#, height:#} which has the current width and height of the control.  Passing a similar object will set the width and height of a control. |
| position | accessor | gets an object {x:#, y:#} which has the current x and y position of the control.  Passing a similar object will set the position of a control. |
| layout | accessor |  gets an object {x:#, y:#, width:#, height:#} which has the current x and y position of the control and also size of the control.  Passing a similar object will set the position of a control and also size of the control. |
| text | accessor | sets/gets the caption/text string of a control.  All controls have this, but not all controls show this. |

## sack.control.types

| Control Name | (args?| Description |
|----|----|---|
| Frame|  | This is a top-level container frame primarily.  This cn be used as a container/group box within frames, but is probably best not to do this. |
|  Undefined| | No Control; Place holder, certain error conditions result in the control being this type (as if there is no properly registered type |
|  SubFrame|  | This is a container of other controls.  THis can be given border Attributes, (Caption?) |
|  TextControl|  | Static text line.  Transparent background, text control with no border. |
|  Button|  | A button.  It has a click event.  It has text.  It has colors and a border style. Automatic tabsltop, can be triggered with keyboard input (space bar). |
 | CustomDrawnButton | | A button.  It clicks.  It allows applicaation to draw custom content in the button; it forwards the draw event to a user callback |
 | ImageButton|  | A button.  It clicks.  This has an image that fills the button; it has multiple image states for up/down (?) |
 | CheckButton|  | A button; but shows as each click toggles up/down; and shows as a check mark.  Can be styled to show as pressed/depressed state instead.  Can be assigned to a group which turns it into a radio button; single selection of a group of checkboxes. |
 | EditControl|  | A bordered text input field.  User input goes here. |
 | Slider|  | A control that shows a range-bar, with a slider knob to select within the range of values.  (for example, a range 0-100, with a slider that allows the user to select that the value) |
 | ListBox| | A borered area that shows a list of items.  Items are text strings shown to the user; items may be given an applicaation draw routine.  Items have a 'level' indiciator which changes the list behavior to be a tree control, with branches and open knobs.  Also includes a scroll bar control that it uses internally |
 | ScrollBar|  | This is a different sort of slider.  This has a range (0-100) and a span (15) that is the number of items the scroll tab covers, proprotionate to the overall range of values.  Buttons on the endge allow +/- increments of 1.  Clicking on the 'bar' on either side of the thumb moves by 1 page (1 span). |
 | Gridbox|  | Incomplete(?)  Oritingal implementer decided gainst actual implementation?  Maybe it was hindered because the gridbox should support binding to sql queries, and allow interactive editing too? |
 | Console|  | This is a simple terminal-emulator type control.  It accepts either line-mode user input (with a separate command entry line from the stream), or an inline line-mode user input, which automatically updats appending the output to ehe end of other output as data is received into the consol buffer.  Support like printf() output formatting (or just send it some stirng from JS I suppose).  Event input for user input.  (Supports viable width fonts?)
 | SheetControl|  | top-Tabbed control which container SubFrames that have other controls.  Manged a tabbed-form control, showing just one tab at a time; supprotort custom styling of the top tabs with images/fonts...  |
 | Combo Box| | A basic auto-expanding listbox single-selection control.  A list of items is loaded into the control, and a currently selected item.  The user can click a drop-arrow to show the list of other inputs, updaring the selected value |
 | Basic Clock Widget| | A clock; It ticks.  It shows time.  It has a toggle to take a skin and show  graphic analog clock.
 | PSI Console| | ? Duplicatin of Console? |


## Frame and Control Color names

| Color Name | Usage |
|:-----|-----|
| highlight | used on highlight edges of controls (borders of controls) | 
| normal | Normal background color | 
| shade | used on shadow area of controls (borders of controls) | 
| shadow | used on shadow area of controls (borders of controls) | 
| textColor | Normal Text color used on most controls that have text | 
| caption | The caption of the frame, this is the background | 
| captionText | This is the color of the caption text. | 
| inactiveCaption | When frame is not in focus, background color of caption | 
| InactiveCaptionText | When frame is not in focus, text color used for caption | 
| selectBack | Edit Control; this is the background of selected text | 
| selectText | Edit control; this is the text of selected text | 
| editBackground | edit control; background of edit control | 
| editText | edit control; text of edit control | 
| scrollBarBackground | background color of scrollbar (behind thumb) | 

## Border flags 

| Border Flag (sack.PSI.control.border.(flag) ) | Description
|-----|----|
|normal     | This is 0 value.  It shows a medium thick border. |
|none     | no border at all, surface area of control is full size of control. |
|thin  | a thin border that shows as a raised element |
|thinner  | A 1 pixel border that shows as a raised element |
|dent | A grooved border, fall outside, rise inside |
|thinDent | A thiner grooved border, fall outside, rise inside |
|thickDent | A wider grooved border, fall outside, rise inside |
|user | User drawn; requires additional callbacks to be registered |
|invert | A 4 pixel frame that is inset instead of raised |
|invertThinner | A 1 pixel frame that is inset instead of raised |
|invertThin | A 2 pixel frame that is inset instead of raised |
|bump | a bump frame (rise outside, fall inside) |
|caption | Show caption for control (title bar) |
|noCaption | no caption (title bar) | 
|noMove | do not allow movement of the frame |
|close | has close button? |
|resizable | can resize this Frame.  (Only applies for frame border) |
|within | This is used with `Frame` controls, this allows a frame to be within this (modifies size behavior)
|wantMouse | want to get mouse events for control, even if normally they are filtered |
|exclusive | ? |
|fixed | Control is not re-scaled because of font changes |
|noExtraInit | Don't call extra init or extra destroy  (internal use only?) |
|captionCloseButton | add caption close button |
|noCaptionCloseButton | make sure there's no caption close button |
|closeIsDone  | When close is clicked, trigger done instead of destroy |


## Border Anchor Flags

If the required border to draw is larger than the image, the image is stretched to cover the area.

| Anchor Flag (sack.PSI.control.borderAnchor.(flag) ) | Description |
|------|------|
|topMin     | top edge is anchors so left side is 0, and border chops right side. |
|topCenter | top edge is anchored at center, and border chops left and right sides.|
|topMax | top edge is anchored at right, left side is chopped |
|leftMin | left edge, anchored at top, chop bottom |
|leftCenter| left edge, anchored at center, chop bottom and top |
|leftMax| left edge, anchored at bottom, chop top |
|rightMin | right edge, anchored at top, chop bottom |
|rightCenter| right edge, anchored at center, chop bottom and top |
|rightMax| right edge, anchored at bottom, chop top |
|bottomMin     | bottom edge is anchors so left side is 0, and border chops right side. |
|bottomCenter | bottom edge is anchored at center, and border chops left and right sides.|
|bottomMax | bottom edge is anchored at right, left side is chopped |




### Specific control type extensions

Builtin controls have various methods that are associated with them.  Such as a button's click event, which no other control has.

#### Button Controls (Image, Normal, Custom )

| Control Methods | arguments | description |
|----|----|----|
| click | (cb) | Set callback to be triggerd when button is clicked |
| on | (event,cb) | Set Event handler for button.  Suppoprted events (click).

#### Check/Radio Button Controls

| Control Methods | arguments | description |
|----|----|----|

#### Scroll Bar Controls

| Control Methods | arguments | description |
|----|----|----|

#### Edit Field

| Control Methods | arguments | description |
|----|----|----|
| password | &lt;accessor&gt; | Set password attribute of edit control (show ****) |

#### List Box

| Control Methods | arguments | description |
|----|----|----|
| addItem | (string) | Add a string item to listbox; results with an object representing the item |
| removeItem | (item) | Remove an item from a listbox |
| setTabs | (number array) | set position array for tab stops in listbox |
| measure | (string) | measure the length of an item in the listbox |
| header | accessor - setonly | set the header of a listbox |
| hScroll | (enable, max) | Enable parameter is a boolean (true/false).  Max sets the max scroll length of the bar (use measure item?) |
| onSelect | (cb) | set callback to be triggered when an item in listbox is selected; it is passed the selected item |
| onDoubleClick | (cb) | set callback to be triggered when an item in listbox is double clicked; it is passed the selected item |

#### Sheet Control (tabbed pages)

| Control Methods | arguments | description |
|----|----|----|
| addPage | (title, frame) | Add a page to a sheet control |

#### Progress Control

| Control Methods | arguments | description |
|----|----|----|
| range | accessor | Set the max range of progress |
| progress | accessor | Set the current progress (within 0->range) |
| colors | (a,b) | Set colors of the progress bar |
| text | accessor | boolean; sets whether to show the text percentage or not |

#### Clock Control

| Control Methods | arguments | description |
|----|----|----|
|analog| () | Enable analog mode for clock control (instead of digital text) |


### Control Registration

New controls can be created by specfiying a string name for the control type, and setting up event callback functions.

```
var newControl = sack.Registration( { name : "custom Control", draw(Image) { /* handle draw */ }, mouse( event ) { /* handle mouse event } } );
```

There are a couple dozen events actually available, but only a handful have been implemented.   These are all specified in the option
object passed to the control Registration constructor.

| Registration Object Fields | description |
|----|----|
| name | string used to create a control of this type |
| width | default width of the control when created through frame editor (not yet exposed) |
| height | default height of the control when created through frame editor (not yet exposed) |
| default_border | the default border attributes of the control.  Border attribute values are in `sack.control.border` |
| create | a function called when the control is created.  Return true/false to allow the control to be created or not. |
| draw | a function called when a control needs to draw.   sack.Image type is passed to the function. |
| mouse | a function called when a mouse event happens.  A mouse event object with {x, y, b} is passed.  coordinates are relative to the surface of the control (within the border of the control) |
| key | a function called when a key event happens.  A encoded key event is passed.  (needs better interfacing) |
| destroy | A function called when the control has been destroyed/closed |
| | |
| Others | as required these will be implemented... focus, touch, property page handlers, moved, sized, load, save....  |

## Intershell Interface

Mostly unimplemented, more of a place holder than functional.

| InterShell Object Methods | description |
|----|----|
| setSave | set callback for onSave(global info) |
| setLoad | set callback for onLoad( globalinfo?") |
| start | show intershell surface |
| Button | (name) register a button method for creating buttons |
| Control | (name) register a control |
| Custom | (name) register a custom control |


| InterShell Button Methods | description |
|-----|-----|
| setCreate | set callback for when button is created (return false to prevent creation) |
| setClick | set callback handler for when button is clicked |
| setSave | callback for when button is saved |
| setLoad | callback for when button is loaded |


| InterShell Button Instance Methods | description |
|-----|-----|
| setTitle | Set text shown on button |
| setStyle | set button style name |
| setTextColor | set color for button text |
| setBackground | set primary background color |
| setSecondar | set seconary background color |



| InterShell Custom Control Methods | description |
|-----|-----|
| setCreate | set callback for when button is created (return false to prevent creation) |
| setSave | callback for when button is saved |
| setLoad | callback for when button is loaded |


| InterShell Custom Control Instance Methods | description |
|-----|-----|
| setTitle | Set text shown on button |


| InterShell Control Methods | description |
|-----|-----|
| setCreate | set callback for when button is created (return false to prevent creation) |
| setSave | callback for when button is saved |
| setLoad | callback for when button is loaded |


| InterShell Control Instance Methods | description |
|-----|-----|
| setTitle | Set text shown on button |


# WebGPU surface integration

When sack-gui is built with `INCLUDE_DAWN` (default in this branch), a Renderer can host a Dawn-backed WebGPU canvas surface. Imglib calls on its surface route through a render-bundle driver that composes correctly with three.js or any other native WebGPU content sharing the pass.

```js
const r = new sack.Renderer({ width: 1280, height: 720,
                              flags: sack.Renderer.attributes.DISPLAY_ATTRIBUTE_NO_REDIRECT });

const adapter = await sack.gpu.requestAdapter();
const device  = await adapter.requestDevice();

const ctx = r.getContext('webgpu');           // returns the GPUCanvasContext
ctx.configure({
  device,
  format:    'bgra8unorm',                    // platform-fixed on Windows
  alphaMode: 'premultiplied',                 // for layered transparent windows
});
ctx.setSurfaceDepthFormat('depth24plus');     // optional - required when sharing
                                              // the pass with depth-attached
                                              // content like three.js
r.on('draw', (surface) => {
  surface.fill(0xFF202020);
  surface.text("Hello, webgpu", 50, 50);
  // ... your normal beginRenderPass / pass.end / submit cycle.
  // pass.end() on the surface-targeting pass fires the imglib-webgpu
  // frame walker which replays this renderer's retained bundles into
  // the same pass.
});
```

## GPUCanvasContext (webgpu)

Returned by `r.getContext('webgpu')`. Standard WebGPU canvas context shape, plus a sack-specific extension for sharing a depth-attached pass with foreign content.

| Method | Args | Description |
|---|---|---|
| configure | ({ device, format, alphaMode?, usage?, viewFormats?, width?, height? }) | Spec configure. Also informs the imglib driver of surface size + format. |
| unconfigure | () | Spec unconfigure. |
| getCurrentTexture | () | Spec getCurrentTexture; flagged for auto-present on next submit. |
| present | () | Native runner-only; browsers auto-present. Call after `queue.submit()` if you're not relying on auto-present. |
| setSurfaceDepthFormat | (formatString \| null) | Tell the imglib-webgpu driver what depth-stencil format the surface render pass will use (e.g. `'depth24plus'`, `'depth24plus-stencil8'`, `'depth32float'`). Render bundles will be encoded with matching `depthStencilFormat` + `depthReadOnly = true`, and the four internal pipelines are rebuilt with a matching `WGPUDepthStencilState`. Pass `null` or no argument to reset to pure-2D (no depth attachment). Cached state is invalidated automatically; next frame re-records bundles. |

## Image interface routing

Each `Image` carries an optional per-instance interface pointer (`pii`). On a renderer that has called `getContext('webgpu')`, the surface ImageObject is built with `pii` pointing at the imglib-webgpu driver, so JS-level `surface.fill`, `surface.text`, `surface.drawImage`, etc. record into render bundles instead of writing CPU pixmap bytes. ImageObjects on plain CPU renderers continue to use the global default (`sack.image`).

This means a single process can have one window doing pure CPU rendering and another doing GPU rendering at the same time, without either knowing about the other.

## sack interfaces registered by the driver

The imglib-webgpu driver lives at [`src/gui/imglib-webgpu/`](src/gui/imglib-webgpu/README_PSI_webgpu.md) and registers three sack interfaces:

| Name | sack interface | Purpose |
|---|---|---|
| `webgpu.image` | IMAGE_INTERFACE | The bulk of the draw vocabulary - blit / color / text / line / image lifecycle. |
| `webgpu.image.3d` | IMAGE_3D_INTERFACE | Shader buffer primitives; callers porting from puregl2 supply **WGSL** shader source (not GLSL). |
| `webgpu.render.3d` | RENDER3D_INTERFACE | Utility queries for native 3D content (frustum clip, view volume, anchor space). Three.js / the JS WebGPU path owns its own camera and render loop; this interface is for *native* sack code that wants the same answers. |

See [README_PSI_webgpu.md](src/gui/imglib-webgpu/README_PSI_webgpu.md) for the full driver architecture (per-renderer pii binding, retained bundle model, atlas sharing, premultiplied alpha, frame walker, surface root tracking, etc.).


# Systray Interface

This small module interfaces with the windows system tray, and allows the application
to specify the icon to use, a double click handler, and addition items which appear on the
right-click context menu.

```
var sack = require( 'sack-gui');
sack.Systray.set( "iconName.ico", ()=>{ /* optional callback for double-click */ } );
sack.Systray.on( "New Menu Item", ()=>{ /* invoked when menu item is clicked */ } )
sack.Systray.on( "Text on menu", ()=>{ /* invoked when this menu item is clicked */ } )
```

| Systray Methods | Parameters | Description |
| set | Icon String [, function] |  Requires a icon name to use.  Function is optional.  Only the first call to set sets the function... additional calls only change the icon |
| on | Menu Text String, Function | Add menu text to the menu as a new item.  Calls the funciton specified when the menu item is clicked |
