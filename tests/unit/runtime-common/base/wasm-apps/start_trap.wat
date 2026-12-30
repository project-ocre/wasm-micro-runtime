;; Its start function always fails.
(module
  (func $start
    unreachable
  )

  (start $start)
)
