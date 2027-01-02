#include "AnimationCompositionEdits.h"

#include "../AnimationClipFacts.h"
#include "../AnimationClipSearch.h"
#include "../AssetObject.h"
#include "../ClipEventSame.h"
#include "../EditorAnimationLog.h"
#include "AnimationCompositionIssueTexts.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionSection.generated.h>
#include <Animation/Composition/AnimationCompositionSegment.generated.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueSame.h>

// 에셋을 읽고 쓰는 곳이다. 문제와 이름과 번호를 찾는 것은 AnimationCompositionEditsQuery.cpp에,
// 파생 컴포지션의 편집은 AnimationCompositionEditsChild.cpp에 있다.
namespace rocks::editor {

namespace animation_composition_edits {

// 클립이 없을 때의 눈금이다.
FrameRate DefaultRate() noexcept {
    return FrameRate::TryCreate(30, 1).Value();
}

AnimationCompositionDraftClip DraftClipOf(AssetId asset, const AnimationClipFacts& facts) noexcept {
    AnimationCompositionDraftClip clip;
    clip.asset = asset;
    clip.length = facts.length;
    clip.rateScale = facts.rateScale;
    return clip;
}

bool HasSegments(const AnimationComposition& composition) noexcept {
    for (const AnimationCompositionSlotTrack& track : composition.slotTracks) {
        if (!track.segments.IsEmpty()) {
            return true;
        }
    }

    return false;
}

// 길이를 빼면 섹션의 시작이 맞는지다. 첫 섹션은 0초이고 나머지는 앞의 것보다 뒤다.
bool IsInOrder(Span<const AnimationCompositionSection> sections, uint32 index) noexcept {
    const float start = sections[index].startTime;
    return index == 0 ? start == 0.0f
                      : math::IsFinite(start) && start > sections[index - 1].startTime;
}

// 문제의 자리를 갖는 종류다. index가 그 자리다(세그먼트면 줄이고 related가 세그먼트다).
AnimationTimelineItemKind KindOfIssue(AnimationCompositionIssue issue) noexcept {
    switch (issue) {
    case AnimationCompositionIssue::UnknownSlot:
    case AnimationCompositionIssue::DuplicateSlot:
    case AnimationCompositionIssue::SlotGroup:
        return AnimationTimelineItemKind::Track;
    case AnimationCompositionIssue::SegmentClip:
    case AnimationCompositionIssue::SegmentRange:
    case AnimationCompositionIssue::SegmentRate:
    case AnimationCompositionIssue::SegmentLoopCount:
    case AnimationCompositionIssue::SegmentAdditiveType:
        return AnimationTimelineItemKind::Segment;
    case AnimationCompositionIssue::SectionName:
    case AnimationCompositionIssue::SectionTime:
    case AnimationCompositionIssue::NextSection:
        return AnimationTimelineItemKind::Section;
    case AnimationCompositionIssue::Event:
        return AnimationTimelineItemKind::Event;
    case AnimationCompositionIssue::Curve:
        return AnimationTimelineItemKind::Curve;
    default:
        return AnimationTimelineItemKind::None;
    }
}

template <class T>
Result<void> Replace(Array<T>& target, Span<const T> values) noexcept {
    target.Clear();
    return target.TryAppend(values);
}

template <class T>
bool IsSame(Span<const T> a, Span<const T> b) noexcept {
    bool isSame = a.Size() == b.Size();
    for (usize index = 0; isSame && index < a.Size(); ++index) {
        isSame = rocks::detail::SameValue(a[index], b[index]);
    }

    return isSame;
}

// 고치지 않은 커브는 두 초안이 같은 것을 쥔다. 그때는 키를 견주지 않는다.
bool IsSameCurves(const AnimationCurveDraft& a, const AnimationCurveDraft& b) noexcept {
    bool isSame = a.CurveCount() == b.CurveCount();
    for (uint32 index = 0; isSame && index < a.CurveCount(); ++index) {
        const SharedPtr<const ClipCurve> left = a.Curve(index);
        const SharedPtr<const ClipCurve> right = b.Curve(index);
        isSame = left == right || rocks::detail::SameValue(*left, *right);
    }

    return isSame;
}

} // namespace animation_composition_edits

AnimationCompositionEdits::AnimationCompositionEdits(Allocator& allocator) noexcept
    : allocator_(allocator), sources_(allocator), read_(allocator),
      rate_(animation_composition_edits::DefaultRate()), additiveTypes_(allocator),
      frameRates_(allocator), problems_(allocator), numbers_(allocator), parent_(allocator),
      moved_(allocator) {
}

AnimationCompositionEdits::~AnimationCompositionEdits() noexcept = default;

Result<void> AnimationCompositionEdits::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || args.packages == nullptr || args.composition.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    if (auto read = Read(); !read) {
        args_ = {};
        ClearRead();
        return read;
    }

