# Host integrations

Each directory here is a standalone CMake project that builds against the **installed**
`projectM4` and `projectM4HostKit` packages, the way a third-party host would. The root build
never adds them. Why, and what goes where (OBS, CLAP/VST3/AU, Spout/Syphon/NDI/PipeWire, the
native player), is in [`docs/adr/0003-host-integrations.md`](../docs/adr/0003-host-integrations.md);
the host kit itself is described in [`docs/HOST_KIT.md`](../docs/HOST_KIT.md).

| Directory | What it is | CI |
|-----------|------------|----|
| `host-kit-smoke/` | C99 template: audio resampling, a frame conversion, the output and transport objects, no GL. Copy it to start an integration. | `build_linux.yml`, after `install`, Debug and Release, shared and static |

Build one against an install prefix:

```bash
cmake -S integrations/host-kit-smoke -B build-smoke -DCMAKE_PREFIX_PATH=<install-prefix>
cmake --build build-smoke
ctest --test-dir build-smoke
```

A shared install needs `<install-prefix>/lib` on the library path when the test runs.
