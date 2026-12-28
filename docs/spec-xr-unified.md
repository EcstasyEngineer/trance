# Headset output

What the Blood version does with an OpenXR headset, in `blood/xr`. The C++ version is in `src/trance/render/openxr.cpp`;
where they differ, it is said below. **Nobody has tried this on a real headset yet.** [headset-check.md](headset-check.md)
is the first try, step by step.

## What the owner sees

Nothing, unless there is a headset. The menus show one value, `Headset.status`:

| Value | Meaning |
|---|---|
| `None` | No headset, no headset software, or it is not running. Normal. |
| `Ready` | Connected, and not being worn or not showing us. |
| `Showing` | The show is in the headset. |
| `Stopped { reason }` | A headset that was showing failed. Stays until one is attached again. Choosing Quit in the headset is not a failure. |

Nothing is ever printed. `Headset.why` says what the last look found, for somebody who asks; it is not to be shown unasked.

## Finding a headset

No `openxr_loader.dll` is needed. `runtime.blood` does what the loader does for a plain application:

1. The manifest is the file named by `XR_RUNTIME_JSON`, unless the program is elevated, or else by `ActiveRuntime` under
   `HKEY_LOCAL_MACHINE\SOFTWARE\Khronos\OpenXR\1`. The current user's part of the registry is not read, as in the loader.
2. The manifest must be format 1.0.0 and name a library: a full path, a path relative to the manifest, or a bare name.
3. The library must agree on interface version 1 and any OpenXR 1.x through `xrNegotiateLoaderRuntimeInterface`.
4. Every other function comes from the runtime's own `xrGetInstanceProcAddr`.

The loader would also load API layers, which are other programs' hooks: overlays, recorders, foveation tools. They do not
work with this. Trance itself uses none.

A look happens every five seconds on a thread of its own. The frame thread only starts it and picks up the answer. If a
look has not returned after 30 seconds there are no more of them until restart, since a hung thread cannot be ended.

- **An opened runtime stays open between looks** while it says "no headset", and is simply asked again. Opening and closing
  the Oculus one each time cost up to seconds of waiting and made the program grow. Kept open, it takes about 10 MB. The
  registry is read at every look, so choosing another runtime is noticed, and the old one is closed.
- **SteamVR is only asked while it is running.** Asking it whether there is a headset starts it, headset or not. So start
  SteamVR yourself, before or after trance. The C++ version asks regardless. SteamVR is also closed again after each look,
  because it ends programs that keep it open without answering its events.

Taking on a headset that was found happens on the frame thread, because OpenXR ties a session to the GL context current
there. That can hold up the desktop once, at the moment a headset is connected. How long is not known.

Closing a runtime happens on the looking thread again. At the end of the program it gets two seconds at most.

## Drawing

```text
update -> pace_externally(paces) -> render: wait, begin, left eye, right eye, end -> desktop_due? desktop
```

- Each eye gets a picture of its own, drawn into its own swapchain, never a copy of the desktop.
- Both eyes' pictures hang on one flat screen, 1 m ahead and 2 m wide, that follows the head. The quads are posed alike:
  the depth is in what is drawn, by `eye_spacing_multiplier() * eye spacing`,
  negative for the left eye and positive for the right.
- Things that change from frame to frame change once, before the first eye, and not once per pass.
- Swapchains are sRGB and receive the pipeline's bytes as they are. If a runtime has no sRGB format the colours will look
  washed out.
- The desktop is a pass of its own with its own shape. Menus are drawn only there.
- Paused or hidden: `render(true)` or `idle(true)` empties the headset. When there is just nothing new, `idle(false)` keeps
  the last picture up. A running session is owed a frame every time, whatever the desktop does.

**The headset sets the pace.** While `paces` is true, `render` and `idle` wait for its next frame, so the window must not
wait for the monitor (swap interval 0) or limit frames. The desktop is drawn after the headset's frame has been handed
over. If headset frames still come late, `desktop_due` lets the desktop draw only every second, fourth or eighth time, and
goes back once they are on time.

A failed call ends the session: the GL objects go at once, on the frame thread, and the search starts again. An image that
does not come free within a second counts as a failure. `xrWaitFrame` has no time limit in OpenXR; a runtime that hangs
inside it holds the whole player, and that is **not handled**.

`Headset.close` must run with the GL context current, before the window goes. The compiler insists on the call.

## What was checked, and how

- Structure layouts against the Khronos and Windows headers, with C programs. The numbers are in `abi_tests.blood`.
- Finding and negotiating against the real Khronos loader 1.1.60, on 18 manifests, 8 misbehaving runtimes and 6 registry
  settings: the same answer each time.
- The installed Oculus runtime: loads, negotiates, opens an instance and answers "no headset". The installed SteamVR,
  with starting other programs blocked: loads, negotiates, and tries to start its server as soon as an instance is asked
  for. A running SteamVR has not been tried.
- Sessions, against a fake runtime only: with every call failing in turn and with random events in the tests, and once as
  a real DLL with a real OpenGL driver, where both eyes' colours arrived byte for byte.
