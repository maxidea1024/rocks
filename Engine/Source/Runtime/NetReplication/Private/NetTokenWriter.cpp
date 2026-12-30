#include "NetTokenWriter.h"

#include "NetOriginWire.h"
#include "NetServerReferences.h"
#include "NetStateWire.h"

#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetTransport/NetPacketWriter.h>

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

NetTokenWriter::NetTokenWriter(NetServerReferences& shared, NamePool* names) noexcept
    : NetPartialReferences(names), shared_(&shared), defined_(NetAllocator()),
      inFrame_(NetAllocator()) {
}

Result<void> NetTokenWriter::TryReserve(uint32 maxTokens) noexcept {
    // 번호는 1부터 maxTokens까지다.
    if (auto sized = inFrame_.TryResize(maxTokens / KnownWordBits + 1); !sized) {
        return sized;
    }

    return defined_.TryReserve(NetMaxPacketItems);
}

void NetTokenWriter::MarkKnown(Array<uint64>& known, uint32 number) noexcept {
    (void)SetKnown(known, number);
}

void NetTokenWriter::BeginFrame(const Array<uint64>& known, NetStatBlock* stats) noexcept {
    recordStart_ = 0;
    RollBackRecord();
    known_ = &known;
    stats_ = stats;
    definitionBits_ = 0;
    BeginRecord(0);
}

void NetTokenWriter::BeginRecord(usize maxDefinitions) noexcept {
    recordStart_ = defined_.Size();
    recordLimit_ = maxDefinitions;
    recordStartBits_ = definitionBits_;
}

void NetTokenWriter::RollBackRecord() noexcept {
    for (const uint32 number : RecordDefinitions()) {
        inFrame_[number / KnownWordBits] &= ~(uint64{1} << (number % KnownWordBits));
    }

    (void)defined_.TryResize(recordStart_); // 줄이기는 실패하지 않는다
    definitionBits_ = recordStartBits_;
}

bool NetTokenWriter::TryDefine(uint32 number) noexcept {
    if (defined_.Size() - recordStart_ >= recordLimit_ ||
        !defined_.TryEnsureCapacity(defined_.Size() + 1) || !SetKnown(inFrame_, number)) {
        return false;
    }

    (void)defined_.TryPushBack(number);
    return true;
}

void NetTokenWriter::WriteToken(NetBitWriter& writer, const NetToken& token) noexcept {
    const auto writeForm = [&](NetTokenForm form) noexcept {
        writer.WriteBits(static_cast<uint8>(form), NetTokenFormBits);
    };
    if (token.kind == NetTokenKind::None) {
        writeForm(NetTokenForm::Null);
        return;
    }

    const uint32 number = shared_->NumberOf(token);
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

void NetTokenWriter::WriteObject(NetBitWriter& writer,
                                 const NetObjectReference& reference) noexcept {
    if (!reference.IsPlaced()) {
        WriteObjectReference(writer, reference, shared_->IndexBits());
        return;
    }

    // 자리 0은 쓰지 않으므로 표지로 쓴다. 번호로 가리키는 보통의 참조는 길어지지 않는다.
    writer.WriteBool(true);
    writer.WriteBits(0, shared_->IndexBits());
    WriteToken(writer, NetToken::Of(shared_->PlacedNames().At(reference.part).name));
}

void NetTokenWriter::WriteName(NetBitWriter& writer, Name name) noexcept {
    WriteToken(writer, NetToken::Of(name));
}

void NetTokenWriter::WriteAsset(NetBitWriter& writer, AssetId asset) noexcept {
    WriteToken(writer, NetToken::Of(NetTokenKind::Asset, asset.value));
}

void NetTokenWriter::WriteClass(NetBitWriter& writer, TypeId type) noexcept {
    WriteToken(writer, NetToken::Of(NetTokenKind::Class, type));
}

void NetTokenWriter::WriteOrigin(NetBitWriter& writer, const NetObjectOrigin& origin) noexcept {
    WriteToken(writer, PrefabToken(origin));
    WriteOriginPlace(writer, origin);
}

} // namespace rocks::net
