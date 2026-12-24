# Change & release log

Releases in reverse chronological order.

Please check
[GitHub](https://github.com/micro-os-plus/micro-os-plus-iii-tests-xpack/issues)
and close existing issues and pull requests.

## 2026-12-22

- 09b0116 add the test of the children of an ended thread
- 4ad27e9 test prio_ceiling() above the ceiling
- ccf55ed test the assigned priority
- e2563ff test the timers with a first expiration
- cddb8ba tolerate stalls in the absolute timeout tests
- fe6abfe test the uninterruptible mutex
- 652a007 test the size of the receive buffer of a message queue
- 1e2b068 rename the usart test to tiny-usart

## 2026-12-21

- c9dfb3e #2: add the usart test
- bb33f5a test the absolute-time waits
- a05c2b1 avoid two clang warnings in the unit test
- 17d74c9 test the hand-off of message queues
- a31557f test the hand-off of semaphores and memory pools

## 2026-12-20

- 2a17c31 test the order of threads of equal priority
- a34e248 test a thread killed in join()
- 7ffc828 test errno in the POSIX I/O functions
- 779698f test the end of the block devices
- ba1844e test lseek() on block devices, and utime()
- 06583c6 test the lookup and the errors of the file systems
- d64d84e test the sockets and the overflow of writev()
- 9d52387 add tests for the POSIX I/O classes
- 4c12c82 test the priority ceiling of the mutexes
- 15e489d test the timed waits that run after the deadline
- 0565314 test that wait() returns with the mutex locked
- e0f4bbf test the reset of an owned mutex
- 3dfdb09 test the priority inheritance in chains
- 02ae20c test the wake-up of a killed thread
- 138d688 test the robust mutexes
- 40aa63f test the deferred switches and the queue order
- ef5f6ff consider the ticks in the C yield test
- 7e212df test the members of the C structures
- 1fe4d01 test the functions added to the C API
- 4bf8fd7 test os_sysclock_steady_now()
- 84250d4 test a queue with more than 255 messages
- e796bf7 test the idle priority option set to false
- a943370 test that the clock ticks are not nested
- 9f01554 test the lifo allocators with a name
- c5d3e1c test a stream used by several threads
- 6db439b test the guards of the local static objects
- 2d2a1ac test the exceptions caught by several threads
- 30cf8bd test join() while another thread is busy
- e9b20e8 test the switch at mutex::unlock()
- 4071f71 test event_flags::raise() with several waiters
- 5cf7c09 test scheduler::current_thread()
- 442edf6 remove OS_DISABLE_RESET_HARDWARE

## 2026-12-19

- eae88dc #1: test the FPU and MVE registers of the threads

## 2026-12-17

- aba7e65 README-MAINTAINER.md: use npm run npm-pack
- 9c7fbcf package.json: align the description
- 8cbd2e4 1.1.0
- d286342 prepare v1.1.0
- 61c9719 regenerate top commons
- f28d63a rename the package to iii-tests-sources
- bff0476 regenerate top commons
- 4c998bc add package-lock.json
- a105b65 link the renamed micro-os-plus::iii-rtos
- db96b83 regenerate top commons

## 2026-12-16

- 2f4fab0 CHANGELOG: update
- c540030 regenerate top commons
- bde9e9c regenerate top commons
- b5f886f split the test libraries in public and private
- d878643 .claude: describe the project and its tests
- 66c22d2 regenerate top commons

## 2026-12-11

- 50e0530 CHANGELOG: prepare v1.1.0
- 2f20b2d README-MAINTAINER.md: update the release procedure
- b4576ba update the copyright notices to 2026
- abf6be6 package.json: add the formatter actions

## 2026-12-10

- 683e87a test the alignment of the queue and pool storage

## 2026-12-09

- 2a64a36 re-generate top commons
- 1a463e6 use the name of the tests-xpack repository

## 2026-12-08

- 1785e47 package.json: update the scripts and actions
- 1678619 re-generate top commons
- d89e4f5 package.json: remove git-pull-helper

## 2026-12-04

- 13cc309 package.json: remove the helper devDependency

## 2026-12-03

- 5729678 re-generate top commons
- 6ee2b61 re-generate top commons
- b48117b README: fix the overview sentence
- 88f953d 1.0.2
- f7b70b0 format the CMakeLists.txt, fix the lock name
- 944a990 do not fail on the QEMU hrclock steps back

## 2026-12-02

- 064b7a5 1.0.1
- 0948e8a .claude/skills/github-commit/SKILL.md: re-generate
- 845e358 skip meson, re-generate xcdl-export
- 3208fe2 1.0.0
- c1f2682 package.json: fix the package name
- c0c1875 add test sources
- a1a84dc re-generate top commons
- ba44c6d .npmignore preliminary content
- 32c3097 .gitignore: add xPack specifics
- a926927 LICENSE: update copyright owner
- 599fd6f README: 'no master' notice
- e4d014c Initial commit
