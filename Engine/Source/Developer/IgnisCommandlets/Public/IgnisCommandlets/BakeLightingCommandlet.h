#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Progress/CommandProgress.h>

namespace rocks::commandlet_host {

struct AssetCommandContext;

inline constexpr StringView BakeLightingName = "bake-lighting";

// bake-lighting의 종료 코드다(Docs/Design/Ignis 12.2절). 취소는 CommandletCancelledExitCode다.
// 인자가 잘못됐거나, 레벨을 열지 못했거나, 진단의 Error 때문에 굽지 못했다.
inline constexpr int32 BakeLightingCheckFailed = 1;
inline constexpr int32 BakeLightingComputeFailed = 2;
inline constexpr int32 BakeLightingPublishFailed = 3;

// bake-lighting의 문맥이다. 호스트가 채우고 명령보다 오래 산다.
struct BakeLightingCommandContext {
    // 필수다. 에셋 명령과 같은 문맥이다.
    const AssetCommandContext* assets = nullptr;
    // 진행 출력과 종료 요청(Ctrl-C) 확인이다(CommandProgressDesc::terminationRequested).
    CommandProgressDesc progress{};
    // 아래는 시험이 바꾼다. 비면 이 실행 파일 옆의 IgnisWorker를 쓴다.
    StringView workerPath{};
    Span<const StringView> extraWorkerArguments{};
};

// bake-lighting --level=<레벨>[,<레벨>...] [옵션]
//
// 에디터 없이 레벨의 조명을 구워 LevelLightingData와 라이트맵 텍스처로 저장한다. 레벨은 에디터에서
// 연 것과 같은 편집 World에 연다. 첫 레벨이 주 Level이다. 옵션은 --help가 보여 준다.
//
// 끝나면 진단을 한 줄에 하나씩, Level마다의 통계와 걸린 시간을 쓴다. --progress=jsonl이면 표준
// 출력은 진행 줄만 나가고 나머지는 표준 오류로 간다. 종료 코드는 위 상수다.
//
// 모르는 타입의 객체가 있거나 손상되어 읽기 전용으로 열리는 레벨은 굽지 않는다. 빠진 물체 때문에
// 틀린 조명이 저장되기 때문이다.
//
// 오류: 메모리 부족, 출력 실패.
ROCKS_IGNISCOMMANDLETS_API Result<int32> RunBakeLightingCommand(void* context,
                                                                Span<const StringView> args,
                                                                CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
