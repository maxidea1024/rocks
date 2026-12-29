#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

namespace rocks::material {

enum class IrTextureKind : uint8;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;
class NodePropertyReader;
class NodePropertyWriter;
struct GraphNodePrepareArgs;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AppliedAssetReader;

class MaterialCallGuard;
class ShellAssetBrowsing;

// 에셋이 정하는 노드 속성을 채운다(Docs/Design/MaterialEditor 9.2절 MEN7·MEN7a — UE
// CreateMaterialExpressionEx, UMaterialExpressionTextureBase::AutoSetSampleType,
// UMaterialExpressionMaterialFunctionCall::SetMaterialFunctionEx).
//   - 새 노드: 함수 항목으로 만들면 그 함수를, 아니면 Asset Browser에서 고른 에셋이 맞으면 넣는다.
//   - Details에서 에셋을 바꿈: 텍스처면 샘플러 종류를, 가상 텍스처면 내용 종류를 맞추고, 함수면 핀
//   목록과 연결을 다시 만든다.
//
// 수명: packages·index·browsing·catalog는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   MaterialNodeAssets assets(allocator, {.packages = packages, .index = index,
//                                         .browsing = browsing, .catalog = catalog});
//   canvas.SetNodePrepare(GraphNodePrepare::CreateLambda(
//       [&assets](const GraphNodePrepareArgs& args, Array<uint8>& properties) noexcept {
//           return assets.FillNew(args, properties);
//       }));
//   nodes.SetOnPropertyChange(GraphNodeEditing::PropertyChangeHandler::CreateLambda(
//       [&assets](GraphNodePropertyChange& change) noexcept { return assets.Adjust(change); }));
class MaterialNodeAssets final {
public:
    struct Sources {
        EditorPackageSet& packages;
        const AssetIndex& index;
        // 고른 에셋을 읽는다(null이면 고른 것이 없다).
        ShellAssetBrowsing* browsing = nullptr;
        const material::MaterialNodeCatalog& catalog;
        // 다른 창이 적용하지 않은 함수를 적용한 판으로 읽는다(없으면 열린 판 — Docs/Design/
        // MaterialEditor 15.1절 MED118).
        AppliedAssetReader* applied = nullptr;
        // 이 창이 고치는 에셋이다. 늘 열린 판을 읽는다.
        AssetId edited{};
    };

    MaterialNodeAssets(Allocator& allocator, const Sources& sources) noexcept
        : allocator_(allocator), sources_(sources) {
    }

    MaterialNodeAssets(const MaterialNodeAssets&) = delete;
    MaterialNodeAssets& operator=(const MaterialNodeAssets&) = delete;

    // 자기를 다시 부르게 될 함수를 받지 않게 한다(함수 창 — 15.2절 MED111). guard는 이 객체보다
    // 오래 살거나 먼저 null로 뗀다.
    void SetCallGuard(MaterialCallGuard* guard) noexcept {
        callGuard_ = guard;
    }

    // 새 노드의 properties를 채운다. args.hostItem이 0이면 고른 에셋이고(FillSelected), 아니면
    // 노드 메뉴나 Palette의 함수 항목이나 그래프에 놓은 에셋이라 그것을 넣는다. args.checking이면
    // 로그를 남기지 않는다. 고치는 함수를 다시 부르게 될 함수면 DependencyFailed다.
    // 오류: 할당 실패, 에셋이 색인에 없거나 노드에 맞지 않음 NotFound, 에셋을 읽지 못함 — 이때는
    // 노드를 만들지 않는다(UE와 같다).
    Result<void> FillNew(const nodegraph::GraphNodePrepareArgs& args,
                         Array<uint8>& properties) noexcept;

    // asset을 그래프에 놓으면 생기는 노드의 종류다(UE DroppedAssetsOnGraph). 놓을 수 없는 에셋이면
    // 비었다. 오류: 할당 실패.
    Result<StringView> DroppedNodeType(AssetId asset) noexcept;

    // type 노드가 텍스처나 가상 텍스처를 담고 asset이 그 자리에 맞는지다. 오류: 할당 실패.
    Result<bool> TakesTexture(Name type, AssetId asset) noexcept;

