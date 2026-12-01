#include "Blake3Kernels.h"

#include <Base/Compiler.h>
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

// 공식 C 구현의 커널 함수다(blake3_impl.h — 그 헤더는 C 전용 inline 함수가 있어 여기서 선언만
// 한다).
extern "C" {

void blake3_hash_many_portable(const uint8_t* const* inputs, size_t num_inputs, size_t blocks,
                               const uint32_t key[8], uint64_t counter, bool increment_counter,
                               uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t* out);
void blake3_compress_in_place_portable(uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                                       uint64_t counter, uint8_t flags);
void blake3_compress_xof_portable(const uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                                  uint64_t counter, uint8_t flags, uint8_t out[64]);

#if ROCKS_ARCH_X64
void blake3_hash_many_sse2(const uint8_t* const* inputs, size_t num_inputs, size_t blocks,
                           const uint32_t key[8], uint64_t counter, bool increment_counter,
                           uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t* out);
void blake3_compress_in_place_sse2(uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                                   uint64_t counter, uint8_t flags);
void blake3_compress_xof_sse2(const uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                              uint64_t counter, uint8_t flags, uint8_t out[64]);
void blake3_hash_many_sse41(const uint8_t* const* inputs, size_t num_inputs, size_t blocks,
                            const uint32_t key[8], uint64_t counter, bool increment_counter,
                            uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t* out);
void blake3_compress_in_place_sse41(uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                                    uint64_t counter, uint8_t flags);
void blake3_compress_xof_sse41(const uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                               uint64_t counter, uint8_t flags, uint8_t out[64]);
void blake3_hash_many_avx2(const uint8_t* const* inputs, size_t num_inputs, size_t blocks,
                           const uint32_t key[8], uint64_t counter, bool increment_counter,
                           uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t* out);
void blake3_hash_many_avx512(const uint8_t* const* inputs, size_t num_inputs, size_t blocks,
                             const uint32_t key[8], uint64_t counter, bool increment_counter,
                             uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t* out);
void blake3_compress_in_place_avx512(uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                                     uint64_t counter, uint8_t flags);
void blake3_compress_xof_avx512(const uint32_t cv[8], const uint8_t block[64], uint8_t block_len,
                                uint64_t counter, uint8_t flags, uint8_t out[64]);
#endif

#if ROCKS_ARCH_ARM64
void blake3_hash_many_neon(const uint8_t* const* inputs, size_t num_inputs, size_t blocks,
                           const uint32_t key[8], uint64_t counter, bool increment_counter,
                           uint8_t flags, uint8_t flags_start, uint8_t flags_end, uint8_t* out);
#endif

// blake3_dispatch.c(Rocks.patch)가 x86-64에서 커널을 고를 때 부른다(CH10).
int rocks_blake3_cpu_features(void);

} // extern "C"

