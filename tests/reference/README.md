# Reference programs for the shader recompiler

Local tools, not part of a CMake target. They need `llvm-mc-20`, `llvm-objcopy-20`, Python 3 and a
Vulkan device (lavapipe works).

- `instructions.py` assembles one RDNA2 program for each instruction and modifier, with random and
  special inputs, and computes the expected registers in Python.
- `waves.py` writes random programs of nested EXEC regions, loops, scalar branches and lane masks,
  and runs them lane by lane in Python.
- `run.sh <shader_recompiler_compute_tests> instructions|waves [seed]` runs them through the
  recompiler (`--programs`) and prints what differs.

Known differences: `v_cvt_f32_f64` saturates an overflow to the largest float and flushes denormal
results, `v_pk_min_f16` and `v_pk_max_f16` return a quieted signaling NaN, `v_ldexp_f32` follows the
host's `Ldexp` for exponents out of its range (lavapipe gives a NaN for an infinity), and a device
without a fused multiply-add can overflow in the `fdiv32` sequence.