    // properties가 담은 에셋을 asset으로 바꾸고 그 에셋이 정하는 속성도 맞춘다. 실패하면
    // properties는 그대로다. 오류: FillNew의 오류(노드가 에셋을 담지 않으면 InvalidArgument).
    Result<void> SetAsset(Name type, AssetId asset, Array<uint8>& properties,
                          bool checking = false) noexcept;

    // 종류가 type인 새 노드의 properties에 고른 에셋 가운데 맞는 첫 것을 넣는다. 맞는 것이 없거나
    // 고른 에셋을 읽지 못하거나 쓸 수 없으면 그대로 두고 성공이다(까닭은 Warning — checking이면
    // 남기지 않는다). 오류: 할당 실패.
    Result<void> FillSelected(Name type, Array<uint8>& properties, bool checking = false) noexcept;

    // 에셋이 바뀐 노드의 나머지 속성과 연결을 맞춘다. 텍스처를 읽지 못하면 샘플러 종류를 그대로
    // 둔다(Warning). 함수를 읽지 못하면 실패다 — 핀을 모르는 호출 노드를 남기지 않는다.
    Result<void> Adjust(GraphNodePropertyChange& change) noexcept;

    // 속성을 고칠 노드 하나다. properties는 고친 뒤의 속성 전체다.
    struct PropertyFix {
        explicit PropertyFix(Allocator& allocator) noexcept : properties(allocator) {
        }

        Guid graph{};
        Guid node{};
        Array<uint8> properties;
    };

    // view의 문서에서 샘플러 종류가 제 텍스처와 맞지 않는 노드를 out에 담는다(먼저 비운다,
    // Docs/Design/MaterialEditor 13.3절 MED64). 텍스처를 핀으로 받는 노드는 제 텍스처를 쓰지
    // 않으므로 보지 않는다. 텍스처를 읽지 못한 노드는 Warning을 남기고 건너뛴다. 오류: 할당 실패,
    // 속성 Record 오류.
    Result<void> CollectSamplerFixes(const nodegraph::GraphReadView& view,
                                     Array<PropertyFix>& out) noexcept;

    // 함수의 입출력을 사본으로 담는 노드 하나다. functions는 함수 호출이면 부르는 함수 하나고,
    // Layer Stack이면 쓸 수 있는 레이어와 혼합 모두다(고른 것이 없으면 비어 있다).
    struct FunctionCall {
        explicit FunctionCall(Allocator& allocator) noexcept : functions(allocator) {
        }

        Guid graph{};
        Guid node{};
        Array<AssetId> functions;
    };

    // view의 문서에 있는 함수 호출과 Layer Stack 노드를 out에 담는다(먼저 비운다). 함수를 고르지
    // 않은 호출은 뺀다. 속성을 읽지 못하는 노드는 건너뛴다(진단이 알린다). 오류: 할당 실패.
    Result<void> CollectCalls(const nodegraph::GraphReadView& view,
                              Array<FunctionCall>& out) noexcept;

    // 호출 노드 하나를 함수의 지금 입출력과 견준 것이다.
    struct CallPins {
        explicit CallPins(Allocator& allocator) noexcept
            : call(allocator), properties(allocator), lostEdges(allocator) {
        }

        FunctionCall call;
        // 함수들의 지금 입출력을 가리는 값이다. 함수를 읽지 못했으면 0이다.
        uint64 signature = 0;
        // 고친 뒤의 속성 전체다. 사본이 이미 맞거나 함수를 읽지 못했으면 비어 있다.
        Array<uint8> properties;
        // properties를 쓰기 전에 끊을 간선이다. Layer Stack에서 없어진 입력의 것이다(UE처럼 연결도
        // 없앤다). 함수 호출은 비어 있다 — 없어진 핀의 연결이 남은 핀으로 남는다.
        Array<nodegraph::GraphEdge> lostEdges;
    };

    // functions 가운데 하나라도 쓰는 노드와 함수를 고르지 않은 Layer Stack마다 하나씩 out에
    // 담는다(먼저 비운다, Docs/Design/MaterialEditor 15.1절 MED110·15.9절). 읽지 못한 함수는
    // Warning을 한 번 남긴다. 오류: 할당 실패.
    Result<void> CompareCallPins(const nodegraph::GraphReadView& view,
                                 const Array<AssetId>& functions, Array<CallPins>& out) noexcept;

