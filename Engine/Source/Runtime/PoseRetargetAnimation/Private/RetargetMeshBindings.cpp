#include "RetargetMeshBindings.h"

#include "PoseRetargetAnimationLog.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <IkRigAnimation/SkeletonHierarchy.h>
#include <PoseRetarget/RetargetBindIssue.h>

namespace rocks {

namespace {

void WarnIssues(const RetargetBinding& binding, NamePool* names) noexcept {
    const StringView retarget = binding.Template().name.View();
    for (const RetargetBindIssue& issue : binding.Issues()) {
        auto name = names != nullptr ? names->Acquire(issue.name)
                                     : Result<NameLease>::Failure(ErrorCode::NotFound);
        const StringView text = name ? name.Value().View() : StringView("?");
        const char* const problem = DescribeRetargetBindIssue(issue.kind);
        if (issue.step == RetargetBindIssue::NoStep) {
            Log::Warning(LogPoseRetargetAnimation, "The retarget {Retarget}: {Problem} ({Name})",
                         retarget, problem, text);
        } else {
            Log::Warning(LogPoseRetargetAnimation,
                         "The retarget {Retarget}, step {Step}: {Problem} ({Name})", retarget,
                         issue.step, problem, text);
        }
    }
}

} // namespace

Result<SharedPtr<const RetargetBinding>>
RetargetMeshBindings::Find(const SharedPtr<const RetargetTemplate>& retarget,
                           const SharedPtr<const SkinnedMeshShared>& source,
                           const PoseSkeleton& target) noexcept {
    using Found = Result<SharedPtr<const RetargetBinding>>;
    platform::LockGuard guard(lock_);
    auto opened = Open(source);
    if (!opened) {
        return Found::Failure(opened.Error());
    }

    SkeletonHierarchy sourceBones(allocator_);
    if (auto filled = sourceBones.Fill(source->bones); !filled) {
        return Found::Failure(filled.Error());
    }

    SkeletonHierarchy targetBones(allocator_);
    if (auto filled = targetBones.Fill(target); !filled) {
        return Found::Failure(filled.Error());
    }

    RetargetBindingSet& bindings = *opened.Value();
    const usize before = bindings.KeptCount();
    auto found = bindings.Find(
        retarget, {.source = sourceBones.Input(), .target = targetBones.Input(), .siblings = {}});
    // 상한까지 찬 뒤에 만든 것은 같은 메시 짝의 다른 프로필이라 이미 알린 것이 대부분이다.
    if (found && bindings.KeptCount() != before) {
        WarnIssues(*found.Value(), source->names);
    }

    return found;
}

Result<RetargetBindingSet*>
RetargetMeshBindings::Open(const SharedPtr<const SkinnedMeshShared>& mesh) noexcept {
    using Opened = Result<RetargetBindingSet*>;
    for (usize index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].mesh.Get() != mesh.Get()) {
            continue;
        }

        Source found = Move(sources_[index]);
        (void)sources_.TryRemoveAt(index);
        RetargetBindingSet* const bindings = found.bindings.Get();
        // 방금 뺀 자리라 할당하지 않는다.
        (void)sources_.TryPushBack(Move(found));
        return Opened::Success(bindings);
    }

    auto made = UniquePtr<RetargetBindingSet>::TryMake(allocator_, allocator_);
    if (!made) {
        return Opened::Failure(made.Error());
    }

    if (sources_.Size() == MaxMeshes) {
        (void)sources_.TryRemoveAt(0);
    }

    RetargetBindingSet* const bindings = made.Value().Get();
    auto added = sources_.TryPushBack(Source{mesh, Move(made.Value())});
    return added ? Opened::Success(bindings) : Opened::Failure(added.Error());
}

} // namespace rocks
