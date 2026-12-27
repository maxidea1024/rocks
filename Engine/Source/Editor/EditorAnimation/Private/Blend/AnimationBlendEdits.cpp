#include "AnimationBlendEdits.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationBlendIssueTexts.h"
#include "AnimationBlendSampleText.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationTools/AnimationAdditiveTag.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

namespace rocks::editor {

namespace animation_blend_edits {

constexpr StringView MoveTitle = "Move Sample";
constexpr StringView PasteTitle = "Paste Sample";
constexpr StringView ReplaceClipTitle = "Change Sample Animation";

constexpr TextLiteral MissingClipText =
    Loc("AnimationBlendEditor.Edit.ClipNotFound",
        "The animation clip of the copied sample is not in this project.");
constexpr TextLiteral ClipGoneText =
    Loc("AnimationBlendEditor.Edit.ClipGone", "The animation clip is no longer in this project.");
constexpr TextLiteral BadTextText =
    Loc("AnimationBlendEditor.Edit.BadClipboard", "The clipboard does not contain a blend sample.");
constexpr TextLiteral NewerTextText =
    Loc("AnimationBlendEditor.Edit.NewerClipboard",
        "The copied sample was made by a different version of the editor.");

// 풀리지 않는 객체의 표지다. 진짜 표지는 1씩 오르므로 이 값에 닿지 않는다.
constexpr uint64 GoneStamp = NumericLimits<uint64>::Max();
// 프레임 번호로 바꿀 수 있는 가장 큰 수다.
constexpr double LastFrame = NumericLimits<int32>::Max();

uint64 StampValue(const Result<uint64>& stamp) noexcept {
    return stamp ? stamp.Value() : GoneStamp;
}

// 비트로 비교한다. NaN인 칸을 그대로 두어도 같은 값이다.
bool IsSame(float a, float b) noexcept {
    return platform::BitCast<uint32>(a) == platform::BitCast<uint32>(b);
}

bool IsSame(const Vec2& a, const Vec2& b) noexcept {
    return IsSame(a.x, b.x) && IsSame(a.y, b.y);
}

bool IsSame(const AnimationBlendAxis& a, const AnimationBlendAxis& b) noexcept {
    return a.name == b.name && IsSame(a.min, b.min) && IsSame(a.max, b.max) &&
           a.gridDivisions == b.gridDivisions && a.snapToGrid == b.snapToGrid &&
           a.wrapInput == b.wrapInput && a.smoothing == b.smoothing &&
           IsSame(a.smoothingTime, b.smoothingTime) && IsSame(a.dampingRatio, b.dampingRatio) &&
           IsSame(a.maxSpeed, b.maxSpeed);
}

bool IsSame(const AnimationBlendSample& a, const AnimationBlendSample& b) noexcept {
    return a.clip == b.clip && IsSame(a.position, b.position) && IsSame(a.rateScale, b.rateScale) &&
           a.useSingleFrame == b.useSingleFrame && IsSame(a.singleFrameTime, b.singleFrameTime) &&
           a.includeInAnalyzeAll == b.includeInAnalyzeAll;
}

// 에셋에는 클립의 참조만 저장한다.
bool IsSame(const AnimationBlendDraftClip& a, const AnimationBlendDraftClip& b) noexcept {
    return a.asset == b.asset;
}

template <class T>
bool IsSame(Span<const T> a, Span<const T> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (!IsSame(a[index], b[index])) {
            return false;
        }
    }

