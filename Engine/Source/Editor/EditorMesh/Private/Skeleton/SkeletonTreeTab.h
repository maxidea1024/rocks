#pragma once

#include "SkeletonBoneReduction.h"
#include "SkeletonCommands.h"
#include "SkeletonEditing.h"
#include "SkeletonState.h"
#include "SkeletonViewOptions.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonTreePanel;

// 스킨 메시 창의 Skeleton Tree 탭이다(Docs/Design/MeshEditor 17.4절): 탭을 처음 놓을 때 내용을
// 만들고, 탭을 닫아도 창이 살아 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가 함께 쥔다. 소유 스레드
// 전용이다.
//
// 사용 예(탭 생성기):
//   auto content = tab->Content();
class SkeletonTreeTab final {
public:
    struct StartArgs {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonViewOptions> options{};
        SharedPtr<SkeletonEditing> editing{};
        SharedPtr<SkeletonCommands> commands{};
        // 없어도 된다(SkeletonTree::Args::reduction).
        SharedPtr<SkeletonBoneReduction> reduction{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit SkeletonTreeTab(Allocator& allocator) noexcept;
    ~SkeletonTreeTab() noexcept;

    SkeletonTreeTab(const SkeletonTreeTab&) = delete;
    SkeletonTreeTab& operator=(const SkeletonTreeTab&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // 내용이 상태와 편집을 그만 듣게 한다. 그것들은 준 쪽이 놓는다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // Start 전·Release 뒤 NotReady, 내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 만든 내용이다(아직 없으면 null).
    SkeletonTreePanel* Panel() const noexcept;

private:
    Allocator& allocator_;
    StartArgs args_{};
    SharedPtr<SkeletonTreePanel> panel_;
    bool started_ = false;
};

} // namespace rocks::editor
