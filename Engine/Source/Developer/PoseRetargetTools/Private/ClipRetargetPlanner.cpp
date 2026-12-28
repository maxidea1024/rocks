#include "ClipRetargetPlanner.h"

#include "AssetAccess.h"
#include "ClipTarget.h"
#include "CompositionClips.h"
#include "LoadedClip.h"
#include "OpenedPackages.h"
#include "PlanOrder.h"
#include "PlanRig.h"
#include "RetargetSourcePose.h"
#include "SkeletonEdit.h"
#include "SkeletonSlots.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks::clip_retarget {

namespace {

// 메모리가 모자란 것은 에셋의 잘못이 아니므로 줄에 적지 않고 계획을 멈춘다.
Result<void> NoteFailure(ClipRetargetItem& item, ClipRetargetIssue issue,
                         ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    item.issue = issue;
    item.diagnostic.error = error;
    return Result<void>::Success();
}

// 끝에 /가 붙어도 같은 폴더다.
StringView TrimFolder(StringView folder) noexcept {
    return folder.EndsWith("/") ? StringView(folder.Data(), folder.ByteCount() - 1) : folder;
}

} // namespace

ClipRetargetPlanner::ClipRetargetPlanner(AssetService& service, const ClipRetargetRequest& request,
                                         Allocator& allocator) noexcept
    : service_(&service), request_(&request), allocator_(&allocator), plan_(allocator),
      rows_(allocator) {
}

Result<void> ClipRetargetPlanner::Run(ClipRetargetPlan& out, AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = service_->Packages();
    OpenedPackages opened(set, *allocator_);
    auto step = opened.Begin();
    if (step) {
        step = CopySettings();
    }

    if (step) {
        step = assets_.Open(set, plan_.retarget, plan_.sourceMesh, plan_.targetMesh, failure);
    }

    if (step) {
        step = FindSourcePose(failure);
    }

    if (step) {
        step = CheckRig(failure);
    }

    for (usize index = 0; step && index < request_->assets.Size(); ++index) {
        step = AddItem(request_->assets[index], false);
    }

    // 읽는 동안 그 에셋이 쓰는 클립의 줄이 뒤에 는다.
    for (usize index = 0; step && index < plan_.items.Size(); ++index) {
        step = ReadItem(index);
    }

    Array<String> keys(*allocator_);
    for (usize index = 0; step && index < plan_.items.Size(); ++index) {
        String key(*allocator_);
        step = PlaceTarget(plan_.items[index], key);
        // 만들지 않을 줄은 자리를 다투지 않는다.
        if (plan_.items[index].issue != ClipRetargetIssue::None) {
            key.Clear();
        }

        if (step) {
            step = keys.TryPushBack(Move(key));
        }
    }

    if (step) {
        step = MarkSameTargets(keys.View());
    }

    if (step) {
        step = OrderPlanItems(plan_.items, *allocator_);
    }

    if (step) {
        step = CollectNewSlots(failure);
    }

    if (step) {
        out = Move(plan_);
    }

    return step;
}

Result<void> ClipRetargetPlanner::CopySettings() noexcept {
    plan_.retarget = request_->retarget;
    plan_.sourceMesh = request_->sourceMesh;
    plan_.targetMesh = request_->targetMesh;
    plan_.usesDefaultProfiles = request_->usesDefaultProfiles;
    plan_.keepsOnlyMovedBones = request_->keepsOnlyMovedBones;
    if (auto copied = plan_.profiles.TryAppend(request_->profiles); !copied) {
        return copied;
    }

    return plan_.gameValues.TryAppend(request_->gameValues);
}

Result<void> ClipRetargetPlanner::FindSourcePose(AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = service_->Packages();
    RetargetSourcePose pose(*allocator_);
    if (auto found = FindRetargetSourcePose(set, assets_, plan_.targetMesh, pose); !found) {
        return found;
    }

    plan_.retargetSource = pose.name;
    plan_.addsRetargetSource = pose.isNew;
    return pose.isNew ? CheckSkeletonWritable(set, assets_.targetSkeletonId, failure)
                      : Result<void>::Success();
}

Result<void> ClipRetargetPlanner::CheckRig(AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = service_->Packages();
    auto rig = BuildPlanRig(set, assets_, plan_, true, *allocator_, failure);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    const ClipRetargetRig& made = *rig.Value();
    if (auto copied = plan_.bindIssues.TryAppend(made.Binding()->Issues()); !copied) {
        return copied;
    }

    return WarnBindIssues(set, made, plan_.retarget);
}

Result<void> ClipRetargetPlanner::AddItem(AssetId source, bool isAdded) noexcept {
    if (rows_.Contains(source)) {
        return Result<void>::Success();
    }

    ClipRetargetItem item(*allocator_);
    item.source = source;
    item.isAdded = isAdded;
    if (auto added = rows_.Insert(source, plan_.items.Size()); !added) {
        return Result<void>::Failure(added.Error());
    }

    return plan_.items.TryPushBack(Move(item));
}

