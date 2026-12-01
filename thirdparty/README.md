# Visualisation dependencies

Dear ImGui **v1.91.9b** (`f5befd2d29e66809cd1110a152e375a7f1981f06`),
from https://github.com/ocornut/imgui, is vendored in `imgui/`.
ImPlot **v0.16** (`18c72431f8265e2b0b5378a3a73d8a883b2175ff`),
from https://github.com/epezent/implot, is vendored in `implot/`.
Both retain their upstream MIT licences. Only source, headers and required
backends are included; no network access is needed to build them.

macOS uses native Cocoa + Metal backends. Linux uses GLFW + OpenGL 3;
install `libglfw3-dev libgl1-mesa-dev` before configuring.

The existing SDR dependencies remain the repository's original submodules.
