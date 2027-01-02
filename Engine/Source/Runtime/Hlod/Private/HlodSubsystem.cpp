#include "HlodConfig.h"
#include "HlodWorld.h"

#include <Core/Move.h>
#include <Hlod/HlodSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::HlodSubsystem)

namespace rocks {

HlodSubsystem::HlodSubsystem(Allocator& allocator) noexcept : allocator_(&allocator) {
}

HlodSubsystem::~HlodSubsystem() = default;

WorldSubsystemType HlodSubsystem::Type() noexcept {
    // 없어도 World를 만들 수 있어야 하므로 필수 의존이 아니다.
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<WorldStreamingSubsystem>(),
                                                SubsystemKeyOf<RenderSceneSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<HlodSubsystem>();
    type.name = "Hlod";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<HlodSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = Span<const SubsystemKey>(dependencies);
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

Result<void> HlodSubsystem::Initialize(World& world) noexcept {
    auto* streaming = world.GetSubsystem<WorldStreamingSubsystem>();
    if (streaming == nullptr) {
        return Result<void>::Success();
    }

    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr || world.IsDedicatedServer()) {
        // 그리지 않는 World는 먼 그림을 읽을 까닭이 없다.
        streaming->SetHlodCellsEnabled(false);
        return Result<void>::Success();
    }

    if (world.Settings() != nullptr) {
        // 호스트 없이 만든 설정 문맥에서도 값을 읽을 수 있게 한다.
        if (auto registered = RegisterHlodConfig(*world.Settings()); !registered) {
            return registered;
        }
    }

    auto made =
        UniquePtr<detail::HlodWorld>::TryMake(*allocator_, *allocator_, world, *streaming, *scene);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto attached = made.Value()->Attach(); !attached) {
        return attached;
    }

    state_ = Move(made.Value());
    return Result<void>::Success();
}

void HlodSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    if (state_) {
        state_->Detach();
        state_.Reset();
    }
}

void HlodSubsystem::SetClock(uint64 (*clock)(void* context) noexcept, void* context) noexcept {
    if (state_) {
        state_->SetClock(clock, context);
    }
}

HlodStats HlodSubsystem::Stats() const noexcept {
    return state_ ? state_->Stats() : HlodStats{};
}

} // namespace rocks
