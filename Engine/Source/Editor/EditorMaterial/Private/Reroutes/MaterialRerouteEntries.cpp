#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialRerouteEntries.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// 재경유는 메뉴에서 다른 노드보다 위에 선다(UE FMaterialGraphSchemaAction_NewNamedRerouteUsage의
// grouping).
constexpr int32 RerouteEntryGrouping = 1;

} // namespace

MaterialRerouteEntries::MaterialRerouteEntries(Allocator& allocator) noexcept
    : allocator_(&allocator), declarations_(allocator), toolTips_(allocator) {
}

Result<void> MaterialRerouteEntries::Collect(const nodegraph::GraphReadView& view) noexcept {
    declarations_.Clear();
    toolTips_.Clear();
    const auto usage = view.Registry().Names().TryFind(material::MaterialRerouteUsageNodeTypeName);
    if (!usage || usage.Value().IsNone()) {
        return Result<void>::Success();
    }

    usageType_ = usage.Value();
    Array<material::MaterialRerouteDeclaration> declarations(*allocator_);
    if (auto collected = material::CollectMaterialReroutes(view, *allocator_, declarations);
        !collected) {
        return collected;
    }

    Array<String> toolTips(*allocator_);
    for (const material::MaterialRerouteDeclaration& declaration : declarations) {
        // 노드 항목의 설명은 등록 서술과 같은 영어 원문이다(NodeGraph GD-V11).
        StringBuilder<> text(*allocator_);
        text << "Add a usage of " << declaration.name.View() << " here";
        String toolTip(*allocator_);
        Result<void> kept = text.Status();
        if (kept) {
            kept = toolTip.TryAssign(text.View());
        }

        if (kept) {
            kept = toolTips.TryPushBack(Move(toolTip));
        }

        if (!kept) {
            return kept;
        }
    }

    declarations_ = Move(declarations);
    toolTips_ = Move(toolTips);
    return Result<void>::Success();
}

Result<void>
MaterialRerouteEntries::AppendTo(StringView category,
                                 Array<nodegraph::GraphActionEntry>& entries) const noexcept {
    for (usize index = 0; index < declarations_.Size(); ++index) {
        nodegraph::GraphActionEntry entry;
        entry.kind = nodegraph::GraphActionKind::NodeType;
        entry.displayName = declarations_[index].name.View();
        entry.category = category;
        entry.tooltip = toolTips_[index].View();
        entry.grouping = RerouteEntryGrouping;
        entry.nodeType = usageType_;
        entry.hostItem = declarations_[index].node;
        entry.order = static_cast<uint32>(entries.Size());
        if (auto added = entries.TryPushBack(entry); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

const material::MaterialRerouteDeclaration* MaterialRerouteEntries::Find(Guid node) const noexcept {
    for (const material::MaterialRerouteDeclaration& declaration : declarations_) {
        if (declaration.node == node) {
            return &declaration;
        }
    }

    return nullptr;
}

bool MaterialRerouteEntries::IsSame(const MaterialRerouteEntries& other) const noexcept {
    if (declarations_.Size() != other.declarations_.Size()) {
        return false;
    }

    for (usize index = 0; index < declarations_.Size(); ++index) {
        const material::MaterialRerouteDeclaration& left = declarations_[index];
        const material::MaterialRerouteDeclaration& right = other.declarations_[index];
        if (!(left.node == right.node) || !(left.graph == right.graph) ||
            !(left.color == right.color) || left.name.View() != right.name.View()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
