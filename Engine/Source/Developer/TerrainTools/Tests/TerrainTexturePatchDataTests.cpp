// 내부 데이터를 쓰는 텍스처 패치의 병합 시험이다(Docs/Design/Terrain 15.9절 — 에디터 데이터 빌드):
// 높이와 weight와 alpha, 에셋을 담은 뒤의 같은 땅, 없는 데이터.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Object/NativeEditData.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TestSupport/Test.h>

#include "TerrainTexturePatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::texture_patch_data_tests_file {

namespace {

// 네 texel이 모두 value인 데이터를 넣고 id를 준다.
template <typename T>
Guid PatchDataFlat(TerrainTexturePatch& patch, T value, Span<const uint8> alpha = {}) noexcept {
    Array<T> values(TerrainAllocator());
    Array<uint8> alphaValues(TerrainAllocator());
    CHECK(values.TryResize(4) && alphaValues.TryAppend(alpha));
    for (T& texel : values) {
        texel = value;
    }

    auto made = [&]() noexcept {
        if constexpr (sizeof(T) == sizeof(uint16)) {
            return TerrainPatchData::MakeHeights(TextureTwo, Move(values), Move(alphaValues));
        } else {
            return TerrainPatchData::MakeWeights(TextureTwo, Move(values), Move(alphaValues));
        }
    }();
    CHECK(made);
    auto id = made ? patch.AddData(made.Value()) : Result<Guid>::Failure(made.Error());
    CHECK(id);
    return id ? id.Value() : Guid{};
}

} // namespace

// 내부 높이는 heightmap 값이다: 부호화 필드를 쓰지 않고 높이 0의 뜻만 더한다. 담은 alpha는
// SourceTextureChannel일 때 쓴다.
TEST(TerrainTools_TexturePatchInternalHeights) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const uint8 half[] = {128, 128, 128, 128};
    const ObjectHandle placed = AddTexturePatch(
        scene.patches, TextureCenter, PatchLow, [&](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightData(PatchDataFlat<uint16>(patch, PatchHigh, half)));
            CHECK(patch.SetHeightEncoding(TerrainPatchHeightEncoding::ZeroToOne));
            CHECK(patch.SetZeroHeightMeaning(TerrainPatchZeroHeight::TerrainZ));
        });
    REQUIRE(!placed.IsNull());
    scene.Merge();
    CHECK(scene.HeightAt(20, 20) == PatchHigh && scene.HeightAt(5, 5) == scene.BaseAt(5, 5));

    CHECK(
        scene.GetWorld().With<TerrainTexturePatch>(placed, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetZeroHeightMeaning(TerrainPatchZeroHeight::PatchZ));
        }));
    scene.Merge();
    CHECK(TextureNearStep(scene.HeightAt(20, 20),
                          PatchHigh + PatchLow - TerrainHeightCodec::DefaultHeight));

    CHECK(
        scene.GetWorld().With<TerrainTexturePatch>(placed, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetZeroHeightMeaning(TerrainPatchZeroHeight::TerrainZ));
            TerrainPatchAlphaSettings alpha(TerrainAllocator());
            alpha.source = TerrainPatchAlphaSourceKind::SourceTextureChannel;
            // channel은 쓰지 않는다.
            alpha.channel = TerrainPatchTextureChannel::Green;
            CHECK(patch.SetHeightAlpha(alpha));
        }));
    scene.Merge();
    const double before = scene.BaseAt(20, 20);
    CHECK(TextureNearStep(scene.HeightAt(20, 20),
                          math::RoundToInt32(before + (PatchHigh - before) * 128.0 / 255.0)));

    // alpha를 담지 않은 데이터의 alpha는 1이다.
    CHECK(
        scene.GetWorld().With<TerrainTexturePatch>(placed, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightData(PatchDataFlat<uint16>(patch, PatchHigh)));
        }));
    scene.Merge();
    CHECK(scene.HeightAt(20, 20) == PatchHigh);
    CHECK(scene.images.describeCount == 0 && scene.images.findCount == 0);
    CHECK(scene.ops.logs.ToolErrors() == 0 && scene.ops.logs.ToolWarnings() == 0);
}

// 내부 weight와 따로 둔 내부 alpha를 섞는다. 칠 layer가 지형에 없으면 붙이기 검사가 알린다.
TEST(TerrainTools_TexturePatchInternalWeights) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const auto fill = [&](TerrainTexturePatch& patch, const char* name) noexcept {
        Array<TerrainWeightPatch> list(TerrainAllocator());
        TerrainWeightPatch made(TerrainAllocator());
        made.layerName = scene.Paint(name);
        made.source = TerrainPatchSourceKind::Internal;
        made.data = PatchDataFlat<uint8>(patch, 255);
        REQUIRE(list.TryPushBack(Move(made)));
        TerrainWeightPatch hole(TerrainAllocator());
        hole.editVisibility = true;
        hole.source = TerrainPatchSourceKind::Internal;
        hole.data = PatchDataFlat<uint8>(patch, 255);
        hole.overrideAlpha = true;
        hole.alpha.source = TerrainPatchAlphaSourceKind::Internal;
        hole.alpha.data = PatchDataFlat<uint8>(patch, 128);
        REQUIRE(list.TryPushBack(Move(hole)));
        CHECK(patch.SetWeightPatches(list));
    };
    const ObjectHandle placed =
        AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                        [&](TerrainTexturePatch& patch) noexcept { fill(patch, "Grass"); });
    REQUIRE(!placed.IsNull());
    scene.Merge();
    Array<uint8> grass(TerrainAllocator());
    scene.ReadWeights(OpsGrass, grass);
    const usize inside = static_cast<usize>(20) * PatchWidth + 20;
    CHECK(TextureNearStep(grass[inside], 255) && TextureNearStep(scene.holes[inside], 128));
    CHECK(OpsSameHeights(scene.base, scene.merged));

    CHECK(scene.GetWorld().With<TerrainTexturePatch>(
        placed, [&](TerrainTexturePatch& patch) noexcept { fill(patch, "Lava"); }));
    const auto problem = TerrainPatchBinding::Check(scene.GetWorld(), placed);
    CHECK(problem && problem.Value() == TerrainPatchProblem::PaintLayerMissing);
}

