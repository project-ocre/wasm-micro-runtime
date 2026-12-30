;; Counts how often its start functions run: the start section and
;; __post_instantiate.
(module
  (global $count (export "count") (mut i32) (i32.const 0))

  (func $start
    global.get $count
    i32.const 1
    i32.add
    global.set $count
  )

  (func (export "__post_instantiate")
    global.get $count
    i32.const 10
    i32.add
    global.set $count
  )

  (func (export "get_count") (result i32)
    global.get $count
  )

  (start $start)
)
