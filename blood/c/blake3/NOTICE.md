The C implementation comes from the published blake3 1.8.9 crate.
Its SHA-256 is `68fe79e887dd9b3d00ffb29973ff39df3d99b81e6fefbde49636989bd56264d6`.
See [the Apache 2.0 license](LICENSE_A2). The four x86 SIMD files have
target attributes and architecture guards added around the upstream code.
The upstream dispatcher chooses the instruction set at runtime.
