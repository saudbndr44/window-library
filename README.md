# window.h

A single-header, Windows-only library for drawing into a window pixel by pixel. It gives you a framebuffer, keyboard and mouse input, frame timing, and image loading, with no dependencies beyond what ships with Windows. It is built for software renderers, ray tracers, small games, and anything else where you want to write your own pixels.

## Features

- One header, nothing to link except GDI (and user32, which MinGW links by default).
- A plain 32-bit pixel buffer you can write to directly or through helper functions.
- Integer window scaling: a small buffer shown in a big window with sharp, nearest-neighbor pixels.
- Keyboard state with pressed, released, and held queries, plus UTF-8 typed text (Arabic and other layouts work).
- Mouse position in buffer coordinates, raw mouse delta for camera control, wheel, all five buttons, cursor hiding and locking.
- Frame limiter, delta time, and a smoothed FPS counter.
- Image loading (PNG, JPG, BMP, GIF) with alpha, drawn with scaling and blending, using the Windows Imaging Component.
- Borderless fullscreen on F11 or Alt+Enter, keeping aspect ratio with black bars.
- High-DPI aware, so the image stays sharp at 125% or 150% display scaling.
- Window title and icon can be changed at runtime, and an exe icon can be embedded.

## Requirements

- Windows 10 or later (older versions work, but DPI awareness falls back to the legacy mode).
- A C++17 compiler: MinGW-w64 (including MSYS2) or MSVC.

## Building

With MinGW, compile your main file with C++17, optimization on, and link against gdi32. Add the `-mwindows` flag to hide the console window.

With MSVC, compile with `/std:c++17` and `/O2`, and link user32.lib and gdi32.lib.

Include the header in your source file and you are done. There is nothing to install and no separate source file to add.

## Quick start

The usual structure of a program is:

1. Call `openWindow` with the buffer width, buffer height, a title, and an integer scale. For example, a 320 by 180 buffer with scale 4 gives a 1280 by 720 window.
2. Optionally call `setTargetFPS` to cap the frame rate.
3. Loop while `windowOpen()` is true.
4. Inside the loop, read `getDeltaTime`, check input, clear the screen, draw with `putPixel`, `fillRect`, or the picture functions, and finish the frame with `drawScreen`.
5. Call `closeWindow` when the loop ends.

`drawScreen` is the heart of the frame. It presents the buffer, waits for the target frame time, then collects all input for the next frame.

## Colors

Colors are 32-bit values in the form 0x00RRGGBB. Create them with `rgb(r, g, b)`, which clamps each channel to 0 to 255, so bright lighting math cannot wrap around into the wrong color. Use `rgba(r, g, b, a)` when you need transparency, where 255 is solid and 0 is invisible.

Do not use the Windows `RGB()` macro. It stores red and blue in the opposite order and will give you swapped colors.

## API reference

### Window

- `openWindow(w, h, title, scale)` creates the window and buffer. Returns false on failure.
- `closeWindow()` frees everything. Safe to call more than once.
- `windowOpen()` is false once the window has been closed by any means.
- `drawScreen()` presents the frame, limits the frame rate, and updates input and timing.
- `setWindowTitle(utf8)` changes the title.
- `setWindowIcon(path)` sets the title bar and taskbar icon from a PNG or ICO file. A square 256 by 256 PNG looks best.
- `setFullscreen(on)`, `toggleFullscreen()`, and `isFullscreen()` control borderless fullscreen.
- `enableFullscreenKeys(on)` turns the F11 and Alt+Enter shortcuts on or off, useful if you want those keys for yourself.
- `isWindowFocused()` and `isWindowMinimized()` report window state.

### Pixels

- `putPixel(x, y, color)` sets one pixel. Off-screen coordinates are ignored.
- `getPixel(x, y)` reads one pixel, returning black when off-screen.
- `blendPixel(x, y, argb)` mixes a transparent color over the existing pixel.
- `clearScreen(color)` fills the whole buffer.
- `fillRect(x, y, w, h, color)` draws a filled rectangle, clipped to the screen.
- `screenBuffer()` returns the raw pixel array, indexed as row times width plus column. `screenWidth()` and `screenHeight()` give its size.

### Keyboard

- `isKeyDown(vk)` is true while a key is held.
- `isKeyPressed(vk)` and `isKeyReleased(vk)` are true for exactly one frame when the key goes down or up.
- `getTypedText()` returns the characters typed this frame as UTF-8, respecting layout and Shift. For a text box, append it to your string and handle backspace and enter with the key functions.

