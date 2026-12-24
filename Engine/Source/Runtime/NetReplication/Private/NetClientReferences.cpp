#include "NetClientReferences.h"

#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <NetReplication/NetClientReplication.h>
#include <Object/ClassRef.h>

namespace rocks::net {

namespace {

constexpr uint32 MaxReportedReferences = 64;

} // namespace

NetClientReferences::NetClientReferences(const NetClientReplication& replication,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access, uint32 maxObjects,
                                         uint32 maxNewNames) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), tokens_(maxNewNames), maxObjects_(maxObjects) {
}

Result<ObjectHandle> NetClientReferences::ObjectOf(const NetObjectReference& reference,
                                                   TypeId expected) noexcept {
    const ObjectHandle object = replication_->Find(reference);
    const auto type = object.IsNull() ? Result<TypeLease>::Failure(ErrorCode::NotFound)
                                      : registry_->AcquireType(access_, object);
    if (!type) {
        return IsTransient(type.Error()) ? Result<ObjectHandle>::Failure(type.Error())
                                         : Result<ObjectHandle>::Success(ObjectHandle{});
    }

    if (expected == TypeId{}) {
        return Result<ObjectHandle>::Success(object);
    }

    const auto target = registry_->AcquireReferenceTargetType(access_, expected);
    if (target && type.Value().SatisfiesReference(target.Value())) {
        return Result<ObjectHandle>::Success(object);
    }

    if (!target && IsTransient(target.Error())) {
        return Result<ObjectHandle>::Failure(target.Error());
    }

    if (ShouldReport()) {
        const auto& name = type.Value().Schema().name;
        Log::Error(
            LogNetRepl,
            "A replicated reference cannot hold object {Index}, which is a {Type}. It stays null",
            reference.object.Index(), StringView(name.Data(), name.Size()));
    }

    return Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
}

Result<void> NetClientReferences::CheckClass(TypeId type, TypeId base) noexcept {
    const auto checked = rocks::detail::CheckWritableClassReferenceLease(
        registry_->AcquireRegisteredType(access_, type), base, nullptr);
    if (checked) {
        return Result<void>::Success();
    }

    if (IsTransient(checked.Error())) {
        return Result<void>::Failure(checked.Error());
    }

    if (ShouldReport()) {
        Log::Error(LogNetRepl,
                   "A replicated field cannot hold class {Class}: {Error}. It stays null", type,
                   ErrorCodeName(checked.Error()));
    }

    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

bool NetClientReferences::ShouldReport() noexcept {
    if (reported_ > MaxReportedReferences) {
        return false;
    }

    if (++reported_ > MaxReportedReferences) {
        Log::Error(LogNetRepl, "More replicated references cannot be held. They are only counted "
                               "in net.repl.apply_rejected");
        return false;
    }

    return true;
}

NetObjectReference NetClientReferences::ReadObject(NetBitReader& reader) noexcept {
    return ReadObjectReference(reader, indexBits_, maxObjects_);
}

Result<Name> NetClientReferences::ReadName(NetBitReader& reader) noexcept {
    auto token = ReadToken(reader, NetTokenKind::Name, names_, tokens_);
    if (!token && token.Error() == ErrorCode::CapacityExceeded) {
        Log::Error(LogNetRepl, "The server sent more new names than this process can take");
    }

    return token ? Result<Name>::Success(token.Value().name) : Result<Name>::Failure(token.Error());
}

Result<Guid> NetClientReferences::ReadId(NetBitReader& reader, NetTokenKind kind) noexcept {
    auto token = ReadToken(reader, kind, names_, tokens_);
    return token ? Result<Guid>::Success(token.Value().id) : Result<Guid>::Failure(token.Error());
}

Result<AssetId> NetClientReferences::ReadAsset(NetBitReader& reader) noexcept {
    auto id = ReadId(reader, NetTokenKind::Asset);
    return id ? Result<AssetId>::Success(AssetId{id.Value()})
              : Result<AssetId>::Failure(id.Error());
}

Result<TypeId> NetClientReferences::ReadClass(NetBitReader& reader) noexcept {
    return ReadId(reader, NetTokenKind::Class);
}

} // namespace rocks::net
