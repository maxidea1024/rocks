#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledShadingModels.h"
#include "NodeTitles/MaterialAssetTitles.h"
#include "Parameters/MaterialNodeTitleColors.h"

#include <Core/Optional.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <GraphView/GraphPinPresenter.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialTraitsDesc.h>

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

class EditDocument;
class GraphCanvas;

// 결과 노드 핀 하나의 지금 모양이다.
struct MaterialPinLook {
    bool visible = true;
    // Make·Break Attributes 노드에서 보이는지다(Use Material Attributes를 보지 않는다 — UE
    // bIgnoreMaterialAttributes).
    bool visibleInAttributes = true;
    bool active = true;
    material::MaterialOutputPinLabel label{};
};

// 머티리얼 설정과 그래프로 결과 노드와 속성 묶기·풀기 노드의 핀 모양을 정한다(Docs/Design/
// MaterialEditor 8장 — 규칙은 MaterialSchema MaterialOutputPins.h). 문서 revision이 오르면 캔버스에
// 다시 보라고 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto pins = SharedPtr<MaterialPinPresenter>::TryMake(allocator, allocator);
//   if (auto named = pins.Value()->Initialize(registry.Names()); !named) { … }
//   if (auto started = pins.Value()->Start(document, material, canvas); !started) { … }
//   pins.Value()->Stop();   // 창을 닫을 때
class MaterialPinPresenter final : public GraphPinPresenter, private DocumentListener {
public:
    explicit MaterialPinPresenter(Allocator& allocator) noexcept;
    ~MaterialPinPresenter() noexcept override;

    MaterialPinPresenter(const MaterialPinPresenter&) = delete;
    MaterialPinPresenter& operator=(const MaterialPinPresenter&) = delete;

    // 노드 종류와 핀 키 이름을 찾는다(names는 머티리얼 노드 등록부의 Name pool). 오류: 결과
    // 노드·속성 노드·핀 키 이름이 pool에 없음 NotFound.
    Result<void> Initialize(NamePool& names) noexcept;

    // 겹친 파라미터 노드의 제목색(13.5절 MED74)을 정할 노드 정의다. 이 객체보다 오래 산다. 부르지
    // 않으면 제목색은 종류의 색이다.
    void SetNodeCatalog(const material::MaterialNodeCatalog& catalog) noexcept {
        catalog_ = &catalog;
    }

    // 노드 제목에 넣을 에셋 이름이다(13.6절 MED78). Stop이 놓는다.
    void SetAssetTitles(const SharedPtr<MaterialAssetTitles>& titles) noexcept;

    // 부르는 함수 안의 Shading Model 노드도 센다(MEP8). Initialize 뒤에 부르고 Stop이 놓는다.
    // sources의 재료는 Stop까지 산다. 부르지 않으면 이 그래프의 노드만 센다. 오류: 할당 실패.
    Result<void> SetFunctionSources(const MaterialGraphSources& sources) noexcept;

    // 에셋 이름이나 부르는 함수가 바뀌었을 수 있으면 캔버스에 다시 보라고 알린다. 창이 프레임마다
    // 부른다.
    void FollowAssets() noexcept;

    // 문서를 구독한다(Initialize 뒤). asset은 문서의 머티리얼이나 함수이고 문서는 Stop까지 산다.
    // 오류: 구독 오류.
    Result<void> Start(EditDocument& document, ObjectHandle asset,
                       const SharedPtr<GraphCanvas>& canvas) noexcept;

    // 구독을 끊는다(여러 번 불러도 된다). 그 뒤 Update는 상태를 바꾸지 않는다.
    void Stop() noexcept;

    bool Update(const nodegraph::GraphReadView& view, Guid graph) noexcept override;
    // 이 설정과 그래프의 모양으로 바꾸고, 앞과 다르면 참이다(Update가 문서의 설정으로 부른다).
    // Shading Model 노드를 읽지 못하면 모든 핀이 보통 모양이다(MEP9).
    bool Follow(const material::MaterialTraitsDesc& traits, const nodegraph::GraphReadView& view,
                Guid graph) noexcept;
    void Present(const GraphPinPresentationQuery& query,
                 GraphPinPresentation& out) const noexcept override;
    Optional<LinearColor> TitleColor(const nodegraph::GraphNode& node) const noexcept override;
    Result<void> AdjustTitle(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                             nodegraph::GraphNodeTitle& title) const noexcept override;

    const MaterialPinLook& Look(material::MaterialOutputPin pin) const noexcept {
        return looks_[static_cast<usize>(pin)];
    }

