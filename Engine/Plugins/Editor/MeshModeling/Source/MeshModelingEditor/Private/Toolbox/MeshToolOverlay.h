#pragma once

#include "FrameRefresh.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class Frame;
class HorizontalStack;
class MenuAnchor;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletalMeshModelingLink;

// 도구가 켜진 동안 viewport 아래 가운데에 뜨는 판이다(Docs/Design/MeshModeling 4.2절 — UE
// MakeToolAcceptCancelWidget). 도구의 아이콘과 이름, 나뉜 수락 단추, 취소가 있다. 수락 단추는
// 마지막에 고른 대로 에셋에 적용하거나 도구만 끝내고, 메뉴에서 다른 쪽을 고른다. 완료하는 도구는
// 취소가 없다. 도구가 끄는 값의 글도 누른 자리 옆에 보인다. 판 밖은 입력을 받지 않는다. UI 스레드
// 전용이다.
class MeshToolOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(MeshToolOverlay, ui::Element)

public:
    MeshToolOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                    SharedPtr<SkeletalMeshModelingLink> link) noexcept;
    ~MeshToolOverlay() noexcept override;

    // 한 번만 부른다. lease는 이 요소의 코드다. 오류: 요소 만들기의 오류.
    Result<void> Initialize(ModuleLease lease) noexcept;
    void Release() noexcept;

    void ScheduleRefresh() noexcept {
        refresh_.Schedule();
    }
    void FlushPending() noexcept {
        refresh_.Flush();
    }
    // 보이던 도구의 이름과 아이콘을 바로 놓고 판을 숨긴다.
    void DropTool() noexcept;

    // --- 시험용
    bool IsShown() const noexcept;
    ui::Button* ApplyButton() const noexcept {
        return apply_.Get();
    }
    ui::Button* ExitButton() const noexcept {
        return exit_.Get();
    }
    ui::MenuAnchor* MoreButton() const noexcept {
        return more_.Get();
    }
    ui::TextLabel* PointerText() const noexcept {
        return pointerText_.Get();
    }
    ui::Button* CancelButton() const noexcept {
        return cancel_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildButtons(ui::HorizontalStack& row) noexcept;
    Result<void> BuildMore() noexcept;
    Result<SharedPtr<ui::Element>> MakeMoreMenu() noexcept;
    void Refresh() noexcept;
    Result<void> ShowTool() noexcept;
    Result<void> ShowPointerText() noexcept;

    // 요소의 코드다. 맨 먼저 선언해 나머지가 부서진 뒤에 놓는다.
    ModuleLease lease_{};
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SkeletalMeshModelingLink> link_;
    SharedPtr<ui::Frame> panel_;
    SharedPtr<ui::TextLabel> pointerText_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::Button> apply_;
    SharedPtr<ui::Button> exit_;
    SharedPtr<ui::MenuAnchor> more_;
    SharedPtr<ui::Button> cancel_;
    FrameRefresh refresh_;
};

} // namespace rocks::editor
