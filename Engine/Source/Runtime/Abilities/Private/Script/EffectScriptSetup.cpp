#include "EffectScriptSetup.h"

#include <Abilities/EffectDataReader.h>
#include <Abilities/Script/EffectScriptCapture.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBagTypes.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagObjectLink.h>

namespace rocks::detail {

Result<SharedPtr<const EffectScriptSetup>>
EffectScriptSetup::Make(const EffectDataReader& reader, const Request& request) noexcept {
    using Made = Result<SharedPtr<const EffectScriptSetup>>;
    Allocator& allocator = reader.GetAllocator();
    auto made = SharedPtr<EffectScriptSetup>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    EffectScriptSetup& setup = *made.Value();
    if (auto read = setup.ReadClass(reader, request); !read) {
        return Made::Failure(read.Error());
    }

    for (const EffectScriptCapture& capture : request.captures) {
        if (auto read = setup.ReadCapture(reader, capture); !read) {
            return Made::Failure(read.Error());
        }
    }

    return Made::Success(SharedPtr<const EffectScriptSetup>(Move(made.Value())));
}

Result<void> EffectScriptSetup::ReadClass(const EffectDataReader& reader,
                                          const Request& request) noexcept {
    if (request.script == TypeId{}) {
        return reader.Reject("it has no script class");
    }

    const auto type = reader.Assets().Types().AcquireDerivedClass(request.script, request.base);
    if (!type) {
        switch (type.Error()) {
        case ErrorCode::NotFound:
            return reader.Reject("its script class is not registered");
        case ErrorCode::InvalidArgument:
            return reader.Reject("its script class does not derive from the base of this rule");
        default:
            return Result<void>::Failure(type.Error());
        }
    }

    if (HasFlag(type.Value().Schema().flags, TypeFlags::Abstract)) {
        return reader.Reject("its script class is abstract");
    }

    script = request.script;
    base = request.base;
    if (auto named = className.TryAssign(type.Value().Name()); !named) {
        return named;
    }

    return ReadValues(reader, type.Value(), request.values);
}

Result<void> EffectScriptSetup::ReadValues(const EffectDataReader& reader, const TypeLease& type,
                                           const PropertyBag& source) noexcept {
    for (const PropertyBagPropertyDesc& desc : source.Descs()) {
        if (desc.valueType == PropertyBagPropertyType::Object ||
            desc.keyType == PropertyBagPropertyType::Object) {
            return reader.Reject("one of its values refers to an object");
        }

        const auto link =
            PropertyBagObjectLink::ToObject(reader.Assets(), reader.Access(), type, source, desc);
        switch (link.Error()) {
        case ErrorCode::None:
            break;
        case ErrorCode::NotFound:
            return reader.Reject("its script class has no field for one of its values");
        case ErrorCode::TypeMismatch:
        case ErrorCode::Unsupported:
            return reader.Reject("the type of one of its values does not match the field");
        default:
            return Result<void>::Failure(link.Error());
        }
    }

    auto copied = source.TryClone(reader.GetAllocator());
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    values = Move(copied.Value());
    return Result<void>::Success();
}

Result<void> EffectScriptSetup::ReadCapture(const EffectDataReader& reader,
                                            const EffectScriptCapture& source) noexcept {
    if (source.name.IsEmpty()) {
        return reader.Reject("one of its captures has no name");
    }

    if (FindCapture(source.name.View()) != nullptr) {
        return reader.Reject("two of its captures have the same name");
    }

    Capture capture(reader.GetAllocator());
    if (auto read = reader.ReadAttribute(source.attribute, capture.key);
        !read || !capture.key.IsValid()) {
        return read;
    }

    if (auto read = reader.Capture(capture.key, source.side, source.snapshot, capture.index);
        !read) {
        return read;
    }

    // 수치가 풀렸으므로 이름이 있다.
    const auto text = reader.Assets().Names()->Acquire(source.attribute.attribute);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    capture.set = source.attribute.set;
    if (auto named = capture.attribute.TryAssign(text.Value().View()); !named) {
        return named;
    }

    if (auto named = capture.name.TryAssign(source.name.View()); !named) {
        return named;
    }

    return captures.TryPushBack(Move(capture));
}

const EffectScriptSetup::Capture* EffectScriptSetup::FindCapture(StringView name) const noexcept {
    for (const Capture& capture : captures) {
        if (EqualsIgnoringAsciiCase(capture.name.View(), name)) {
            return &capture;
        }
    }

    return nullptr;
}

} // namespace rocks::detail
