#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Base/Guid.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::nodegraph {

struct GraphDiagnosticList;
struct GraphDocument;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::ui {

class DockManager;
class Element;
class TextShaper;

} // namespace rocks::ui

// 그래프 편집기와 인스턴스 편집기의 창이 나눠 쓰는 조각이다(Docs/Design/Foliage 21.3, 21.9절).
namespace rocks::plant {

class PlantGraphCatalog;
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

// 노드에 화면에 보일 결과가 있는지다. 접은 노드와 재경유는 계획이 가리킨 곳을 찾는다.
bool IsPlantNodeViewable(const PlantGraphCatalog& catalog,
                         const nodegraph::GraphNode& node) noexcept;

// 처음 볼 노드다: 주 그래프의 첫 Export 노드, 없으면 결과를 아무 데도 보내지 않는 첫 노드다. 볼
// 것이 없으면 0이다.
Guid FirstViewedPlantNode(const PlantGraphCatalog& catalog,
                          const nodegraph::GraphDocument& document) noexcept;

// 계산의 문제를 Messages에 보일 글로 적는다. asset은 문제가 난 식물 그래프다. 오류: 할당 실패.
Result<void> AddPlantDiagnostic(Allocator& allocator, const PlantGraphProblem& problem,
                                AssetId asset, nodegraph::GraphDiagnosticList& out) noexcept;

} // namespace rocks::plant