    return true;
}

bool IsSame(const AnimationBlendDraft& a, const AnimationBlendDraft& b) noexcept {
    return IsSame(a.Axes(), b.Axes()) && IsSame(a.Samples(), b.Samples()) &&
           IsSame(a.Clips(), b.Clips());
}

template <class T>
Result<void> Replace(Array<T>& target, Span<const T> values) noexcept {
    target.Clear();
    return target.TryAppend(values);
}

// packages의 object를 읽는다(ReadObject).
template <class T, class Function>
Result<void> ReadOpen(EditorPackageSet& packages, ObjectHandle object, Function&& read) noexcept {
    return ReadObject<T>(packages.Registry(), packages.Access(), object, read);
}

void ReadClipValues(const AnimationClip& clip, AnimationBlendDraftClip& out) noexcept {
    out.length = AnimationClipLength(clip);
    out.rateScale = clip.rateScale;
    out.additiveType = clip.additive.type;
}

// 격자에 배치할 수 없게 하는 문제인지다(AnimationBlendGridSource::HasPlacementIssue).
bool IsPlacementIssue(AnimationBlendIssue issue) noexcept {
    switch (issue) {
    case AnimationBlendIssue::AxisCount:
    case AnimationBlendIssue::AxisRange:
    case AnimationBlendIssue::AxisGrid:
    case AnimationBlendIssue::NoSamples:
    case AnimationBlendIssue::TooManySamples:
    case AnimationBlendIssue::SamplePosition:
    case AnimationBlendIssue::DuplicatePosition:
    case AnimationBlendIssue::Diagonal:
        return true;
    default:
        return false;
    }
}

Text CopiedTextErrorText(ErrorCode error) noexcept {
    return error == ErrorCode::CorruptData   ? Text(BadTextText)
           : error == ErrorCode::Unsupported ? Text(NewerTextText)
                                             : AnimationBlendEditErrorText(error);
}

// 진단의 번호가 표본의 번호인지다.
bool IsSampleIssue(AnimationBlendIssue issue) noexcept {
    switch (issue) {
    case AnimationBlendIssue::SampleClip:
    case AnimationBlendIssue::SamplePosition:
    case AnimationBlendIssue::DuplicatePosition:
    case AnimationBlendIssue::SampleRate:
    case AnimationBlendIssue::SampleFrameTime:
        return true;
    default:
        return false;
    }
}

// 진단의 번호가 클립의 번호이고 그 클립을 쓰는 표본이 무효인지다. 겹치거나 쓰지 않는 클립은 표본의
// 잘못이 아니다. 다음 편집이 정리한다.
bool IsClipIssue(AnimationBlendIssue issue) noexcept {
    switch (issue) {
    case AnimationBlendIssue::MissingClip:
    case AnimationBlendIssue::ClipSkeleton:
    case AnimationBlendIssue::BaseClip:
    case AnimationBlendIssue::ClipRate:
    case AnimationBlendIssue::ClipAdditiveType:
    case AnimationBlendIssue::ClipPlayback:
        return true;
    default:
        return false;
    }
}

} // namespace animation_blend_edits

AnimationBlendEdits::AnimationBlendEdits(Allocator& allocator) noexcept
    : allocator_(allocator), sources_(allocator), read_(allocator), frameRates_(allocator),
      issues_(allocator), moved_(allocator) {
}

AnimationBlendEdits::~AnimationBlendEdits() noexcept = default;

Result<void> AnimationBlendEdits::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || args.packages == nullptr || args.blend.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    if (auto read = Read(); !read) {
        args_ = {};
        return read;
    }

    ++revision_;
    return Result<void>::Success();
}

void AnimationBlendEdits::Release() noexcept {
    // 묶음을 연 화면이 나중에 닫을 수 있게 열린 것은 그대로 둔다.
    args_ = {};
    hasMoved_ = false;
    ++revision_;
}

bool AnimationBlendEdits::CanEdit() const noexcept {
    if (args_.document == nullptr || args_.document->IsReadOnly()) {
        return false;
    }

    // EditRecorded가 거절할 패키지면 미리 끈다.
    const auto package =
        args_.packages->Registry().GetOutermost(args_.packages->Access(), args_.blend);
    const EditorPackageInfo* const info =
        package ? args_.packages->FindByPackage(package.Value()) : nullptr;
    return info != nullptr && !info->readOnly && !info->writeProtected;
}

// ---- 읽기 ----

bool AnimationBlendEdits::HasChanged() const noexcept {
    for (const Source& source : sources_) {
        const auto stamp =
            args_.packages->Registry().MutationStamp(args_.packages->Access(), source.object);
        if (!stamp && stamp.Error() == ErrorCode::Busy) {
            return false;
        }

        if (animation_blend_edits::StampValue(stamp) != source.stamp) {
            return true;
        }
    }

    // 하나도 적지 못했으면(할당 실패) 다시 읽는다.
    return sources_.IsEmpty();
}

