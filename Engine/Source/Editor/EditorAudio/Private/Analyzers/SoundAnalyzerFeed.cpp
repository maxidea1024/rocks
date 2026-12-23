#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundAnalyzerFeed.h"

#include "../EditorAudioLog.h"
#include "../SoundPreviewPlayer.h"
#include "SoundAnalyzers.h"

#include <AudioAssets/AudioObjectKey.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAudio/AudioEngineSubsystem.h>

namespace rocks::editor {

namespace {

// 장치가 사라져 소리가 끊기면 이만큼의 Update 뒤에 그만둔다.
constexpr uint32 QuietUpdateLimit = 120;
// 분석 버스의 키가 다른 신호 버스와 겹치지 않게 에셋 id에 섞는다. 채널 수가 바뀌어도 앞 버스와
// 겹치지 않는다.
constexpr uint64 AnalyzerBusSalt = 0x414e414c595a4500ull;

SignalBusTarget AnalyzerBus(AssetId asset, uint32 channels) noexcept {
    Guid id = asset.value;
    id.low ^= AnalyzerBusSalt + channels;
    return SignalBusTarget{AudioObjectKey(AssetId{id}), channels};
}

} // namespace

SoundAnalyzerFeed::SoundAnalyzerFeed(Allocator& allocator) noexcept : reader_(allocator) {
}

SoundAnalyzerFeed::~SoundAnalyzerFeed() noexcept {
    Stop();
}

Result<void> SoundAnalyzerFeed::Start(SoundAnalyzerFeedArgs&& args) noexcept {
    if (args_.player != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.player == nullptr || !args.analyzers || args.asset.IsNull() ||
        args.capacityFrames == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void SoundAnalyzerFeed::Stop() noexcept {
    if (args_.player != nullptr) {
        Disconnect();
        audio_ = nullptr;
        engine_ = 0;
        args_ = {};
    }
}

void SoundAnalyzerFeed::Update(bool visible) noexcept {
    if (args_.player == nullptr) {
        return;
    }

    AudioEngineSubsystem* const audio = args_.player->Audio();
    const uint64 engine = audio != nullptr ? args_.player->EngineSerial() : 0;
    if (engine != engine_) {
        Disconnect();
        audio_ = audio;
        engine_ = engine;
    }

    if (!visible || audio == nullptr) {
        Disconnect();
        return;
    }

    const bool playing = args_.player->IsPlaying(args_.asset);
    if (playing && args_.player->Handle() != heard_) {
        // 링에 남은 것은 앞 재생의 소리다. 새로 재기 전에 넣는다.
        if (reader_.IsListening() && !reader_.HasFailed()) {
            (void)reader_.Drain(*args_.analyzers);
        }

        Connect();
    }

    if (!reader_.IsListening()) {
        return;
    }

    if (reader_.HasFailed()) {
        // 까닭은 엔진이 기록했다. 이 재생은 다시 시도하지 않는다.
        reader_.Stop();
        args_.analyzers->Clear();
        return;
    }

    const bool heard = reader_.Drain(*args_.analyzers);
    if (!playing) {
        args_.analyzers->FinishLoudness();
    }

    quietUpdates_ = playing || heard ? 0 : quietUpdates_ + 1;
    if (!playing && (args_.analyzers->IsSilent() || quietUpdates_ >= QuietUpdateLimit)) {
        Disconnect();
    }
}

void SoundAnalyzerFeed::Connect() noexcept {
    heard_ = args_.player->Handle();
    quietUpdates_ = 0;
    const SignalBusTarget bus = AnalyzerBus(args_.asset, args_.player->OutputChannels());
    Result<void> connected = Listen(bus);
    if (connected) {
        connected =
            audio_->SetSignalBusSend(heard_, audio::AudioSignalStage::PostEffect, bus, 1.0f);
    }

    if (!connected) {
        Log::Warning(LogEditorAudio, "The preview of {Sound} could not be analyzed ({Error})",
                     args_.asset, ErrorCodeName(connected.Error()));
        reader_.Stop();
        args_.analyzers->Clear();
    }
}

Result<void> SoundAnalyzerFeed::Listen(const SignalBusTarget& bus) noexcept {
    if (bus.channels > SoundAnalyzerReader::MaxChannels) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 다시 재생한 것은 듣던 버스로 이어 온다.
    if (reader_.IsListening() && reader_.Channels() == bus.channels) {
        args_.analyzers->BeginLoudness();
        return Result<void>::Success();
    }

    reader_.Stop();
    auto made = audio_->ListenSignalBus(bus, args_.capacityFrames);
    return made ? reader_.Start(Move(made.Value()), *args_.analyzers)
                : Result<void>::Failure(made.Error());
}

void SoundAnalyzerFeed::Disconnect() noexcept {
    if (heard_ == PlaybackHandle{}) {
        return;
    }

    // 엔진이 이미 바뀌었으면 audio_는 없는 엔진일 수 있다.
    if (reader_.IsListening() && args_.player->Audio() != nullptr &&
        args_.player->EngineSerial() == engine_ && args_.player->Handle() == heard_) {
        // 재생이 방금 끝났으면 풀 것이 없다.
        (void)audio_->SetSignalBusSend(heard_, audio::AudioSignalStage::PostEffect,
                                       AnalyzerBus(args_.asset, reader_.Channels()), 0.0f);
    }

    reader_.Stop();
    heard_ = PlaybackHandle{};
    quietUpdates_ = 0;
    args_.analyzers->Clear();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
