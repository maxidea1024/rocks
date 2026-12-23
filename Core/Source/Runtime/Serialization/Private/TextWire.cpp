#include <Serialization/TextWire.h>
#include <Base/Endian.h>
#include <Platform/Memory.h>

#include "WireInternal.h"

namespace rocks {
namespace {

// 형태에 맞는 칸만 채운 값인지 본다(쓰기 전 검사).
bool IsConsistent(const TextWireValue& value) noexcept {
    const bool localizedFields = value.textId != Guid{} || value.sourceRevision != 0;
    const bool key = !value.key.IsEmpty();
    if ((value.form == TextWireForm::Composed) == value.history.IsEmpty()) {
        return false;
    }

    switch (value.form) {
    case TextWireForm::Empty:
        return value.source.ByteCount() == 0 && !localizedFields && !key;
    case TextWireForm::Invariant:
        return !localizedFields && !key;
    case TextWireForm::Localized:
        return value.textId != Guid{} && value.sourceRevision != 0 && !key;
    case TextWireForm::CodeLiteral:
        return !localizedFields && key && value.key.ByteCount() <= TextWireMaxKeyBytes &&
               value.key.IsValidUtf8();
    case TextWireForm::Composed:
        return value.source.ByteCount() == 0 && !localizedFields && !key;
    }

    return false;
}

// CodeLiteral 내용(String 키 + String 원문)을 읽는다. 실패한 칸의 오류를 돌려준다(cursor 복원은
// 호출자).
Result<TextWireValue> ReadCodeLiteral(ArchiveReader& in) noexcept {
    auto key = in.ReadStringView();
    if (!key) {
        return Result<TextWireValue>::Failure(key.Error());
    }

    if (key.Value().IsEmpty() || key.Value().ByteCount() > TextWireMaxKeyBytes) {
        return Result<TextWireValue>::Failure(ErrorCode::CorruptData);
    }

    auto source = in.ReadStringView();
    if (!source) {
        return Result<TextWireValue>::Failure(source.Error());
    }

    TextWireValue value;
    value.form = TextWireForm::CodeLiteral;
    value.key = key.Value();
    value.source = source.Value();
    return Result<TextWireValue>::Success(value);
}

// Localized 내용(Guid + U64 + String)을 읽는다. 실패한 칸의 오류를 돌려준다(cursor 복원은 호출자).
Result<TextWireValue> ReadLocalized(ArchiveReader& in) noexcept {
    TextWireValue value;
    value.form = TextWireForm::Localized;
    auto id = in.ReadGuid();
    if (!id) {
        return Result<TextWireValue>::Failure(id.Error());
    }

    if (id.Value() == Guid{}) {
        return Result<TextWireValue>::Failure(ErrorCode::CorruptData);
    }

    auto revision = in.ReadU64();
    if (!revision) {
        return Result<TextWireValue>::Failure(revision.Error());
    }

    if (revision.Value() == 0) {
        return Result<TextWireValue>::Failure(ErrorCode::CorruptData);
    }

    auto source = in.ReadStringView();
    if (!source) {
        return Result<TextWireValue>::Failure(source.Error());
    }

    value.textId = id.Value();
    value.sourceRevision = revision.Value();
    value.source = source.Value();
    return Result<TextWireValue>::Success(value);
}

} // namespace

Result<void> WriteTextWire(ArchiveWriter& out, const TextWireValue& value) noexcept {
    if (!IsConsistent(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 고정 칸(형태 + Localized의 Guid·U64 또는 CodeLiteral의 키 String + 원문 길이)을 prefix 하나로
    // 모아 원문과 함께 한 번에 붙인다. 원문이 out 자신의 View를 가리켜도 Append가 성장 뒤 위치를
    // 보정하고, 실패하면 out은 호출 전 byte 그대로다(Write*와 같은 규약). 키는 짧아(상한
    // TextWireMaxKeyBytes) prefix에 복사한다.
    uint8 prefix[1 + detail::LengthPrefixBytes + TextWireMaxKeyBytes + detail::LengthPrefixBytes];
    static_assert(sizeof(prefix) >= 1 + 16 + 8 + detail::LengthPrefixBytes);
    usize used = 0;
    prefix[used++] = static_cast<uint8>(value.form);
    if (value.form == TextWireForm::CodeLiteral) {
        StoreLittleEndian<uint64>(prefix + used, static_cast<uint64>(value.key.ByteCount()));
        used += detail::LengthPrefixBytes;
        platform::MemoryCopy(prefix + used, value.key.Data(), value.key.ByteCount());
        used += value.key.ByteCount();
    }

    if (value.form == TextWireForm::Localized) {
        StoreLittleEndian<uint64>(prefix + used, value.textId.high);
        StoreLittleEndian<uint64>(prefix + used + 8, value.textId.low);
        StoreLittleEndian<uint64>(prefix + used + 16, value.sourceRevision);
        used += 24;
    }

    if (value.form == TextWireForm::Composed) {
        StoreLittleEndian<uint64>(prefix + used, static_cast<uint64>(value.history.Size()));
        used += detail::LengthPrefixBytes;
        return detail::WireAccess::Append(out, Span<const uint8>(prefix, used), value.history,
                                          false);
    }

    Span<const uint8> source;
    if (value.form != TextWireForm::Empty) {
        StoreLittleEndian<uint64>(prefix + used, static_cast<uint64>(value.source.ByteCount()));
        used += detail::LengthPrefixBytes;
        source = Span<const uint8>(reinterpret_cast<const uint8*>(value.source.Data()),
                                   value.source.ByteCount());
    }

    return detail::WireAccess::Append(out, Span<const uint8>(prefix, used), source,
                                      value.form != TextWireForm::Empty);
}

Result<TextWireValue> ReadTextWire(ArchiveReader& in) noexcept {
    const usize start = in.Position();
    auto form = in.ReadU8();
    if (!form) {
        return Result<TextWireValue>::Failure(form.Error());
    }

    Result<TextWireValue> value = Result<TextWireValue>::Failure(ErrorCode::CorruptData);
    switch (form.Value()) {
    case static_cast<uint8>(TextWireForm::Empty):
        return Result<TextWireValue>::Success(TextWireValue{});
    case static_cast<uint8>(TextWireForm::Invariant): {
        auto source = in.ReadStringView();
        if (source) {
            TextWireValue invariant;
            invariant.form = TextWireForm::Invariant;
            invariant.source = source.Value();
            return Result<TextWireValue>::Success(invariant);
        }

        value = Result<TextWireValue>::Failure(source.Error());
        break;
    }
    case static_cast<uint8>(TextWireForm::Localized):
        value = ReadLocalized(in);
        if (value) {
            return value;
        }

        break;
    case static_cast<uint8>(TextWireForm::CodeLiteral):
        value = ReadCodeLiteral(in);
        if (value) {
            return value;
        }

        break;
    case static_cast<uint8>(TextWireForm::Composed): {
        auto history = in.ReadBytes();
        if (history && !history.Value().IsEmpty()) {
            TextWireValue composed;
            composed.form = TextWireForm::Composed;
            composed.history = history.Value();
            return Result<TextWireValue>::Success(composed);
        }

        if (!history) {
            value = Result<TextWireValue>::Failure(history.Error());
        }

        break;
    }
    default:
        break;
    }

    detail::WireAccess::Rewind(in, start);
    return value;
}

} // namespace rocks
