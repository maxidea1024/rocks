#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::launch::detail {

// 프로젝트 인자 없는 시작이 자동 로드를 어떻게 정했는지다(Docs/Design/RocksStrata 43장 STD263).
enum class AutoLoadChoice : uint8 {
    // 건너뛰기 인자가 있다(파일을 보지 않는다).
    Skipped,
    // 파일이 없거나 비었다(Home Panel 또는 아직 연 프로젝트 없음). 로그가 없다.
    NoProject,
    // 자동 로드 파일이나 진행 표지를 읽지 못했다(Warning).
    UnreadableFile,
    // 지난 자동 로드가 첫 화면까지 가지 못했다(진행 표지가 있다 — Warning).
    PreviousFailure,
    // 기술자가 없거나 읽지 못한다(Warning).
    UnreadableProject,
    // project로 부트한다(진행 표지를 썼다).
    Load,
};

// 자동 로드할 프로젝트를 정한다(UE LaunchEngineLoop의 AutoLoadProject 갈래). file은
// ApplicationDescription::autoLoadProjectFile의 전체 경로, skipArguments는
// autoLoadSkipArguments다. Load면 project가 기술자 경로이고 `<file>.InProgress`를 썼다(표지를 쓰지
// 못하면 Warning만 남기고 부트한다). 그 밖이면 project는 비고 앱은 프로젝트 없이 시작한다. 진행
// 표지를 지우는 것은 첫 화면을 그린 앱 몫이다. 부트 스레드에서만 부른다.
ROCKS_LAUNCH_API AutoLoadChoice ChooseAutoLoadProject(StringView file,
                                                      Span<const StringView> arguments,
                                                      Span<const StringView> skipArguments,
                                                      String& project) noexcept;

} // namespace rocks::launch::detail
