// 텍스처 패치에 땅을 담는 조작의 시험이다(Docs/Design/Terrain 15.9절 — 에디터 데이터 빌드): 담은
// 뒤의 같은 땅, 앞선 패치와 위 layer, 높이 0의 뜻과 scale, weight와 구멍, 지형 밖, 칸에 맞추기,
// 거절.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <TerrainTools/Patch/TerrainTexturePatchOps.h>
#include <TestSupport/Test.h>

#include "TerrainTexturePatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::texture_patch_ops_tests_file {

namespace {

constexpr double SnapTolerance = 1.0e-6;

bool PatchOpsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= SnapTolerance;
}

// 조작의 결과가 wanted인지다.
bool PatchOpsIs(const Result<TerrainTexturePatchRefusal>& result,
                TerrainTexturePatchRefusal wanted) noexcept {
    return result && result.Value() == wanted;
}

// Grass와 Rock을 method로 섞는 칠 layer 값이다.
class PatchOpsBlends final : public TerrainPaintLayerSource {
public:
    explicit PatchOpsBlends(TerrainLayerBlendMethod method) noexcept : method_(method) {
    }

    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        OpsPaintTable plain;
        auto found = plain.Find(layerInfo, out);
        out.blendMethod = out.hole ? out.blendMethod : method_;
        return found;
    }

private:
    TerrainLayerBlendMethod method_;
};

// 땅의 높이를 정점마다 다르게 만든 장면이다. 두 칸에 걸친 경사와 언덕이다.
struct GroundScene : TextureScene {
    explicit GroundScene(const Transform* ground = nullptr) noexcept : TextureScene(ground) {
        if (!ready) {
            return;
        }

        Array<uint16> values(TerrainAllocator());
        REQUIRE(values.TryResize(PatchBothCount));
        for (int32 y = 0; y < OpsSide; ++y) {
            for (int32 x = 0; x < PatchWidth; ++x) {
                values[static_cast<usize>(y) * PatchWidth + static_cast<usize>(x)] =
                    static_cast<uint16>(32000 + x * 37 + y * 53 + (x * y) % 11);
            }
        }

        {
            TerrainDiscardChangeSink sink;
            auto edit = TerrainWorldEdit::Open(GetWorld(), OpsTerrainGuid(), sink);
            REQUIRE(edit);
            REQUIRE(edit.Value().Data().WriteHeights(edit.Value().LayerAt(0).state.layerGuid,
                                                     PatchBoth, values.View()));
        }

        patches.Merge(base, holes);
    }

    usize HoleCount() const noexcept {
        usize count = 0;
        for (const uint8 weight : holes) {
            count += weight != 0 ? 1 : 0;
        }

        return count;
    }

    // center에 폭 20칸인 텍스처 패치를 놓는다.
    ObjectHandle Add(const Vec2d& center) noexcept {
        return AddTexturePatch(patches, center, PatchHigh, [](TerrainTexturePatch&) noexcept {});
    }

    template <class Write>
    void Change(ObjectHandle patch, Write&& change) noexcept {
        CHECK(GetWorld().With<TerrainTexturePatch>(patch, change));
    }

    Result<TerrainTexturePatchRefusal> TakeHeight(ObjectHandle patch) noexcept {
        OpsPaintTable paintLayers;
        return TerrainTexturePatchOps::ReinitializeHeight(GetWorld(), patch, paintLayers);
    }

    // 정점마다 다른 weight를 표준 layer에 칠한다. first는 (0, 0)의 값이다.
    void PaintGround(const Guid& layer, const AssetId& paintLayer, int32 first, int32 alongX,
                     int32 alongY) noexcept {
        Array<uint8> values(TerrainAllocator());
        REQUIRE(values.TryResize(PatchBothCount));
        for (int32 y = 0; y < OpsSide; ++y) {
            for (int32 x = 0; x < PatchWidth; ++x) {
                values[static_cast<usize>(y) * PatchWidth + static_cast<usize>(x)] =
                    static_cast<uint8>(first + (x * alongX + y * alongY) % 40);
            }
        }

        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(GetWorld(), OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().Data().WriteWeights(layer, paintLayer, PatchBoth, values.View()));
    }