Result<void> ClipRetargetPlanner::ReadItem(usize index) noexcept {
    ClipRetargetItem& item = plan_.items[index];
    if (auto entry = service_->Index().FindById(item.source); entry) {
        if (auto named = item.sourcePath.TryAssign(entry.Value()->path.View()); !named) {
            return named;
        }

        if (entry.Value()->type != RetargetAssetType(ClipRetargetKind::Clip) &&
            entry.Value()->type != RetargetAssetType(ClipRetargetKind::Composition)) {
            item.issue = ClipRetargetIssue::UnsupportedType;
            return Result<void>::Success();
        }

        // 열지 못해도 무엇이었는지는 안다.
        if (entry.Value()->type == RetargetAssetType(ClipRetargetKind::Composition)) {
            item.kind = ClipRetargetKind::Composition;
        }
    } else if (const EditorPackageInfo* info = service_->Packages().Find(item.source);
               info != nullptr) {
        // 아직 저장하지 않은 새 에셋이다.
        if (auto named = item.sourcePath.TryAssign(info->logicalPath.View()); !named) {
            return named;
        }
    } else {
        return NoteFailure(item,
                           entry.Error() == ErrorCode::NotFound ? ClipRetargetIssue::NotFound
                                                                : ClipRetargetIssue::Unreadable,
                           entry.Error());
    }

    OpenedPackages opened(service_->Packages(), *allocator_);
    if (auto begun = opened.Begin(); !begun) {
        return begun;
    }

    TypeId type;
    auto asset = OpenAnyAsset(service_->Packages(), item.source, type, &item.diagnostic);
    if (!asset) {
        return NoteFailure(item, ClipRetargetIssue::Unreadable, asset.Error());
    }

    if (type == RetargetAssetType(ClipRetargetKind::Clip)) {
        return ReadClip(index, asset.Value());
    }

    if (type == RetargetAssetType(ClipRetargetKind::Composition)) {
        return ReadComposition(index, asset.Value());
    }

    item.issue = ClipRetargetIssue::UnsupportedType;
    return Result<void>::Success();
}

Result<void> ClipRetargetPlanner::ReadClip(usize index, ObjectHandle asset) noexcept {
    EditorPackageSet& set = service_->Packages();
    ClipRetargetItem& item = plan_.items[index];
    ObjectHandle skeleton;
    auto read = ReadAsset<AnimationClip>(set, asset, [&](const AnimationClip& clip) noexcept {
        skeleton = clip.skeleton.Handle();
        return Result<void>::Success();
    });
    if (!read) {
        return NoteFailure(item, ClipRetargetIssue::Unreadable, read.Error());
    }

    if (skeleton != assets_.sourceSkeleton) {
        item.issue = ClipRetargetIssue::OtherSkeleton;
        return Result<void>::Success();
    }

    bool isMissing = false;
    auto base = ReadBaseClip(set, asset, isMissing);
    if (!base) {
        return NoteFailure(item, ClipRetargetIssue::Unreadable, base.Error());
    }

    if (isMissing) {
        item.issue = ClipRetargetIssue::DependencyFailed;
        return Result<void>::Success();
    }

    // AddItem이 줄의 배열을 늘리므로 item은 그 앞에서만 쓴다.
    item.baseClip = base.Value();
    return item.baseClip.IsNull() ? Result<void>::Success() : AddItem(base.Value(), true);
}

Result<void> ClipRetargetPlanner::ReadComposition(usize index, ObjectHandle asset) noexcept {
    ClipRetargetItem& item = plan_.items[index];
    item.kind = ClipRetargetKind::Composition;
    CompositionClips clips(*allocator_);
    if (auto read = ReadCompositionClips(service_->Packages(), asset, clips); !read) {
        return NoteFailure(item, ClipRetargetIssue::Unreadable, read.Error());
    }

    if (clips.skeleton != assets_.sourceSkeleton) {
        item.issue = ClipRetargetIssue::OtherSkeleton;
        return Result<void>::Success();
    }

    item.issue = FindCopyIssue(service_->Packages(), item.source, item.diagnostic);
    if (item.issue != ClipRetargetIssue::None) {
        return Result<void>::Success();
    }

    if (clips.isMissing) {
        item.issue = ClipRetargetIssue::DependencyFailed;
        return Result<void>::Success();
    }

    // AddItem이 줄의 배열을 늘리므로 item은 그 앞에서만 쓴다.
    auto step = item.clips.TryAppend(clips.ids.View());
    for (usize clip = 0; step && clip < clips.ids.Size(); ++clip) {
        step = AddItem(clips.ids[clip], true);
    }

    return step;
}

