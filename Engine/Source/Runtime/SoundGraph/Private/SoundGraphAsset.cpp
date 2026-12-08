#include <AudioAssets/Modulation/ControlModulator.generated.h>
#include <AudioAssets/Modulation/ControlParameter.generated.h>
#include <AudioAssets/SignalBus/SignalBus.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphProgramFormat.h>

// SoundGraph 에셋이다(Docs/Design/AudioSystem 3.57.7·3.57.18절).
namespace rocks {

namespace {

inline constexpr LogCategory LogSoundGraphAssets{"SoundGraphAssets"};

static_assert(soundgraph::MaxSoundGraphModulators == MaxGeneratorModulators);
static_assert(soundgraph::MaxSoundGraphModulationParameters == MaxGeneratorModulationParameters);
static_assert(soundgraph::MaxSoundGraphSignalBuses == MaxGeneratorSignalBuses);
static_assert(soundgraph::MaxSoundGraphWaveTableBanks == MaxGeneratorWaveTableBanks);

} // namespace

Result<void> SoundGraph::SetProgramBytes(Span<const uint8> bytes) noexcept {
    Array<uint8> copy(*allocator_);
    if (auto appended = copy.TryAppend(bytes); !appended) {
        return appended;
    }

    programBytes_ = Move(copy);
    loadedBulk_ = BulkDataRef{};
    ++programRevision_;
    return Result<void>::Success();
}

Result<void> SoundGraph::LoadProgram(Allocator& allocator, SoundBulkReader reader,
                                     void* context) noexcept {
    if (program.IsEmpty() || reader == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!programBytes_.IsEmpty() && loadedBulk_.SameContent(program)) {
        return Result<void>::Success();
    }

    auto read = reader(context, program);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    Array<uint8> copy(allocator);
    if (auto appended = copy.TryAppend(read.Value()); !appended) {
        return appended;
    }

    programBytes_ = Move(copy);
    loadedBulk_ = program;
    ++programRevision_;
    return Result<void>::Success();
}

Result<void> SoundGraph::FillPlayable(SoundPlayable& playable) const noexcept {
    if (programBytes_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // loop 그래프(oneShot 거짓)는 Stop까지 돌고 가상화 대상이다(UE IsLooping — 3.57.8절). 가상이
    // 되면 인스턴스를 놓고 실현 때 OnPlay부터 다시 돈다(Restart, 값 파라미터는 엔진 캐시로 다시
    // 적용).
    playable.looping = !oneShot;
    playable.revision = programRevision_;
    return Result<void>::Success();
}

Result<void> SoundGraph::FillPlayableReferences(SoundPlayable& playable, Allocator& allocator,
                                                ObjectRegistry& registry,
                                                const ObjectAccessContext& access) const noexcept {
    // clip 원본: 상주 PCM 또는 상주 압축(3.57.34절). sidecar 스트리밍은 받지 않는다.
    Array<const SoundClip*> sources(allocator);
    if (!sources.TryReserve(clips.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < clips.Size(); ++index) {
        auto resolved = registry.Resolve<SoundClip>(access, clips[index]);
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const SoundClip* clip = resolved.Value().Get().Value();
        if (!clip->Pcm() && clip->Stream() && !clip->Stream()->HasAllPayload()) {
            Log::Warning(LogSoundGraphAssets,
                         "Sound graph clip {Index} streams from a sidecar; sound graphs play only "
                         "resident clips",
                         index);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (!clip->Pcm() && !clip->Stream()) {
            // 로드 전이면 준비되지 않은 것이다.
            Log::Warning(
                LogSoundGraphAssets,
                "Sound graph clip {Index} has no resident data yet; the graph is not ready", index);
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        (void)sources.TryPushBack(clip);
    }

    bool same =
        factory_ && factoryRevision_ == programRevision_ && clipSnapshots_.Size() == sources.Size();
    for (usize index = 0; same && index < sources.Size(); ++index) {
        same = clipSnapshots_[index].pcm.Get() == sources[index]->Pcm().Get() &&
               clipSnapshots_[index].stream.Get() == sources[index]->Stream().Get();
    }

    if (!same) {
        // clip 표는 원본과 cue 정보다(3.57.33절).
        Array<soundgraph::SoundGraphClip> table(*allocator_);
        if (!table.TryReserve(sources.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const SoundClip* clip : sources) {
            auto info = soundgraph::MakeSoundGraphClipInfo(
                *allocator_, Span<const SoundCuePoint>(clip->cues.View()));
            if (!info) {
                return Result<void>::Failure(info.Error());
            }

            soundgraph::SoundGraphClip entry;
            entry.pcm = clip->Pcm();
            entry.info = Move(info.Value());
            entry.stream = clip->Pcm() ? SharedPtr<const SoundStreamData>() : clip->Stream();
            (void)table.TryPushBack(Move(entry));
        }

        auto read = soundgraph::ReadSoundGraphProgram(
            programBytes_.View(), Span<const soundgraph::SoundGraphClip>(table.View()),
            *allocator_);
        if (!read) {
            Log::Warning(LogSoundGraphAssets, "Sound graph program cannot be read ({Error})",
                         ErrorCodeName(read.Error()));
            return Result<void>::Failure(read.Error());
        }

        auto made = SharedPtr<soundgraph::SoundGraphGeneratorFactory>::TryMake(
            *allocator_, *allocator_, Move(read.Value()), audio::DefaultMixSampleRate);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        factory_ = Move(made.Value());
        factoryRevision_ = programRevision_;
        clipSnapshots_ = Move(table);
    }

    // 모듈레이터·매개변수 표(3.57.44절 f7c)는 재생마다 새 스냅숏이다.
    if (auto filled = FillModulation(playable, allocator, registry, access); !filled) {
        return filled;
    }

    // 신호 버스 표(3.57.44절 f7d)다.
    if (auto filled = FillSignalBuses(playable, allocator, registry, access); !filled) {
        return filled;
    }

    // WaveTable bank 표(3.57.47절 f10d3)다.
    if (auto filled = FillWaveTableBanks(playable, allocator, registry, access); !filled) {
        return filled;
    }

    SharedPtr<soundgraph::SoundGraphGeneratorFactory> shared = factory_;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(shared));
    return Result<void>::Success();
}

Result<void> SoundGraph::FillWaveTableBanks(SoundPlayable& playable, Allocator& allocator,
                                            ObjectRegistry& registry,
                                            const ObjectAccessContext& access) const noexcept {
    const soundgraph::SoundGraphProgram& program = *factory_->Program();
    if (waveTableBanks.Size() != program.WaveTableBankSlots()) {
        Log::Warning(LogSoundGraphAssets,
                     "Sound graph wave table bank table ({Banks}) differs from its program "
                     "({ProgramBanks}); recompile the graph",
                     waveTableBanks.Size(), program.WaveTableBankSlots());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (waveTableBanks.IsEmpty()) {
        playable.generatorWaveTableBanks = SharedPtr<const SoundGeneratorWaveTableBanks>{};
        return Result<void>::Success();
    }

    auto made = SharedPtr<SoundGeneratorWaveTableBanks>::TryMake(allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    for (usize index = 0; index < waveTableBanks.Size(); ++index) {
        auto resolved = registry.Resolve<WaveTableBank>(access, waveTableBanks[index]);
        if (!resolved || !resolved.Value().Get()) {
            Log::Warning(LogSoundGraphAssets, "Sound graph wave table bank {Index} cannot be found",
                         index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto bank = resolved.Value().Get().Value()->MakeRef();
        if (!bank) {
            Log::Warning(LogSoundGraphAssets,
                         "Sound graph wave table bank {Index} has no tables yet ({Error})", index,
                         ErrorCodeName(bank.Error()));
            return Result<void>::Failure(bank.Error());
        }

        made.Value()->banks[made.Value()->count++] = Move(bank.Value());
    }

    playable.generatorWaveTableBanks =
        SharedPtr<const SoundGeneratorWaveTableBanks>(Move(made.Value()));
    return Result<void>::Success();
}

Result<void> SoundGraph::FillSignalBuses(SoundPlayable& playable, Allocator& allocator,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access) const noexcept {
    const soundgraph::SoundGraphProgram& program = *factory_->Program();
    if (signalBuses.Size() != program.SignalBusSlots()) {
        Log::Warning(LogSoundGraphAssets,
                     "Sound graph signal bus table ({Buses}) differs from its program "
                     "({ProgramBuses}); recompile the graph",
                     signalBuses.Size(), program.SignalBusSlots());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (signalBuses.IsEmpty()) {
        playable.generatorSignalBuses = SharedPtr<const SoundGeneratorSignalBuses>{};
        return Result<void>::Success();
    }

    auto made = SharedPtr<SoundGeneratorSignalBuses>::TryMake(allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    for (usize index = 0; index < signalBuses.Size(); ++index) {
        auto resolved = registry.Resolve<SignalBus>(access, signalBuses[index]);
        if (!resolved || !resolved.Value().Get()) {
            Log::Warning(LogSoundGraphAssets, "Sound graph signal bus {Index} cannot be found",
                         index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        made.Value()->buses[made.Value()->count++] = resolved.Value().Get().Value()->Target();
    }

    playable.generatorSignalBuses = SharedPtr<const SoundGeneratorSignalBuses>(Move(made.Value()));
    return Result<void>::Success();
}

Result<void> SoundGraph::FillModulation(SoundPlayable& playable, Allocator& allocator,
                                        ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept {
    const soundgraph::SoundGraphProgram& program = *factory_->Program();
    if (modulators.Size() != program.ModulatorSlots() ||
        modulationParameters.Size() != program.ModulationParameterSlots()) {
        Log::Warning(LogSoundGraphAssets,
                     "Sound graph modulation tables ({Modulators} modulators, {Parameters} "
                     "parameters) differ from its program ({ProgramModulators}, "
                     "{ProgramParameters}); recompile the graph",
                     modulators.Size(), modulationParameters.Size(), program.ModulatorSlots(),
                     program.ModulationParameterSlots());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (modulators.IsEmpty() && modulationParameters.IsEmpty()) {
        playable.generatorModulation = SharedPtr<const SoundGeneratorModulation>{};
        return Result<void>::Success();
    }

    auto made = SharedPtr<SoundGeneratorModulation>::TryMake(allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    SoundGeneratorModulation& modulation = *made.Value();
    for (usize index = 0; index < modulators.Size(); ++index) {
        auto resolved = registry.Resolve<ControlModulator>(access, modulators[index]);
        if (!resolved || !resolved.Value().Get()) {
            Log::Warning(LogSoundGraphAssets, "Sound graph modulator {Index} cannot be found",
                         index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto ref = resolved.Value().Get().Value()->MakeRef(allocator, registry, access);
        if (!ref) {
            Log::Warning(LogSoundGraphAssets,
                         "Sound graph modulator {Index} cannot be snapshotted ({Error})", index,
                         ErrorCodeName(ref.Error()));
            return Result<void>::Failure(ref.Error());
        }

        modulation.modulators[modulation.modulatorCount++] = Move(ref.Value());
    }

    for (usize index = 0; index < modulationParameters.Size(); ++index) {
        auto resolved = registry.Resolve<ControlParameter>(access, modulationParameters[index]);
        if (!resolved || !resolved.Value().Get()) {
            Log::Warning(LogSoundGraphAssets,
                         "Sound graph modulation parameter {Index} cannot be found", index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const audio::ControlParameterValues values = resolved.Value().Get().Value()->Values();
        if (auto valid = audio::ValidateControlParameter(values); !valid) {
            Log::Warning(LogSoundGraphAssets,
                         "Sound graph modulation parameter {Index} has out-of-range values", index);
            return valid;
        }

        modulation.parameters[modulation.parameterCount++] = values;
    }

    playable.generatorModulation = SharedPtr<const SoundGeneratorModulation>(Move(made.Value()));
    return Result<void>::Success();
}

} // namespace rocks
