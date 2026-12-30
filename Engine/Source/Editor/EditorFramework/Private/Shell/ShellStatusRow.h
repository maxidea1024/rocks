#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 상태 표시줄의 한 줄 배치다(Docs/Design/RocksStrata 44.4.5 11). 왼쪽부터 서랍 단추, 상태 글,
// 도구 막대, 진행 영역이다. 남는 폭은 상태 글이 받는다. 창이 좁으면 상태 글을 줄이고, 그래도
// 모자라면 도구 막대를 빼고(폭 0 — 일부만 남기면 넘침 단추가 옆 칸을 덮는다), 마지막으로 진행
// 영역을 줄인다. 서랍 단추는 그대로 둔다.
//
// 사용 예:
//   auto row = SharedPtr<ShellStatusRow>::TryMake(allocator, allocator);
//   (void)row.Value()->Initialize({.drawers = drawers,
//                                  .status = statusSection,
//                                  .toolBar = toolBarSection,
//                                  .progress = progressSection});
class ShellStatusRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ShellStatusRow, ui::Element)

public:
    struct InitArgs {
        // 서랍 단추 줄이다. 없을 수 있다.
        SharedPtr<ui::Element> drawers{};
        SharedPtr<ui::Element> status{};
        SharedPtr<ui::Element> toolBar{};
        SharedPtr<ui::Element> progress{};
    };

    explicit ShellStatusRow(Allocator& allocator) noexcept;

    // 한 번만 부른다. 오류: drawers 말고 빈 칸 InvalidArgument, 두 번째 호출 AlreadyExists, 자식
    // 붙이기 오류.
    Result<void> Initialize(InitArgs&& args) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    ui::Element* drawers_ = nullptr;
    ui::Element* status_ = nullptr;
    ui::Element* toolBar_ = nullptr;
    ui::Element* progress_ = nullptr;
};

} // namespace rocks::editor