Keys use Windows virtual-key codes: uppercase letters and digits as characters, plus names such as `VK_SPACE`, `VK_ESCAPE`, `VK_LEFT`, `VK_F1`, `VK_LSHIFT`, and `VK_RCONTROL`. Left and right Shift, Ctrl, and Alt are tracked separately. The mouse button codes `VK_LBUTTON`, `VK_RBUTTON`, and `VK_MBUTTON` also work with `isKeyDown`.

### Mouse

- `getMousePosition(x, y)` gives the cursor position in buffer pixels, accounting for scale, resizing, fullscreen, and black bars. It can be outside the buffer if the cursor is outside the image.
- `setMousePosition(x, y)` moves the cursor to a buffer pixel.
- `isMouseInWindow()` tells you whether the cursor is over the image.
- `getMouseDelta(dx, dy)` returns raw mouse movement for this frame, in mouse counts. It is unaffected by pointer acceleration and keeps working while the cursor is locked, so it is the right choice for camera rotation. It does not need to be multiplied by delta time.
- `getMouseWheel()` returns wheel notches this frame, positive away from you.
- `isMouseDown`, `isMousePressed`, and `isMouseReleased` take `MOUSE_LEFT`, `MOUSE_RIGHT`, `MOUSE_MIDDLE`, `MOUSE_X1`, or `MOUSE_X2`.
- `hideCursor()` and `showCursor()` control visibility.
- `lockCursor(on)` and `unlockCursor()` give first-person mouse look: the cursor is hidden, centered, and kept inside the window. The lock is released while you are alt-tabbed away and restored when you return.

### Time

- `getTime()` returns seconds since the window opened, at high precision.
- `getDeltaTime()` returns the duration of the last frame in seconds. Multiply movement by it so speed does not depend on frame rate. After a pause, such as dragging the window or stopping at a breakpoint, it can be very large, so clamp it for physics (for example, to 0.05 seconds).
- `setTargetFPS(fps)` limits the frame rate. Zero means unlimited. It uses a 1 ms timer resolution for accurate pacing.
- `getFPS()` returns a smoothed frames-per-second value, handy for an on-screen counter.

### Pictures

- `loadPicture(path)` loads a PNG, JPG, BMP, or GIF (first frame) into a `Picture`. Check `loaded()` to see whether it worked.
- `drawPicture(pic, x, y)` draws it at its original size, or pass a width and height to stretch it.
- `drawPictureRegion(pic, sx, sy, sw, sh, x, y, w, h)` draws part of a picture, which is what you want for sprite sheets.
- `drawPicture(path, x, y)` accepts a file path directly. The file is loaded once and cached, so calling it every frame is fine. It returns false if the file cannot be loaded.
- `clearPictureCache()` forgets cached files so an edited image can be reloaded.

A `Picture` holds its width, height, and a vector of pixels in 0xAARRGGBB format. The `at(x, y)` method reads one pixel. Drawing is clipped to the screen, scaled with sharp pixels, and blended by alpha.

## Behavior worth knowing

- **Input is per frame.** Everything is refreshed inside `drawScreen`. Pressed, released, mouse delta, wheel, and typed text describe what happened since the previous call.
- **Focus loss clears input.** When the window loses focus, all keys and buttons are treated as released and the cursor is freed, so nothing gets stuck while you alt-tab.
- **Alt and F10 do not freeze the loop.** A lone press of either would normally open the window menu and pause the program, so it is suppressed. Alt+Space still opens the menu.
- **Strings are UTF-8.** Titles, file paths, and typed text all use UTF-8, so Arabic and other scripts work. Invalid UTF-8 input falls back to the system code page.
- **Compatibility.** The old `pixelwin_detail` namespace and `enableF11Fullscreen` name are kept as aliases, so code written for pixelwin.h still compiles.
- **Single window.** Calling `openWindow` while one is already open destroys it and starts fresh.

## Embedding an exe icon

To give the executable an icon in Explorer, create a resource file containing a single line that declares icon number 1 from your .ico file. Compile it with `windres` into a .res object and add that to your compile command. The window picks up the same icon automatically.

## Limitations

- Windows only.
- Software rendering only: there is no GPU acceleration, and presentation uses GDI, so very large buffers at high frame rates depend on your CPU.
- Fullscreen is borderless windowed, not exclusive.
- Audio and gamepad input are not included.
