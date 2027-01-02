#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <World/Level.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/LevelSaveChecks.h>
#include <World/WorldCreationPermit.h>

#include "LevelBlockingSection.h"

// 해석한 레벨 본문의 World 편입이다(Docs/Design/LevelPackage 3.3절 5단계).
namespace rocks {

namespace {

constexpr LogCategory LogLevelAdopt{"LevelAssets"};

// Commit 전 클러스터 가입(06-World 6.9절)과 저장 상태 적용(Docs/Design/SaveGame.ko.md 7.1절
// SV-D27)의 상태다.
struct ClusterJoin {
    Allocator& allocator;
    World& world;
    Guid levelInstanceGuid;
    bool clustered = false;
};

// nodes의 건너뛴 노드(null) 자리를 빼고 World::JoinLevelCluster에 넘긴 뒤(Outer가 앞인 순서는
// 그대로다) 저장된 값을 쓴다.
Result<void> PrepareNodes(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                          void* user) noexcept {
    auto& join = *static_cast<ClusterJoin*>(user);
    Array<ObjectHandle> present(join.allocator);
    if (auto reserved = present.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle& node : nodes) {
        if (!node.IsNull()) {
            (void)present.TryPushBack(node);
        }
    }

    auto joined = join.world.JoinLevelCluster(transaction, present.View());
    if (!joined) {
        return Result<void>::Failure(joined.Error());
    }

    join.clustered = joined.Value();
    return join.world.ApplySavedActorValues(transaction, join.levelInstanceGuid, present.View());
}

} // namespace

Result<PreparedLevel> PrepareLevelBody(Allocator& allocator, World& world, WorldBodyStage& stage,
                                       LevelAdoptOptions&& options, LevelBodyAdoptChecks checks,
                                       LevelBodyLoaded loaded) noexcept {
    using Out = Result<PreparedLevel>;
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Out::Failure(permit.Error());
    }

    // 불러온 저장에서 이 주 레벨의 상태를 고른다(Docs/Design/SaveGame.ko.md 7.1절 SV-D32).
    if (options.main) {
        if (auto selected = world.PrepareSavedState(options.levelAsset); !selected) {
            return Out::Failure(selected.Error());
        }
    }

    RootRef<Object> root;
    bool clustered = false;
    {
        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return Out::Failure(context.Error());
        }

        ClusterJoin join{allocator, world, options.levelInstanceGuid};
        WorldBodyPrepare prepare;
        prepare.prepare = &PrepareNodes;
        prepare.user = &join;
        auto committed = CommitLevelBody(stage, *context.Value(), prepare);
        if (!committed) {
            return Out::Failure(committed.Error());
        }

        root = Move(committed.Value());
        clustered = join.clustered;
    }

    if (checks.cookedLoad) {
        const LevelCheckPoint point =
            checks.cell ? LevelCheckPoint::CookedCell : LevelCheckPoint::CookedLoad;
        Array<LevelDiagnostic> found(allocator);
        auto checked = ValidateLevelForSave(world.Objects(), world.Objects().Types(),
                                            world.Access(), root.Handle(), point, found);
        if (!checked) {
            if (checked.Error() != ErrorCode::InvalidArgument) {
                return Out::Failure(checked.Error());
            }

            // 쿠킹 본문의 위반은 손상이다(쿠커가 막았어야 한다 — 6.4절). 만든 객체는 root를 놓으면
            // GC가 회수한다.
            LogLevelDiagnostics(checks.level, point, found.View());
            return Out::Failure(ErrorCode::CorruptData);
        }
    }

    // 편집 열기의 WorldSettings 수리다(Docs/Design/WorldSettings 2.5·4.3절 — 편입 전, 생성 허가로).
    LevelWorldSettingsRepair repair;
    if (checks.repairWorldSettings) {
        auto repaired = world.RepairLevelWorldSettings(root.Handle(), permit.Value());
        if (!repaired) {
            Log::Error(LogLevelAdopt, "Level {Level} WorldSettings could not be repaired: {Error}",
                       checks.level.value, ErrorCodeName(repaired.Error()));
            return Out::Failure(repaired.Error());
        }

        repair = repaired.Value();
    }

    // 허가는 생성 문맥을 놓은 뒤 놓는다(편입은 World API라 허가가 필요 없다).
    permit.Value().Release();
    // 편입(등록) 전 콜백이다(40.8절 5 — 리플렉션 밖 데이터를 등록 전에 읽는다). 실패하면 편입하지
    // 않는다(07-ComponentData.ko.md 7.6절 — root를 놓으면 GC가 회수한다).
    if (loaded.function != nullptr) {
        if (auto applied = loaded.function(loaded.user, root.Handle()); !applied) {
            return Out::Failure(applied.Error());
        }
    }

    PreparedLevel prepared;
    prepared.world_ = &world;
    prepared.root_ = Move(root);
    prepared.options_ = Move(options);
    prepared.options_.skippedObjects = stage.SkippedNodes();
    prepared.options_.clustered = clustered;
    prepared.checks_ = checks;
    prepared.repair_ = repair;
    return Out::Success(Move(prepared));
}

PreparedLevel& PreparedLevel::operator=(PreparedLevel&& other) noexcept {
    if (this == &other) {
        return *this;
    }

    ReleaseReservation();
    world_ = other.world_;
    root_ = Move(other.root_);
    options_ = Move(other.options_);
    checks_ = other.checks_;
    repair_ = other.repair_;
    other.world_ = nullptr;
    return *this;
}

PreparedLevel::~PreparedLevel() {
    ReleaseReservation();
}

