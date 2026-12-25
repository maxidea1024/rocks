#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class MaterialBrush;
class TextLabel;
class TextShaper;
class ToolTip;

} // namespace rocks::ui

namespace rocks::editor {

// 그림 한 변과 둘레 여백이다(UE SGraphNodeMaterialBase — ExpressionPreviewSize 96, 여백 5).
inline constexpr float MaterialNodePictureSize = 96.0f;
inline constexpr float MaterialNodePicturePadding = 5.0f;
inline constexpr float MaterialNodeBodySize =
    MaterialNodePictureSize + 2.0f * MaterialNodePicturePadding;
// 값 툴팁이 읽는 그림 한 변의 칸 수다(UE FPreviewElement — 16×16 대상).
inline constexpr uint32 MaterialNodeValueSide = 16;

// 머티리얼 노드 안의 결과 그림이다(Docs/Design/MaterialEditor 12.5b절). 그리지 못하면 경고 그림을
// 가운데 두고 까닭을 툴팁으로 보인다. 아직 준비하지 않았으면 어두운 바탕만 있다. 무엇을 그릴지는
// MaterialNodePreviews가 정한다. 그림 위에 마우스를 두면 그 자리의 값을 툴팁으로 보인다(ME6d4
// 세부).
//
// 사용 예:
//   auto picture = SharedPtr<MaterialNodePicture>::TryMake(allocator, allocator, shaper);
//   picture.Value()->ShowBrush(brush);
//   if (picture.Value()->IsHovered()) { ... 값을 읽어 SetValues(values, 3) ... }
//   picture.Value()->ShowProblem(Text(MaterialNodeNoResultText));
//
// 스레드: UI 스레드 전용이다.
class MaterialNodePicture final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialNodePicture, ui::Element)

public:
    MaterialNodePicture(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MaterialNodePicture() noexcept override;

    void ShowBrush(SharedPtr<ui::MaterialBrush> brush) noexcept;
    void ShowProblem(const Text& reason) noexcept;
    // 바탕만 남긴다.
    void Clear() noexcept;

    bool HasBrush() const noexcept {
        return static_cast<bool>(brush_);
    }

    bool HasProblem() const noexcept {
        return hasProblem_;
    }

    // 마우스가 이 요소 위에 있는가다. 그동안만 값을 읽는다.
    bool IsHovered() const noexcept {
        return isHovered_;
    }

    // 마우스가 들어온 횟수다. 나갔다가 바로 들어와도 새로 들어온 것을 안다.
    uint32 HoverCount() const noexcept {
        return hoverCount_;
    }

    // 읽은 값을 준다: MaterialNodeValueSide 정사각형이고 위에서 아래 순서다. 앞의 components개
    // 채널을 보이며, 넷이면 셋만 보인다(그림에는 알파가 없다). 마우스가 나가면 버린다. 오류: 칸
    // 수가 다르면 InvalidArgument.
    Result<void> SetValues(Array<LinearColor>&& values, uint32 components) noexcept;
    void ClearValues() noexcept;

    bool HasValues() const noexcept {
        return !values_.IsEmpty();
    }

    // 지금 값 툴팁의 글이다. 값이 없거나 마우스가 그림 밖이면 비어 있다.
    StringView ValueText() const noexcept {
        return valueText_.View();
    }

    // 한 번이라도 화면에 그렸는가다. 보이지 않는 노드는 그림을 만들지 않는다.
    bool WasPainted() const noexcept {
        return wasPainted_;
    }

    // 마지막으로 물은 뒤 그렸는가다(실시간 그림을 보이는 동안만 이어 그린다).
    bool TakePainted() noexcept;
    bool IsPainted() const noexcept {
        return isPainted_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    // 자리만 적고 처리하지 않는다(노드와 캔버스가 받는다).
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    void SetReason(const Text& reason) noexcept;
    // 값 툴팁을 달거나 뗀다.
    void OfferValueToolTip(bool offers) noexcept;
    Result<SharedPtr<ui::Element>> MakeValueToolTip() noexcept;
    // 마우스가 있는 칸의 글을 다시 쓰고, 달라졌으면 열린 툴팁에 넣는다.
    void RefreshValueText() noexcept;
    Result<void> ShowValueText(ui::ToolTip& tip, ui::TextLabel& label) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::MaterialBrush> brush_;
    Array<LinearColor> values_;
    uint32 valueComponents_ = 0;
    // 마우스가 있는 그림 자리(0–1)다. 그림 밖이면 비어 있다.
    Optional<Vec2> hoverUv_;
    String valueText_;
    // 열려 있는 값 툴팁이다.
    WeakPtr<ui::ToolTip> valueTip_;
    WeakPtr<ui::TextLabel> valueLabel_;
    uint32 hoverCount_ = 0;
    bool isHovered_ = false;
    bool offersValue_ = false;
    bool hasProblem_ = false;
    mutable bool wasPainted_ = false;
    mutable bool isPainted_ = false;
};

} // namespace rocks::editor
