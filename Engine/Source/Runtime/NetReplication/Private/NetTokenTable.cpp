#include "NetTokenTable.h"

#include <Core/Assert.h>
#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <Object/NameField.h>

namespace rocks::net {

namespace {

// 받는 쪽의 표를 한 번에 늘리는 단위다.
constexpr usize TokenGrowth = 256;

constexpr uint32 LayoutBits = sizeof(NetToken::layout) * NetBitsPerByte;

Result<NetToken> ReadNameContent(NetBitReader& reader, NamePool* names,
                                 NetReceivedTokens& tokens) noexcept {
    using Read = Result<NetToken>;
    const uint64 size = reader.ReadVarUInt();
    if (reader.HasFailed() || size == 0 || size > MaxNameFieldBytes ||
        size > reader.RemainingBits() / NetBitsPerByte) {
        reader.MarkFailed();
        return Read::Success(NetToken{});
    }

    uint8 bytes[MaxNameFieldBytes];
    reader.ReadBytes(Span<uint8>(bytes, static_cast<usize>(size)));
    const StringView text(reinterpret_cast<const char*>(bytes), static_cast<usize>(size));
    if (auto valid = ValidateNameFieldText(text, NetAllocator()); !valid) {
        if (valid.Error() != ErrorCode::InvalidArgument) {
            return Read::Failure(valid.Error());
        }

        reader.MarkFailed();
        return Read::Success(NetToken{});
    }

    if (IsNoneNameText(text)) {
        reader.MarkFailed(); // None은 Null로 온다
        return Read::Success(NetToken{});
    }

    if (names == nullptr) {
        return Read::Failure(ErrorCode::Unsupported);
    }

    auto name = tokens.TryIntern(*names, text);
    return name ? Read::Success(NetToken::Of(name.Value())) : Read::Failure(name.Error());
}

Result<NetToken> ReadContent(NetBitReader& reader, NetTokenKind kind, NamePool* names,
                             NetReceivedTokens& tokens) noexcept {
    if (kind == NetTokenKind::Name) {
        return ReadNameContent(reader, names, tokens);
    }

    Guid id;
    id.high = reader.ReadBits(NetMaxFieldBits);
    id.low = reader.ReadBits(NetMaxFieldBits);
    if (id == Guid{}) {
        reader.MarkFailed();
    }

    if (kind == NetTokenKind::Prefab) {
        const auto layout = static_cast<uint32>(reader.ReadBits(LayoutBits));
        return Result<NetToken>::Success(NetToken{.kind = kind, .id = id, .layout = layout});
    }

    if (kind != NetTokenKind::Placed) {
        return Result<NetToken>::Success(NetToken::Of(kind, id));
    }

    const uint64 index = reader.ReadVarUInt();
    const auto layout = static_cast<uint32>(reader.ReadBits(LayoutBits));
    if (index > NetPlacedName::MaxIndex) {
        reader.MarkFailed();
    }

    return Result<NetToken>::Success(NetToken::Of(
        NetPlacedName{.entity = id, .index = static_cast<uint32>(index), .layout = layout}));
}

} // namespace

NetTokenTable::NetTokenTable(uint32 limit) noexcept : numbers_(NetAllocator()), limit_(limit) {
}

uint32 NetTokenTable::FindOrAdd(const NetToken& token) noexcept {
    if (const uint32* known = numbers_.Find(token); known != nullptr) {
        return *known;
    }

    const uint32 number = Count() + 1;
    return number <= limit_ && numbers_.Insert(token, number) ? number : 0;
}

NetReceivedTokens::NetReceivedTokens(uint32 maxNewNames) noexcept
    : tokens_(NetAllocator()), maxNewNames_(maxNewNames) {
}

Result<Name> NetReceivedTokens::TryIntern(NamePool& names, StringView text) noexcept {
    // 표기까지 같은 이름이 이미 있으면 표가 늘지 않는다.
    if (const auto known = names.TryFind(text)) {
        const auto lease = names.Acquire(known.Value());
        if (lease && lease.Value().View() == text) {
            return Result<Name>::Success(known.Value());
        }
    }

    if (newNames_ == maxNewNames_) {
        return Result<Name>::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = names.TryIntern(text);
    newNames_ += made ? 1 : 0;
    return made;
}

Result<void> NetReceivedTokens::TryDefine(uint32 number, const NetToken& token) noexcept {
    ROCKS_ASSERT(number != 0 && number <= NetMaxTokens);
    if (number > tokens_.Size()) {
        if (auto grown = tokens_.TryResize((number + TokenGrowth - 1) / TokenGrowth * TokenGrowth);
            !grown) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    NetToken& known = tokens_[number - 1];
    if (known.kind != NetTokenKind::None && !(known == token)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    known = token;
    return Result<void>::Success();
}

const NetToken* NetReceivedTokens::Find(uint32 number, NetTokenKind kind) const noexcept {
    return number != 0 && number <= tokens_.Size() && tokens_[number - 1].kind == kind
               ? &tokens_[number - 1]
               : nullptr;
}

void WriteTokenContent(NetBitWriter& writer, const NetToken& token, StringView text) noexcept {
    if (token.kind == NetTokenKind::Name) {
        writer.WriteVarUInt(text.ByteCount());
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
        return;
    }

    writer.WriteBits(token.id.high, NetMaxFieldBits);
    writer.WriteBits(token.id.low, NetMaxFieldBits);
    if (token.kind == NetTokenKind::Placed) {
        writer.WriteVarUInt(token.placedIndex);
    }

    if (token.kind == NetTokenKind::Placed || token.kind == NetTokenKind::Prefab) {
        writer.WriteBits(token.layout, LayoutBits);
    }
}

Result<NetToken> ReadToken(NetBitReader& reader, NetTokenKind kind, NamePool* names,
                           NetReceivedTokens& tokens) noexcept {
    const auto form = static_cast<NetTokenForm>(reader.ReadBits(NetTokenFormBits));
    uint64 number = 0;
    if (form == NetTokenForm::Known || form == NetTokenForm::Define) {
        number = reader.ReadVarUInt();
        if (number == 0 || number > NetMaxTokens) {
            reader.MarkFailed();
        }
    }

    if (reader.HasFailed() || form == NetTokenForm::Null) {
        return Result<NetToken>::Success(NetToken{});
    }

    if (form == NetTokenForm::Known) {
        const NetToken* known = tokens.Find(static_cast<uint32>(number), kind);
        if (known == nullptr) {
            reader.MarkFailed();
        }

        return Result<NetToken>::Success(known != nullptr ? *known : NetToken{});
    }

    auto content = ReadContent(reader, kind, names, tokens);
    if (!content || reader.HasFailed() || form == NetTokenForm::Literal) {
        return content;
    }

    if (auto defined = tokens.TryDefine(static_cast<uint32>(number), content.Value()); !defined) {
        if (defined.Error() != ErrorCode::CorruptData) {
            return Result<NetToken>::Failure(defined.Error());
        }

        reader.MarkFailed();
    }

    return content;
}

} // namespace rocks::net
