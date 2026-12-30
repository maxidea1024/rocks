#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/Transform.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainEditLayerOpsTestSupport.h"

// 패치 layer와 원 패치를 놓은 시험 지형이다(Docs/Design/Terrain 15장). 지형은 두 칸이다: 주인의
// component와 region의 component.
namespace rocks::test::terrain_edit_layer_ops {

inline constexpr uint16 PatchLow = 33000;
inline constexpr uint16 PatchHigh = 36000;
// 두 칸(주인, region)의 정점 전체다.
inline constexpr int32 PatchWidth = OpsQuads * 2 + 1;
inline constexpr TerrainVertexRect PatchBoth{IntVec2{0, 0}, IntVec2{OpsQuads * 2, OpsQuads}};
inline constexpr usize PatchBothCount = static_cast<usize>(PatchWidth) * OpsSide;

// 놓을 원 패치다. 자리와 길이는 지형 정점 공간의 값이다.
struct PatchPlan {
    Vec2d center{20.0, 20.0};
    uint16 height = PatchHigh;
    double radius = 6.0;
    double falloff = 5.0;
    double priority = TerrainPatchComponent::DefaultPriority;
    bool exclusive = true;
    bool visibility = false;
    bool transient = false;
};

// plan을 앞 높이 하나에 섞은 기대값이다(UE의 식을 시험 쪽에서 다시 쓴다).
inline uint16 PatchExpected(const PatchPlan& plan, uint16 previous, int32 x, int32 y,
                            float layerAlpha) noexcept {
    const double expand = plan.exclusive ? 0.0 : 1.0;
    const double distance = (Vec2d(x, y) - plan.center).Length();
    const double beyond = distance - (plan.radius + expand);
    const double alpha =
        beyond <= 0.0 ? 1.0 : 1.0 - math::Min(beyond / (plan.falloff + expand), 1.0);
    return TerrainMerge::BlendHeight(
        previous, plan.height,
        TerrainAlphaCodec::Pack(static_cast<float>(alpha), TerrainAlphaCodec::FlagAlphaBlend),
        TerrainHeightBlendMode::AlphaBlend, layerAlpha);
}

// 두 높이가 양자화 한 칸 안에서 같은지다. world 좌표를 거친 길이와 자리의 반올림이 들어간다.
inline bool PatchNear(uint16 left, uint16 right) noexcept {
    return math::Abs(static_cast<int32>(left) - static_cast<int32>(right)) <= 1;
}

// 병합 결과가 plans를 차례로 섞은 값인지다. 다른 정점의 수를 센다.
inline usize PatchMismatches(const Array<uint16>& base, const Array<uint16>& merged,
                             Span<const PatchPlan> plans, float layerAlpha) noexcept {
    usize count = 0;
    for (usize index = 0; index < merged.Size(); ++index) {
        const int32 x = static_cast<int32>(index % PatchWidth);
        const int32 y = static_cast<int32>(index / PatchWidth);
        uint16 expected = base[index];
        for (const PatchPlan& plan : plans) {
            expected = PatchExpected(plan, expected, x, y, layerAlpha);
        }

        count += PatchNear(expected, merged[index]) ? 0 : 1;
    }

    return count;
}

// 두 칸짜리 지형 scene에 패치 layer를 만들고 패치를 놓는다. scene은 이것보다 오래 산다.
struct PatchPlacer {
    explicit PatchPlacer(OpsScene& target) noexcept : scene(target) {
    }

    // 패치 layer를 만든다. 다른 함수보다 먼저 부른다.
    bool Prepare() noexcept {
        if (!scene.ready) {
            return false;
        }

        layer = CreateLayer();
        auto placed = scene.Subsystem().TerrainToWorld(OpsTerrainGuid());
        if (layer == Guid{} || !placed) {
            return false;
        }

        frame = *placed;
        return true;
    }

    Guid CreateLayer() noexcept {
        TerrainDiscardChangeSink sink;
        TerrainSettings settings(TerrainAllocator());
        auto made = CreateTerrainEditLayer(
            GetWorld(), scene.owner, ObjectTypeIdOf<TerrainPatchLayer>(), Name{}, settings, sink);
        CHECK(made);
        return made ? made.Value() : Guid{};
    }

    World& GetWorld() noexcept {
        return scene.GetWorld();
    }

    // 원 패치를 놓고 이 지형의 패치 layer에 붙인다. level이 null이면 persistent Level에 놓는다.
    // 실패하면 null handle과 시험 실패다.
    ObjectHandle Add(const PatchPlan& plan, ObjectHandle level = {}) noexcept {
        World& world = GetWorld();
        SpawnParams params;
        params.transient = plan.transient;
        params.level = level;
        auto actor = world.SpawnActor<Actor>(params);
        CHECK(actor);
        if (!actor) {
            return {};
        }

        auto added = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
        CHECK(added);
        if (!added) {
            return {};
        }

        CHECK(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(added.Value());
        }));
        auto owner = world.MakeEntityRef(TerrainAllocator(), scene.owner);
        CHECK(owner);
        if (!owner) {
            return {};
        }

