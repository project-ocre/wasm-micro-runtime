;; Copyright (c) contributors to Project Ocre,
;; which has been established as Project Ocre a Series of LF Projects, LLC
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

(module
  (import "wasi_snapshot_preview1" "poll_oneoff"
    (func $poll_oneoff (param i32 i32 i32 i32) (result i32)))

  (memory (export "memory") 1 1 shared)

  ;; Three subscriptions of 48 bytes, from 0: the monotonic clock, the standard
  ;; input, and the clock again. The events are at 256, and their number at 512.
  (data (i32.const 48) "\01\00\00\00\00\00\00\00\01")
  (data (i32.const 16) "\01")
  (data (i32.const 112) "\01")

  (func $poll (param $first i32) (param $count i32) (param $timeout i64)
    (result i32)
    (i64.store (i32.const 24) (local.get $timeout))
    (i64.store (i32.const 120) (local.get $timeout))
    (call $poll_oneoff (local.get $first) (i32.const 256) (local.get $count)
      (i32.const 512)))

  ;; These return the error of WASI, and have a timeout in ns
  (func (export "sleep") (param $timeout i64) (result i32)
    (call $poll (i32.const 0) (i32.const 1) (local.get $timeout)))

  (func (export "poll_input") (param $timeout i64) (result i32)
    (call $poll (i32.const 0) (i32.const 2) (local.get $timeout)))

  ;; This is not supported
  (func (export "poll_two_clocks") (param $timeout i64) (result i32)
    (call $poll (i32.const 0) (i32.const 3) (local.get $timeout)))

  ;; Returns 2 for a timeout
  (func (export "atomic_wait") (param $timeout i64) (result i32)
    (memory.atomic.wait32 (i32.const 1024) (i32.const 0)
      (local.get $timeout))))
