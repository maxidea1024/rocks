#include "InspectorComponentEdits.h"

namespace rocks::editor {

Result<void> InspectorComponentEdits::Bind(const FieldHandle& parent,
                                           Span<const StringView> members,
                                           Allocator& allocator) noexcept {
    if (members.Size() > ui::MaxVectorComponents) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < members.Size(); ++index) {
        const FieldHandle child = parent.Child(members[index]);
        const FieldSchema* field = child.Field();
        if (field == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!IsNumericValueKind(field->value.kind)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        components[index].handle = child;
        components[index].kind = field->value.kind;
        components[index].allocator = &allocator;
    }

    count = static_cast<uint32>(members.Size());
    return Result<void>::Success();
}

void InspectorComponentEdits::BeginDrag(uint32 component) noexcept {
    if (component < count) {
        components[component].BeginDrag();
    }
}

void InspectorComponentEdits::Changed(uint32 component, double number) noexcept {
    if (component < count) {
        components[component].Changed(number);
    }
}

void InspectorComponentEdits::Committed(uint32 component, double number) noexcept {
    if (component < count) {
        components[component].Committed(number);
    }
}

void InspectorComponentEdits::DragEnd(uint32 component, double number) noexcept {
    // 확정 사건이 끌기를 끝내지 못했으면(확정 없는 끝) 여기서 끝낸다(숫자 칸과 같다).
    if (component < count && components[component].handle.IsDragging()) {
        components[component].Committed(number);
    }
}

} // namespace rocks::editor
