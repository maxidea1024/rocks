#include <NetReplication/NetPartialReferences.h>

#include <Core/Text/NamePool.h>
#include <Platform/Fatal.h>

namespace rocks::net {

namespace {

[[noreturn]] void FailUnused() noexcept {
    platform::Fatal("NetReplication: this side does not convert references in this direction");
}

} // namespace

Result<NetObjectReference> NetPartialReferences::FindObject(ObjectHandle, bool) noexcept {
    FailUnused();
}

Result<ObjectHandle> NetPartialReferences::ObjectOf(const NetObjectReference&, TypeId) noexcept {
    FailUnused();
}

bool NetPartialReferences::HasObject(const NetObjectReference&) noexcept {
    FailUnused();
}

void NetPartialReferences::WriteObject(NetBitWriter&, const NetObjectReference&) noexcept {
    FailUnused();
}

Result<NetObjectReference> NetPartialReferences::ReadObject(NetBitReader&) noexcept {
    FailUnused();
}

NetPlacedName NetPartialReferences::PlacedNameOf(const NetObjectReference&) noexcept {
    FailUnused();
}

Result<void> NetPartialReferences::CheckName(Name) noexcept {
    FailUnused();
}

void NetPartialReferences::WriteName(NetBitWriter&, Name) noexcept {
    FailUnused();
}

Result<Name> NetPartialReferences::ReadName(NetBitReader&) noexcept {
    FailUnused();
}

void NetPartialReferences::WriteAsset(NetBitWriter&, AssetId) noexcept {
    FailUnused();
}

Result<AssetId> NetPartialReferences::ReadAsset(NetBitReader&) noexcept {
    FailUnused();
}

void NetPartialReferences::WriteClass(NetBitWriter&, TypeId) noexcept {
    FailUnused();
}

Result<TypeId> NetPartialReferences::ReadClass(NetBitReader&) noexcept {
    FailUnused();
}

Result<void> NetPartialReferences::CheckClass(TypeId, TypeId) noexcept {
    FailUnused();
}

NameLease NetPartialReferences::TextOf(Name name) noexcept {
    if (names_ != nullptr) {
        if (auto text = names_->Acquire(name)) {
            return Move(text.Value());
        }
    }

    platform::Fatal("NetReplication: a replicated name has left its name pool");
}

} // namespace rocks::net
