#include "NetRpcReferences.h"

#include "NetClientReferences.h"
#include "NetReferenceChecks.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"
#include "NetTokenTable.h"

#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/NameField.h>

namespace rocks::net {

NetRpcLiterals::NetRpcLiterals() noexcept : placed(NetAllocator()), unregistered(NetAllocator()) {
}

NetRpcLiteralReferences::NetRpcLiteralReferences(ObjectRegistry& registry,
                                                 const ObjectAccessContext& access,
                                                 NetPlacedDirectory* directory,
                                                 StringView receivers) noexcept
    : NetPartialReferences(registry.Names()), registry_(&registry), access_(access),
      directory_(directory), receivers_(receivers), warned_(NetAllocator()) {
}

Result<NetObjectReference> NetRpcLiteralReferences::FindObject(ObjectHandle object,
                                                               bool allowPlaced) noexcept {
    using Found = Result<NetObjectReference>;
    if (const NetObjectReference numbered = NumberOf(object); !numbered.IsNull()) {
        return Found::Success(numbered);
    }

    if (allowPlaced && directory_ != nullptr) {
        const auto name = directory_->Describe(object);
        if (!name) {
            return Found::Failure(ErrorCode::OutOfMemory);
        }

        if (!name.Value().IsNull()) {
            Array<NetPlacedName>& placed = literals_->placed;
            if (auto added = placed.TryPushBack(name.Value()); !added) {
                return Found::Failure(added.Error());
            }

            return Found::Success(NetObjectReference{.part = static_cast<uint32>(placed.Size())});
        }
    }

    if (WillHaveNumber(object)) {
        Array<ObjectHandle>& unregistered = literals_->unregistered;
        if (auto added = unregistered.TryPushBack(object); !added) {
            return Found::Failure(added.Error());
        }

        return Found::Success(NetObjectReference{
            .part = UnregisteredPart | static_cast<uint32>(unregistered.Size() - 1)});
    }

    NoteMissing(object);
    return Found::Success(NetObjectReference{});
}

void NetRpcLiteralReferences::NoteMissing(ObjectHandle object) noexcept {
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
                 "An RPC argument refers to a {Type} that is not replicated. {Receivers} null",
                 NetTypeName(type.Value()), receivers_);
}

void NetRpcLiteralReferences::WriteObject(NetBitWriter& writer,
                                          const NetObjectReference& reference) noexcept {
    if (!reference.IsPlaced()) {
        WriteNumber(writer, reference);
        return;
    }

    if (IsUnregistered(reference)) {
        // 그사이 번호를 얻었다. 아니면 null이다.
        WriteNumber(writer, NumberOf(UnregisteredOf(reference)));
        return;
    }

    writer.WriteBool(true);
    writer.WriteBits(0, IndexBits());
    WriteId(writer, NetToken::Of(PlacedNameOf(reference)));
}

void NetRpcLiteralReferences::WriteNumber(NetBitWriter& writer,
                                          const NetObjectReference& reference) noexcept {
    WriteObjectReference(writer, reference, IndexBits());
    if (!reference.IsNull()) {
        OnNumbered(reference);
    }
}

NetPlacedName NetRpcLiteralReferences::PlacedNameOf(const NetObjectReference& reference) noexcept {
    return literals_->placed[reference.part - 1];
}

NetObjectReference
NetRpcLiteralReferences::CurrentOf(const NetObjectReference& reference) noexcept {
    return IsUnregistered(reference) ? NumberOf(UnregisteredOf(reference)) : reference;
}

Result<void> NetRpcLiteralReferences::CheckName(Name name) noexcept {
    return ValidateNameFieldToken(names_, name, NetAllocator());
}

void NetRpcLiteralReferences::WriteName(NetBitWriter& writer, Name name) noexcept {
    const NetToken token = NetToken::Of(name);
    if (token.kind == NetTokenKind::None) {
        WriteLiteralToken(writer, token, {});
        return;
    }

    const NameLease text = TextOf(name);
    WriteLiteralToken(writer, token, text.View());
}

void NetRpcLiteralReferences::WriteAsset(NetBitWriter& writer, AssetId asset) noexcept {
    WriteId(writer, NetToken::Of(NetTokenKind::Asset, asset.value));
}

void NetRpcLiteralReferences::WriteClass(NetBitWriter& writer, TypeId type) noexcept {
    WriteId(writer, NetToken::Of(NetTokenKind::Class, type));
}

void NetRpcLiteralReferences::WriteId(NetBitWriter& writer, const NetToken& token) noexcept {
    WriteLiteralToken(writer, token, {});
}

NetRpcSendReferences::NetRpcSendReferences(const NetClientReplication& replication,
                                           ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           NetPlacedDirectory* directory) noexcept
    : NetRpcLiteralReferences(registry, access, directory, "The server gets"),
      replication_(&replication) {
}

NetObjectReference NetRpcSendReferences::NumberOf(ObjectHandle object) const noexcept {
    return replication_->FindLive(object);
}

uint32 NetRpcSendReferences::IndexBits() const noexcept {
    return replication_->IndexBits();
}

NetRpcSharedReferences::NetRpcSharedReferences(const NetServerReplication& replication,
                                               ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               NetPlacedDirectory* directory) noexcept
    : NetRpcLiteralReferences(registry, access, directory, "Clients get"),
      replication_(&replication) {
}

NetObjectReference NetRpcSharedReferences::NumberOf(ObjectHandle object) const noexcept {
    return replication_->FindReference(object);
}

uint32 NetRpcSharedReferences::IndexBits() const noexcept {
    return replication_->IndexBits();
}

