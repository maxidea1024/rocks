#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

struct ShellCommandletContext;

// 기능 모듈이 더하는 명령이다(Docs/Design/RocksStrata 55장 — UE UCommandlet). 사용자는
// `RocksStrata <프로젝트> --run=<이름> <인자>`로 부른다.
//
// run의 결과는 종료 코드다: 0 성공, 1 실패, 2 사용법 오류, 130 사용자가 멈춤
// (CommandletCancelledExitCode). 까닭은 run이 표준 오류에 쓴다. Result
// 실패는 출력 실패와 할당 실패다(호스트가 Error를 남기고 1로 끝낸다). 인자의 문자열은 부르는
// 동안만 산다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterCommandlet(
//       {.name = "terrain-import",
//        .run = CommandletExtension::Run::CreateRaw(this, &MyModule::RunImport),
//        .lease = context.Lease()});
struct CommandletExtension {
    using Run = Delegate<Result<int32>(ShellCommandletContext&, Span<const StringView>)>;

    // 소문자, 숫자, '-'다. 등록을 놓을 때까지 산다(모듈 상수).
    StringView name{};
    Run run{};
    // 머티리얼을 그려야 하는 명령이다(55.3.1절). 호스트가 그래픽 backend를 싣고 셸이 장치와 장면
    // 연결을 연 뒤에 run을 부른다. 열지 못하면 부르지 않는다. 장치와 셰이더를 기다리므로 필요한
    // 명령만 켠다.
    bool needsScene = false;
    // ShellCommandletContext::IsStopRequested를 묻는 명령이다(55.3절). 이런 명령을 돌리는 동안에만
    // 첫 Ctrl-C가 요청이 되고 두 번째가 프로세스를 끝낸다. 거짓이면 첫 Ctrl-C가 바로 끝낸다. 묻지
    // 않으면서 켜면 첫 Ctrl-C에 아무 반응이 없다.
    // 셸이 프로젝트를 여는 동안 온 요청은 run이 처음 물을 때 알려지므로, run은 시작하자마자 한 번
    // 묻는다.
    bool stopsOnRequest = false;
    // 등록이 남은 동안 run의 코드를 보존한다.
    ModuleLease lease{};
};

} // namespace rocks::editor
