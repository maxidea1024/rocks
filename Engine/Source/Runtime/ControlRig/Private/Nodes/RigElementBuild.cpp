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

// name을 이 모듈의 이름 둘로 바꾼다. 모듈이 아니면 둘 다 name이다. 거짓이면 알렸다.
bool AddModuleName(RigExecutionContext& context, const RigElementKey& wanted,
                   RigNewName& out) noexcept {
    out = RigNewName{wanted.name, wanted.name};
    const uint32 module = context.Module();
    if (module == RigHierarchy::NoModule) {
        return true;
    }

    if (!context.Spend(2 * NameWorkCost)) {
        return false;
    }

    const auto moduleText = context.NameText(context.Hierarchy().ModuleName(module));
    const auto text = context.NameText(wanted.name);
    if (!moduleText || !text) {
        context.Fail(RigNodeError::InvalidValue, wanted);
        return false;
    }

    // 다른 요소의 이름으로 만든 글에는 그 모듈의 이름이 붙어 있다.
    const StringView given = text.Value().View();
    const StringView shortText = WithoutModuleName(given);
    if (shortText.ByteCount() != given.ByteCount()) {
        out.shortName = context.MakeName(shortText, wanted);
    }

    RigNameText full;
    full.Append(moduleText.Value().View());
    full.Append(StringView(&ModuleSeparator, 1));
    full.Append(shortText);
    out.full = context.MakeName(full.View(), wanted);
    if (out.shortName.IsNone()) {
        // "a/"처럼 뒤가 빈 이름은 오류를 알리지 않고 빈 이름이 된다.
        context.Fail(RigNodeError::InvalidValue, wanted);
    }

    return !out.shortName.IsNone() && !out.full.IsNone();
}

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

bool FindFreeName(RigExecutionContext& context, const RigElementKey& wanted,
                  RigNewName& out) noexcept {
    if (wanted.name.IsNone() || !wanted.name.IsValid()) {
        context.Fail(RigNodeError::InvalidValue, wanted);
        return false;
    }

    if (!AddModuleName(context, wanted, out)) {
        return false;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    RigElementKey candidate{wanted.kind, out.full};
    if (hierarchy.Find(candidate) == RigHierarchy::NoElement) {
        return true;
    }

    // 이름은 번호를 따로 갖고 있어 글을 만들지 않고 찾는다. 요소의 수보다 많이 겹칠 수 없다.
    int32 number = 2;
    for (;; ++number) {
        candidate.name.number = static_cast<uint32>(number) + 1;
        if (hierarchy.Find(candidate) == RigHierarchy::NoElement) {
            break;
        }
    }

    const auto text = context.NameText(out.shortName);
    if (!context.Spend(static_cast<uint64>(number) / ProbesPerInstruction)) {
        return false;
    }

    if (!text) {
        context.Fail(RigNodeError::InvalidValue, wanted);
        return false;
    }

    StringBuilder<16> suffix(context.Hierarchy().GetAllocator());
    if (!suffix.TryAppendFormat("_{}", number)) {
        context.Fail(RigNodeError::OutOfMemory, wanted);
        return false;
    }

    RigNameText name;
    name.Append(text.Value().BaseView());
    name.Append(suffix.View());
    const RigElementKey numbered{wanted.kind, context.MakeName(name.View(), wanted)};
    return !numbered.name.IsNone() && AddModuleName(context, numbered, out);
}

bool FinishBuild(RigExecutionContext& context, RigHierarchyBuilder& builder, uint32 element,
                 const RigNewName& name) noexcept {
    if (context.Module() == RigHierarchy::NoModule) {
        return true;
    }

    // 실패하면 요소가 없어지므로 키를 먼저 옮긴다.
    const RigElementKey key = context.Hierarchy().Key(element);
    if (const auto owned = builder.SetModule(element, context.Module(), name.shortName); !owned) {
        ReportBuild(context, key, owned.Error());
        return false;
    }

    return true;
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
