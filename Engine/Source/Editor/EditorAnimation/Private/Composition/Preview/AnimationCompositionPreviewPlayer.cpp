#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionPreviewPlayer.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationRuntime/AnimationClipData.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlaySource.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationCompositionPlayOptions.h>
#include <WorldIntegration/Components/AnimationCompositionShared.h>
#include <WorldIntegration/Components/AnimationCompositionStatus.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

namespace animation_composition_preview_player {

// 짝지은 판이 없을 때의 눈금이다. 클립이 없는 컴포지션과 같다.
constexpr double DefaultFrameRate = 30.0;

bool MovesRoot(const AnimationCompositionData& data) noexcept {
    if (data.tracks.IsEmpty()) {
        return false;
    }

    for (const AnimationCompositionPlacedSegment& segment : data.tracks[0].segments) {
        if (data.clips[segment.clip].data->rootMotion.enable) {
            return true;
        }
    }

    return false;
}

} // namespace animation_composition_preview_player

Result<void> AnimationCompositionPreviewPlayer::Prepare(
    SkeletalMeshComponent& mesh, NamePool* names,
    const AnimationCompositionPreviewRequest& request) noexcept {
    hasStarted_ = false;
    if (request.asset.IsNull()) {
        return Result<void>::Success();
    }

    Result<void> prepared = Load(mesh, request);
    FollowPlayback(mesh);
    // 메시가 없으면 재생이 메시를 기다린다. 기다리는 재생은 다루지 않는다.
    if (prepared && names != nullptr) {
        prepared = TakeContent(mesh, *names, request);
    }

    const bool canStart = names != nullptr && content_ && content_ == seen_;
    if (prepared && canStart && state_.NeedsStart()) {
        prepared = Start(mesh, request.asset, request.track);
    }

    if (prepared && PlaysContent()) {
        // 줄을 고르면 재생을 잇는다.
        prepared = mesh.SetPreviewSlot(SlotOf(request.track));
    }

    Result<void> moved = GiveMotion(mesh, request.isRealtime);
    isShown_ = names != nullptr && !handle_.IsNull();
    return prepared ? Move(moved) : Move(prepared);
}

Result<void> AnimationCompositionPreviewPlayer::Load(
    SkeletalMeshComponent& mesh, const AnimationCompositionPreviewRequest& request) noexcept {
    const bool isAsked = request.asset == asked_;
    const bool isTried = askedWritten_ == request.written && askedDatabase_ == request.database;
    if (isAsked && (!isLoadFailed_ || isTried)) {
        return Result<void>::Success();
    }

    asked_ = request.asset;
    askedWritten_ = request.written;
    askedDatabase_ = request.database;
    SoftObjectRef<AnimationComposition> asset(allocator_);
    Result<void> loaded = asset.TryAssign(request.asset, {});
    if (loaded) {
        loaded = mesh.PreloadAnimationComposition(asset);
    }

    isLoadFailed_ = !loaded;
    return loaded;
}

void AnimationCompositionPreviewPlayer::FollowPlayback(const SkeletalMeshComponent& mesh) noexcept {
    const SkinnedMeshShared* const shown = mesh.LoadedSkinnedMesh();
    const bool isNewMesh = shown != shownMesh_;
    const bool isLost = !handle_.IsNull() && !mesh.FindAnimationComposition(handle_);
    shownMesh_ = shown;
    if (isLost) {
        handle_ = {};
        playing_.Reset();
    }

    if (isNewMesh || isLost) {
        state_.Lose();
    }
}

