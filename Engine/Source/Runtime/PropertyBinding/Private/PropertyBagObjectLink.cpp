#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldView.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <PropertyBinding/PropertyCopyValues.h>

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
bool KeepsType(const PropertyCopyRules::EndType& from, const PropertyCopyRules::EndType& to,
               const PropertyCopyRules::Decision& decision) noexcept {
    return decision.compatible && decision.promoteFrom == ValueKind::Opaque &&
           from.kind == to.kind && from.elementKind == to.elementKind && from.keyKind == to.keyKind;
}

} // namespace

Result<PropertyBagObjectLink>
PropertyBagObjectLink::ToObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const TypeLease& objectType, const PropertyBag& bag,
                                const PropertyBagPropertyDesc& desc) noexcept {
    return Make(registry, access, objectType, bag, desc, true);
}

Result<PropertyBagObjectLink>
PropertyBagObjectLink::FromObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const TypeLease& objectType, const PropertyBag& bag,
                                  const PropertyBagPropertyDesc& desc) noexcept {
    return Make(registry, access, objectType, bag, desc, false);
}

Result<PropertyBagObjectLink>
PropertyBagObjectLink::Make(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const TypeLease& objectType, const PropertyBag& bag,
                            const PropertyBagPropertyDesc& desc, bool toObject) noexcept {
    using Made = Result<PropertyBagObjectLink>;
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

    const PropertyCopyRules::EndType memberType = PropertyCopyRules::EndTypeOf(types, member);
    const PropertyCopyRules::EndType valueType = PropertyCopyRules::EndTypeOf(types, value);
    const PropertyCopyRules::EndType& from = toObject ? memberType : valueType;
    const PropertyCopyRules::EndType& to = toObject ? valueType : memberType;
    const PropertyCopyRules::Decision decision = PropertyCopyRules::Decide(types, from, to);
    if (!KeepsType(from, to, decision)) {
        return Made::Failure(ErrorCode::TypeMismatch);
    }

    PropertyBagObjectLink link;
    link.copy_.kind = decision.kind;
    PropertyCopyRules::DescribeEnd(member, link.copy_.source);
    PropertyCopyRules::DescribeEnd(value, link.copy_.target);
    PropertyCopyRules::KeepUsedColumns(decision.kind,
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

bool PropertyBagObjectLink::Accepts(const PropertyBag& bag, bool toObject) const noexcept {
    return toObject_ == toObject && layout_ != nullptr && bag.Layout() == layout_;
}

Result<void> PropertyBagObjectLink::Write(ObjectRegistry& registry,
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
    if (auto copied = PropertyCopyValues::Copy(copy_, copy_.source, member, copy_.target,
                                               edit.Value(), allocator);
        !copied) {
        return copied;
    }

    return edit.Commit();
}

Result<void> PropertyBagObjectLink::Read(ObjectRegistry& registry,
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
    return PropertyCopyValues::Copy(copy_, copy_.target, const_cast<void*>(view.Value()),
                                    copy_.source, member, allocator);
}

} // namespace rocks
