#include <Inspector/InspectorClassLayout.h>

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

InspectorLayoutBuilder::InspectorLayoutBuilder(Allocator& allocator, const TypeLease& base,
                                               Span<const ObjectHandle> targets,
                                               ObjectRegistry& registry,
                                               const ObjectAccessContext& access) noexcept
    : allocator_(allocator), base_(base), targets_(targets), registry_(registry), access_(access),
      edits_(allocator), sections_(allocator) {
}

Result<void> InspectorLayoutBuilder::EditCategory(StringView name,
                                                  InspectorCategoryPriority priority) noexcept {
    return Record(EditKind::Category, name, priority);
}

Result<void> InspectorLayoutBuilder::HideCategory(StringView name) noexcept {
    return Record(EditKind::HiddenCategory, name, InspectorCategoryPriority::Default);
}

Result<void> InspectorLayoutBuilder::HideField(StringView toolName) noexcept {
    return Record(EditKind::HiddenField, toolName, InspectorCategoryPriority::Default);
}

Result<void> InspectorLayoutBuilder::Record(EditKind kind, StringView name,
                                            InspectorCategoryPriority priority) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (edits_.Size() >= InspectorMaxLayoutEdits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Edit edit{.kind = kind, .priority = priority, .name = String(allocator_)};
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

InspectorClassLayouts::InspectorClassLayouts(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> InspectorClassLayouts::Register(TypeId type, StringView owner,
                                             InspectorClassLayoutFunction function) noexcept {
    if (type == TypeId{} || owner.IsEmpty() || function == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Entry& entry : entries_) {
        if (entry.type == type && entry.owner.View() == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyRegistered);
        }
    }

    if (entries_.Size() >= InspectorMaxClassLayouts) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Entry entry{.type = type, .owner = String(allocator_), .function = function};
    if (auto named = entry.owner.TryAssign(owner); !named) {
        return named;
    }

    return entries_.TryPushBack(Move(entry));
}

usize InspectorClassLayouts::UnregisterOwner(StringView owner) noexcept {
    usize removed = 0;
    for (usize index = entries_.Size(); index > 0; --index) {
        // 범위 안 번호라 실패하지 않는다.
        if (entries_[index - 1].owner.View() == owner && entries_.TryRemoveAt(index - 1)) {
            ++removed;
        }
    }

    return removed;
}

Result<void> InspectorClassLayouts::Apply(InspectorLayoutBuilder& layout,
                                          TypeRegistry& types) const noexcept {
    if (entries_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 기준 타입에서 뿌리까지 올라가며 lease를 쥔다(뒤에서부터 부르면 뿌리가 먼저다).
    Array<TypeLease> parents(allocator_);
    TypeId parent = layout.BaseType().Schema().baseType;
    while (parent != TypeId{}) {
        if (parents.Size() >= InspectorMaxLayoutDepth) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto acquired = types.Acquire(parent);
        if (!acquired) {
            return Result<void>::Failure(acquired.Error());
        }

        parent = acquired.Value().Schema().baseType;
        if (auto pushed = parents.TryPushBack(Move(acquired.Value())); !pushed) {
            return pushed;
        }
    }

    auto applyType = [&](const TypeLease& type) noexcept {
        for (const Entry& entry : entries_) {
            if (entry.type != type.Id()) {
                continue;
            }

            const InspectorLayoutBuilder::Marker mark = layout.Mark();
            if (auto applied = entry.function(layout); !applied) {
                layout.Rollback(mark);
                Log::Warning(LogInspector,
                             "The Inspector layout {Owner} for {Type} failed ({Error}); its "
                             "changes are discarded",
                             entry.owner.View(), type.Name(), ErrorCodeName(applied.Error()));
            }
        }
    };

    for (usize index = parents.Size(); index > 0; --index) {
        applyType(parents[index - 1]);
    }

    applyType(layout.BaseType());
    return Result<void>::Success();
}

} // namespace rocks::editor
