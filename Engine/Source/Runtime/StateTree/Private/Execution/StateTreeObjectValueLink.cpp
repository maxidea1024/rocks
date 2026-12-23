#include "../StateTreeCopyRules.h"
#include "../StateTreeCopyValues.h"

#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeObjectValueLink.h>

// 묶음 멤버와 객체 필드 사이의 값 옮기기다(Docs/Design/StateTree 13.4절).
namespace rocks {

namespace {

// type의 이름이 name인 필드다(없으면 nullptr).
const FieldSchema* FieldNamed(const TypeLease& type, StringView name) noexcept {
    for (const FieldSchema& field : type.Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

// 값의 종류를 바꾸지 않는 복사인지다. 참조 대상의 파생은 Decide가 본다.
bool KeepsType(const StateTreeCopyRules::EndType& from, const StateTreeCopyRules::EndType& to,
               const StateTreeCopyRules::Decision& decision) noexcept {
    return decision.compatible && decision.promoteFrom == ValueKind::Opaque &&
           from.kind == to.kind && from.elementKind == to.elementKind && from.keyKind == to.keyKind;
}

} // namespace

Result<StateTreeObjectValueLink>
StateTreeObjectValueLink::ToObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   const TypeLease& objectType, const PropertyBag& bag,
                                   const PropertyBagPropertyDesc& desc) noexcept {
    return Make(registry, access, objectType, bag, desc, true);
}

Result<StateTreeObjectValueLink>
StateTreeObjectValueLink::FromObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     const TypeLease& objectType, const PropertyBag& bag,
                                     const PropertyBagPropertyDesc& desc) noexcept {
    return Make(registry, access, objectType, bag, desc, false);
}

Result<StateTreeObjectValueLink>
StateTreeObjectValueLink::Make(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const TypeLease& objectType, const PropertyBag& bag,
                               const PropertyBagPropertyDesc& desc, bool toObject) noexcept {
    using Made = Result<StateTreeObjectValueLink>;
    const FieldSchema* const field = FieldNamed(objectType, desc.name.View());
    if (field == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    TypeRegistry& types = registry.Types();
    ValueLocation member;
    const PathStep memberStep{desc.id};
    if (auto resolved =
            ResolveValueLocation(types, bag.StructType(),
                                 PropertyPath{Span<const PathStep>(&memberStep, 1)}, {}, member);
        !resolved) {
        return Made::Failure(resolved.Error());
    }

    ValueLocation value;
    const PathStep fieldStep{field->id};
    if (auto resolved = ResolveObjectValueLocation(
            registry, access, objectType, PropertyPath{Span<const PathStep>(&fieldStep, 1)}, {},
            value);
        !resolved) {
        return Made::Failure(resolved.Error());
    }

    // 최상위 하나씩이라 묶음은 단계 하나, 필드는 값에서 바로 시작한다.
    if (member.Steps().Size() != 1 || !value.Steps().IsEmpty()) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    const StateTreeCopyRules::EndType memberType = StateTreeCopyRules::EndTypeOf(types, member);
    const StateTreeCopyRules::EndType valueType = StateTreeCopyRules::EndTypeOf(types, value);
    const StateTreeCopyRules::EndType& from = toObject ? memberType : valueType;
    const StateTreeCopyRules::EndType& to = toObject ? valueType : memberType;
    const StateTreeCopyRules::Decision decision = StateTreeCopyRules::Decide(types, from, to);
    if (!KeepsType(from, to, decision)) {
        return Made::Failure(ErrorCode::TypeMismatch);
    }

    StateTreeObjectValueLink link;
    link.copy_.kind = decision.kind;
    StateTreeCopyRules::DescribeEnd(member, link.copy_.source);
    StateTreeCopyRules::DescribeEnd(value, link.copy_.target);
    StateTreeCopyRules::KeepUsedColumns(decision.kind,
                                        toObject ? link.copy_.source : link.copy_.target,
                                        toObject ? link.copy_.target : link.copy_.source);
    link.bagStep_ = member.Steps()[0];
    link.layout_ = bag.Layout();
    link.property_ = desc.id;
    link.classType_ = objectType.Id();
    link.field_ = field->id;
    link.shape_ = ObjectFieldShape::Of(objectType, objectType.FieldIndex(field->id));
    link.toObject_ = toObject;
    return Made::Success(link);
}

bool StateTreeObjectValueLink::Accepts(const PropertyBag& bag, bool toObject) const noexcept {
    return toObject_ == toObject && layout_ != nullptr && bag.Layout() == layout_;
}

Result<void> StateTreeObjectValueLink::Write(ObjectRegistry& registry,
                                             const ObjectAccessContext& access, ObjectHandle object,
                                             const PropertyBag& bag) const noexcept {
    if (!Accepts(bag, true)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = registry.ObjectAllocator();
    ObjectFieldEdit edit(allocator);
    if (auto opened = edit.Open(registry, access, object, classType_, field_, &shape_); !opened) {
        return opened;
    }

    // 소스는 읽기만 한다.
    void* const member = ResolveValueSteps(Span<const ValueLocationStep>(&bagStep_, 1),
                                           const_cast<void*>(bag.Data()));
    if (auto copied = StateTreeCopyValues::Copy(copy_, copy_.source, member, copy_.target,
                                                edit.Value(), allocator);
        !copied) {
        return copied;
    }

    return edit.Commit();
}

Result<void> StateTreeObjectValueLink::Read(ObjectRegistry& registry,
                                            const ObjectAccessContext& access, ObjectHandle object,
                                            PropertyBag& bag, Allocator& allocator) const noexcept {
    if (!Accepts(bag, false)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectFieldView view(registry.ObjectAllocator());
    if (auto opened = view.Open(registry, access, object, classType_, field_, &shape_); !opened) {
        return opened;
    }

    void* const member = ResolveValueSteps(Span<const ValueLocationStep>(&bagStep_, 1), bag.Data());
    return StateTreeCopyValues::Copy(copy_, copy_.target, const_cast<void*>(view.Value()),
                                     copy_.source, member, allocator);
}

} // namespace rocks
