#include "NetServerReferences.h"

#include "NetOriginWire.h"
#include "NetReplicationLog.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateCapture.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/NameField.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {

NetServerReferences::NetServerReferences(const NetServerReplication& replication,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const NetSchemaTable& table, NetPlacedDirectory* directory,
                                         uint32 indexBits, uint32 maxTokens) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), table_(&table), tokens_(maxTokens), warned_(NetAllocator()),
      directory_(directory), indexBits_(indexBits) {
}

Result<NetObjectReference> NetServerReferences::FindObject(ObjectHandle object,
                                                           bool allowPlaced) noexcept {
    using Found = Result<NetObjectReference>;
    // 번호가 있으면 언제나 번호다. 저장된 이름은 상대가 그 레벨을 올려야 뜻이 있다.
    if (const NetObjectReference numbered = replication_->FindReference(object);
        !numbered.IsNull()) {
        return Found::Success(numbered);
    }

    auto placed = allowPlaced ? FindPlaced(object) : Found::Success(NetObjectReference{});
    if (placed && placed.Value().IsNull() && !(allowPlaced && IsPlacedNameRefused(object))) {
        // 곧 등록할 객체나 이미 없어진 객체면 알리지 않는다. 이름표가 찬 것은 FindPlaced가 알렸다.
        WarnUnreplicated(object);
    }

    return placed;
}

NetObjectReference NetServerReferences::FindNoted(ObjectHandle object) const noexcept {
    return replication_->FindReference(object);
}

bool NetServerReferences::IsNotedName(Name name) const noexcept {
    return tokens_.Find(NetToken::Of(name)) != 0;
}

bool NetServerReferences::IsNotedAsset(AssetId asset) const noexcept {
    return tokens_.Find(NetToken::Of(NetTokenKind::Asset, asset.value)) != 0;
}

bool NetServerReferences::IsNotedClass(TypeId type) const noexcept {
    return tokens_.Find(NetToken::Of(NetTokenKind::Class, type)) != 0;
}

Result<NetObjectReference> NetServerReferences::FindPlaced(ObjectHandle object) noexcept {
    using Found = Result<NetObjectReference>;
    if (directory_ == nullptr) {
        return Found::Success(NetObjectReference{});
    }

    // 다른 오류로 바꾸면 거절된 값이 되어 필드를 다시 읽지 않는다.
    const auto name = directory_->Describe(object);
    if (!name) {
        return Found::Failure(ErrorCode::OutOfMemory);
    }

    if (name.Value().IsNull()) {
        return Found::Success(NetObjectReference{});
    }

    const auto number = placed_.FindOrAdd(name.Value());
    if (!number) {
        return Found::Failure(number.Error());
    }

    if (number.Value() == 0) {
        if (stats_ != nullptr) {
            stats_->Add(StatReplPlacedNamesFull);
        }

        if (!placedFull_) {
            placedFull_ = true;
            Log::Warning(LogNetRepl,
                         "Replicated fields refer to more than {Limit} different level objects "
                         "that are not replicated. Clients get null for the rest",
                         NetPlacedNames::MaxNames);
        }

        return Found::Success(NetObjectReference{});
    }

    if (auto seen = placed_.See(number.Value(), object); !seen) {
        return Found::Failure(seen.Error());
    }

    Note(NetToken::Of(name.Value()));

    return Found::Success(NetObjectReference{.part = number.Value()});
}

Result<bool> NetServerReferences::IsPlaced(ObjectHandle object) const noexcept {
    if (directory_ == nullptr) {
        return Result<bool>::Success(false);
    }

    const auto name = directory_->Describe(object);
    return name ? Result<bool>::Success(!name.Value().IsNull())
                : Result<bool>::Failure(ErrorCode::OutOfMemory);
}

bool NetServerReferences::IsPlacedNameRefused(ObjectHandle object) const noexcept {
    if (directory_ == nullptr || !placed_.IsFull()) {
        return false;
    }

    const auto name = directory_->Describe(object);
    return name && !name.Value().IsNull() && placed_.Find(name.Value()) == 0;
}

