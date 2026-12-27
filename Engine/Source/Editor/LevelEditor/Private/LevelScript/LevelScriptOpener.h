#pragma once

#include "LevelScriptNameDialog.h"
#include "LevelScriptWait.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::sparks::tools {

class LevelScriptWorkspace;

} // namespace rocks::sparks::tools

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// "Open Level Script" 명령이다(Docs/Design/LevelScript 11.10절 "열기 명령" — UE Open Level
// Blueprint). 레벨에 레벨 스크립트가 있으면 그 클래스의 파일을 외부 편집기로 연다. 없으면 파일을
// 만들어 열고, 컴파일되면 레벨에 지정한다(LevelScriptWait). 할 수 없는 까닭은 알림으로 보인다.
// 모듈 수명 객체이고 UI 스레드 전용이다.
//
// 사용 예:
//   if (LevelScriptOpener::CanOpen(context)) {
//       opener_.Open(context, *context.window);
//   }
class LevelScriptOpener final {
public:
    explicit LevelScriptOpener(Allocator& allocator) noexcept;
    ~LevelScriptOpener() noexcept;

    LevelScriptOpener(const LevelScriptOpener&) = delete;
    LevelScriptOpener& operator=(const LevelScriptOpener&) = delete;

    // 열린 레벨이 있고, 레벨 스크립트가 있거나 지금 만들 수 있는지다. 읽기 전용 레벨과 Tryout
    // 중에는 있는 것만 연다. context에 빠진 것이 있으면 거짓이다.
    static bool CanOpen(const LevelEditorMenuContext& context) noexcept;

    // 연다. 이름을 물을 때 창은 anchor가 붙은 창 위에 뜬다. CanOpen이 거짓이거나 이름 창이 떠
    // 있으면 아무것도 하지 않는다. context가 가리키는 것은 Detach까지 산다.
    void Open(const LevelEditorMenuContext& context, const ui::Element& anchor) noexcept;

    // 셸 프레임 확장의 세 함수다(ShellFrameExtension).
    void Update() noexcept;
    bool NeedsFrames() const noexcept;
    void Detach() noexcept;

    // 시험이 보는 부품이다.
    LevelScriptWait& Wait() noexcept {
        return wait_;
    }

    LevelScriptNameDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

private:
    // 새 파일의 자리와 이름을 정할 재료다.
    struct Draft;

    // 원문을 읽는다. withSchemas가 거짓이면 클래스의 파일만 찾는다(저장 컴파일이 꺼져 있어도 된다).
    // 값 false는 할 수 없음이고 까닭이 problem에 있다. 아래 함수들도 같다.
    Result<bool> LoadSources(const LevelEditorMenuContext& context, bool withSchemas,
                             sparks::tools::LevelScriptWorkspace& scripts,
                             Text& problem) const noexcept;
    Result<bool> OpenExisting(const LevelEditorMenuContext& context, ObjectHandle script,
                              Text& problem) noexcept;
    Result<bool> Create(const LevelEditorMenuContext& context, const ui::Element& anchor,
                        Text& problem) noexcept;
    Result<bool> MakeDraft(const LevelEditorMenuContext& context,
                           const sparks::tools::LevelScriptWorkspace& scripts, Draft& out,
                           Text& problem) const noexcept;
    Result<void> AskName(const LevelEditorMenuContext& context, const ui::Element& anchor,
                         const sparks::tools::LevelScriptWorkspace& scripts,
                         const Draft& draft) noexcept;
    void HandleName(bool created, StringView name, usize package) noexcept;
    Result<bool> CreateNamed(StringView name, usize package, Text& problem) noexcept;
    // 이름 창의 답으로 root 폴더의 패키지에 파일을 만든다. 원문을 다시 읽는다.
    Result<bool> CreateInPackage(StringView root, StringView name, Text& problem) noexcept;
    // 파일을 만들어 열고 클래스를 기다린다. name은 Levels 폴더 아래 경로다.
    Result<bool> CreateFile(const LevelEditorMenuContext& context,
                            const sparks::tools::LevelScriptWorkspace& scripts, usize package,
                            StringView name, Text& problem) noexcept;
    // 결과의 까닭이나 오류를 알림으로 보인다. 성공이면 아무것도 하지 않는다.
    void Report(const LevelEditorMenuContext& context, const Result<bool>& result,
                const Text& problem) const noexcept;

    Allocator& allocator_;
    LevelScriptWait wait_;
    // 이름 창과 그 답을 처리할 재료다.
    UniquePtr<LevelScriptNameDialog> dialog_;
    LevelEditorMenuContext asked_{};
    AssetId askedLevel_{};
    Array<String> askedPackages_;
};

} // namespace rocks::editor
