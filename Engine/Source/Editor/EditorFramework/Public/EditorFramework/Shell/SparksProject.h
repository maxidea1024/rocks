#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/SparksProgramChange.h>
#include <Localization/Text.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 저장 컴파일의 진단을 보이는 Message Log listing의 id다(EditorNotifications::
// AddShowMessageLogLink).
inline constexpr StringView SparksMessageLogId = "Sparks";

// 저장 컴파일의 지금 상태다.
enum class SparksCompileState : uint8 {
    // 저장해도 컴파일하지 않는다. 까닭은 CompileOffReason이다.
    Off,
    // 사용자가 취소해 다음 저장까지 멈췄다.
    Cancelled,
    // 지금 원문의 컴파일이 실패했다. 고쳐서 저장할 때까지 새 클래스가 생기지 않는다.
    Failed,
    // 컴파일 중이거나, 원문이 바뀌기를 기다린다.
    Ready
};

// 연 프로젝트의 Sparks 원문과 저장 컴파일이다(Docs/Design/LevelScript 11.10절 LS4c5). 원문을 만들고
// 그 클래스가 생기기를 기다리는 편집기 명령이 쓴다. 셸이 구현해 PanelContext::sparks와
// LevelEditorMenuContext::sparks로 준다. 셸 수명 동안 살고 UI 스레드 전용이다.
//
// 사용 예:
//   if (!project.IsCompileEnabled()) { ShowProblem(project.CompileOffReason()); return; }
//   changed_ = project.OnProgramChanged().TryAddRaw(this, &MyCommand::ProgramChanged).Value();
//   ... 파일을 쓴다. 저장 컴파일이 돌고 ProgramChanged(SparksProgramChange::Applied)가 온다 ...
class SparksProject {
public:
    virtual ~SparksProject() = default;

    // 프로젝트 이름(기술자 파일 이름)이다. 프로젝트가 없으면 비어 있다.
    virtual StringView Name() const noexcept = 0;

    // 원문을 저장하면 컴파일해 편집 World에 적용하는지다. 거짓이면 새로 쓴 원문의 클래스가 생기지
    // 않는다.
    virtual bool IsCompileEnabled() const noexcept = 0;

    // 컴파일하지 않는 까닭이다(IsCompileEnabled가 참이면 빈 글).
    virtual Text CompileOffReason() const noexcept = 0;

    // 저장 컴파일의 상태다. 바뀌어도 알림은 없다. 기다리는 쪽이 셸 프레임마다 본다.
    virtual SparksCompileState CompileState() const noexcept = 0;

    // 패키지 폴더(`SparksPackage.json5`가 있는 폴더)를 찾는다. 컴파일이 꺼져 있어도 답한다. 값
    // false는 빌드 도구가 거부할 프로젝트이고 까닭이 problem에 있다(영어 한 문장). 패키지가 하나도
    // 없는 것은 실패가 아니다. 오류: 프로젝트가 없음 NotReady, 폴더 읽기 실패, 할당 실패. true가
    // 아니면 out은 비어 있다.
    virtual Result<bool> FindPackageFolders(platform::FileSystem& files, Array<String>& out,
                                            String& problem) const noexcept = 0;

    // 저장 컴파일이 읽는 schema와 리터럴 사전 폴더를 찾는다. 값 false는 필요한 폴더가 없음이고
    // 까닭이 problem에 있다. 오류: 컴파일이 꺼져 있음 NotReady, 그 밖은 FindPackageFolders와 같다.
    virtual Result<bool> FindSchemaFolders(platform::FileSystem& files, Array<String>& out,
                                           String& problem) const noexcept = 0;

    // 편집 World의 프로그램에 일이 생긴 뒤 불리는 알림이다. 셸 프레임 갱신 안이고, 받은 자리에서
    // Transaction을 열어도 된다. 더한 쪽이 셸이 끝나기 전에 뗀다(ShellFrameExtension::detach).
    virtual MulticastDelegate<void(SparksProgramChange)>& OnProgramChanged() noexcept = 0;
};

} // namespace rocks::editor
