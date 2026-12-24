#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorAudio/SoundScopeTrigger.h>

namespace rocks::editor {

inline constexpr float MinScopeWindowMs = 1.0f;
inline constexpr float MaxScopeWindowMs = 100.0f;
inline constexpr float DefaultScopeWindowMs = 10.0f;

struct SoundOscilloscopeSettings {
    // 보이는 시간이다. SetSettings가 최소와 최대 사이로 맞춘다.
    float windowMs = DefaultScopeWindowMs;
    SoundScopeTrigger trigger = SoundScopeTrigger::Rising;
    // trigger의 기준값이다(-1에서 1).
    float threshold = 0.0f;

    friend bool operator==(const SoundOscilloscopeSettings&,
                           const SoundOscilloscopeSettings&) noexcept = default;
};

// 최근 소리의 파형을 잠깐 간직해 화면 한 창만큼 준다(Docs/Design/AudioSystem 3.60c.6절 — UE
// FWaveformAudioSamplesDataProvider). trigger가 있으면 창의 첫 표본을 기준값을 지난 곳에 맞춰
// 주기가 일정한 파형이 멈춰 보인다. 창 앞으로 창 하나와 50 ms 가운데 긴 쪽까지 찾고, 없으면 가장
// 최근 창이다. 한 스레드에서만 쓴다.
//
// 사용 예:
//   (void)scope.Reset(2, 48000);
//   scope.SetSettings({.windowMs = 20.0f});
//   scope.Process(channels, frames);
//   for (uint32 frame = 0; frame < scope.WindowFrames(); ++frame) { scope.Sample(0, frame); }
class SoundOscilloscope final {
public:
    explicit SoundOscilloscope(Allocator& allocator) noexcept;

    // 무음에서 다시 시작한다. 설정은 남는다. 오류: 할당 실패(이때 채널이 없다).
    Result<void> Reset(uint32 channels, uint32 sampleRate) noexcept;
    // 채널이 없는 상태로 돌아간다. 설정은 남는다.
    void Clear() noexcept;
    // 범위 밖의 값은 범위에 맞추고 유한하지 않은 값은 기본값으로 바꾼다. 달라졌는지를 준다.
    bool SetSettings(const SoundOscilloscopeSettings& settings) noexcept;
    // samples는 Reset에 준 채널 수만큼이다.
    void Process(const float* const* samples, uint32 frames) noexcept;

    // SetSettings가 맞춘 값이다.
    const SoundOscilloscopeSettings& Settings() const noexcept {
        return settings_;
    }

    uint32 Channels() const noexcept {
        return channels_;
    }

    // 채널이 없으면 0이다.
    uint32 WindowFrames() const noexcept {
        return windowFrames_;
    }

    // 창의 frame번째 표본이다. 범위 밖을 읽지 않는다.
    float Sample(uint32 channel, uint32 frame) const noexcept;

    // 지금 창의 시작이 trigger에 맞았는지다.
    bool IsTriggered() const noexcept {
        return triggered_;
    }

private:
    // 가장 오래된 표본부터 센 번호의 표본이다.
    float History(uint32 channel, uint32 index) const noexcept;
    // 창이 다 찬 가장 최근의 trigger 자리다.
    Optional<uint32> FindTrigger() const noexcept;
    void PlaceWindow() noexcept;

    SoundOscilloscopeSettings settings_{};
    uint32 channels_ = 0;
    uint32 sampleRate_ = 0;
    // 채널마다의 링 길이다. 가장 긴 창의 두 배라 어느 창이든 그 앞을 찾을 수 있다.
    uint32 capacity_ = 0;
    uint32 windowFrames_ = 0;
    // 링에서 가장 오래된 표본의 자리와, 창이 시작하는 번호다.
    uint32 oldest_ = 0;
    uint32 start_ = 0;
    bool triggered_ = false;
    Array<float> history_;
};

} // namespace rocks::editor
