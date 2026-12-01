#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringView.h>

// BLAKE3-256 계산기다(공식 C 구현 BLAKE3 1.8.9, 기본 해시 모드 — keyed·derive_key 없음,
// Docs/Design/ContentHash.ko.md CH1). 엔진 콘텐츠 해시는 ContentHasher를 쓴다. 이 타입은
// ContentHasher의 BLAKE3 구현과 공식 벡터 시험·처리량 측정이 쓴다.
//
// SIMD 커널(x86-64: SSE2·SSE4.1·AVX2·AVX-512, AArch64: NEON)은 처음 쓸 때 고른다. 엔진 CPU
// 판별(platform::QueryCpuFeatures)로 후보를 정하고, 커널마다 이식 판과 대조하는 자가 시험을 돌려
// 실패한 커널은 끄고 오류 로그 한 줄을 남긴다(CH10). 고른 커널은 ActiveKernelName()이 알려 준다.
//
// 사용 예:
//   Blake3Hasher hasher;
//   hasher.Update(header);
//   hasher.Update(payload);
//   const ContentHash hash = hasher.Finish();          // 이후 hasher는 처음 상태로 돌아간다
//   const ContentHash same = Blake3Hasher::Hash(bytes); // 한 번에 계산
namespace rocks {

class ROCKS_CONTENTHASHING_API Blake3Hasher {
public:
    Blake3Hasher() noexcept;

    Blake3Hasher(const Blake3Hasher&) noexcept = default;
    Blake3Hasher& operator=(const Blake3Hasher&) noexcept = default;

    void Reset() noexcept;

    // 입력을 더한다. 여러 번에 나눠 넣어도 한 번에 넣은 결과와 같다.
    void Update(Span<const uint8> data) noexcept;

    // 32 byte 해시를 돌려주고 처음 상태로 돌아간다.
    ContentHash Finish() noexcept;

    static ContentHash Hash(Span<const uint8> data) noexcept {
        Blake3Hasher hasher;
        hasher.Update(data);
        return hasher.Finish();
    }

    // 공식 C 구현 blake3_hasher의 크기다(Blake3Hasher.cpp가 static_assert로 맞춘다). upstream 판을
    // 올려 크기가 바뀌면 이 값을 고친다.
    static constexpr usize StateBytes = 1912;

private:
    alignas(8) uint8 state_[StateBytes];
};

namespace content_hashing {

// 지금 BLAKE3가 쓰는 가장 넓은 커널 이름이다: "AVX-512"·"AVX2"·"SSE4.1"·"SSE2"(x86-64),
// "NEON"(AArch64), "Portable". 처음 부르면 커널 선택·자가 시험을 한다. 진단·처리량 기록용이다.
ROCKS_CONTENTHASHING_API StringView ActiveKernelName() noexcept;

} // namespace content_hashing

} // namespace rocks