Result<void> ClipRetargetPlanner::CollectNewSlots(AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = service_->Packages();
    for (ClipRetargetItem& item : plan_.items) {
        if (item.kind != ClipRetargetKind::Composition || item.issue != ClipRetargetIssue::None) {
            continue;
        }

        OpenedPackages opened(set, *allocator_);
        if (auto begun = opened.Begin(); !begun) {
            return begun;
        }

        auto asset = OpenAsset(set, item.source, RetargetAssetType(item.kind), &item.diagnostic);
        auto found = asset ? FindMissingSlots(set, assets_, asset.Value(), plan_.newSlots)
                           : Result<void>::Failure(asset.Error());
        if (!found) {
            if (auto noted = NoteFailure(item, ClipRetargetIssue::Unreadable, found.Error());
                !noted) {
                return noted;
            }
        }
    }

    return plan_.newSlots.IsEmpty() ? Result<void>::Success()
                                    : CheckSkeletonWritable(set, assets_.targetSkeletonId, failure);
}

Result<void> ClipRetargetPlanner::PlaceTarget(ClipRetargetItem& item, String& key) noexcept {
    if (item.issue != ClipRetargetIssue::None) {
        return Result<void>::Success();
    }

    const ProjectLayout& layout = service_->Packages().Layout();
    auto source = layout.ParsePath(item.sourcePath.View());
    if (!source) {
        return NoteFailure(item, ClipRetargetIssue::InvalidPath, source.Error());
    }

    String name(*allocator_);
    if (auto assigned = name.TryAssign(source.Value().Name()); !assigned) {
        return assigned;
    }

    if (auto replaced = name.TryReplace(request_->replaceFrom, request_->replaceTo); !replaced) {
        return NoteFailure(item, ClipRetargetIssue::InvalidPath, replaced.Error());
    }

    const StringView folder =
        request_->folder.IsEmpty() ? source.Value().Directory() : TrimFolder(request_->folder);
    const StringView parts[] = {folder, "/", request_->prefix, name.View(), request_->suffix};
    for (const StringView part : parts) {
        if (auto added = item.targetPath.TryAppend(part); !added) {
            return NoteFailure(item, ClipRetargetIssue::InvalidPath, added.Error());
        }
    }

    auto path = layout.ParsePath(item.targetPath.View());
    if (!path) {
        return NoteFailure(item, ClipRetargetIssue::InvalidPath, path.Error());
    }

    auto step = item.targetPath.TryAssign(path.Value().Text());
    if (step) {
        step = key.TryAssign(path.Value().Key());
    }

    OpenedPackages opened(service_->Packages(), *allocator_);
    if (step) {
        step = opened.Begin();
    }

    if (!step) {
        return step;
    }

    auto target = CheckClipTarget(*service_, path.Value(), item.kind, request_->overwrites,
                                  assets_.targetSkeleton);
    if (!target) {
        return NoteFailure(item, ClipRetargetIssue::PathTaken, target.Error());
    }

    item.issue = target.Value().issue;
    item.diagnostic = target.Value().diagnostic;
    if (IsMovedSource(target.Value().existing)) {
        item.issue = ClipRetargetIssue::IsSource;
    } else if (item.issue == ClipRetargetIssue::None) {
        item.target = target.Value().existing;
        item.overwrites = !item.target.IsNull();
    } else if (item.isAdded && (item.issue == ClipRetargetIssue::AlreadyExists ||
                                item.issue == ClipRetargetIssue::Imported)) {
        return ReuseClip(item, target.Value().existing);
    }

    return Result<void>::Success();
}

bool ClipRetargetPlanner::IsMovedSource(AssetId asset) const noexcept {
    // 폴더를 다시 옮기면 앞서 만든 에셋도 줄에 있다. 뼈대가 다르므로 옮기지 않는다.
    const usize* const row = asset.IsNull() ? nullptr : rows_.Find(asset);
    return row != nullptr && plan_.items[*row].issue != ClipRetargetIssue::OtherSkeleton;
}

Result<void> ClipRetargetPlanner::ReuseClip(ClipRetargetItem& item, AssetId existing) noexcept {
    auto uses = UsesSkeleton(service_->Packages(), existing, ClipRetargetKind::Clip,
                             assets_.targetSkeleton, &item.diagnostic);
    if (!uses) {
        return NoteFailure(item, ClipRetargetIssue::Unreadable, uses.Error());
    }

    if (!uses.Value()) {
        item.issue = ClipRetargetIssue::TargetSkeleton;
        return Result<void>::Success();
    }

    item.state = ClipRetargetState::Reused;
    item.issue = ClipRetargetIssue::None;
    item.target = existing;
    // 만들지 않으므로 그 기준 클립도 필요 없다.
    item.baseClip = AssetId{};
    return Result<void>::Success();
}

Result<void> ClipRetargetPlanner::MarkSameTargets(Span<const String> keys) noexcept {
    HashMap<StringView, usize> first(*allocator_);
    for (usize index = 0; index < keys.Size(); ++index) {
        if (keys[index].IsEmpty()) {
            continue;
        }

        auto found = first.FindOrAdd(keys[index].View(), index);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        const usize other = *found.Value().value;
        for (const usize row : {other, index}) {
            if (other != index && plan_.items[row].issue == ClipRetargetIssue::None) {
                plan_.items[row].issue = ClipRetargetIssue::SameTarget;
                plan_.items[row].state = ClipRetargetState::Planned;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::clip_retarget
