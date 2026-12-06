<p align="center"><img src="assets/gpumon-preview.png" width="96" alt="Dopplers GPU Mon icon"></p>

# Dopplers GPU Mon

**Find out which process is eating your GPU, and how many watts it costs you.**

Task Manager tells you the GPU is busy. This tells you *who* is making it busy, shows the board
power next to it, and keeps a log so you can catch the process that only misbehaves once in a while.

![All processes view](docs/screenshot-all.png)

*Screenshots use built-in synthetic data (`--demo`), so they show a busy GPU without needing one.*

## What it does

* **Left pane** lists every process that has used the GPU since the app started, with its current
  and maximum load. Click a column header to sort.
* **ALL** shows the whole GPU: board power (W), the 3D / Compute / Copy / Video Encode / Video Decode
  engines, utilization, dedicated and shared memory, temperature.
* **Right-click a process → Set colour…** and it is added to every ALL graph as its own line.
  Coloured processes are stacked on top of each other under the overall line, so you can see how much
  of the total each one is responsible for. Colours are remembered by exe name.
* **Click a process** to get the same graphs for that process alone, over a grey line for the whole GPU.
* **File → Record log…** writes a CSV, one sample per polling interval, until you choose **Stop recording**.
  Leave it running and look at the file after the next power spike.
* **Settings** → polling interval (250 ms – 5 s), graph time span (1 – 60 min), day / night mode,
  which GPU to watch.

![Single process, night mode](docs/screenshot-process.png)

## How it works

| What | Where it comes from |
|---|---|
| Per-process load per engine, per-process memory | Windows performance counters `GPU Engine`, `GPU Process Memory`, `GPU Adapter Memory`. The same source Task Manager uses; works for every process, including services and other sessions, on any vendor's WDDM 2.0+ driver. |
| Board power, driver utilization, temperature, power limit | NVML (`nvml.dll`, shipped with the NVIDIA driver, loaded at run time). **NVIDIA only**. On other GPUs the load graphs still work and the power graph reads "no power sensor". |

**Per-process watts are estimates.** No driver reports power per process. A process is charged
the board power above the idle floor, in proportion to its share of the GPU load (the idle floor is the lowest
power seen since start; you can switch the subtraction off in *Settings*). It is a good guide to *who*
caused a spike, not a measurement.

Limits worth knowing: the Windows counters update about once a second, so a spike much shorter than
that can show high power with no process credited. The load of a process that exits between two polls
is lost.

## Download and build

Prebuilt: grab `DopplersGpuMon-v1.0.0.zip` from the [Releases](../../releases) page, unpack, run. (The exe is unsigned, so Windows SmartScreen may warn on first start.)

Or build it yourself. You need Windows 10 or 11 and nothing else.

1. Download the repository (green **Code** button → *Download ZIP*) and unpack it.
2. **Double-click `build.cmd`.**

That is all. If no MinGW-w64 C++ compiler is found, `build.cmd` downloads
[w64devkit](https://github.com/skeeto/w64devkit) (about 70 MB, SHA-256 verified) into
`%TEMP%\DopplersGpuMon-tools`, uses it, and leaves the rest of your system alone. The result is
`build\DopplersGpuMon.exe`, a single file with no installer and no dependencies.

If you already have `g++` and `windres` on `PATH`, or `W64DEVKIT` points at a w64devkit folder, they are used instead.
A `CMakeLists.txt` is included too for CMake users.

## Catching an intermittent spike

1. Start `DopplersGpuMon.exe`, choose **File → Record log…** and pick a file.
2. Go on working. When the power spikes, look at the **ALL** power graph and at the log.
3. In the log, rows with high `board_power_w` list the busy processes with `load_pct` and `est_power_w`.
   Rows with high power and *no* process mean the load is not attributed to any process by Windows
   (driver or system activity), which is a useful finding in itself.

CSV columns: `time, board_power_w, gpu_util_pct, temp_c, dedicated_mem_mb, shared_mem_mb, pid, process, load_pct, est_power_w, proc_dedicated_mb, proc_shared_mb`
(one row per busy process per sample).

## Command line

| Option | |
|---|---|
| `--record file.csv` | start recording immediately |
| `--demo` | synthetic data, no GPU needed |
| `--shot file.png [--after s]` | save one rendered frame as PNG and exit |
| `--night`, `--select name.exe` | with the above: dark theme, select a process |

Settings and colours are stored in `%APPDATA%\DopplersGpuMon\settings.ini`.

## Contributing

Anyone can download and fork the project, and pull requests are welcome. Changes to `main` are
merged only after approval by the repository owner.

The icon is drawn by code: `tools/makeicon.cpp` writes `assets/gpumon.ico`.

## License

[MIT](LICENSE) - free to use, modify and redistribute.