    Result<TerrainTexturePatchRefusal> TakeWeights(ObjectHandle patch) noexcept {
        OpsPaintTable paintLayers;
        return TerrainTexturePatchOps::ReinitializeWeights(GetWorld(), patch, paintLayers);
    }
};

} // namespace

// 정점에 맞은 패치에 높이를 담으면 땅이 그대로다. 두 component의 경계를 지나도 같다. 옮기면 그
// 조각이 옮겨진다.
TEST(TerrainTools_TexturePatchTakesTheHeights) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(Vec2d(OpsQuads, 20.0));
    REQUIRE(!placed.IsNull());
    for (const TerrainPatchZeroHeight meaning :
         {TerrainPatchZeroHeight::PatchZ, TerrainPatchZeroHeight::TerrainZ,
          TerrainPatchZeroHeight::WorldZero}) {
        scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetZeroHeightMeaning(meaning));
            CHECK(patch.SetBlendMode(TerrainPatchBlendMode::Additive));
        });
        CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
        scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.HeightSource() == TerrainPatchSourceKind::Internal);
            CHECK(patch.BlendMode() == TerrainPatchBlendMode::AlphaBlend);
            const auto data = patch.FindData(patch.HeightData());
            REQUIRE(data);
            CHECK(data->Size() == IntVec2(21, 21));
        });
        scene.Merge();
        CHECK(OpsSameHeights(scene.base, scene.merged));
    }

    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetRelativeLocation(
            scene.patches.frame.TransformPoint(Vec3d(OpsQuads + 5.0, 20.0, 0.0))));
    });
    scene.Merge();
    CHECK(scene.HeightAt(OpsQuads + 5, 20) == scene.BaseAt(OpsQuads, 20));
    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

// 앞선 패치와 아래 layer는 담기고, 뒤의 패치와 자기가 바꾼 높이는 담기지 않는다.
TEST(TerrainTools_TexturePatchTakesWhatLiesBelow) {
    GroundScene scene;
    REQUIRE(scene.ready);
    PatchPlan below;
    below.center = TextureCenter;
    below.priority = 10.0;
    REQUIRE(!scene.patches.Add(below).IsNull());
    scene.Merge();
    const int32 wanted = scene.HeightAt(20, 20);
    CHECK(TextureNearStep(wanted, PatchHigh));

    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    scene.Change(placed,
                 [](TerrainTexturePatch& patch) noexcept { CHECK(patch.SetPriority(20.0)); });
    PatchPlan above = below;
    above.priority = 30.0;
    above.height = PatchLow;
    REQUIRE(!scene.patches.Add(above).IsNull());
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    const auto centerOf = [&]() noexcept {
        int32 height = 0;
        scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
            const auto data = patch.FindData(patch.HeightData());
            REQUIRE(data);
            // 높이 0은 패치의 높이다.
            height = data->Heights()[10 * 21 + 10] + PatchHigh - TerrainHeightCodec::DefaultHeight;
        });
        return height;
    };
    CHECK(TextureNearStep(centerOf(), wanted));

    // 자기 결과가 이미 섞였어도 다시 담으면 같다.
    scene.Merge();
    CHECK(scene.HeightAt(20, 20) == PatchLow);
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    CHECK(TextureNearStep(centerOf(), wanted));
}

// 높이에 컴포넌트의 scale을 곱하면 나눠 담는다. heightmap에 들지 않으면 자르고 알린다.
TEST(TerrainTools_TexturePatchTakesScaledHeights) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    const auto scaleTo = [&](double z) noexcept {
        scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
            Transform place = patch.RelativeTransform();
            place.scale.z = z;
            CHECK(patch.SetRelativeTransform(place));
        });
    };
    scaleTo(0.5);
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    scene.Merge();
    CHECK(OpsSameHeights(scene.base, scene.merged));
    CHECK(scene.ops.logs.ToolWarnings() == 0);

    scaleTo(0.01);
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    CHECK(scene.ops.logs.ToolWarnings() == 1);
    scaleTo(0.0);
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::ZeroSize));
}

