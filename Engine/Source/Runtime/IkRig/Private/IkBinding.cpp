#include "IkBinding.h"

namespace rocks::ik_detail {

int32 FindMovableBone(const IkBindContext& context, Name name, IkBindReport& report) noexcept {
    const int32 bone = context.hierarchy.FindBone(name);
    if (bone < 0) {
        report = {IkBindIssue::MissingBone, name};
        return -1;
    }

    if (context.hierarchy.IsVirtual(static_cast<uint32>(bone))) {
        report = {IkBindIssue::VirtualBone, name};
        return -1;
    }

    if (!context.hierarchy.IsEvaluated(static_cast<uint32>(bone))) {
        report = {IkBindIssue::BoneNotEvaluated, name};
        return -1;
    }

    return bone;
}

int32 FindGoal(const IkBindContext& context, Name name, IkBindReport& report) noexcept {
    for (usize index = 0; index < context.goals.Size() && name != Name{}; ++index) {
        if (context.goals[index].goal != name) {
            continue;
        }

        // 계산하지 않는 본은 기준 pose에 머물러 있어 목표와 섞거나 견줄 수 없다.
        if (!context.hierarchy.IsEvaluated(context.goals[index].bone)) {
            report = {IkBindIssue::BoneNotEvaluated, name};
            return -1;
        }

        return static_cast<int32>(index);
    }

    report = {IkBindIssue::MissingGoal, name};
    return -1;
}

Result<bool> GatherChain(const IkBindContext& context, Name start, Name end, usize minimumBones,
                         Array<uint32>& out, IkBindReport& report) noexcept {
    out.Clear();
    const int32 first = FindMovableBone(context, start, report);
    const int32 last = first < 0 ? -1 : FindMovableBone(context, end, report);
    if (last < 0) {
        return Result<bool>::Success(false);
    }

    const IkHierarchy& hierarchy = context.hierarchy;
    if (!hierarchy.IsAncestorOrSelf(static_cast<uint32>(first), static_cast<uint32>(last))) {
        report = {IkBindIssue::NotAnAncestor, start};
        return Result<bool>::Success(false);
    }

    usize count = 1;
    for (int32 bone = last; bone != first;
         bone = hierarchy.ParentIndex(static_cast<uint32>(bone))) {
        ++count;
    }

    if (count < minimumBones) {
        report = {IkBindIssue::ChainTooShort, end};
        return Result<bool>::Success(false);
    }

    if (auto sized = out.TryResize(count); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    int32 bone = last;
    for (usize link = count; link-- > 0;) {
        out[link] = static_cast<uint32>(bone);
        bone = hierarchy.ParentIndex(static_cast<uint32>(bone));
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::ik_detail
