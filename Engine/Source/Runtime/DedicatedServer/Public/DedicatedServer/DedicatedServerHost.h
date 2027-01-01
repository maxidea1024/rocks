#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.h>
#include <Launch/Application.h>

// 전용 서버 실행 파일의 부트다(Docs/Design/BuildTargets 3.7절 BS7c). 창·그래픽 장치·오디오 출력·
// 입력이 없다. 게임의 서버 실행 모듈은 자기 게임을 설명하고 RunDedicatedServer를 부른다.
//
// 프로젝트의 Engine.json5에 섹션이 있는 모듈은 서버 실행 모듈도 링크해야 한다. 등록되지 않은
// 섹션은 설정 오류라 서버가 시작하지 않는다.
//
// 사용 예(서버 실행 모듈의 Main.cpp):
//   #include <DedicatedServer/DedicatedServerHost.h>
//   #include <Launch/EntryPoint.h>
//
//   namespace {
//   int Run(rocks::launch::ApplicationContext& context) noexcept {
//       rocks::DedicatedServerDesc server;
//       server.name = "MyGameServer";
//       server.configureGame = &ConfigureMyGame;   // 맵을 채우는 함수와 Subsystem
//       return rocks::RunDedicatedServer(context, server);
//   }
//
//   const rocks::launch::ApplicationDescription& Describe() noexcept {
//       static constexpr rocks::launch::ApplicationDescription description{
//           .name = "MyGameServer",
//           .kind = rocks::launch::ApplicationKind::EngineHost,
//           .settings = rocks::DedicatedServerApplicationSettings,
//           .run = &Run};
//       return description;
//   }
//   } // namespace
//
//   ROCKS_IMPLEMENT_APPLICATION(Describe)
namespace rocks {

// 서버 실행 파일의 실행 설정이다. Ctrl-C·SIGTERM을 정상 종료로 받고, 사람이 없는 기계에서 멈추지
// 않게 OS 오류 대화상자를 끈다.
inline constexpr launch::ApplicationSettings DedicatedServerApplicationSettings{
    .suppressSystemErrorDialogs = true, .handleTerminationRequests = true};

// 명령줄에서 읽은 값이다.
struct DedicatedServerArguments {
    // 0이 아니면 이만큼 frame을 돌고 정상 종료한다(`--frames N`).
    uint64 frames = 0;
    // Project 층에 더할 설정 파일이다(`--config <파일>`). 명령줄 인자를 빌린다.
    const char* configPath = nullptr;
    // net.metrics.file이다(`--net-metrics-file <파일>`). `--set=`으로 준 값보다 이긴다. 비면 주지
    // 않은 것이다.
    StringView metricsPath;
    // net.levels.file이다(`--net-levels-file <파일>`). metricsPath와 같은 규칙이다.
    StringView levelsPath;
    // net.bots.count다(`--net-bots <수>`). metricsPath와 같은 규칙이다. 배포 빌드는 모르는 인자다.
    StringView bots;
    // 표준 입력이 끝나면 정상 종료한다(`--exit-on-input-end`). 입력이 pipe가 아니면 시작하지
    // 않는다. 서버를 띄운 프로그램이 입력을 닫아 끝낸다(platform::Process::CloseInput).
    bool exitsOnInputEnd = false;
};

// 인자를 읽는다. `--set=`·`--device-profile=`·`--trace=`는 설정·trace 부트가 읽으므로 지나간다.
// 오류: 모르는 인자, 값이 없거나 틀린 인자면 InvalidArgument이고 rejected가 그 인자다.
ROCKS_DEDICATEDSERVER_API Result<DedicatedServerArguments>
ParseDedicatedServerArguments(Span<const StringView> arguments, StringView& rejected) noexcept;

// 서버가 돌릴 게임의 설명이다. 포인터와 Span이 가리키는 것은 RunDedicatedServer가 돌아올 때까지
// 살아 있어야 한다.
struct DedicatedServerDesc {
    // 로그 파일 이름과 시작·종료 로그에 쓰는 실행 파일 이름이다(필수).
    const char* name = nullptr;
    // 엔진 Subsystem 목록이다. 예를 들어 쿠킹한 레벨을 읽는 게임은 EngineAssetsSubsystemType()을,
    // 게임 기능(Docs/Design/ModularGameplay 5장)을 쓰는 게임은 그 뒤에
    // GameFeatureSubsystem::Type()을 넣는다.
    Span<const EngineSubsystemType> engineSubsystems;
    // EngineConfig의 같은 이름 칸이다.
    Result<void> (*registerModuleTypes)(ModuleRegistration&) noexcept = nullptr;
    Result<void> (*registerTypes)(TypeRegistry&) noexcept = nullptr;
    // 게임 시작 설명을 고친다(선택). game은 프로젝트 설정으로 채워져 있다: 서버 기본 맵 이름, 서버
    // Director, 모듈 Subsystem. 여기서 맵을 채우는 prepare·populate와 추가 Subsystem을 넣는다. 고정
    // 스텝은 부른 뒤에 tick 간격으로 정해진다(ServerLoop::Configure). 실패하면 서버가 시작하지
    // 않는다.
    Result<void> (*configureGame)(GameInstanceConfig& game, void* context) noexcept = nullptr;
    void* configureContext = nullptr;
};

// 설정 → 로그 → trace → 모듈 → 엔진 순서로 시작해 종료 요청(Ctrl-C, SIGTERM, Engine::RequestExit,
// `--exit-on-input-end`의 입력의 끝)이나 `--frames`까지 tick을 돌리고 역순으로 정리한다. 실패는
// 여기서 기록한다. 반환: 프로세스 종료 코드(0 정상, 1 시작·실행·종료 실패나 서버 소켓의 죽음, 2
// 인자·설정 오류).
ROCKS_DEDICATEDSERVER_API int RunDedicatedServer(launch::ApplicationContext& context,
                                                 const DedicatedServerDesc& desc) noexcept;

} // namespace rocks
