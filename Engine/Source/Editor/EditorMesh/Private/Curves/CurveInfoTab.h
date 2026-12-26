#pragma once

#include "CurveInfoEdits.h"
#include "CurveInfoState.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class CurveInfoPanel;
class EditorCommands;

// Anim Curves 탭이다(Docs/Design/MeshEditor 17.11절 MX9g2 1): 탭을 처음 놓을 때 내용을 만들고,
// 탭을 닫아도 창이 살아 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가 함께 쥔다. 소유 스레드
// 전용이다.
//
// 사용 예(탭 생성기):
//   auto content = tab->Content();
class CurveInfoTab final {
public:
    struct StartArgs {
        SharedPtr<CurveInfoState> state{};
        SharedPtr<CurveInfoEdits> edits{};
        // 목록의 키 명령이다. 요소보다 오래 산다. null이면 키가 없다(Warning).
        const EditorCommands* commands = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 커브를 쓰는 곳을 찾는 화면을 연다. 빈 이름이면 찾는 글을 바꾸지 않는다. 비면 그 단추와
        // 메뉴가 없다.
        Delegate<void(Name)> findUses{};
    };

    explicit CurveInfoTab(Allocator& allocator) noexcept;
    ~CurveInfoTab() noexcept;

    CurveInfoTab(const CurveInfoTab&) = delete;
    CurveInfoTab& operator=(const CurveInfoTab&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(StartArgs&& args) noexcept;
    // 내용이 상태를 그만 듣게 한다. 상태는 준 쪽이 놓는다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // Start 전·Release 뒤 NotReady, 내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 만든 내용이다(아직 없으면 null).
    CurveInfoPanel* Panel() const noexcept;

private:
    Allocator& allocator_;
    StartArgs args_{};
    SharedPtr<CurveInfoPanel> panel_;
    bool started_ = false;
};

} // namespace rocks::editor
