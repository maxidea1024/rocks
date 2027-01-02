#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PlantGraphExport/PlantPackageState.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphSource.h>

namespace rocks::plant {

// 편집 패키지의 그래프를 Subgraph 노드에 준다(Docs/Design/Foliage 21.10절). 저장하지 않은 편집도
// 보이므로 안쪽 그래프를 고치는 대로 바깥 그래프의 미리보기가 바뀐다.
//
// 사용 예:
//   PlantPackageGraphs graphs(allocator, packages);
//   auto opened = resolved.OpenSubgraphs(nodes, objects, access, graphId, graphs, problems);
//
// 그래프의 패키지를 열고 닫지 않는다. 부른 쪽이 EditorPackageSet::DiscardOpened로 닫는다.
//
// 스레드: packages의 소유 스레드 전용이다. 수명: packages가 이 값보다 오래 산다.
class PlantPackageGraphs final : public PlantSubgraphSource {
public:
    PlantPackageGraphs(Allocator& allocator, EditorPackageSet& packages) noexcept
        : packages_(packages), used_(allocator) {
    }

    PlantPackageGraphs(const PlantPackageGraphs&) = delete;
    PlantPackageGraphs& operator=(const PlantPackageGraphs&) = delete;

    ROCKS_PLANTGRAPHEXPORT_API Result<void> Read(const SoftObjectRef<PlantGraph>& graph,
                                                 const Reader& reader) noexcept override;

    // 준 뒤에 바뀌거나 닫힌 그래프를 잊는다. 잊은 것이 있으면 참이고, 이것으로 펼친 문서는 낡았다.
    //
    // 사용 예(편집기, 프레임마다):
    //   if (graphs.DropChanged()) { session.Invalidate(PlantGraphSession::Change::Settled); }
    ROCKS_PLANTGRAPHEXPORT_API bool DropChanged() noexcept;

private:
    EditorPackageSet& packages_;
    // 준 그래프마다 하나다.
    Array<PlantPackageState> used_;
};

} // namespace rocks::plant
