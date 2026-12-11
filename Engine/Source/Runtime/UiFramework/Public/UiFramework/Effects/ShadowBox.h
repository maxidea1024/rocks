#pragma once

#include <UiCore/Declarative.h>
#include <UiCore/Styles/BoxShadow.h>

#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

// 그림자 모양의 출처다(Docs/Design/UiToolkit 45.3절 6항·45.4절).
enum class ShadowShape : uint8 {
    // 자기 사각형(모서리 반경 cornerRadius)의 상자 그림자다.
    Box,
    // 자식이 그린 알파를 따르는 그림자다(SH-SHAPE에서 구현 — 그 전에는 InvalidArgument).
    Content
};

// 자식 하나 뒤에 그림자를 그린다(UE에는 없다 — CSS box-shadow, Docs/Design/UiToolkit 45.3절 6항).
// 아무 요소나 감싸면 그림자가 생기는 범용 경로다. 원하는 크기는 자식과 같고 그림자는 배치에
// 영향이 없다. 그림자는 자기 경계 밖으로 나가며 자기 경계로는 자르지 않는다(자르는 부모 안에서는
// 잘린다). 보관 표면(OffscreenLayer처럼 요소 경계 크기의 표면) 안에 두면 그림자가 그
// 표면 경계에서 잘리므로, 그림자 범위(offset + spread + 1.5 × blur)만큼 여백을 두고 감싼다. 원래
// 상자 안에는 그림자를 그리지 않아 반투명 자식 아래로 비치지 않는다.
//
// 사용 예(둥근 카드에 중간 높이 그림자):
//   auto card = ShadowBox::Make(allocator, {.content = panel,
//                                           .shadow = ShadowElevationMedium,
//                                           .cornerRadius = {8, 8, 8, 8}});
class ROCKS_UIFRAMEWORK_API ShadowBox final : public SizeBox {
    ROCKS_UI_ELEMENT(ShadowBox, SizeBox)

public:
    struct Args {
        ElementChild content{};
        BoxShadow shadow{};
        // 그림자 상자의 모서리 반경(왼쪽 위부터 시계 방향, 로컬 단위)이다. 자식 모양과 맞춘다.
        Vec4 cornerRadius{};
        ShadowShape shape = ShadowShape::Box;
        ElementArgs common{};
    };

    // Build·Make로 중첩할 때 자식과 그림자를 한 번에 연결한다. 값이 무효면 InvalidArgument다.
    Result<void> Construct(Args&& args) noexcept;

    explicit ShadowBox(Allocator& allocator) noexcept;

    // 그림자다. 값이 유한하지 않거나 blur가 음수이거나 색이 무효면 InvalidArgument이고 값은
    // 그대로다.
    Result<void> SetShadow(const BoxShadow& shadow) noexcept;
    const BoxShadow& GetShadow() const noexcept;
    // 모서리 반경이다. 음수·유한하지 않으면 InvalidArgument다.
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    Vec4 GetCornerRadius() const noexcept;
    // 모양 출처다. Content는 아직 없어 InvalidArgument다(45.3절 6항 — SH-SHAPE).
    Result<void> SetShape(ShadowShape shape) noexcept;
    ShadowShape GetShape() const noexcept;

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    BoxShadow shadow_{};
    Vec4 cornerRadius_{};
    ShadowShape shape_ = ShadowShape::Box;
};

} // namespace rocks::ui
