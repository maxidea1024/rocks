#pragma once

#include "GameFeatureHoldList.h"
#include "GameFeatureLoad.h"
#include "GameFeatureStep.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <GameFeatures/GameFeatureState.h>
#include <GameFeatures/GameFeatureSubsystem.h>

namespace rocks::detail {

// 기능 하나의 상태와 그 상태가 쥔 것이다(Docs/Design/ModularGameplay 6.4절).
struct GameFeatureRecord {
    explicit GameFeatureRecord(Allocator& allocator) noexcept
        : name(allocator), dataPath(allocator), directory(allocator), dependencies(allocator),
          extraTickets(allocator), assets(allocator), extras(allocator), runs(allocator),
          instances(allocator), lastError(allocator) {
    }

    String name;
    // 기능 데이터의 경로다(`/<기능>/<기능>`).
    String dataPath;
    // 플러그인 폴더다(Config 폴더를 찾는다).
    String directory;
    // 직접 기대는 기능의 번호다(모두 자기 번호보다 작다).
    Array<uint32> dependencies;

    GameFeatureState state = GameFeatureState::Installed;
    // 요청이나 시작 상태가 정한 상태다.
    GameFeatureState wanted = GameFeatureState::Installed;
    // 기대는 쪽까지 본 목표다(UpdateGoals).
    GameFeatureState goal = GameFeatureState::Installed;
    // 기대는 쪽이 모두 제 자리로 간 뒤의 목표다. goal과 달리 기대는 쪽의 지금 상태는 보지 않는다.
    GameFeatureState settled = GameFeatureState::Installed;
    // 기술자·CVar·정책이 정한 시작 상태다.
    GameFeatureState initial = GameFeatureState::Installed;
    // SetTargetState를 받았거나 기대는 기능이 낮췄다. 그러면 시작 상태를 쓰지 않는다.
    bool requested = false;
    // 이번 프레임에 간 걸음 수다.
    uint32 steps = 0;
    // 전이 폐포를 셀 때 쓰는 임시 표지다(MarkDependencies·MarkDependents).
    bool marked = false;

    GameFeatureStep step = GameFeatureStep::None;
    SharedPtr<GameFeatureLoad> load;
    LoadTicket dataTicket;
    PrimaryAssetTicket assetsTicket;
    Array<LoadTicket> extraTickets;

    // 설정 파일을 넣어 두었다(Registered부터).
    bool configured = false;
    // Registered부터 쥔다.
    AssetLease data;
    // Loaded부터 쥔다.
    PrimaryAssetLease assets;
    Array<AssetLease> extras;
    // action마다 하나다(Registered부터).
    Array<UniquePtr<GameFeatureActionRun>> runs;
    // 이 기능의 action이 들어간 게임이다(Active에서만 있다). 넣은 순서다.
    Array<GameFeatureInstance*> instances;

    // 켤 때 만들어 다 끌 때까지 쓴다. 끄는 길은 할당에 실패하지 않아야 하기 때문이다.
    SharedPtr<GameFeatureHoldList> holds;
    double holdSeconds = 0.0;
    bool holdWarned = false;

    String lastError;
    GameFeatureCallback done;
    // 아직 보내지 않은 실패 알림이다(None이면 없다).
    ErrorCode failure = ErrorCode::None;
    GameFeatureState failedState = GameFeatureState::Installed;
};

} // namespace rocks::detail