Result<void> AnimationBlendEdits::AddSource(ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return Result<void>::Success();
    }

    const auto stamp = args_.packages->Registry().MutationStamp(args_.packages->Access(), object);
    return sources_.TryPushBack({object, animation_blend_edits::StampValue(stamp)});
}

Result<void> AnimationBlendEdits::Read() noexcept {
    using namespace animation_blend_edits;
    EditorPackageSet& packages = *args_.packages;
    sources_.Clear();
    frameRates_.Clear();
    issues_.Clear();
    skeleton_ = {};
    skeletonAsset_ = {};
    // 읽다가 실패해도 다시 읽을 때를 안다.
    if (auto added = AddSource(args_.blend); !added) {
        return added;
    }

    return ReadOpen<AnimationBlend>(
        packages, args_.blend, [&](const AnimationBlend& blend) noexcept {
            Array<AnimationBlendDraftClip> clips(allocator_);
            for (const ObjectHandle handle : blend.clips.View()) {
                AnimationBlendDraftClip clip;
                double frameRate = 0.0;
                ObjectHandle base;
                if (!handle.IsNull()) {
                    const auto asset = AssetOf(handle);
                    if (!asset) {
                        return Result<void>::Failure(asset.Error());
                    }

                    clip.asset = asset.Value();
                    // 풀리지 않으면 길이를 모르는 클립으로 남고, 문제로 보인다.
                    (void)ReadOpen<AnimationClip>(
                        packages, handle, [&](const AnimationClip& value) noexcept {
                            ReadClipValues(value, clip);
                            frameRate = value.source.frameRate.AsDecimal();
                            base = AnimationClipBaseClip(value);
                            return Result<void>::Success();
                        });
                }

                auto added = clips.TryPushBack(clip);
                added = added ? frameRates_.TryPushBack(frameRate) : Move(added);
                added = added ? AddSource(handle) : Move(added);
                added = added ? AddSource(base) : Move(added);
                if (!added) {
                    return added;
                }
            }

            skeleton_ = blend.skeleton.Handle();
            if (auto added = AddSource(skeleton_); !added) {
                return added;
            }

            // 풀리지 않는 스켈레톤이면 비워 둔다. 문제로 보인다.
            if (const auto asset = skeleton_.IsNull()
                                       ? Result<AssetId>::Failure(ErrorCode::NotFound)
                                       : AssetOf(skeleton_);
                asset) {
                skeletonAsset_ = asset.Value();
            }

            usesGrid_ = blend.useGrid;
            diagonal_ = blend.diagonal;
            if (auto read = read_.Read({.axes = blend.axes.View(),
                                        .samples = blend.samples.View(),
                                        .clips = clips.View(),
                                        .useGrid = blend.useGrid});
                !read) {
                return read;
            }

            return CollectAnimationBlendIssues(packages.Registry(), packages.Access(), blend,
                                               issues_);
        });
}

