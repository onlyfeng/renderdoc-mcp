<p align="center">
  <img src="docs/logo.png" alt="renderdoc-mcp" width="400"><br>
  <b>面向 AI 的 RenderDoc GPU 帧调试工具</b><br><br>
  <a href="https://github.com/JiaboLi-GitHub/renderdoc-mcp/actions/workflows/release.yml"><img src="https://github.com/JiaboLi-GitHub/renderdoc-mcp/actions/workflows/release.yml/badge.svg" alt="Release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a><br>
  <a href="https://oosmetrics.com/repo/JiaboLi-GitHub/renderdoc-mcp"><img src="https://api.oosmetrics.com/api/v1/badge/achievement/5ab44894-4c44-4fee-903d-9dd6f86d2d46.svg" alt="oosmetrics：Graphics 加速度榜 Top 3"></a>
  <a href="https://oosmetrics.com/repo/JiaboLi-GitHub/renderdoc-mcp"><img src="https://api.oosmetrics.com/api/v1/badge/achievement/90a5455c-2c8f-43c3-868d-61c5b0811f78.svg" alt="oosmetrics：Backend 加速度榜 Top 6"></a><br>
  <a href="README.md">English</a> | <b>简体中文</b>
</p>

---

renderdoc-mcp 是一个基于 RenderDoc Replay API 的 MCP Server 和 CLI，提供 **59 个结构化工具**，让 AI 助手（Claude、Codex 等）可以直接打开 `.rdc` 抓帧、分析 GPU 帧、调试 Shader/像素、对比抓帧、导出证据 — 无需手动操作 UI。

## 演示

<p align="center">
  <img src="docs/demo/demo.png" alt="演示" width="600">
</p>

## 功能概览

| 模块 | 能力 |
|------|------|
| 会话与抓帧 | 打开抓帧、实时抓帧、查看元信息 |
| 帧导航 | 列出事件/draw call、跳转到任意事件 |
| 管线与 Shader | 查看管线状态、绑定、Shader 源码、常量缓冲区 |
| 资源与 Pass | 分析帧结构、pass 依赖、资源使用情况 |
| 像素与 Shader 调试 | 像素历史、拾取像素、调试像素/顶点/线程 |
| 导出 | 渲染目标、纹理、Buffer、Mesh、快照 |
| Diff 与断言 | 对比两次抓帧，断言像素/状态/图片用于 CI |

## 下载

