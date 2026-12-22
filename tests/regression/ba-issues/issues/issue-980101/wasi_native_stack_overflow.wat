(module
  (import "wasi_snapshot_preview1" "path_open"
    (func $path_open (param i32 i32 i32 i32 i32 i64 i64 i32 i32) (result i32)))
  (memory (export "memory") 1)
  (data (i32.const 100) "a/b/../nothing")
  ;; Recurses forever, and calls path_open() at each level. So, the native
  ;; stack ends while path_open() is running.
  (func $f (param i32) (result i32)
    (drop
      (call $path_open (i32.const 3) (i32.const 1) (i32.const 100) (i32.const 14)
        (i32.const 0) (i64.const 2) (i64.const 0) (i32.const 0) (i32.const 200)))
    (i32.rotl
      (i32.xor
        (call $f (i32.add (local.get 0) (i32.const 1)))
        (i32.load (i32.const 8)))
      (local.get 0)))
  (func (export "_start")
    (i32.store (i32.const 0) (call $f (i32.const 1)))))