namespace rocks::content_hashing::detail {
namespace {

constexpr LogCategory LogContentHashing{"ContentHashing"};

// BLAKE3 IV(SHA-256 IV와 같다)와 compress flag 값이다(blake3_impl.h).
constexpr uint32 Blake3Iv[8] = {0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
                                0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u};
constexpr uint8 Blake3ChunkStart = 1u << 0;
constexpr uint8 Blake3ChunkEnd = 1u << 1;
constexpr uint8 Blake3Root = 1u << 3;
constexpr uint8 Blake3KeyedHash = 1u << 4;
constexpr usize Blake3BlockBytes = 64;
constexpr usize Blake3OutBytes = 32;

// 자가 시험 입력: 16 + 8 + 4 + 1개다. AVX-512 hash_many는 16·8·4개 묶음과 hash_one을 차례로 쓰고,
// AVX2(8개 + SSE4.1 나머지)·SSE(4개 + hash_one)도 모든 묶음 경로를 지난다.
constexpr usize SelfTestInputs = 29;
constexpr usize SelfTestBlocks = 4;
constexpr usize SelfTestInputBytes = SelfTestBlocks * Blake3BlockBytes;
// 32 bit 카운터 올림을 지나는 시작 카운터다(입력마다 1씩 늘어 2^32를 넘는다).
constexpr uint64 SelfTestCarryCounter = 0xFFFFFFFEull;
constexpr uint64 SelfTestCompressCounter = 0x100000003ull;
constexpr uint8 SelfTestPartialBlock = 33;

uint32 kernelMaskForTesting = Blake3AllFeatures;

#if ROCKS_ARCH_X64
constexpr Blake3Kernel NativeKernelTable[] = {
    {"SSE2", Blake3Sse2, &blake3_hash_many_sse2, &blake3_compress_in_place_sse2,
     &blake3_compress_xof_sse2},
    {"SSE4.1", Blake3Sse41, &blake3_hash_many_sse41, &blake3_compress_in_place_sse41,
     &blake3_compress_xof_sse41},
    {"AVX2", Blake3Avx2, &blake3_hash_many_avx2, nullptr, nullptr},
    {"AVX-512", Blake3Avx512F | Blake3Avx512Vl, &blake3_hash_many_avx512,
     &blake3_compress_in_place_avx512, &blake3_compress_xof_avx512},
};
#else
constexpr Blake3Kernel NativeKernelTable[] = {
    {"NEON", 0, &blake3_hash_many_neon, nullptr, nullptr},
};
#endif

constexpr Blake3Kernel PortableKernelValue = {"Portable", 0, &blake3_hash_many_portable,
                                              &blake3_compress_in_place_portable,
                                              &blake3_compress_xof_portable};

void FillPattern(uint8* bytes, usize count, uint32 seed) noexcept {
    for (usize i = 0; i < count; ++i) {
        bytes[i] = static_cast<uint8>((i * 131u + seed * 17u + (i >> 8)) & 0xFFu);
    }
}

// hash_many를 kernel과 이식 판으로 돌려 출력이 같은지 본다.
bool SameHashMany(const Blake3Kernel& kernel, const uint8* input, usize inputCount, usize blocks,
                  uint64 counter, bool incrementCounter, uint8 flags) noexcept {
    const uint8* inputs[SelfTestInputs];
    for (usize i = 0; i < inputCount; ++i) {
        inputs[i] = input + i * blocks * Blake3BlockBytes;
    }

    uint8 expected[SelfTestInputs * Blake3OutBytes] = {};
    uint8 actual[SelfTestInputs * Blake3OutBytes] = {};
    PortableKernelValue.hashMany(inputs, inputCount, blocks, Blake3Iv, counter, incrementCounter,
                                 flags, Blake3ChunkStart, Blake3ChunkEnd, expected);
    kernel.hashMany(inputs, inputCount, blocks, Blake3Iv, counter, incrementCounter, flags,
                    Blake3ChunkStart, Blake3ChunkEnd, actual);
    return platform::MemoryEquals(expected, actual, inputCount * Blake3OutBytes);
}

bool SameCompress(const Blake3Kernel& kernel, const uint8* block, uint8 blockLength) noexcept {
    const uint8 flags = Blake3ChunkStart | Blake3ChunkEnd | Blake3Root;
    uint32 expectedCv[8];
    uint32 actualCv[8];
    platform::MemoryCopy(expectedCv, Blake3Iv, sizeof(expectedCv));
    platform::MemoryCopy(actualCv, Blake3Iv, sizeof(actualCv));
    PortableKernelValue.compressInPlace(expectedCv, block, blockLength, SelfTestCompressCounter,
                                        flags);
    kernel.compressInPlace(actualCv, block, blockLength, SelfTestCompressCounter, flags);
    if (!platform::MemoryEquals(expectedCv, actualCv, sizeof(expectedCv))) {
        return false;
    }

    uint8 expectedOut[Blake3BlockBytes] = {};
    uint8 actualOut[Blake3BlockBytes] = {};
    PortableKernelValue.compressXof(Blake3Iv, block, blockLength, SelfTestCompressCounter, flags,
                                    expectedOut);
    kernel.compressXof(Blake3Iv, block, blockLength, SelfTestCompressCounter, flags, actualOut);
    return platform::MemoryEquals(expectedOut, actualOut, sizeof(expectedOut));
}

} // namespace

const Blake3Kernel& PortableKernel() noexcept {
    return PortableKernelValue;
}

Span<const Blake3Kernel> NativeKernels() noexcept {
    return Span<const Blake3Kernel>(NativeKernelTable);
}

uint32 SelectKernelFeatures(const platform::CpuFeatures& cpu) noexcept {
    uint32 features = 0;
#if ROCKS_ARCH_X64
    // SSE2는 x86-64 기본 명령이라 CpuFeatures에 칸이 없다.
    features |= Blake3Sse2;
    features |= cpu.ssse3 ? Blake3Ssse3 : 0u;
    features |= cpu.sse41 ? Blake3Sse41 : 0u;
    features |= cpu.avx ? Blake3Avx : 0u;
    features |= cpu.avx2 ? Blake3Avx2 : 0u;
    features |= cpu.avx512f ? Blake3Avx512F : 0u;
    features |= cpu.avx512vl ? Blake3Avx512Vl : 0u;
#else
    (void)cpu;
#endif
    return features;
}

bool PassesSelfTest(const Blake3Kernel& kernel) noexcept {
    uint8 input[SelfTestInputs * SelfTestInputBytes];
    FillPattern(input, sizeof(input), 1u);
    if (!SameHashMany(kernel, input, SelfTestInputs, SelfTestBlocks, SelfTestCarryCounter, true,
                      0)) {
        return false;
    }

    // 카운터를 늘리지 않는 부모 노드 모양(입력 셋, 블록 하나, keyed flag)도 본다.
    if (!SameHashMany(kernel, input, 3, 1, SelfTestCarryCounter, false, Blake3KeyedHash)) {
        return false;
    }

    if (kernel.compressInPlace == nullptr) {
        return true;
    }

    uint8 block[Blake3BlockBytes];
    FillPattern(block, sizeof(block), 2u);
    return SameCompress(kernel, block, static_cast<uint8>(Blake3BlockBytes)) &&
           SameCompress(kernel, block, SelfTestPartialBlock);
}

uint32 CheckKernels(uint32 candidate, Span<const Blake3Kernel> kernels) noexcept {
    uint32 features = candidate;
    for (const Blake3Kernel& kernel : kernels) {
        if ((kernel.features & features) != kernel.features) {
            continue;
        }

        if (PassesSelfTest(kernel)) {
            continue;
        }

        if (kernel.features == 0) {
            Log::Fatal(LogContentHashing,
                       "BLAKE3 {Kernel} kernel failed its self-test and cannot be disabled",
                       kernel.name);
        }

        Log::Error(LogContentHashing, "BLAKE3 {Kernel} kernel failed its self-test; disabled",
                   kernel.name);
        features &= ~kernel.features;
    }

    return features;
}

uint32 CheckedKernelFeatures() noexcept {
    static const uint32 features =
        CheckKernels(SelectKernelFeatures(platform::QueryCpuFeatures()), NativeKernels());
    return features;
}

StringView KernelName(uint32 features) noexcept {
#if ROCKS_ARCH_X64
    if ((features & (Blake3Avx512F | Blake3Avx512Vl)) == (Blake3Avx512F | Blake3Avx512Vl)) {
        return "AVX-512";
    }

    if ((features & Blake3Avx2) != 0) {
        return "AVX2";
    }

    if ((features & Blake3Sse41) != 0) {
        return "SSE4.1";
    }

    if ((features & Blake3Sse2) != 0) {
        return "SSE2";
    }

    return "Portable";
#else
    (void)features;
    return "NEON";
#endif
}

void SetKernelMaskForTesting(uint32 mask) noexcept {
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&kernelMaskForTesting, mask);
}

uint32 DispatchedKernelFeatures() noexcept {
    return CheckedKernelFeatures() &
           platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&kernelMaskForTesting);
}

} // namespace rocks::content_hashing::detail

namespace rocks::content_hashing {

StringView ActiveKernelName() noexcept {
    return detail::KernelName(detail::DispatchedKernelFeatures());
}

} // namespace rocks::content_hashing

extern "C" int rocks_blake3_cpu_features(void) {
    return static_cast<int>(rocks::content_hashing::detail::DispatchedKernelFeatures());
}