从 [GitHub Releases](https://github.com/JiaboLi-GitHub/renderdoc-mcp/releases) 获取最新发布包。压缩包内容：

| 文件 | 说明 |
|------|------|
| `bin/renderdoc-mcp.exe` | MCP Server（stdio） |
| `bin/renderdoc-cli.exe` | CLI，用于 Shell 和 CI |
| `bin/renderdoc.dll` / `renderdoc.json` | 内置的 RenderDoc 运行时 |
| `skills/renderdoc-mcp/` | Codex 工作流 skill |
| `install-codex.ps1` | Codex Desktop 一键安装脚本 |

## 场景就绪后抓帧

`capture_frame` 跟踪本次启动的程序及 RenderDoc 上报的子进程，等待受支持的图形 API 向交换链提交画面。启动器上报子进程后可以退出。多个进程都在渲染时，用 `targetName` 指定目标。

```json
{
  "exePath": "C:/Demo/Launcher.exe",
  "workingDir": "C:/Demo",
  "targetName": "Renderer",
  "readyFile": "信号/场景-42.ready",
  "readyTimeoutMs": 180000,
  "outputPath": "C:/Captures/场景-42.rdc"
}
```

`readyFile` 是可选信号。应用或测试脚本在场景就绪时创建这个文件，并保留到抓帧完成。每轮请使用新路径，文件已存在时工具会在启动前报错。相对路径以工作目录为准，默认是可执行文件所在目录。工具只检查文件状态，不写入或删除它。

等待就绪的默认上限为 120,000 毫秒，含就绪后的可选延迟 `delayFrames`。延迟按每帧 16 毫秒估算，传入就绪文件时默认值为 0，否则为 100。触发后另等最多 60 秒接收所选进程的抓帧通知。MCP 客户端的调用超时需覆盖两段等待和回放时间。返回结果包括 `pid`、`targetName`、`frameNumber` 和 `path`。RenderDoc 可能把进程名中的标点及非 ASCII 字节显示为下划线。Windows 文件路径支持中文。

命令行也支持这些参数。

```sh
renderdoc-cli capture C:/Demo/Launcher.exe --target-name Renderer --ready-file 信号/场景-42.ready --ready-timeout-ms 180000 -o C:/Captures/场景-42.rdc
```

## 客户端配置

本分支通过 stdio 支持 MCP `2026-07-28`（`server/discover`）以及 `2025-11-25`、`2025-06-18`、`2025-03-26`（`initialize`）。配置时将 `RENDERDOC_MCP_EXE` 替换为从本分支构建的可执行文件的绝对路径，并将配套的 `renderdoc.dll` 留在同一目录。

### Codex Desktop

安装脚本会自动配置 `~/.codex/config.toml`。也可手动添加：

```toml
[mcp_servers.renderdoc-mcp]
command = 'RENDERDOC_MCP_EXE'
args = []
```

### Claude Code

```json
{
  "mcpServers": {
    "renderdoc-mcp": {
      "command": "RENDERDOC_MCP_EXE",
      "args": []
    }
  }
}
```

### OpenCode 2.x

在 `opencode.json` 中添加本地服务。

```json
{
  "mcp": {
    "servers": {
      "renderdoc": {
        "type": "local",
        "command": ["RENDERDOC_MCP_EXE"]
      }
    }
  }
}
```

OpenCode 2.6.0 启动后异步加载 MCP 配置。在已运行的 OpenCode 服务上执行 `opencode mcp list`，可检查 `renderdoc` 是否显示为 `connected`。

### MiMo-Code 和 OpenCode 1.x

在客户端配置的 `mcp` 中添加本地服务。

```json
{
  "mcp": {
    "renderdoc": {
      "type": "local",
      "command": ["RENDERDOC_MCP_EXE"],
      "enabled": true
    }
  }
}
```

### DeepSeek Harness

在 Desktop 设置中添加 stdio MCP 服务，填写可执行文件路径。使用 Cordis overlay 的 profile 可添加以下条目。

```yaml
- insert:
    - id: mcp-renderdoc
      name: '@deepseek-ai/dsh-mcp-client'
      config:
        serverName: renderdoc
        transport: stdio
        command: 'RENDERDOC_MCP_EXE'
```

例如将这段配置保存为 `renderdoc.cordis.yml`，再运行 `dsh tui --patch ./renderdoc.cordis.yml`。

### macOS 客户端连接 Windows 回放机

如果 Windows 回放机已有可用的 SSH 登录，可将 MCP 的 `command` 配置为 `ssh`，并将参数设为 `["-T", "-o", "BatchMode=yes", "SSH_HOST", "REMOTE_RENDERDOC_MCP_COMMAND"]`。将 `SSH_HOST` 替换为已配置的 SSH 主机别名，将 `REMOTE_RENDERDOC_MCP_COMMAND` 替换为能在回放机的默认 shell 中启动 MCP 服务的命令。OpenCode 和 MiMo-Code 把 `ssh` 和这些参数一并放入 `command` 数组。远端命令的 stdout 用于 MCP 消息。工具参数中的抓帧和输出路径由回放机解析。

每个 stdio 进程维护自己的抓帧和 diff 状态。用 `open_capture` 打开回放机上的 `.rdc`，再调用 `get_capture_info` 或 `list_events`。进程重启或客户端重连后需重新打开抓帧。

## 从源码构建

```powershell
$renderDocSource = Read-Host 'RenderDoc source directory'
$renderDocBuild = Read-Host 'RenderDoc build output directory'
cmake -S . -B build/compat -A x64 -DBUILD_TESTING=ON "-DRENDERDOC_DIR=$renderDocSource" "-DRENDERDOC_BUILD_DIR=$renderDocBuild"
cmake --build build/compat --config Release
ctest --test-dir build/compat -C Release --output-on-failure
cmake --install build/compat --config Release --prefix install/compat
```

上述 Windows 示例需要 RenderDoc 源码及其 x64 构建产物。RenderDoc 头文件、链接库和运行时应来自同一个源码提交和构建。

| 变量 | 必需 | 说明 |
|------|------|------|
| `RENDERDOC_DIR` | 是 | RenderDoc 源码根目录 |
| `RENDERDOC_BUILD_DIR` | 否 | RenderDoc 构建输出目录（非默认位置时使用） |

## 架构

![架构](docs/architecture.png)

## 开源协议

[MIT](LICENSE)。RenderDoc 本身遵循其[上游许可证](https://github.com/baldurk/renderdoc/blob/v1.x/LICENSE.md)。
