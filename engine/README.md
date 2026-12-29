# OpenMailStudio conversion engine

OpenMailStudio maintains its conversion engine in this directory. The original import came from [OST2PST](https://github.com/Hyper-Beast/OST2PST) commit [`3ba505c`](https://github.com/Hyper-Beast/OST2PST/tree/3ba505ccd7a192b95ffd2fb1c51531a314482d7c), which contains the engine from `v1.3.0.0`. The original repository preserves the standalone release history.

Follow the [OpenMailStudio build instructions](../README.md#build-and-test) from the repository root. The engine’s [CMake configuration](CMakeLists.txt) builds static libraries. The app links to `OpenMailStudio::Converter`. The root project owns the application entry points, window resources and release version.

Public interfaces live in [include/openmailstudio](include/openmailstudio) and implementations in [src](src). When you change an interface, update its callers in the app and the corresponding regression tests. The root [test configuration](../tests/CMakeLists.txt) registers both app and engine tests. See the [development guide](../DEVELOPMENT.md) for module dependencies and test commands.

The project’s engine code is licensed under [GPL-3.0-only](../LICENSE). The [third-party notices](../THIRD_PARTY_NOTICES.txt) list credits and licenses for references, examples and optional verification tools. See [licenses](../licenses) for the full license texts.