    // 결과 노드에서 pin의 핀 키다(Initialize 뒤).
    Name OutputKey(material::MaterialOutputPin pin) const noexcept {
        return outputKeys_[static_cast<usize>(pin)];
    }

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    // 설정과 그래프로 모양을 계산한다. 오류: Shading Model 노드 속성.
    Result<void> Compute(const material::MaterialTraitsDesc& traits,
                         const nodegraph::GraphReadView& view, Guid graph,
                         MaterialPinLook (&looks)[material::MaterialOutputPinCount]) const noexcept;
    // 제목색을 다시 정하고 앞과 다르면 참이다.
    bool UpdateTitleColors(const nodegraph::GraphReadView& view) noexcept;
    // 다른 노드나 에셋의 이름을 보이는 제목이 바뀌었으면 참이다(재경유 선언, 에셋 이름).
    bool UpdateTitleNames(const nodegraph::GraphReadView& view) noexcept;
    // 보이는 에셋의 이름을 다시 읽고, 앞에도 보이던 에셋의 이름이 달라졌으면 참이다.
    bool UpdateAssetNames(const nodegraph::GraphReadView& view) noexcept;
    // 문서와 부르는 함수 안의 Shading Model 노드다. 오류: 그 노드의 속성, 할당 실패.
    Result<material::MaterialShadingModelSet>
    GraphModels(const nodegraph::GraphReadView& view) const noexcept;
    // 읽지 못했다: 모든 핀이 보통 모양이다(문서마다 Warning 한 번).
    void ShowAll(MaterialPinLook (&looks)[material::MaterialOutputPinCount],
                 ErrorCode error) noexcept;
    // looks로 바꾸고 앞과 다르면 참이다.
    bool Replace(const MaterialPinLook (&looks)[material::MaterialOutputPinCount]) noexcept;

    // 에셋마다 만든 핀에 그 에셋의 이름을 보인다(MED123). 모르면 서술 이름 그대로다.
    void PresentAssetName(const GraphPinPresentationQuery& query,
                          GraphPinPresentation& out) const noexcept;

    Allocator& allocator_;
    // 핀 키의 pool이다(Initialize 뒤).
    NamePool* names_ = nullptr;
    EditDocument* document_ = nullptr;
    ObjectHandle asset_{};
    WeakPtr<GraphCanvas> canvas_;
    Name outputType_{};
    Name makeType_{};
    Name breakType_{};
    Name shadingModelType_{};
    Name functionCallType_{};
    Name getAttributesType_{};
    Name setAttributesType_{};
    Name rerouteDeclarationType_{};
    // 결과 노드 핀 키다(MaterialOutputPin 순서).
    Name outputKeys_[material::MaterialOutputPinCount]{};
    // 묶기 노드 입력·풀기 노드 출력의 핀 키다(그 노드에 없는 핀은 빈 Name).
    Name makeKeys_[material::MaterialOutputPinCount]{};
    Name breakKeys_[material::MaterialOutputPinCount]{};
    MaterialPinLook looks_[material::MaterialOutputPinCount]{};
    bool failureLogged_ = false;
    const material::MaterialNodeCatalog* catalog_ = nullptr;
    MaterialNodeTitleColors titleColors_;
    SharedPtr<MaterialAssetTitles> titles_;
    // 마지막 Update가 본 에셋 색인·이름과 재경유 선언이다.
    uint64 titlesRevision_ = 0;
    Array<MaterialAssetTitles::ShownName> assetNames_;
    // 캔버스에 마지막으로 알린 색인이다(배치하지 않는 동안 프레임마다 알리지 않는다).
    uint64 requestedTitles_ = 0;
    // 부르는 함수를 본다(없으면 이 그래프만 본다).
    UniquePtr<MaterialCalledShadingModels> called_;
    // 함수가 바뀌었다고 알렸고 캔버스가 아직 다시 묻지 않았다.
    bool isCallRequested_ = false;
    ContentHash rerouteNames_{};
};

// 결과 노드·함수 호출이 아닌 노드의 핀 이름을 정한다(MEP10 — UE UMaterialGraphNode): 서술 이름이
// 없으면 이름을 보이지 않고, 입력의 긴 이름은 줄여 쓴다(Coordinates → UVs). 그 밖은 서술 이름
// 그대로다.
void PresentMaterialPinName(const nodegraph::PinDescriptor& pin,
                            GraphPinPresentation& out) noexcept;

// 묶기 노드 입력(풀기 노드면 출력) 가운데 pin에 맞는 핀 키다(그 노드에 없으면 빈 글).
StringView MaterialAttributePinKey(material::MaterialOutputPin pin, bool isBreak) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
