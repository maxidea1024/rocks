#pragma once

#include "../Analyzers/SoundAnalyzerReader.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class AudioEngineSubsystem;

} // namespace rocks

namespace rocks::editor {

class SoundAnalyzers;

// 엔진이 장치로 내보내는 소리를 분석기로 잰다(Docs/Design/AudioSystem 3.61.5절 Output). 보일 때만
// 듣는다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)output.Prepare();
//   output.Update(shown ? audio : nullptr);      // 프레임마다
//   output.Stop();                               // 다른 엔진을 보기 전에
class AudioInspectorOutput final {
public:
    explicit AudioInspectorOutput(Allocator& allocator) noexcept;
    ~AudioInspectorOutput() noexcept;

    AudioInspectorOutput(const AudioInspectorOutput&) = delete;
    AudioInspectorOutput& operator=(const AudioInspectorOutput&) = delete;

    // 분석기를 만든다. 여러 번 불러도 된다. 오류: 할당 실패.
    Result<void> Prepare() noexcept;

    // Prepare 뒤에만 null이 아니다.
    const SharedPtr<SoundAnalyzers>& Analyzers() const noexcept {
        return analyzers_;
    }

    // audio의 출력을 듣고 온 소리를 넣는다. null이면 그만 듣는다. 듣지 못하면 로그를 남기고 Stop
    // 전까지 다시 시도하지 않는다.
    void Update(AudioEngineSubsystem* audio) noexcept;
    // 그만 듣고 분석기를 비운다. 잰 Loudness는 남는다.
    void Stop() noexcept;

    // 아직 내려오는 값이 있어 프레임이 더 필요한지다. 소리가 오지 않으면(멈춘 장치) 곧 거짓이다.
    bool NeedsFrames() const noexcept;

private:
    Allocator& allocator_;
    SharedPtr<SoundAnalyzers> analyzers_;
    SoundAnalyzerReader reader_;
    // 소리 없이 이어진 Update 수다.
    uint32 quietUpdates_ = 0;
    bool failed_ = false;
};

} // namespace rocks::editor
