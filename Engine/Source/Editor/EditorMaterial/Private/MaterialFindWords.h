#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphView/GraphFindSource.h>
#include <GraphView/GraphFindTerms.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <Object/AssetId.h>

namespace rocks::nodegraph {

class NodePropertyReader;
class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::editor {

class MaterialNodeAssets;

// 머티리얼 노드의 검색 글이다(Docs/Design/MaterialEditor 10.2절 MEF3·MEF4 — UE 머티리얼 표현식들의
// MatchesSearchQuery·DeepSearchQuery). 파라미터·이름 붙은 재경유·함수 입출력의 이름과 노드가
// 가리키는 에셋의 이름을 주고, 함수 호출 노드는 함수 안까지 찾는다.
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   MaterialFindWords words(allocator, {.assets = nodeAssets, .packages = packages, .index = index,
//                                       .catalog = catalog, .registry = registry});
//   results->SetSource(&words);
class MaterialFindWords final : public GraphFindSource {
public:
    struct Sources {
        MaterialNodeAssets& assets;
        EditorPackageSet& packages;
        const AssetIndex& index;
        const material::MaterialNodeCatalog& catalog;
        const nodegraph::NodeTypeRegistry& registry;
    };

    MaterialFindWords(Allocator& allocator, const Sources& sources) noexcept
        : allocator_(allocator), sources_(sources), functions_(allocator), logged_(allocator) {
    }

    MaterialFindWords(const MaterialFindWords&) = delete;
    MaterialFindWords& operator=(const MaterialFindWords&) = delete;

    void BeginSearch() noexcept override {
        functions_.Clear();
        questions_ = 0;
    }

    // 속성을 읽지 못하는 노드는 Warning을 남기고 제목으로만 찾는다. 오류: 할당 실패.
    Result<void> Describe(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                          const nodegraph::GraphNode& node, GraphFindWords& out) noexcept override;
    // 읽지 못하는 함수는 Warning을 한 번 남기고 맞지 않은 것으로 한다.
    bool MatchesInside(const nodegraph::GraphNode& node,
                       const GraphFindTerms& terms) noexcept override;

private:
    // 이번 검색에서 읽은 함수 하나다. 부르는 함수까지의 답은 함께 두지 않는다. 서로 부르는 함수의
    // 답은 어디서 묻기 시작했는지에 따라 중간에 달라지기 때문이다.
    struct FunctionWords {
        explicit FunctionWords(Allocator& allocator) noexcept : calls(allocator) {
        }

        AssetId function{};
        // 이 함수의 노드 가운데 맞는 것이 있다. 참이면 calls는 다 채우지 않는다.
        bool matches = false;
        Array<AssetId> calls;
        // 마지막으로 본 물음의 번호다.
        uint64 question = 0;
    };

    Result<void> DescribeProperties(const nodegraph::GraphReadView& view,
                                    const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                                    GraphFindWords& out) noexcept;
    // 노드가 가리키는 에셋의 이름을 더한다. 함수면 노드의 이름이 된다.
    Result<void> DescribeAssets(const material::MaterialNodeDefinition& definition,
                                nodegraph::NodePropertyReader& reader,
                                GraphFindWords& out) noexcept;
    // properties의 참조 field 하나다. 비었거나 색인에 없으면 더하지 않는다.
    Result<void> DescribeAsset(material::MaterialAssetReferenceRole role,
                               nodegraph::NodePropertyReader& properties, StringView field,
                               GraphFindWords& out) noexcept;
    // 함수 호출 노드가 부르는 함수다(아니거나 비었으면 빈 id).
    Result<AssetId> CalledFunction(const nodegraph::GraphNode& node) noexcept;
    // function과 거기서 부르는 함수를 모두 본다.
    Result<bool> SearchFunctions(AssetId function, const GraphFindTerms& terms) noexcept;
    // functions_에서 function의 번호다. 처음이면 읽는다.
    Result<usize> ReadFunction(AssetId function, const GraphFindTerms& terms) noexcept;
    Result<void> ReadFunctionGraphs(FunctionWords& out, const GraphFindTerms& terms) noexcept;

    Allocator& allocator_;
    Sources sources_;
    Array<FunctionWords> functions_;
    uint64 questions_ = 0;
    // 읽지 못한다고 이미 알린 함수다.
    Array<AssetId> logged_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
