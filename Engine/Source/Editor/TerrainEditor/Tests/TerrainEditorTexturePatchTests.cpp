// 에디터의 텍스처 패치 시험이다(Docs/Design/Terrain 15.5절, 15.7절 — 에디터 데이터 빌드): 에셋
// 풀기와 쥐기, 다시 가져온 텍스처의 다시 병합, 읽지 못한 텍스처, 부호화를 고른 편집의 undo.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPatchImages.h>
#include <TerrainTools/Patch/TerrainTexturePatchOps.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>

#include "TerrainEditorTexturePatchTestSupport.h"

namespace rocks::test::terrain_editor::texture_patch_tests_file {

using namespace service_support;
using namespace terrain_edit_layer_ops;
using namespace texture_patch_support;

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

// 한도를 넘으면 오래 쓰지 않은 것부터 놓고, 넘겨준 값은 그대로 산다. 풀지 못한 것은 한 번만
// 알리고, 내용이 바뀌면 다시 푼다.
TEST(TerrainEditor_PatchImagesForgetTheOldest) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceTerrainScene setup(env);
    REQUIRE(setup.Start(env, false));
    const uint8 texels[] = {51, 102, 153, 204, 255, 0, 128, 64};
    REQUIRE(setup.MakeTexture(PatchTexturePath, PatchTextureId, PatchTextureSize, texels,
                              TextureSourceFormat::RGBA8));
    REQUIRE(setup.OpenLevel());
    constexpr usize ImageBytes = 2 * sizeof(float);
    TerrainEditorPatchImages images(setup.services, ImageBytes * 2);
    const auto find = [&](TerrainPatchImageChannel channel) noexcept {
        auto image = images.Find(PatchTextureId, channel);
        CHECK(image);
        return image ? image.Value() : SharedPtr<const TerrainPatchImage>{};
    };
    const SharedPtr<const TerrainPatchImage> red = find(TerrainPatchImageChannel::Red);
    const SharedPtr<const TerrainPatchImage> green = find(TerrainPatchImageChannel::Green);
    CHECK(find(TerrainPatchImageChannel::Red).Get() == red.Get());
    // 초록이 가장 오래되었다.
    CHECK(find(TerrainPatchImageChannel::Blue));
    CHECK(images.CachedCount() == 2);
    CHECK(find(TerrainPatchImageChannel::Red).Get() == red.Get());
    CHECK(find(TerrainPatchImageChannel::Green).Get() != green.Get());
    CHECK(green && PatchValueNear(green->values[0], 102.0f / 255.0f));
    // 하나가 한도보다 커도 방금 쓴 것은 남는다.
    TerrainEditorPatchImages small(setup.services, 1);
    CHECK(small.Find(PatchTextureId, TerrainPatchImageChannel::Red));
    CHECK(small.CachedCount() == 1);

    const uint8 grays[] = {51, 102};
    REQUIRE(setup.WriteTexture(PatchTextureId, PatchTextureSize, grays, TextureSourceFormat::G8));
    images.PackagesChanged();
    const auto packed = [&]() noexcept {
        return images.Find(PatchTextureId, TerrainPatchImageChannel::PackedHeight);
    };
    CHECK(packed().Error() == ErrorCode::Unsupported);
    CHECK(images.ShouldReport(PatchTextureId) && !images.ShouldReport(PatchTextureId));
    CHECK(images.ShouldReport(OpsRock));
    REQUIRE(
        setup.WriteTexture(PatchTextureId, PatchTextureSize, texels, TextureSourceFormat::RGBA8));
    CHECK(packed());
    CHECK(images.ShouldReport(PatchTextureId) && !images.ShouldReport(PatchTextureId));
    images.PackagesChanged();
    CHECK(images.ShouldReport(PatchTextureId));