void NetServerReferences::RefreshPlaced(NetStateCapture& capture) noexcept {
    if (directory_ == nullptr) {
        return;
    }

    // 같은 이름의 새 객체가 생겨 앞의 것이 가려졌다. 앞의 것을 가리키던 필드는 이제 null이다.
    for (const NetPlacedNames::Change& change : placed_.Changes()) {
        if (!change.previous.IsNull()) {
            capture.MarkUsers(change.previous);
        }
    }

    placed_.ClearChanges();
    const uint64 revision = directory_->Revision();
    if (revision == placedRevision_) {
        return;
    }

    bool all = true;
    for (uint32 number = 1; number <= placed_.Count(); ++number) {
        NetPlacedNames::Entry& entry = placed_.At(number);
        if (entry.object.IsNull()) {
            continue;
        }

        const auto name = directory_->Describe(entry.object);
        if (!name) {
            all = false;
        } else if (!(name.Value() == entry.name)) {
            capture.MarkUsers(entry.object);
            entry.object = ObjectHandle{};
        }
    }

    // 가리킬 수 없던 객체가 이제 이름을 얻었다. 레벨을 다 올리기 전에 다른 레벨이 가리킨 때다.
    capture.MarkMissing([this, &all](ObjectHandle object) noexcept {
        const auto name = directory_->Describe(object);
        all = all && name;
        return name && !name.Value().IsNull() &&
               (!placed_.IsFull() || placed_.Find(name.Value()) != 0);
    });
    if (all) {
        placedRevision_ = revision;
    }
}

uint32 NetServerReferences::VerifyPlaced() noexcept {
    if (directory_ == nullptr || !IsPlacedCurrent()) {
        return 0; // 다음 패스에 다시 본다
    }

    uint32 missed = 0;
    for (uint32 number = 1; number <= placed_.Count(); ++number) {
        NetPlacedNames::Entry& entry = placed_.At(number);
        const auto name = !entry.object.IsNull() ? directory_->Describe(entry.object)
                                                 : Result<NetPlacedName>::Success(entry.name);
        if (!name || name.Value() == entry.name) {
            continue;
        }

        ++missed;
        if (!entry.toldSilent) {
            entry.toldSilent = true;
            Log::Error(LogNetRepl,
                       "Level object {Entity}:{Index} ended, but the world did not say that its "
                       "placed objects changed. Fields that refer to it are not sent again",
                       entry.name.entity, entry.name.index);
        }
    }

    return missed;
}

bool NetServerReferences::HasObject(const NetObjectReference& reference) noexcept {
    return reference.IsPlaced() ? !placed_.At(reference.part).object.IsNull()
                                : replication_->HasPart(reference);
}

void NetServerReferences::WarnUnreplicated(ObjectHandle object) noexcept {
    if (directory_ != nullptr && directory_->IsEnded(object)) {
        return;
    }

    const auto type = registry_->AcquireType(access_, object);
    if (!type || table_->Find(type.Value().Id()) != NetSchemaTable::NotFound ||
        warned_.Contains(type.Value().Id())) {
        return;
    }

    // 파괴한 객체도 회수할 때까지는 타입을 답한다. 필드가 아직 갖고 있는 것은 잘못이 아니다.
    if (!registry_->TryPin<Object>(access_, object)) {
        return;
    }

    (void)warned_.Add(type.Value().Id());
    Log::Warning(LogNetRepl,
                 "A replicated field refers to a {Type}, which is not replicated. Clients get null",
                 NetTypeName(type.Value()));
}

Result<void> NetServerReferences::CheckName(Name name) noexcept {
    const NetToken token = NetToken::Of(name);
    if (tokens_.Find(token) != 0) {
        return Result<void>::Success();
    }

    auto valid = ValidateNameFieldToken(names_, name, NetAllocator());
    if (valid) {
        Note(token);
    }

    return valid;
}

void NetServerReferences::Note(const NetToken& token) noexcept {
    if (isChecking_ || token.kind == NetTokenKind::None) {
        return;
    }

    if (tokens_.FindOrAdd(token) == 0 && stats_ != nullptr) {
        stats_->Add(StatReplTokensFull);
    }
}

void NetServerReferences::NoteAsset(AssetId asset) noexcept {
    Note(NetToken::Of(NetTokenKind::Asset, asset.value));
}

void NetServerReferences::NoteClass(TypeId type) noexcept {
    Note(NetToken::Of(NetTokenKind::Class, type));
}

void NetServerReferences::NoteOrigin(const NetObjectOrigin& origin) noexcept {
    Note(PrefabToken(origin));
}

} // namespace rocks::net
