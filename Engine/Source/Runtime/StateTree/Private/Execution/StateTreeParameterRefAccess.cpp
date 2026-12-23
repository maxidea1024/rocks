#include "StateTreeExecutionCore.h"

#include <Object/PropertyBag.h>
#include <Object/ValueLocation.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeParameterRef.h>

// 노드가 가진 매개변수 ref의 읽기·쓰기다(Docs/Design/StateTree 13.11절). 값의 형식을 컴파일할 때
// 모르므로 같은 형식의 묶음 멤버와 주고받는다.
namespace rocks {

namespace {

// 묶음 멤버 하나의 끝과 주소다.
struct BagMember {
    PropertyCopyEnd end;
    void* value = nullptr;
};

// 묶음의 값은 쓰는 쪽만 바꾼다.
Result<BagMember> OpenMember(TypeRegistry& types, const StateTreePropertyRefType& type,
                             const PropertyBag& bag, const Guid& property) noexcept {
    using Opened = Result<BagMember>;
    if (bag.FindDescById(property) == nullptr) {
        return Opened::Failure(ErrorCode::InvalidArgument);
    }

    ValueLocation location;
    const PathStep step{property};
    if (auto resolved = ResolveValueLocation(
            types, bag.StructType(), PropertyPath{Span<const PathStep>(&step, 1)}, {}, location);
        !resolved) {
        return Opened::Failure(resolved.Error());
    }

    if (StateTreePropertyRefType::Of(location) != type) {
        return Opened::Failure(ErrorCode::TypeMismatch);
    }

    BagMember member;
    PropertyCopyRules::DescribeEnd(location, member.end);
    member.value = ResolveValueSteps(location.Steps(), const_cast<void*>(bag.Data()));
    return Opened::Success(member);
}

} // namespace

Result<void> StateTreeParameterRef::TryRead(StateTreeExecutionContext& context, TypeRegistry& types,
                                            PropertyBag& bag, const Guid& property) const noexcept {
    StateTreeExecutionCore* const core = context.CallbackCore();
    if (!index.IsValid() || core == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const StateTreePropertyRefType type = Type();
    auto member = OpenMember(types, type, bag, property);
    if (!member) {
        return Result<void>::Failure(member.Error());
    }

    return core->ReadReference(index, type, member.Value().end, member.Value().value);
}

Result<void> StateTreeParameterRef::TryWrite(StateTreeExecutionContext& context,
                                             TypeRegistry& types, const PropertyBag& bag,
                                             const Guid& property) const noexcept {
    StateTreeExecutionCore* const core = context.CallbackCore();
    if (!index.IsValid() || core == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const StateTreePropertyRefType type = Type();
    auto member = OpenMember(types, type, bag, property);
    if (!member) {
        return Result<void>::Failure(member.Error());
    }

    return core->WriteReference(index, type, member.Value().end, member.Value().value);
}

bool StateTreeParameterRef::HasValue(StateTreeExecutionContext& context) const noexcept {
    StateTreeExecutionCore* const core = context.CallbackCore();
    return index.IsValid() && core != nullptr && core->HasReferenceValue(index, Type());
}

} // namespace rocks
