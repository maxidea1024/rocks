#pragma once

#include "ControlGeneratorPreview.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class ShellExtensions;

inline constexpr StringView ControlLfoEditorName = "ControlLfoEditor";
inline constexpr StringView ControlAdEnvelopeEditorName = "ControlAdEnvelopeEditor";

// 값을 스스로 내는 생성기(ControlLfo, ControlAdEnvelope) 편집기의 셸
// 등록이다(Docs/Design/AudioSystem 3.60c.5절). 창에는 생성기가 내는 값의 곡선이 있고 그 아래에 공용
// Details가 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   ControlGeneratorEditorRegistration editors(allocator);
//   (void)editors.Register(extensions, lease);
//   editors.Tick();       // 셸 프레임마다
//   editors.Release();
class ControlGeneratorEditorRegistration final {
public:
    explicit ControlGeneratorEditorRegistration(Allocator& allocator) noexcept;
    ~ControlGeneratorEditorRegistration() noexcept;

    ControlGeneratorEditorRegistration(const ControlGeneratorEditorRegistration&) = delete;
    ControlGeneratorEditorRegistration&
    operator=(const ControlGeneratorEditorRegistration&) = delete;

    // extensions는 Release까지 산다. 오류: 두 번 AlreadyExists, 각 등록의 오류. 실패하면 올린 것을
    // 모두 놓는다.
    Result<void> Register(ShellExtensions& extensions, const ModuleLease& lease) noexcept;

    // 열린 창의 내용을 닫고 모두 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    // 열린 창의 곡선을 지금 값에 맞춘다. 끄는 중인 값과 되돌리기도 다음 프레임에 보인다.
    void Tick() noexcept;

    // content를 내용으로 둔 창의 곡선이다. 없으면 null이다.
    const ControlGeneratorPreview* PreviewOf(const ui::Element& content) const noexcept;

private:
    // 열린 창 하나다. 창 내용의 release가 쥔다.
    struct Window {
        explicit Window(Allocator& allocator) noexcept : preview(allocator) {
        }

        ObjectHandle generator{};
        EditorPackageSet* packages = nullptr;
        ControlGeneratorPreview preview;
        AssetDetailsContent details{};
        // 창 내용이다(견주기만 한다).
        const ui::Element* content = nullptr;
        bool released = false;
    };

    Result<ShellExtensionToken> RegisterEditor(TypeId type, StringView name, TextLiteral text,
                                               const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    static void Refresh(Window& window) noexcept;
    static void ReleaseWindow(Window& window) noexcept;
    // 닫힌 창을 빼고 새 창을 적는다.
    Result<void> KeepWindow(const SharedPtr<Window>& window) noexcept;
    bool SelfCheck(const ui::Element& content) const noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    ShellExtensionToken lfoEditor_;
    ShellExtensionToken adEditor_;
    Array<WeakPtr<Window>> windows_;
};

} // namespace rocks::editor
