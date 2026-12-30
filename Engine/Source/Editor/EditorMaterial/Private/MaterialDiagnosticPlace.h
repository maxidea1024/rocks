#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialExpandedSite.h>
#include <NodeGraph/GraphDocument.h>

// 번역과 셰이더의 진단이 가리키는 노드를 문서에서 찾는다(Docs/Design/MaterialEditor 11장). Stats와
// Platform Stats가 함께 쓴다.
//
// 사용 예:
//   const MaterialDiagnosticSite site = FindMaterialSite(sites, diagnostic.node);
//   if (const nodegraph::GraphNode* node = FindMaterialNode(document, site.node).node) {
//       (void)ReadMaterialNodeTitle(allocator, titles, view, *node, title);
//   }
namespace rocks::nodegraph {

class GraphReadView;
struct GraphNodeTitle;

} // namespace rocks::nodegraph

namespace rocks::editor {

class MaterialAssetTitles;

// 결과 노드가 없는 그래프의 오류다. 번역기는 이 경우를 내부 오류와 구별하지 않는다.
inline constexpr StringView MissingMaterialOutputMessage =
    "The material has no Material Output node";

// 문서에서 찾은 노드와 그 그래프다(없으면 둘 다 null).
struct MaterialNodePlaceInGraph {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
};

MaterialNodePlaceInGraph FindMaterialNode(const nodegraph::GraphDocument& document,
                                          Guid id) noexcept;

// 펼친 사본이면 부른 노드와 호출 경로다. 아니면 node 자신이고 경로는 비었다. path는 sites를
// 빌린다.
struct MaterialDiagnosticSite {
    Guid node{};
    StringView path;
    // 부른 함수 안의 자리다(없으면 비었다).
    material::MaterialInnerSite inner{};
};

MaterialDiagnosticSite FindMaterialSite(Span<const material::MaterialExpandedSite> sites,
                                        Guid node) noexcept;

// 노드의 제목을 out에 쓴다. titles가 있으면 에셋 이름까지 넣는다. 오류: MaterialAssetTitles::Read와
// ReadGraphNodeTitle의 오류.
Result<void> ReadMaterialNodeTitle(Allocator& allocator, const MaterialAssetTitles* titles,
                                   const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphNode& node,
                                   nodegraph::GraphNodeTitle& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
