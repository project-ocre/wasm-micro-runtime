;; Copyright (c) contributors to Project Ocre,
;; which has been established as Project Ocre a Series of LF Projects, LLC
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

(module
  (import "wasi_snapshot_preview1" "path_symlink"
    (func $path_symlink (param i32 i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "path_link"
    (func $path_link (param i32 i32 i32 i32 i32 i32 i32) (result i32)))

  (memory (export "memory") 1)
  (data (i32.const 0) "/etc/passwd")
  (data (i32.const 16) "sub/new")
  (data (i32.const 32) "sub/file")

  ;; These return the error of WASI. The directory is the descriptor 3.

  ;; A link in a subdirectory to a file outside of the sandbox
  (func (export "symlink") (result i32)
    (call $path_symlink (i32.const 0) (i32.const 11) (i32.const 3)
      (i32.const 16) (i32.const 7)))

  ;; The same name exists in the current directory of the host
  (func (export "link") (result i32)
    (call $path_link (i32.const 3) (i32.const 0) (i32.const 32) (i32.const 8)
      (i32.const 3) (i32.const 16) (i32.const 7))))
