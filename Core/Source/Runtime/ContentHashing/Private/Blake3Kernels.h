#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Platform/Cpu.h>

#include <stddef.h>
#include <stdint.h>

// BLAKE3 커널 선택과 자가 시험이다(Docs/Design/ContentHash.ko.md CH10).
// blake3_dispatch.c(Rocks.patch) 는 x86-64에서 rocks_blake3_cpu_features()가 돌려주는 기능 bit로
// 커널을 고른다. 이 파일의 함수가 그 bit를 만든다: 엔진 CPU 판별 → BLAKE3 기능 bit → 커널마다 이식
// 판과 대조하는 자가 시험 → 실패한 커널 bit를 끄고 오류 로그. AArch64의 NEON은 컴파일 때
// 정해지므로(blake3_impl.h BLAKE3_USE_NEON) 자가 시험에 실패하면 끌 수 없어 Fatal이다.
namespace rocks::content_hashing::detail {

// blake3_dispatch.c enum cpu_feature의 bit다.
inline constexpr uint32 Blake3Sse2 = 1u << 0;
inline constexpr uint32 Blake3Ssse3 = 1u << 1;
inline constexpr uint32 Blake3Sse41 = 1u << 2;
inline constexpr uint32 Blake3Avx = 1u << 3;
inline constexpr uint32 Blake3Avx2 = 1u << 4;
inline constexpr uint32 Blake3Avx512F = 1u << 5;
inline constexpr uint32 Blake3Avx512Vl = 1u << 6;
inline constexpr uint32 Blake3AllFeatures = (1u << 7) - 1u;

// 공식 C 구현의 커널 함수 모양이다(blake3_impl.h). C 고정폭 타입을 그대로 쓴다(uint64_t는
// 플랫폼마다 unsigned long·unsigned long long이 달라 Rocks uint64로 바꾸면 함수 포인터 타입이
// 어긋난다).
using Blake3HashManyFunction = void (*)(const uint8_t* const* inputs, size_t inputCount,
                                        size_t blocks, const uint32_t key[8], uint64_t counter,
                                        bool incrementCounter, uint8_t flags, uint8_t flagsStart,
                                        uint8_t flagsEnd, uint8_t* out);
using Blake3CompressInPlaceFunction = void (*)(uint32_t cv[8], const uint8_t block[64],
                                               uint8_t blockLength, uint64_t counter,
                                               uint8_t flags);
using Blake3CompressXofFunction = void (*)(const uint32_t cv[8], const uint8_t block[64],
                                           uint8_t blockLength, uint64_t counter, uint8_t flags,
                                           uint8_t out[64]);

// 커널 하나다. xof_many(AVX-512)는 넣지 않는다: Rocks는 32 byte 출력만 쓰므로
// blake3_hasher_finalize가 64 byte 블록 수 0으로 불러 바로 돌아간다(blake3.c 108행 — 도달하지
// 않는다). features는 dispatch가 이 커널을 고르는 bit 전부다(0이면 컴파일 때 정해진 커널 — NEON).
// compress 함수가 없는 커널(AVX2·NEON)은 nullptr이다(dispatch가 그 커널의 compress를 쓰지 않는다).
struct Blake3Kernel {
    StringView name;
    uint32 features = 0;
    Blake3HashManyFunction hashMany = nullptr;
    Blake3CompressInPlaceFunction compressInPlace = nullptr;
    Blake3CompressXofFunction compressXof = nullptr;
};

// 이식 판 커널이다(자가 시험의 기준).
ROCKS_CONTENTHASHING_API const Blake3Kernel& PortableKernel() noexcept;

// 이 아키텍처의 SIMD 커널 목록이다(x86-64: SSE2·SSE4.1·AVX2·AVX-512, AArch64: NEON).
ROCKS_CONTENTHASHING_API Span<const Blake3Kernel> NativeKernels() noexcept;

// CPU 기능을 BLAKE3 기능 bit로 옮긴다(AArch64는 0).
ROCKS_CONTENTHASHING_API uint32 SelectKernelFeatures(const platform::CpuFeatures& cpu) noexcept;

// kernel이 이식 판과 같은 결과를 내는지 본다(hash_many 두 설정 — 16개 넘는 입력·32 bit 카운터
// 올림 포함 — 와 compress 둘).
ROCKS_CONTENTHASHING_API bool PassesSelfTest(const Blake3Kernel& kernel) noexcept;

// candidate bit로 고를 수 있는 커널마다 자가 시험을 하고, 실패한 커널의 bit를 끈 값을 돌려준다.
// 실패마다 오류 로그 한 줄을 남긴다. features가 0인 커널(끌 수 없음)이 실패하면 Fatal이다.
ROCKS_CONTENTHASHING_API uint32 CheckKernels(uint32 candidate,
                                             Span<const Blake3Kernel> kernels) noexcept;

// 감지·자가 시험을 마친 기능 bit다(처음 부를 때 한 번 계산한다). 시험 mask는 적용하지 않는다.
ROCKS_CONTENTHASHING_API uint32 CheckedKernelFeatures() noexcept;

// dispatch에 주는 기능 bit다: CheckedKernelFeatures() & 시험 mask.
ROCKS_CONTENTHASHING_API uint32 DispatchedKernelFeatures() noexcept;

// 기능 bit로 dispatch가 hash_many에 쓰는 커널 이름이다.
ROCKS_CONTENTHASHING_API StringView KernelName(uint32 features) noexcept;

// 시험 hook: dispatch에 주는 bit를 CheckedKernelFeatures() & mask로 줄인다(Blake3AllFeatures =
// 제한 없음). 커널마다 공식 벡터를 돌리는 시험만 쓴다. 해시 계산과 동시에 바꾸지 않는다.
ROCKS_CONTENTHASHING_API void SetKernelMaskForTesting(uint32 mask) noexcept;

} // namespace rocks::content_hashing::detail
