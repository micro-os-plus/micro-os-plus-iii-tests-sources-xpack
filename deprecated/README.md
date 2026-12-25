# Deprecated

This folder keeps the test applications which were replaced by newer ones.
They are kept only as a reference; they are not built, not run, and not
maintained.

- `unit` - the functional tests of the RTOS and of the POSIX layer, which
  report with `printf()`. It was replaced by four µTest++ programs, one for
  each API: `unit-cpp-api`, `unit-c-api`, `unit-posix-layer`, and
  `unit-posix-io`, in the `sources` folder. The correspondence between the
  old and the new checks is in `maintenance/docs/unit-tests-migration.md`.

New tests must not be added here.
