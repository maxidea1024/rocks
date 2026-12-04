#include <AudioAssets/SoundClip.generated.h>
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
    Array<SharedPtr<const SoundPcm>> pcms(allocator);
    Array<const SoundClip*> sources(allocator);
    if (!pcms.TryReserve(clips.Size()) || !sources.TryReserve(clips.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < clips.Size(); ++index) {
        auto resolved = registry.Resolve<SoundClip>(access, clips[index]);
        if (!resolved || !resolved.Value().Get()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const SharedPtr<const SoundPcm>& pcm = resolved.Value().Get().Value()->Pcm();
        if (!pcm) {
            // 그래프 clip은 상주 PCM만 받는다(상주 압축은 f5). 로드 전이면 준비되지 않은 것이다.
            Log::Warning(LogSoundGraphAssets,
                         "Sound graph clip {Index} has no resident PCM yet; the graph is not ready",
                         index);
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        (void)pcms.TryPushBack(pcm);
        (void)sources.TryPushBack(resolved.Value().Get().Value());
    }

    bool same =
        factory_ && factoryRevision_ == programRevision_ && clipSnapshots_.Size() == pcms.Size();
    for (usize index = 0; same && index < pcms.Size(); ++index) {
        same = clipSnapshots_[index].Get() == pcms[index].Get();
    }

    if (!same) {
        // clip 표는 PCM과 cue 정보다(3.57.33절).
        Array<soundgraph::SoundGraphClip> table(allocator);
        if (!table.TryReserve(pcms.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < pcms.Size(); ++index) {
            auto info = soundgraph::MakeSoundGraphClipInfo(
                *allocator_, Span<const SoundCuePoint>(sources[index]->cues.View()));
            if (!info) {
                return Result<void>::Failure(info.Error());
            }

            (void)table.TryPushBack(soundgraph::SoundGraphClip{pcms[index], Move(info.Value())});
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

        Array<SharedPtr<const SoundPcm>> snapshots(*allocator_);
        if (auto appended = snapshots.TryAppend(pcms.View()); !appended) {
            return appended;
        }

        factory_ = Move(made.Value());
        factoryRevision_ = programRevision_;
        clipSnapshots_ = Move(snapshots);
    }

    SharedPtr<soundgraph::SoundGraphGeneratorFactory> shared = factory_;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(shared));
    return Result<void>::Success();
}

} // namespace rocks
