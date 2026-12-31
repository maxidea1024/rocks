#pragma once

// 액터 식생을 칠하고 고치는 시험의 공용 틀이다(Docs/Design/Foliage 9.9절): 판 하나와, 상자
// Actor(TriggerBox)를 놓는 종류.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "FoliageStrokeTestSupport.h"

#include <Foliage/FoliageTypeActor.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerBox.h>

namespace rocks::test::foliage_actor_stroke {

using namespace rocks::test::foliage_stroke;

inline bool AddBushes(PlantAssets& plants, Span<MemoryBulkSource>) noexcept {
    return plants.AddActorType(BushType, ClassRef<Actor>::Of<TriggerBox>());
}

struct ActorBench {
    ActorBench() noexcept : bench(&FillGrass, &AddBushes), source(FoliageAllocator()) {
        plate = bench.surface.AddPlate(0.0);
        REQUIRE(bench.type.TryAssign(asset_test::FixedId(BushType), StringView()));
        source.actorClass = ClassRef<Actor>::Of<TriggerBox>();
        source.density = GrassDensity;
        source.radius = 0.0f;
        source.alignToNormal = false;
    }

    World& Current() noexcept {
        return bench.Current();
    }

    // source의 지금 값으로 칠할 종류다.
    Optional<FoliagePaintType> Bush() noexcept {
        Optional<FoliagePaintType> made;
        auto bush = FoliagePaintType::CaptureActor(Current(), bench.type, source, {});
        CHECK(bush);
        if (bush) {
            made.Emplace(Move(bush.Value()));
        }

        return made;
    }

    // 원점에 한 번 칠하고 끝낸다. 놓은 수를 돌려준다.
    usize PaintOnce() noexcept {
        const Optional<FoliagePaintType> bush = Bush();
        FoliageStroke stroke = bench.Begin();
        auto painted = stroke.Paint(*bush, StrokeBench::BrushAt(0.0, 0.0));
        CHECK(painted && stroke.Finish() && bench.surface.rig.Tick());
        return painted ? painted.Value().added : 0;
    }

    // World에 있는 상자 Actor의 수다. previews면 미리보기만, 아니면 저장하는 것만 센다.
    usize CountActors(bool previews = false) noexcept {
        usize count = 0;
        World& world = Current();
        world.ForEachActorWithPreviews([&](ObjectHandle actor) noexcept {
            count += world.With<TriggerBox>(actor, [](TriggerBox&) noexcept {}) &&
                             world.IsEditorPreviewActor(actor) == previews
                         ? 1
                         : 0;
        });
        return count;
    }

    ObjectHandle ActorOf(const FoliageInstanceKey& key) noexcept {
        return bench.surface.rig.Foliage().FindActor(key.cell, key.block, key.id);
    }

    Vec3d PlaceOf(ObjectHandle actor) noexcept {
        ObjectHandle root;
        Vec3d place{};
        CHECK(Current().With<Actor>(
            actor, [&root](const Actor& value) noexcept { root = value.RootComponent(); }));
        CHECK(Current().With<SceneComponent>(root, [&place](const SceneComponent& value) noexcept {
            place = value.WorldTransformOrComponents().translation;
        }));
        return place;
    }

    bool IsListed(ObjectHandle actor) noexcept {
        bool listed = false;
        CHECK(Current().With<Actor>(actor, [&listed](const Actor& value) noexcept {
            listed = value.IsListedInOutliner();
        }));
        return listed;
    }

    // 식생마다 제자리에 보이는 Actor가 하나씩 있고, 남는 Actor와 미리보기가 없는지다.
    bool IsWhole() noexcept {
        const Array<FoliageFoundInstance> all = bench.Find(Vec3d::Zero(), 100000.0);
        for (const FoliageFoundInstance& found : all) {
            const ObjectHandle actor = ActorOf(found.key);
            if (actor.IsNull() || Current().IsActorTemporarilyHiddenInEditor(actor) ||
                !((PlaceOf(actor) - found.position).Length() < Tolerance)) {
                return false;
            }
        }

        return CountActors() == all.Size() && CountActors(true) == 0;
    }

    StrokeBench bench;
    FoliageTypeActor source;
    ObjectHandle plate;
};

} // namespace rocks::test::foliage_actor_stroke
#endif
