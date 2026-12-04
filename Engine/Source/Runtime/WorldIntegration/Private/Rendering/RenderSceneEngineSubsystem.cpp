#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::RenderSceneEngineSubsystem)

namespace rocks {

RenderSceneEngineSubsystem::RenderSceneEngineSubsystem(Allocator& allocator) noexcept {
    (void)allocator;
}

EngineSubsystemType RenderSceneEngineSubsystemType() noexcept {
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<RenderSceneEngineSubsystem>();
    type.name = "RenderScene";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<RenderSceneEngineSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

} // namespace rocks
