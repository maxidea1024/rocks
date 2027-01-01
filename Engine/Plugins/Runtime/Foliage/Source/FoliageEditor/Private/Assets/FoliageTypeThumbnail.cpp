#include "FoliageTypeThumbnail.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <EditorFramework/Thumbnails/ThumbnailAssetLoad.h>
#include <EditorViewport/ThumbnailActors.h>
#include <Foliage/Display/FoliageMeshLook.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

// 로드한 타입이 놓는 Actor의 클래스다. FoliageTypeActor가 아니면 TypeMismatch다.
Result<ClassRef<Actor>> ReadThumbnailActorClass(AssetManager& assets,
                                                const AssetLease& lease) noexcept {
    using Out = Result<ClassRef<Actor>>;
    Out read = Out::Success(ClassRef<Actor>());
    auto opened = assets.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        auto type = registry.Resolve<FoliageTypeActor>(registry.OwnerAccess(), object);
        auto borrowed =
            type ? type.Value().Get() : Result<FoliageTypeActor*>::Failure(type.Error());
        read =
            borrowed ? Out::Success(borrowed.Value()->actorClass) : Out::Failure(borrowed.Error());
    });
    return opened ? Move(read) : Out::Failure(opened.Error());
}

// 타입 하나를 로드해 그것이 놓는 것을 무대에 한 번 놓는 일감이다.
class FoliageTypeThumbnailJob final : public editor::AssetThumbnailJob {
public:
    FoliageTypeThumbnailJob(editor::AssetThumbnailStage& stage, AssetManager& assets,
                            int32 size) noexcept
        : stage_(stage), assets_(assets), actors_(FoliageAllocator(), stage), size_(size) {
    }

    Result<void> Start(AssetId asset, TypeId type) noexcept {
        return load_.Start(FoliageAllocator(), assets_, asset, type);
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        if (!isPlaced_) {
            auto loaded = load_.IsLoaded();
            if (!loaded || !loaded.Value()) {
                return loaded;
            }

            if (auto placed = Place(); !placed) {
                return Result<bool>::Failure(placed.Error());
            }

            isPlaced_ = true;
        }

        size = IntVec2(size_, size_);
        return actors_.Frame();
    }

    Result<void> Draw(ui::UiTextureId target) noexcept override {
        return stage_.Draw(target);
    }

    Result<bool> IsDrawn() noexcept override {
        return Result<bool>::Success(stage_.IsDrawn());
    }

private:
    Result<void> Place() noexcept {
        const auto actorClass = ReadThumbnailActorClass(assets_, load_.Lease());
        if (!actorClass) {
            return actorClass.Error() == ErrorCode::TypeMismatch
                       ? PlaceMesh()
                       : Result<void>::Failure(actorClass.Error());
        }

        return actorClass.Value().IsNull() ? Result<void>::Failure(ErrorCode::Unsupported)
                                           : PlaceActor(actorClass.Value().Id());
    }

    Result<void> PlaceMesh() noexcept {
        const auto look = FoliageMeshLook::Read(assets_, load_.Lease());
        if (!look) {
            return Result<void>::Failure(look.Error());
        }

        if (look.Value().mesh.IsNull()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        World& world = stage_.GetWorld();
        const auto actor = world.SpawnActor<StaticMeshActor>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        // 메시를 정하지 못해도 무대에서 거두도록 먼저 맡긴다.
        if (auto taken = TakeActor(actor.Value()); !taken) {
            return taken;
        }

        const auto component =
            world.With<StaticMeshActor>(actor.Value(), [](const StaticMeshActor& value) noexcept {
                return value.StaticMeshComponentHandle();
            });
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        return world.With<StaticMeshComponent>(
            component.Value(),
            [&look](StaticMeshComponent& value) noexcept { return look.Value().ApplyTo(value); });
    }

    Result<void> PlaceActor(TypeId actorClass) noexcept {
        // 칠할 때처럼 클래스가 정한 뿌리의 자리와 회전은 쓰지 않는다.
        SpawnParams params = SpawnParams::At(Transform{});
        params.replacesRootTransform = true;
        const auto actor = stage_.GetWorld().SpawnActor(actorClass, params);
        return actor ? TakeActor(actor.Value()) : Result<void>::Failure(actor.Error());
    }

    // 놓은 Actor를 actors_에 맡긴다. 맡기지 못하면 바로 거둔다.
    Result<void> TakeActor(ObjectHandle actor) noexcept {
        Array<ObjectHandle> spawned(FoliageAllocator());
        if (auto kept = spawned.TryPushBack(actor); !kept) {
            stage_.TakeOff(Span<const ObjectHandle>(&actor, 1));
            return kept;
        }

        return actors_.Take(Move(spawned));
    }

    editor::AssetThumbnailStage& stage_;
    AssetManager& assets_;
    // Actor를 거둔 뒤에 타입을 놓는다.
    editor::ThumbnailAssetLoad load_;
    editor::ThumbnailActors actors_;
    int32 size_ = 0;
    bool isPlaced_ = false;
};

} // namespace

Result<UniquePtr<editor::AssetThumbnailJob>>
MakeFoliageTypeThumbnail(const editor::AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<editor::AssetThumbnailJob>>;
    if (args.assets == nullptr || !args.stage.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto stage = args.stage.Execute();
    if (!stage) {
        return Made::Failure(stage.Error());
    }

    auto job = UniquePtr<FoliageTypeThumbnailJob>::TryMake(args.allocator, *stage.Value(),
                                                           *args.assets, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto started = job.Value()->Start(args.asset, args.type); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<editor::AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
