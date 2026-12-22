(module
  (import "wasi_snapshot_preview1" "sock_open"
    (func $sock_open (param i32 i32 i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "sock_listen"
    (func $sock_listen (param i32 i32) (result i32)))
  (import "wasi_snapshot_preview1" "proc_exit"
    (func $proc_exit (param i32)))
  (memory (export "memory") 1)
  (func (export "_start")
    ;; An IPv4 stream socket. Its descriptor is written at 8.
    (if (call $sock_open (i32.const -1) (i32.const 0) (i32.const 1) (i32.const 8))
      (then (call $proc_exit (i32.const 100))))

    ;; Without bind(), it would listen on all the addresses. No address is
    ;; allowed, so this has to return EACCES (2).
    (call $proc_exit
      (call $sock_listen (i32.load (i32.const 8)) (i32.const 1)))))
