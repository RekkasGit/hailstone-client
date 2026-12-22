# Browser build

This is an experiment on a branch. Only the zone viewer (`--zone`) has been run in a browser, in Chromium. Tested
with Emscripten 7.0.5. The whole client compiles to 32-bit WebAssembly with at most 4 GB of memory.

Not there yet: login and play (a browser has no UDP; a gateway that relays it is planned), sound was not checked,
compiled plugins, the in-game browser window, updates.

## What works

- The zone viewer, classic and modern lighting, with its test characters (`--crowd`) and keyboard movement. It
  renders through WebGL 2 on an `OffscreenCanvas` in a worker thread.
- Game files are read in slices on demand from the folder the player picks. They are never uploaded or written
  back.
- Settings and logs go to the browser's private storage (OPFS) mounted at `/data`. In a private window the browser
  gives no OPFS, so the folder is in memory and gone with the page.

## Building

Activate the Emscripten SDK first (`emsdk activate`). Then configure, build, serve, and open:

```sh
emcmake cmake -S . -B build-web -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DHAILSTONE_BUILD_TESTS=OFF \
  -DHAILSTONE_BROWSER=OFF \
  -DHAILSTONE_ACTORS_ZMQ=OFF \
  -DSDL_SHARED=OFF \
  -DSDL_STATIC=ON

cmake --build build-web --target hailstone
python3 web/serve.py build-web/web
# open http://127.0.0.1:8767/
```

The build produces `hailstone-client.mjs` and copies the page files into `build-web/web`. The CMake step checks
that Emscripten has `system/lib/wasmfs/backend.h`; without it the configure fails.

## Page address options

| Parameter | Meaning |
|-----------|---------|
| `?zone=<name>` | Overrides the zone text field on the page. Letters, digits and underscores only. |
| `&arg=<word>` (repeated) | Each occurrence appends one word to the command-line arguments passed to `callMain`. |

Example:

```
http://127.0.0.1:8767/?zone=gfaydark&arg=--lighting&arg=modern
```

This calls `main` with `--renderer opengl --game-dir /game --zone gfaydark --lighting modern`.

## How it fits together

**Threads.** The program runs in a worker whose main loop never returns (`PROXY_TO_PTHREAD`). The worker draws into
an `OffscreenCanvas` (WebGL 2). Each finished frame is transferred to the page via `postMessage`; the page shows it
at the next `requestAnimationFrame`. A shared atomic counter tracks how many frames are in flight. The worker waits
up to 50 ms when two or more frames are pending, then proceeds regardless so a hidden page does not stall the
client.

**`picked_folder`.** The player picks a folder on the page. The browser's `File` objects stay on the main thread.
On the worker side they become read-only files in a custom wasmfs backend (`PickedFolder`). Reads are proxied back
to the main thread via `ProxyingQueue`; small reads fetch a block of 256 KB from the `File` object
(`slice().arrayBuffer()`) and are served from it, larger ones fetch what they ask for. Writes return `-EROFS`.
Nothing is ever uploaded or written back.

**Browser storage.** `mount_browser_storage` tries OPFS first (the browser's private origin-scoped storage). If
that fails (private window), it falls back to a plain in-memory directory.

**OpenGL backend differences.** On the native build, `OpenGLContext` wraps an SDL window and calls
`SDL_GL_CreateContext`. On Emscripten it creates a WebGL 2 context on an `OffscreenCanvas` via `GL.createContext`,
needs `EXT_color_buffer_float` for float render targets, and presents frames through `present_web_frame` instead of
`SDL_GL_SwapWindow`. The SDL window is only used to query the size. The shaders are the desktop's with GLSL ES 3.00
headers. WebGL has no base vertex, so the vertex attributes are bound at an offset instead, and it keeps index
buffers apart from vertex buffers.

**Mapped files.** `platform::MappedFile` cannot map a file here without copying all of it into memory. It keeps the
file open instead and `read()` reads the part asked for; `view()` gives no bytes. So a zone's archives take no
memory of their own.

**Data package.** `ui`, `icons`, `pictures`, `flora` and `fonts` are packed at build time (`--preload-file`,
`cmake/WebClient.cmake`) and appear under `/hailstone/`.

## Checking it

`web/tests/drive.mjs` drives the browser build in headless Chromium via CDP. It starts a local HTTP server,
launches Chromium, navigates to the page, sets the file input, waits for frames, measures FPS, optionally sends key
events and takes a screenshot, then prints a JSON summary.

Options:

| Option | Default | Meaning |
|--------|---------|---------|
| `--site <dir>` | `.` | Directory to serve (the built web output). |
| `--game <dir>` | `.` | Game folder to pick on the page. |
| `--zone <name>` | `qeynos2` | Zone to load. |
| `--seconds <n>` | `25` | Maximum seconds to wait for frames before timing out. |
| `--shot <path>` | (none) | Write a PNG screenshot to this path. |
| `--arg <word>` (repeated) | (none) | Extra command-line words, same as the page's `&arg=` parameter. |
| `--keys <string>` | (none) | Characters; each is pressed and released with a 2 s gap. |
| `--chromium <path>` | `/usr/bin/chromium` | Path to the Chromium binary. |
| `--gpu` | off | Use ANGLE/Vulkan instead of SwiftShader. |

The script prints a JSON object. `"ok": true` means at least one frame was rendered and no uncaught exceptions
occurred. The exit code is 0 when ok, 1 otherwise.

## Serving it

The page requires cross-origin isolation: `window.crossOriginIsolated` must be true for the client to start. This
needs two response headers on every document and resource:

- `Cross-Origin-Opener-Policy: same-origin`
- `Cross-Origin-Embedder-Policy: require-corp`

The page also needs a secure context (HTTPS or localhost). The included `web/serve.py` sets both headers and serves
on `127.0.0.1:8767` by default.
