#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::editor {

InspectorLayoutBuilder::InspectorLayoutBuilder(Allocator& allocator, const TypeLease& base,
                                               Span<const ObjectHandle> targets,
                                               ObjectRegistry& registry,
                                               const ObjectAccessContext& access) noexcept
    : allocator_(allocator), base_(base), targets_(targets), registry_(registry), access_(access),
      edits_(allocator), sections_(allocator) {
}

Result<void> InspectorLayoutBuilder::EditCategory(StringView name,
                                                  InspectorCategoryPriority priority,
                                                  Text displayName) noexcept {
    return Record(EditKind::Category, name, priority, Move(displayName));
}

Result<void> InspectorLayoutBuilder::HideCategory(StringView name) noexcept {
    return Record(EditKind::HiddenCategory, name, InspectorCategoryPriority::Default, Text());
}

Result<void> InspectorLayoutBuilder::HideField(StringView toolName) noexcept {
    return Record(EditKind::HiddenField, toolName, InspectorCategoryPriority::Default, Text());
}

Result<void> InspectorLayoutBuilder::RestrictFieldClass(StringView toolName, TypeId base) noexcept {
    if (base == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Record(EditKind::FieldClass, toolName, InspectorCategoryPriority::Default, Text(), base);
}

Result<void> InspectorLayoutBuilder::Record(EditKind kind, StringView name,
                                            InspectorCategoryPriority priority, Text displayName,
                                            TypeId type) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (edits_.Size() >= InspectorMaxLayoutEdits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Edit edit{.kind = kind,
              .priority = priority,
              .name = String(allocator_),
              .displayName = Move(displayName),
              .type = type};
    if (auto named = edit.name.TryAssign(name); !named) {
        return named;
    }

    return edits_.TryPushBack(Move(edit));
}

InspectorCategoryPriority InspectorLayoutBuilder::PriorityOf(StringView category) const noexcept {
    // 마지막 기록이 이긴다(파생 배치가 부모 뒤에 불린다).
    for (usize index = edits_.Size(); index > 0; --index) {
        const Edit& edit = edits_[index - 1];
        if (edit.kind == EditKind::Category && edit.name.View() == category) {
            return edit.priority;
        }
    }

    return InspectorCategoryPriority::Default;
}

const Text* InspectorLayoutBuilder::CategoryDisplayNameOf(StringView category) const noexcept {
    // 비지 않은 표시 이름의 마지막 기록이 이긴다(우선순위만 바꾼 파생 배치가 부모 이름을 지우지
    // 않는다).
    for (usize index = edits_.Size(); index > 0; --index) {
        const Edit& edit = edits_[index - 1];
        if (edit.kind == EditKind::Category && edit.name.View() == category &&
            !edit.displayName.IsEmpty()) {
            return &edit.displayName;
        }
    }

    return nullptr;
}

bool InspectorLayoutBuilder::IsCategoryHidden(StringView category) const noexcept {
    for (const Edit& edit : edits_) {
        if (edit.kind == EditKind::HiddenCategory && edit.name.View() == category) {
            return true;
        }
    }

    return false;
}

bool InspectorLayoutBuilder::IsFieldHidden(StringView toolName) const noexcept {
    for (const Edit& edit : edits_) {
        if (edit.kind == EditKind::HiddenField && edit.name.View() == toolName) {
            return true;
        }
    }

    return false;
}

TypeId InspectorLayoutBuilder::FieldClassOf(StringView toolName) const noexcept {
    // 마지막 기록이 이긴다(파생 배치가 부모 뒤에 불린다).
    for (usize index = edits_.Size(); index > 0; --index) {
        const Edit& edit = edits_[index - 1];
        if (edit.kind == EditKind::FieldClass && edit.name.View() == toolName) {
            return edit.type;
        }
    }

    return TypeId{};
}

Result<void>
InspectorLayoutBuilder::AddObjectSection(const InspectorObjectSection& section) noexcept {
    if (section.category.IsEmpty() || section.field.IsEmpty() || section.objects.IsEmpty() ||
        section.rows.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const InspectorSectionRow& row : section.rows) {
        if (row.member.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (sections_.Size() >= InspectorMaxObjectSections ||
        section.rows.Size() > InspectorMaxSectionRows ||
        section.objects.Size() > InspectorMaxTargets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Section recorded{.category = String(allocator_),
                     .objects = Array<ObjectHandle>(allocator_),
                     .field = String(allocator_),
                     .rows = Array<SectionRow>(allocator_)};
    if (auto named = recorded.category.TryAssign(section.category); !named) {
        return named;
    }

    if (auto named = recorded.field.TryAssign(section.field); !named) {
        return named;
    }

    if (auto copied = recorded.objects.TryAppend(section.objects); !copied) {
        return copied;
    }

    for (const InspectorSectionRow& row : section.rows) {
        SectionRow copy{
            .member = String(allocator_), .name = row.name, .keepsRatio = row.keepsRatio};
        if (auto named = copy.member.TryAssign(row.member); !named) {
            return named;
        }

        if (auto pushed = recorded.rows.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return sections_.TryPushBack(Move(recorded));
}

void InspectorLayoutBuilder::Rollback(Marker mark) noexcept {
    // 범위 안 삭제라 실패하지 않는다.
    if (mark.edits < edits_.Size()) {
        (void)edits_.TryRemoveAt(mark.edits, edits_.Size() - mark.edits);
    }

    if (mark.sections < sections_.Size()) {
        (void)sections_.TryRemoveAt(mark.sections, sections_.Size() - mark.sections);
    }
}

} // namespace rocks::editor
