#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Navigation/NavAgentConfig.h>
#include <Navigation/NavAgentSelection.h>
#include <Navigation/NavAreaDefinition.h>
#include <Navigation/NavCrowdSettings.h>
#include <Navigation/NavRuntimeGeneration.h>
#include <World/Navigation/NavAgentProperties.h>

namespace rocks {

// worker tile job 동시 상한 기본값이다(UE MaxSimultaneousTileGenerationJobsCount 기본 1024).
inline constexpr int32 NavDefaultMaxSimultaneousTileJobs = 1024;
// invoker 갱신 간격 기본값(초)이다(UE ActiveTilesUpdateInterval 기본 1).
inline constexpr double NavDefaultActiveTilesUpdateInterval = 1.0;
// 한 Tick에 붙이고 떼는 스트리밍 셀 tile 수의 기본값이다(8.2절 ND71 — tile 하나 약 2 µs).
inline constexpr int32 NavDefaultMaxStreamedTilesPerTick = 512;
// 편집기가 한 프레임에 tile 형상을 모으는 시간의 기본값(ms)이다.
inline constexpr double NavDefaultEditorTileCollectMilliseconds = 4.0;
// 설정 agent 수 상한이다(invoker supportedAgents 마스크 bit 수 — UE FNavAgentSelector는 31).
inline constexpr usize NavMaxSupportedAgents = 32;
// 모든 지원 agent를 켠 마스크다(bit i가 설정 agent i).
inline constexpr uint32 AllNavAgents = NumericLimits<uint32>::Max();
// 기본 agent를 정하지 않았다.
inline constexpr usize NoDefaultNavAgent = NumericLimits<usize>::Max();

// 내비게이션 설정이다(설정 branch Engine, 섹션 Navigation — UE UNavigationSystemV1 config,
// Docs/Design/Navigation 4.6절 NV2e). supportedAgents가 비면 기본 agent 하나(이름 없음, 기본
// NavAgentSettings·NavMeshGenerationSettings)로 짓는다(UE와 같다).
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Navigation"), DisplayName = "Navigation")
struct NavigationSettings {
    ROCKS_GENERATED_BODY()

    explicit NavigationSettings(Allocator& allocator) noexcept
        : supportedAgents(allocator), areas(allocator), crowd(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Agents", ElementTitle = "name")
    Array<NavAgentConfig> supportedAgents;
    // 참이면 agent를 고를 때 높이를 보지 않는다(UE bSkipAgentHeightCheckWhenPickingNavData).
    ROCKS_PROPERTY(Edit, Category = "Agents")
    bool skipAgentHeightCheckWhenPickingNavData = false;
    // 프로젝트 area다(UE UNavArea 하위 클래스 — 3.6절). 번호는 차례로 2부터다. 기본 area 넷
    // (Null·Obstacle·LowHeight·Default)은 늘 있다.
    ROCKS_PROPERTY(Edit, Category = "Areas", ElementTitle = "name")
    Array<NavAreaDefinition> areas;
    // 실행 중 갱신 방식이다(UE ARecastNavMesh::RuntimeGeneration — 기본 Static. Editor World는 늘
    // Dynamic).
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "How the navmesh follows world changes while the game runs.")
    NavRuntimeGeneration runtimeGeneration = NavRuntimeGeneration::Static;
    // 가장 긴 변이 이 크기(cm)를 넘는 dirty 영역을 Game·Tryout World에서 Warning으로 알린다(UE
    // DirtyAreaWarningSizeThreshold — 0이면 끔, 음수·비유한은 Validate가 거부한다).
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Warns about runtime dirty areas larger than this size in cm (0 turns "
                          "the warning off).")
    double dirtyAreaWarningSizeThreshold = 0.0;

    // 실행 중 tile 다시 짓기가 worker에 동시에 내는 job 수의 상한이다(4.10절 NV4b — UE
    // MaxSimultaneousTileGenerationJobsCount). 실제 상한은 min(worker 수, 이 값)이고 모든 agent의
    // 합이다. 1 미만이면 Validate가 층을 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Maximum number of navmesh tile jobs running on workers at once (the "
                          "worker count also limits it).")
    int32 maxSimultaneousTileJobs = NavDefaultMaxSimultaneousTileJobs;

