#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::launch {
class ApplicationContext;
}

// Strata 명령 모드다(Docs/Design/RocksStrata 40.14절 TS1 — UE `UnrealEditor-Cmd -run=GatherText`
// 대응). `RocksStrata [프로젝트] --run=<명령> [명령 인자]`는 창과 그래픽 장치 없이 명령을 부르고 그
// 종료 코드로 끝난다. 명령은 두 갈래다.
//
// - 호스트에 든 명령 `text-sync`(Localization LZ5a2d2b — 메타데이터 문구까지 번역 파일을 맞춘다):
//   리플렉션 모듈을 시작하고 타입 등록기를 붙인 뒤 부른다. 셸은 싣지 않는다.
// - 기능 모듈이 셸 확장으로 등록한 명령(Docs/Design/RocksStrata 55장 — 예: `terrain-import`): 셸과
//   기능 모듈을 싣고 EditorShell::RunCommandlet으로 부른다.
//
// 사용 예(Main.cpp Run 맨 앞):
//   if (rocks::editor::IsStrataCommandRun(context.Arguments())) {
//       return rocks::editor::RunStrataCommand(context);
//   }
namespace rocks::editor {

// 명령 모드를 고르는 인자 접두다.
inline constexpr StringView StrataRunArgument = "--run=";

// arguments에 `--run=`으로 시작하는 인자가 하나라도 있는지다(값 검사는 RunStrataCommand가 한다).
bool IsStrataCommandRun(Span<const StringView> arguments) noexcept;

// 명령 모드 본체다. 반환은 프로세스 종료 코드다: 명령이 돌려준 값(0 성공, 1 실패, 2 사용법), 호스트
// 오류는 1(프로젝트 게임 모듈을 붙이지 못함, 설정이나 모듈 시작 실패, 명령 Result 실패), 명령줄
// 오류는 2(`--run=` 둘 이상·빈 값·모르는 명령·`--project=` 직접 지정). 원인은 Error 로그로 남긴다.
// 로더 스레드(Launch 본문 스레드)에서 부른다.
int RunStrataCommand(launch::ApplicationContext& context) noexcept;

} // namespace rocks::editor