void AnimationBlendEdits::Reload() noexcept {
    ++revision_;
    hasMoved_ = false;
    if (auto read = Read(); !read) {
        Log::Warning(LogEditorAnimation, "The animation blend could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        // 빈 초안은 할당하지 않는다.
        (void)read_.Read({});
        frameRates_.Clear();
        issues_.Clear();
    }
}

Result<void> AnimationBlendEdits::CopyRead(AnimationBlendDraft& out) const noexcept {
    return out.Read({.axes = read_.Axes(),
                     .samples = read_.Samples(),
                     .clips = read_.Clips(),
                     .useGrid = usesGrid_});
}

Result<AssetId> AnimationBlendEdits::AssetOf(ObjectHandle object) const noexcept {
    const auto package = args_.packages->Registry().GetOutermost(args_.packages->Access(), object);
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    const EditorPackageInfo* const info = args_.packages->FindByPackage(package.Value());
    return info != nullptr ? Result<AssetId>::Success(info->id)
                           : Result<AssetId>::Failure(ErrorCode::NotFound);
}

AssetId AnimationBlendEdits::SampleClip(uint32 sample) const noexcept {
    const Span<const AnimationBlendSample> samples = Current().Samples();
    const Span<const AnimationBlendDraftClip> clips = Current().Clips();
    return sample < samples.Size() && samples[sample].clip < clips.Size()
               ? clips[samples[sample].clip].asset
               : AssetId{};
}

AnimationBlendClipProblem
AnimationBlendEdits::ReadClip(ObjectHandle clip, AnimationBlendDraftClip& out) const noexcept {
    using namespace animation_blend_edits;
    using Problem = AnimationBlendClipProblem;
    if (args_.packages == nullptr || clip.IsNull()) {
        return Problem::NotClip;
    }

    EditorPackageSet& packages = *args_.packages;
    ObjectHandle skeleton;
    const auto blend =
        ReadOpen<AnimationBlend>(packages, args_.blend, [&](const AnimationBlend& value) noexcept {
            skeleton = value.skeleton.Handle();
            return Result<void>::Success();
        });
    const auto asset = AssetOf(clip);
    AnimationBlendDraftClip next;
    ObjectHandle clipSkeleton;
    ObjectHandle base;
    const auto read =
        ReadOpen<AnimationClip>(packages, clip, [&](const AnimationClip& value) noexcept {
            ReadClipValues(value, next);
            clipSkeleton = value.skeleton.Handle();
            base = AnimationClipBaseClip(value);
            return Result<void>::Success();
        });
    if (!blend || !asset || !read) {
        return Problem::NotClip;
    }

    if (skeleton.IsNull() || clipSkeleton != skeleton) {
        return Problem::OtherSkeleton;
    }

    if (!base.IsNull()) {
        ObjectHandle baseSkeleton;
        const auto resolved =
            ReadOpen<AnimationClip>(packages, base, [&](const AnimationClip& value) noexcept {
                baseSkeleton = value.skeleton.Handle();
                return Result<void>::Success();
            });
        if (!resolved || baseSkeleton != skeleton) {
            return Problem::BaseClip;
        }
    }

    if (!math::IsFinite(next.rateScale) || next.rateScale == 0.0f) {
        return Problem::Rate;
    }

    next.asset = asset.Value();
    out = next;
    return Problem::None;
}

Optional<AdditiveType>
AnimationBlendEdits::FindAdditiveType(const Optional<uint32>& sample) const noexcept {
    // 초안과 같이 앞 번호의 클립이 정한다.
    const Span<const AnimationBlendSample> samples = read_.Samples();
    const Span<const AnimationBlendDraftClip> clips = read_.Clips();
    for (uint32 clip = 0; clip < clips.Size(); ++clip) {
        for (uint32 index = 0; index < samples.Size(); ++index) {
            if (!(sample == Optional<uint32>(index)) && samples[index].clip == clip &&
                math::IsFinite(clips[clip].length) && clips[clip].length >= 0.0) {
                return clips[clip].additiveType;
            }
        }
    }

    return {};
}

bool AnimationBlendEdits::CouldUse(AssetId clip, const Optional<uint32>& sample) const noexcept {
    if (args_.packages == nullptr || clip.IsNull() || skeletonAsset_.IsNull()) {
        return false;
    }

    const Optional<AdditiveType> additive = FindAdditiveType(sample);
    if (args_.packages->Find(clip) != nullptr) {
        // 이미 열려 있어 여는 일이 없다. 저장하지 않은 값도 본다.
        const auto handle = OpenAssetObject(*args_.packages, clip);
        AnimationBlendDraftClip value;
        return handle && ReadClip(handle.Value(), value) == AnimationBlendClipProblem::None &&
               (!additive || *additive == value.additiveType);
    }

    const AssetIndex* const index = args_.packages->Index();
    const auto entry = index != nullptr
                           ? index->FindById(clip)
                           : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        return false;
    }

    bool hasSkeleton = false;
    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        hasSkeleton = hasSkeleton || (dependency.asset == skeletonAsset_ &&
                                      dependency.kind == PackageDependencyKind::Hard);
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (additive && tag.key.View() == AnimationAdditiveTagKey) {
            return hasSkeleton && tag.value.View() == AnimationAdditiveTagValue(*additive);
        }
    }

    return hasSkeleton;
}

