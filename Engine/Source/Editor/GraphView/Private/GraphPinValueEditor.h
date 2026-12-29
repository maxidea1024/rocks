#pragma once

#include <GraphView/GraphPinValueSink.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphNodePinValue.h>
#include <GraphView/GraphNodeStyle.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CheckBox;
class ColorPickerButton;
class EditableTextBox;
class NumericEntryBox;
class TextComboBox;
class TextShaper;
class VectorInputBox;

} // namespace rocks::ui

namespace rocks::editor {

// 노드 안 입력 핀 값 편집기다(Docs/Design/NodeGraph 11.4.7절 GD-V54 — UE SGraphPinNum·
// SGraphPinVector·SGraphPinColor·SGraphPinBool·SGraphPinEnum·SGraphPinString). kind마다 부품 하나를
// 자식으로 쥔다: Float·Integer NumericEntryBox(끌기 없음), Vector2–4 VectorInputBox(성분 이름표),
// Color ColorPickerButton(실시간 bracket), Bool CheckBox, Enum TextComboBox, Text
// EditableTextBox(한 줄), Asset 호스트 공장의 칸(공장이 없으면 id 글). 반영은 sink로 보낸다(칸은
// Enter·초점 잃음, 성분 칸은 그 성분만, 체크·고르기는 즉시). 거부면 칸을 모델 값으로 되돌리고
// 사유를 다음 반영까지 보인다(글 칸은 오류 표지, 그 밖은 tooltip).
//
// 다시 채우기(Refresh)는 값만 바꾸고 kind는 바꾸지 않는다 — 초점·팝업·bracket 중(Busy)이면 값을
// 덮지 않는다. 편집기 안 Esc는 모델 값으로 되돌리고 초점을 캔버스로 돌려준다(GD-V56).
//
// 수명: 노드 Element가 만들고 쥔다. 없애기 전에 Detach로 sink와 부품 콜백을 끊는다. 소유 스레드
// 전용이다.
class GraphPinValueEditor final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphPinValueEditor, Element)

public:
    GraphPinValueEditor(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        ui::Platform platform) noexcept;
    ~GraphPinValueEditor() noexcept override;

    // kind의 부품을 만들고 값을 보인다. 한 번만 부른다. 오류: kind None InvalidArgument, 부품
    // 만들기 실패(할당·셰이핑).
    Result<void> Initialize(Name pin, const GraphNodePinValue& value,
                            const GraphNodeStyle& style) noexcept;
    // 모델 값을 바꾼다(Reusable이 아니면 InvalidArgument — 부른 쪽이 새로 만든다). 켜짐은 늘
    // 따르고, 값은 Busy가 아닐 때만 보인다.
    Result<void> Refresh(const GraphNodePinValue& value) noexcept;
    // 노드 안의 좁은 모양 대신 테마의 보통 칸으로 보인다(Details — 11.4.22절). Initialize 전에
    // 부른다.
    void UseThemeLook() noexcept {
        themeLook_ = true;
    }

    // 이 편집기를 pin의 새 서술 info에 다시 쓸 수 있는지다(핀·kind·범위·성분 이름·Enum 항목·
    // alpha가 같음 — 다르면 부품을 새로 만든다).
    bool Reusable(Name pin, const nodegraph::GraphPinValueInfo& info) const noexcept;
    // 반영을 보낼 곳과 노드다(null이면 편집을 꺼 둔다).
    void SetSink(GraphPinValueSink* sink, Guid node) noexcept;
    // sink와 부품 콜백을 끊고 열린 bracket을 되돌린다(없애기 전에 부른다).
    void Detach() noexcept;

    Name Pin() const noexcept {
        return pin_;
    }

    nodegraph::GraphPinValueKind Kind() const noexcept {
        return value_.info.kind;
    }

    const GraphNodePinValue& Value() const noexcept {
        return value_;
    }

    // 초점·팝업·bracket 중인지다(다시 채우기가 값을 덮지 않는다).
    bool Busy() const noexcept;
    // 초점이 있는 칸이면 초점을 캔버스로 돌려 확정한다(LOD로 숨기기 전 — GD-V52).
    void FlushEdit() noexcept;
    // 보이는 거부 사유다(없으면 빈 Text — 시험).
    const Text& RejectReason() const noexcept {
        return reason_;
    }

    // 부품이다(kind에 맞는 것만 null이 아니다 — 시험).
    ui::Element* Control() const noexcept {
        return control_.Get();
    }

    ui::NumericEntryBox* Numeric() const noexcept {
        return numeric_;
    }

    ui::VectorInputBox* Vector() const noexcept {
        return vector_;
    }

    ui::ColorPickerButton* ColorButton() const noexcept {
        return color_;
    }

    ui::CheckBox* Check() const noexcept {
        return check_;
    }

    ui::TextComboBox* Combo() const noexcept {
        return combo_;
    }

    // 호스트 공장이 만든 에셋 칸인지다.
    bool HasAssetField() const noexcept {
        return asset_.element.Get() != nullptr;
    }

    ui::EditableTextBox* TextEntry() const noexcept {
        return text_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           ui::KeyChord chord) noexcept override;

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

