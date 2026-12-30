#pragma once

#include "MaterialPrimitiveDataSlot.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CheckBox;
class HeaderRow;
class ListView;
class MenuAnchor;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// custom primitive data의 번호마다 이름과 미리보기 값을 보이는
// 표다(Docs/Design/MaterialEditor 13.6절 MED85 — UE SMaterialCustomPrimitiveDataPanel). 값은 이
// 표가 살아 있는 동안만 남고 머티리얼에 저장하지 않는다. "Use Preview Values"를 켜야 미리보기에
// 쓰인다. 오른쪽 클릭 메뉴로 값을 모두 0으로 하거나 노드의 기본값으로 채운다. UI 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<MaterialPrimitiveDataPanel>::TryMake(allocator, allocator, shaper);
//   if (!panel || !panel.Value()->Initialize()) { ... }
//   panel.Value()->SetOnChanged(MaterialPrimitiveDataPanel::ChangedHandler::CreateLambda(
//       [&preview](Span<const float> values) noexcept { preview.SetCustomPrimitiveData(values);
//       }));
//   panel.Value()->SetSlots(Move(slots));
class MaterialPrimitiveDataPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialPrimitiveDataPanel, Element)

public:
    // 미리보기에 쓸 값이 바뀌었다(PreviewData — 부르는 동안만 유효하다).
    using ChangedHandler = Delegate<void(Span<const float>)>;

    MaterialPrimitiveDataPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MaterialPrimitiveDataPanel() noexcept override;

    MaterialPrimitiveDataPanel(const MaterialPrimitiveDataPanel&) = delete;
    MaterialPrimitiveDataPanel& operator=(const MaterialPrimitiveDataPanel&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 보일 칸을 바꾼다(번호 순이어야 한다). 남은 번호의 값은 그대로고 사라진 번호의 값은 0이 된다.
    void SetSlots(Array<MaterialPrimitiveDataSlot>&& slots) noexcept;
    Span<const MaterialPrimitiveDataSlot> Slots() const noexcept;

    // 미리보기 값을 쓸지다(처음에는 끔).
    void SetUsesPreviewValues(bool uses) noexcept;
    bool UsesPreviewValues() const noexcept {
        return usesValues_;
    }

    // index번의 미리보기 값이다. 가질 수 없는 번호면 0이다.
    float PreviewValue(int32 index) const noexcept;
    // 보이는 번호의 값을 바꾼다. 보이지 않는 번호면 아무것도 하지 않는다.
    void SetPreviewValue(int32 index, float value) noexcept;
    // 모두 0으로 한다.
    void ClearValues() noexcept;
    // 노드의 기본값으로 채운다.
    void CopyDefaults() noexcept;

    // 0번부터 마지막 번호까지의 값이다. 쓰지 않거나 칸이 없으면 비어 있다. 다음 바뀜까지 유효하다.
    Span<const float> PreviewData() const noexcept;

    void SetOnChanged(ChangedHandler&& handler) noexcept {
        onChanged_ = Move(handler);
    }

    // window(창 좌표)에 메뉴를 연다. 열지 못하면 Warning을 남기고 거짓이다.
    bool OpenMenu(Vec2 window, uint32 user = 0) noexcept;

    // 부품이다(Initialize 전이면 null).
    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::CheckBox* Check() const noexcept {
        return check_.Get();
    }

    ui::MenuAnchor* Menu() const noexcept {
        return menu_.Get();
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    class Rows;

    static constexpr usize ValueCount = static_cast<usize>(material::MaxCustomPrimitiveDataFloats);

    Result<void> BuildTable() noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    // 칸이 있고 가질 수 있는 번호인지다.
    bool IsListed(int32 index) const noexcept;
    // 값을 메뉴로 바꾼 뒤다(칸을 다시 채운다).
    void ShowValues() noexcept;
    void NotifyIfChanged() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<Rows> rows_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::CheckBox> check_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> empty_;
    SharedPtr<ui::MenuAnchor> menu_;
    ChangedHandler onChanged_{};
    float values_[ValueCount] = {};
    // 마지막으로 알린 값이다.
    float notified_[ValueCount] = {};
    usize notifiedCount_ = 0;
    bool usesValues_ = false;
};

} // namespace rocks::editor
