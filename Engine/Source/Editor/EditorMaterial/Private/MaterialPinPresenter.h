#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/Documents/DocumentListener.h>
#include <GraphView/GraphPinPresenter.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialTraitsDesc.h>

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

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

    // 문서를 구독한다(Initialize 뒤). asset은 문서의 머티리얼이고 문서는 Stop까지 산다. 오류: 구독
    // 오류.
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
    // 읽지 못했다: 모든 핀이 보통 모양이다(문서마다 Warning 한 번).
    void ShowAll(MaterialPinLook (&looks)[material::MaterialOutputPinCount],
                 ErrorCode error) noexcept;
    // looks로 바꾸고 앞과 다르면 참이다.
    bool Replace(const MaterialPinLook (&looks)[material::MaterialOutputPinCount]) noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    ObjectHandle material_{};
    WeakPtr<GraphCanvas> canvas_;
    Name outputType_{};
    Name makeType_{};
    Name breakType_{};
    Name shadingModelType_{};
    // 결과 노드 핀 키다(MaterialOutputPin 순서).
    Name outputKeys_[material::MaterialOutputPinCount]{};
    // 묶기 노드 입력·풀기 노드 출력의 핀 키다(그 노드에 없는 핀은 빈 Name).
    Name makeKeys_[material::MaterialOutputPinCount]{};
    Name breakKeys_[material::MaterialOutputPinCount]{};
    MaterialPinLook looks_[material::MaterialOutputPinCount]{};
    bool failureLogged_ = false;
};

// 묶기 노드 입력(풀기 노드면 출력) 가운데 pin에 맞는 핀 키다(그 노드에 없으면 빈 글).
StringView MaterialAttributePinKey(material::MaterialOutputPin pin, bool isBreak) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