// 칠 layer마다 weight 패치가 생기고 땅이 그대로다. 구멍은 있을 때만 담는다. 텍스처 에셋을 쓰는 것은
// 그대로 두고 알린다.
TEST(TerrainTools_TexturePatchTakesTheWeights) {
    GroundScene scene;
    REQUIRE(scene.ready);
    PatchPlan hole;
    hole.center = Vec2d(15.0, 20.0);
    hole.radius = 3.0;
    hole.visibility = true;
    hole.priority = 1.0;
    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    CHECK(PatchOpsIs(scene.TakeWeights(placed), TerrainTexturePatchRefusal::None));
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        REQUIRE(patch.WeightPatches().Size() == 2);
        for (const TerrainWeightPatch& weight : patch.WeightPatches()) {
            CHECK(weight.source == TerrainPatchSourceKind::Internal && !weight.editVisibility);
            CHECK(!weight.overrideBlendMode && patch.FindData(weight.data));
        }
    });

    REQUIRE(!scene.patches.Add(hole).IsNull());
    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        Array<TerrainWeightPatch> list(TerrainAllocator());
        TerrainWeightPatch asset(TerrainAllocator());
        asset.layerName = scene.Paint("Grass");
        asset.source = TerrainPatchSourceKind::TextureAsset;
        REQUIRE(list.TryPushBack(Move(asset)));
        CHECK(patch.SetWeightPatches(list));
        CHECK(patch.SetWeightBlendMode(TerrainPatchBlendMode::Max));
    });
    scene.Merge();
    const Array<uint8> wantedHoles = Move(scene.holes);
    scene.holes = Array<uint8>(TerrainAllocator());
    const usize inside = static_cast<usize>(20) * PatchWidth + 15;
    CHECK(wantedHoles[inside] == 255);
    CHECK(scene.ops.logs.ToolWarnings() == 0);
    CHECK(PatchOpsIs(scene.TakeWeights(placed), TerrainTexturePatchRefusal::None));
    CHECK(scene.ops.logs.ToolWarnings() == 1);
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        REQUIRE(patch.WeightPatches().Size() == 3);
        CHECK(patch.WeightPatches()[0].source == TerrainPatchSourceKind::TextureAsset);
        CHECK(patch.WeightPatches()[1].source == TerrainPatchSourceKind::Internal);
        CHECK(patch.WeightPatches()[1].overrideBlendMode);
        CHECK(patch.WeightPatches()[1].blendMode == TerrainPatchBlendMode::AlphaBlend);
        CHECK(patch.WeightPatches()[2].editVisibility);
    });
    scene.Merge();
    REQUIRE(scene.holes.Size() == wantedHoles.Size());
    bool isSame = true;
    for (usize index = 0; index < wantedHoles.Size(); ++index) {
        isSame = isSame && scene.holes[index] == wantedHoles[index];
    }

    CHECK(isSame);
}

