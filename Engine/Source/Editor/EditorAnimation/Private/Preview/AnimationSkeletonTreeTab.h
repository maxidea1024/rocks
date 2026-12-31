#pragma once

#include "AnimationSkeletonTreePanel.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class DockManager;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

struct AssetEditorArgs;

// 애니메이션 창 하나의 Skeleton Tree 탭이다(Docs/Design/AnimationGraph 23.8.2절). 내용은 탭을 처음
// 놓을 때 만들고, 탭을 닫아도 남긴다. 창과 탭 생성기가 함께 쥔다. UI 스레드 전용이다.
//
// 사용 예(창의 독 짓기):
//   auto tree = AddAnimationSkeletonTreeTab(allocator, area, MySkeletonTreeTab, editor, panel);
//   (void)area.Dock(MySkeletonTreeTab, MyDetailsTab, ui::DockSide::Center);
//   tree.Value()->Release();   // panel->Release() 전
class AnimationSkeletonTreeTab final {
public:
    AnimationSkeletonTreeTab(Allocator& allocator,
                             AnimationSkeletonTreePanel::Args&& args) noexcept;
    ~AnimationSkeletonTreeTab() noexcept;

    AnimationSkeletonTreeTab(const AnimationSkeletonTreeTab&) = delete;
    AnimationSkeletonTreeTab& operator=(const AnimationSkeletonTreeTab&) = delete;

    // 내용이 미리 보기를 그만 듣는다. 뒤에는 새 내용을 만들지 않는다. 여러 번 불러도 된다.
    void Release() noexcept;

    // 탭의 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // 놓은 뒤 NotReady, 내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 만든 내용이다. 아직 없으면 null이다.
    AnimationSkeletonTreePanel* Panel() const noexcept {
        return panel_.Get();
    }

private:
    Allocator& allocator_;
    AnimationSkeletonTreePanel::Args args_;
    SharedPtr<AnimationSkeletonTreePanel> panel_;
    bool isReleased_ = false;
};

// "Skeleton Tree" 탭을 만들어 area에 id로 등록한다. 자리는 부르는 쪽이 정한다. panel은 Build를 마친
// 것이고, 돌려준 탭보다 나중에 Release한다. 오류: panel이 null이거나 놓였음 InvalidArgument, 할당과
// 등록의 오류.
Result<SharedPtr<AnimationSkeletonTreeTab>>
AddAnimationSkeletonTreeTab(Allocator& allocator, ui::DockManager& area, StringView id,
                            const AssetEditorArgs& editor,
                            const SharedPtr<AnimationPreviewPanel>& panel) noexcept;

} // namespace rocks::editor
