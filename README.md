<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="data/icons/logo-dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="data/icons/logo.svg">
    <img src="data/icons/logo.svg" width="42%" alt="终听">
  </picture>
</p>

<hr />

<p align="center" style="font-size: 18px;">
<a href="https://github.com/youshiyouzhong/zhongting/actions/workflows/build.yml"><img src="https://github.com/youshiyouzhong/zhongting/actions/workflows/build.yml/badge.svg" alt="构建状态"></a>
<a href="https://github.com/youshiyouzhong/zhongting/releases"><img src="https://img.shields.io/github/v/release/youshiyouzhong/zhongting?label=%E6%9C%80%E6%96%B0%E7%89%88%E6%9C%AC" alt="最新版本"></a>
</p>

<hr />

<p align="center">
<a href="https://github.com/youshiyouzhong/zhongting/releases">下载</a> ·
<a href="BUILD.md">从源码构建</a> ·
<a href="CHANGELOG.md">更新日志</a> ·
<a href="ROADMAP.md">路线图</a>
</p>

## 关于终听

**终听（zhongting）** 是一款可定制的桌面音乐播放器，专注于「本地曲库 + 沉浸式播放」这两件事。

界面可以像积木一样自由拼装：从空白画布开始搭建，也可以套用内置布局。播放页提供唱片机式的全屏体验，转盘、唱臂、歌词与底栏会跟随当前封面的颜色自动调色。插件体系覆盖解码器、标签读取、DSP、界面控件与各类集成，脚本引擎则负责列表显示格式、查询条件与自动播放列表逻辑。

<p align="center">
  <img src="docs/screenshot-nowplaying.png" width="88%" alt="终听全屏播放页">
</p>

## 主要特性

### 播放

- 支持 FLAC、MP3、MP4、Vorbis、Opus、WavPack、WAV、AIFF、MKA、Musepack、Monkey's Audio 等主流音频格式与容器
- 可选插件扩展 VGM 与各类音轨／模块音乐格式，并可直接播放压缩包内的文件
- 支持 CUE 分轨，含内嵌 CUE
- 支持音频 CD 播放与抓轨，整盘可做完整性校验与 AccurateRip 验证
- 网络电台发现与远程音频流播放
- 无缝播放与位精确（bit-perfect）输出
- 以播放列表或以播放队列为主的两种播放方式
- 暂停、停止、跳转、切歌与自动衔接均可配置淡入淡出与交叉淡化
- 波形进度条、频谱、声谱图、示波器、VU 表与峰值表、projectM 可视化
- 音频输出与设备设置，命令行控制播放及打开文件、目录与网络地址

### 音频与标签工具

- ReplayGain 播放支持与扫描
- DSP 链：均衡器、重采样、变速、变调，以及插件提供的其他 DSP
- 内置标签编辑器与元数据管理，快速标记（Quick Tagger）可自定义动作
- MusicBrainz 元数据检索
- 封面嵌入、下载、查看、导出与提取
- 文件重命名、复制、移动与删除
- 音频转换：WAV、FLAC、ALAC、WavPack、MP3、AAC、Vorbis、Opus，转换配置可保存复用

### 曲库与播放列表

- 曲库与播放列表的高级筛选与搜索
- 评级、播放次数与「喜欢」标记
- 曲库统计与收听历史
- 普通播放列表与自动播放列表，M3U/M3U8 导入导出
- 播放队列、曲库树与目录浏览视图
- 曲库筛选器支持封面流与列表内展开

### 界面、脚本与定制

- 界面可从空白画布自由搭建，内置多套预设布局
- 主题系统：颜色、字体与外观三套预设，可导入导出主题文件，并支持从封面提取配色
- **唱片机式全屏播放页**：转盘、唱臂与歌词，随封面颜色动态调色，浅色／深色两套出片质感
- 歌词搜索、编辑、同步与显示
- FooScript 脚本支持高级显示格式、显示逻辑、查询条件与自动播放列表
- 多数控件与视图支持富文本与脚本格式化
- 可配置应用级与全局快捷键

### 插件与集成

- MPRIS（Linux 桌面与媒体键集成）
- 桌面播放通知与通知栏控制
- 播放期间阻止休眠与熄屏
- Last.fm、Libre.fm、ListenBrainz 与自定义服务的听歌记录
- Discord Rich Presence（支持封面）
- 运行服务：从播放器启动外部程序

Official plugins are also available separately for [ASAP](https://github.com/fooyin/fooyin-plugin-asap), [libvgm](https://github.com/fooyin/fooyin-plugin-libvgm) and [vgmstream](https://github.com/fooyin/fooyin-plugin-vgmstream).

## 平台支持

- **Windows**：主要开发与验证平台（Qt 6 + MSVC，x64 / arm64）
- **Linux**：提供 deb、rpm、AppImage 与 Flatpak 打包配置
- **macOS**：保留构建配置，用于本地自用构建

## 从源码构建

依赖、构建选项与安装步骤见 [BUILD.md](BUILD.md)。Windows 下使用 MSVC 2022 + Qt 6.12 + vcpkg 的参考流程如下：

```
cmake --preset release
cmake --build build-release-vcpkg -j <核心数>
```

构建产物为 `build-release-vcpkg/run/zhongting.exe`，插件与资源位于同一目录。

## 数据与配置位置

- 配置与布局：`%LOCALAPPDATA%\zhongting`（Windows）、`~/.config/zhongting`（Linux）
- 曲库数据库与封面缓存：`%APPDATA%\zhongting`（Windows）、`~/.local/share/zhongting`（Linux）

首次启动时会检测旧目录。如果新目录尚不存在而上游命名（`fooyin`）的目录存在，程序会把整棵目录树复制过去，曲库、播放统计、布局与主题设置一并沿用，无需重新扫描。

## 下载与版本

构建产物发布在 [GitHub Releases](https://github.com/youshiyouzhong/zhongting/releases)，包含 Windows 便携包、Linux 各发行版安装包与 AppImage。推送形如 `v0.16.x` 的版本标签会自动触发构建并发布。

## 文档与反馈

- 构建与依赖问题先看 [BUILD.md](BUILD.md)
- 行为变更与历史版本见 [CHANGELOG.md](CHANGELOG.md)
- 问题与需求请提交到 [Issues](https://github.com/youshiyouzhong/zhongting/issues)

## 致谢与许可

终听基于 [fooyin](https://github.com/fooyin/fooyin)（作者 Luke Taylor）二次开发，在其界面框架、插件体系与脚本引擎之上做了本地化与播放页改造。上游版权归原作者所有。

本项目为自由软件，遵循 [GNU 通用公共许可证第三版或更高版本](COPYING) 发布，源码见本仓库。

## 隐私说明

终听不会向外部服务器上传任何信息。仅在用户主动使用网络功能（如网络电台、歌词检索、元数据查询、听歌记录）时，才会与对应的服务通信。
