<p align="center">
  <img src="docs/logo.png" alt="renderdoc-mcp" width="400"><br>
  <b>AI-native GPU frame debugging for RenderDoc</b><br><br>
  <a href="https://github.com/JiaboLi-GitHub/renderdoc-mcp/actions/workflows/release.yml"><img src="https://github.com/JiaboLi-GitHub/renderdoc-mcp/actions/workflows/release.yml/badge.svg" alt="Release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a><br>
  <a href="https://oosmetrics.com/repo/JiaboLi-GitHub/renderdoc-mcp"><img src="https://api.oosmetrics.com/api/v1/badge/achievement/5ab44894-4c44-4fee-903d-9dd6f86d2d46.svg" alt="oosmetrics: Top 3 in Graphics by acceleration"></a>
  <a href="https://oosmetrics.com/repo/JiaboLi-GitHub/renderdoc-mcp"><img src="https://api.oosmetrics.com/api/v1/badge/achievement/90a5455c-2c8f-43c3-868d-61c5b0811f78.svg" alt="oosmetrics: Top 6 in Backend by acceleration"></a><br>
  <b>English</b> | <a href="README-CN.md">简体中文</a>
</p>

---

renderdoc-mcp is an MCP server and CLI that wraps the RenderDoc replay API into **59 structured tools**, letting AI assistants (Claude, Codex, etc.) open `.rdc` captures, inspect GPU frames, debug shaders/pixels, compare captures, and export evidence — all without manual UI.

## Demo

<p align="center">
  <img src="docs/demo/demo-en.png" alt="Demo" width="600">
</p>

## Features

| Area | What you can do |
|------|----------------|
| Session & Capture | Open captures, live-capture frames, inspect metadata |
| Frame Navigation | List events/draws, jump to any event |
| Pipeline & Shaders | Inspect pipeline state, bindings, shader source, constant buffers |
| Resources & Passes | Analyze frame structure, pass dependencies, resource usage |
| Pixel & Shader Debug | Pixel history, pick pixel, debug pixel/vertex/thread |
| Export | Render targets, textures, buffers, meshes, snapshots |
| Diff & Assertions | Compare captures, assert pixels/state/images for CI |

## Download

Get the latest package from [GitHub Releases](https://github.com/JiaboLi-GitHub/renderdoc-mcp/releases). The zip contains:

| File | Description |
|------|-------------|
| `bin/renderdoc-mcp.exe` | MCP server (stdio) |
| `bin/renderdoc-cli.exe` | CLI for shell & CI |
| `bin/renderdoc.dll` / `renderdoc.json` | Bundled RenderDoc runtime |
| `skills/renderdoc-mcp/` | Codex workflow skill |
| `install-codex.ps1` | One-click Codex Desktop installer |

## Capture after scene load

`capture_frame` follows the launched process and the children reported by RenderDoc. It waits for a supported API presenting to a swapchain. A launcher can keep running or exit after reporting its children. Use `targetName` when several processes present frames.

```json
{
  "exePath": "C:/Demo/Launcher.exe",
  "workingDir": "C:/Demo",
  "targetName": "Renderer",
  "readyFile": "signals/scene-42.ready",
  "readyTimeoutMs": 180000,
  "outputPath": "C:/Captures/scene-42.rdc"
}
```

The application or test harness must create the optional file when the scene is ready. Use a fresh path for each run and leave the file in place until capture. Relative signal paths resolve against the working directory (by default the executable's directory). Existing signals fail before launch. The tool neither writes nor deletes the signal.

The default readiness budget is 120,000 ms. It includes the optional `delayFrames` after both conditions hold (an estimate of 16 ms per frame, default 0 with a signal or 100 without). After triggering, the tool waits up to 60 seconds for the selected target's capture notification. Set the MCP client's call timeout to allow for both waits and replay. The result includes `pid`, `targetName`, `frameNumber` and `path`. RenderDoc can replace punctuation and non-ASCII bytes in target names with underscores. Windows paths support Unicode.

The same options work in the CLI.

```sh
renderdoc-cli capture C:/Demo/Launcher.exe --target-name Renderer --ready-file signals/scene-42.ready --ready-timeout-ms 180000 -o C:/Captures/scene-42.rdc
```

## Client Configuration

The `dev/compat` branch serves MCP `2026-07-28` and the initialization-based revisions `2025-11-25`, `2025-06-18`, and `2025-03-26` over stdio. Use the executable built from this branch, with its matching RenderDoc runtime beside it. The [client setup guide](README-CN.md#客户端配置) also includes OpenCode, MiMo-Code, DeepSeek Harness, and SSH stdio examples for a macOS client using a Windows replay host.

### Codex Desktop

The installer auto-configures `~/.codex/config.toml`. Or add manually:

```toml
[mcp_servers.renderdoc-mcp]
command = 'renderdoc-mcp.exe'
args = []
```

### Claude Code

```json
{
  "mcpServers": {
    "renderdoc-mcp": {
      "command": "renderdoc-mcp.exe",
      "args": []
    }
  }
}
```

## Build From Source

```bash
cmake -B build -DRENDERDOC_DIR=<path-to-renderdoc-source>
cmake --build build --config Release
```

| Variable | Required | Description |
|----------|----------|-------------|
| `RENDERDOC_DIR` | Yes | RenderDoc source root |
| `RENDERDOC_BUILD_DIR` | No | RenderDoc build output (if non-standard location) |

## Architecture

![Architecture](docs/architecture.png)

## License

[MIT](LICENSE). RenderDoc itself is under its [own license](https://github.com/baldurk/renderdoc/blob/v1.x/LICENSE.md).
