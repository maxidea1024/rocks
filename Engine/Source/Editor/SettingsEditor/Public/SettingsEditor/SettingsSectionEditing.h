#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class EditorCommands;
class InspectorEditGate;

// 설정 화면 밖의 화면이 설정 struct 하나를 고치는 창구다(Docs/Design/RocksStrata 31장 세부 17).
// SettingsEditorModuleApi::EditSection이 만든다. 설정 세션 하나를 쥐므로 열린 설정 화면과 값·편집
// 기록이 같고, 확정된 편집은 설정 화면과 같은 길로 대상 층에 저장된다.
//
// 값은 대리 객체 Object()의 `value` 필드(InstancedStruct<>)에 담긴 요청한 struct다. 필드 경로는
// `value.{멤버}`이고 고치는 길은 Commands()뿐이다(value를 통째로 쓰는 것은 거절한다).
//
// 사용 예(이 문서로 Inspector를 채우는 화면):
//   auto editing = settings->EditSection(config, modules, GeneratedType<ProbeSettings>::Id());
//   if (!editing) { ... 안내 글 ... }
//   InspectorTargets targets{.document = &editing.Value()->Document(), ...};
//   // 프레임마다
//   editing.Value()->Flush();
//
// 수명: SettingsEditor 모듈이 내려가기 전에 부순다. Document()·Commands()·EditGate()를 쓰는 보기와
// MakeUndoCommands가 준 목록은 이 객체보다 먼저 놓는다. 소유 스레드(편집기 UI 스레드) 전용이다.
class SettingsSectionEditing {
public:
    virtual ~SettingsSectionEditing() noexcept = default;

    virtual EditDocument& Document() noexcept = 0;
    virtual EditCommands& Commands() noexcept = 0;

    // 대리 객체다(SettingsSectionObject).
    virtual ObjectHandle Object() const noexcept = 0;

    // Inspector 행의 쓰기 가능 여부와 안내다(UserConfig 아닌 멤버, 가린 층).
    virtual InspectorEditGate& EditGate() noexcept = 0;

    // 대상 층(Editor 설정은 사용자 층)에 쓸 수 있는지다.
    virtual bool CanWrite() const noexcept = 0;

    // 요청한 struct의 지금 값이다(끄는 중인 값 포함, 읽지 못하면 null). 다음 편집이나 Flush까지
    // 유효하다.
    virtual const void* Value() noexcept = 0;

    // 바깥에서 바뀐 설정을 대리 값으로 다시 읽는다(편집 기록을 비운다). 프레임마다 부른다.
    virtual void Flush() noexcept = 0;

    // Generic Undo·Redo를 설정 편집 기록에 잇는 명령 목록을 만든다. 화면이 키 이벤트를 이 목록에
    // 먼저 물으면 창의 다른 기록으로 가지 않는다. Generic 명령 집합이 없으면 Warning을 남기고
    // null을 준다. 오류: 할당·잇기 실패.
    //
    // 사용 예:
    //   if (commands_ && commands_->Process(key.chord, key.input.repeat)) { return Handled(); }
    virtual Result<SharedPtr<ui::CommandList>>
    MakeUndoCommands(const EditorCommands* commands) noexcept = 0;
};

} // namespace rocks::editor
