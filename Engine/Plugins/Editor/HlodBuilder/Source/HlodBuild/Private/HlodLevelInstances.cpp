#include <HlodBuild/HlodLevelInstances.h>

#include "HlodBuildLog.h"

#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 놓은 레벨 하나다.
struct PlacedLevel {
    AssetId level;
    bool includesInHlod = true;
    AssetId layer;
    ObjectHandle root;
};

// 빠진 물체가 있으면 구운 결과에 그 자리가 빈다.
bool IsCompleteLevel(const LevelOpenResult& opened) noexcept {
    return !opened.readOnly && opened.failedPlacements == 0 && opened.orphanedReferences == 0;
}

// actor가 셀에 합쳐지는 레벨을 놓았으면 out에 담는다. 아니면 out.level이 빈다.
Result<void> ReadPlacedLevel(World& world, ObjectHandle actor, PlacedLevel& out) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsNativeA(NativeTypeKey<LevelInstanceActor>())) {
        return Result<void>::Success();
    }

    return world.With<LevelInstanceActor>(actor, [&](LevelInstanceActor& value) noexcept {
        if (value.runtimeBehavior == LevelInstanceRuntimeBehavior::Embedded) {
            out.level = value.level.asset;
            out.includesInHlod = value.IncludesInHlod();
            out.layer = value.HlodLayer().asset;
            out.root = value.RootComponent();
        }
    });
}

// 안쪽 레벨이 자기나 바깥 레벨이면 끝없이 열린다.
bool ContainsItself(Span<const HlodLevelScope> scopes, uint32 outer, AssetId level) noexcept {
    for (uint32 at = outer; at != HlodLevelScope::NoOuter; at = scopes[at].outer) {
        if (scopes[at].asset == level) {
            return true;
        }
    }

    return false;
}

Result<void> OpenPlaced(const HlodSourceContext& context, ObjectHandle actor, uint32 outer,
                        Array<HlodLevelScope>& scopes) noexcept {
    World& world = context.world;
    PlacedLevel placed;
    if (auto read = ReadPlacedLevel(world, actor, placed); !read || placed.level.IsNull()) {
        return read;
    }

    if (ContainsItself(scopes.View(), outer, placed.level)) {
        Log::Error(LogHlodBuild, "Level {Level} contains itself, so its HLOD cannot be baked",
                   placed.level.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto fail = [&](ErrorCode error) noexcept {
        Log::Error(LogHlodBuild,
                   "Level {Level} inside level {Outer} could not be opened for the HLOD bake: "
                   "{Error}",
                   placed.level.value, scopes[outer].asset.value, ErrorCodeName(error));
        return Result<void>::Failure(error == ErrorCode::OutOfMemory ? error
                                                                     : ErrorCode::DependencyFailed);
    };
    auto at = world.With<SceneComponent>(
        placed.root, [](SceneComponent& value) noexcept { return value.TryWorldTransform(); });
    if (!at) {
        return fail(at.Error());
    }

    LevelInstanceOpen place;
    place.transform = at.Value();
    place.instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(world.GetEntityId(actor));
    auto opened =
        OpenLevelInstance(context.allocator, context.packages, world, placed.level, place, nullptr);
    if (!opened) {
        return fail(opened.Error());
    }

    if (auto settled = world.Settle(); !settled) {
        return fail(settled.Error());
    }

    if (!IsCompleteLevel(opened.Value())) {
        Log::Error(LogHlodBuild,
                   "Level {Level} did not open completely, so its HLOD is not baked; open and fix "
                   "the level first",
                   placed.level.value);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    HlodLevelScope scope;
    scope.level = opened.Value().level;
    scope.asset = placed.level;
    scope.outer = outer;
    scope.includesInHlod = scopes[outer].includesInHlod && placed.includesInHlod;
    scope.layer = placed.layer.IsNull() ? scopes[outer].layer : placed.layer;
    return scopes.TryPushBack(scope);
}

} // namespace

Result<void> OpenHlodLevelInstances(const HlodSourceContext& context, ObjectHandle level,
                                    AssetId asset, Array<HlodLevelScope>& out) noexcept {
    out.Clear();
    HlodLevelScope main;
    main.level = level;
    main.asset = asset;
    if (auto added = out.TryPushBack(main); !added) {
        return added;
    }

    // 여는 동안 뒤에 더해진다.
    for (usize index = 0; index < out.Size(); ++index) {
        // 도는 중에 레벨을 열지 않도록 먼저 모은다. 놓은 prefab의 Actor는 SpawnedActors에 있다.
        Array<ObjectHandle> actors(context.allocator);
        auto listed =
            context.world.With<Level>(out[index].level, [&](Level& value) noexcept -> Result<void> {
                if (auto placed = actors.TryAppend(value.Actors()); !placed) {
                    return placed;
                }

                return actors.TryAppend(value.SpawnedActors());
            });
        if (!listed) {
            return listed;
        }

        for (const ObjectHandle actor : actors) {
            if (auto opened = OpenPlaced(context, actor, static_cast<uint32>(index), out);
                !opened) {
                return opened;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
