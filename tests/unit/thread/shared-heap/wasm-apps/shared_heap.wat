;; Copyright (c) contributors to Project Ocre,
;; which has been established as Project Ocre a Series of LF Projects, LLC
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

(module
  (import "wasi" "thread-spawn" (func $spawn (param i32) (result i32)))
  (memory (export "memory") 1 2 shared)

  ;; What the linker of clang writes. The engine needs it to give a stack to the
  ;; threads that the host creates.
  (global $stack_pointer (mut i32) (i32.const 8192))
  (global (export "__data_end") i32 (i32.const 4096))
  (global (export "__heap_base") i32 (i32.const 8192))

  ;; Doubles the number at this address
  (func $double (export "double") (param $address i32) (result i32)
    (i32.store (local.get $address)
      (i32.mul (i32.load (local.get $address)) (i32.const 2)))
    (i32.load (local.get $address)))

  (func (export "wasi_thread_start") (param $id i32) (param $address i32)
    (drop (call $double (local.get $address))))

  ;; The same in a new thread. Returns its number.
  (func (export "double_in_thread") (param $address i32) (result i32)
    (call $spawn (local.get $address))))
