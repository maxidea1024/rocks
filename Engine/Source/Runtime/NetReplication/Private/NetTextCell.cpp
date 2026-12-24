#include "NetTextCell.h"

#include <Localization/ReceivedText.h>
#include <Localization/TextHistory.h>
#include <Localization/TextKey.h>
#include <NetBase/NetMemory.h>
#include <Serialization/TextWire.h>

namespace rocks::net::text_cell {
namespace {

Result<TextWireValue> ReadWhole(Span<const uint8> bytes) noexcept {
    auto reader = ArchiveReader::Create(bytes);
    if (!reader) {
        return Result<TextWireValue>::Failure(reader.Error());
    }

    auto value = ReadTextWire(reader.Value());
    if (value && !reader.Value().AtEnd()) {
        return Result<TextWireValue>::Failure(ErrorCode::CorruptData);
    }

    return value;
}

} // namespace

Result<void> Encode(const Text& text, usize maximumBytes, Array<uint8>& out) noexcept {
    TextWireValue wire;
    Array<uint8> history(out.GetAllocator());
    if (IsComposedText(text)) {
        if (auto written = WriteTextHistory(text, history); !written) {
            return written;
        }

        wire.form = TextWireForm::Composed;
        wire.history = history.View();
    } else {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        if (view.form == TextPersistentForm::Empty) {
            return Result<void>::Success();
        }

        wire.form = static_cast<TextWireForm>(view.form);
        wire.source = view.source;
        if (view.form == TextPersistentForm::CodeLiteral) {
            wire.key = view.key;
        } else {
            wire.textId = view.id;
            wire.sourceRevision = view.sourceRevision;
        }
    }

    ArchiveWriter writer(out.GetAllocator());
    if (auto written = WriteTextWire(writer, wire); !written) {
        return written;
    }

    if (writer.View().Size() > maximumBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return out.TryAppend(writer.View());
}

bool IsValid(Span<const uint8> bytes) noexcept {
    if (bytes.IsEmpty()) {
        return true;
    }

    auto value = ReadWhole(bytes);
    if (!value) {
        return false;
    }

    switch (value.Value().form) {
    case TextWireForm::Empty:
        return false; // 빈 문구는 빈 byte 열로만 싣는다
    case TextWireForm::Invariant:
    case TextWireForm::Localized:
        return true; // UTF-8과 0인 id는 ReadTextWire가 본다
    case TextWireForm::CodeLiteral:
        return IsValidTextKey(value.Value().key);
    case TextWireForm::Composed:
        return static_cast<bool>(CheckTextHistory(value.Value().history));
    }

    return false;
}

Result<Text> Decode(Span<const uint8> bytes) noexcept {
    if (bytes.IsEmpty()) {
        return Result<Text>::Success(Text());
    }

    auto read = ReadWhole(bytes);
    if (!read) {
        return Result<Text>::Failure(read.Error());
    }

    const TextWireValue& value = read.Value();
    switch (value.form) {
    case TextWireForm::Localized:
        return Text::Localized(value.textId, value.sourceRevision, value.source);
    case TextWireForm::CodeLiteral:
        return ReadReceivedCodeText(value.key, value.source);
    case TextWireForm::Composed:
        return ReadReceivedTextHistory(value.history);
    case TextWireForm::Empty:
    case TextWireForm::Invariant:
        break;
    }

    return Result<Text>::Success(Text::FromValue(value.source));
}

} // namespace rocks::net::text_cell
