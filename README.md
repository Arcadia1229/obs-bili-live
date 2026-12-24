# obs-bili-live

适用于 **OBS Studio 33.x (Windows 64位)** 的原生 B 站直播插件。

## 功能特性

- **控制按钮面板快捷入口**（纯插件动态注入，不修改 OBS 原生文件，卸载即消失）：
  - **开始B站直播 / 停止B站直播**：开关 B 站直播间，开播后自动将推流服务器和推流码写入 OBS。
  - **B站直播设置**：快捷打开原生 OBS 样式的设置窗口（与顶部菜单 `工具 → B站直播设置` 一致）。
- **原生 OBS Qt6 样式设置窗口**：
  - 手机 B 站 APP 扫码登录，凭证本地持久化，下次打开免扫码。
  - 查看直播间号、直播标题与分区。登录后每 30 秒自动同步直播间状态，分别显示 B 站开播状态和 OBS 推流状态。
  - 修改直播间标题。
  - **实时修改直播分区**：支持一级分区筛选与全部分区关键词搜索，开播前与直播中均可实时切换且不断流。
  - 开播触发人脸识别（`code=60024`）时，窗口内直接弹出人脸识别二维码。
  - 查看/复制推流服务器与推流码（推流码默认星号隐藏防泄露）。

## 开播与停播联动

在「工具 → B站直播设置」中可分别勾选以下两项，修改后自动保存。两项默认关闭，升级后也需要手动开启。退出账号会清除联动偏好。

- **B 站开播后自动推流**：点击「开始B站直播」，按提示完成必要的认证。插件确认 B 站开播成功并核对推流地址和推流码后，自动启动 OBS 推流。关闭此项时，仍需点击 OBS 的「开始直播」。
- **OBS 与 B 站联动停播**：在 OBS 中正常停止推流后，插件会关闭对应的 B 站直播间。点击「停止B站直播」也会先停止匹配的 OBS 推流，再关闭直播间。关闭此项时，两边需要分别停止。

联动停播仅适用于本次运行中由插件取得且与当前 OBS 推流配置匹配的直播。异常断线不会单独触发联动停播。在手机或网页端结束直播只会同步状态，不会强制停止 OBS 推流。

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

## 致谢

- B 站 `pc_link` 签名与开播流程参考自 [Ganlv 的 Bilibili 开播油猴脚本](https://greasyfork.org/scripts/575432)。
- 二维码编码使用 [Project Nayuki QR-Code-generator](https://github.com/nayuki/QR-Code-generator) (MIT License)。

## License

MIT License
