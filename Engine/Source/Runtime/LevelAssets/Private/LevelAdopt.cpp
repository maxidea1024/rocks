#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <World/Level.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/LevelSaveChecks.h>
#include <World/WorldCreationPermit.h>

// 해석한 레벨 본문의 World 편입이다(Docs/Design/LevelPackage 3.3절 5단계).
namespace rocks {

namespace {

constexpr LogCategory LogLevelAdopt{"LevelAssets"};

// Commit 전 클러스터 가입 상태다(06-World 6.9절).
struct ClusterJoin {
    Allocator& allocator;
    const World& world;
    bool clustered = false;
};

// nodes의 건너뛴 노드(null) 자리를 빼고 World::JoinLevelCluster에 넘긴다(Outer가 앞인 순서는
// 그대로다).
Result<void> JoinCluster(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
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
    return Result<void>::Success();
}

} // namespace

Result<LevelAdoption> AdoptLevelBody(Allocator& allocator, World& world, WorldBodyStage& stage,
                                     LevelAdoptOptions&& options, LevelBodyAdoptChecks checks,
                                     LevelBodyLoaded loaded) noexcept {
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return Result<LevelAdoption>::Failure(permit.Error());
    }

    RootRef<Object> root;
    {
        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return Result<LevelAdoption>::Failure(context.Error());
        }

        ClusterJoin join{allocator, world};
        WorldBodyPrepare prepare;
        prepare.prepare = &JoinCluster;
        prepare.user = &join;
        auto committed = CommitLevelBody(stage, *context.Value(), prepare);
        if (!committed) {
            return Result<LevelAdoption>::Failure(committed.Error());
        }

        root = Move(committed.Value());
        options.clustered = join.clustered;
    }

    // 허가는 생성 문맥을 놓은 뒤 놓는다(편입은 World API라 허가가 필요 없다).
    permit.Value().Release();
    if (checks.cookedLoad) {
        Array<LevelDiagnostic> found(allocator);
        auto checked =
            ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(),
                                 root.Handle(), LevelCheckPoint::CookedLoad, found);
        if (!checked) {
            if (checked.Error() != ErrorCode::InvalidArgument) {
                return Result<LevelAdoption>::Failure(checked.Error());
            }

            // 쿠킹 본문의 위반은 손상이다(쿠커가 막았어야 한다 — 6.4절). 만든 객체는 root를 놓으면
            // GC가 회수한다.
            LogLevelDiagnostics(checks.level, LevelCheckPoint::CookedLoad, found.View());
            return Result<LevelAdoption>::Failure(ErrorCode::CorruptData);
        }
    }

    // 편입(등록) 전 콜백이다(40.8절 5 — 리플렉션 밖 데이터를 등록 전에 읽는다). 실패하면 편입하지
    // 않는다(07-ComponentData.ko.md 7.6절 — root를 놓으면 GC가 회수한다).
    if (loaded.function != nullptr) {
        if (auto applied = loaded.function(loaded.user, root.Handle()); !applied) {
            return Result<LevelAdoption>::Failure(applied.Error());
        }
    }

    auto adopted = world.AdoptLevel(Move(root), Move(options));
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

    // 편입이 끝났다(Navigation 5.5절 NV5d — 내비게이션 편입 창을 BeginPlay 전에 닫는다).
    if (NavigationSystem* navigation = world.GetNavigationSystem(); navigation != nullptr) {
        navigation->OnLevelAdopted(result.level);
    }

    return Result<LevelAdoption>::Success(result);
}

} // namespace rocks
