# chimeloop

[English README](README.md)

chimeloop 是一款适用于 64 位 Windows 的声音提醒工具。你可以选一段音频，让它每天定时播放，也可以设置间隔，让它在一天内多次提醒。工作时可以将窗口最小化到系统托盘。

## 设置提醒

1. 打开 `chimeloop.exe`。程序通过 Windows Media Player 组件播放音频。如果启动时提示播放器不可用，请在 Windows 中启用该组件，然后重新打开程序。
2. 点击**增加**（`Alt+A`），输入提醒名称，例如“起来活动”。
3. 将**起始时间**设为每天第一次提醒的时间，将**间隔时间**设为两次提醒之间的时长。例如，想从早上 9 点起每半小时活动一次，就分别填入 `09:00:00` 和 `00:30:00`。当天最后一次提醒是 23:30，第二天从 09:00 重新开始。如果每天只需提醒一次，将间隔设为 `00:00:00`。
4. 点击**选择...**，选取一个 WAV、MP3、AAC、M4A 或 FLAC 文件，再点击**确定**。请将音频文件保留在所选位置，供程序播放。

## 提醒响起时

响铃的提醒会移到列表顶部，名称旁会出现闹钟图标。如果多个提醒到期，程序会轮流播放它们的音频，每次播放结束后停顿一秒。拖动音量滑块可以调节音量。点击**停止**（`Alt+S`）可让所有正在响铃的提醒静音并清空播放队列。到了各自的下一个提醒时间，它们还会再次响起。如果某个音频播放失败，程序会在列表中标记对应的提醒，并继续播放其他音频。可以修改该提醒，重新选择文件。

- **修改或删除提醒。** 双击名称，或选中后点击**修改**（`Alt+M`）。要移除提醒，选中后点击**删除**（`Alt+D`）。列表最多可保存 128 个提醒。
- **让提醒在后台运行。** 将窗口最小化，程序会继续提醒。点击系统托盘图标或再次打开程序，即可恢复已运行的窗口。关闭窗口或点击**退出**（`Alt+Q`）会结束程序，下次打开时会载入已保存的提醒。
- **选择界面语言。** 打开**关于**（`Alt+O`），在**语言**下拉框中选择语言。界面文字和布局方向会立即更新，下次启动时会沿用你的选择。首次启动时使用 Windows 的区域语言。若只想在本次启动时使用简体中文，可运行 `.\chimeloop.exe --lang zh-CN`。
- **查找设置和日志。** 提醒保存在当前 Windows 用户的注册表项 `HKCU\Software\WanWuoAlarm\SettingsItems` 下。遇到播放问题时，可以查看可执行文件旁的 `chimeloop.log`。如果安装目录无法写入，日志会保存到 `%LOCALAPPDATA%\chimeloop\chimeloop.log`。

## 从源码构建

桌面程序使用 C99 和 Win32。以下命令从仓库根目录运行，需要 CMake 3.16 或更高版本。

### 在 Windows 上构建

安装 x64 MinGW-w64 工具链。打开 Windows 命令提示符，确保 `PATH` 中能找到 CMake、`gcc`、`windres` 和 `mingw32-make`，然后执行以下命令。

```bat
cmake -S . -B build-win64 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-win64
```

运行 `build-win64\chimeloop.exe` 即可启动程序。此构建包含提醒调度、播放事件与队列、注册表保存、重复启动以及界面的测试。进入构建目录即可运行测试。

```bat
cd build-win64
ctest --output-on-failure
```

### 在 Linux 上交叉编译

安装 Make 和 x64 MinGW-w64 工具链，其中应包含 `x86_64-w64-mingw32-gcc` 和 `x86_64-w64-mingw32-windres`。使用仓库提供的工具链文件构建 Windows 可执行文件。

```sh
cmake -S . -B build-win64 -DCMAKE_TOOLCHAIN_FILE=cmake/windows-x64.cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build-win64
```

将生成的 `build-win64/chimeloop.exe` 复制到 Windows 电脑上即可运行。

### 在 Linux 上测试调度逻辑

使用本机的 64 位 C 编译器，并指定独立的构建目录。测试覆盖每日重复提醒以及跨午夜后从次日起始时间重新调度的行为。

```sh
cmake -S . -B build-tests -DBUILD_TESTING=ON
cmake --build build-tests
(cd build-tests && ctest --output-on-failure)
```

### 更新翻译

`resources/Strings.en.resx` 提供英文界面的文字。如果所选区域和对应语言都缺少某条翻译，程序会采用 `resources/Strings.resx` 中的默认文字。修改资源文件后，用 Python 3.9 或更高版本运行 `python3 tools/resources.py`，重新生成仓库中的 `native/translations.inc`，再构建程序。
