# chimeloop

[Read this guide in Simplified Chinese](README.zh-CN.md)

chimeloop is an audio reminder app for 64-bit Windows. Pick a sound and a time to hear it each day, or set an interval for reminders throughout the day. You can minimize the app to the system tray while you work.

## Set up a reminder

1. Open `chimeloop.exe`. The app uses the Windows Media Player component for playback. If it reports that the player is unavailable at startup, enable the component in Windows and reopen the app.
2. Click **Add** (`Alt+A`) and enter a name, such as “Stretch”.
3. Set **Start time** to the first reminder of the day and **Interval** to the time between reminders. For a stretch break every half hour starting at 09:00, enter `09:00:00` and `00:30:00`. The last reminder is at 23:30, and the schedule starts again at 09:00 the next day. For just one reminder each day, set the interval to `00:00:00`.
4. Click **Browse...** to select a WAV, MP3, AAC, M4A, or FLAC file, then click **OK**. Keep the file at that path so chimeloop can play it.

## When a reminder sounds

A ringing reminder moves to the top of the list with an alarm clock icon. If several reminders are due, chimeloop cycles through their audio files with a one-second pause between plays. Use the volume slider to adjust the sound. Click **Stop** (`Alt+S`) to silence all active reminders and clear the playback queue. Each reminder will sound again at its next scheduled time. If a file fails to play, chimeloop marks its reminder in the list and continues with the other sounds. Edit the reminder to choose a replacement file.

- **Edit or delete a reminder.** Double-click its name, or select it and click **Edit** (`Alt+M`). To remove it, select it and click **Delete** (`Alt+D`). The list holds up to 128 reminders.
- **Keep reminders running in the background.** Minimize the window. Click the tray icon or open the executable again to bring back the running window. Closing the window or choosing **Exit** (`Alt+Q`) quits the app. Your reminders are saved for the next launch.
- **Choose the interface language.** Open **About** (`Alt+O`) and pick a language. The text and reading direction change immediately, and chimeloop remembers your choice. On first launch it uses your Windows locale. To override the saved language for one launch, run `.\chimeloop.exe --lang en`.
- **Find settings and logs.** Reminders are saved for your Windows account under `HKCU\Software\WanWuoAlarm\SettingsItems`. For playback errors, check `chimeloop.log` beside the executable. If chimeloop cannot write there, it uses `%LOCALAPPDATA%\chimeloop\chimeloop.log`.

## Build from source

The desktop app uses C99 and Win32. Run the commands below from the repository root with CMake 3.16 or later.

### On Windows

Install an x64 MinGW-w64 toolchain. Open a Windows command prompt with CMake, `gcc`, `windres`, and `mingw32-make` on your `PATH` and build the app.

```bat
cmake -S . -B build-win64 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-win64
```

Launch `build-win64\chimeloop.exe`. This build includes tests for scheduling, playback events and queue handling, registry saves, concurrent launches, and the user interface. Run them from the build directory.

```bat
cd build-win64
ctest --output-on-failure
```

### Cross-compile on Linux

Install Make and the x64 MinGW-w64 tools, including `x86_64-w64-mingw32-gcc` and `x86_64-w64-mingw32-windres`. Build the Windows executable with the supplied toolchain file.

```sh
cmake -S . -B build-win64 -DCMAKE_TOOLCHAIN_FILE=cmake/windows-x64.cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build-win64
```

Copy `build-win64/chimeloop.exe` to your Windows machine to run it.

### Test the scheduler on Linux

Use a native 64-bit C compiler and a separate build directory. These tests cover daily repeats and rollover at midnight.

```sh
cmake -S . -B build-tests -DBUILD_TESTING=ON
cmake --build build-tests
(cd build-tests && ctest --output-on-failure)
```

### Update translations

`resources/Strings.en.resx` supplies English captions. If a caption is missing from the selected locale and its parent language, chimeloop uses `resources/Strings.resx`. After editing a resource file, run `python3 tools/resources.py` with Python 3.9 or later to regenerate the checked-in `native/translations.inc`, then rebuild.
