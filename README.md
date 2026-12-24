# obs-bili-live

适用于 **OBS Studio 33.x (Windows 64位)** 的原生 B 站直播插件。

## 功能特性

- **控制按钮面板快捷入口**（纯插件动态注入，不修改 OBS 原生文件，卸载即消失）：
  - **开始B站直播 / 停止B站直播**：一键开关 B 站直播间，自动将最新推流服务器与推流码写入 OBS 自定义推流设置；实际推流仍由 OBS 原生「开始直播」按钮控制。
  - **B站直播设置**：快捷打开原生 OBS 样式的设置窗口（与顶部菜单 `工具 → B站直播设置` 一致）。
- **原生 OBS Qt6 样式设置窗口**：
  - 手机 B 站 APP 扫码登录，凭证本地持久化，下次打开免扫码。
  - 查看直播间号、当前开播状态、直播标题与直播分区。
  - 修改直播间标题。
  - **实时修改直播分区**：支持一级分区筛选与全部分区关键词搜索，开播前与直播中均可实时切换且不断流。
  - 开播触发人脸识别（`code=60024`）时，窗口内直接弹出人脸识别二维码。
  - 查看/复制推流服务器与推流码（推流码默认星号隐藏防泄露）。

## 安装方法

1. 完全关闭 OBS Studio。
2. 将 `obs-plugins/64bit/obs-bili-live.dll` 复制到你的 OBS 安装目录：
   ```text
   <OBS安装目录>\obs-plugins\64bit\obs-bili-live.dll
   ```
   （或直接下载 Release 压缩包，将里面的 `obs-plugins` 文件夹解压合并到 OBS 安装根目录。）
3. 重新启动 OBS Studio 即可在右下角「控制按钮」面板与顶部「工具」菜单中看到插件入口。

## 从源码编译

本项目零外部 SDK 依赖，使用 `zig cc / zig c++`（支持 `x86_64-windows-gnu` 目标）直接编译即可：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

编译产物位于 `build\obs-bili-live.dll`。

## 升级与测试

- 首次加载时，插件会将默认位置的旧版明文 `config.ini` 迁移到 Windows DPAPI 加密格式。文件名不变，旧版本无法读取新格式。更换 Windows 用户或回退版本时可能需要重新扫码。
- 退出登录会删除插件的登录凭证。OBS 自己保存的推流设置不在该加密范围内，分享 OBS 配置前请移除推流码。
- OBS 正在推流时，插件会阻止开播和写入新推流配置。退出 OBS 时会等待当前网络操作结束，慢网下可能延迟退出。
- 在仓库根目录运行 `.\tests\run.ps1`，使用 `build` 下的临时配置验证凭证迁移和异步请求管理。可通过 `-ZigPath` 指定编译器路径。

传入 OBS 的 Qt 运行库目录可额外验证登录和人脸认证窗口缩放前后的二维码像素一致性。测试使用 Qt 的 minimal 平台，无需登录。

```powershell
.\tests\run.ps1 -ObsBin "C:\OBS Studio\bin\64bit"
```

## 致谢

- B 站 `pc_link` 签名与开播流程参考自 [Ganlv 的 Bilibili 开播油猴脚本](https://greasyfork.org/scripts/575432)。
- 二维码编码使用 [Project Nayuki QR-Code-generator](https://github.com/nayuki/QR-Code-generator) (MIT License)。

## License

MIT License