// 칠한 땅에 weight를 담아도 땅이 그대로다. 위에 edit layer가 더 섞이고, 섞는 방식이 정규화하거나
// 묶음을 나눠도 그렇다: 담는 값은 마지막 정규화 앞의 것이다.
TEST(TerrainTools_TexturePatchKeepsThePaintedGround) {
    for (const TerrainLayerBlendMethod method :
         {TerrainLayerBlendMethod::None, TerrainLayerBlendMethod::FinalWeightBlending,
          TerrainLayerBlendMethod::PremultipliedAlphaBlending}) {
        for (const bool hasAbove : {false, true}) {
            GroundScene scene;
            REQUIRE(scene.ready);
            PatchOpsBlends blends(method);
            scene.PaintGround(OpsLayerGuid(OpsBase), OpsGrass, 90, 3, 1);
            scene.PaintGround(OpsLayerGuid(OpsBase), OpsRock, 10, 1, 2);
            scene.PaintGround(OpsLayerGuid(OpsUpper), OpsRock, 20, 2, 3);
            if (hasAbove) {
                TerrainDiscardChangeSink sink;
                TerrainSettings settings(TerrainAllocator());
                const auto above = CreateTerrainEditLayer(scene.GetWorld(), scene.ops.owner,
                                                          ObjectTypeIdOf<TerrainStandardLayer>(),
                                                          Name{}, settings, sink);
                REQUIRE(above);
                scene.PaintGround(above.Value(), OpsRock, 60, 1, 1);
            }

            const auto merge = [&](Array<uint8>& grass, Array<uint8>& rock) noexcept {
                scene.patches.ProcessWith(TerrainMergeKind::Weightmap, blends);
                scene.ReadWeights(OpsGrass, grass);
                scene.ReadWeights(OpsRock, rock);
            };
            Array<uint8> grassBefore(TerrainAllocator());
            Array<uint8> rockBefore(TerrainAllocator());
            merge(grassBefore, rockBefore);
            const ObjectHandle placed = scene.Add(Vec2d(OpsQuads, 20.0));
            REQUIRE(!placed.IsNull());
            CHECK(PatchOpsIs(
                TerrainTexturePatchOps::ReinitializeWeights(scene.GetWorld(), placed, blends),
                TerrainTexturePatchRefusal::None));
            Array<uint8> grass(TerrainAllocator());
            Array<uint8> rock(TerrainAllocator());
            merge(grass, rock);
            usize wrong = 0;
            usize painted = 0;
            for (usize index = 0; index < PatchBothCount; ++index) {
                painted += grassBefore[index] != 0 && rockBefore[index] != 0 ? 1 : 0;
                wrong += TextureNearStep(grass[index], grassBefore[index]) &&
                                 TextureNearStep(rock[index], rockBefore[index])
                             ? 0
                             : 1;
            }

            CHECK(wrong == 0 && painted == PatchBothCount);
            CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
        }
    }
}

// 담았던 구멍은 땅에서 사라진 뒤에 다시 담으면 없어진다.
TEST(TerrainTools_TexturePatchForgetsTheOldHole) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(TextureCenter);
    PatchPlan hole;
    hole.radius = 3.0;
    hole.visibility = true;
    hole.priority = 1.0;
    const ObjectHandle below = scene.patches.Add(hole);
    REQUIRE(!placed.IsNull() && !below.IsNull());
    CHECK(PatchOpsIs(scene.TakeWeights(placed), TerrainTexturePatchRefusal::None));
    CHECK(scene.GetWorld().With<TerrainCircleHeightPatch>(
        below,
        [](TerrainCircleHeightPatch& patch) noexcept { CHECK(patch.SetPatchEnabled(false)); }));
    scene.Merge();
    CHECK(scene.HoleCount() > 0);
    CHECK(PatchOpsIs(scene.TakeWeights(placed), TerrainTexturePatchRefusal::None));
    scene.Merge();
    CHECK(scene.HoleCount() == 0);
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.WeightPatches().Size() == 3);
    });
    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

// 모든 weight 패치가 텍스처 에셋을 쓰면 아무것도 바꾸지 않는다: 패치 전체의 alpha도 그것들이
// 읽는다.
TEST(TerrainTools_TexturePatchKeepsTheSharedAlpha) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        Array<TerrainWeightPatch> list(TerrainAllocator());
        for (const char* const name : {"Grass", "Rock"}) {
            TerrainWeightPatch asset(TerrainAllocator());
            asset.layerName = scene.Paint(name);
            asset.source = TerrainPatchSourceKind::TextureAsset;
            REQUIRE(list.TryPushBack(Move(asset)));
        }

        TerrainPatchAlphaSettings alpha(TerrainAllocator());
        alpha.source = TerrainPatchAlphaSourceKind::SourceTextureChannel;
        CHECK(patch.SetWeightPatches(list) && patch.SetWeightAlpha(alpha));
    });
    CHECK(PatchOpsIs(scene.TakeWeights(placed), TerrainTexturePatchRefusal::NothingToStore));
    CHECK(scene.ops.logs.ToolWarnings() == 2);
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.WeightPatches().Size() == 2);
        CHECK(patch.WeightAlpha().source == TerrainPatchAlphaSourceKind::SourceTextureChannel);
    });
}