    // 다른 내용도 같은 까닭으로 풀지 못하면 다시 알리지 않는다. 다른 channel이 풀려도 그렇다.
    const uint8 others[] = {1, 2};
    for (const Span<const uint8> values : {Span<const uint8>(grays), Span<const uint8>(others)}) {
        REQUIRE(
            setup.WriteTexture(PatchTextureId, PatchTextureSize, values, TextureSourceFormat::G8));
        CHECK(find(TerrainPatchImageChannel::Red));
        CHECK(packed().Error() == ErrorCode::Unsupported);
        CHECK(images.ShouldReport(PatchTextureId) == (values.Data() == grays));
    }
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

    const uint8 values[] = {51, 51, 51, 51};
    REQUIRE(
        scene.setup.WriteTexture(PatchTextureId, PatchLevelSize, values, TextureSourceFormat::G8));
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

// 물을 수 있지만 풀지 못하는 텍스처(G8을 NativePackedHeight로 읽음)의 패치는 앞의 모양을 두고 한 번
// 알린다. 레벨을 더럽히지도, 병합을 예약하지도 않는다. 다른 까닭으로 병합하면 예약만 남고 실패가
// 아니며, 읽을 수 있게 하면 마저 병합한다.
TEST(TerrainEditor_TexturePatchKeepsUndecodable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    REQUIRE(scene.setup.level.SaveSettled());
    const auto write = [&](auto&& change) noexcept {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(scene.setup.GetWorld().With<TerrainTexturePatch>(scene.patch, change));
    };
    const auto countWarnings = [&]() noexcept {
        return usize{scene.setup.EditorWarnings()} + scene.setup.logs.ToolWarnings();
    };
    const usize warnings = countWarnings();
    write([](TerrainTexturePatch& value) noexcept {
        CHECK(value.SetHeightEncoding(TerrainPatchHeightEncoding::NativePackedHeight));
    });
    scene.setup.services.Tick();
    CHECK(scene.HasHeight(204) && !scene.setup.HasMerge() && !scene.setup.LevelDirty());
    CHECK(countWarnings() == warnings + 1);
    for (const float falloff : {1.0f, 2.0f}) {
        write([&](TerrainTexturePatch& value) noexcept { CHECK(value.SetFalloff(falloff)); });
        scene.setup.services.Tick();
    }

    CHECK(!scene.setup.HasMerge() && !scene.setup.LevelDirty());
    CHECK(countWarnings() == warnings + 1);

    TerrainEditorMerge* const merge = scene.setup.service.Find(scene.setup.GetWorld());
    REQUIRE(merge != nullptr);
    for (int32 round = 0; round < 2; ++round) {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.setup.Subsystem().RequestFullMerge(OpsTerrainGuid(),
                                                         TerrainMergeKind::Heightmap));
        CHECK(merge->ProcessPending());
        CHECK(scene.setup.HasMerge());
    }

    CHECK(scene.HasHeight(204));
    CHECK(countWarnings() == warnings + 1);
    CHECK(scene.setup.EditorErrors() == 0);
    write([](TerrainTexturePatch& value) noexcept {
        CHECK(value.SetHeightEncoding(TerrainPatchHeightEncoding::ZeroToOne));
        CHECK(value.SetFalloff(0.0f));
    });
    scene.setup.services.Tick();
    CHECK(scene.HasHeight(204) && !scene.setup.HasMerge());
}

