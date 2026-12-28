#include <Object/FieldValueSame.h>
#include <Localization/TextHistory.h>

// 단일 값 비교(Object/FieldValueSame.h)다.
namespace rocks {

namespace {

bool SameFieldBytes(const void* left, const void* right, usize size) noexcept {
    const auto* a = static_cast<const uint8*>(left);
    const auto* b = static_cast<const uint8*>(right);
    for (usize index = 0; index < size; ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

bool SameFieldValue(const FieldValue& left, const FieldValue& right) noexcept {
    if (left.kind != right.kind || left.present != right.present) {
        return false;
    }

    if (!left.present) {
        return true;
    }

    switch (left.kind) {
    case ValueKind::Bool:
        return left.boolean == right.boolean;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        return left.unsignedInteger == right.unsignedInteger;
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        return left.signedInteger == right.signedInteger;
    case ValueKind::Enum:
        return left.signedInteger == right.signedInteger && left.type == right.type;
    case ValueKind::Float32:
        return SameFieldBytes(&left.float32, &right.float32, sizeof(float));
    case ValueKind::Float64:
        return SameFieldBytes(&left.float64, &right.float64, sizeof(double));
    case ValueKind::Guid:
    case ValueKind::AssetId:
    case ValueKind::ClassReference:
        return left.guid == right.guid;
    case ValueKind::Utf8String:
        return left.string.View() == right.string.View();
    case ValueKind::SoftObjectReference:
        return left.guid == right.guid && left.string.View() == right.string.View();
    case ValueKind::Digest256:
        return left.digest == right.digest;
    case ValueKind::Name:
        // Name의 ==는 대소문자를 가리지 않는다. 저장하는 것은 표시 글자라 그것까지 같아야 한다.
        return left.name == right.name && left.name.displayId == right.name.displayId;
    case ValueKind::Text: {
        // 같음은 저장 형태 byte다(리플렉션 B9l — 13절). 조합 문구는 이력 구조로
        // 견준다(Docs/Design/Localization 4.9절 "LZ7 구현 규칙"). 단독 메타데이터 문구는
        // 저장할 수 없어 같다고 보지 않는다.
        if (IsComposedText(left.text)) {
            return left.text.IsIdentical(right.text);
        }

        TextPersistentView first;
        TextPersistentView second;
        return left.text.TryGetPersistentForm(first) && right.text.TryGetPersistentForm(second) &&
               first.form == second.form && first.source == second.source &&
               first.id == second.id && first.sourceRevision == second.sourceRevision;
    }
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
        return left.reference == right.reference;
    default:
        return false;
    }
}

} // namespace rocks
