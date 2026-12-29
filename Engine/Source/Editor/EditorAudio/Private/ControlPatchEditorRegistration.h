#pragma once

#include "ControlPatchCurveList.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;
class ShellExtensions;

inline constexpr StringView ControlPatchEditorName = "ControlPatchEditor";

// patch(ControlPatch) 편집기의 셸 등록이다(Docs/Design/AudioSystem 3.65.4·3.66절). 창은 좌우로
// 나뉜다. 왼쪽은 공용 Details, 오른쪽은 입력마다의 곡선이다. Custom 곡선은 거기서 고친다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   ControlPatchEditorRegistration editor(allocator);
//   (void)editor.Register(extensions, lease);
//   editor.Tick();        // 셸 프레임마다
//   editor.Release();
class ControlPatchEditorRegistration final {
public:
    explicit ControlPatchEditorRegistration(Allocator& allocator) noexcept;
    ~ControlPatchEditorRegistration() noexcept;

    ControlPatchEditorRegistration(const ControlPatchEditorRegistration&) = delete;
    ControlPatchEditorRegistration& operator=(const ControlPatchEditorRegistration&) = delete;

    // extensions는 Release까지 산다. 오류: 두 번 AlreadyExists, 등록의 오류.
    Result<void> Register(ShellExtensions& extensions, const ModuleLease& lease) noexcept;

    // 열린 창의 내용을 닫고 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    // 열린 창의 곡선을 지금 값에 맞춘다. 끄는 중인 값과 되돌리기도 다음 프레임에 보인다.
    void Tick() noexcept;

    // content를 내용으로 둔 창의 곡선이다. 없으면 null이다.
    const ControlPatchCurveList* CurvesOf(const ui::Element& content) const noexcept;

private:
    // 열린 창 하나다. 창 내용의 release가 쥔다.
    struct Window {
        explicit Window(Allocator& allocator) noexcept : curves(allocator) {
        }

        ObjectHandle patch{};
        EditorPackageSet* packages = nullptr;
        // 창 검사가 self-test 에셋을 고칠 때 쓴다.
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ControlPatchCurveList curves;
        AssetDetailsContent details{};
        // 창 내용이다(견주기만 한다).
        const ui::Element* content = nullptr;
        bool released = false;
    };

    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    static void Refresh(Window& window) noexcept;
    static void ReleaseWindow(Window& window) noexcept;
    // 닫힌 창을 빼고 새 창을 적는다.
    Result<void> KeepWindow(const SharedPtr<Window>& window) noexcept;
    SharedPtr<Window> FindWindow(const ui::Element& content) const noexcept;
    bool SelfCheck(const ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    // self-test 에셋에 입력 셋을 더해 그 곡선을 캡처한다.
    static bool CheckInputCurves(Window& window, const PanelSelfCheckContext& context,
                                 Allocator& allocator) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    ShellExtensionToken editor_;
    Array<WeakPtr<Window>> windows_;
};

} // namespace rocks::editor
