#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphAssetField.h>
#include <GraphView/GraphPinValueSink.h>
#include <GraphView/GraphPinValueWriter.h>
#include <GraphView/GraphViewModel.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphPinValueEditor;

// GraphPinValueField의 재료다. place는 바꾸지 않는다(다른 핀은 새 칸이다). assetField는 에셋 핀의
// 칸을 만드는 공장이고, 비면 에셋 id를 글로 보인다.
struct GraphPinValueFieldArgs {
    SharedPtr<GraphViewModel> model{};
    GraphPinValuePlace place{};
    SharedPtr<ui::TextShaper> shaper{};
    ui::Platform platform{};
    float fontSize = 0.0f;
    GraphAssetFieldFactory assetField{};
};

// 입력 핀 하나의 값을 보이고 고치는 칸이다(Docs/Design/NodeGraph 11.4.22절 GD-V165). Details처럼
// 캔버스 밖에서 쓴다. 노드 위의 값 칸과 같은 부품이고 모양은 테마의 보통 칸이다. 이어진 핀은
// "Connected"를 보인다. 캔버스가 보이지 않는 그래프의 노드도 된다.
//
// 문서나 읽기 전용이 바뀌면 주인이 Refresh를 부른다. 모델의 통지 안에서는 부르지 않는다(모델을 읽을
// 수 없다). 노드나 핀이 사라지면 칸이 빈다.
//
// 수명: SharedPtr로 만들고 화면 나무가 쥔다. 모델은 칸이 함께 쥔다. 화면 나무가 주인의 창보다 오래
// 살 수 있으면 창을 놓을 때 Detach를 부른다. 부르지 않으면 초점이 남은 칸이 닫힌 창의 문서에 쓴다.
// 부서지거나 뗄 때 열린 색 고르기는 되돌린다. 소유 스레드 전용이다.
//
// 사용 예(Details의 줄):
//   auto field = SharedPtr<GraphPinValueField>::TryMake(allocator, allocator);
//   if (field) {
//       auto ready = field.Value()->Initialize({.model = model,
//                                               .place = {graph, node, pin},
//                                               .shaper = ui.shaper,
//                                               .platform = ui.platform,
//                                               .fontSize = ui.fontSize});
//   }
class ROCKS_GRAPHVIEW_API GraphPinValueField final : public ui::Element, private GraphPinValueSink {
    ROCKS_UI_ELEMENT(GraphPinValueField, Element)

public:
    explicit GraphPinValueField(Allocator& allocator) noexcept;
    ~GraphPinValueField() noexcept override;

    // 한 번만 부른다. 지금 값을 보인다. 오류: model·shaper가 비었거나 글자 크기가 0 이하
    // InvalidArgument, 두 번 AlreadyExists, 부품 만들기 실패.
    Result<void> Initialize(GraphPinValueFieldArgs&& args) noexcept;
    // 문서를 다시 읽어 보인다. 초점이 있거나 고르는 중인 칸의 값은 덮지 않는다. 오류: 할당,
    // 셰이핑.
    Result<void> Refresh() noexcept;
    // 문서에서 떼고 모델을 놓는다. 고치던 값은 버린다. 그 뒤의 칸은 보이던 값을 그대로 보이고
    // 아무것도 쓰지 않으며, Refresh는 NotReady다. 여러 번 불러도 된다.
    void Detach() noexcept;

    const GraphPinValuePlace& Place() const noexcept {
        return args_.place;
    }

    // "Connected"를 보이는지다.
    bool ShowsConnected() const noexcept;
    // 지금 보이는 값 칸이다(이어졌거나 핀이 없으면 null — 시험).
    ui::Element* ValueEditor() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    GraphPinValueCommit CommitPinValue(Guid node, Name pin,
                                       const nodegraph::GraphPinValue& value) noexcept override;
    bool BeginPinValueInteraction(Guid node, Name pin,
                                  nodegraph::GraphPinValueKind kind) noexcept override;
    GraphPinValueCommit
    UpdatePinValueInteraction(Guid node, Name pin,
                              const nodegraph::GraphPinValue& value) noexcept override;
    void EndPinValueInteraction(bool commit) noexcept override;
    bool ReturnPinValueFocus(uint32 user) noexcept override;
    Result<GraphAssetField> MakeAssetField(GraphAssetFieldArgs&& args) noexcept override;

    void DropEditor() noexcept;

    Allocator& allocator_;
    GraphPinValueFieldArgs args_{};
    GraphPinValueWriter writer_;
    SharedPtr<ui::TextLabel> connected_;
    SharedPtr<GraphPinValueEditor> editor_;
};

} // namespace rocks::editor
