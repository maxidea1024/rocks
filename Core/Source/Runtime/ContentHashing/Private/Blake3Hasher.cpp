#include <ContentHashing/Blake3Hasher.h>

#include <Base/PlacementNew.h>

#include "Blake3Kernels.h"

#include <blake3.h>

namespace rocks {
namespace {

static_assert(sizeof(blake3_hasher) == Blake3Hasher::StateBytes,
              "Blake3Hasher::StateBytes must match sizeof(blake3_hasher)");
static_assert(alignof(blake3_hasher) <= 8, "Blake3Hasher state alignment must cover blake3_hasher");
static_assert(BLAKE3_OUT_LEN == ContentHash::Bytes, "BLAKE3 default output must be 32 bytes");

blake3_hasher* StateOf(uint8* state) noexcept {
    return reinterpret_cast<blake3_hasher*>(state);
}

} // namespace

Blake3Hasher::Blake3Hasher() noexcept {
    // 처음 쓰기 전에 커널 선택·자가 시험을 마친다(AArch64 NEON은 dispatch가 묻지 않으므로 여기서
    // 한다 — CH10).
    (void)content_hashing::detail::CheckedKernelFeatures();
    Reset();
}

void Blake3Hasher::Reset() noexcept {
    blake3_hasher_init(new (state_) blake3_hasher);
}

void Blake3Hasher::Update(Span<const uint8> data) noexcept {
    if (data.IsEmpty()) {
        return;
    }

    blake3_hasher_update(StateOf(state_), data.Data(), data.Size());
}

ContentHash Blake3Hasher::Finish() noexcept {
    ContentHash hash;
    blake3_hasher_finalize(StateOf(state_), hash.bytes, ContentHash::Bytes);
    Reset();
    return hash;
}

} // namespace rocks
