#include "RigElementBuild.h"

#include "RigNameText.h"
#include "RigParentAccess.h"

#include <Base/NumericLimits.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::rig_nodes {

namespace {

// 이름을 이만큼 찾을 때마다 명령 하나로 센다.
constexpr uint64 ProbesPerInstruction = 16;

} // namespace

bool ReadBuildParent(RigNodeContext& context, const RigValueView& value, uint32& out) noexcept {
    out = RigHierarchy::NoElement;
    if (value.Get<RigElementRef>().key.name.IsNone()) {
        return true;
    }

    const uint32 found = context.FindElement(value);
    if (found == RigHierarchy::NoElement) {
        return false;
    }

    out = RequireParent(context, found);
    return out != RigHierarchy::NoElement;
}

Name FindFreeName(RigExecutionContext& context, const RigElementKey& wanted) noexcept {
    if (wanted.name.IsNone() || !wanted.name.IsValid()) {
        context.Fail(RigNodeError::InvalidValue, wanted);
        return Name();
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    if (hierarchy.Find(wanted) == RigHierarchy::NoElement) {
        return wanted.name;
    }

    // 이름은 번호를 따로 갖고 있어 글을 만들지 않고 찾는다. 요소의 수보다 많이 겹칠 수 없다.
    RigElementKey candidate = wanted;
    int32 number = 2;
    for (;; ++number) {
        candidate.name.number = static_cast<uint32>(number) + 1;
        if (hierarchy.Find(candidate) == RigHierarchy::NoElement) {
            break;
        }
    }

    const auto text = context.NameText(wanted.name);
    if (!context.Spend(static_cast<uint64>(number) / ProbesPerInstruction)) {
        return Name();
    }

    if (!text) {
        context.Fail(RigNodeError::InvalidValue, wanted);
        return Name();
    }

    StringBuilder<16> suffix(context.Hierarchy().GetAllocator());
    if (!suffix.TryAppendFormat("_{}", number)) {
        context.Fail(RigNodeError::OutOfMemory, wanted);
        return Name();
    }

    RigNameText name;
    name.Append(text.Value().BaseView());
    name.Append(suffix.View());
    return context.MakeName(name.View(), wanted);
}

void ReportBuild(RigNodeContext& context, const RigElementKey& element, ErrorCode error) noexcept {
    RigNodeError reported = RigNodeError::InvalidValue;
    switch (error) {
    case ErrorCode::CycleDetected:
        reported = RigNodeError::ParentCycle;
        break;
    case ErrorCode::CapacityExceeded:
        reported = RigNodeError::LimitExceeded;
        break;
    case ErrorCode::OutOfMemory:
        reported = RigNodeError::OutOfMemory;
        break;
    default:
        break;
    }

    context.Fail(reported, element);
}

} // namespace rocks::rig_nodes
