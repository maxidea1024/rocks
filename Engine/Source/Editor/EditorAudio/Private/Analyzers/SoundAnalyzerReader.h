#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EngineAudio/SignalBusListener.h>

namespace rocks::editor {

class SoundAnalyzers;

// 듣는 소리를 분석기에 넣는다(Docs/Design/AudioSystem 3.60c.6절). SoundGraph 창의 미리듣기와 Audio
// Inspector의 출력이 함께 쓴다. UI 스레드 전용이다.
//
// 사용 예:
//   auto made = audio.ListenOutput(48000);
//   if (made && reader.Start(Move(made.Value()), analyzers)) { ... }
//   if (!reader.HasFailed()) { (void)reader.Drain(analyzers); }      // 프레임마다
//   reader.Stop();
class SoundAnalyzerReader final {
public:
    static constexpr uint32 MaxChannels = 8;

    explicit SoundAnalyzerReader(Allocator& allocator) noexcept : samples_(allocator) {
    }

    // 듣기 시작하고 분석기를 그 채널로 다시 시작한다. 듣던 것은 놓는다. 오류: MaxChannels보다 많음
    // Unsupported, 할당 실패. 그때는 듣지 않는다.
    Result<void> Start(SignalBusListener&& listener, SoundAnalyzers& analyzers) noexcept;
    void Stop() noexcept;

    bool IsListening() const noexcept {
        return listener_.IsValid();
    }

    // 엔진이 들려주지 못했다. 까닭은 엔진이 기록한다.
    bool HasFailed() const noexcept {
        return listener_.HasFailed();
    }

    uint32 Channels() const noexcept {
        return listener_.Channels();
    }

    // 온 소리를 모두 넣는다. 중간에 끊겼으면 재던 Loudness를 처음부터 잰다(분석기가 조용하던 동안
    // 끊긴 것은 빼고). 소리가 왔으면 참이다.
    bool Drain(SoundAnalyzers& analyzers) noexcept;

private:
    SignalBusListener listener_;
    // 마지막으로 본 버린 블록 수다.
    uint64 dropped_ = 0;
    Array<float> samples_;
};

} // namespace rocks::editor
