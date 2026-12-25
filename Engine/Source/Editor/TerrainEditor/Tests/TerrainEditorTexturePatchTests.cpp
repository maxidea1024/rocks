// 에디터의 텍스처 패치 시험이다(Docs/Design/Terrain 15.5절, 15.7절 — 에디터 데이터 빌드): 에셋
// 풀기와 쥐기, 다시 가져온 텍스처의 다시 병합, 읽지 못한 텍스처, 부호화를 고른 편집의 undo.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <TerrainEditor/TerrainEditorPatchImages.h>
#include <TestSupport/Test.h>

#include "../../../Developer/TerrainTools/Tests/TerrainGroupTestSupport.h"
#include "../../../Developer/TerrainTools/Tests/TerrainTexturePatchTestSupport.h"
#include "TerrainEditorServiceTestSupport.h"

namespace rocks::test::terrain_editor::texture_patch_tests_file {

using namespace service_support;
using namespace terrain_edit_layer_ops;

namespace {

constexpr StringView PatchTexturePath = "/Game/Terrain/PatchHeight";
constexpr AssetId PatchTextureId{Guid{0x7061746368746578ull, 1}};
constexpr IntVec2 PatchTextureSize{2, 1};
constexpr int32 PatchCenter = 20;

bool PatchValueNear(float left, float right) noexcept {
    return math::Abs(left - right) <= 1.0e-4f;
}

// 텍스처로 높이를 정한 패치가 있는 열린 레벨이다. 병합이 끝나 있다.
struct TexturePatchLevel {
    explicit TexturePatchLevel(AssetEnv& env) noexcept : setup(env) {
    }

