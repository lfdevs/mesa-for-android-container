# Contributing

**Mesa for Android Container** is a Mesa build for containers on Android (PRoot, Chroot, LXC, Droidspaces, etc.). Its modified source can also be used for builds targeting Android or Termux.

You can contribute to this project in the following ways.

## Issues

You are welcome to report driver performance on your device and problems you encounter in [issues](https://github.com/lfdevs/mesa-for-android-container/issues). Feature requests, project suggestions, and other feedback are also welcome.

## Pull requests

Opening [pull requests](https://github.com/lfdevs/mesa-for-android-container/pulls) is the most direct way to contribute to the project, and it is greatly appreciated. Please keep the following in mind:

- The `main` branch is currently used only for documentation (`.github/docs`), workflows (`.github/workflows`), and similar content. The latest driver source is no longer updated on this branch, so please do not set `main` as the base branch for PRs that change driver source code.
- Set `dev/adreno-main` as the base branch for PRs that change source code for Adreno GPU drivers such as Freedreno and Turnip.
- Set `dev/mali-main` as the base branch for PRs that change source code for Mali GPU drivers such as Panfrost and PanVK.
- For more information about this project's builds, branches, workflows, and related topics, see the [development documentation](docs/common/development.md).

## Get more involved

If you would like to get more involved in the project, for example by communicating with us more easily, participating in day-to-day testing, or helping maintain this repository as a collaborator, please contact me on Discord (username: `lfdevs`).
