#pragma once

// 숲을 땅에 심는 시험의 공용 틀이다(Docs/Design/Foliage 13.7절): 볼륨을 놓고, 손으로 만든 자리를
// 땅에 내린다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageEditTestSupport.h"
#include "FoliageSpawnTestSupport.h"

#include <Foliage/Volumes/FoliageBlockingVolume.generated.h>
#include <Foliage/Volumes/FoliageBlockingVolume.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <FoliageTools/Spawn/FoliageSpawnPlacer.h>
#include <FoliageTools/Spawn/FoliageSpawnVolume.h>
#include <FoliageTools/Spawn/FoliageVolumeRows.h>

namespace rocks::test::foliage_spawn_place {

using namespace rocks::test::foliage_edit;

inline constexpr float TrunkRadius = 30.0f;

// 가운데가 center이고 반 크기가 half(cm)인 자리다. 볼륨의 상자는 반 크기가 100 cm다.
inline Transform BoxAt(const Vec3d& center, const Vec3d& half,
                       const Quatd& rotation = Quatd::Identity()) noexcept {
    return Transform(rotation, center, half * 0.01);
}

template <class VolumeType>
ObjectHandle SpawnVolumeAt(World& world, const Transform& place) noexcept {
    auto volume = world.SpawnActor<VolumeType>(SpawnParams::At(place, world.PersistentLevel()));
    CHECK(volume);
    return volume ? volume.Value() : ObjectHandle{};
}

// 종류 하나를 심는 틀이다. 처음에는 반 크기가 100 cm인 볼륨이 원점에 있다.
struct PlacerBench {
    explicit PlacerBench(SurfaceBench::EditGrass edit = &FillGrass) noexcept : bench(edit) {
        volume = SpawnVolumeAt<FoliageVolume>(Current(), Transform{});
        plan = foliage_spawn::MakeSpawnPlan(1000.0);
        REQUIRE(foliage_spawn::AddSpawnType(plan,
                                            foliage_spawn::MakeSpawnType(GrassType, TrunkRadius)));
        auto made = bench.Capture(edit);
        REQUIRE(made && paints.TryPushBack(Move(*made)));
    }

    World& Current() noexcept {
        return bench.Current();
    }

    // 놓는 규칙을 바꾼다.
    template <class Edit>
    void SetRules(Edit&& edit) noexcept {
        auto made = bench.Capture(edit);
        REQUIRE(made);
        paints[0] = Move(*made);
    }

    template <class Edit>
    void EditVolume(Edit&& edit) noexcept {
        REQUIRE(Current().With<FoliageVolume>(volume, edit));
    }

    FoliageSpawnVolume ReadVolume() noexcept {
        auto read = FoliageSpawnVolume::Read(Current(), volume);
        if (!read) {
            platform::Fatal("The foliage volume could not be read");
        }

        return Move(read.Value());
    }

    // (x, y)의 number번째 식물이다.
    static FoliageSpawnSpot SpotAt(double x, double y, uint32 number = 0,
                                   float scale = 1.0f) noexcept {
        FoliageSpawnSpot spot;
        spot.plant.place = Vec2d(x, y);
        spot.plant.key = 1000 + number;
        spot.plant.scale = scale;
        spot.number = number;
        return spot;
    }

    // 지금의 볼륨으로 spot을 땅에 내린다. 심지 않으면 비움이다.
    Optional<FoliageSpawnedPlant> Drop(const FoliageSpawnSpot& spot) noexcept {
        const FoliageSpawnVolume read = ReadVolume();
        HashSet<FoliageRowKey> own(FoliageAllocator());
        CHECK(CollectFoliageVolumeRows(Current(), volume, own));
        FoliageSpawnPlacer placer(Current(), plan, paints.View(), own);
        FoliageSpawnedPlant plant;
        auto verdict = placer.Place(read, spot, plant);
        CHECK(verdict && verdict.Value() != FoliageSpawnVerdict::Waiting);
        return verdict && verdict.Value() == FoliageSpawnVerdict::Placed
                   ? Optional<FoliageSpawnedPlant>(plant)
                   : Optional<FoliageSpawnedPlant>();
    }

    bool Lands(double x, double y = 0.0, float scale = 1.0f) noexcept {
        return Drop(SpotAt(x, y, 0, scale)).HasValue();
    }

    // (x, 0)에서 난수만 다른 식물 1,000개 가운데 심기는 수다.
    usize CountLanded(double x) noexcept {
        const FoliageSpawnVolume read = ReadVolume();
        const HashSet<FoliageRowKey> own(FoliageAllocator());
        FoliageSpawnPlacer placer(Current(), plan, paints.View(), own);
        usize count = 0;
        for (uint32 number = 0; number < 1000; ++number) {
            FoliageSpawnedPlant plant;
            auto verdict = placer.Place(read, SpotAt(x, 0.0, number), plant);
            count += verdict && verdict.Value() == FoliageSpawnVerdict::Placed ? 1 : 0;
        }

        return count;
    }

    StrokeBench bench;
    ObjectHandle volume;
    FoliageSpawnPlan plan;
    Array<FoliagePaintType> paints{FoliageAllocator()};
};

} // namespace rocks::test::foliage_spawn_place

#endif // ROCKS_WITH_EDITOR_DATA
