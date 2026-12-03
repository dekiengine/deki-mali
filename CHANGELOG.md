# Changelog

Notable changes to `deki-mali`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Added
- **What a shader costs on a Mali GPU**: a `.shader`'s Inspector shows, for
  each program it compiles to, the cycles a pixel and a vertex, registers,
  thread occupancy, bytes spilled and how much math is 16-bit, from Arm's
  Mali Offline Compiler (malioc), on the GPU the project's boards name.
  `shader_cost` gives agents the same.
- **`mali_offline_compiler`**: says where malioc is, its version and the
  GPUs it knows, and with `path` tells Deki where it is. Deki also looks on
  the PATH and where Arm's installer puts it.