        const Vec3d location = frame.TransformPoint(
            Vec3d(plan.center.x, plan.center.y, TerrainHeightCodec::ToLocalHeight(plan.height)));
        CHECK(world.With<TerrainCircleHeightPatch>(
            added.Value(), [&](TerrainCircleHeightPatch& patch) noexcept {
                CHECK(patch.SetRelativeLocation(location));
                CHECK(patch.SetRadius(static_cast<float>(plan.radius * frame.scale.x)));
                CHECK(patch.SetFalloff(static_cast<float>(plan.falloff * frame.scale.x)));
                CHECK(patch.SetPriority(plan.priority));
                CHECK(patch.SetRadiusExclusive(plan.exclusive));
                CHECK(patch.SetEditsVisibility(plan.visibility));
                CHECK(patch.SetTerrain(owner.Value()));
                CHECK(patch.SetEditLayer(layer));
            }));
        return added.Value();
    }

    template <class Change>
    void ChangePatchLayer(Change&& change) noexcept {
        CHECK(GetWorld().With<TerrainEditLayer>(OpsFindLayer(GetWorld(), scene.owner, layer),
                                                change));
    }

    // 지형 전체를 kinds만 병합한다.
    void Process(TerrainMergeKind kinds, const TerrainWorldMergeOptions& options = {}) noexcept {
        OpsPaintTable paintLayers;
        ProcessWith(kinds, paintLayers, options);
    }

    // 칠 layer의 섞기 값을 paintLayers에서 얻어 병합한다.
    void ProcessWith(TerrainMergeKind kinds, TerrainPaintLayerSource& paintLayers,
                     const TerrainWorldMergeOptions& options = {}) noexcept {
        World& world = GetWorld();
        REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), kinds));
        REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers,
                                           TerrainTestCollision(), world.Access(), options));
    }

    // 지형 전체를 병합하고 두 칸의 높이와 구멍 weight를 읽는다.
    void Merge(Array<uint16>& heights, Array<uint8>& holes) noexcept {
        Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
        Read(heights, holes);
    }

    // 병합 결과에 있는 두 칸의 높이와 구멍 weight를 읽는다.
    void Read(Array<uint16>& heights, Array<uint8>& holes) noexcept {
        World& world = GetWorld();
        REQUIRE(heights.TryResize(PatchBothCount) && holes.TryResize(PatchBothCount));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().Data().ReadMergedHeights(PatchBoth, heights.View()));
        REQUIRE(edit.Value().Data().ReadMergedWeights(EngineTerrainHoleLayerId, PatchBoth,
                                                      holes.View()));
    }

    usize Collected() noexcept {
        const TerrainInfo* const info = scene.Subsystem().FindInfo(OpsTerrainGuid());
        if (info == nullptr) {
            CHECK(info != nullptr);
            return 0;
        }

        auto patches = TerrainPatchSet::Collect(GetWorld(), *info);
        CHECK(patches);
        return patches ? patches.Value().PatchCount() : 0;
    }

    OpsScene& scene;
    Guid layer;
    Transform frame;
};

// component에 적힌 패치 행의 사본이다.
inline Array<TerrainAppliedPatch> PatchRowsOf(PatchPlacer& patches,
                                              ObjectHandle component) noexcept {
    Array<TerrainAppliedPatch> rows(TerrainAllocator());
    CHECK(
        patches.GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData() != nullptr);
            CHECK(value.EditData()->Validate());
            REQUIRE(rows.TryAppend(value.EditData()->merged.patches.View()));
        }));
    return rows;
}

inline void SetPatchRows(PatchPlacer& patches, ObjectHandle component,
                         Span<const TerrainAppliedPatch> rows) noexcept {
    CHECK(
        patches.GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.EditData() != nullptr);
            value.EditData()->merged.patches.Clear();
            REQUIRE(value.EditData()->merged.patches.TryAppend(rows));
        }));
}

struct PatchSceneStorage {
    explicit PatchSceneStorage(bool painted) noexcept : owned(OpsLayerCount, painted, true) {
    }

    OpsScene owned;
};

// 지형과 패치 layer까지 만든 장면이다.
struct PatchScene : PatchSceneStorage, PatchPlacer {
    explicit PatchScene(bool painted = false) noexcept
        : PatchSceneStorage(painted), PatchPlacer(owned), ready(Prepare()) {
    }

    bool ready = false;
};

} // namespace rocks::test::terrain_edit_layer_ops
#endif // ROCKS_WITH_EDITOR_DATA