Optional<AnimationBlendClipFrames> AnimationBlendEdits::SampleFrames(uint32 sample) const noexcept {
    const Span<const AnimationBlendSample> samples = Samples();
    const Span<const AnimationBlendDraftClip> clips = Current().Clips();
    if (sample >= samples.Size() || samples[sample].clip >= clips.Size() ||
        samples[sample].clip >= frameRates_.Size()) {
        return {};
    }

    const double rate = frameRates_[samples[sample].clip];
    const double length = clips[samples[sample].clip].length;
    if (!math::IsFinite(rate) || rate <= 0.0 || !math::IsFinite(length) || length < 0.0) {
        return {};
    }

    const double last = math::Floor(length * rate + 0.5);
    return AnimationBlendClipFrames{
        .rate = rate,
        .last = static_cast<int32>(math::Min(last, animation_blend_edits::LastFrame)),
        .length = length};
}

bool AnimationBlendEdits::ReadBlend(
    const Delegate<void(const AnimationBlend&)>& read) const noexcept {
    return args_.packages != nullptr && animation_blend_edits::ReadOpen<AnimationBlend>(
                                            *args_.packages, args_.blend,
                                            [&](const AnimationBlend& blend) noexcept {
                                                read.ExecuteIfBound(blend);
                                                return Result<void>::Success();
                                            })
                                            .IsOk();
}

