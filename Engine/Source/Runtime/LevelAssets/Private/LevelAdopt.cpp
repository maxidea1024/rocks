#include <LevelAssets/LevelAdopt.h>
#include <World/WorldCreationPermit.h>

// 해석한 레벨 본문의 World 편입이다(Docs/Design/LevelPackage 3.3절 5단계).
namespace rocks {

Result<LevelAdoption> AdoptLevelBody(Allocator& allocator, World& world, LevelBodyStage& stage,
                                     Guid levelInstanceGuid) noexcept {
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

        auto committed = CommitLevelBody(stage, *context.Value(), {});
        if (!committed) {
            return Result<LevelAdoption>::Failure(committed.Error());
        }

        root = Move(committed.Value());
    }

    // 허가는 생성 문맥을 놓은 뒤 놓는다(편입은 World API라 허가가 필요 없다).
    permit.Value().Release();
    LevelAdoptOptions options;
    options.levelInstanceGuid = levelInstanceGuid;
    return world.AdoptLevel(Move(root), Move(options));
}

} // namespace rocks
