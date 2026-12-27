#include "NetRpcReferences.h"

#include "NetReferenceChecks.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"
#include "NetTokenTable.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/NameField.h>

namespace rocks::net {

NetRpcSendReferences::NetRpcSendReferences(const NetClientReplication& replication,
                                           ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           NetPlacedDirectory* directory) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), directory_(directory), placed_(NetAllocator()), warned_(NetAllocator()) {
}

Result<NetObjectReference> NetRpcSendReferences::FindObject(ObjectHandle object,
                                                            bool allowPlaced) noexcept {
    using Found = Result<NetObjectReference>;
    if (const NetObjectReference live = replication_->FindLive(object); !live.IsNull()) {
        return Found::Success(live);
    }

    if (allowPlaced && directory_ != nullptr) {
        const auto name = directory_->Describe(object);
        if (!name) {
            return Found::Failure(ErrorCode::OutOfMemory);
        }

        if (!name.Value().IsNull()) {
            if (auto added = placed_.TryPushBack(name.Value()); !added) {
                return Found::Failure(added.Error());
            }

            return Found::Success(NetObjectReference{.part = static_cast<uint32>(placed_.Size())});
        }
    }

    NoteMissing(object);
    return Found::Success(NetObjectReference{});
}

void NetRpcSendReferences::NoteMissing(ObjectHandle object) noexcept {
    if (stats_ != nullptr) {
        stats_->Add(StatRpcUnresolvedArg);
    }

    const auto type = registry_->AcquireType(access_, object);
    // 이미 파괴한 것을 가리킨 것은 흔한 일이다.
    if (!type || warned_.Contains(type.Value().Id()) ||
        !registry_->TryPin<Object>(access_, object)) {
        return;
    }

    (void)warned_.Add(type.Value().Id());
    Log::Warning(LogNetRepl,
                 "An RPC argument refers to a {Type} that the server does not know. The server "
                 "gets null",
                 NetTypeName(type.Value()));
}

void NetRpcSendReferences::WriteObject(NetBitWriter& writer,
                                       const NetObjectReference& reference) noexcept {
    const uint32 indexBits = replication_->IndexBits();
    if (!reference.IsPlaced()) {
        WriteObjectReference(writer, reference, indexBits);
        return;
    }

    writer.WriteBool(true);
    writer.WriteBits(0, indexBits);
    WriteId(writer, NetToken::Of(PlacedNameOf(reference)));
}

NetPlacedName NetRpcSendReferences::PlacedNameOf(const NetObjectReference& reference) noexcept {
    return placed_[reference.part - 1];
}

Result<void> NetRpcSendReferences::CheckName(Name name) noexcept {
    return ValidateNameFieldToken(names_, name, NetAllocator());
}

void NetRpcSendReferences::WriteName(NetBitWriter& writer, Name name) noexcept {
    const NetToken token = NetToken::Of(name);
    if (token.kind == NetTokenKind::None) {
        WriteLiteralToken(writer, token, {});
        return;
    }

    const NameLease text = TextOf(name);
    WriteLiteralToken(writer, token, text.View());
}

void NetRpcSendReferences::WriteAsset(NetBitWriter& writer, AssetId asset) noexcept {
    WriteId(writer, NetToken::Of(NetTokenKind::Asset, asset.value));
}

void NetRpcSendReferences::WriteClass(NetBitWriter& writer, TypeId type) noexcept {
    WriteId(writer, NetToken::Of(NetTokenKind::Class, type));
}

void NetRpcSendReferences::WriteId(NetBitWriter& writer, const NetToken& token) noexcept {
    WriteLiteralToken(writer, token, {});
}

NetRpcReceivedReferences::NetRpcReceivedReferences(const NetServerReplication& replication,
                                                   ObjectRegistry& registry,
                                                   const ObjectAccessContext& access,
                                                   NetPlacedDirectory* directory) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), directory_(directory) {
}

bool NetRpcReceivedReferences::Knows(const NetObjectReference& reference) const noexcept {
    switch (replication_->RpcPeerOf(connection_, reference.object).state) {
    case NetRecordState::Creating:
    case NetRecordState::Present:
    case NetRecordState::Paused:
    case NetRecordState::Binding: // 그 레벨을 이미 올렸다
        return replication_->HasPart(reference);
    case NetRecordState::None:
    case NetRecordState::Destroying:
        break;
    }

    return false;
}