    hasRead_ = true;
    ++revision_;
    return Result<void>::Success();
}

void AnimationCompositionEdits::Release() noexcept {
    // 묶음을 연 화면이 나중에 닫을 수 있게 열린 것은 그대로 둔다.
    args_ = {};
    hasMoved_ = false;
    shownTimes_ = AnimationCompositionShownTimes::Edited;
    ++revision_;
}

bool AnimationCompositionEdits::CanEdit() const noexcept {
    // 읽지 못한 에셋의 초안은 비어 있다. 그것을 고쳐 쓰면 에셋의 내용이 지워진다.
    return args_.document != nullptr && !args_.document->IsReadOnly() && hasRead_ &&
           !parent_.IsChild() && IsWritableObject(*args_.packages, args_.composition);
}

// ---- 읽기 ----

uint64 AnimationCompositionEdits::Revision() noexcept {
    if (args_.packages == nullptr) {
        return revision_;
    }

    if (const AssetIndex* const index = args_.packages->Index();
        index != nullptr && index->Revision() != indexRevision_) {
        indexRevision_ = index->Revision();
        ++revision_;
    }

    // 끄는 동안에는 다시 읽지 않는다. 화면이 줄과 항목의 자리로 가리키므로 도중에 읽으면 다른 것을
    // 옮긴다. 놓을 때 본다.
    if (!isEditing_ && sources_.HaveChanged(*args_.packages)) {
        Reload();
    }

    return revision_;
}

