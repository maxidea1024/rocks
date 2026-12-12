#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>
#include <World/World.h>

namespace rocks {

Result<SharedPtr<GameplayTaskClaimResource>>
GameplayTaskClaimResource::ClaimResource(World& world, ObjectHandle owner,
                                         GameplayTaskResourceId resource, uint8 priority,
                                         Name instanceName) noexcept {
    if (!resource.IsValid()) {
        return Result<SharedPtr<GameplayTaskClaimResource>>::Failure(ErrorCode::InvalidArgument);
    }

    return ClaimResources(world, owner, GameplayResourceSet::Of(resource), priority, instanceName);
}

Result<SharedPtr<GameplayTaskClaimResource>>
GameplayTaskClaimResource::ClaimResources(World& world, ObjectHandle owner,
                                          GameplayResourceSet resources, uint8 priority,
                                          Name instanceName) noexcept {
    using Output = Result<SharedPtr<GameplayTaskClaimResource>>;
    if (resources.IsEmpty()) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    auto made = Create<GameplayTaskClaimResource>();
    if (!made) {
        return Output::Failure(made.Error());
    }

    // UE 차례: InitTask → instance 이름 → 주장 자원.
    SharedPtr<GameplayTaskClaimResource> task = Move(made.Value());
    if (auto init = task->InitTask(world, owner, priority); !init) {
        return Output::Failure(init.Error());
    }

    task->SetInstanceName(instanceName);
    task->AddClaimedResourceSet(resources);
    return Output::Success(Move(task));
}

} // namespace rocks
