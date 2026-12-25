#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/EditorPackageStamp.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <Object/AssetId.h>

namespace rocks::material {

class MaterialNodeCatalog;
struct MaterialNodeDefinition;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;
struct GraphNode;
class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::editor {

class MaterialNodeAssets;

// 텍스처 하나를 읽는 노드의 수다(Docs/Design/MaterialEditor 13.5절 MED75).
struct MaterialTextureUse {
    explicit MaterialTextureUse(Allocator& allocator) noexcept : name(allocator) {
    }

    // 텍스처의 에셋 id다. 텍스처가 없는 노드는 그 노드의 id다.
    Guid key;
    // 텍스처의 이름이거나 노드의 제목이다.
    String name;
    uint32 count = 0;
    // 이 머티리얼 안에서 그 텍스처를 쓰는 마지막 노드다(함수 안에만 있으면 비어 있다).
    Optional<GraphNodePlace> node;
};

// 머티리얼과 머티리얼이 부르는 함수에서 Texture Sample 계열 노드를 텍스처마다 센다(UE
// SMaterialExpressionsOverviewPanel::Refresh). 함수 안의 노드는 부르는 노드마다 센다. 한 번
// 부르는 동안 여러 길로 닿는 함수는 한 번이다(UE GetAllExpressionsOfType). 레이어 노드의 레이어와
// 혼합도 하나하나가 부르는 것이다.
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   Array<MaterialTextureUse> uses(allocator);
//   if (auto counted = usage.Count(read.Value().View(), uses); !counted) { return counted; }
//   ... 프레임마다 if (usage.HasChanges()) { 다시 센다 }
class MaterialTextureUsage final {
public:
    struct Sources {
        MaterialNodeAssets& assets;
        EditorPackageSet& packages;
        const AssetIndex& index;
        const material::MaterialNodeCatalog& catalog;
        const nodegraph::NodeTypeRegistry& registry;
    };

    MaterialTextureUsage(Allocator& allocator, const Sources& sources) noexcept
        : allocator_(allocator), sources_(sources), functions_(allocator), seen_(allocator),
          logged_(allocator) {
    }

    MaterialTextureUsage(const MaterialTextureUsage&) = delete;
    MaterialTextureUsage& operator=(const MaterialTextureUsage&) = delete;

    // view의 머티리얼을 세어 out에 담는다(먼저 비운다). 적은 수부터 서고, 같으면 이름 순이다.
    // 속성을 읽지 못하는 노드는 건너뛴다. 읽지 못하는 함수는 Warning을 한 번 남기고 건너뛴다.
    // 오류: 할당 실패.
    Result<void> Count(const nodegraph::GraphReadView& view,
                       Array<MaterialTextureUse>& out) noexcept;

    // 마지막 Count 뒤에 읽은 함수나 에셋 색인이 바뀌었는지다.
    bool HasChanges() const noexcept;

    // 세지 못했을 때 지금의 에셋 색인까지 본 것으로 한다. 그 뒤에 바뀐 것만 HasChanges가 알린다.
    void NoteFailed() noexcept;

private:
    // Texture Sample 계열 노드 하나다.
    struct Sample {
        explicit Sample(Allocator& allocator) noexcept : name(allocator) {
        }

        Guid key;
        String name;
        GraphNodePlace place;
    };

    // 문서 하나의 노드와 거기서 부르는 함수다(부르는 노드마다 하나).
    struct Contents {
        explicit Contents(Allocator& allocator) noexcept : samples(allocator), calls(allocator) {
        }

        AssetId function{};
        Array<Sample> samples;
        Array<AssetId> calls;
    };

    Result<void> ReadGraphs(const nodegraph::GraphReadView& view, Contents& out) noexcept;
    Result<void> ReadNode(const nodegraph::GraphReadView& view, Guid graph,
                          const nodegraph::GraphNode& node, Contents& out) noexcept;
    Result<void> AddSample(const nodegraph::GraphReadView& view, Guid graph,
                           const nodegraph::GraphNode& node, AssetId texture,
                           Contents& out) noexcept;
    // texture의 이름이다(경로를 가를 수 없으면 경로 그대로). 색인과 연 패키지에 없으면 거짓이다.
    Result<bool> ReadTextureName(AssetId texture, String& out) noexcept;
    // functions_에서 function의 번호다. 처음이면 읽는다.
    Result<usize> ReadFunction(AssetId function) noexcept;
    Result<void> ReadFunctionGraphs(Contents& out) noexcept;
    // function을 부르는 노드 하나의 몫을 더한다.
    Result<void> AddCall(AssetId function, Array<MaterialTextureUse>& out) noexcept;
    Result<void> Track(AssetId asset) noexcept;

    Allocator& allocator_;
    Sources sources_;
    // 이번에 읽은 함수다.
    Array<Contents> functions_;
    // 읽은 함수의 그때 상태다.
    Array<EditorPackageStamp> seen_;
    uint64 seenIndex_ = 0;
    // 읽지 못한다고 이미 알린 함수다.
    Array<AssetId> logged_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
