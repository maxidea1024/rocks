#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <World/LevelSaveChecks.h>
#include <World/WorldCreationPermit.h>

// 해석한 레벨 본문의 World 편입이다(Docs/Design/LevelPackage 3.3절 5단계).
namespace rocks {

namespace {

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

Result<LevelAdoption> AdoptLevelBody(Allocator& allocator, World& world, LevelBodyStage& stage,
                                     LevelAdoptOptions&& options,
                                     LevelBodyAdoptChecks checks) noexcept {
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
        LevelBodyPrepare prepare;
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

    return world.AdoptLevel(Move(root), Move(options));
}

} // namespace rocks