Result<NetObjectReference>
NetRpcReceivedReferences::Resolve(const NetPlacedName& name) noexcept {
    using Found = Result<NetObjectReference>;
    if (directory_ == nullptr) {
        return Found::Success(NetObjectReference{});
    }

    const auto found = directory_->Find(name);
    if (!found) {
        return Found::Failure(ErrorCode::OutOfMemory);
    }

    const ObjectHandle object = found.Value().object;
    if (object.IsNull()) {
        return Found::Success(NetObjectReference{});
    }

    // 이름은 번호와 달리 지어낼 수 있다. 이 연결에 보이지 않는 객체를 이름으로 알리지 않는다.
    if (const NetObjectReference numbered = replication_->FindReference(object);
        !numbered.IsNull()) {
        return Found::Success(Knows(numbered) ? numbered : NetObjectReference{});
    }

    const Guid level = directory_->LevelKeyOf(object);
    const NetLevelLink link = level != Guid{} ? replication_->Levels().LinkOf(connection_, level)
                                              : NetLevelLink::None;
    if (link == NetLevelLink::None || link == NetLevelLink::Closing) {
        return Found::Success(NetObjectReference{});
    }

    if (auto added = placed_->TryPushBack(name); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(NetObjectReference{.part = static_cast<uint32>(placed_->Size())});
}

Result<NetObjectReference> NetRpcReceivedReferences::ReadObject(NetBitReader& reader) noexcept {
    using Read = Result<NetObjectReference>;
    bool placed = false;
    NetObjectReference reference = ReadObjectReference(reader, replication_->IndexBits(),
                                                       replication_->MaxObjects(), &placed);
    if (reader.HasFailed() || (!placed && reference.IsNull())) {
        return Read::Success(NetObjectReference{});
    }

    if (placed) {
        const auto token = ReadLiteralToken(reader, NetTokenKind::Placed, names_);
        if (!token) {
            return Read::Failure(token.Error());
        }

        if (reader.HasFailed() || token.Value().token.kind == NetTokenKind::None) {
            reader.MarkFailed(); // null은 앞의 bit로 온다
            return Read::Success(NetObjectReference{});
        }

        const auto resolved = Resolve(token.Value().token.Placed());
        if (!resolved) {
            return resolved;
        }

        reference = resolved.Value();
    } else if (!Knows(reference)) {
        reference = NetObjectReference{};
    }

    unresolved_ = unresolved_ || reference.IsNull();
    return Read::Success(reference);
}

Result<ObjectHandle> NetRpcReceivedReferences::ObjectOf(const NetObjectReference& reference,
                                                        TypeId expected) noexcept {
    using Found = Result<ObjectHandle>;
    ObjectHandle object;
    if (reference.IsPlaced()) {
        const auto found = directory_->Find(PlacedNameOf(reference));
        if (!found) {
            return Found::Failure(ErrorCode::OutOfMemory);
        }

        object = found.Value().object;
    } else if (const NetObjectPart* part = replication_->PartOf(reference)) {
        // 받을 때 이 연결이 알던 것이다. 그사이 범위에서 나갔어도 가리킨 것은 맞다.
        object = part->object;
    }

    const auto type = object.IsNull() ? Result<TypeLease>::Failure(ErrorCode::NotFound)
                                      : registry_->AcquireType(access_, object);
    const auto fits = type ? CheckObjectTarget(*registry_, access_, type.Value(), expected)
                           : Result<void>::Failure(type.Error());
    if (fits) {
        return Found::Success(object);
    }

    if (IsTransient(fits.Error())) {
        return Found::Failure(fits.Error());
    }

    unresolved_ = true;
    return Found::Success(ObjectHandle{});
}

NetPlacedName
NetRpcReceivedReferences::PlacedNameOf(const NetObjectReference& reference) noexcept {
    return (*placed_)[reference.part - 1];
}

Result<Name> NetRpcReceivedReferences::ReadName(NetBitReader& reader) noexcept {
    const auto read = ReadLiteralToken(reader, NetTokenKind::Name, names_);
    if (!read) {
        return Result<Name>::Failure(read.Error());
    }

    unresolved_ = unresolved_ || read.Value().unknown;
    return Result<Name>::Success(read.Value().token.name);
}

Result<AssetId> NetRpcReceivedReferences::ReadAsset(NetBitReader& reader) noexcept {
    const auto read = ReadLiteralToken(reader, NetTokenKind::Asset, names_);
    return read ? Result<AssetId>::Success(AssetId{read.Value().token.id})
                : Result<AssetId>::Failure(read.Error());
}

Result<TypeId> NetRpcReceivedReferences::ReadClass(NetBitReader& reader) noexcept {
    const auto read = ReadLiteralToken(reader, NetTokenKind::Class, names_);
    return read ? Result<TypeId>::Success(read.Value().token.id)
                : Result<TypeId>::Failure(read.Error());
}

Result<void> NetRpcReceivedReferences::CheckClass(TypeId type, TypeId base) noexcept {
    const auto checked = CheckClassTarget(*registry_, access_, type, base);
    if (checked || IsTransient(checked.Error())) {
        return checked;
    }

    unresolved_ = true;
    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks::net
