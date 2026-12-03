# deki-mali

> **Experimental.** New and unreleased. Settings may change.

Tools for games that run on an Arm Mali GPU. It shows what each shader
costs on the Mali GPU your board has, measured by Arm's own Mali Offline
Compiler, and what the GPU did each frame of a game running on the board,
from the GPU's own counters.

Part of [Deki Engine](https://github.com/dekiengine/deki-engine). Needs
[deki-rendering](https://github.com/dekiengine/deki-rendering), which
compiles the shaders and shows what they cost.

## Shader cost

Open **Tools > Rendering > Shader Cost** and select a `.shader` in the Asset
Browser (or **Open Shader Cost** in its Inspector). **Cost on the GPU** shows,
for each program the shader compiles to:

| Row | What it says |
|---|---|
| Per pixel | Cycles a GPU core spends on each pixel the shader draws, in its busiest unit, from the cheapest way through the code to the dearest. |
| Per vertex | The same for each vertex. A Mali vertex shader runs in two parts: Position, which every vertex runs, and Varying, which only the vertices of triangles that show run. |
| Registers | Work registers each thread uses, and how many of the threads a core can hold it holds. Fewer threads hide memory waits less well. |
| Spilled | Bytes a thread keeps in memory because it ran out of registers. Slow; only shown when it happens. |
| 16-bit math | How much of the arithmetic runs at half precision, which Mali GPUs run at twice the rate. |

Hover a row for what bounds it and the cost in every unit.

The GPU picked first is the one your project's boards name. A board names its
GPU in its platform file, under `frameworkOptions`:

```json
"frameworkOptions": {
  "gpu": "Mali-G31"
}
```

### For agents

`shader_cost` measures a `.shader` (by project path or GUID) and returns the
same figures as JSON:

```
DekiEditor --tool shader_cost --args '{"shader":"assets/shaders/water.shader"}' <project>
```

## GPU counters on the board

A development build on a Mali board reads the GPU's own counters while
`device_timing` measures it, and adds what the GPU did a frame under `gpu`:

| Counter | What it says |
|---|---|
| GPU busy cycles, GPU busy | Cycles the GPU worked, and its share of the frame at the clock it ran. |
| Pixel work cycles, Vertex work cycles | Cycles each queue had work. They overlap. |
| Shader core: ... | Cycles a core spent on pixels, on vertices, running shaders, and waiting for pixels to shade. |
| Pixels shaded per screen pixel | Overdraw: how many times each pixel of the screen was shaded. |
| Quads killed by early depth test | Pixels the depth test threw away before shading. |
| Triangles, visible, culled, clipped | What the tiler was given and what it kept. |
| Memory read, Memory written | MB a frame between the GPU and memory. |

```
DekiEditor --tool device_timing --args '{"seconds":4}' <project>
```

Nothing goes in a scene: the package adds itself to a development build and
reads nothing until a measurement asks. It reads the driver (`/dev/mali0`)
itself, with no Arm library. So far it knows the Mali-G31; on another Mali,
`gpuMissing` says so. The counters cover the whole GPU, every app using it.

## Arm's Mali Offline Compiler

The figures come from `malioc`, part of
[Arm Performance Studio](https://developer.arm.com/Tools%20and%20Software/Arm%20Performance%20Studio),
free from Arm. Arm's licence does not let Deki ship it, so install it
yourself. Deki looks for it on the PATH and where Arm's installer puts it.
Anywhere else, tell Deki where it is:

```
DekiEditor --tool mali_offline_compiler --args '{"path":"C:/Arm/mali_offline_compiler/malioc.exe"}' <project>
```

The same tool with no `path` says where it found it, its version and the
GPUs it knows.

## Install

Package Manager in the Deki Editor, or `DekiEditor --packages-add deki-mali <project>`.

## Community

Questions, ideas and what you made with Deki: [the Deki Discord](https://dekiengine.com/discord/).

## License

Apache 2.0. See [LICENSE](LICENSE). Arm Performance Studio is Arm's, under
Arm's own licence, and is not part of this package.
