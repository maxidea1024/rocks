#pragma once

#include <Base/Types.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Progress/CommandProgress.h>

// shader-compile 명령이다(Docs/Design/ShaderSystem 11.1절 SC13, UE ShaderCompileWorker를 부르는
// `-run=ShaderCompile` 계열 대응). 셰이더 관리자(ShaderCompileManager)로 job을 컴파일하고 결과를
// 알린다. 명령 함수가 ShaderCompiler 모듈에 있어 EngineTests가 프로세스 안에서 부른다.
//
//   shader-compile [--project=<dir>] --format=<id> [--format=<id>]...
//                  [--define=<NAME>=<VALUE>]... [--option=<name>=<value>]... [--out=<dir>]
//                  [--workers=<n>] [--no-cache] [--keep-input]
//                  [--source-layout=compact|lines]
//                  [--progress=console|jsonl] [--no-progress] [--parent-control]
//                  <virtual path>:<entry>:<vertex|pixel|compute>...
//
//   - 원문: `/Engine` = `<engine>/Shaders`, --project가 있으면 `/Project` = `<project>/Shaders`
//     (있을 때)다. job의 경로가 `/Plugin/<이름>/…`이면 그 엔진 플러그인과 그것이 기대는 플러그인의
//     셰이더 폴더도 연결한다(16.9절 — 모듈이 이 실행 파일에 없어도 된다. 없는 플러그인이면
//     실패다). 너겟 root와 워커 작업 디렉터리 뿌리(`<root>/Intermediate/ShaderWorkers`)는
//     project, 없으면 엔진 폴더다.
//   - 형식: --format으로 준 형식들(`<engine>/Config/ShaderFormats`)이다. 하나 이상 있어야 한다
//     (엔진 컴파일 프로필은 없앴다. 호스트 플랫폼 TargetProfile 기본값은 그 칸이 생긴 뒤 붙인다 —
//     ShaderSystem 12.3.1절 SSD24).
//   - 출력: job마다 표준 출력에 `shader-compile: <format> <path>:<entry>:<stage> <key> <hit|miss>
//     <status>[ <file>]` 한 줄, 진단은 표준 오류다. --out이 있으면 성공한 코드를
//     `<out>/<format>/<name>.<entry>.<stage>.<ext>`(name은 가상 경로의 `/`를 `+`로 바꾼 것, ext는
//     backend별 dxil·dxbc·spv·metallib·essl)에 쓴다. --option=debugSymbols=true면 값 3(ShaderSystem
//     16.3절 SSD73)을 같은 폴더에 심볼 이름(D3D PDB), 이름이 없으면 <name>.<entry>.<stage>.spv로
//     쓴다. 끝에 관리자 계수 요약 한 줄이다(진행 줄은 찍지 않는다 — 진행 표시는 Progress 모듈 몫,
//     진행 보고 12절).
//   - 글의 꼴: 기본(compact)은 주석·빈 줄·#line을 뺀 글을 컴파일한다(16.10절 SSD124). lines는 원래
//     줄과 경로가 남은 글이라 --keep-input이 남긴 워커 입력을 사람이 읽기 좋다. 두 꼴은 키가
//     다르고 컴파일 결과와 진단의 위치는 같다.
//   - 진행(진행 보고 9.5절 CommandProgress, PG5): 최상위 작업 "Compiling shaders"(Background,
//   사용자
//     취소 가능)의 작업 수준 계수다. --progress=jsonl이면 표준 출력은 JSONL v1이고 job 결과
//     줄·요약은 표준 오류로 간다. --parent-control이면 표준 입력의 cancel 줄·EOF가 작업을 취소한다.
//   - 종료 코드: 모든 job 성공 0, job 실패·실행 실패 1, 사용법 오류 2, 취소 130
//     (ProgressCancelledExitCode).
namespace rocks::shader {

// 명령 문맥이다(commandlet_host가 건다).
struct ShaderCompileCommandContext {
    // 여러 스레드의 동시 할당을 받는 할당자다.
    Allocator* allocator = nullptr;
    // 엔진 폴더다. 비면 FindEngineDirectory다.
    StringView engineDirectory{};
    // 워커 실행 파일이다. 비면 이 실행 파일 옆의 ShaderCompileWorker다.
    StringView workerExecutable{};
    // 진행 출력·제어 입력 바꾸기다(시험). jsonlWrite가 비면 JSONL은 명령 출력의 표준 출력으로 간다.
    CommandProgressDesc progress{};
};

ROCKS_SHADERCOMPILER_API Result<int32> RunShaderCompileCommand(void* context,
                                                               Span<const StringView> args,
                                                               CommandletOutput& output) noexcept;

} // namespace rocks::shader
