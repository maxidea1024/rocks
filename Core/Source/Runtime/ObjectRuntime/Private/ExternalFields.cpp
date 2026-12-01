#include "ExternalFields.h"

// 객체 밖 필드의 등록 검증과 값 단위 dispatcher다(Docs/Design/ExternalFieldStorage.ko.md XF-D4·
// XF-D5). dispatcher 본체(host load·store 상자 흐름)는 XF3이 채운다 — 그 전에는 Unsupported다.
namespace rocks::detail {

bool IsValidExternalField(const FieldSchema& field, const RuntimeFieldOps& ops) noexcept {
    const RuntimeExternalFieldOps* external = ops.external;
    if (external == nullptr) {
        return false;
    }

    // 객체 안 접근 칸은 비어 있어야 한다 — 값 단위 칸은 등록이 dispatcher로 채운다.
    if (ops.read || ops.write || ops.writeStaged || ops.readStaged || ops.encode || ops.decode ||
        ops.path || ops.storage || ops.setter || ops.getter || ops.apply) {
        return false;
    }

    const RuntimeParameterOps* slot = external->slot;
    if (!slot || !slot->value || !slot->value->construct || !slot->value->destroy ||
        !external->encodeValue || !external->decodeValue || !external->load ||
        !external->prepareStore || !external->commitStore || !external->discardStore) {
        return false;
    }

    // 단일 값은 FieldValue 변환이 있고, aggregate는 변환 없이 상자 진입으로만 들어간다.
    const bool aggregate = FieldIsAggregate(field);
    const bool convertible = slot->read != nullptr && slot->write != nullptr;
    const bool converterless = slot->read == nullptr && slot->write == nullptr;
    if (aggregate ? (!converterless || !external->enter) : !convertible) {
        return false;
    }

    // Registry 참조를 담는 형식은 둘 수 없다 — 스크립트 상태는 GC root가 아니다(XF-D5). Event
    // 필드는 바인딩·발행 thunk가 객체 메모리의 Event를 가정하고(후속), EditorOnly는 에디터·게임
    // 빌드의 host 필드 집합을 가른다(SL이 편집 전용 스크립트 필드를 정할 때까지 거부).
    return field.kind != FieldKind::ObjectReference && field.kind != FieldKind::Event &&
           !HasFlag(field.flags, FieldFlags::EditorOnly) &&
           field.value.kind != ValueKind::ObjectReference &&
           field.element.kind != ValueKind::ObjectReference;
}

void BindExternalDispatch(RuntimeFieldOps& ops) noexcept {
    ops.read = &ExternalRead;
    ops.readStaged = &ExternalReadStaged;
    ops.writeStaged = &ExternalWriteStaged;
    ops.encode = &ExternalEncode;
    ops.decode = &ExternalDecode;
}

Result<void> ExternalRead(const RuntimeFieldOps&, ObjectRegistry&, const ObjectAccessContext&,
                          ObjectHandle, FieldValue&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> ExternalReadStaged(const RuntimeFieldOps&, ConstructionContext&, ObjectHandle,
                                FieldValue&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> ExternalWriteStaged(const RuntimeFieldOps&, ConstructionContext&, ObjectHandle,
                                 const FieldValue&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<uint32> ExternalEncode(const RuntimeFieldOps&, ObjectRegistry*, const ObjectAccessContext&,
                              ObjectHandle, ArchiveWriter&, FieldEncodeContext&) noexcept {
    return Result<uint32>::Failure(ErrorCode::Unsupported);
}

Result<void> ExternalDecode(const RuntimeFieldOps&, ConstructionContext*, ObjectHandle,
                            const FieldView&, FieldDecodeContext&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> ExternalWrite(const RuntimeFieldOps&, ObjectRegistry&, const ObjectAccessContext&,
                           ObjectHandle, const FieldValue&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::detail
