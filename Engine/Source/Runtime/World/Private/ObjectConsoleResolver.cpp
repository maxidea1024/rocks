#include "ObjectConsoleResolver.h"

#include "CheatConsoleText.h"

#include <Core/Guid.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueText.h>

// 객체 콘솔 참조 텍스트의 풀기·쓰기다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.5절).
namespace rocks {

using reflection_text::TextReferenceKind;

namespace {

// AssetId(Guid) 36자 표기의 byte 수다(Core Guid "{}" 표기).
constexpr usize AssetIdTextBytes = 36;

} // namespace

Result<void> ObjectConsoleResolver::Resolve(StringView text, TypeId expected,
                                            TextReferenceKind kind, FieldValue& out) noexcept {
    if (kind == TextReferenceKind::Soft) {
        const usize size = text.ByteCount();
        if (size < AssetIdTextBytes ||
            (size > AssetIdTextBytes && text.Data()[AssetIdTextBytes] != ':')) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto asset = ParseScalarText(ValueType{ValueKind::Guid, {}}, nullptr,
                                     text.SliceBytes(0, AssetIdTextBytes));
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        out.guid = asset.Value().guid;
        const usize pathStart = size > AssetIdTextBytes ? AssetIdTextBytes + 1 : size;
        return out.string.TryAssign(text.SliceBytes(pathStart, size - pathStart));
    }

    auto found = cheat_console::FindConsoleObject(registry_, access_, text);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (expected != TypeId{}) {
        auto type = registry_.AcquireType(access_, found.Value());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(expected)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    out.reference = found.Value();
    return Result<void>::Success();
}

Result<void> ObjectConsoleResolver::Format(TextReferenceKind kind, const FieldValue& value,
                                           StringBuilderBase& out) noexcept {
    if (kind != TextReferenceKind::Soft) {
        return out.TryAppendFormat("#{}:{}", value.reference.slot, value.reference.generation);
    }

    if (auto appended = out.TryAppendFormat("{}", value.guid); !appended) {
        return appended;
    }

    if (value.string.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto separated = out.TryAppend(":"); !separated) {
        return separated;
    }

    return out.TryAppend(value.string.View());
}

} // namespace rocks
