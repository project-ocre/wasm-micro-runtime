;; Copyright (c) contributors to Project Ocre,
;; which has been established as Project Ocre a Series of LF Projects, LLC
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

(module
  (import "wasi_snapshot_preview1" "fd_read"
    (func $fd_read (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "fd_write"
    (func $fd_write (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "poll_oneoff"
    (func $poll_oneoff (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "sched_yield"
    (func $sched_yield (result i32)))

  (memory (export "memory") 1 10)
  ;; What the linker of clang writes, to have a stack for each thread
  (global $stack_pointer (mut i32) (i32.const 8192))
  (global (export "__data_end") i32 (i32.const 4096))
  (global (export "__heap_base") i32 (i32.const 8192))

  (global $signal (mut i32) (i32.const 0))

  ;; one iovec at 0, for the 5 bytes at 16
  (data (i32.const 0) "\10\00\00\00\05\00\00\00")
  (data (i32.const 16) "hello")

  ;; What the host calls. It also changes the size of the memory, which the
  ;; interrupted function has to notice.
  (func (export "handler") (param i32) (result i32)
    (drop (memory.grow (i32.const 1)))
    (global.set $signal (local.get 0))
    (i32.const 0))

  (func (export "bad_handler") (param i32) (result i32)
    (unreachable))

  (func (export "get_signal") (result i32)
    (global.get $signal))

  ;; Returns the signal, and uses the last bytes of the memory
  (func (export "yield") (result i32)
    (loop $again
      (i32.store (i32.const 256)
        (i32.add (i32.load (i32.const 256)) (i32.const 1)))
      (drop (call $sched_yield))
      (br_if $again (i32.eqz (global.get $signal))))
    (i32.store
      (i32.sub (i32.mul (memory.size) (i32.const 65536)) (i32.const 4))
      (global.get $signal))
    (i32.load
      (i32.sub (i32.mul (memory.size) (i32.const 65536)) (i32.const 4))))

  ;; Counts forever, without calling WASI. yield does it with a call.
  (func (export "count")
    (loop $again
      (i32.store (i32.const 256)
        (i32.add (i32.load (i32.const 256)) (i32.const 1)))
      (br $again)))

  ;; These return the error of WASI
  (func (export "read") (result i32)
    (call $fd_read (i32.const 0) (i32.const 0) (i32.const 1) (i32.const 32)))

  (func (export "write") (result i32)
    (call $fd_write (i32.const 1) (i32.const 0) (i32.const 1) (i32.const 32)))

  ;; Sleep with the monotonic clock
  (func (export "sleep") (param $seconds i32) (result i32)
    (i64.store (i32.const 64) (i64.const 0))
    (i32.store8 (i32.const 72) (i32.const 0))
    (i32.store (i32.const 80) (i32.const 1))
    (i64.store (i32.const 88)
      (i64.mul (i64.extend_i32_u (local.get $seconds)) (i64.const 1000000000)))
    (i64.store (i32.const 96) (i64.const 0))
    (i32.store16 (i32.const 104) (i32.const 0))
    (call $poll_oneoff (i32.const 64) (i32.const 128) (i32.const 1) (i32.const 32))))
