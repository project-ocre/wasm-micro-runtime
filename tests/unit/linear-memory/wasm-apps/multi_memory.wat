(module
  (memory 1 3)
  (memory $second 1 3)
  (func (export "grow") (param i32) (result i32)
    (memory.grow $second (local.get 0)))
  (func (export "store") (param i32 i32) (result i32)
    (i32.store $second (local.get 0) (local.get 1))
    (i32.load $second (local.get 0)))
)
