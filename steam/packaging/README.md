# Upload templates (SteamPipe)

Three files to copy into a program's own packaging folder and fill in. They describe one build of one app with a Windows depot and a Linux depot.

**State:** written from Valve's SteamPipe documentation. They have not been run against a real app yet. Check them against the current documentation on the Steamworks partner site before the first upload.

| File | What it is |
|---|---|
| `app_build.vdf` | the build: which app, which depots, where the upload log and cache go |
| `depot_build_windows.vdf` | the Windows depot: which folder is uploaded and what is left out |
| `depot_build_linux.vdf` | the Linux depot, the same way |

## Placeholders

| Placeholder | Replace with |
|---|---|
| `YOUR_APP_ID` | the app id from the partner site |
| `YOUR_BUILD_DESCRIPTION` | a line only you see in the build list, for example the version and date |
| `YOUR_WINDOWS_DEPOT_ID`, `YOUR_LINUX_DEPOT_ID` | the depot ids from the partner site (SteamPipe, Depots). Each appears in `app_build.vdf` and in its own depot file |
| `PATH_TO_WINDOWS_BUILD`, `PATH_TO_LINUX_BUILD` | the folder that holds the finished build for that system, absolute or relative to the folder the `.vdf` files are in |

A program for one system only deletes the other depot file and its line in `app_build.vdf`.

## What is left out of the upload

- `steam_appid.txt`: for development only. A shipped copy makes the game start outside Steam with the wrong assumptions, so both depot files exclude it.
- `*.pdb` (Windows): debug symbols. Remove the line to ship them.

Everything else in the build folder is uploaded, so the folder should hold exactly what the player gets: the executable, `steam_api64.dll` (Windows) or `libsteam_api.so` (Linux) beside it, and the game's data.

## Uploading

With `steamcmd` from the Steamworks SDK (`tools\ContentBuilder`):

```
steamcmd +login <account> +run_app_build <full path>\app_build.vdf +quit
```

The build then appears on the partner site under SteamPipe, Builds, where it is set live on a branch by hand. `BuildOutput` (`output\` beside the `.vdf` files) receives the log and the upload cache; keep it out of version control.