private:
    // 에셋 칸의 delegate가 함께 쥔다. Detach가 비우므로 노드가 사라진 뒤의 고르기는 버려진다.
    struct AssetFieldOwner {
        GraphPinValueEditor* editor = nullptr;
    };

    Result<void> MakeControl() noexcept;
    Result<void> MakeNumeric() noexcept;
    Result<void> MakeVector() noexcept;
    Result<void> MakeColor() noexcept;
    Result<void> MakeCheck() noexcept;
    Result<void> MakeCombo() noexcept;
    Result<void> MakeText() noexcept;
    Result<void> MakeAsset() noexcept;
    // 켜짐을 맞춘다. 에셋 칸은 늘 켜 두고 칸이 고치기만 막는다(찾아가기는 된다 — UE와 같다).
    void SyncEnabled() noexcept;
    Result<void> ShowAssetId() noexcept;
    // 모델 값을 부품에 보인다(콜백은 무시 — filling_).
    Result<void> ShowValue() noexcept;
    // value를 sink로 보낸다(거부면 되돌리고 사유를 보인다).
    void Commit(const nodegraph::GraphPinValue& value) noexcept;
    void ApplyCommit(const GraphPinValueCommit& result) noexcept;
    void ShowReason(const Text& reason) noexcept;
    // 색 bracket 변경·끝이다.
    void UpdateColor(LinearColor color) noexcept;
    void EndColor(bool commit) noexcept;
    // 초점이 이 편집기 안에 있는 사용자다(없으면 비었다).
    bool FocusWithin(uint32 user) const noexcept;
    void ForEachTextBox(Delegate<void(ui::EditableTextBox&)>&& visit) const noexcept;
    bool Editing() const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    GraphPinValueSink* sink_ = nullptr;
    Guid node_;
    Name pin_;
    GraphNodePinValue value_;
    GraphNodeStyle style_;
    SharedPtr<ui::Element> control_;
    ui::NumericEntryBox* numeric_ = nullptr;
    ui::VectorInputBox* vector_ = nullptr;
    ui::ColorPickerButton* color_ = nullptr;
    ui::CheckBox* check_ = nullptr;
    ui::TextComboBox* combo_ = nullptr;
    ui::EditableTextBox* text_ = nullptr;
    GraphAssetField asset_;
    SharedPtr<AssetFieldOwner> assetOwner_;
    // Enum 항목 이름이다(info.enumEntries 순서 — schema 정적 글자를 빌린다).
    Array<StringView> enumNames_;
    Text reason_;
    // 값을 부품에 넣는 중이다(부품 콜백을 무시한다).
    bool filling_ = false;
    // Esc 되돌림 중이다(초점 잃음 commit을 무시한다).
    bool reverting_ = false;
    // 색 bracket이 열려 있다.
    bool bracket_ = false;
    bool initialized_ = false;
    bool themeLook_ = false;
};

} // namespace rocks::editor
