#include "NetServerReferences.h"

#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerReplication.h>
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
                                         const NetSchemaTable& table, uint32 indexBits,
                                         uint32 maxTokens) noexcept
    : NetPartialReferences(registry.Names()), replication_(&replication), registry_(&registry),
      access_(access), table_(&table), tokens_(maxTokens), defined_(NetAllocator()),
      inFrame_(NetAllocator()), warned_(NetAllocator()), indexBits_(indexBits) {
}

void NetServerReferences::ResetTokens() noexcept {
    tokens_.Clear();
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

NetObjectReference NetServerReferences::FindObject(ObjectHandle object) noexcept {
    const NetObjectReference reference = replication_->FindReference(object);
    if (reference.IsNull()) {
        WarnUnreplicated(object); // 곧 등록할 객체나 이미 없어진 객체면 알리지 않는다
    }

    return reference;
}

bool NetServerReferences::HasObject(const NetObjectReference& reference) noexcept {
    return replication_->HasPart(reference);
}

void NetServerReferences::WarnUnreplicated(ObjectHandle object) noexcept {
    const auto type = registry_->AcquireType(access_, object);
    if (!type || table_->Find(type.Value().Id()) != NetSchemaTable::NotFound ||
        warned_.Contains(type.Value().Id())) {
        return;
    }

    (void)warned_.Add(type.Value().Id());
    const auto& name = type.Value().Schema().name;
    Log::Warning(LogNetRepl,
                 "A replicated field refers to a {Type}, which is not replicated. Clients get null",
                 StringView(name.Data(), name.Size()));
}

void NetServerReferences::WriteObject(NetBitWriter& writer,
                                      const NetObjectReference& reference) noexcept {
    WriteObjectReference(writer, reference, indexBits_);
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

} // namespace rocks::net