    bool Start(AssetEnv& env, uint8 value) noexcept {
        const uint8 values[] = {value, value};
        if (!setup.Start(env, false) ||
            !setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None) ||
            !setup.MakeLayerInfo(ServiceRockPath, OpsRock, TerrainLayerBlendMethod::None) ||
            !setup.MakeTexture(PatchTexturePath, PatchTextureId, PatchTextureSize, values,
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

} // namespace

// channel마다 선형 값을 준다. 회색은 세 색이 같고 없는 alpha는 1이다. 내용이 그대로면 쥔 값을 다시
// 주고, 바뀌면 해시가 달라져 다시 푼다. 텍스처가 아니거나 없는 에셋은 오류다.
TEST(TerrainEditor_PatchImagesReadAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    REQUIRE(setup.MakeLayerInfo(ServiceGrassPath, OpsGrass, TerrainLayerBlendMethod::None));
    const uint8 texels[] = {51, 102, 153, 204, 255, 0, 128, 64};
    REQUIRE(setup.MakeTexture(PatchTexturePath, PatchTextureId, PatchTextureSize, texels,
                              TextureSourceFormat::RGBA8));
    REQUIRE(setup.OpenLevel());
    TerrainEditorPatchImages images(setup.services);
    CHECK(images.Describe(OpsGrass).Error() == ErrorCode::InvalidArgument);
    CHECK(images.Find(OpsSand, TerrainPatchImageChannel::Red).Error() == ErrorCode::NotFound);
    auto described = images.Describe(PatchTextureId);
    REQUIRE(described);
    CHECK(described.Value().size == PatchTextureSize);
    CHECK(described.Value().state != ContentHash{});
    CHECK(images.CachedCount() == 0);

    struct Case {
        TerrainPatchImageChannel channel;
        float first;
        float second;
    };

    const auto check = [&](Span<const Case> cases) noexcept {
        for (const Case& wanted : cases) {
            auto image = images.Find(PatchTextureId, wanted.channel);
            REQUIRE(image);
            CHECK(image.Value()->size == PatchTextureSize);
            REQUIRE(image.Value()->values.Size() == 2);
            CHECK(PatchValueNear(image.Value()->values[0], wanted.first));
            CHECK(PatchValueNear(image.Value()->values[1], wanted.second));
        }
    };
    const float luminance[] = {
        LinearColor(51.0f / 255.0f, 102.0f / 255.0f, 153.0f / 255.0f, 1.0f).Luminance(),
        LinearColor(1.0f, 0.0f, 128.0f / 255.0f, 1.0f).Luminance()};
    const Case colors[] = {
        {TerrainPatchImageChannel::Red, 51.0f / 255.0f, 1.0f},
        {TerrainPatchImageChannel::Green, 102.0f / 255.0f, 0.0f},
        {TerrainPatchImageChannel::Blue, 153.0f / 255.0f, 128.0f / 255.0f},
        {TerrainPatchImageChannel::Alpha, 204.0f / 255.0f, 64.0f / 255.0f},
        {TerrainPatchImageChannel::Luminance, luminance[0], luminance[1]},
        {TerrainPatchImageChannel::PackedHeight, 51.0f * 256.0f + 102.0f, 255.0f * 256.0f},
    };
    check(colors);
    CHECK(images.CachedCount() == 6);
    auto first = images.Find(PatchTextureId, TerrainPatchImageChannel::Red);
    auto again = images.Find(PatchTextureId, TerrainPatchImageChannel::Red);
    REQUIRE(first && again);
    CHECK(first.Value().Get() == again.Value().Get());
    const uint64 serial = images.Serial();
    images.PackagesChanged();
    CHECK(images.Serial() != serial);
    again = images.Find(PatchTextureId, TerrainPatchImageChannel::Red);
    REQUIRE(again);
    CHECK(first.Value().Get() == again.Value().Get());

    const uint8 grays[] = {51, 102, 153, 204};
    REQUIRE(setup.WriteTexture(PatchTextureId, PatchTextureSize, grays, TextureSourceFormat::GA8));
    auto changed = images.Describe(PatchTextureId);
    REQUIRE(changed);
    CHECK(changed.Value().state != described.Value().state);
    const Case grayAlpha[] = {
        {TerrainPatchImageChannel::Red, 51.0f / 255.0f, 153.0f / 255.0f},
        {TerrainPatchImageChannel::Blue, 51.0f / 255.0f, 153.0f / 255.0f},
        {TerrainPatchImageChannel::Luminance, 51.0f / 255.0f, 153.0f / 255.0f},
        {TerrainPatchImageChannel::Alpha, 102.0f / 255.0f, 204.0f / 255.0f},
    };
    check(grayAlpha);
    CHECK(images.Find(PatchTextureId, TerrainPatchImageChannel::PackedHeight).Error() ==
          ErrorCode::Unsupported);
    // 앞에 받은 값은 그대로다.
    CHECK(PatchValueNear(first.Value()->values[1], 1.0f));

    // 같은 byte도 감마가 다르면 다른 상태다.
    const uint8 half[] = {188, 188};
    REQUIRE(setup.WriteTexture(PatchTextureId, PatchTextureSize, half, TextureSourceFormat::G8));
    auto linear = images.Describe(PatchTextureId);
    REQUIRE(
        setup.WriteTexture(PatchTextureId, PatchTextureSize, half, TextureSourceFormat::G8, true));
    auto srgb = images.Describe(PatchTextureId);
    REQUIRE(linear && srgb);
    CHECK(linear.Value().state != srgb.Value().state);
    auto decoded = images.Find(PatchTextureId, TerrainPatchImageChannel::Green);
    REQUIRE(decoded);
    CHECK(math::Abs(decoded.Value()->values[0] - 0.5f) < 0.01f);
    const Case alpha[] = {{TerrainPatchImageChannel::Alpha, 1.0f, 1.0f}};
    check(alpha);
    images.Clear();
    CHECK(images.CachedCount() == 0);
    CHECK(setup.EditorErrors() == 0);
}

// 서비스가 패치의 텍스처를 읽어 병합하고, 텍스처를 다시 가져오면 다음 Tick에 다시 병합한다. 저장할
// 레벨로도 표시한다. 다른 에셋의 바뀜은 아무것도 하지 않는다.
TEST(TerrainEditor_TexturePatchFollowsReimport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    CHECK(scene.HasHeight(204));
    REQUIRE(scene.setup.level.SaveSettled());
    CHECK(!scene.setup.LevelDirty());
    const auto notify = [&](const AssetId& package) noexcept {
        scene.setup.services.NotifyPackagesChanged(Span<const AssetId>(&package, 1));
        scene.setup.services.Tick();
    };
    notify(OpsSand);
    CHECK(scene.HasHeight(204) && !scene.setup.LevelDirty());

    const uint8 values[] = {51, 51};
    REQUIRE(scene.setup.WriteTexture(PatchTextureId, PatchTextureSize, values,
                                     TextureSourceFormat::G8));
    notify(PatchTextureId);
    CHECK(!scene.setup.HasMerge());
    CHECK(scene.HasHeight(51));
    CHECK(scene.setup.LevelDirty());
    CHECK(scene.setup.EditorErrors() == 0);
}

// 텍스처를 바꿔 읽을 수 없게 되면 병합한 모양을 그대로 두고 한 번 알린다. 다시 읽히면 따라간다.
TEST(TerrainEditor_TexturePatchKeepsUnreadable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    const auto use = [&](const AssetId& texture) noexcept {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(scene.setup.GetWorld().With<TerrainTexturePatch>(
            scene.patch, [&](TerrainTexturePatch& value) noexcept {
                CHECK(value.SetHeightTexture(PatchTextureRef(texture)));
            }));
    };
    const uint32 warnings = scene.setup.EditorWarnings();
    use(OpsRock);
    scene.setup.services.Tick();
    CHECK(scene.HasHeight(204));
    CHECK(scene.setup.EditorWarnings() == warnings + 1);
    // 다른 값이 바뀌어 다시 견주어도 되풀이하지 않는다.
    {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(scene.setup.GetWorld().With<TerrainTexturePatch>(
            scene.patch,
            [](TerrainTexturePatch& value) noexcept { CHECK(value.SetFalloff(1.0f)); }));
    }

    scene.setup.services.Tick();
    CHECK(scene.setup.EditorWarnings() == warnings + 1);
    use(PatchTextureId);
    scene.setup.services.Tick();
    CHECK(scene.HasHeight(204) && !scene.setup.HasMerge());
}

// 부호화를 고르면 두 값이 함께 바뀌고 undo와 redo가 셋을 같이 되돌린다. 땅도 따라간다.
TEST(TerrainEditor_TexturePatchEncodingUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    editor::TransactionHistory& history = scene.setup.History();
    const auto has = [&](TerrainPatchHeightEncoding encoding, double zero, double scale) noexcept {
        bool isSame = false;
        CHECK(scene.setup.GetWorld().With<TerrainTexturePatch>(
            scene.patch, [&](TerrainTexturePatch& value) noexcept {
                isSame = value.HeightEncoding() == encoding && value.ZeroInEncoding() == zero &&
                         value.WorldSpaceScale() == scale;
            }));
        return isSame;
    };
    const auto isBefore = [&]() noexcept {
        scene.setup.services.Tick();
        return scene.HasHeight(204) &&
               has(TerrainPatchHeightEncoding::ZeroToOne, TerrainTexturePatch::DefaultZeroToOneZero,
                   TerrainTexturePatch::DefaultZeroToOneScale);
    };
    // 값 0.8이 0.8 cm이므로 한 칸 남짓이다.
    const auto isAfter = [&]() noexcept {
        scene.setup.services.Tick();
        return math::Abs(scene.Height() - TerrainHeightCodec::DefaultHeight) <= 2 &&
               has(TerrainPatchHeightEncoding::WorldUnits, 0.0, 1.0);
    };
    CHECK(isBefore());
    {
        editor::TransactionScope scope(history, "Edit Patch");
        SystemAllocator allocator;
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainPatchHeightEncoding>::Id();
        value.signedInteger = static_cast<int64>(TerrainPatchHeightEncoding::WorldUnits);
        CHECK(terrain_group::GroupEditField(scene.setup.GetWorld(),
                                            ObjectTypeIdOf<TerrainTexturePatch>(), scene.patch,
                                            "heightEncoding", value));
    }

    CHECK(isAfter());
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(isBefore());
        REQUIRE(history.Redo());
        CHECK(isAfter());
    }
}

} // namespace rocks::test::terrain_editor::texture_patch_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
