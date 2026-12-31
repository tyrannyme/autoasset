#include "blake3/blake3.h"

// No state crosses the ABI. Input and output are owned by the caller.
void aa_hash(const uint8_t *data, size_t n, uint8_t *digest) {
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h, data, n);
    blake3_hasher_finalize(&h, digest, BLAKE3_OUT_LEN);
}