void PreparedLevel::ReleaseReservation() noexcept {
    if (world_ != nullptr && !root_.Handle().IsNull() &&
        world_->ReservedMainLevel() == root_.Handle()) {
        world_->ReleaseMainLevelReservation();
    }
}

Result<LevelAdoption> AdoptPreparedLevel(World& world, PreparedLevel&& prepared) noexcept {
    if (!prepared.IsValid() || prepared.world_ != &world) {
        return Result<LevelAdoption>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsInBlockingSection(world)) {
        return Result<LevelAdoption>::Failure(ErrorCode::WrongContext);
    }

    const LevelBodyAdoptChecks checks = prepared.checks_;
    // 레벨 스크립트는 배치 펼치기·참조 되살리기 뒤에 깨운다(Docs/Design/LevelScript 11.5절 —
    // LD8, 그 Awake·Enable이 펼친 Actor와 되살린 참조를 본다).
    prepared.options_.deferLevelScript = true;
    auto adopted = world.AdoptLevel(Move(prepared.root_), Move(prepared.options_));
    prepared.world_ = nullptr;
    if (!adopted) {
        return adopted;
    }

    // 편입 뒤 배치 기록을 펼친다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절). 배치 실패는 편입
    // 실패가 아니다(Actor failedActors와 같다). 오류여도 Level은 이미 World에 있으므로(호출자가
    // 실패로 알면 handle을 잃는다) 원인 로그 뒤 배치 전부를 실패로 센다.
    LevelAdoption result = adopted.Value();
    auto spawned = world.SpawnLevelPlacements(result.level);
    if (spawned) {
        result.failedPlacements = spawned.Value();
    } else {
        usize count = 0;
        (void)world.With<Level>(result.level,
                                [&](Level& level) noexcept { count = level.Placements().Size(); });
        Log::Error(LogLevelAdopt,
                   "Level {Level} placements could not be expanded ({Count} placements): {Error}",
                   checks.level.value, count, spawned.Error());
        result.failedPlacements = static_cast<uint32>(count);
    }

    // 펼친 노드 참조 행으로 weak 값을 되살린다(Prefab 14.8절 — 배치 펼치기 뒤). 고아·그 오류도 편입
    // 실패가 아니다: 오류면 Error 로그 뒤 남은 행 전부를 고아로 센다.
    auto applied = world.ApplyLevelExpandedReferences(result.level, checks.cookedLoad);
    if (applied) {
        result.orphanedReferences = applied.Value().orphaned;
        result.keptReferences = applied.Value().kept;
    } else {
        usize count = 0;
        (void)world.With<Level>(result.level, [&](Level& level) noexcept {
            count = level.ExpandedReferences().Size();
        });
        Log::Error(LogLevelAdopt,
                   "Level {Level} expanded prefab references could not be restored ({Count} "
                   "references): {Error}",
                   checks.level.value, count, applied.Error());
        result.orphanedReferences = static_cast<uint32>(count);
    }

    // 다른 셀과 이어진 참조를 잇는다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.2절). 못 이은
    // 참조는 null이라 편입 실패가 아니다.
    if (auto linked = world.AdoptEntityLinks(result.level); !linked) {
        Log::Error(LogLevelAdopt,
                   "Level {Level} could not connect all its references to other streaming cells "
                   "yet, and tries again in the next frame: {Error}",
                   checks.level.value, linked.Error());
    }

    // 게임이 만들었던 Actor를 되살린다(Docs/Design/SaveGame.ko.md 7.1절 SV-D30). 레벨 스크립트가 볼
    // 수 있게 그보다 먼저 한다.
    world.RestoreSpawnedActors(result.level);

    // 마지막으로 레벨 스크립트를 깨우고 켠다. 깨울 것이 있었는데 실패하면 까닭(hook의 파괴 요청으로
    // FinishSpawning이 Destroyed를 낸 경우 포함)과 상관없이 Actor 실패로 센다(정리는
    // FinishSpawning이 했다 — 비지연 편입과 같은 수). 앞 hook이 그 Level을 지웠으면 깨울 것이 없다.
    const bool hadScript = !world.GetLevelScript(result.level).IsNull();
    if (auto finished = world.FinishLevelScript(result.level); !finished && hadScript) {
        ++result.failedActors;
    }

    // 편입이 끝났다(Navigation 5.5절 NV5d — 내비게이션 편입 창을 BeginPlay 전에 닫는다).
    if (NavigationSystem* navigation = world.GetNavigationSystem(); navigation != nullptr) {
        navigation->OnLevelAdopted(result.level);
    }

    // 레벨 listener에도 알린다(Docs/Design/WorldStreaming 4.10절). 앞 hook이 그 Level을 지웠으면
    // 알릴 것이 없다.
    (void)world.NotifyLevelAdoptionFinished(result.level);

    return Result<LevelAdoption>::Success(result);
}

Result<LevelAdoption> AdoptLevelBody(Allocator& allocator, World& world, WorldBodyStage& stage,
                                     LevelAdoptOptions&& options, LevelBodyAdoptChecks checks,
                                     LevelBodyLoaded loaded) noexcept {
    auto prepared = PrepareLevelBody(allocator, world, stage, Move(options), checks, loaded);
    if (!prepared) {
        return Result<LevelAdoption>::Failure(prepared.Error());
    }

    auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
    if (!adopted) {
        // 편입이 실패하면 keepAlive는 호출자 options로 돌려준다(이 함수의 계약 — 실패하면
        // options에 남는다).
        options.keepAlive = Move(prepared.Value().options_.keepAlive);
    }

    return adopted;
}

} // namespace rocks
