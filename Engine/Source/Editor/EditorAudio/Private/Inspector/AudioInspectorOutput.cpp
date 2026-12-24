#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorOutput.h"

#include "../Analyzers/SoundAnalyzers.h"
#include "../EditorAudioLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>

namespace rocks::editor {

namespace {

// 받아 두는 소리의 길이다. 셸이 잠깐 멈춰도 끊기지 않게 48 kHz에서 1초를 둔다.
constexpr uint32 OutputCapacityFrames = 48000;
// 이만큼 프레임을 돌아도 소리가 오지 않으면 장치가 멈춘 것이다. 값이 내려오기를 기다리지 않는다.
constexpr uint32 MaxQuietUpdates = 120;

} // namespace

AudioInspectorOutput::AudioInspectorOutput(Allocator& allocator) noexcept
    : allocator_(allocator), reader_(allocator) {
}

AudioInspectorOutput::~AudioInspectorOutput() noexcept = default;

Result<void> AudioInspectorOutput::Prepare() noexcept {
    if (analyzers_) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<SoundAnalyzers>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    analyzers_ = Move(made.Value());
    return Result<void>::Success();
}

void AudioInspectorOutput::Update(AudioEngineSubsystem* audio) noexcept {
    if (audio == nullptr || !analyzers_) {
        Stop();
        return;
    }

    if (failed_) {
        return;
    }

    if (!reader_.IsListening()) {
        auto made = audio->ListenOutput(OutputCapacityFrames);
        const Result<void> started = made ? reader_.Start(Move(made.Value()), *analyzers_)
                                          : Result<void>::Failure(made.Error());
        if (!started) {
            Log::Warning(LogEditorAudio, "The Audio Inspector could not hear the output ({Error})",
                         ErrorCodeName(started.Error()));
            failed_ = true;
            return;
        }
    }

    if (reader_.HasFailed()) {
        // 까닭은 엔진이 기록했다.
        Stop();
        failed_ = true;
        return;
    }

    quietUpdates_ = reader_.Drain(*analyzers_) ? 0 : quietUpdates_ + 1;
}

void AudioInspectorOutput::Stop() noexcept {
    failed_ = false;
    quietUpdates_ = 0;
    if (reader_.IsListening()) {
        reader_.Stop();
        analyzers_->FinishLoudness();
        analyzers_->Clear();
    }
}

bool AudioInspectorOutput::NeedsFrames() const noexcept {
    return reader_.IsListening() && quietUpdates_ < MaxQuietUpdates && !analyzers_->IsSilent();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
