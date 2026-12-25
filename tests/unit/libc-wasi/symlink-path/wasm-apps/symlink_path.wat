;; Copyright (c) contributors to Project Ocre,
;; which has been established as Project Ocre a Series of LF Projects, LLC
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

(module
  (import "wasi_snapshot_preview1" "path_filestat_get"
    (func $path_filestat_get (param i32 i32 i32 i32 i32) (result i32)))

  (memory (export "memory") 1)
  (data (i32.const 0) "link/../file")
  (data (i32.const 16) "link/inside")

  ;; These return the error of WASI. The directory is the descriptor 3, and
  ;; "link" is a symbolic link to another directory.

  (func (export "through_link") (result i32)
    (call $path_filestat_get (i32.const 3) (i32.const 1) (i32.const 16)
      (i32.const 11) (i32.const 128)))

  (func (export "through_link_and_back") (result i32)
    (call $path_filestat_get (i32.const 3) (i32.const 1) (i32.const 0)
      (i32.const 12) (i32.const 128))))
