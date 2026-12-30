#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Image;

// 머리 칸의 메뉴 단추에 그리는 세로 점 셋이다(HeaderColumnCell). 폭만 원하고 높이는 원하지 않는다:
// 단추가 나타날 때 머리 줄의 높이가 바뀌지 않고, 그림은 칸보다 높으면 위아래로 넘쳐 그린다(UE
// STableColumnHeader의 음수 여백과 같은 구실).
class HeaderMenuIcon final : public Element {
    ROCKS_UI_ELEMENT(HeaderMenuIcon, Element)

public:
    explicit HeaderMenuIcon(Allocator& allocator) noexcept;

    // 오류: 두 번 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<Image> image_;
};

} // namespace rocks::ui
