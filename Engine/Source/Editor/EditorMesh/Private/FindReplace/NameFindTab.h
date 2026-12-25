#pragma once

#include "NameFindState.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class NameFindPanel;

// Find/Replace 탭이다(Docs/Design/MeshEditor 17.12절 MX9h2 1): 탭을 처음 놓을 때 내용을 만들고,
// 탭을 닫아도 창이 살아 있는 동안 같은 내용을 쥔다. 창과 탭 생성기가 함께 쥔다. 소유 스레드
// 전용이다.
//
// 사용 예(탭 생성기):
//   auto content = tab->Content();
class NameFindTab final {
public:
    struct StartArgs {
        // 이름을 찾을 에셋이다. Release까지 산다.
        EditorPackageSet* packages = nullptr;
        InspectorRowUi ui{};
    };

    explicit NameFindTab(Allocator& allocator) noexcept;
    ~NameFindTab() noexcept;

    NameFindTab(const NameFindTab&) = delete;
    NameFindTab& operator=(const NameFindTab&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 내용이 에셋을 그만 읽게 한다.
    void Release() noexcept;

    // 탭 내용이다. 처음 부를 때 만들고 그 뒤에는 같은 요소다. 실패하면 다음에 다시 만든다. 오류:
    // Start 전·Release 뒤 NotReady, 내용 짓기의 오류.
    Result<SharedPtr<ui::Element>> Content() noexcept;

    // 찾는 조건과 결과다(Start 전이면 null).
    NameFindState* State() const noexcept;
    // 만든 내용이다(아직 없으면 null).
    NameFindPanel* Panel() const noexcept;

private:
    Allocator& allocator_;
    InspectorRowUi ui_{};
    // 내용의 요소도 함께 쥔다.
    SharedPtr<NameFindState> state_;
    SharedPtr<NameFindPanel> panel_;
    bool started_ = false;
};

} // namespace rocks::editor
