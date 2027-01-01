#include "PrefabThumbnail.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <EditorFramework/Thumbnails/ThumbnailAssetLoad.h>
#include <EditorViewport/ThumbnailActors.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// Prefab 한 벌을 무대에 놓고 찍는 일감이다. 무대의 World는 Tick하지 않고 BeginPlay도 하지 않는다.
class PrefabThumbnailJob final : public AssetThumbnailJob {
public:
    PrefabThumbnailJob(Allocator& allocator, AssetThumbnailStage& stage, AssetManager& assets,
                       int32 size) noexcept
        : allocator_(allocator), stage_(stage), assets_(assets), cache_(allocator),
          actors_(allocator, stage), size_(size) {
    }

    Result<void> Start(AssetId prefab, TypeId type) noexcept {
        return load_.Start(allocator_, assets_, prefab, type);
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
    // 무대에 한 벌을 놓고 보일 메시를 고른다. 실패해도 놓은 것은 actors_가 거둔다.
    Result<void> Place() noexcept {
        if (auto attached = cache_.AttachDiscardObserver(assets_); !attached) {
            return attached;
        }

        World& world = stage_.GetWorld();
        auto prefabs = PrefabWorld::Create(allocator_,
                                           {.world = &world, .cache = &cache_, .assets = &assets_});
        if (!prefabs) {
            return Result<void>::Failure(prefabs.Error());
        }

        prefabs_ = Move(prefabs.Value());
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        auto spawned = SpawnPrefab(*prefabs_, load_.Lease(), params);
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        return actors_.Take(Move(spawned.Value().actors));
    }

    Allocator& allocator_;
    AssetThumbnailStage& stage_;
    AssetManager& assets_;
    // 놓는 순서의 거꾸로 부순다: Actor, World 장부, 원형, 에셋.
    ThumbnailAssetLoad load_;
    PrefabArchetypeCache cache_;
    UniquePtr<PrefabWorld> prefabs_;
    ThumbnailActors actors_;
    int32 size_ = 0;
    bool isPlaced_ = false;
};

} // namespace

Result<UniquePtr<AssetThumbnailJob>> MakePrefabThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.assets == nullptr || !args.stage.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto stage = args.stage.Execute();
    if (!stage) {
        return Made::Failure(stage.Error());
    }

    auto job = UniquePtr<PrefabThumbnailJob>::TryMake(args.allocator, args.allocator,
                                                      *stage.Value(), *args.assets, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto started = job.Value()->Start(args.asset, args.type); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks::editor
