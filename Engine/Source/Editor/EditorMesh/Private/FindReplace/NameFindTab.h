#pragma once

#include "NameFindState.h"
#include "NameUse.h"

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

class AssetEditorWindow;
class MaterialParameterEditor;
class MeshEditorExtensions;
class NameFindPanel;
class NameReplacer;
class TransactionHistory;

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
        // 바꾸고 지운 것이 드는 실행 취소 기록이다.
        TransactionHistory* history = nullptr;
        // null이면 머티리얼의 파라미터는 고치지 못한다.
        MaterialParameterEditor* parameters = nullptr;
        // 고치지 못한 것을 알릴 창이다. 없어도 된다.
        AssetEditorWindow* window = nullptr;
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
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

    // 내용에 종류를 보이고, 이름이 비지 않으면 그것을 쓰는 곳을 찾는다. 탭은 부르는 쪽이 연다.
    // 오류: Content의 오류, 할당 실패.
    Result<void> FindUses(const NameUse& use) noexcept;

    // 찾는 조건과 결과다(Start 전이면 null).
    NameFindState* State() const noexcept;
    // 만든 내용이다(아직 없으면 null).
    NameFindPanel* Panel() const noexcept;

private:
    Allocator& allocator_;
    InspectorRowUi ui_{};
    // 내용의 요소도 함께 쥔다.
    SharedPtr<NameFindState> state_;
    SharedPtr<NameReplacer> replacer_;
    AssetEditorWindow* window_ = nullptr;
    SharedPtr<NameFindPanel> panel_;
    bool started_ = false;
};

} // namespace rocks::editor
