#include "NetServerReferences.h"

#include "NetOriginWire.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateCapture.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/NameField.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {

namespace {

constexpr uint32 KnownWordBits = 64;

bool TestKnown(const Array<uint64>& known, uint32 number) noexcept {
    const usize word = number / KnownWordBits;
    return word < known.Size() && (known[word] >> (number % KnownWordBits) & 1) != 0;
}

Result<void> SetKnown(Array<uint64>& known, uint32 number) noexcept {
    const usize word = number / KnownWordBits;
    if (word >= known.Size()) {
        if (auto grown = known.TryResize(word + 1); !grown) {
            return grown;
        }
    }

    known[word] |= uint64{1} << (number % KnownWordBits);
    return Result<void>::Success();
}

} // namespace

NetServerReferences::NetServerReferences(const NetServerReplication& replication,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const NetSchemaTable& table, NetPlacedDirectory* directory,
                                         uint32 indexBits, uint32 maxTokens) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), table_(&table), tokens_(maxTokens), defined_(NetAllocator()),
      inFrame_(NetAllocator()), warned_(NetAllocator()), directory_(directory),
      indexBits_(indexBits) {
}

void NetServerReferences::MarkKnown(Array<uint64>& known, uint32 number) noexcept {
    (void)SetKnown(known, number);
}

void NetServerReferences::BeginFrame(const Array<uint64>& known, NetStatBlock* stats) noexcept {
    recordStart_ = 0;
    RollBackRecord();
    known_ = &known;
    stats_ = stats;
    definitionBits_ = 0;
    BeginRecord(0);
}

void NetServerReferences::BeginRecord(usize maxDefinitions) noexcept {
    recordStart_ = defined_.Size();
    recordLimit_ = maxDefinitions;
    recordStartBits_ = definitionBits_;
}

void NetServerReferences::RollBackRecord() noexcept {
    for (const uint32 number : RecordDefinitions()) {
        inFrame_[number / KnownWordBits] &= ~(uint64{1} << (number % KnownWordBits));
    }

    (void)defined_.TryResize(recordStart_); // 줄이기는 실패하지 않는다
    definitionBits_ = recordStartBits_;
}

bool NetServerReferences::TryDefine(uint32 number) noexcept {
    if (defined_.Size() - recordStart_ >= recordLimit_ ||
        !defined_.TryEnsureCapacity(defined_.Size() + 1) || !SetKnown(inFrame_, number)) {
        return false;
    }

    (void)defined_.TryPushBack(number);
    return true;
}

void NetServerReferences::WriteToken(NetBitWriter& writer, const NetToken& token) noexcept {
    const auto writeForm = [&](NetTokenForm form) noexcept {
        writer.WriteBits(static_cast<uint8>(form), NetTokenFormBits);
    };
    if (token.kind == NetTokenKind::None) {
        writeForm(NetTokenForm::Null);
        return;
    }

    const uint32 number = tokens_.FindOrAdd(token);
    if (number != 0 && (TestKnown(*known_, number) || TestKnown(inFrame_, number))) {
        writeForm(NetTokenForm::Known);
        writer.WriteVarUInt(number);
        return;
    }

    if (number == 0 && stats_ != nullptr) {
        stats_->Add(StatReplTokensFull);
    }

    const usize start = writer.BitPosition();
    const bool defines = number != 0 && TryDefine(number);
    writeForm(defines ? NetTokenForm::Define : NetTokenForm::Literal);
    if (defines) {
        writer.WriteVarUInt(number);
    }

    if (token.kind == NetTokenKind::Name) {
        const NameLease text = TextOf(token.name);
        WriteTokenContent(writer, token, text.View());
    } else {
        WriteTokenContent(writer, token, {});
    }

    definitionBits_ += writer.BitPosition() - start;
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

void NetServerReferences::WriteObject(NetBitWriter& writer,
                                      const NetObjectReference& reference) noexcept {
    if (!reference.IsPlaced()) {
        WriteObjectReference(writer, reference, indexBits_);
        return;
    }

    // 자리 0은 쓰지 않으므로 표지로 쓴다. 번호로 가리키는 보통의 참조는 길어지지 않는다.
    writer.WriteBool(true);
    writer.WriteBits(0, indexBits_);
    WriteToken(writer, NetToken::Of(placed_.At(reference.part).name));
}

Result<void> NetServerReferences::CheckName(Name name) noexcept {
    return tokens_.Contains(NetToken::Of(name))
               ? Result<void>::Success()
               : ValidateNameFieldToken(names_, name, NetAllocator());
}

void NetServerReferences::WriteName(NetBitWriter& writer, Name name) noexcept {
    WriteToken(writer, NetToken::Of(name));
}

void NetServerReferences::WriteAsset(NetBitWriter& writer, AssetId asset) noexcept {
    WriteToken(writer, NetToken::Of(NetTokenKind::Asset, asset.value));
}

void NetServerReferences::WriteClass(NetBitWriter& writer, TypeId type) noexcept {
    WriteToken(writer, NetToken::Of(NetTokenKind::Class, type));
}

void NetServerReferences::WriteOrigin(NetBitWriter& writer,
                                      const NetObjectOrigin& origin) noexcept {
    WriteToken(writer, PrefabToken(origin));
    WriteOriginPlace(writer, origin);
}

} // namespace rocks::net