// 패치 높이가 heightmap 한 칸의 정수가 아니어도 땅이 그대로다. 소수부가 0.5거나 그 바로 옆이거나
// scale이 음수여도 같다.
TEST(TerrainTools_TexturePatchTakesHeightsBetweenSteps) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    const double step = scene.patches.frame.scale.z / TerrainHeightCodec::InverseHeightScale;
    for (const double steps : {10.25, 10.5, 10.4999999999, 3232.499, -0.5}) {
        for (const double scale : {1.0, 0.5, -1.0}) {
            scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
                Transform place = patch.RelativeTransform();
                place.translation.z = steps * step;
                place.scale.z = scale;
                CHECK(patch.SetRelativeTransform(place));
            });
            CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
            scene.Merge();
            CHECK(OpsSameHeights(scene.base, scene.merged));
        }
    }

    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

// 담을 수 있는 크기보다 많은 texel이 필요하면 줄이고 알린다. 거절한 것은 알리지 않는다.
TEST(TerrainTools_TexturePatchLimitsTheResolution) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    const double quad = scene.patches.frame.scale.x;
    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetUnscaledCoverage(Vec2d(20.0 * quad, 0.01 * quad)));
        CHECK(patch.SetResolutionMultiplier(250.0f));
        CHECK(patch.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::TextureAsset));
    CHECK(scene.ops.logs.ToolWarnings() == 0);
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetHeightSource(TerrainPatchSourceKind::None));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    CHECK(scene.ops.logs.ToolWarnings() == 1);
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        const auto data = patch.FindData(patch.HeightData());
        REQUIRE(data);
        // 0.01칸은 2.5칸으로 나뉘어 올림한 3에 1을 더한다.
        CHECK(data->Size() == IntVec2(TerrainPatchData::MaxSize, 4));
    });
}

// 지형 밖에 놓인 자리는 가장 가까운 변의 높이를 담고 알린다. 지형의 변에 딱 맞으면 알리지 않는다.
TEST(TerrainTools_TexturePatchTakesTheNearestEdge) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(Vec2d(OpsQuads * 2 - 10.0, 10.0));
    REQUIRE(!placed.IsNull());
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    CHECK(scene.ops.logs.ToolWarnings() == 0);
    scene.Merge();
    CHECK(OpsSameHeights(scene.base, scene.merged));

    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetRelativeLocation(
            scene.patches.frame.TransformPoint(Vec3d(OpsQuads * 2, 20.0, 0.0))));
        CHECK(patch.SetZeroHeightMeaning(TerrainPatchZeroHeight::TerrainZ));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    CHECK(scene.ops.logs.ToolWarnings() == 1);
    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        const auto data = patch.FindData(patch.HeightData());
        REQUIRE(data && data->Size() == IntVec2(21, 21));
        CHECK(data->Heights()[10 * 21 + 20] == scene.BaseAt(OpsQuads * 2, 20));
        CHECK(data->Heights()[10 * 21 + 5] == scene.BaseAt(OpsQuads * 2 - 5, 20));
    });
}