Result<void>
AnimationCompositionEdits::ReadClips(const AnimationComposition& composition,
                                     Array<AnimationCompositionDraftClip>& clips) noexcept {
    using namespace animation_composition_edits;
    EditorPackageSet& packages = *args_.packages;
    double fastest = 0.0;
    rate_ = DefaultRate();
    for (const ObjectHandle handle : composition.clips.View()) {
        AnimationCompositionDraftClip clip;
        Optional<AdditiveType> additiveType;
        AnimationClipFacts facts;
        double frameRate = 0.0;
        if (!handle.IsNull()) {
            const auto asset = AssetOfObject(packages, handle);
            if (!asset) {
                return Result<void>::Failure(asset.Error());
            }

            clip.asset = asset.Value();
            // 풀리지 않으면 길이를 모르는 클립으로 남고, 문제로 보인다.
            if (ReadAnimationClipFacts(packages, handle, facts)) {
                clip = DraftClipOf(asset.Value(), facts);
                additiveType = facts.additiveType;
                frameRate = facts.frameRate.AsDecimal();
            }
        }

        if (frameRate > fastest) {
            fastest = frameRate;
            rate_ = facts.frameRate;
        }

        auto added = clips.TryPushBack(clip);
        added = added ? additiveTypes_.TryPushBack(additiveType) : Move(added);
        added = added ? frameRates_.TryPushBack(frameRate) : Move(added);
        added = added ? sources_.Add(packages, handle) : Move(added);
        added = added ? sources_.Add(packages, facts.baseClip) : Move(added);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
AnimationCompositionEdits::ReadProblems(const AnimationComposition& composition) noexcept {
    using namespace animation_composition_edits;
    Array<AnimationCompositionDiagnostic> issues(allocator_);
    if (auto collected = CollectAnimationCompositionIssues(
            args_.packages->Registry(), args_.packages->Access(), composition, issues);
        !collected) {
        return collected;
    }

    const bool isEmpty = !animation_composition_edits::HasSegments(composition);
    for (const AnimationCompositionDiagnostic& issue : issues) {
        // 세그먼트가 없으면 길이가 0이라 모든 섹션이 끝을 넘는다. 섹션이 틀린 것이 아니다.
        if (isEmpty && issue.issue == AnimationCompositionIssue::SectionTime &&
            animation_composition_edits::IsInOrder(composition.sections.View(), issue.index)) {
            continue;
        }

        AnimationCompositionProblem problem;
        problem.diagnostic = issue;
        problem.kind = KindOfIssue(issue.issue);
        switch (problem.kind) {
        case AnimationTimelineItemKind::Track:
            problem.number = TrackNumber(issue.index);
            break;
        case AnimationTimelineItemKind::Segment:
            problem.number = SegmentNumber(issue.index, issue.related);
            break;
        case AnimationTimelineItemKind::Section:
            problem.number = SectionNumber(issue.index);
            break;
        case AnimationTimelineItemKind::Event:
            problem.number = EventNumber(issue.index);
            break;
        case AnimationTimelineItemKind::Curve:
            problem.number = CurveNumber(issue.index);
            break;
        // 이벤트 트랙의 문제는 없다. 없는 트랙을 가리키는 것은 이벤트의 문제다.
        case AnimationTimelineItemKind::EventTrack:
        case AnimationTimelineItemKind::Timing:
        case AnimationTimelineItemKind::None:
            break;
        }

        if (auto added = problems_.TryPushBack(problem); !added) {
            return added;
        }
    }

    return composition.eventTracks.IsEmpty() ? ReadMissingTracks() : Result<void>::Success();
}

Result<void> AnimationCompositionEdits::ReadMissingTracks() noexcept {
    const AnimationEventDraft& events = read_.Events();
    for (uint32 index = 0; index < events.Events().Size(); ++index) {
        // 음수는 에셋의 검사가 이미 찾았다.
        const int32 track = events.Events()[index].track;
        if (track < 0 || static_cast<usize>(track) < events.Tracks().Size()) {
            continue;
        }

        AnimationCompositionProblem problem;
        problem.diagnostic = {.code = AssetDiagnosticCode::InvalidAnimationComposition,
                              .error = ErrorCode::InvalidArgument,
                              .issue = AnimationCompositionIssue::Event,
                              .clipIssue = ClipIssue::EventTrack,
                              .index = index};
        problem.kind = AnimationTimelineItemKind::Event;
        problem.number = EventNumber(index);
        if (auto added = problems_.TryPushBack(problem); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
AnimationCompositionEdits::HashEvents(const AnimationCompositionDraft& draft,
                                      Array<Optional<ContentHash>>& out) const noexcept {
    const Span<const ClipEvent> events = draft.Events().Events();
    out.Clear();
    auto done = out.TryReserve(events.Size());
    for (usize index = 0; done && index < events.Size(); ++index) {
        done = out.TryPushBack(HashClipEvent(*args_.packages, events[index], allocator_));
    }

    return done;
}

Result<void> AnimationCompositionEdits::Read() noexcept {
    EditorPackageSet& packages = *args_.packages;
    sources_.Clear();
    additiveTypes_.Clear();
    frameRates_.Clear();
    problems_.Clear();
    skeleton_ = {};
    isParentUsable_ = false;
    // 읽다가 실패해도 다시 읽을 때를 안다.
    if (auto added = sources_.Add(packages, args_.composition); !added) {
        return added;
    }

    auto linked = ReadObject<AnimationComposition>(
        packages.Registry(), packages.Access(), args_.composition,
        [&](const AnimationComposition& composition) noexcept {
            skeleton_ = composition.skeleton.Handle();
            return parent_.Read(packages, args_.composition, composition, sources_);
        });
    linked = linked ? sources_.Add(packages, skeleton_) : Move(linked);
    if (!linked) {
        return linked;
    }

    // 참조가 끊긴 부모는 합칠 것이 없다. 문제는 아래에서 더한다.
    const bool isMissing = parent_.IsChild() && parent_.Parent().IsNull();
    Array<AnimationCompositionDiagnostic> issues(allocator_);
    bool isMerged = false;
    auto read = isMissing
                    ? issues.TryPushBack({.code = AssetDiagnosticCode::InvalidAnimationComposition,
                                          .error = ErrorCode::NotFound,
                                          .issue = AnimationCompositionIssue::Parent})
                    : ReadMergedAnimationComposition(
                          packages.Registry(), packages.Access(), args_.composition,
                          AnimationCompositionReader::CreateLambda(
                              [&](const AnimationComposition& composition) noexcept {
                                  isMerged = true;
                                  return ReadContent(composition);
                              }),
                          &issues);
    isParentUsable_ = parent_.IsChild() && isMerged && read.IsOk();
    const bool isBroken =
        !isMerged && !issues.IsEmpty() && issues[0].issue == AnimationCompositionIssue::Parent;
    if (isBroken) {
        // 부모가 돌아오면 다시 읽는다. 창은 빈 채로 문제를 보인다.
        read_ = AnimationCompositionDraft(allocator_);
        rate_ = animation_composition_edits::DefaultRate();
        read = Result<void>::Success();
    }

    return read ? AddMergeProblems(issues.View()) : Move(read);
}

Result<void>
AnimationCompositionEdits::ReadContent(const AnimationComposition& composition) noexcept {
    EditorPackageSet& packages = *args_.packages;
    NamePool* const names = packages.Registry().Names();
    const auto defaultSection = names != nullptr
                                    ? names->TryIntern(DefaultAnimationCompositionSectionName)
                                    : Result<Name>::Failure(ErrorCode::InvalidArgument);
    if (!defaultSection) {
        return Result<void>::Failure(defaultSection.Error());
    }

    Array<AnimationCompositionDraftClip> clips(allocator_);
    auto done = ReadClips(composition, clips);
    // 블렌드 커브의 키가 없는 것도 문제로 본다.
    done = done ? sources_.Add(packages, composition.blendIn.customCurve.Handle()) : Move(done);
    done = done ? sources_.Add(packages, composition.blendOut.customCurve.Handle()) : Move(done);
    done = done ? read_.Read({.clips = clips.View(),
                              .slotTracks = composition.slotTracks.View(),
                              .sections = composition.sections.View(),
                              .events = composition.events.View(),
                              .eventTracks = composition.eventTracks.View(),
                              .curves = composition.curves.View(),
                              .syncSlot = composition.syncSlot,
                              .timeStretchCurve = composition.timeStretchCurve,
                              .frame = 1.0 / rate_.AsDecimal(),
                              .defaultSection = defaultSection.Value()})
                : Move(done);
    // 보이는 이벤트 트랙은 모두 초안에 있다. 트랙이 없는 에셋에서도 그 줄을 고칠 수 있다.
    done = done ? read_.Events().EnsureTracks(*names) : Move(done);
    Array<Optional<ContentHash>> events(allocator_);
    done = done ? HashEvents(read_, events) : Move(done);
    done = done ? numbers_.Read(read_, events.View(), parent_.IsChild()) : Move(done);
    return done ? ReadProblems(composition) : Move(done);
}

Result<void> AnimationCompositionEdits::AddMergeProblems(
    Span<const AnimationCompositionDiagnostic> issues) noexcept {
    for (const AnimationCompositionDiagnostic& issue : issues) {
        AnimationCompositionProblem problem;
        problem.diagnostic = issue;
        if (auto added = problems_.TryPushBack(problem); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionEdits::ClearRead() noexcept {
    skeleton_ = {};
    read_ = AnimationCompositionDraft(allocator_);
    rate_ = animation_composition_edits::DefaultRate();
    additiveTypes_.Clear();
    frameRates_.Clear();
    problems_.Clear();
    parent_.Clear();
    isParentUsable_ = false;
}

void AnimationCompositionEdits::Reload() noexcept {
    ++revision_;
    const auto read = Read();
    hasRead_ = read.IsOk();
    if (!hasRead_) {
        Log::Warning(LogEditorAnimation, "The animation composition could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        ClearRead();
    }
}

bool AnimationCompositionEdits::ReadComposition(
    const Delegate<void(const AnimationComposition&)>& read) const noexcept {
    const bool isBroken = parent_.IsChild() && !isParentUsable_;
    return args_.packages != nullptr && !isBroken &&
           ReadMergedAnimationComposition(
               args_.packages->Registry(), args_.packages->Access(), args_.composition,
               AnimationCompositionReader::CreateLambda(
                   [&](const AnimationComposition& composition) noexcept {
                       read.ExecuteIfBound(composition);
                       return Result<void>::Success();
                   }))
               .IsOk();
}

// ---- 클립 ----

Result<ObjectHandle> AnimationCompositionEdits::OpenClip(AssetId clip) noexcept {
    return args_.packages != nullptr ? OpenAssetObject(*args_.packages, clip)
                                     : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
}

bool AnimationCompositionEdits::CouldUse(AssetId clip) const noexcept {
    return args_.packages != nullptr &&
           CouldUseAnimationClip(*args_.packages, clip, {.skeleton = skeleton_});
}

Result<void> AnimationCompositionEdits::ReadClipEvents(AssetId clip,
                                                       Array<ClipEvent>& out) const noexcept {
    if (args_.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto opened = OpenAssetObject(*args_.packages, clip);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    return ReadObject<AnimationClip>(args_.packages->Registry(), args_.packages->Access(),
                                     opened.Value(), [&](const AnimationClip& value) noexcept {
                                         for (const ClipEvent& event : value.events) {
                                             ClipEvent copy;
                                             copy.time = event.time;
                                             copy.duration = event.duration;
                                             copy.track = event.track;
                                             copy.name = event.name;
                                             copy.type = event.type;
                                             copy.immediate = event.immediate;
                                             if (auto added = out.TryPushBack(Move(copy)); !added) {
                                                 return added;
                                             }
                                         }

                                         return Result<void>::Success();
                                     });
}

AnimationClipProblem
AnimationCompositionEdits::ReadClip(ObjectHandle clip, AnimationCompositionDraftClip& out,
                                    AdditiveType& additiveType) const noexcept {
    if (args_.packages == nullptr || clip.IsNull()) {
        return AnimationClipProblem::NotClip;
    }

    const auto asset = AssetOfObject(*args_.packages, clip);
    AnimationClipFacts facts;
    if (!asset || !ReadAnimationClipFacts(*args_.packages, clip, facts)) {
        return AnimationClipProblem::NotClip;
    }

    const AnimationClipProblem problem =
        FindAnimationClipProblem(*args_.packages, facts, skeleton_);
    if (problem == AnimationClipProblem::None) {
        out = animation_composition_edits::DraftClipOf(asset.Value(), facts);
        additiveType = facts.additiveType;
    }

    return problem;
}

// ---- 편집 ----

ErrorCode AnimationCompositionEdits::Fail(StringView title, ErrorCode error) noexcept {
    Log::Warning(LogEditorAnimation, "{Action} failed: {Error}", title, ErrorCodeName(error));
    args_.onFailed.ExecuteIfBound(AnimationCompositionEditErrorText(error));
    return error;
}

Result<bool>
AnimationCompositionEdits::IsUnchanged(const AnimationCompositionDraft& draft) const noexcept {
    using namespace animation_composition_edits;
    // 읽은 것도 마무리해 견준다. 마무리만으로 달라지는 것(쓰지 않는 클립, 섹션의 순서)은 고친 것이
    // 아니다.
    AnimationCompositionDraft before(allocator_);
    auto done = before.CopyFrom(read_);
    done = done ? before.Finish() : Move(done);
    if (!done) {
        return Result<bool>::Failure(done.Error());
    }

    const Span<const AnimationCompositionDraftClip> clips = draft.Clips();
    bool isSame =
        clips.Size() == before.Clips().Size() && draft.TrackCount() == before.TrackCount();
    // 에셋에는 클립의 참조만 저장한다.
    for (usize index = 0; isSame && index < clips.Size(); ++index) {
        isSame = clips[index].asset == before.Clips()[index].asset;
    }

    for (uint32 track = 0; isSame && track < draft.TrackCount(); ++track) {
        const uint32 count = draft.SegmentCount(track);
        isSame = rocks::detail::SameValue(draft.TrackSlot(track), before.TrackSlot(track)) &&
                 count == before.SegmentCount(track);
        for (uint32 index = 0; isSame && index < count; ++index) {
            isSame = rocks::detail::SameValue(*draft.FindSegmentValue(track, index),
                                              *before.FindSegmentValue(track, index));
        }
    }

    const Span<const ClipEvent> events = draft.Events().Events();
    const Span<const ClipEvent> oldEvents = before.Events().Events();
    isSame = isSame && events.Size() == oldEvents.Size();
    for (usize index = 0; isSame && index < events.Size(); ++index) {
        isSame = IsSameClipEvent(*args_.packages, events[index], oldEvents[index], allocator_);
    }

    return Result<bool>::Success(
        isSame && IsSame(draft.Sections(), before.Sections()) &&
        IsSame(draft.Events().Tracks(), before.Events().Tracks()) &&
        IsSameCurves(draft.Curves(), before.Curves()) &&
        rocks::detail::SameValue(draft.TimeStretchCurve(), before.TimeStretchCurve()) &&
        rocks::detail::SameValue(draft.SyncSlot(), before.SyncSlot()));
}

Result<void> AnimationCompositionEdits::WriteDraft(const AnimationCompositionDraft& draft,
                                                   Span<const ObjectHandle> clips) noexcept {
    using namespace animation_composition_edits;
    EditorPackageSet& packages = *args_.packages;
    return WriteObject<AnimationComposition>(
        packages.Registry(), packages.Access(), args_.composition,
        [&](AnimationComposition& target) noexcept {
            target.slotTracks.Clear();
            for (const AnimationCompositionSlotTrack& track : draft.SlotTracks()) {
                AnimationCompositionSlotTrack copy(target.slotTracks.GetAllocator());
                copy.slot = track.slot;
                auto added = copy.segments.TryAppend(track.segments.View());
                added = added ? target.slotTracks.TryPushBack(Move(copy)) : Move(added);
                if (!added) {
                    return added;
                }
            }

            target.syncSlot = draft.SyncSlot();
            target.timeStretchCurve = draft.TimeStretchCurve();
            target.events.Clear();
            target.curves.Clear();
            auto done = CopyClipEvents(draft.Events().Events(), target.events);
            done = done ? Replace(target.eventTracks, draft.Events().Tracks()) : Move(done);
            done = done ? Replace(target.sections, draft.Sections()) : Move(done);
            done = done ? draft.Curves().CopyTo(target.curves) : Move(done);
            return done ? packages.Registry().AssignReferences(packages.Access(), args_.composition,
                                                               target.clips, clips)
                        : Move(done);
        });
}

Result<void> AnimationCompositionEdits::Write(StringView title,
                                              AnimationCompositionDraft& draft) noexcept {
    if (auto finished = draft.Finish(); !finished) {
        return finished;
    }

    const auto unchanged = IsUnchanged(draft);
    if (!unchanged || unchanged.Value()) {
        return unchanged ? Result<void>::Success() : Result<void>::Failure(unchanged.Error());
    }

    EditorPackageSet& packages = *args_.packages;
    Array<ObjectHandle> clips(allocator_);
    for (const AnimationCompositionDraftClip& clip : draft.Clips()) {
        ObjectHandle handle;
        if (!clip.asset.IsNull()) {
            const auto opened = OpenAssetObject(packages, clip.asset);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            handle = opened.Value();
        }

        if (auto added = clips.TryPushBack(handle); !added) {
            return added;
        }
    }

    Array<Optional<ContentHash>> events(allocator_);
    if (auto hashed = HashEvents(draft, events); !hashed) {
        return hashed;
    }

    // 쓰는 도중의 알림에서 다시 읽어도 번호가 이어지게 먼저 기억한다.
    numbers_.Remember(draft, events.View());
    const auto write =
        RecordedWrite::CreateLambda([&]() noexcept { return WriteDraft(draft, clips.View()); });
    return EditRecorded(args_.document->History(), packages, title,
                        Span<const ObjectHandle>(&args_.composition, 1), write);
}

Result<void> AnimationCompositionEdits::BeginDraft(AnimationCompositionDraft& out) noexcept {
    if (isEditing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 다른 곳에서 바꾼 값을 옛 값으로 덮지 않게 먼저 다시 읽는다.
    (void)Revision();
    return CanEdit() ? out.CopyFrom(read_) : Result<void>::Failure(ErrorCode::PermissionDenied);
}

Result<void>
AnimationCompositionEdits::TryEdit(const AnimationCompositionDraftEdit& edit) noexcept {
    AnimationCompositionDraft draft(allocator_);
    auto done = BeginDraft(draft);
    done = done ? edit.Execute(draft) : Move(done);
    return done ? draft.Finish() : Move(done);
}

Result<void> AnimationCompositionEdits::Edit(StringView title,
                                             const AnimationCompositionDraftEdit& edit) noexcept {
    AnimationCompositionDraft draft(allocator_);
    auto done = BeginDraft(draft);
    done = done ? edit.Execute(draft) : Move(done);
    done = done ? Write(title, draft) : Move(done);
    if (!done) {
        return Result<void>::Failure(Fail(title, done.Error()));
    }

    // 부른 쪽이 바로 새 값을 본다.
    (void)Revision();
    return Result<void>::Success();
}

Result<void>
AnimationCompositionEdits::EditAsset(StringView title,
                                     const AnimationCompositionAssetEdit& edit) noexcept {
    if (isEditing_ || !CanEdit()) {
        return Result<void>::Failure(
            Fail(title, isEditing_ ? ErrorCode::Busy : ErrorCode::PermissionDenied));
    }

    return Record(
        title, RecordedWrite::CreateLambda([&]() noexcept {
            return WriteObject<AnimationComposition>(
                args_.packages->Registry(), args_.packages->Access(), args_.composition,
                [&](AnimationComposition& target) noexcept { return edit.Execute(target); });
        }));
}

Result<void> AnimationCompositionEdits::Record(StringView title,
                                               const RecordedWrite& write) noexcept {
    if (auto written = EditRecorded(args_.document->History(), *args_.packages, title,
                                    Span<const ObjectHandle>(&args_.composition, 1), write);
        !written) {
        return Result<void>::Failure(Fail(title, written.Error()));
    }

    // 부른 쪽이 바로 새 값을 본다.
    (void)Revision();
    return Result<void>::Success();
}

bool AnimationCompositionEdits::BeginEdit() noexcept {
    if (isEditing_) {
        return false;
    }

    // 다시 읽지 않는다. 화면은 이미 앞에서 읽은 자리로 끌기를 시작했다. 그 뒤에 바뀐 것은 EndEdit이
    // 알아보고 끌던 것을 버린다.
    isEditing_ = true;
    hasMoved_ = false;
    title_ = {};
    shownTimes_ = AnimationCompositionShownTimes::Edited;
    return true;
}

Result<void> AnimationCompositionEdits::Preview(StringView title,
                                                const AnimationCompositionDraftEdit& edit,
                                                AnimationCompositionShownTimes times) noexcept {
    ROCKS_ASSERT(isEditing_);
    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (!edit.IsBound()) {
        revision_ += hasMoved_ ? 1u : 0u;
        hasMoved_ = false;
        title_ = title;
        shownTimes_ = times;
        return Result<void>::Success();
    }

    AnimationCompositionDraft next(allocator_);
    auto done = next.CopyFrom(read_);
    done = done ? edit.Execute(next) : Move(done);
    if (done) {
        moved_ = Move(next);
        hasMoved_ = true;
        title_ = title;
        shownTimes_ = times;
        ++revision_;
    }

    return done;
}

void AnimationCompositionEdits::EndEdit(bool apply) noexcept {
    ROCKS_ASSERT(isEditing_);
    isEditing_ = false;
    const bool writes = apply && hasMoved_ && args_.packages != nullptr;
    // 그사이 에셋이 바뀌었으면 보이던 값은 옛 값에서 만든 것이라 버린다.
    const bool isStale = args_.packages != nullptr && sources_.HaveChanged(*args_.packages);
    hasMoved_ = false;
    shownTimes_ = AnimationCompositionShownTimes::Edited;
    ++revision_;
    (void)Revision();
    if (!writes) {
        return;
    }

    if (isStale) {
        (void)Fail(title_, ErrorCode::Cancelled);
    } else if (!CanEdit()) {
        (void)Fail(title_, ErrorCode::PermissionDenied);
    } else if (auto written = Write(title_, moved_); !written) {
        (void)Fail(title_, written.Error());
    }

    // 부른 쪽이 바로 새 값을 본다.
    (void)Revision();
}

} // namespace rocks::editor
