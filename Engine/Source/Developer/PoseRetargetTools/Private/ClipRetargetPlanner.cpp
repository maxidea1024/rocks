#include "ClipRetargetPlanner.h"

#include "AssetAccess.h"
#include "ClipTarget.h"
#include "LoadedClip.h"
#include "OpenedPackages.h"
#include "PlanRig.h"
#include "RetargetSourcePose.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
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

    // 읽는 동안 기준 클립의 줄이 뒤에 는다.
    for (usize index = 0; step && index < plan_.items.Size(); ++index) {
        step = ReadItem(index);
    }

    Array<String> keys(*allocator_);
    for (usize index = 0; step && index < plan_.items.Size(); ++index) {
        String key(*allocator_);
        step = PlaceTarget(plan_.items[index], key);
        if (step) {
            step = keys.TryPushBack(Move(key));
        }
    }

    if (step) {
        step = MarkSameTargets(keys.View());
    }

    if (step) {
        step = SortByBase();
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

ClipRetargetItem* ClipRetargetPlanner::FindItem(AssetId source) noexcept {
    const usize* const row = rows_.Find(source);
    return row != nullptr ? &plan_.items[*row] : nullptr;
}

Result<void> ClipRetargetPlanner::ReadItem(usize index) noexcept {
    ClipRetargetItem& item = plan_.items[index];
    if (auto entry = service_->Index().FindById(item.source); entry) {
        if (auto named = item.sourcePath.TryAssign(entry.Value()->path.View()); !named) {
            return named;
        }

        if (entry.Value()->type != GeneratedType<AnimationClip>::Id()) {
            item.issue = ClipRetargetIssue::UnsupportedType;
            return Result<void>::Success();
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

    return ReadClip(index);
}

Result<void> ClipRetargetPlanner::ReadClip(usize index) noexcept {
    EditorPackageSet& set = service_->Packages();
    ClipRetargetItem& item = plan_.items[index];
    auto asset = OpenAsset(set, item.source, GeneratedType<AnimationClip>::Id(), &item.diagnostic);
    if (!asset) {
        return NoteFailure(item,
                           asset.Error() == ErrorCode::TypeMismatch
                               ? ClipRetargetIssue::UnsupportedType
                               : ClipRetargetIssue::Unreadable,
                           asset.Error());
    }

    ObjectHandle skeleton;
    auto read =
        ReadAsset<AnimationClip>(set, asset.Value(), [&](const AnimationClip& clip) noexcept {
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
    auto base = ReadBaseClip(set, asset.Value(), isMissing);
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
        request_->folder.IsEmpty() ? source.Value().Directory() : request_->folder;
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

    auto target =
        CheckClipTarget(*service_, path.Value(), request_->overwrites, assets_.targetSkeleton);
    if (!target) {
        return NoteFailure(item, ClipRetargetIssue::PathTaken, target.Error());
    }

    item.issue = target.Value().issue;
    item.diagnostic = target.Value().diagnostic;
    if (rows_.Contains(target.Value().existing)) {
        item.issue = ClipRetargetIssue::IsSource;
    } else if (item.issue == ClipRetargetIssue::None) {
        item.target = target.Value().existing;
        item.overwrites = !item.target.IsNull();
    } else if (item.isAdded && (item.issue == ClipRetargetIssue::AlreadyExists ||
                                item.issue == ClipRetargetIssue::Imported)) {
        return ReuseBase(item, target.Value().existing);
    }

    return Result<void>::Success();
}

Result<void> ClipRetargetPlanner::ReuseBase(ClipRetargetItem& item, AssetId existing) noexcept {
    auto uses =
        UsesSkeleton(service_->Packages(), existing, assets_.targetSkeleton, &item.diagnostic);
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

Result<void> ClipRetargetPlanner::SortByBase() noexcept {
    // 기준 클립을 따라 올라간 걸음의 수가 작은 줄이 앞이다. 걸음이 줄의 수를 넘으면 서로 가리킨다.
    const usize count = plan_.items.Size();
    Array<usize> depths(*allocator_);
    if (auto sized = depths.TryResize(count); !sized) {
        return sized;
    }

    // 고른 줄과, 만들 줄이 기준으로 쓰는 줄만 남긴다.
    Array<bool> isNeeded(*allocator_);
    if (auto sized = isNeeded.TryResize(count); !sized) {
        return sized;
    }

    usize deepest = 0;
    for (usize index = 0; index < count; ++index) {
        ClipRetargetItem& item = plan_.items[index];
        const ClipRetargetItem* at = &item;
        const bool isMade = !item.isAdded && item.issue == ClipRetargetIssue::None;
        isNeeded[index] = isNeeded[index] || !item.isAdded;
        usize depth = 0;
        bool returns = false;
        while (depth <= count && !at->baseClip.IsNull() && !(at->baseClip == at->source)) {
            at = FindItem(at->baseClip);
            returns = returns || at == &item;
            if (isMade) {
                isNeeded[*rows_.Find(at->source)] = true;
            }

            ++depth;
        }

        const bool isEndless = depth > count;
        if (isEndless && item.issue == ClipRetargetIssue::None) {
            item.issue =
                returns ? ClipRetargetIssue::BaseClipCycle : ClipRetargetIssue::DependencyFailed;
        }

        depths[index] = isEndless ? 0 : depth;
        deepest = math::Max(deepest, depths[index]);
    }

    Array<ClipRetargetItem> sorted(*allocator_);
    if (auto reserved = sorted.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize depth = 0; depth <= deepest; ++depth) {
        for (usize index = 0; index < count; ++index) {
            if (depths[index] != depth || !isNeeded[index]) {
                continue;
            }

            ClipRetargetItem& item = plan_.items[index];
            const usize* const base = rows_.Find(item.baseClip);
            // 깊이가 작은 기준 클립은 이미 옮겨졌고 rows_가 새 자리를 가리킨다.
            if (depth != 0 && item.issue == ClipRetargetIssue::None && base != nullptr &&
                sorted[*base].issue != ClipRetargetIssue::None) {
                item.issue = ClipRetargetIssue::DependencyFailed;
            }

            *rows_.Find(item.source) = sorted.Size();
            (void)sorted.TryPushBack(Move(item));
        }
    }

    plan_.items = Move(sorted);
    return Result<void>::Success();
}

} // namespace rocks::clip_retarget