void NetRpcSharedReferences::WriteObject(NetBitWriter& writer,
                                         const NetObjectReference& reference) noexcept {
    if (measuring_ && IsUnregistered(reference)) {
        WriteObjectReference(writer,
                             NetObjectReference{.object = NetObjectId(1, 0),
                                                .part = NetObjectReference::AddedPart + 1},
                             IndexBits());
        return;
    }

    NetRpcLiteralReferences::WriteObject(writer, reference);
}

bool NetRpcSharedReferences::WillHaveNumber(ObjectHandle object) const noexcept {
    return host_ != nullptr && host_->WillHaveNumber(object);
}

void NetRpcSharedReferences::OnNumbered(const NetObjectReference& reference) noexcept {
    if (targets_ == nullptr) {
        return;
    }

    for (const NetObjectReference& known : *targets_) {
        if (known == reference) {
            return;
        }
    }

    lostTarget_ = !targets_->TryPushBack(reference) || lostTarget_;
}

bool NetRpcSharedReferences::MustWait(const NetRpcLiterals& literals) const noexcept {
    for (const ObjectHandle object : literals.unregistered) {
        if (NumberOf(object).IsNull() && WillHaveNumber(object)) {
            return true;
        }
    }

    return false;
}

void NetRpcSharedReferences::NoteUnregistered(const NetRpcLiterals& literals) noexcept {
    for (const ObjectHandle object : literals.unregistered) {
        if (NumberOf(object).IsNull()) {
            NoteMissing(object);
        }
    }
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

Result<NetObjectReference> NetRpcReceivedReferences::Resolve(const NetPlacedName& name) noexcept {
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
    const NetLevelLink link =
        level != Guid{} ? replication_->Levels().LinkOf(connection_, level) : NetLevelLink::None;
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
    NetObjectReference reference =
        ReadObjectReference(reader, replication_->IndexBits(), replication_->MaxObjects(), &placed);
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

        auto resolved = Resolve(token.Value().token.Placed());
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

NetPlacedName NetRpcReceivedReferences::PlacedNameOf(const NetObjectReference& reference) noexcept {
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
    auto checked = CheckClassTarget(*registry_, access_, type, base);
    if (checked || IsTransient(checked.Error())) {
        return checked;
    }

    unresolved_ = true;
    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

NetRpcInboxReferences::NetRpcInboxReferences(const NetClientReplication& replication,
                                             NetClientReferences& fields, ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             NetPlacedDirectory* directory,
                                             uint32 maxObjects) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), fields_(&fields),
      registry_(&registry), access_(access), directory_(directory), maxObjects_(maxObjects) {
}

Result<NetObjectReference> NetRpcInboxReferences::ReadObject(NetBitReader& reader) noexcept {
    using Read = Result<NetObjectReference>;
    bool placed = false;
    const NetObjectReference numbered =
        ReadObjectReference(reader, replication_->IndexBits(), maxObjects_, &placed);
    if (reader.HasFailed() || !placed) {
        return Read::Success(numbered);
    }

    const auto token = ReadLiteralToken(reader, NetTokenKind::Placed, names_);
    if (!token) {
        return Read::Failure(token.Error());
    }

    if (reader.HasFailed() || token.Value().token.kind == NetTokenKind::None) {
        reader.MarkFailed(); // null은 앞의 bit로 온다
        return Read::Success(NetObjectReference{});
    }

    if (auto added = placed_->TryPushBack(token.Value().token.Placed()); !added) {
        return Read::Failure(added.Error());
    }

    return Read::Success(NetObjectReference{.part = static_cast<uint32>(placed_->Size())});
}

Result<ObjectHandle> NetRpcInboxReferences::ObjectOf(const NetObjectReference& reference,
                                                     TypeId expected) noexcept {
    using Found = Result<ObjectHandle>;
    ObjectHandle object;
    if (!reference.IsPlaced()) {
        object = FindNumbered(reference);
    } else if (directory_ != nullptr) {
        const auto found = directory_->Find(PlacedNameOf(reference));
        if (!found) {
            return Found::Failure(ErrorCode::OutOfMemory);
        }

        // 구성이 다르면 다른 부분을 가리킬 수 있다.
        object = found.Value().layoutDiffers ? ObjectHandle{} : found.Value().object;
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

ObjectHandle
NetRpcInboxReferences::FindNumbered(const NetObjectReference& reference) const noexcept {
    if (own_.IsNull() || reference.object != own_) {
        return replication_->Find(reference);
    }

    for (const NetRpcOwnPart& part : ownParts_) {
        if (part.number == reference.part) {
            return part.object;
        }
    }

    return ObjectHandle{};
}

NetPlacedName NetRpcInboxReferences::PlacedNameOf(const NetObjectReference& reference) noexcept {
    return (*placed_)[reference.part - 1];
}

Result<Name> NetRpcInboxReferences::ReadName(NetBitReader& reader) noexcept {
    return fields_->ReadName(reader);
}

Result<AssetId> NetRpcInboxReferences::ReadAsset(NetBitReader& reader) noexcept {
    return fields_->ReadAsset(reader);
}

Result<TypeId> NetRpcInboxReferences::ReadClass(NetBitReader& reader) noexcept {
    return fields_->ReadClass(reader);
}

Result<void> NetRpcInboxReferences::CheckClass(TypeId type, TypeId base) noexcept {
    auto checked = CheckClassTarget(*registry_, access_, type, base);
    if (checked || IsTransient(checked.Error())) {
        return checked;
    }

    unresolved_ = true;
    return Result<void>::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks::net
