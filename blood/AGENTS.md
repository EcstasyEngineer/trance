# The Blood port

A rewrite of trance in [Blood](https://github.com/anomalyco/blood) 0.0.25. The C++ under `src/` is the reference
for behaviour until this reaches parity; when they disagree, the C++ and its tests win.

- One directory is one package. `core` holds the shared types and the `Control` and `Draw` traits; `app` wires the
  rest together. Packages other than `app` depend on `core` and Blood's own packages, not on each other.
- Pure logic packages declare `caps: []`. Native calls live only in `stage`, `render`, `glyphs`, `webm`, `sound`,
  `decode` and `xr`, through `extern service`. Prefer calling the OS straight from Blood to adding C.
- Tests sit beside the code in `*_tests.blood`. Randomness and time come in as parameters or services.
- Setup: Blood 0.0.25, and Clang 16+ with `lld-link` on `PATH`.

```powershell
blood check
blood test
blood build app.main -o trance.exe
```
