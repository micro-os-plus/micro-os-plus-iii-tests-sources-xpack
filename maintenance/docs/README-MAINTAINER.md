[![GitHub issues](https://img.shields.io/github/issues/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.svg)](https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack/issues/)
[![GitHub pulls](https://img.shields.io/github/issues-pr/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.svg)](https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack/pulls)

# Maintainer info

## Project repository

The project is hosted on GitHub:

- <https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git>

To clone the stable branch (`xpack`), run the following commands in a
terminal (on Windows use the _Git Bash_ console):

```sh
rm -rf ~/Work/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git && \
mkdir -p ~/Work/micro-os-plus && \
git clone \
  https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git \
  ~/Work/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git
```

For development purposes, clone the `xpack-development` branch:

```sh
rm -rf ~/Work/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git && \
mkdir -p ~/Work/micro-os-plus && \
git clone \
  --branch xpack-development \
  https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git \
  ~/Work/micro-os-plus/micro-os-plus-iii-tests-sources-xpack.git
```

## Prerequisites

A recent [xpm](https://xpack.github.io/xpm/), which is a portable
[Node.js](https://nodejs.org/) command line application.

## Generated files

Some of the files of this project are generated from the templates of
`npm-packages-helper`; do not edit them. How to link the helper and
regenerate them is described in
[`README-TOP-COMMONS.md`](README-TOP-COMMONS.md).

## How to make new releases

### Release schedule

There are no fixed releases.

### Check Git

In the `micro-os-plus/micro-os-plus-iii-tests-sources-xpack` Git repo:

- switch to the `xpack-development` branch
- if needed, merge the `xpack` branch

There is no need to add a tag here; it will be added when the release is created.

### Increase the version

Update the `package.json` file: set the version of the next release,
with the `-pre` suffix, for example `2.0.0-pre`; the final version is
set later, by `npm version` (see below).

### Fix possible open issues

Check GitHub issues and pull requests:

- <https://github.com/micro-os-plus/micro-os-plus-iii-tests-sources-xpack/issues/>

and fix them; assign them to a milestone (like `2.0.0`).

### Update the `README*.md` files

Update the following files to reflect the changes
related to the new version:

- `README-MAINTAINER.md`
- `README.md`

### Update `CHANGELOG.md`

- run `npm run update-changelog`, which adds to `CHANGELOG.md` the
  commits more recent than the latest one already listed, as
  `- <hash> <subject>` items, under a `## <date>` heading
- open the `CHANGELOG.md` file, and check if all previous fixed
  issues are in; edit the items if needed
- commit with a message like _prepare v2.0.0_

### Push changes

- commit and push

### Commit the new version

- select the `xpack-development` branch
- commit all changes
- run `npm run npm-pack` and check the content of the package, which
  should list only `package.json`, `README.md`, `LICENSE`,
  `CHANGELOG.md`, and the `sources/` folder; if other files are listed,
  fix the `.npmignore` template of `npm-packages-helper`, since the file
  is generated (see _Generated files_ above)
- `npm version 2.0.0`
- the `postversion` npm script should push to origin and update tags

### Update the stable branch

When the package is considered stable:

- with a Git client (VS Code is fine)
- merge `xpack-development` into `xpack`
- push to GitHub
- select `xpack-development`
