#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::nodegraph {

struct Graph;
struct GraphDiagnosticList;
struct GraphDocument;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::editor {

class EditorAssetSession;

} // namespace rocks::editor

namespace rocks::ui {

class DockManager;
class Element;
class TextShaper;

} // namespace rocks::ui

// 그래프 편집기와 인스턴스 편집기의 창이 나눠 쓰는 조각이다(Docs/Design/Foliage 21.3, 21.9절).
namespace rocks::plant {

class PlantGraphNodeRegistry;
class PlantPlanSources;
struct PlantGraphPlace;
struct PlantGraphProblem;

// 창의 탭 하나다.
struct PlantTab {
    StringView id;
    TextLiteral title;
    ui::VectorImageKey icon;
    SharedPtr<ui::Element> content;
    ModuleLease lease{};
};

// 오류: 탭 등록과 할당의 오류.
Result<void> AddPlantTab(Allocator& allocator, ui::DockManager& area,
                         const SharedPtr<ui::TextShaper>& shaper, const PlantTab& tab) noexcept;

// 노드에 화면에 보일 결과가 있는지다. 접은 노드와 재경유는 계획이 가리킨 곳을 찾는다. 설정을 나르는
// 핀만 있는 것과 Preview를 잇지 않은 Graph Input은 거짓이다. 그래프를 정하지 않은 Subgraph는 까닭을
// 보이도록 참이다. graph는 node가 든 document의 그래프다.
bool IsPlantNodeViewable(Allocator& allocator, const PlantGraphNodeRegistry& nodes,
                         const nodegraph::GraphDocument& document, const nodegraph::Graph& graph,
                         const nodegraph::GraphNode& node) noexcept;

// 처음 볼 노드다: 주 그래프의 첫 Export 노드, 첫 Graph Output 노드, 결과를 아무 데도 보내지 않는 첫
// 노드의 차례로 있는 것이다. 볼 것이 없으면 0이다. document는 Subgraph를 펼치기 전의 것이다.
Guid FirstViewedPlantNode(Allocator& allocator, const PlantGraphNodeRegistry& nodes,
                          const nodegraph::GraphDocument& document) noexcept;

// 계산의 문제를 Messages에 보일 글로 적는 재료다.
struct PlantProblemListing {
    const PlantGraphNodeRegistry& nodes;
    editor::EditorAssetSession& assets;
    // 문제의 노드가 있는 문서를 푼 것이다.
    PlantPlanSources& sources;
    // 문제가 난 식물 그래프다.
    AssetId graph{};
    // 창에 그 그래프가 없어 줄을 열면 그래프의 창으로 가야 하는지다.
    bool opensGraph = false;
};

// problems를 out에 적고, 줄을 열 때 갈 다른 그래프의 자리를 places에 같은 차례로 적는다. 이 창에서
// 갈 수 있는 것이면 자리의 asset이 0이다. Subgraph 안의 문제는 바깥의 Subgraph 노드에 보이고 글에
// 안쪽 그래프와 노드의 이름을 적는다. 불러오는 중인 메시는 미리보기가 알리므로 뺀다. 오류: 할당
// 실패.
Result<void> ListPlantProblems(Allocator& allocator, Span<const PlantGraphProblem> problems,
                               const PlantProblemListing& listing,
                               nodegraph::GraphDiagnosticList& out,
                               Array<PlantGraphPlace>& places) noexcept;

} // namespace rocks::plant