Result<void> AnimationCompositionPreviewPlayer::TakeContent(
    const SkeletalMeshComponent& mesh, NamePool& names,
    const AnimationCompositionPreviewRequest& request) noexcept {
    auto loaded = mesh.LoadedAnimationComposition(request.asset);
    if (!loaded) {
        if (loaded.Error() == ErrorCode::NotReady || isLoadFailed_) {
            return Result<void>::Success();
        }

        isLoadFailed_ = true;
        return Result<void>::Failure(loaded.Error());
    }

    isLoadFailed_ = false;
    if (loaded.Value() == seen_) {
        return Result<void>::Success();
    }

    // 받아들이지 못해도 같은 자료로 되풀이하지 않는다.
    seen_ = Move(loaded.Value());
    Result<void> given = GiveContent(seen_, names, request.isWritten);
    isPlayFailed_ = !given;
    return given;
}

Result<void> AnimationCompositionPreviewPlayer::GiveContent(const Shared& content, NamePool& names,
                                                            bool isWritten) noexcept {
    using namespace animation_composition_preview_player;
    AnimationCompositionTimeline timeline(allocator_);
    if (auto built = BuildAnimationCompositionTimeline(content->sections.View(), content->length,
                                                       {}, timeline);
        !built) {
        return built;
    }

    const AnimationCompositionPreviewVersion* const version = versions_.Match(*content, names);
    Array<AnimationCompositionTimelineSection> sections(allocator_);
    Array<uint32> numbers(allocator_);
    Array<uint32> tracks(allocator_);
    for (uint32 index = 0; index < static_cast<uint32>(content->sections.Size()); ++index) {
        if (auto added = sections.TryPushBack(timeline.Section(index)); !added) {
            return added;
        }

        const uint32 number =
            version != nullptr ? version->sections[index] : AnimationCompositionNoSection;
        if (auto added = numbers.TryPushBack(number); !added) {
            return added;
        }
    }

    if (version != nullptr) {
        if (auto copied = tracks.TryAppend(version->tracks.View()); !copied) {
            return copied;
        }
    }

    if (auto taken = state_.SetContent(
            {.sections = sections.View(),
             .numbers = numbers.View(),
             .rateScale = content->rateScale,
             .frameRate = version != nullptr ? version->frameRate : DefaultFrameRate,
             .isLatest = isWritten && version != nullptr && versions_.IsLatest()});
        !taken) {
        return taken;
    }

    content_ = content;
    tracks_ = Move(tracks);
    hasRootMotion_ = MovesRoot(*content);
    return Result<void>::Success();
}

Name AnimationCompositionPreviewPlayer::SlotOf(uint32 track) const noexcept {
    const Array<AnimationCompositionTrack>& tracks = content_->tracks;
    for (usize index = 0; index < tracks_.Size(); ++index) {
        if (tracks_[index] == track) {
            return tracks[index].slot;
        }
    }

    return tracks.IsEmpty() ? Name{} : tracks[0].slot;
}

