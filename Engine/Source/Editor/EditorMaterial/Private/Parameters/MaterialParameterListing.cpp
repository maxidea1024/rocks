#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialParameterListing.h"

#include "MaterialParameterList.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <MaterialCook/MaterialParameterGroupOrder.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

namespace {

// 이름 없는 묶음을 보이는 이름이다. 같은 이름을 적은 묶음은 그 묶음에 합친다.
constexpr StringView MaterialUnnamedGroup = "Global";

// 앞에 설 줄인지다.
bool ParameterRowBefore(Span<const String> groupOrder, const MaterialParameterRow& left,
                        const MaterialParameterRow& right) noexcept {
    // 이름 없는 묶음은 차례와 관계없이 먼저 선다.
    if (left.group.IsEmpty() != right.group.IsEmpty()) {
        return left.group.IsEmpty();
    }

    const usize leftRank = MaterialParameterGroupRank(groupOrder, left.group.View());
    const usize rightRank = MaterialParameterGroupRank(groupOrder, right.group.View());
    if (leftRank != rightRank) {
        return leftRank < rightRank;
    }

    if (const int group = nodegraph::CompareNameText(left.group.View(), right.group.View());
        group != 0) {
        return group < 0;
    }

    if (left.sortPriority != right.sortPriority) {
        return left.sortPriority < right.sortPriority;
    }

    if (const int name = nodegraph::CompareNameText(left.name.View(), right.name.View());
        name != 0) {
        return name < 0;
    }

    // 이름이 같으면(종류가 다르거나 비었음) 차례가 흔들리지 않게 노드 id로 정한다.
    return GuidLess(left.place.node, right.place.node);
}

Result<void> AppendParameterRow(Allocator& allocator, const MaterialParameterEntry& entry,
                                const nodegraph::GraphDocumentLayout& layout,
                                Array<MaterialParameterRow>& out) noexcept {
    MaterialParameterRow row(allocator);
    row.place = entry.place;
    row.definition = entry.definition;
    row.sortPriority = entry.sortPriority;
    Result<void> made = row.name.TryAssign(entry.name.View());
    if (made && !SameMaterialParameterGroup(entry.group.View(), MaterialUnnamedGroup)) {
        made = row.group.TryAssign(entry.group.View());
    }

    const nodegraph::NodeLayout* place =
        nodegraph::FindNodeLayout(layout, entry.place.graph, entry.place.node);
    if (made && place != nullptr) {
        made = row.description.TryAssign(place->bubble.View());
    }

    return made ? out.TryPushBack(Move(row)) : Move(made);
}

} // namespace

Result<void> ListMaterialParameters(Allocator& allocator, const nodegraph::GraphReadView& view,
                                    const nodegraph::GraphDocumentLayout& layout,
                                    const material::MaterialNodeCatalog& catalog,
                                    Span<const String> groupOrder,
                                    Array<MaterialParameterRow>& out) noexcept {
    out.Clear();
    Array<MaterialParameterEntry> entries(allocator);
    if (auto listed = CollectMaterialParameters(allocator, view, catalog, entries); !listed) {
        return listed;
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const MaterialParameterEntry& entry = entries[index];
        if (entry.primitiveDataIndex != material::NoPrimitiveDataIndex) {
            continue;
        }

        bool isListed = false;
        for (usize before = 0; before < index && !isListed; ++before) {
            isListed = entries[before].type == entry.type &&
                       entries[before].primitiveDataIndex == material::NoPrimitiveDataIndex &&
                       SameMaterialParameterName(entries[before].name.View(), entry.name.View());
        }

        if (isListed) {
            continue;
        }

        if (auto added = AppendParameterRow(allocator, entry, layout, out); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), [groupOrder](const MaterialParameterRow& left,
                                        const MaterialParameterRow& right) noexcept {
        return ParameterRowBefore(groupOrder, left, right);
    });
    return Result<void>::Success();
}

bool SameMaterialParameterRows(Span<const MaterialParameterRow> left,
                               Span<const MaterialParameterRow> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const MaterialParameterRow& one = left[index];
        const MaterialParameterRow& other = right[index];
        if (!(one.place == other.place) || one.definition != other.definition ||
            one.name.View() != other.name.View() || one.group.View() != other.group.View() ||
            one.description.View() != other.description.View()) {
            return false;
        }
    }

    return true;
}

bool SameMaterialParameterGroup(StringView left, StringView right) noexcept {
    return nodegraph::CompareNameText(left, right) == 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