    // function과, 함수 인스턴스면 그래프를 가진 함수까지의 부모를 out에 담는다(먼저 비운다). 열지
    // 못한 데서 멈춘다. 첫 원소는 늘 function이다. 오류: 할당 실패.
    Result<void> ReadFunctionChain(AssetId function, Array<AssetId>& out) noexcept;

    // 색인이 아는 texture의 모양이다. 비었거나 색인에 없거나 텍스처가 아니면 비어 있다. 오류: 할당
    // 실패.
    Result<Optional<material::IrTextureKind>> TextureKind(AssetId texture) noexcept;

    // properties에 담긴 텍스처에 맞춰 samplerType을 바꾼다(노드 종류를 바꾼 뒤 — UE
    // AutoSetSampleType). 텍스처가 없거나 읽지 못하면 그대로다(읽지 못한 까닭은 Warning). 오류:
    // 속성 Record 오류, 할당 실패.
    Result<void> MatchSampler(const material::MaterialNodeDefinition& definition,
                              Array<uint8>& properties) noexcept;

    // Asset Browser에서 고른 것 가운데 텍스처나 Sparse Volume Texture가 있는지다.
    bool HasSelectedTexture() noexcept;

    // 종류가 type인 노드가 텍스처나 Sparse Volume Texture를 담는지다.
    bool TakesTexture(Name type) const noexcept;

    // 고른 에셋 가운데 type 노드가 받는 첫 텍스처를 properties에 넣고 샘플러 종류를 맞춘다(UE
    // OnUseCurrentTexture). 받는 것이 없으면 거짓이고 그대로다. 오류: 고른 에셋이나 텍스처를 읽지
    // 못함, 할당 실패.
    Result<bool> UseSelectedTexture(Name type, Array<uint8>& properties) noexcept;

    // properties의 에셋 참조 field가 가리키는 에셋이다(없으면 빈 id). 오류: 필드가 없거나 참조가
    // 아님, Record 오류.
    static Result<AssetId> ReadReference(nodegraph::NodePropertyReader& properties,
                                         StringView field) noexcept;

