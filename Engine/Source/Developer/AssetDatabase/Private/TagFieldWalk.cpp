#include "TagFieldWalk.h"

namespace rocks {

namespace {

// view(struct)의 멤버가 찾는 값을 담을 수 있는지다(대상 struct 멤버로 내려간다). knownFalse는
// 거짓으로 판정한 struct id다 — 같은 struct를 여러 필드가 써도 하위 트리를 한 번만 본다. 오류: 할당
// 실패.
Result<bool> StructMayCarryField(StructView view, TagFieldPredicate carries,
                                 Array<TypeId>& knownFalse) noexcept {
    const TypeSchema& schema = view.Schema();
    for (TypeId known : knownFalse) {
        if (known == schema.id) {
            return Result<bool>::Success(false);
        }
    }

    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        if (carries(field)) {
            return Result<bool>::Success(true);
        }

        if (FieldTargetType(field).kind == ValueKind::Struct) {
            auto inner = StructMayCarryField(view.FieldStruct(index), carries, knownFalse);
            if (!inner || inner.Value()) {
                return inner;
            }
        }
    }

    if (auto pushed = knownFalse.TryPushBack(schema.id); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<bool> TypeMayCarryField(const TypeLease& type, TagFieldPredicate carries,
                               Allocator& allocator) noexcept {
    Array<TypeId> knownFalse(allocator);
    const TypeSchema& schema = type.Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        if (carries(field)) {
            return Result<bool>::Success(true);
        }

        if (FieldTargetType(field).kind == ValueKind::Struct) {
            auto inner = StructMayCarryField(type.FieldStruct(index), carries, knownFalse);
            if (!inner || inner.Value()) {
                return inner;
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> FieldPathVisitor::BeginStruct() noexcept {
    Open();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::EndStruct() noexcept {
    Close();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::Field(StringView, const FieldSchema& field, uint32 flags) noexcept {
    return steps_.TryPushBack(Step{&field, HasFlag(flags, FieldFlags::EditorOnly), 0});
}

Result<void> FieldPathVisitor::Value(const FieldValue& value) noexcept {
    Result<void> seen = OnValue(value);
    Complete();
    return seen;
}

Result<void> FieldPathVisitor::Absent() noexcept {
    Complete();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::Bytes(Span<const uint8>) noexcept {
    Complete();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::BeginArray(usize) noexcept {
    Open();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::EndArray() noexcept {
    Close();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::BeginSet(usize) noexcept {
    Open();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::EndSet() noexcept {
    Close();
    return Result<void>::Success();
}

Result<void> FieldPathVisitor::BeginMap(usize) noexcept {
    Open();
    return Result<void>::Success();
}

// 키 뒤에 그 항목의 값이 오므로 단계를 내리지 않는다.
Result<void> FieldPathVisitor::MapKey(const FieldValue& key) noexcept {
    return OnValue(key);
}

Result<void> FieldPathVisitor::EndMap() noexcept {
    Close();
    return Result<void>::Success();
}

// 내용 struct가 뒤따른다(BeginStruct가 단계를 연다).
Result<void> FieldPathVisitor::Instanced(TypeId, StringView) noexcept {
    return Result<void>::Success();
}

// 대상 뿌리 struct(단계 없음)는 세지 않는다.
void FieldPathVisitor::Open() noexcept {
    if (!steps_.IsEmpty()) {
        ++steps_[steps_.Size() - 1].open;
    }
}

void FieldPathVisitor::Close() noexcept {
    if (!steps_.IsEmpty() && --steps_[steps_.Size() - 1].open == 0) {
        (void)steps_.TryPopBack();
    }
}

// 단일 값이 끝났다. 그 값이 필드 값 자체(열린 묶음 없음)면 단계를 내린다.
void FieldPathVisitor::Complete() noexcept {
    if (!steps_.IsEmpty() && steps_[steps_.Size() - 1].open == 0) {
        (void)steps_.TryPopBack();
    }
}

} // namespace rocks