Result<void> AnimationCompositionPreviewPlayer::ReadLinks() noexcept {
    links_.Clear();
    const Span<const AnimationCompositionTimelineSection> sections = state_.Sections();
    for (uint32 index = 0; index < static_cast<uint32>(sections.Size()); ++index) {
        const uint32 next = state_.Path().Next(index);
        if (next == sections[index].next) {
            continue;
        }

        const Name nextName = next != AnimationCompositionNoSection ? sections[next].name : Name{};
        if (auto added =
                links_.TryPushBack({.section = sections[index].name, .nextSection = nextName});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionPreviewPlayer::Start(SkeletalMeshComponent& mesh, AssetId asset,
                                                      uint32 track) noexcept {
    // 실패해도 다음에 자리를 옮기거나 새 판이 올 때까지 되풀이하지 않는다.
    state_.Started();
    isPlayFailed_ = true;
    if (auto read = ReadLinks(); !read) {
        return read;
    }

    SoftObjectRef<AnimationComposition> composition(allocator_);
    if (auto assigned = composition.TryAssign(asset, {}); !assigned) {
        return assigned;
    }

    // 처음에는 슬롯이 먼저다. 그래프에 그 슬롯의 레이어가 없다는 경고가 나지 않는다.
    if (handle_.IsNull()) {
        if (auto shown = mesh.SetPreviewSlot(SlotOf(track)); !shown) {
            return shown;
        }
    }

    // 멈춘 채 시작해야 섹션의 끝에서 시작해도 다음 섹션으로 넘어가지 않는다. GiveMotion이 푼다.
    AnimationCompositionBlendOverride cut;
    cut.time = 0.0f;
    const AnimationCompositionPlace& place = state_.Place();
    AnimationCompositionPlayOptions options;
    options.playRate = state_.PlayRate();
    options.startSection = state_.Sections()[place.section].name;
    options.startPosition = place.time;
    options.resume = AnimationCompositionResume{
        .paused = true, .blend = cut, .linkOverrides = links_.View(), .autoBlendOut = false};
    auto started = mesh.PlayAnimationComposition(composition, options);
    if (!started) {
        return Result<void>::Failure(started.Error());
    }

    if (!handle_.IsNull()) {
        // 슬롯 그룹이 바뀌었으면 런타임이 앞의 재생을 끊지 않는다. 끊었으면 이미 없는 재생이다.
        (void)mesh.StopAnimationComposition(handle_, cut);
    }

    handle_ = started.Value();
    playing_ = content_;
    isPlayFailed_ = false;
    hasStarted_ = true;
    return Result<void>::Success();
}

Result<void> AnimationCompositionPreviewPlayer::GiveMotion(SkeletalMeshComponent& mesh,
                                                           bool isRealtime) noexcept {
    const auto status = mesh.FindAnimationComposition(handle_);
    if (!status) {
        return Result<void>::Success();
    }

    // 같은 값을 다시 주지 않는다. 배율을 주면 시작점을 새로 잡아 자리의 반올림이 쌓인다.
    if (status->playRate != state_.PlayRate()) {
        if (auto given = mesh.SetAnimationCompositionPlayRate(handle_, state_.PlayRate()); !given) {
            return given;
        }
    }

    const bool isPaused = !state_.IsPlaying() || !isRealtime;
    return status->paused != isPaused ? mesh.SetAnimationCompositionPaused(handle_, isPaused)
                                      : Result<void>::Success();
}

Optional<AnimationCompositionPlace>
AnimationCompositionPreviewPlayer::Read(const SkeletalMeshComponent& mesh) const noexcept {
    using Place = Optional<AnimationCompositionPlace>;
    const auto status = PlaysContent() ? mesh.FindAnimationComposition(handle_)
                                       : Optional<AnimationCompositionStatus>();
    if (!status || status->loading) {
        return Place();
    }

    const Span<const AnimationCompositionTimelineSection> sections = state_.Sections();
    for (uint32 index = 0; index < static_cast<uint32>(sections.Size()); ++index) {
        if (sections[index].name == status->section) {
            return Place({.section = index, .time = status->position});
        }
    }

    return Place();
}

Result<Transform>
AnimationCompositionPreviewPlayer::MovedTo(const SkeletalMeshComponent& mesh,
                                           const AnimationCompositionPlace& place) noexcept {
    const auto source = PlaysContent() && hasRootMotion_
                            ? mesh.FindAnimationCompositionSource(handle_)
                            : Optional<AnimationCompositionPlaySource>();
    if (!source || !source->data || !source->binding) {
        return Result<Transform>::Success(Transform::Identity());
    }

    ranges_.Clear();
    const Span<const AnimationCompositionTimelineSection> sections = state_.Sections();
    for (const uint32 section : state_.Path().Steps()) {
        const bool isLast = section == place.section;
        AnimationCompositionRange range;
        range.section = section;
        range.begin = sections[section].start;
        range.end = isLast ? place.time : sections[section].end;
        if (auto added = ranges_.TryPushBack(range); !added) {
            return Result<Transform>::Failure(added.Error());
        }

        if (isLast) {
            break;
        }
    }

    return Result<Transform>::Success(
        ExtractAnimationCompositionRootMotion(*source->data, *source->binding, ranges_.View())
            .ToTransform());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
