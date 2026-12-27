#include <MaterialCook/MaterialParameterGroupOrder.h>
#include <NodeGraph/GraphNameOrder.h>

namespace rocks {

namespace {

// 묶음 안의 묶음을 가르는 글자다.
constexpr StringView GroupPathSeparator = "|";

} // namespace

usize MaterialParameterGroupRank(Span<const String> order, StringView group) noexcept {
    while (!group.IsEmpty()) {
        for (usize index = 0; index < order.Size(); ++index) {
            if (nodegraph::CompareNameText(order[index].View(), group) == 0) {
                return index;
            }
        }

        const usize cut = group.Find(GroupPathSeparator, StringComparison::CaseSensitive,
                                     StringSearchDirection::FromEnd);
        group = cut == StringView::NotFound ? StringView{} : group.SliceBytes(0, cut);
    }

    return order.Size();
}

} // namespace rocks
