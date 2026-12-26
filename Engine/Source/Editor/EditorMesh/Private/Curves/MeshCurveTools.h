#pragma once

#include "CurveInfoEdits.h"
#include "CurveInfoState.h"
#include "CurveInfoTab.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;
class EditorCommands;

// 메시나 스켈레톤 창의 커브 도구 묶음이다(Docs/Design/MeshEditor 17.11절): 상태, 편집, Anim Curves
// 탭. 창이 하나를 갖는다. 고른 커브의 값은 Details 탭(SkeletonDetailsTab)이 보인다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto tools = UniquePtr<MeshCurveTools>::TryMake(allocator, allocator);
//   auto started = tools.Value()->Start({.document = document, .owner = mesh, .shaper = shaper,
//                                        .packages = &packages, .commands = shell});
class MeshCurveTools final {
public:
    // 포인터는 Release까지 산다. packages가 없으면 고칠 수 없고, commands가 없으면 키가 없다
    // (Warning).
    struct StartArgs {
        EditDocument* document = nullptr;
        // 커브 정보를 가진 SkeletalMesh나 Skeleton이다.
        ObjectHandle owner{};
        SharedPtr<ui::TextShaper> shaper{};
        EditorPackageSet* packages = nullptr;
        const EditorCommands* commands = nullptr;
        // 고치지 못한 까닭을 알릴 창이다. 없어도 된다.
        AssetEditorWindow* window = nullptr;
        // 클립보드다. 시험이 바꾼다.
        ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                              .writeClipboardText = &platform::WriteClipboardText};
        // 커브를 쓰는 곳을 찾는 화면을 연다. 빈 이름이면 찾는 글을 바꾸지 않는다. 비면 그 단추와
        // 메뉴가 없다.
        Delegate<void(Name)> findUses{};
    };

    explicit MeshCurveTools(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    ~MeshCurveTools() noexcept;

    MeshCurveTools(const MeshCurveTools&) = delete;
    MeshCurveTools& operator=(const MeshCurveTools&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 상태·탭의 오류.
    Result<void> Start(StartArgs&& args) noexcept;
    // 탭 내용, 편집, 상태 차례로 놓는다.
    void Release() noexcept;

    const SharedPtr<CurveInfoState>& State() const noexcept {
        return state_;
    }

    const SharedPtr<CurveInfoEdits>& Edits() const noexcept {
        return edits_;
    }

    const SharedPtr<CurveInfoTab>& Tab() const noexcept {
        return tab_;
    }

private:
    Allocator& allocator_;
    // 탭의 요소도 함께 쥔다.
    SharedPtr<CurveInfoState> state_;
    SharedPtr<CurveInfoEdits> edits_;
    SharedPtr<CurveInfoTab> tab_;
};

} // namespace rocks::editor