Result<void> AnimationBlendEdits::ReadProfileNames(Array<Name>& out) const noexcept {
    out.Clear();
    if (args_.packages == nullptr || skeleton_.IsNull()) {
        return Result<void>::Success();
    }

    return animation_blend_edits::ReadOpen<Skeleton>(
        *args_.packages, skeleton_, [&](const Skeleton& skeleton) noexcept {
            for (const BoneBlendProfile& profile : skeleton.blendProfiles) {
                if (auto added = out.TryPushBack(profile.name); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

// ---- 편집 ----

ErrorCode AnimationBlendEdits::Fail(StringView title, ErrorCode error,
                                    const Text& reason) noexcept {
    Log::Warning(LogEditorAnimation, "{Action} failed: {Error}", title, ErrorCodeName(error));
    args_.onFailed.ExecuteIfBound(reason);
    return error;
}

ErrorCode AnimationBlendEdits::Fail(StringView title, ErrorCode error) noexcept {
    return Fail(title, error, AnimationBlendEditErrorText(error));
}

Result<void> AnimationBlendEdits::Write(StringView title, AnimationBlendDraft& draft) noexcept {
    using namespace animation_blend_edits;
    if (auto finished = draft.Finish(); !finished) {
        return finished;
    }

    if (IsSame(draft, read_)) {
        return Result<void>::Success();
    }

    EditorPackageSet& packages = *args_.packages;
    Array<ObjectHandle> clips(allocator_);
    for (const AnimationBlendDraftClip& clip : draft.Clips()) {
        ObjectHandle handle;
        if (!clip.asset.IsNull()) {
            const EditorPackageInfo* const info = packages.Find(clip.asset);
            const auto found =
                info != nullptr
                    ? packages.Registry().FindChild(packages.Access(), info->package, StringView())
                    : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            handle = found.Value();
        }

        if (auto added = clips.TryPushBack(handle); !added) {
            return added;
        }
    }

    const ObjectHandle blend = args_.blend;
    const auto write = RecordedWrite::CreateLambda([&]() noexcept {
        return WriteObject<AnimationBlend>(
            packages.Registry(), packages.Access(), blend, [&](AnimationBlend& target) noexcept {
                if (auto axes = Replace(target.axes, draft.Axes()); !axes) {
                    return axes;
                }

                if (auto samples = Replace(target.samples, draft.Samples()); !samples) {
                    return samples;
                }

                return packages.Registry().AssignReferences(packages.Access(), blend, target.clips,
                                                            clips.View());
            });
    });
    return EditRecorded(args_.document->History(), packages, title,
                        Span<const ObjectHandle>(&blend, 1), write);
}

Result<void> AnimationBlendEdits::BeginDraft(AnimationBlendDraft& out) noexcept {
    if (isEditing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    // 다른 곳에서 바꾼 값을 옛 값으로 덮지 않게 먼저 다시 읽는다.
    (void)Revision();
    return CopyRead(out);
}

Result<void> AnimationBlendEdits::TryEdit(const AnimationBlendDraftEdit& edit) noexcept {
    AnimationBlendDraft draft(allocator_);
    auto done = BeginDraft(draft);
    done = done ? edit.Execute(draft) : Move(done);
    return done ? draft.Finish() : Move(done);
}

Result<void> AnimationBlendEdits::Edit(StringView title,
                                       const AnimationBlendDraftEdit& edit) noexcept {
    AnimationBlendDraft draft(allocator_);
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

Result<void> AnimationBlendEdits::EditAsset(StringView title,
                                            const AnimationBlendAssetEdit& edit) noexcept {
    if (isEditing_ || !CanEdit()) {
        return Result<void>::Failure(
            Fail(title, isEditing_ ? ErrorCode::Busy : ErrorCode::PermissionDenied));
    }

    EditorPackageSet& packages = *args_.packages;
    const ObjectHandle blend = args_.blend;
    const auto write = RecordedWrite::CreateLambda([&]() noexcept {
        return WriteObject<AnimationBlend>(
            packages.Registry(), packages.Access(), blend,
            [&](AnimationBlend& target) noexcept { return edit.Execute(target); });
    });
    if (auto written = EditRecorded(args_.document->History(), packages, title,
                                    Span<const ObjectHandle>(&blend, 1), write);
        !written) {
        return Result<void>::Failure(Fail(title, written.Error()));
    }

    // 부른 쪽이 바로 새 값을 본다.
    (void)Revision();
    return Result<void>::Success();
}

Result<void> AnimationBlendEdits::ReplaceClip(uint32 sample, AssetId clip) noexcept {
    using namespace animation_blend_edits;
    if (isEditing_ || !CanEdit()) {
        return Result<void>::Failure(
            Fail(ReplaceClipTitle, isEditing_ ? ErrorCode::Busy : ErrorCode::PermissionDenied));
    }

    const auto value = OpenForSample(ReplaceClipTitle, clip, Text(ClipGoneText));
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return Edit(ReplaceClipTitle,
                AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
                    return draft.ReplaceClip(sample, value.Value());
                }));
}

Result<void> AnimationBlendEdits::RemoveSample(StringView title, uint32 sample) noexcept {
    return Edit(
        title, AnimationBlendDraftEdit::CreateLambda([sample](AnimationBlendDraft& draft) noexcept {
            return draft.RemoveSamples(Span<const uint32>(&sample, 1));
        }));
}

Result<void> AnimationBlendEdits::CopySample(uint32 sample, String& out) const noexcept {
    const AssetId clip = SampleClip(sample);
    if (clip.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder text(allocator_);
    if (auto written = WriteAnimationBlendSampleText({clip, Samples()[sample]}, text); !written) {
        return written;
    }

    return out.TryAssign(text.View());
}

Result<ObjectHandle> AnimationBlendEdits::OpenClip(AssetId clip) noexcept {
    if (args_.packages == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotReady);
    }

    return OpenAssetObject(*args_.packages, clip);
}

Result<AnimationBlendDraftClip> AnimationBlendEdits::OpenForSample(StringView title, AssetId clip,
                                                                   const Text& missing) noexcept {
    using namespace animation_blend_edits;
    using Opened = Result<AnimationBlendDraftClip>;
    const auto handle = OpenClip(clip);
    if (!handle) {
        return Opened::Failure(Fail(title, handle.Error(),
                                    handle.Error() == ErrorCode::NotFound
                                        ? missing.Clone()
                                        : AnimationBlendClipNotOpenedText()));
    }

    AnimationBlendDraftClip value;
    if (const auto problem = ReadClip(handle.Value(), value);
        problem != AnimationBlendClipProblem::None) {
        return Opened::Failure(
            Fail(title, ErrorCode::InvalidArgument, AnimationBlendClipProblemText(problem)));
    }

    return Opened::Success(value);
}

Result<uint32> AnimationBlendEdits::PasteSample(StringView text, Vec2 position) noexcept {
    using namespace animation_blend_edits;
    using Pasted = Result<uint32>;
    if (isEditing_) {
        return Pasted::Failure(Fail(PasteTitle, ErrorCode::Busy));
    }

    // 고칠 수 없으면 클립을 열지 않는다.
    if (!CanEdit()) {
        return Pasted::Failure(Fail(PasteTitle, ErrorCode::PermissionDenied));
    }

    const auto copied = ReadAnimationBlendSampleText(text, allocator_);
    if (!copied) {
        return Pasted::Failure(
            Fail(PasteTitle, copied.Error(), CopiedTextErrorText(copied.Error())));
    }

    const auto clip = OpenForSample(PasteTitle, copied.Value().clip, Text(MissingClipText));
    if (!clip) {
        return Pasted::Failure(clip.Error());
    }

    AnimationBlendSample sample = copied.Value().value;
    sample.position = position;
    uint32 number = 0;
    const auto done = Edit(
        PasteTitle, AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            const auto added = draft.AddSample(sample, clip.Value());
            number = added ? added.Value() : 0;
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }));
    return done ? Pasted::Success(number) : Pasted::Failure(done.Error());
}

// ---- AnimationBlendGridSource ----

uint64 AnimationBlendEdits::Revision() noexcept {
    if (args_.packages == nullptr) {
        return revision_;
    }

    if (const AssetIndex* const index = args_.packages->Index();
        index != nullptr && index->Revision() != indexRevision_) {
        indexRevision_ = index->Revision();
        ++revision_;
    }

    if (HasChanged()) {
        Reload();
    }

    return revision_;
}

Span<const AnimationBlendAxis> AnimationBlendEdits::Axes() const noexcept {
    return Current().Axes();
}

Span<const AnimationBlendSample> AnimationBlendEdits::Samples() const noexcept {
    return Current().Samples();
}

bool AnimationBlendEdits::HasPlacementIssue() const noexcept {
    for (const AnimationBlendDiagnostic& issue : issues_) {
        if (animation_blend_edits::IsPlacementIssue(issue.issue)) {
            return true;
        }
    }

    // 읽지 못한 에셋은 문제도 비어 있다.
    return read_.Samples().IsEmpty();
}

Text AnimationBlendEdits::NameText(Name name) const noexcept {
    NamePool* const names =
        args_.packages != nullptr ? args_.packages->Registry().Names() : nullptr;
    if (names == nullptr || name.IsNone()) {
        return Text();
    }

    const auto acquired = names->Acquire(name);
    return acquired ? Text::FromValue(acquired.Value().View()) : Text();
}

Text AnimationBlendEdits::AxisName(uint32 axis) const noexcept {
    const Span<const AnimationBlendAxis> axes = Axes();
    return axis < axes.Size() ? NameText(axes[axis].name) : Text();
}

Text AnimationBlendEdits::SampleName(uint32 sample) const noexcept {
    const AssetId clip = SampleClip(sample);
    if (args_.packages == nullptr || clip.IsNull()) {
        return Text();
    }

    // 아직 저장하지 않은 클립은 색인에 없다.
    StringView path;
    const AssetIndex* const index = args_.packages->Index();
    if (const auto entry = index != nullptr
                               ? index->FindById(clip)
                               : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
        entry) {
        path = entry.Value()->path.View();
    } else if (const EditorPackageInfo* const info = args_.packages->Find(clip); info != nullptr) {
        path = info->logicalPath.View();
    }

    const auto parsed = ParseLogicalPath(allocator_, path);
    return parsed ? Text::FromValue(parsed.Value().Name()) : Text();
}

Text AnimationBlendEdits::SampleIssue(uint32 sample) const noexcept {
    const Span<const AnimationBlendSample> samples = Samples();
    if (sample >= samples.Size()) {
        return Text();
    }

    // 같은 클립이 두 번 든 에셋에서는 앞의 것에만 문제가 있다.
    uint32 clip = samples[sample].clip;
    const AssetId asset = SampleClip(sample);
    for (uint32 index = 0; !asset.IsNull() && index < clip; ++index) {
        if (Current().Clips()[index].asset == asset) {
            clip = index;
        }
    }

    for (const AnimationBlendDiagnostic& issue : issues_) {
        if ((animation_blend_edits::IsSampleIssue(issue.issue) && issue.index == sample) ||
            (animation_blend_edits::IsClipIssue(issue.issue) && issue.index == clip)) {
            return AnimationBlendIssueText(issue);
        }
    }

    return Text();
}

Optional<uint32>
AnimationBlendEdits::IssueSample(const AnimationBlendDiagnostic& issue) const noexcept {
    const Span<const AnimationBlendSample> samples = Samples();
    if (animation_blend_edits::IsSampleIssue(issue.issue)) {
        return issue.index < samples.Size() ? Optional<uint32>(issue.index) : Optional<uint32>();
    }

    for (uint32 index = 0;
         animation_blend_edits::IsClipIssue(issue.issue) && index < samples.Size(); ++index) {
        if (samples[index].clip == issue.index) {
            return Optional<uint32>(index);
        }
    }

    return {};
}

Optional<int32> AnimationBlendEdits::SampleFrame(uint32 sample) const noexcept {
    const Span<const AnimationBlendSample> samples = Samples();
    if (sample >= samples.Size() || !samples[sample].useSingleFrame ||
        samples[sample].clip >= frameRates_.Size() ||
        !math::IsFinite(samples[sample].singleFrameTime)) {
        return {};
    }

    const double frame =
        static_cast<double>(samples[sample].singleFrameTime) * frameRates_[samples[sample].clip];
    return Optional<int32>(
        static_cast<int32>(math::Clamp(math::Floor(frame + 0.5), -animation_blend_edits::LastFrame,
                                       animation_blend_edits::LastFrame)));
}

bool AnimationBlendEdits::BeginEdit(const Text& label) noexcept {
    if (isEditing_) {
        return false;
    }

    // 묶음을 열기 전에 바뀐 값 때문에 옮긴 자리를 버리지 않게 먼저 다시 읽는다.
    (void)Revision();
    label_ = label.Clone();
    isEditing_ = true;
    hasMoved_ = false;
    return true;
}

Result<void> AnimationBlendEdits::MoveSample(const AnimationBlendSampleMove& move) noexcept {
    ROCKS_ASSERT(isEditing_);
    AnimationBlendDraft next(allocator_);
    auto done = CopyRead(next);
    done = done ? next.MoveSamples(Span<const AnimationBlendSampleMove>(&move, 1)) : Move(done);
    if (done) {
        moved_ = Move(next);
        hasMoved_ = true;
        ++revision_;
    }

    return done;
}

void AnimationBlendEdits::EndEdit(bool apply) noexcept {
    ROCKS_ASSERT(isEditing_);
    // 그사이 에셋이 바뀌었으면 옮긴 자리는 옛 값에서 만든 것이라 버린다.
    (void)Revision();
    isEditing_ = false;
    const bool writes = apply && hasMoved_;
    hasMoved_ = false;
    ++revision_;
    if (!writes) {
        return;
    }

    const StringView pattern = label_.SourcePattern();
    const StringView title = pattern.IsEmpty() ? animation_blend_edits::MoveTitle : pattern;
    if (!CanEdit()) {
        (void)Fail(title, ErrorCode::PermissionDenied);
    } else if (auto written = Write(title, moved_); !written) {
        (void)Fail(title, written.Error());
    }

    // 부른 쪽이 바로 새 값을 본다.
    (void)Revision();
}

} // namespace rocks::editor
