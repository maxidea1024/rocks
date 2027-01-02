#include <Inspector/InspectorClassLayout.h>

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/PropertyGrid/PropertyGridSection.h>

namespace rocks::editor {

InspectorClassLayouts::InspectorClassLayouts(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), sections_(allocator) {
}

Result<void> InspectorClassLayouts::Register(TypeId type, StringView owner,
                                             InspectorClassLayoutFunction function) noexcept {
    return Register(type, owner,
                    function != nullptr ? InspectorClassLayoutCall::CreateStatic(function)
                                        : InspectorClassLayoutCall());
}

Result<void> InspectorClassLayouts::Register(TypeId type, StringView owner,
                                             InspectorClassLayoutCall&& call) noexcept {
    if (type == TypeId{} || owner.IsEmpty() || !call.IsBound()) {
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

    Entry entry{.type = type, .owner = String(allocator_), .call = {}};
    if (auto named = entry.owner.TryAssign(owner); !named) {
        return named;
    }

    entry.call = Move(call);
    return entries_.TryPushBack(Move(entry));
}

Result<void>
InspectorClassLayouts::RegisterSections(StringView owner,
                                        Span<const InspectorCategorySection> sections) noexcept {
    if (owner.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const InspectorCategorySection& section : sections) {
        if (section.type.IsEmpty() || section.section.IsEmpty() || section.categories.IsEmpty() ||
            section.section == ui::PropertyGridAllSectionId ||
            section.section == ui::PropertyGridModifiedSectionId) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize before = sections_.Size();
    if (sections.Size() > InspectorMaxCategorySections - before) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 자리를 먼저 잡고 이름을 다 지은 뒤에 넣는다(실패하면 하나도 더하지 않는다).
    Array<SectionEntry> added(allocator_);
    for (const InspectorCategorySection& section : sections) {
        SectionEntry entry{.owner = String(allocator_), .section = section};
        auto stored = entry.owner.TryAssign(owner);
        if (stored) {
            stored = added.TryPushBack(Move(entry));
        }

        if (!stored) {
            return stored;
        }
    }

    if (auto reserved = sections_.TryReserve(before + added.Size()); !reserved) {
        return reserved;
    }

    for (SectionEntry& entry : added) {
        // 잡아 둔 자리라 실패하지 않는다.
        if (auto stored = sections_.TryPushBack(Move(entry)); !stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

usize InspectorClassLayouts::UnregisterOwner(StringView owner) noexcept {
    usize removed = 0;
    for (usize index = sections_.Size(); index > 0; --index) {
        if (sections_[index - 1].owner.View() == owner && sections_.TryRemoveAt(index - 1)) {
            ++removed;
        }
    }

    for (usize index = entries_.Size(); index > 0; --index) {
        // 범위 안 번호라 실패하지 않는다.
        if (entries_[index - 1].owner.View() == owner && entries_.TryRemoveAt(index - 1)) {
            ++removed;
        }
    }

    return removed;
}

Result<void>
InspectorClassLayouts::Apply(InspectorLayoutBuilder& layout, TypeRegistry& types,
                             Span<const InspectorInstanceLayout> instances) const noexcept {
    if (entries_.IsEmpty() && instances.IsEmpty()) {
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
        // 인스턴스 배치가 있으면 그 타입의 등록 함수 대신 쓴다(UE와 같다 — 29장 ST6d4).
        for (const InspectorInstanceLayout& instance : instances) {
            if (instance.type != type.Id() || !instance.customize.IsBound()) {
                continue;
            }

            const InspectorLayoutBuilder::Marker mark = layout.Mark();
            if (auto applied = instance.customize.Execute(layout); !applied) {
                layout.Rollback(mark);
                Log::Warning(LogInspector,
                             "The Inspector instance layout for {Type} failed ({Error}); its "
                             "changes are discarded",
                             type.Name(), ErrorCodeName(applied.Error()));
            }

            return;
        }

        for (const Entry& entry : entries_) {
            if (entry.type != type.Id()) {
                continue;
            }

            const InspectorLayoutBuilder::Marker mark = layout.Mark();
            if (auto applied = entry.call.Execute(layout); !applied) {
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