// weight 패치가 쓰는 칠 layer를 지형에 더하면 곧바로 칠해지고, 빼면 없어진다.
TEST(TerrainEditor_TexturePatchFollowsPaintLayers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 255));
    REQUIRE(
        scene.setup.MakeLayerInfo("/Game/Terrain/LI_Snow", OpsSand, TerrainLayerBlendMethod::None));
    auto snow = scene.setup.names.TryIntern("Snow");
    REQUIRE(snow);
    World& world = scene.setup.GetWorld();
    {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(world.With<TerrainTexturePatch>(scene.patch, [&](TerrainTexturePatch& value) {
            TerrainWeightPatch made(TerrainAllocator());
            made.layerName = snow.Value();
            made.source = TerrainPatchSourceKind::TextureAsset;
            made.texture = PatchTextureRef(PatchTextureId);
            Array<TerrainWeightPatch> list(TerrainAllocator());
            REQUIRE(list.TryPushBack(Move(made)));
            CHECK(value.SetWeightPatches(list));
        }));
    }

    const auto hasSnow = [&]() noexcept {
        scene.setup.services.Tick();
        bool found = false;
        CHECK(world.With<TerrainComponent>(
            scene.setup.spawned.component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                for (const TerrainMergedWeights& weights : value.EditData()->merged.weights) {
                    found = found || weights.layerInfo == OpsSand;
                }
            }));
        return found;
    };
    CHECK(!hasSnow());
    {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        const TerrainCreateTargetLayer added[] = {{snow.Value(), OpsSand}};
        REQUIRE(AddTerrainTargetLayers(world, scene.setup.spawned.owner, added));
    }

    CHECK(hasSnow());
    CHECK(!scene.setup.HasMerge());
    {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        TerrainDiscardChangeSink sink;
        REQUIRE(RemoveTerrainTargetLayer(world, scene.setup.spawned.owner, snow.Value(), sink));
    }

    CHECK(!hasSnow());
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
    // 값 0.8이 0.8 cm다.
    const auto frame = scene.setup.Subsystem().TerrainToWorld(OpsTerrainGuid());
    REQUIRE(frame);
    const int32 centimeters = math::RoundToInt32(
        TerrainHeightCodec::DefaultHeight +
        0.8 / frame->scale.z * static_cast<double>(TerrainHeightCodec::InverseHeightScale));
    const auto isAfter = [&]() noexcept {
        scene.setup.services.Tick();
        return math::Abs(scene.Height() - centimeters) <= 1 &&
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

// 사람이 소스를 Internal로 고르거나 땅을 담거나 칸에 맞춘 것은 undo 한 번으로 돌아가고 redo가 다시
// 한다. 데이터는 필드를 따라온다.
TEST(TerrainEditor_TexturePatchDataUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    World& world = scene.setup.GetWorld();
    editor::TransactionHistory& history = scene.setup.History();
    OpsPaintTable paintLayers;

    struct State {
        bool operator==(const State&) const noexcept = default;

        TerrainPatchSourceKind source = TerrainPatchSourceKind::None;
        AssetId texture;
        Guid data;
        bool hasData = false;
        usize weightCount = 0;
        Vec2d coverage;
        Vec3d location;
        int32 height = 0;
    };

    const auto read = [&]() noexcept {
        scene.setup.services.Tick();
        CHECK(!scene.setup.HasMerge());
        State state;
        state.height = scene.Height();
        CHECK(
            world.With<TerrainTexturePatch>(scene.patch, [&](TerrainTexturePatch& patch) noexcept {
                state.source = patch.HeightSource();
                state.texture = patch.HeightTexture().asset;
                state.data = patch.HeightData();
                state.hasData = static_cast<bool>(patch.FindData(patch.HeightData()));
                state.weightCount = patch.WeightPatches().Size();
                state.coverage = patch.UnscaledCoverage();
                state.location = patch.WorldLocation();
                for (const TerrainWeightPatch& weight : patch.WeightPatches()) {
                    CHECK(patch.FindData(weight.data));
                }
            }));
        return state;
    };
    // edit을 Transaction 하나로 하고 뒤의 상태를 last에 둔다.
    State last;
    const auto change = [&](auto&& edit) noexcept {
        const State before = read();
        {
            editor::TransactionScope scope(history, "Edit Patch Data");
            edit();
        }

        last = read();
        CHECK(!(before == last));
        for (uint32 round = 0; round < 2; ++round) {
            REQUIRE(history.Undo());
            CHECK(read() == before);
            REQUIRE(history.Redo());
            CHECK(read() == last);
        }
    };
    const auto choose = [&](TerrainPatchSourceKind source) noexcept {
        SystemAllocator allocator;
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainPatchSourceKind>::Id();
        value.signedInteger = static_cast<int64>(source);
        CHECK(terrain_group::GroupEditField(world, ObjectTypeIdOf<TerrainTexturePatch>(),
                                            scene.patch, "heightSource", value));
    };
    change([&]() noexcept { choose(TerrainPatchSourceKind::Internal); });
    CHECK(last.hasData && last.texture.IsNull() && scene.HasHeight(204));
    change([&]() noexcept { choose(TerrainPatchSourceKind::None); });
    CHECK(last.data == Guid{} && !scene.HasHeight(204));
    const int32 groundHeight = last.height;

    {
        // 맞출 것이 있게 기록 없이 어긋나게 둔다(직접 부른 setter는 undo 기록이 아니다).
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(world.With<TerrainTexturePatch>(scene.patch, [](TerrainTexturePatch& patch) noexcept {
            Transform place = patch.RelativeTransform();
            place.translation.x += 33.0;
            CHECK(patch.SetRelativeTransform(place));
            CHECK(patch.SetUnscaledCoverage(patch.UnscaledCoverage() + Vec2d(23.0, 23.0)));
        }));
    }

    change([&]() noexcept {
        const auto done = TerrainTexturePatchOps::SnapToTerrain(world, scene.patch);
        CHECK(done && done.Value() == TerrainTexturePatchRefusal::None);
    });
    change([&]() noexcept {
        const auto done =
            TerrainTexturePatchOps::ReinitializeHeight(world, scene.patch, paintLayers);
        CHECK(done && done.Value() == TerrainTexturePatchRefusal::None);
    });
    CHECK(last.hasData && last.height == groundHeight);
    change([&]() noexcept {
        const auto done =
            TerrainTexturePatchOps::ReinitializeWeights(world, scene.patch, paintLayers);
        CHECK(done && done.Value() == TerrainTexturePatchRefusal::None);
    });
    CHECK(last.weightCount == 2);
}

// 내부 데이터를 든 텍스처 패치의 컴포넌트만 복제해도 높이와 weight의 데이터가 함께 온다. 사본은
// 다른 패치라 데이터를 비워도 원래 패치의 것은 그대로다. undo 뒤의 redo가 데이터까지 되살린다.
TEST(TerrainEditor_TexturePatchDuplicateKeepsData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    World& world = scene.setup.GetWorld();
    editor::TransactionHistory& history = scene.setup.History();
    OpsPaintTable paintLayers;
    {
        editor::TransactionScope scope(history, "Edit Patch Data");
        SystemAllocator allocator;
        FieldValue value(allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<TerrainPatchSourceKind>::Id();
        value.signedInteger = static_cast<int64>(TerrainPatchSourceKind::Internal);
        CHECK(terrain_group::GroupEditField(world, ObjectTypeIdOf<TerrainTexturePatch>(),
                                            scene.patch, "heightSource", value));
        const auto stored =
            TerrainTexturePatchOps::ReinitializeWeights(world, scene.patch, paintLayers);
        CHECK(stored && stored.Value() == TerrainTexturePatchRefusal::None);
    }

    scene.setup.services.Tick();
    const int32 height = scene.Height();

    struct Held {
        bool operator==(const Held&) const noexcept = default;

        Guid heightData;
        Guid firstWeight;
        usize weightCount = 0;
        usize foundCount = 0;
        Guid layer;
        Vec2d coverage;
    };

    const auto read = [&](ObjectHandle patch, Guid& key) noexcept {
        Held held;
        CHECK(world.With<TerrainTexturePatch>(patch, [&](TerrainTexturePatch& value) noexcept {
            held.heightData = value.HeightData();
            held.foundCount = value.FindData(value.HeightData()) ? 1 : 0;
            held.weightCount = value.WeightPatches().Size();
            for (const TerrainWeightPatch& weight : value.WeightPatches()) {
                held.firstWeight = held.firstWeight == Guid{} ? weight.data : held.firstWeight;
                held.foundCount += value.FindData(weight.data) ? 1 : 0;
            }

            held.layer = value.EditLayer();
            held.coverage = value.UnscaledCoverage();
            auto made = value.PatchKey();
            CHECK(made);
            key = made ? made.Value() : Guid{};
        }));
        return held;
    };
    Guid key;
    const Held before = read(scene.patch, key);
    REQUIRE(before.weightCount == 2 && before.foundCount == 3);
    ObjectHandle copies[1];
    {
        const ObjectHandle sources[] = {scene.patch};
        editor::TransactionScope scope(history, "Duplicate Component");
        REQUIRE(editor::DuplicateComponentsRecorded(history, world, sources, copies));
    }

    scene.setup.services.Tick();
    CHECK(!scene.setup.HasMerge());
    Guid copyKey;
    CHECK(read(copies[0], copyKey) == before);
    CHECK(copyKey != Guid{} && copyKey != key);
    CHECK(scene.Height() == height);

    REQUIRE(history.Undo());
    scene.setup.services.Tick();
    REQUIRE(history.Redo());
    scene.setup.services.Tick();
    // 되살린 컴포넌트를 키로 다시 찾는다.
    ObjectHandle restored;
    Array<ObjectHandle> parts(TerrainAllocator());
    CHECK(world.With<Actor>(world.GetOwningActor(scene.patch), [&](Actor& actor) noexcept {
        CHECK(parts.TryAppend(actor.Components()));
    }));
    for (const ObjectHandle part : parts) {
        if (part != scene.patch &&
            world.With<TerrainTexturePatch>(part, [](TerrainTexturePatch&) noexcept {})) {
            restored = part;
        }
    }

    REQUIRE(!restored.IsNull());
    Guid restoredKey;
    CHECK(read(restored, restoredKey) == before);
    CHECK(restoredKey == copyKey);

    // 사본의 weight 소스를 비워도 원래 패치는 그대로다.
    {
        editor::TransactionScope scope(history, "Clear Copy");
        CHECK(world.With<TerrainTexturePatch>(restored, [](TerrainTexturePatch& patch) noexcept {
            return patch.SetWeightPatches(Array<TerrainWeightPatch>(TerrainAllocator()));
        }));
    }

    scene.setup.services.Tick();
    CHECK(read(scene.patch, key) == before);
}

// 저장한 레벨을 다시 열면 내부 데이터가 그대로고 다시 병합할 것이 없다.
TEST(TerrainEditor_TexturePatchDataReopen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TexturePatchLevel scene(env);
    REQUIRE(scene.Start(env, 204));
    Guid data;
    {
        auto unrecorded = scene.setup.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(scene.setup.GetWorld().With<TerrainTexturePatch>(
            scene.patch, [&](TerrainTexturePatch& patch) noexcept {
                CHECK(patch.SetHeightSource(TerrainPatchSourceKind::Internal));
                data = patch.HeightData();
            }));
    }

    scene.setup.services.Tick();
    CHECK(data != Guid{} && scene.HasHeight(204));
    REQUIRE(scene.setup.level.SaveSettled());
    REQUIRE(scene.setup.level.levels->Close() && scene.setup.OpenLevel());
    scene.setup.services.Tick();
    CHECK(!scene.setup.HasMerge() && !scene.setup.LevelDirty());

    World& world = scene.setup.GetWorld();
    usize found = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        Array<ObjectHandle> components(TerrainAllocator());
        CHECK(world.With<Actor>(actor, [&](Actor& value) noexcept {
            CHECK(components.TryAppend(value.Components()));
        }));
        for (const ObjectHandle component : components) {
            (void)world.With<TerrainTexturePatch>(
                component, [&](TerrainTexturePatch& patch) noexcept {
                    ++found;
                    CHECK(patch.HeightSource() == TerrainPatchSourceKind::Internal);
                    CHECK(patch.HeightData() == data);
                    const auto held = patch.FindData(data);
                    REQUIRE(held);
                    CHECK(held->Size() == PatchLevelSize && held->Heights().Size() == 4);
                });
        }
    });
    CHECK(found == 1);
    CHECK(scene.setup.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::texture_patch_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
