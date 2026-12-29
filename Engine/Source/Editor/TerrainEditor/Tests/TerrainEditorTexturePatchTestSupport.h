#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainGroupTestSupport.h"
#include "../../../Developer/TerrainTools/Tests/TerrainTexturePatchTestSupport.h"
#include "TerrainEditorServiceTestSupport.h"

// 텍스처로 높이를 정한 패치가 있는 열린 레벨이다(Docs/Design/Terrain 15.5·17.10절의 시험).
namespace rocks::test::terrain_editor::texture_patch_support {

using namespace service_support;
using namespace terrain_edit_layer_ops;

inline constexpr StringView PatchTexturePath = "/Game/Terrain/PatchHeight";
inline constexpr AssetId PatchTextureId{Guid{0x7061746368746578ull, 1}};
inline constexpr IntVec2 PatchTextureSize{2, 1};
// 레벨의 패치가 쓰는 텍스처다. 한 줄짜리는 테두리를 빼면 남는 자리가 없다.
inline constexpr IntVec2 PatchLevelSize{2, 2};
inline constexpr int32 PatchCenter = 20;

inline bool PatchValueNear(float left, float right) noexcept {
    return math::Abs(left - right) <= 1.0e-4f;
}

// 텍스처로 높이를 정한 패치가 있는 열린 레벨이다. 병합이 끝나 있다.
struct TexturePatchLevel {
    explicit TexturePatchLevel(AssetEnv& env) noexcept : setup(env) {
    }

    bool Start(AssetEnv& env, uint8 value) noexcept {
        const uint8 values[] = {value, value, value, value};
        if (!setup.Start(env, false) ||
            !setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None) ||
            !setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None) ||
            !setup.MakeTexture(PatchTexturePath, PatchTextureId, PatchLevelSize, values,
                               TextureSourceFormat::G8) ||
            !setup.Register() || !setup.OpenLevel()) {
            return false;
        }

        {
            auto unrecorded = setup.History().BeginUnrecorded();
            if (!unrecorded || !setup.SpawnTerrain(false) || !AddPatch()) {
                return false;
            }
        }

        setup.services.Tick();
        return !setup.HasMerge();
    }

    bool AddPatch() noexcept {
        World& world = setup.GetWorld();
        TerrainDiscardChangeSink sink;
        TerrainSettings settings(TerrainAllocator());
        auto layer =
            CreateTerrainEditLayer(world, setup.spawned.owner, ObjectTypeIdOf<TerrainPatchLayer>(),
                                   Name{}, settings, sink);
        SpawnParams params;
        params.level = setup.level.levels->Level();
        auto actor = world.SpawnActor<Actor>(params);
        auto owner = world.MakeEntityRef(TerrainAllocator(), setup.spawned.owner);
        auto added = actor ? world.AddComponent<TerrainTexturePatch>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        const auto frame = setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
        if (!layer || !owner || !added || !frame) {
            return false;
        }

        patch = added.Value();
        return world
            .With<TerrainTexturePatch>(
                patch,
                [&](TerrainTexturePatch& value) noexcept {
                    CHECK(value.SetRelativeLocation(
                        frame->TransformPoint(Vec3d(PatchCenter, PatchCenter, 0.0))));
                    CHECK(value.SetUnscaledCoverage(
                        Vec2d(PatchImageSpan * frame->scale.x, PatchImageSpan * frame->scale.y)));
                    UsePatchHeights(value, PatchTextureId);
                    CHECK(value.SetHeightEncoding(TerrainPatchHeightEncoding::ZeroToOne));
                    CHECK(value.SetZeroHeightMeaning(TerrainPatchZeroHeight::TerrainZ));
                    CHECK(value.SetTerrain(owner.Value()));
                    CHECK(value.SetEditLayer(layer.Value()));
                })
            .IsOk();
    }

    // 패치 가운데 정점의 병합 높이다.
    int32 Height() noexcept {
        int32 height = -1;
        CHECK(setup.GetWorld().With<TerrainComponent>(
            setup.spawned.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                const Array<uint16>& heights = value.EditData()->merged.heights;
                REQUIRE(heights.Size() == OpsVertices);
                height = heights[static_cast<usize>(PatchCenter) * OpsSide + PatchCenter];
            }));
        return height;
    }

    // 텍스처의 값 value가 뜻하는 높이다.
    int32 Wanted(uint8 value) noexcept {
        const auto frame = setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
        CHECK(frame);
        const double height = (value / 255.0 - TerrainTexturePatch::DefaultZeroToOneZero) *
                              TerrainTexturePatch::DefaultZeroToOneScale;
        return frame ? math::RoundToInt32(TerrainHeightCodec::DefaultHeight +
                                          height / frame->scale.z *
                                              TerrainHeightCodec::InverseHeightScale)
                     : -1;
    }

    bool HasHeight(uint8 value) noexcept {
        return math::Abs(Height() - Wanted(value)) <= 1;
    }

    ServiceTerrainScene setup;
    ObjectHandle patch{};
};

} // namespace rocks::test::terrain_editor::texture_patch_support

#endif // ROCKS_WITH_EDITOR_DATA
