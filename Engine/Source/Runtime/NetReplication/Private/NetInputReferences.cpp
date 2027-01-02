#include "NetReferenceChecks.h"

#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetInputReferences.h>
#include <NetReplication/NetServerReplication.h>

namespace rocks::net {

Result<NetObjectReference> NetInputReferences::FindObject(ObjectHandle object, bool) noexcept {
    return Result<NetObjectReference>::Success(NumberOf(object));
}

Result<ObjectHandle> NetInputReferences::ObjectOf(const NetObjectReference& reference,
                                                  TypeId expected) noexcept {
    const ObjectHandle object = Find(reference);
    const auto type = object.IsNull() ? Result<TypeLease>::Failure(ErrorCode::NotFound)
                                      : registry_->AcquireType(access_, object);
    const auto fits = type ? CheckObjectTarget(*registry_, access_, type.Value(), expected)
                           : Result<void>::Failure(type.Error());
    if (!fits && IsTransient(fits.Error())) {
        return Result<ObjectHandle>::Failure(fits.Error());
    }

    return Result<ObjectHandle>::Success(fits ? object : ObjectHandle{});
}

void NetInputReferences::WriteObject(NetBitWriter& writer,
                                     const NetObjectReference& reference) noexcept {
    // 입력은 State와 따로 가므로 그 번호 폭에 기댈 수 없다.
    WriteObjectReference(writer, reference, NetObjectId::IndexBits);
}

Result<NetObjectReference> NetInputReferences::ReadObject(NetBitReader& reader) noexcept {
    const NetObjectReference reference =
        ReadObjectReference(reader, NetObjectId::IndexBits, NetObjectId::MaxIndex + 1);
    const bool isKnown = !reader.HasFailed() && !reference.IsNull() && Knows(reference);
    return Result<NetObjectReference>::Success(isKnown ? reference : NetObjectReference{});
}

NetObjectReference NetInputClientReferences::NumberOf(ObjectHandle object) const noexcept {
    return replication_->FindLive(object);
}

ObjectHandle NetInputClientReferences::Find(const NetObjectReference& reference) const noexcept {
    return replication_->Find(reference);
}

bool NetInputClientReferences::Knows(const NetObjectReference&) const noexcept {
    return true; // 자기가 쓴 것이다
}

NetObjectReference NetInputServerReferences::NumberOf(ObjectHandle object) const noexcept {
    return replication_->FindReference(object);
}

ObjectHandle NetInputServerReferences::Find(const NetObjectReference& reference) const noexcept {
    const NetObjectPart* part = replication_->PartOf(reference);
    return part != nullptr ? part->object : ObjectHandle{};
}

bool NetInputServerReferences::Knows(const NetObjectReference& reference) const noexcept {
    return KnowsReference(*replication_, connection_, reference);
}

} // namespace rocks::net
