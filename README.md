[![GitHub package.json version](https://img.shields.io/github/package-json/v/micro-os-plus/micro-os-plus-iii-tests-sources-xpack)](https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack/blob/xpack/package.json)
[![GitHub tag (latest by date)](https://img.shields.io/github/v/tag/micro-os-plus/micro-os-plus-iii-tests-sources-xpack)](https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack/tags/)
[![license](https://img.shields.io/github/license/micro-os-plus/micro-os-plus-iii-tests-sources-xpack)](https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack/blob/xpack/LICENSE)

# A source code library with the µOS++ IIIe tests (an xpm/npm package)

This project provides the source code for testing the µOS++ IIIe projects.

The open-source project is hosted on GitHub as
[micro-os-plus/micro-os-plus-iii-tests-sources-xpack](https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack).

## Maintainer info

This page is addressed to developers who plan to include this source
library into their own projects.

For maintainer info, please see the
[README-MAINTAINER](maintenance/docs/README-MAINTAINER.md) file.

## Install

As a source code library, this project can be integrated into another project
in the traditional way,
by either copying the relevant files into the target project, or by linking
the entire project as a Git submodule.

However, the workflow can be further automated and the most convenient way is
to **add it as a dependency** to the project via **xpm**.

### Install with xpm/npm

Along with the source files, this project also includes a
`package.json` file with the metadata that allows it to be identified as an
**xpm/npm** package that can be installed automatically as a dependency.

#### Prerequisites

A recent [xpm](https://xpack.github.io/xpm/),
which is a portable [Node.js](https://nodejs.org/) command line application
that complements [npm](https://docs.npmjs.com)
with several extra features specific to
**C/C++ projects**.

It is recommended to install/update to the latest version with:

```sh
npm install --global xpm@latest
```

For details please follow the instructions in the
[xPack install](https://xpack.github.io/install/) page.

Warning: Be sure **xpm** is not installed with administrative/root rights.

#### xpm

This source code library can be installed as a sub-folder below `xpacks` with:

```sh
cd my-project
xpm init # Add a package.json if not already present

xpm install github:micro-os-plus/micro-os-plus-iii-tests-sources-xpack#v2.0.0 --save-dev --copy

ls -l xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources
```

Note: On Windows use `dir` and back-slashes.

#### npm

The package can also be installed with [npm](https://docs.npmjs.com)
or related, but the content will end in the `node_modules` folder,
along with JavaScript code;
therefore it is recommended to install C/C++ packages via **xpm**.

### Add as a Git submodule

If, for any reason, xpm/npm are not available, it is always possible
to manually copy the relevant files into the target
project. However, this will need extra maintenance to keep the
project up to date.

A more convenient
solution is to link the entire project as a **Git submodule**,
for example below an `xpacks` folder:

```sh
cd my-project
git init # Unless already a Git project
mkdir -p xpacks

git submodule add https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git \
  xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources
```

## Branches

Apart from the unused `master` branch, there are two active branches:

- `xpack`, with the latest stable version (default)
- `xpack-development`, with the current development version

All development is done in the `xpack-development` branch, and contributions via
Pull Requests should be directed to this branch.

When new releases are published, the `xpack-development` branch is merged
into `xpack`.

## Developer info

### Overview

The µOS++ IIIe tests are generally portable and can run on all supported platforms.

They are in a separate project because the same tests are needed by
each sub-project to run by GitHub CI jobs.

### Status

The **micro-os-plus-iii-tests-sources** source library is fully functional
and is used in multiple subprojects.

### Build & integration info

The project is written in C/C++ and it is expected
to be used in C and C++ projects.

The source code was compiled with GCC and clang (on macOS,
GNU/Linux and Windows), and should be warning free.

To ease the integration of this package into user projects, there
are already made CMake configuration files (see below).

For other build systems, consider the following details:

#### blinky

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/blinky/include`

##### Source files

The source files to be added to the build are in the src subfolders:

- `sources/blinky/src/main.cpp`

#### cmsis-os-validator

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/cmsis-os-validator/include`

##### Source files

- none

#### instrumentation

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/instrumentation/include`

##### Source files

- `sources/instrumentation/src/main.cpp`
- `sources/instrumentation/src/SEGGER_SYSVIEW_Config.cpp`

#### mutex-stress

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/mutex-stress/include`

##### Source files

- `sources/mutex-stress/src/main.cpp`
- `sources/mutex-stress/src/test.cpp`

#### rtos-apis

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/rtos-apis/include`

##### Source files

- `sources/rtos-apis/src/main.cpp`
- `sources/rtos-apis/src/...`

#### unit

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/unit/include`

##### Source files

- `sources/unit/src/main.cpp`
- `sources/unit/src/...`

#### unit-cpp-api

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/unit-cpp-api/include`

##### Source files

- `sources/unit-cpp-api/src/main.cpp`
- `sources/unit-cpp-api/src/...`

##### Dependencies

- `@micro-os-plus/micro-test-plus`

#### unit-c-api

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/unit-c-api/include`

##### Source files

- `sources/unit-c-api/src/main.cpp`
- `sources/unit-c-api/src/...`

##### Dependencies

- `@micro-os-plus/micro-test-plus`

#### unit-posix-io

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/unit-posix-io/include`

##### Source files

- `sources/unit-posix-io/src/main.cpp`
- `sources/unit-posix-io/src/...`

##### Dependencies

- `@micro-os-plus/micro-test-plus`

#### unit-posix-layer

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/unit-posix-layer/include`

##### Source files

- `sources/unit-posix-layer/src/main.cpp`
- `sources/unit-posix-layer/src/...`

##### Dependencies

- `@micro-os-plus/micro-test-plus`

#### tiny-usart

##### Include folders

The following folders should be passed to the compiler during the build:

- `sources/tiny-usart/include`

##### Source files

- `sources/tiny-usart/src/main.cpp`

The test uses the `<test-tiny-usart.h>` header of the platform, which defines
the `test_usart` class, with the `open()`, `write()`, and `close()` members.
The expected output is in `sources/tiny-usart/expected-output.txt`.

#### Preprocessor definitions

- none

#### Compiler options

- `-std=c++20` or higher for C++ sources

#### Dependencies

- none

#### CMake

To integrate the **micro-os-plus-iii-tests-sources** source library
into a CMake application,
add the test folders to the build:

```cmake
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/blinky")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/cmsis-os-validator")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/instrumentation")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/mutex-stress")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/rtos-apis")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/unit")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/unit-cpp-api")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/unit-c-api")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/unit-posix-io")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/unit-posix-layer")
add_subdirectory("xpacks/@micro-os-plus/micro-os-plus-iii-tests-sources/sources/tiny-usart")
```

The result is an interface library that can be added as an application
dependency with:

```cmake
target_link_libraries(your-target PRIVATE

  test::unit
)
```

Similarly for the other tests:

```cmake
test::blinky
test::cmsis-os-validator
test::instrumentation
test::mutex-stress
test::rtos-apis
test::tiny-usart
test::unit-cpp-api
test::unit-c-api
test::unit-posix-io
test::unit-posix-layer
```

### Examples

- none

### Known problems

- none

## License

Unless otherwise stated, the content is released under the terms of the
[MIT License](https://opensource.org/licenses/mit/),
with all rights reserved to
[Liviu Ionescu](https://github.com/ilg-ul).
