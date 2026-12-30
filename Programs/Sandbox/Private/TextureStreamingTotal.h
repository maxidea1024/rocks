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
    // 아래는 왕복 실행(`--texture-streaming-sweep`)에서 잰 값이다. 다른 실행에서는 0이다.
    // 잰 프레임 수와, 그 가운데 장치의 스트리밍 메모리가 상한을 넘은 수, 임시로 넘을 수 있는
    // 양까지 넘은 수다. 뒤의 것은 0이어야 한다.
    SweepFrames,
    SweepFramesOverCeiling,
    SweepFramesOverLimit,
    // 상한과, 장치의 스트리밍 메모리의 최댓값이다.
    SweepCeilingBytes,
    SweepPeakBytes,
    // 왕복하는 동안 끝난 올림과 내림의 수다.
    SweepGrown,
    SweepShrunk,
    // 새로 올린 바이트의 합과, 한 프레임에 올린 바이트의 평균, 상위 1%, 최댓값이다.
    SweepUploadedBytes,
    SweepAverageUploadBytes,
    SweepHighUploadBytes,
    SweepPeakUploadBytes,
    // 게임 lane에서 텍스처 캐시의 갱신이 한 프레임에 쓴 시간의 평균과 최댓값이다.
    SweepAverageUpdateNanoseconds,
    SweepPeakUpdateNanoseconds,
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
                                     "failed",
                                     "sweep_frames",
                                     "sweep_frames_over_ceiling",
                                     "sweep_frames_over_limit",
                                     "sweep_ceiling_bytes",
                                     "sweep_peak_bytes",
                                     "sweep_grown",
                                     "sweep_shrunk",
                                     "sweep_uploaded_bytes",
                                     "sweep_average_upload_bytes",
                                     "sweep_high_upload_bytes",
                                     "sweep_peak_upload_bytes",
                                     "sweep_average_update_nanoseconds",
                                     "sweep_peak_update_nanoseconds"};
    static_assert(sizeof(Names) / sizeof(Names[0]) == TextureStreamingTotalCount);
    return Names[static_cast<rocks::usize>(total)];
}

} // namespace sandbox
