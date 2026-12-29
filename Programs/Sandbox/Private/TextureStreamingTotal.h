#pragma once

#include <Base/Types.h>

namespace sandbox {

// 텍스처 스트리밍 보고의 합계 줄이다(Docs/Design/TextureStreaming 5.9.2절). 쓰는 쪽과 읽는 쪽이
// 같은 이름을 쓰게 한다. 보고에는 이 값이 모두 있어야 한다.
enum class TextureStreamingTotal : rocks::uint8 {
    // 가라앉았으면 1이다.
    Settled,
    NonStreamingBytes,
    FixedBytes,
    RequiredBytes,
    BudgetedBytes,
    ResidentBytes,
    EffectiveBudgetBytes,
    DroppedMips,
    KeptMips,
    // 끝난 올림과 내림의 수다.
    Grown,
    Shrunk,
    Failed,
    // 값의 수다. 줄로 쓰지 않는다.
    Count
};

inline constexpr rocks::usize TextureStreamingTotalCount =
    static_cast<rocks::usize>(TextureStreamingTotal::Count);

// 보고에 쓰는 이름이다. total은 Count가 아니어야 한다.
constexpr const char* TextureStreamingTotalName(TextureStreamingTotal total) noexcept {
    constexpr const char* Names[] = {"settled",
                                     "non_streaming_bytes",
                                     "fixed_bytes",
                                     "required_bytes",
                                     "budgeted_bytes",
                                     "resident_bytes",
                                     "effective_budget_bytes",
                                     "dropped_mips",
                                     "kept_mips",
                                     "grown",
                                     "shrunk",
                                     "failed"};
    static_assert(sizeof(Names) / sizeof(Names[0]) == TextureStreamingTotalCount);
    return Names[static_cast<rocks::usize>(total)];
}

} // namespace sandbox
