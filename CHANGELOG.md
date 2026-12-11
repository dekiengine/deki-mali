# Changelog

Notable changes to `deki-mali`. Engine and editor changes are in the
[engine changelog](https://github.com/dekiengine/deki-engine/blob/master/CHANGELOG.md).

## Unreleased

### Changed
- Code moved off C idioms, with no change in behaviour: `()` in place of
  `(void)` in parameter lists.

## 0.50.0

### Added
- **What a shader costs on a Mali GPU**: the Shader Cost window shows, for
  each program it compiles to, the cycles a pixel and a vertex, registers,
  thread occupancy, bytes spilled and how much math is 16-bit, from Arm's
  Mali Offline Compiler (malioc), on the GPU the project's boards name.
  `shader_cost` gives agents the same.
- **`mali_offline_compiler`**: says where malioc is, its version and the
  GPUs it knows, and with `path` tells Deki where it is. Deki also looks on
  the PATH and where Arm's installer puts it.
- **Mali counters on the device**: a development build on a Mali board reads
  the GPU's hardware counters through its kernel driver while `device_timing`
  measures, and says what the GPU did a frame. Our own reader of the
  driver's interface (job manager 11.x), for the Mali-G31 so far; it needs no
  Arm library and no scene setup.
