#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/SignalBusListener.h>
#include <Object/AssetId.h>

namespace rocks {

class AudioEngineSubsystem;
struct SignalBusTarget;

} // namespace rocks

namespace rocks::editor {

class SoundAnalyzers;
class SoundPreviewPlayer;

// 창의 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct SoundAnalyzerFeedArgs {
    SoundPreviewPlayer* player = nullptr;
    SharedPtr<SoundAnalyzers> analyzers;
    AssetId asset{};
    // 버스에서 받아 두는 소리의 길이다. 셸이 잠깐 멈춰도 끊기지 않게 48 kHz에서 1초를 둔다.
    uint32 capacityFrames = 48000;
};

// 미리듣기 재생의 소리를 분석기에 넣는다(Docs/Design/AudioSystem 3.60c.6절). 재생을 신호 버스
// 하나에도 보내고 그 버스를 듣는다. 탭이 보일 때만 듣고, 재생이 끝나면 값이 바닥까지 내려온 뒤
// 그만둔다.
//
// 사용 예(창):
//   (void)feed.Start({.player = player, .analyzers = analyzers, .asset = asset});
//   feed.Update(visible);      // 프레임마다
//   feed.Stop();
//
// UI 스레드 전용이다.
class SoundAnalyzerFeed final {
public:
    explicit SoundAnalyzerFeed(Allocator& allocator) noexcept;
    ~SoundAnalyzerFeed() noexcept;

    SoundAnalyzerFeed(const SoundAnalyzerFeed&) = delete;
    SoundAnalyzerFeed& operator=(const SoundAnalyzerFeed&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(SoundAnalyzerFeedArgs&& args) noexcept;
    void Stop() noexcept;

    // 온 소리를 모두 넣는다.
    void Update(bool visible) noexcept;

    // 다음 프레임에 넣을 소리가 있을 수 있는지다.
    bool IsListening() const noexcept {
        return listener_.IsValid();
    }

private:
    // 지금 재생을 듣기 시작한다. 실패하면 이 재생은 분석하지 않는다(로그 한 번).
    void Connect() noexcept;
    Result<void> Listen(const SignalBusTarget& bus) noexcept;
    // 듣기를 그만두고 분석기를 비운다.
    void Disconnect() noexcept;
    bool Drain() noexcept;

    SoundAnalyzerFeedArgs args_{};
    // listener_와 heard_를 준 엔진과 그 번호다. 다른 엔진으로 바뀌면 듣던 것을 놓는다.
    AudioEngineSubsystem* audio_ = nullptr;
    uint64 engine_ = 0;
    SignalBusListener listener_;
    // 듣거나 듣지 못한 재생이다.
    PlaybackHandle heard_;
    // 재생이 끝난 뒤 소리가 오지 않은 Update 수다.
    uint32 quietUpdates_ = 0;
    // 마지막으로 본 버린 블록 수다.
    uint64 dropped_ = 0;
    Array<float> samples_;
};

} // namespace rocks::editor