// 텍스처 에셋을 내부 데이터로 바꾸어도 땅이 그대로다. 에셋이 없어져도 병합된다.
TEST(TerrainTools_TexturePatchInternalKeepsTheGround) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float values[] = {-200.0f, 50.0f, 100.0f, 250.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    const ObjectHandle placed = AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                                                [](TerrainTexturePatch& patch) noexcept {
                                                    UsePatchHeights(patch);
                                                    CHECK(patch.SetFalloff(300.0f));
                                                });
    REQUIRE(!placed.IsNull());
    scene.Merge();
    const Array<uint16> wanted = Move(scene.merged);
    scene.merged = Array<uint16>(TerrainAllocator());
    CHECK(!OpsSameHeights(scene.base, wanted));
    CHECK(scene.ops.logs.Warnings() == 0);
    CHECK(
        scene.GetWorld().With<TerrainTexturePatch>(placed, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightSource(TerrainPatchSourceKind::Internal));
            CHECK(patch.HeightTexture().asset.IsNull());
        }));
    scene.images.describeError = ErrorCode::NotFound;
    scene.Merge();
    REQUIRE(scene.merged.Size() == wanted.Size());
    bool isSame = true;
    for (usize index = 0; index < wanted.Size(); ++index) {
        isSame = isSame && TextureNearStep(scene.merged[index], wanted[index]);
    }

    CHECK(isSame);
    CHECK(scene.ops.logs.Warnings() == 0);
}

// 지형이 담지 못하는 높이(scale.Z가 1이면 ±256 cm 밖)는 자르고 한 번 알린다.
TEST(TerrainTools_TexturePatchInternalClampsHeights) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const float values[] = {-300.0f, 100.0f, 200.0f, 400.0f};
    scene.images.Set(PatchHeightMap, TerrainPatchImageChannel::Red, TextureTwo, values);
    const ObjectHandle placed =
        AddTexturePatch(scene.patches, TextureCenter, PatchLow,
                        [](TerrainTexturePatch& patch) noexcept { UsePatchHeights(patch); });
    REQUIRE(!placed.IsNull());
    CHECK(
        scene.GetWorld().With<TerrainTexturePatch>(placed, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightSource(TerrainPatchSourceKind::Internal));
            const auto data = patch.FindData(patch.HeightData());
            REQUIRE(data && data->Heights().Size() == 4);
            CHECK(data->Heights()[0] == 0 && data->Heights()[1] == 32768 + 12800);
            CHECK(data->Heights()[2] == 32768 + 25600 && data->Heights()[3] == 65535);
        }));
    CHECK(scene.ops.logs.Warnings() == 1);
}

// 없는 데이터를 가리키면 읽지 못한 텍스처와 같다: 저장된 지형을 그대로 두고 한 번 알린다.
TEST(TerrainTools_TexturePatchInternalMissing) {
    TextureScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle placed = AddTexturePatch(
        scene.patches, TextureCenter, PatchLow, [](TerrainTexturePatch& patch) noexcept {
            CHECK(patch.SetHeightData(PatchDataFlat<uint16>(patch, PatchHigh)));
        });
    REQUIRE(!placed.IsNull());
    scene.Merge();
    const Array<uint16> wanted = Move(scene.merged);
    scene.merged = Array<uint16>(TerrainAllocator());
    // 프리팹처럼 데이터를 싣지 않은 채 필드만 남는다.
    CHECK(
        scene.GetWorld().With<TerrainTexturePatch>(placed, [](TerrainTexturePatch& patch) noexcept {
            NativeEditDataReader nothing{Span<const uint8>()};
            CHECK(patch.ReadNativeEditData(nothing));
            CHECK(!patch.FindData(patch.HeightData()));
        }));
    const usize warnings = scene.ops.logs.ToolWarnings();
    scene.Merge();
    CHECK(OpsSameHeights(wanted, scene.merged));
    CHECK(scene.ops.logs.ToolWarnings() == warnings + 1);
    scene.Collect([](TerrainPatchSet& set) noexcept {
        REQUIRE(set.PatchCount() == 1);
        CHECK(set.PatchAt(0).heightFailure == ErrorCode::NotFound);
    });
}

} // namespace rocks::test::terrain_edit_layer_ops::texture_patch_data_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
