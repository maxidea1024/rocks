#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantSubgraphPresenter.h"

#include "PlantGraphNames.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>

namespace rocks::plant {

Result<void> PlantSubgraphPresenter::ReadName(const nodegraph::GraphNode& node,
                                              String& out) const noexcept {
    const PlantGraphCatalog& catalog = nodes_->Catalog();
    EditorPackageSet& packages = session_->Packages();
    Result<void> read = Result<void>::Success();
    if (node.type == catalog.TypeName(PlantSubgraphNodeType)) {
        PlantSubgraphSettings settings(allocator_);
        read = LoadPlantSubgraph(packages.Registry(), packages.Access(), node, settings);
        read = read ? ReadPlantAssetName(*session_, settings.graph.asset, out) : Move(read);
    } else if (node.type == catalog.TypeName(PlantGraphInputNodeType) ||
               node.type == catalog.TypeName(PlantGraphOutputNodeType)) {
        PlantGraphPinSettings settings(allocator_);
        read = LoadPlantGraphPin(packages.Registry(), packages.Access(), node, settings);
        out = Move(settings.name);
    }

    // 읽을 수 없는 노드는 종류의 이름으로 보인다.
    return !read && read.Error() == ErrorCode::OutOfMemory ? Move(read) : Result<void>::Success();
}

Result<void> PlantSubgraphPresenter::Collect(const nodegraph::GraphReadView& view,
                                             Array<Title>& out) const noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            Title title(allocator_);
            title.node = node.id;
            if (auto read = ReadName(node, title.name); !read) {
                return read;
            }

            if (title.name.IsEmpty()) {
                continue;
            }

            if (auto added = out.TryPushBack(Move(title)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool PlantSubgraphPresenter::Update(const nodegraph::GraphReadView& view, Guid) noexcept {
    Array<Title> now(allocator_);
    // 메모리가 없으면 앞의 제목으로 둔다.
    if (session_ == nullptr || !Collect(view, now)) {
        return false;
    }

    bool isSame = now.Size() == titles_.Size();
    for (usize at = 0; isSame && at < now.Size(); ++at) {
        isSame = now[at].node == titles_[at].node && now[at].name.View() == titles_[at].name.View();
    }

    titles_ = Move(now);
    return !isSame;
}

Result<void> PlantSubgraphPresenter::AdjustTitle(const nodegraph::GraphReadView&,
                                                 const nodegraph::GraphNode& node,
                                                 nodegraph::GraphNodeTitle& title) const noexcept {
    for (const Title& found : titles_) {
        if (found.node == node.id) {
            // 종류의 이름은 아래 줄로 간다.
            title.details = Move(title.name);
            title.name = String(allocator_);
            return title.name.TryAssign(found.name.View());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
