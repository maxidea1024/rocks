#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ScrollBar;
class ScrollView;

} // namespace rocks::ui

namespace rocks::editor {

// Platform Stats의 표를 가로로 넘기고, 세로 막대를 그 오른쪽 밖에 늘 보이게 둔다
// (Docs/Design/MaterialEditor 14.6절 MED93 — UE SMaterialEditorStatsWidget의 바깥 막대).
//
// 사용 예:
//   (void)area.Initialize(table, rows);   // rows는 table 안의 세로 ScrollView다
//
// UI 스레드 전용이다.
class MaterialPlatformScrollArea final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialPlatformScrollArea, ui::Element)

public:
    explicit MaterialPlatformScrollArea(Allocator& allocator) noexcept;
    ~MaterialPlatformScrollArea() noexcept override;

    // 한 번만 부른다. rows의 안쪽 막대는 꺼진다. 오류: 빈 인자나 두 번째 부름 InvalidArgument,
    // 할당 실패.
    Result<void> Initialize(const SharedPtr<ui::Element>& table,
                            const SharedPtr<ui::ScrollView>& rows) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

    // 시험이 본다. Initialize 전이면 null이다.
    ui::ScrollBar* Bar() const noexcept {
        return bar_.Get();
    }

private:
    Allocator& allocator_;
    SharedPtr<ui::ScrollView> sideways_;
    SharedPtr<ui::ScrollView> rows_;
    SharedPtr<ui::ScrollBar> bar_;
    // 지난 배치에서 행이 넘쳤는가다.
    bool overflows_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
