#include "NetCompareReferences.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetKeptValues.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {

NetKeptValues::NetKeptValues() noexcept : values_(NetAllocator()) {
}

NetKeptValues::~NetKeptValues() {
    values_.Empty(); // type_의 schema가 있는 동안 버린다
}

NetKeptValues::NetKeptValues(NetKeptValues&& other) noexcept
    : object_(other.object_), type_(Move(other.type_)), values_(Move(other.values_)) {
    other.object_ = ObjectHandle{};
}

NetKeptValues& NetKeptValues::operator=(NetKeptValues&& other) noexcept {
    if (this != &other) {
        values_ = Move(other.values_); // 앞의 값은 앞의 type_이 있는 동안 버린다
        type_ = Move(other.type_);
        object_ = other.object_;
        other.object_ = ObjectHandle{};
    }

    return *this;
}

Result<void> NetKeptValues::TryKeep(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    NetSchemaCache& schemas, ObjectHandle object) noexcept {
    *this = NetKeptValues();
    const auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto schema = schemas.Find(type.Value());
    if (!schema) {
        return Result<void>::Failure(schema.Error());
    }

    const auto borrowed = registry.Resolve<rocks::Object>(access, object);
    const auto value =
        borrowed ? borrowed.Value().Get() : Result<rocks::Object*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const NetSchema& fields = schema.Value()->Schema();
    Array<NetComparedValue> values(NetAllocator());
    if (auto reserved = values.TryReserve(fields.Fields().Size()); !reserved) {
        return reserved;
    }

    NetCompareReferences references(registry.Names());
    NetValueContext context;
    context.references = &references;
    for (usize field = 0; field < fields.Fields().Size(); ++field) {
        auto made =
            fields.QuantizeForCompare(field, schema.Value()->Value(*value.Value(), field), context);
        if (!made && made.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(made.Error());
        }

        (void)values.TryPushBack(made ? Move(made.Value()) : NetComparedValue());
    }

    object_ = object;
    type_ = Move(schema.Value());
    values_ = Move(values);
    return Result<void>::Success();
}

StringView NetKeptValues::FieldName(uint32 field) const noexcept {
    return type_ && field < type_->Schema().Fields().Size() ? type_->Schema().Fields()[field].name
                                                            : StringView();
}

Guid NetKeptValues::SourceField(ObjectRegistry& registry, const ObjectAccessContext& access,
                                uint32 field) const noexcept {
    const auto type = registry.AcquireType(access, object_);
    if (!type || !type_ || field >= type_->Schema().Fields().Size()) {
        return Guid{};
    }

    const auto fields = type.Value().Schema().fields;
    const usize index = type.Value().NetFieldAt(type_->Schema().Fields()[field].source);
    return index < fields.Size() ? fields[index].id : Guid{};
}

NetKeptValues::Change NetKeptValues::FindChange(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                NetSchemaCache& schemas,
                                                const NetServerReplication* sender,
                                                uint32 first) const noexcept {
    if (!type_) {
        return Change{.found = true};
    }

    const auto type = registry.AcquireType(access, object_);
    const auto schema = type ? schemas.Find(type.Value())
                             : Result<SharedPtr<const NetTypeSchema>>::Failure(type.Error());
    // 타입을 다시 등록하면 캐시가 새 schema를 준다. 앞의 schema로 만든 값과는 견줄 수 없다.
    if (!schema || schema.Value().Get() != type_.Get()) {
        return Change{.found = true,
                      .outOfMemory = !schema && schema.Error() == ErrorCode::OutOfMemory};
    }

    const auto borrowed = registry.Resolve<rocks::Object>(access, object_);
    const auto value =
        borrowed ? borrowed.Value().Get() : Result<rocks::Object*>::Failure(borrowed.Error());
    if (!value) {
        return Change{.found = true};
    }

    const NetSchema& fields = type_->Schema();
    NetCompareReferences references(registry.Names(), sender);
    NetValueContext context;
    context.references = &references;
    for (usize field = first; field < values_.Size(); ++field) {
        auto now = fields.QuantizeForCompare(field, type_->Value(*value.Value(), field), context);
        if (values_[field].IsEmpty() || !now || !fields.IsSame(values_[field], now.Value()) ||
            references.SawUnnamed()) {
            return Change{.found = true,
                          .outOfMemory = !now && now.Error() == ErrorCode::OutOfMemory,
                          .field = static_cast<uint32>(field)};
        }
    }

    return Change{};
}

} // namespace rocks::net
