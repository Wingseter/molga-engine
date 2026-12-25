# Project Overview
**Name**: molga-engine
**Type**: 2D game engine in C++17, with an editor and a standalone runtime.

- Working rules, build and test commands: `AGENTS.md`
- Current status, next task and the documents that define the design: `docs/now_going.md`

## Targets
- `molga_core`: static library shared by the editor and the runtime (ECS, rendering, text, UI, physics, audio, scripting)
- `molga_engine`: editor, entry point `src/main.cpp`
- `molga_runtime`: standalone player for packaged games, entry point `src/runtime_main.cpp`
- `molga_shaderc`: host tool that compiles the HLSL shader bundle
- `molga_migrate`: input settings migration tool
