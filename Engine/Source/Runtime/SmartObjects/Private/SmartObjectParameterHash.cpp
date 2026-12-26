#include "SmartObjectParameterHash.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Text/StringView.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// Record는 살아 있는 weak 대상을 null로 쓰므로 비교할 수 없는 값이다.
struct ParameterHashDiagnostics final : FieldCodecHooks {
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        return Result<void>::Failure(diagnostic.kind == FieldDiagnosticKind::ExternalReference
                                         ? ErrorCode::Unsupported
                                         : ErrorCode::InvalidArgument);
    }
};

Result<uint64> HashStructParameter(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   TypeId type, const void* value, Allocator& allocator) noexcept {
    auto lease = registry.Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Result<uint64>::Failure(lease.Error());
    }

    ParameterHashDiagnostics diagnostics;
    StructRecordOptions options;
    options.hooks = &diagnostics;
    auto record = SaveStructRecord(allocator, registry, access, lease.Value(), value, options);
    if (!record) {
        return Result<uint64>::Failure(record.Error());
    }

    const Span<const uint8> bytes = record.Value().View();
    return Result<uint64>::Success(
        HashStringBytes(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
}

uint64 HashPlainParameter(const FieldValue& value) noexcept {
    uint64 hash = MixHash(static_cast<uint64>(value.kind));
    hash = HashCombine(hash, value.boolean ? 1 : 0);
    hash = HashCombine(hash, static_cast<uint64>(value.signedInteger));
    hash = HashCombine(hash, value.unsignedInteger);
    hash = HashCombine(hash, platform::BitCast<uint32>(value.float32));
    hash = HashCombine(hash, platform::BitCast<uint64>(value.float64));
    hash = HashCombine(hash, Hash<Guid>{}(value.guid));
    return HashCombine(hash, HashStringBytes(value.string.View()));
}

} // namespace

Result<uint64> HashSmartObjectParameters(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const PropertyBag& parameters,
                                         Allocator& allocator) noexcept {
    uint64 hash = 0;
    if (parameters.IsEmpty()) {
        return Result<uint64>::Success(hash);
    }

    for (const PropertyBagPropertyDesc& desc : parameters.Descs()) {
        hash = HashCombine(hash, Hash<Guid>{}(desc.id));
        if (desc.container != PropertyBagContainerType::None) {
            continue;
        }

        if (desc.valueType == PropertyBagPropertyType::Struct) {
            const auto value = parameters.GetStruct(desc.name.View(), desc.valueTypeId);
            if (!value) {
                return Result<uint64>::Failure(value.Error());
            }

            const auto hashed =
                HashStructParameter(registry, access, desc.valueTypeId, value.Value(), allocator);
            if (!hashed) {
                return Result<uint64>::Failure(hashed.Error());
            }

            hash = HashCombine(hash, hashed.Value());
            continue;
        }

        FieldValue value(allocator);
        if (auto read = parameters.GetValue(desc.name.View(), value); !read) {
            return Result<uint64>::Failure(read.Error());
        }

        hash = HashCombine(hash, HashPlainParameter(value));
    }

    return Result<uint64>::Success(hash);
}

} // namespace rocks
