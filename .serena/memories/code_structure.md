# Code Structure
- `src/`
    - `Core/`: SDL host startup, scenes and worlds, serialization, asset database, project settings, packaging, saves
    - `ECS/`: `GameObject`, `Component`, and the built-in components in `Components/`
    - `Rendering/`: SDL_GPU device, shaders and materials, sprite batching, text rendering, lighting, post-processing
    - `Text/`: Unicode analysis, font fallback, shaping, layout and the layout cache
    - `UI/`: layout snapshots, input routing, focus, scrolling, render collection
    - `Platform/`: native input events, text input ownership, child processes
    - `Editor/`: ImGui editor: `Windows/`, undoable `Commands/`, `Gizmos/`, build and packaging
    - `Scripting/`: native script API, compiler, package loading, hot reload
    - `Physics/`: Box2D integration and queries
    - `Systems/`: input, audio, particles
    - `Assets/`: font and font-family assets
    - `Common/`: shared types, logging, hashing, fixed-point numbers
    - `Shaders/`: HLSL sources with `.shader.json` descriptors
    - `Tools/`: sources of `molga_shaderc` and `molga_migrate`
- `tests/`: doctest suites registered with CTest
- `external/`: submodules (SDL, SDL_shadercross, imgui, harfbuzz, icu) and vendored headers
- `resources/`: ICU data, the text dependency contract, third-party licenses
- `examples/`: sample scenes
- `docs/`: status, plans and older design notes

Source files are listed explicitly in `CMakeLists.txt`, so add new `.cpp` files there.
