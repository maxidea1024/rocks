#include <Object/ObjectAccessContext.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelTransform.h>
#include <World/LevelTransformSaveSwap.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 옮긴 Level 저장의 상대 Transform 맞바꾸기다(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42절
// T5).
namespace rocks {

LevelTransformSaveSwap::LevelTransformSaveSwap(Allocator& allocator) noexcept
    : components_(allocator), relatives_(allocator) {
}

LevelTransformSaveSwap::~LevelTransformSaveSwap() {
    End();
}

Result<void> LevelTransformSaveSwap::Begin(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle level) noexcept {
    if (active_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Level에서 World와 Actor 목록을 꺼낸다(Component를 빌리기 전에 Level borrow를 놓는다).
    World* world = nullptr;
    Array<ObjectHandle> actors(components_.GetAllocator());
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        world = owner.Value()->world_;
        if (world == nullptr) {
            return Result<void>::Success();
        }

        const Span<const ObjectHandle> listed = owner.Value()->Actors();
        const Span<const ObjectHandle> spawned = owner.Value()->SpawnedActors();
        if (auto reserved = actors.TryReserve(listed.Size() + spawned.Size()); !reserved) {
            return reserved;
        }

        (void)actors.TryAppend(listed);
        (void)actors.TryAppend(spawned);
    }

    auto levelTransform = world->GetLevelTransform(level);
    if (!levelTransform) {
        return Result<void>::Failure(levelTransform.Error());
    }

    if (IsIdentityLevelTransform(levelTransform.Value())) {
        return Result<void>::Success();
    }

    const Transform inverse = InverseLevelTransform(levelTransform.Value());
    registry_ = &registry;
    access_ = access;
    active_ = true;
    auto fail = [&](ErrorCode error) noexcept {
        End();
        return Result<void>::Failure(error);
    };

    Array<ObjectHandle> components(components_.GetAllocator());
    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        components.Clear();
        {
            auto borrowed = registry.Resolve<Actor>(access, actor);
            if (!borrowed) {
                return fail(borrowed.Error());
            }

            auto owner = borrowed.Value().Get();
            if (!owner) {
                return fail(owner.Error());
            }

            if (auto appended = components.TryAppend(owner.Value()->Components()); !appended) {
                return fail(appended.Error());
            }
        }

        for (const ObjectHandle component : components) {
            if (component.IsNull()) {
                continue;
            }

            auto borrowed = registry.ResolveForWrite<SceneComponent>(access, component);
            if (!borrowed) {
                // Scene Component가 아닌 Component다.
                if (borrowed.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return fail(borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return fail(value.Error());
            }

            SceneComponent& scene = *value.Value();
            const LevelTransformParts parts = LevelTransformPartsFor(
                !scene.attachParent_.Handle().IsNull(), scene.absoluteLocation_,
                scene.absoluteRotation_, scene.absoluteScale_);
            if (!parts.Any()) {
                continue;
            }

            if (auto reserved = components_.TryReserve(components_.Size() + 1); !reserved) {
                return fail(reserved.Error());
            }

            if (auto reserved = relatives_.TryReserve(relatives_.Size() + 1); !reserved) {
                return fail(reserved.Error());
            }

            (void)components_.TryPushBack(component);
            (void)relatives_.TryPushBack(scene.relative_);
            scene.relative_ = ApplyLevelTransformTo(inverse, scene.relative_, parts);
        }
    }

    return Result<void>::Success();
}

void LevelTransformSaveSwap::End() noexcept {
    if (!active_) {
        return;
    }

    for (usize index = 0; index < components_.Size(); ++index) {
        auto borrowed = registry_->ResolveForWrite<SceneComponent>(access_, components_[index]);
        if (!borrowed) {
            platform::Fatal("LevelTransformSaveSwap could not reach a scene component to restore "
                            "its transform");
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            platform::Fatal("LevelTransformSaveSwap could not borrow a scene component to restore "
                            "its transform");
        }

        value.Value()->relative_ = relatives_[index];
    }

    components_.Clear();
    relatives_.Clear();
    registry_ = nullptr;
    access_ = ObjectAccessContext{};
    active_ = false;
}

} // namespace rocks