    // 스트리밍 셀의 저장 tile을 한 Tick에 붙이고 떼는 수의 상한이다(8.6.1절 NV9e — 모든 agent와
    // 셀의 합). 0이면 셀을 편입하고 내릴 때 한 번에 붙이고 뗀다. 음수는 Validate가 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Maximum number of saved navmesh tiles of streaming cells attached or "
                          "removed per tick (0 attaches and removes a whole cell at once).")
    int32 maxStreamedTilesPerTick = NavDefaultMaxStreamedTilesPerTick;

    // 편집기가 편집을 따라 navmesh를 다시 지을 때 한 프레임에 게임 스레드에서 tile 형상을 모으는
    // 시간의 상한(ms)이다(15.5절). 넘으면 나머지 tile은 다음 프레임에 낸다. 적어도 하나는 내므로
    // 0이면 프레임마다 tile 하나다. 언제 짓는지만 바꾸고 결과는 바꾸지 않는다. 게임에는 영향이
    // 없다. 음수·비유한은 Validate가 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Milliseconds per editor frame spent collecting geometry for navmesh "
                          "tiles while the editor follows edits (0 sends one tile per frame).")
    double editorTileCollectMilliseconds = NavDefaultEditorTileCollectMilliseconds;

    // 참이면 Game·Tryout World의 실행 중 갱신(Static 아님)이 invoker 주변 tile만 짓는다(4.10절
    // NV4c — UE bGenerateNavigationOnlyAroundNavigationInvokers). Static이면 Warning 뒤 전체를
    // 짓고 Editor World는 늘 전체를 짓는다.
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Builds navmesh tiles only around navigation invokers while the game "
                          "runs (needs a runtime generation mode other than Static).")
    bool generateOnlyAroundInvokers = false;

    // invoker 위치·활성 tile을 다시 세는 간격(초, World 시간)이다(UE ActiveTilesUpdateInterval).
    // 0이면 Tick마다 센다. 음수·비유한은 Validate가 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Seconds between navigation invoker updates (0 updates every tick).")
    double activeTilesUpdateInterval = NavDefaultActiveTilesUpdateInterval;

    // 켜면 네트워크 클라이언트의 World도 navmesh를 갖는다(12.6절 — UE bAllowClientSideNavigation).
    // 클라이언트에서 경로를 찾는 게임(누른 곳으로 이동)이 켠다. 맵은
    // WorldNavigationSettings::createOnClient로 끌 수만 있다.
    ROCKS_PROPERTY(Edit, Category = "Generation",
                   Help = "Lets network clients build or load the navmesh. Needed when clients "
                          "find paths themselves.")
    bool allowClientSideNavigation = false;

    // crowd 설정이다(Docs/Design/Navigation 7.4절 — UE UCrowdManager config).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    NavCrowdSettings crowd;

    // 설정 문맥이 층을 게시할 때 부른다(Validate 훅 — 어긴 층은 얹을 때 거부한다).
    // 오류(InvalidArgument — Warning을 남긴다): agent가 NavMaxSupportedAgents보다 많음,
    // maxStreamedTilesPerTick 음수, editorTileCollectMilliseconds·activeTilesUpdateInterval
    // 음수·비유한, agent가 둘 이상인데 이름이 빔, 이름 겹침, agent·생성 설정 칸 검사
    // 실패(NavAgentSettings·NavMeshGenerationSettings::Validate), area 검사
    // 실패(NavAreaTable::ValidateProject — 60개 이하, 이름 있음·겹치지 않음, 비용 0 이상 유한. 기본
    // 이름과 겹침은 pool이 있어야 해 subsystem이 표를 만들 때 거부한다), crowd 검사
    // 실패(NavCrowdSettings::Validate).
    ROCKS_NAVIGATION_API static Result<void> Validate(const NavigationSettings& settings) noexcept;
};

// agent 설정 가운데 properties에 맞는 것을 고른다(UE GetNavDataForProps —
// NavigationSystem.cpp:2341–2420). 설정된 agent가 모두 후보다(UE는 navmesh 생성이 실패해도 등록된
// navigation data를 고른다 — 고른 navmesh가 비면 질의가 빈 navmesh 결과다). 로그는 남기지 않고
// 표지로 알린다(NavAgentSelection).
//
// enabledAgents는 이 맵이 켠 agent 마스크이고(12.3절) 꺼진 agent는 후보가 아니다. defaultAgent는
// 크기도 이름도 모르는 질의가 받을 agent 번호다.
// - 켜진 agent가 없으면 none이고 번호는 0이다. 하나면 그것이다(UE MainNavData).
// - preferredAgent 이름이 맞으면 그것. 모르는 이름이면 unknownName 뒤 크기로 고른다.
// - 크기를 모르고 이름도 비었는데 defaultAgent가 켜져 있으면 그것이다(표지 없음).
// - 반경·높이를 모르면(−1) unknownSize이고 같은 식으로 고른다(초과분이 크게 나와 가장 작은 agent).
// - 크기 맞춤은 UE 비교식 그대로다(반경·높이 초과분이 0 → 양수 가장 작음 → 음수 가장 큼, 반경
//   먼저, 같으면 뒤의 agent). skipHeightCheck면 높이 초과분은 0이다.
ROCKS_NAVIGATION_API NavAgentSelection SelectNavAgent(
    Span<const NavAgentConfig> agents, const NavAgentProperties& properties, bool skipHeightCheck,
    uint32 enabledAgents = AllNavAgents, usize defaultAgent = NoDefaultNavAgent) noexcept;

} // namespace rocks