// yaw는 90°의 배수, 크기는 칸의 정수, 가운데는 정점이나 칸 가운데가 된다. 높이는 그대로다.
TEST(TerrainTools_TexturePatchSnapsToTheTerrain) {
    const Transform ground(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion(),
                           Vec3d(500.0, -300.0, 200.0), Vec3d(100.0, 50.0, 100.0));
    GroundScene scene(&ground);
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(Vec2d(20.3, 18.9));
    REQUIRE(!placed.IsNull());
    double height = 0.0;
    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        Transform place = patch.RelativeTransform();
        place.rotation = Rotator<double>(0.0, 112.0, 0.0).ToQuaternion();
        place.scale = Vec3d(2.0, 1.0, 1.0);
        CHECK(patch.SetRelativeTransform(place));
        // 90° 돌아가 X는 지형의 Y(50 cm 칸)를 덮는다: 520 cm는 10칸, 930 cm는 9칸이다.
        CHECK(patch.SetUnscaledCoverage(Vec2d(260.0, 930.0)));
        height = patch.WorldLocation().z;
    });
    CHECK(PatchOpsIs(TerrainTexturePatchOps::SnapToTerrain(scene.GetWorld(), placed),
                     TerrainTexturePatchRefusal::None));
    scene.Change(placed, [&](TerrainTexturePatch& patch) noexcept {
        CHECK(PatchOpsNear(patch.UnscaledCoverage().x, 250.0));
        CHECK(PatchOpsNear(patch.UnscaledCoverage().y, 900.0));
        const auto rotation = Rotator<double>::TryFromQuaternion(patch.WorldQuaternion());
        REQUIRE(rotation);
        CHECK(PatchOpsNear(rotation.Value().yaw, 120.0));
        const auto center = ground.TryInverseTransformPoint(patch.WorldLocation());
        REQUIRE(center);
        // 지형의 X는 9칸이라 칸 가운데, Y는 10칸이라 정점이다.
        CHECK(PatchOpsNear(center.Value().x, 20.5) && PatchOpsNear(center.Value().y, 19.0));
        CHECK(PatchOpsNear(patch.WorldLocation().z, height));
    });
    CHECK(scene.ops.logs.ToolErrors() == 0);
}

// 맞춘 패치에 담으면 돌아가 있어도 땅이 그대로다. 맞추지 않은 패치는 bilinear만큼 다르다.
TEST(TerrainTools_TexturePatchSnappedKeepsTheGround) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(Vec2d(30.4, 20.3));
    REQUIRE(!placed.IsNull());
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        Transform place = patch.RelativeTransform();
        place.rotation = Rotator<double>(0.0, -87.0, 0.0).ToQuaternion();
        CHECK(patch.SetRelativeTransform(place));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    scene.Merge();
    CHECK(!OpsSameHeights(scene.base, scene.merged));

    CHECK(PatchOpsIs(TerrainTexturePatchOps::SnapToTerrain(scene.GetWorld(), placed),
                     TerrainTexturePatchRefusal::None));
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::None));
    scene.Merge();
    CHECK(OpsSameHeights(scene.base, scene.merged));
    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

// 꺼진 패치, 붙지 않은 패치, 텍스처 에셋을 쓰는 높이, 크기가 0인 패치는 까닭을 주고 그대로 둔다.
TEST(TerrainTools_TexturePatchOpsRefuse) {
    GroundScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = scene.Add(TextureCenter);
    REQUIRE(!placed.IsNull());
    scene.Change(placed,
                 [](TerrainTexturePatch& patch) noexcept { CHECK(patch.SetPatchEnabled(false)); });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::Disabled));
    CHECK(PatchOpsIs(scene.TakeWeights(placed), TerrainTexturePatchRefusal::Disabled));
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetPatchEnabled(true) &&
              patch.SetHeightSource(TerrainPatchSourceKind::TextureAsset));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::TextureAsset));
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetHeightSource(TerrainPatchSourceKind::None));
        CHECK(patch.SetUnscaledCoverage(Vec2d(0.0, 100.0)));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::ZeroSize));
    CHECK(PatchOpsIs(TerrainTexturePatchOps::SnapToTerrain(scene.GetWorld(), placed),
                     TerrainTexturePatchRefusal::ZeroSize));
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.SetUnscaledCoverage(Vec2d(100.0, 100.0)));
        CHECK(patch.SetEditLayer(Guid{1, 2}));
    });
    CHECK(PatchOpsIs(scene.TakeHeight(placed), TerrainTexturePatchRefusal::NotBound));
    scene.Change(placed, [](TerrainTexturePatch& patch) noexcept {
        CHECK(patch.HeightData() == Guid{} && patch.WeightPatches().IsEmpty());
    });
    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::texture_patch_ops_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
