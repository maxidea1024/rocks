#pragma once

#include "LevelScriptActorEvent.h"
#include "LevelScriptFieldTask.h"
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
#include <SparksTools/LevelScriptEdit.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// "Add Reference to Level Script"와 "Add Level Script Event" 명령이다(Docs/Design/LevelScript
// 11.10절 "참조와 이벤트 추가"). 고른 Actor를 가리키는 `@edit` 필드를 레벨 스크립트에 넣고,
// 컴파일되면 그 필드에 Actor를 지정한다. 이벤트를 고르면 handler도 넣는다. 이미 그 Actor를 가리키는
// 필드가 있으면 그것을 쓴다. 원문은 외부 편집기로 연다. 할 수 없는 까닭은 알림으로 보인다. 모듈
// 수명 객체이고 UI 스레드 전용이다.
//
// 사용 예:
//   if (LevelScriptReferences::WhyNot(context, actor).IsEmpty()) {
//       references_.Add(context, *context.window, actor);
//       references_.Add(context, *context.window, actor, "ActorOverlapBegan");
//   }
class LevelScriptReferences final {
public:
    explicit LevelScriptReferences(Allocator& allocator) noexcept;
    ~LevelScriptReferences() noexcept;

    LevelScriptReferences(const LevelScriptReferences&) = delete;
    LevelScriptReferences& operator=(const LevelScriptReferences&) = delete;

    // actor를 열린 레벨의 레벨 스크립트에 넣을 수 없는 까닭이다. 넣을 수 있으면 비어 있다. 원문은
    // 보지 않는다. 메뉴의 켜짐과 툴팁이 쓴다.
    static Text WhyNot(const LevelEditorMenuContext& context, ObjectHandle actor) noexcept;

    // actor의 타입이 가진 이벤트를 가까운 클래스부터 out에 둔다. 작업 공간을 읽어 컴파일하므로 하위
    // 메뉴를 열 때만 부른다. 값 false는 읽지 못했거나 이벤트가 없음이고 까닭이 problem에 있다.
    // 오류: 폴더 읽기와 할당의 오류. true가 아니면 out은 비어 있다.
    Result<bool> ListEvents(const LevelEditorMenuContext& context, ObjectHandle actor,
                            Array<LevelScriptActorEvent>& out, Text& problem) const noexcept;

    // actor를 넣는다. event가 비어 있지 않으면 그 이벤트의 handler도 넣는다. 필드의 이름을 물을 때
    // 창은 anchor가 붙은 창 위에 뜬다. WhyNot이 비어 있지 않거나 이름 창이 떠 있으면 아무것도 하지
    // 않는다. context가 가리키는 것은 Detach까지 산다.
    void Add(const LevelEditorMenuContext& context, const ui::Element& anchor, ObjectHandle actor,
             StringView event = {}) noexcept;

    // 셸 프레임 확장의 세 함수다(ShellFrameExtension).
    void Update() noexcept;
    bool NeedsFrames() const noexcept;
    void Detach() noexcept;

    // 컴파일을 기다리는 필드의 수다(시험).
    usize WaitCount() const noexcept {
        return pending_.Size();
    }

    LevelScriptNameDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

private:
    // 명령 하나가 읽은 원문이다.
    struct Sources;

    // 컴파일을 기다리는 필드다.
    struct PendingField {
        explicit PendingField(Allocator& allocator) noexcept : type(allocator), module(allocator) {
        }

        UniquePtr<LevelScriptWait> wait;
        // wait가 가진 일이다. 기다리는 동안만 유효하다.
        const LevelScriptFieldTask* task = nullptr;
        String type;
        String module;
    };

    // 값 false는 할 수 없음이고 까닭이 problem에 있다. 비어 있으면 이미 알렸다. 아래 함수들도
    // 같다.
    Result<bool> Run(const LevelEditorMenuContext& context, const ui::Element& anchor,
                     ObjectHandle actor, StringView event, Text& problem) noexcept;
    // 레벨 스크립트의 원문을 읽고 클래스의 파일을 찾는다.
    Result<bool> Load(const LevelEditorMenuContext& context, Sources& sources,
                      Text& problem) const noexcept;
    // 이미 actor를 가리키거나 가리킬 필드를 쓴다. 없으면 used가 거짓이다.
    Result<bool> UseField(const LevelEditorMenuContext& context, const Sources& sources,
                          ObjectHandle actor, StringView event, bool& used, Text& problem) noexcept;
    Result<bool> AskName(const LevelEditorMenuContext& context, const ui::Element& anchor,
                         ObjectHandle actor, StringView event, StringView name) noexcept;
    void HandleName(bool confirmed, StringView name, usize package) noexcept;
    Result<bool> AddNamed(StringView name, Text& problem) noexcept;
    // 새 필드를 넣고 컴파일을 기다린다. name이 쓰이면 번호를 붙인다.
    Result<bool> AddField(const LevelEditorMenuContext& context, const Sources& sources,
                          ObjectHandle actor, StringView event, StringView name,
                          Text& problem) noexcept;
    // 쓰이지 않는 필드 이름을 고른다. reference의 이름은 쓰지 않는다.
    Result<bool> PickField(const LevelEditorMenuContext& context, const Sources& sources,
                           const sparks::tools::LevelScriptReference& reference, StringView name,
                           String& out, Text& problem) noexcept;
    Result<bool> StartWait(const LevelEditorMenuContext& context, const Sources& sources,
                           ObjectHandle actor,
                           const sparks::tools::LevelScriptReference& reference) noexcept;
    // request를 계산해 편집기로 보낸다.
    Result<bool> Send(const LevelEditorMenuContext& context, const Sources& sources,
                      const sparks::tools::LevelScriptEditRequest& request, Text& problem) noexcept;
    // className의 원문에 넣고 컴파일을 기다리는 필드의 이름인지다. 대소문자는 보지 않는다.
    bool IsPendingName(StringView className, StringView name) const noexcept;
    void RemoveFinished() noexcept;
    void Report(const LevelEditorMenuContext& context, const Result<bool>& result,
                const Text& problem) const noexcept;

    Allocator& allocator_;
    Array<UniquePtr<PendingField>> pending_;
    // 이름 창과 그 답을 처리할 재료다.
    UniquePtr<LevelScriptNameDialog> dialog_;
    LevelEditorMenuContext asked_{};
    AssetId askedLevel_{};
    ObjectHandle askedActor_{};
    String askedEvent_;
};

} // namespace rocks::editor
