#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <Object/TypeRegistry.h>

// 원본의 구획 단추 몫이다(Docs/Design/RocksStrata 29장 ST6d32 — UE SDetailsView::GetAllSections와
// FPropertyEditorModule::FindSectionsForCategory).
namespace rocks::editor {

namespace {

// 늘 맨 앞에 오는 구획이다.
constexpr StringView GeneralSection = "General";

StringView ToolNameOf(const TypeSchema& schema) noexcept {
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(name.Data(), name.Size());
}

char FoldCategoryByte(char byte) noexcept {
    return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + ('a' - 'A')) : byte;
}

// 빈칸과 대소문자를 가리지 않고 같은 범주인지다(UE는 빈칸을 뺀 FName으로 찾는다).
bool IsSameCategory(StringView left, StringView right) noexcept {
    usize a = 0;
    usize b = 0;
    while (true) {
        while (a < left.ByteCount() && left.Data()[a] == ' ') {
            ++a;
        }

        while (b < right.ByteCount() && right.Data()[b] == ' ') {
            ++b;
        }

        if (a == left.ByteCount() || b == right.ByteCount()) {
            return a == left.ByteCount() && b == right.ByteCount();
        }

        if (FoldCategoryByte(left.Data()[a]) != FoldCategoryByte(right.Data()[b])) {
            return false;
        }

        ++a;
        ++b;
    }
}

bool HasCategory(const InspectorCategorySection& section, StringView category) noexcept {
    for (const StringView known : section.categories) {
        if (IsSameCategory(known, category)) {
            return true;
        }
    }

    return false;
}

// left 단추가 right 앞인지다: General, order, 이름 순서.
bool ComesBefore(const InspectorCategorySection& left,
                 const InspectorCategorySection& right) noexcept {
    if ((left.section == GeneralSection) != (right.section == GeneralSection)) {
        return left.section == GeneralSection;
    }

    if (left.order != right.order) {
        return left.order < right.order;
    }

    return CompareIgnoringAsciiCase(left.section, right.section) < 0;
}

} // namespace

bool InspectorSource::OffersSections() const noexcept {
    return layouts_ != nullptr && layouts_->SectionCount() != 0 && state_ != nullptr;
}

Result<void> InspectorSource::CollectTypeNames(const TypeLease& type,
                                               Array<String>& names) const noexcept {
    TypeRegistry& types = Registry().Types();
    auto add = [&](const TypeSchema& schema) noexcept {
        String name(allocator_);
        if (auto stored = name.TryAssign(ToolNameOf(schema)); !stored) {
            return stored;
        }

        return names.TryPushBack(Move(name));
    };

    if (auto added = add(type.Schema()); !added) {
        return added;
    }

    TypeId parent = type.Schema().baseType;
    for (usize depth = 0; parent != TypeId{}; ++depth) {
        if (depth >= InspectorMaxLayoutDepth) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto lease = types.Acquire(parent);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = add(lease.Value().Schema()); !added) {
            return added;
        }

        parent = lease.Value().Schema().baseType;
    }

    return Result<void>::Success();
}

Result<void> InspectorSource::ListSections(Array<ui::PropertyGridSection>& out) noexcept {
    sectionLinks_.Clear();
    if (!OffersSections() || !HasBaseType()) {
        return Result<void>::Success();
    }

    Array<String> names(allocator_);
    if (auto collected = CollectTypeNames(base_, names); !collected) {
        return collected;
    }

    for (const TargetGroup& group : groups_) {
        if (!group.type.IsValid()) {
            continue;
        }

        if (auto collected = CollectTypeNames(group.type, names); !collected) {
            return collected;
        }
    }

    // 단추 차례대로 넣는다(구획이 적어 삽입 정렬이다).
    Array<const InspectorCategorySection*> shown(allocator_);
    for (usize index = 0; index < layouts_->SectionCount(); ++index) {
        const InspectorCategorySection& section = layouts_->SectionAt(index);
        bool applies = false;
        for (const String& name : names) {
            applies = applies || name.View() == section.type;
        }

        if (!applies) {
            continue;
        }

        bool linked = false;
        for (const uint32 root : table_.roots) {
            const InspectorNode& node = table_.nodes[root];
            if (node.kind != InspectorNodeKind::Category || node.children.IsEmpty() ||
                !HasCategory(section, node.displayName.View())) {
                continue;
            }

            if (auto stored =
                    sectionLinks_.TryPushBack({.category = node.key, .section = section.section});
                !stored) {
                return stored;
            }

            linked = true;
        }

        bool known = false;
        for (const InspectorCategorySection* other : shown) {
            known = known || other->section == section.section;
        }

        if (!linked || known) {
            continue;
        }

        usize slot = shown.Size();
        while (slot > 0 && ComesBefore(section, *shown[slot - 1])) {
            --slot;
        }

        if (auto stored = shown.TryInsert(&section, slot); !stored) {
            return stored;
        }
    }

    for (const InspectorCategorySection* section : shown) {
        if (auto stored = out.TryPushBack(
                ui::PropertyGridSection{.id = section->section, .name = section->name});
            !stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

bool InspectorSource::IsInSection(uint64 categoryKey, StringView section) const noexcept {
    for (const SectionLink& link : sectionLinks_) {
        if (link.category == categoryKey && link.section == section) {
            return true;
        }
    }

    return false;
}

Result<void> InspectorSource::SelectedSections(Array<String>& out) const noexcept {
    if (state_ == nullptr || !HasBaseType()) {
        return Result<void>::Success();
    }

    for (const String& section : state_->Sections(ToolNameOf(base_.Schema()))) {
        String name(allocator_);
        auto stored = name.TryAssign(section.View());
        if (stored) {
            stored = out.TryPushBack(Move(name));
        }

        if (!stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

void InspectorSource::OnSectionsSelected(Span<const String> sections) noexcept {
    if (state_ == nullptr || !HasBaseType()) {
        return;
    }

    if (auto stored = state_->SetSections(ToolNameOf(base_.Schema()), sections); !stored) {
        Log::Warning(LogInspector, "The Inspector could not remember its sections ({Error})",
                     ErrorCodeName(stored.Error()));
    }
}

} // namespace rocks::editor