    // 함수 에셋을 열고 그래프가 있는 함수 객체(MaterialFunction)를 돌려준다. 함수 인스턴스는 부모를
    // 따라간다. 오류: 열기 실패, 부모 없는 인스턴스 NotFound, 부모가 너무 깊음 CapacityExceeded.
    Result<ObjectHandle> OpenFunction(AssetId function) noexcept;

private:
    // definition이 선언한 참조 가운데 에셋을 저절로 넣는 첫 것이다(텍스처·가상 텍스처·함수·컬렉션,
    // 배열 원소의 참조 제외 — 없으면 null).
    static const material::MaterialAssetReferenceField*
    FilledReference(const material::MaterialNodeDefinition* definition) noexcept;
    // definition이 선언한 첫 텍스처나 Sparse Volume Texture 참조다(없으면 null).
    static const material::MaterialAssetReferenceField*
    TextureReference(const material::MaterialNodeDefinition* definition) noexcept;
    // 색인이 아는 asset의 타입이다. 없거나 id가 겹치거나 모르는 타입이면 비어 있다.
    Result<Optional<TypeLease>> AcquireAssetType(AssetId asset) noexcept;
    // asset이 definition의 reference에 맞는지다. 맞으면 typeName이 에셋 타입의 도구 이름이다(형식
    // 등록이 사는 동안).
    Result<bool> Fits(const material::MaterialNodeDefinition& definition,
                      const material::MaterialAssetReferenceField& reference, AssetId asset,
                      StringView& typeName) noexcept;
    // properties의 reference를 asset으로 바꾸고 그 에셋이 정하는 속성도 채운다. 실패하면
    // properties는 그대로다.
    Result<void> FillAsset(const material::MaterialNodeDefinition& definition,
                           const material::MaterialAssetReferenceField& reference, AssetId asset,
                           StringView typeName, Array<uint8>& properties) noexcept;
    // node가 함수의 입출력을 담는 노드면 그 함수들을 out.functions에 담고 참이다. 오류: 속성
    // Record 오류, 할당 실패.
    Result<bool> ReadCalledFunctions(const nodegraph::GraphNode& node, FunctionCall& out) noexcept;
    // out.call의 노드 node를 함수의 지금 입출력과 견준다. 실패하게 한 함수가 있으면 failed에
    // 적는다. 오류: 함수를 읽지 못함, 노드가 가질 수 없는 핀, 할당 실패.
    Result<void> ComparePins(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                             const nodegraph::GraphNode& node, CallPins& out,
                             AssetId& failed) noexcept;
    // Layer Stack의 properties에 있는 입력을 functions에 맞춘다. 바꿨으면 참이다. signature는
    // 함수들의 지금 입력을 가리는 값이다. 오류는 ComparePins와 같고, 실패하면 모두 그대로다.
    Result<bool> MatchLayerStack(const material::MaterialNodeDefinition& definition,
                                 Span<const AssetId> functions, Array<uint8>& properties,
                                 uint64& signature, AssetId& failed) noexcept;
    // 쓸 수 있는 레이어나 혼합이 바뀐 Layer Stack의 입력과 연결을 맞춘다. 함수를 읽지 못하면 입력을
    // 그대로 둔다(MaterialCallPins가 알리고, 함수가 바뀌면 다시 맞춘다). 오류: 고치는 함수를 다시
    // 부르게 될 함수 DependencyFailed, 속성 Record 오류, 할당 실패.
    Result<void> AdjustLayerStack(const material::MaterialNodeDefinition& definition,
                                  const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                                  GraphNodePropertyEdit& edit,
                                  GraphNodePropertyChange& change) noexcept;
    Result<AssetId> ReadNodeReference(const material::MaterialNodeDefinition& definition,
                                      StringView field, Span<const uint8> properties) noexcept;
    // asset 패키지를 열고 대표 객체를 돌려준다.
    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept;
    // 함수 객체의 부모다. 그래프를 가진 함수면 비어 있다. 부모가 없거나 사라졌으면 NotFound다.
    Result<ObjectHandle> ReadFunctionParent(ObjectHandle function) noexcept;
    // 텍스처에 맞는 샘플러 종류다. 텍스처가 아니면 비어 있다.
    Result<Optional<material::SamplerType>> ReadSamplerType(AssetId texture) noexcept;
    // 텍스처에 맞는 samplerType을 쓴다. 텍스처가 아니면 쓰지 않고 거짓이다.
    Result<bool> WriteSamplerType(AssetId texture, nodegraph::NodePropertyWriter& writer) noexcept;
    // 가상 텍스처의 내용 종류와 adaptive를 쓴다. 가상 텍스처가 아니면 쓰지 않고 거짓이다.
    Result<bool> WriteVirtualTexture(AssetId texture,
                                     nodegraph::NodePropertyWriter& writer) noexcept;
    // function의 핀 목록을 inputs·outputs에 쓴다(function이 null이면 빈 목록). 부모 없는 인스턴스는
    // NotFound다.
    Result<void> WriteFunctionPins(AssetId function,
                                   nodegraph::NodePropertyWriter& writer) noexcept;
    // properties의 핀 목록만 function의 것으로 바꾼다. 실패하면 properties는 그대로다. 오류: 함수를
    // 읽지 못함, 노드가 가질 수 없는 핀, 할당 실패.
    Result<void> RewriteFunctionPins(const material::MaterialNodeDefinition& definition,
                                     AssetId function, Array<uint8>& properties) noexcept;
    // properties의 texture에 맞춰 samplerType을 바꾼다. 읽지 못하면 Warning이고 그대로다.
    Result<void> AdjustTexture(const material::MaterialNodeDefinition& definition, AssetId texture,
                               Array<uint8>& properties) noexcept;
    // properties의 내용 종류와 adaptive를 가상 텍스처 texture에 맞춘다. 읽지 못하면 Warning이고
    // 그대로다.
    Result<void> AdjustVirtualTexture(const material::MaterialNodeDefinition& definition,
                                      AssetId texture, Array<uint8>& properties) noexcept;
    Result<void> AdjustFunction(const material::MaterialNodeDefinition& definition,
                                AssetId function, Array<uint8>& properties) noexcept;

    Allocator& allocator_;
    Sources sources_;
    MaterialCallGuard* callGuard_ = nullptr;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
