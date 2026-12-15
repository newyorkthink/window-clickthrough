# window-clickthrough

一个用于 X11 的轻量窗口鼠标穿透工具，适合 i3wm、Openbox、Xfce 等 X11 桌面环境。

它只修改所选窗口的 **X11 输入区域**：窗口仍然显示和刷新，但鼠标点击、滚轮会落到后面的窗口。它不会修改窗口透明度、位置、大小或置顶状态。

> **状态说明**：当前版本（`v1.1.0`）已作为**最终功能稳定版本**发布，核心功能已完整，后续不再新增其他功能（仅在出现严重缺陷时按需维护）。

## 使用效果

每次运行：

```text
鼠标变成十字 → 左键点击任意窗口 → 切换该窗口的鼠标穿透状态
```

可以让多个窗口同时穿透。需要恢复时再次运行并选择对应窗口；选择窗口时按鼠标右键可以取消。使用 `--restore` 可以一次恢复全部窗口。

## 下载与运行

从 Releases 下载：

```text
window-clickthrough-1.1.0-x86_64.AppImage
```

赋予执行权限：

```bash
chmod +x window-clickthrough-1.1.0-x86_64.AppImage
```

运行：

```bash
./window-clickthrough-1.1.0-x86_64.AppImage
```

不依赖后台服务，不需要 root 权限。

## Kando 配置

Kando 的“执行命令”填写 AppImage 的绝对路径。以下路径中的 `<用户名>` 需要按实际环境替换：

```bash
/home/<用户名>/Applications/window-clickthrough-1.1.0-x86_64.AppImage
```

项目名称可写：

```text
窗口穿透 / 恢复
```

## 命令行参数

```bash
# 选择一个窗口并切换它的穿透状态
./window-clickthrough-1.1.0-x86_64.AppImage

# 一次恢复全部穿透窗口
./window-clickthrough-1.1.0-x86_64.AppImage --restore

# 查看活动窗口数量和窗口 ID；有活动窗口时退出码为 0，否则为 1
./window-clickthrough-1.1.0-x86_64.AppImage --status

# 查看帮助和版本
./window-clickthrough-1.1.0-x86_64.AppImage --help
./window-clickthrough-1.1.0-x86_64.AppImage --version
```

## 工作方式与安全处理

- 使用 X11 SHAPE 扩展的 `ShapeInput` 区域实现鼠标穿透。
- 同时处理应用窗口和窗口管理器创建的直接父级边框窗口。
- 可以同时管理多个穿透窗口，每个窗口可独立开启或恢复。
- 选择窗口前会临时恢复已管理窗口的输入区域，选择结束后继续保持其他窗口的穿透状态。
- 状态文件保存在当前用户的 `XDG_RUNTIME_DIR`；不可用时回退到仅当前用户可访问的 `/tmp` 目录。
- 在目标窗口写入随机令牌；窗口关闭或 X11 窗口 ID 被复用后，不会恢复到无关窗口。
- 使用文件锁阻止多个实例同时修改状态。
- 恢复时只恢复鼠标输入区域，不修改其他窗口属性。

## 限制

- 仅支持 X11，不支持原生 Wayland 窗口。
- 开启穿透后无法直接操作该窗口；再次运行工具并选择它可以恢复，`--restore` 可恢复全部窗口。
- 恢复操作将输入区域恢复为窗口默认矩形；原本使用自定义输入形状的特殊窗口不建议使用。
- 当前发布只构建 x86_64 AppImage。

## 维护状态

- 本仓库已于 `v1.1.0` 达到**最终稳定版本**，单/多窗口鼠标穿透切换、右键取消、`--restore` 全部恢复、`--status` 状态查询及 x86_64 AppImage 构建均已完成并经测试验证。
- 后续不再新增其他功能（如透明度调整、置顶控制、后台常驻或 Wayland 支持），仅在出现影响可用性的严重问题时按需修复。

## 本地构建

Debian/Ubuntu：

```bash
sudo apt-get install build-essential libx11-dev libxext-dev xvfb xdotool x11-utils
make check
scripts/build-appimage.sh
```

Arch Linux：

```bash
sudo pacman -S --needed base-devel libx11 libxext xorg-server-xvfb xdotool xorg-xdpyinfo
make check
scripts/build-appimage.sh
```

生成文件位于：

```text
dist/window-clickthrough-1.1.0-x86_64.AppImage
```

## GitHub Actions

工作流只在以下情况构建：

- `main` 中与源码、测试、打包或工作流有关的文件发生变化。
- 手动运行 `Build AppImage`。

文档单独修改不会触发构建。构建过程会先执行编译警告检查和 Xvfb 集成测试，再生成 AppImage、SHA-256 校验文件和 Release。

每个 Release 只列出对应版本的变更；旧版本说明保留在各自的 Release 页面中。
