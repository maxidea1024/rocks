// 지형 component 쿠킹 시험이다(Docs/Design/Terrain 9.7.3절 TN12a2): 쿠킹한 렌더 데이터 = 에디터의
// 렌더 데이터(텍스처 나눠 쓰기를 뺀 값), subsection 넷과 weightmap 여러 장의 texel 값, 같은 입력에
// 같은 byte, 읽기 hook, 병합이 남은 component와 손상의 거부, 화면 없는 대상, 키와 이름 경고.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/CookedLevelData.h>
#include <Object/NativeEditData.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainModule.h>
#include <TerrainTools/Cook/TerrainComponentCook.h>
#include <TerrainTools/Cook/TerrainComponentDataCooker.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <TestSupport/Test.h>

#include "TerrainWorldRenderTestSupport.h"

namespace rocks::test::terrain_component_cook_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::test::terrain_world_render;

namespace {

constexpr uint64 CookGrassId = 5491;
constexpr uint64 CookRockId = 5492;
constexpr StringView CookGrassPath = "/Game/Terrain/CookGrass";
constexpr usize CookTexelBytes = TerrainRenderTexture::BytesPerTexel;

struct CookPlace {
    uint64 layer;
    int32 channel;
};

// component 0과 1은 에디터에서 한 텍스처의 channel을 나눈다.
constexpr CookPlace CookFirst[] = {{CookGrassId, 0}, {CookRockId, 1}};
constexpr CookPlace CookSecond[] = {{CookGrassId, 2}, {CookRockId, 3}};

// layer info Grass 하나가 있는 색인과 네 component 지형이다. Rock은 색인에 없다.
struct CookScene {
    CookScene(AssetEnv& env, Sources& sources) noexcept
        : assets(env, sources), tokens(env.allocator), bytes(TerrainAllocator()),
          warnings(env.allocator), profile(env.allocator) {
        auto path = ParseLogicalPath(env.allocator, CookGrassPath);
        auto grass = env.names.TryIntern("Grass");
        ready = assets.ready && data.ready && path && grass &&
                RegisterTerrainLayerInfoTags(assets.hooks, tokens).IsOk() &&
                assets.set.Create(path.Value(), GeneratedType<TerrainLayerInfo>::Id(),
                                  FixedId(CookGrassId)) &&
                SaveGrassName(grass.Value()) && Place(0, CookFirst) && Place(1, CookSecond) &&
                Paint(0) && Paint(1);
        ready = ready && profile.graphicsBackends.TryEmplaceBack(env.allocator).IsOk() &&
                profile.graphicsBackends[0].TryAssign("D3D12").IsOk();
        context.allocator = &env.allocator;
        context.warnings = &warnings;
        context.profile = &profile;
    }

    // Grass의 이름을 바꿔 저장한다. 색인의 태그가 따른다.
    bool SaveGrassName(Name name) noexcept {
        const ObjectHandle asset = RepresentativeOf(assets.set, CookGrassId);
        return !asset.IsNull() &&
               asset_test::WithBorrow<TerrainLayerInfo>(assets.set.Registry(), asset,
                                                        [name](TerrainLayerInfo& value) noexcept {
                                                            value.layerName = name;
                                                            return true;
                                                        }) &&
               assets.set.Save(FixedId(CookGrassId), assets.lock, EditorSaveOptions{});
    }

    bool Place(usize index, Span<const CookPlace> places) noexcept {
        auto set = data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                for (const CookPlace& place : places) {
                    auto name = data.GetWorld().Objects().Names()->TryIntern(
                        place.layer == CookGrassId ? StringView("Grass") : StringView("Rock"));
                    if (!name) {
                        return Result<void>::Failure(name.Error());
                    }

                    TerrainWeightmapAllocation allocation(TerrainAllocator());
                    allocation.layerInfo.asset = FixedId(place.layer);
                    allocation.layerName = name.Value();
                    allocation.channel = place.channel;
                    if (auto added = value.weightmapLayerAllocations.TryPushBack(Move(allocation));
                        !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        return set.IsOk();
    }

    // Grass의 병합 weight를 정점마다 다른 값으로 채운다. Rock은 배치만 있고 weight가 없다.
    bool Paint(usize index) noexcept {
        auto set = data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                Array<TerrainMergedWeights>& weights = value.EditData()->merged.weights;
                if (auto added = weights.TryEmplaceBack(); !added) {
                    return Result<void>::Failure(added.Error());
                }

                TerrainMergedWeights& layer = weights.Last();
                layer.layerInfo = FixedId(CookGrassId);
                if (auto sized = layer.weights.TryResize(static_cast<usize>(DataSide) * DataSide);
                    !sized) {
                    return sized;
                }

                for (usize vertex = 0; vertex < layer.weights.Size(); ++vertex) {
                    layer.weights[vertex] = static_cast<uint8>(30 + index * 20 + vertex);
                }

                return Result<void>::Success();
            });
        return set.IsOk();
    }

    // component가 레벨에 저장하는 편집 byte를 행으로 만든다.
    LevelComponentCookInput Input(usize index) noexcept {
        bytes.Clear();
        CHECK(data.GetWorld().With<TerrainComponent>(
            data.components[index], [&](TerrainComponent& value) noexcept {
                NativeEditDataWriter writer(bytes, NativeEditDataPurpose::LevelSave);
                return value.WriteNativeEditData(writer);
            }));
        row.type = GeneratedType<TerrainComponent>::Id();
        row.bytes = bytes.View();
        LevelComponentCookInput input;
        input.row = &row;
        input.cookerType = row.type;
        input.registry = &data.GetWorld().Objects();
        input.access = data.GetWorld().Access();
        input.node = data.components[index];
        input.rows = Span<const LevelComponentCookRow>(&row, 1);
        input.index = &assets.project.index;
        return input;
    }

    Result<void> Cook(const LevelComponentCookInput& input, Array<uint8>& out) noexcept {
        out.Clear();
        warnings.Clear();
        ObjectAccessScope scope(input.access);
        return cooker.CookComponent(context, input, out);
    }

    Result<ContentHash> Key(const LevelComponentCookInput& input) noexcept {
        Array<uint8> buffer(TerrainAllocator());
        NuggetKeyWriter writer(buffer);
        ObjectAccessScope scope(input.access);
        if (auto written = cooker.WriteComponentKey(writer, input); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        return writer.Finish();
    }

    SaveScene assets;
    Array<AssetTypeHookRegistration> tokens;
    DataScene data;
    Array<uint8> bytes;
    LevelComponentCookRow row;
    Array<CookDiagnostic> warnings;
    TargetProfile profile;
    CookContext context;
    TerrainComponentDataCooker cooker;
    bool ready = false;
};

// 나눠 쓰는 텍스처의 component 영역이 쿠킹한 텍스처와 모든 mip에서 같은지다. channelMask의 bit가 선
// byte만 본다.
bool CookSameRegion(const TerrainRenderTexture& shared, IntVec2 offset,
                    const TerrainRenderTexture& cooked, uint32 channelMask) noexcept {
    Array<uint8> chain(TerrainAllocator());
    if (!cooked.IsPacked() || !cooked.CopyMipChain(chain) ||
        cooked.MipCount() > shared.MipCount()) {
        return false;
    }

    const Span<const uint8> editor = shared.MipChain();
    usize cookedStart = 0;
    usize sharedStart = 0;
    for (int32 mip = 0; mip < cooked.MipCount(); ++mip) {
        const IntVec2 cookedSize(cooked.Size().x >> mip, cooked.Size().y >> mip);
        const IntVec2 sharedSize(shared.Size().x >> mip, shared.Size().y >> mip);
        const IntVec2 at(offset.x >> mip, offset.y >> mip);
        for (int32 y = 0; y < cookedSize.y; ++y) {
            for (int32 x = 0; x < cookedSize.x; ++x) {
                const usize left =
                    cookedStart + static_cast<usize>(y * cookedSize.x + x) * CookTexelBytes;
                const usize right =
                    sharedStart +
                    static_cast<usize>((at.y + y) * sharedSize.x + at.x + x) * CookTexelBytes;
                for (usize byte = 0; byte < CookTexelBytes; ++byte) {
                    if ((channelMask & (1u << byte)) != 0 &&
                        chain[left + byte] != editor[right + byte]) {
                        return false;
                    }
                }
            }
        }

        cookedStart += static_cast<usize>(cookedSize.x * cookedSize.y) * CookTexelBytes;
        sharedStart += static_cast<usize>(sharedSize.x * sharedSize.y) * CookTexelBytes;
    }

    return true;
}

// channelMask 밖의 byte가 모두 0인지다.
bool CookOthersAreZero(const TerrainRenderTexture& cooked, uint32 channelMask) noexcept {
    Array<uint8> chain(TerrainAllocator());
    if (!cooked.CopyMipChain(chain)) {
        return false;
    }

    for (usize index = 0; index < chain.Size(); ++index) {
        if ((channelMask & (1u << (index % CookTexelBytes))) == 0 && chain[index] != 0) {
            return false;
        }
    }

    return true;
}

bool CookSameSlotValues(const TerrainHeightmapSlot& left,
                        const TerrainHeightmapSlot& right) noexcept {
    bool same = left.localBox.min == right.localBox.min &&
                left.localBox.max == right.localBox.max &&
                left.mipToMipMaxDeltas.Size() == right.mipToMipMaxDeltas.Size() &&
                left.heightBlocks.Size() == right.heightBlocks.Size();
    for (usize index = 0; same && index < left.mipToMipMaxDeltas.Size(); ++index) {
        same = left.mipToMipMaxDeltas[index] == right.mipToMipMaxDeltas[index];
    }

    for (usize index = 0; same && index < left.heightBlocks.Size(); ++index) {
        same = left.heightBlocks[index] == right.heightBlocks[index];
    }

    return same;
}

bool CookEnvironment(AssetEnv& env, Sources& sources) noexcept {
    return env.Ready() && RegisterPhysicsAssetsTypes(env.modules).IsOk() &&
           RegisterTerrainTypes(env.modules).IsOk() && MakeSources(env, sources);
}

} // namespace

// 쿠킹한 byte를 게임의 읽기 hook으로 넣으면 에디터가 만든 렌더 데이터와 같다. 텍스처만 혼자 쓴다.
TEST(TerrainTools_CookedComponentMatchesTheEditor) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    World& world = scene.data.GetWorld();
    REQUIRE(TerrainWorldRenderData::Process(world, DataGuid));
    for (usize index = 0; index < DataComponents; ++index) {
        TerrainHeightmapSlot editor;
        SharedPtr<const TerrainWeightmaps> editorWeights;
        REQUIRE(world.With<TerrainComponent>(
            scene.data.components[index], [&](TerrainComponent& value) noexcept -> Result<void> {
                const TerrainHeightmapSlot& slot = value.HeightmapSlot();
                editor.heightmap = slot.heightmap;
                editor.texelOffset = slot.texelOffset;
                editor.localBox = slot.localBox;
                editorWeights = value.Weightmaps();
                if (auto copied = editor.mipToMipMaxDeltas.TryAppend(slot.mipToMipMaxDeltas.View());
                    !copied) {
                    return copied;
                }

                return editor.heightBlocks.TryAppend(slot.heightBlocks.View());
            }));
        REQUIRE(editor.heightmap && editorWeights);

        const LevelComponentCookInput input = scene.Input(index);
        Array<uint8> first(TerrainAllocator());
        Array<uint8> second(TerrainAllocator());
        REQUIRE(scene.Cook(input, first) && scene.Cook(input, second));
        CHECK(!first.IsEmpty() && DataSameBytes(first.View(), second.View()));
        REQUIRE(ReadNodeCookedLevelData(world.Objects(), world.Access(),
                                        scene.data.components[index], first.View()));
        REQUIRE(world.With<TerrainComponent>(
            scene.data.components[index], [&](TerrainComponent& value) noexcept {
                const TerrainHeightmapSlot& slot = value.HeightmapSlot();
                CHECK(slot.heightmap && slot.heightmap->Size() == IntVec2(DataTexels, DataTexels));
                CHECK(slot.texelOffset == IntVec2(0, 0) && slot.scaleBias.z == 0.0f &&
                      slot.scaleBias.w == 0.0f && slot.scaleBias.x == 1.0f / DataTexels);
                CHECK(CookSameRegion(*editor.heightmap, editor.texelOffset, *slot.heightmap, 0xfu));
                CHECK(CookSameSlotValues(editor, slot));
                const SharedPtr<const TerrainWeightmaps> weights = value.Weightmaps();
                CHECK(weights && weights->textures.Size() == editorWeights->textures.Size());
                if (!weights || weights->textures.IsEmpty() || editorWeights->textures.IsEmpty()) {
                    return;
                }

                uint32 mask = 0;
                for (const TerrainWeightmapAllocation& allocation : weights->allocations) {
                    mask |= 1u << TerrainRenderData::WeightChannelByte(allocation.channel);
                }

                CHECK(CookSameRegion(*editorWeights->textures[0], IntVec2(0, 0),
                                     *weights->textures[0], mask));
                CHECK(CookOthersAreZero(*weights->textures[0], mask));
            }));
    }

    CHECK(scene.data.logs.ToolErrors() == 0);
    REQUIRE(world.Shutdown());
}

// 병합이 남은 채 저장한 component는 몇 번을 쿠킹해도 실패한다. 손상된 byte는 그 오류다. 화면 없는
// 대상은 행을 내지 않지만 같은 저장을 거부한다(그 대상의 충돌도 같은 병합에서 나왔다).
TEST(TerrainTools_CookedComponentRefusals) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    World& world = scene.data.GetWorld();
    Array<uint8> out(TerrainAllocator());
    LevelComponentCookInput input = scene.Input(0);
    Array<uint8> cooked(TerrainAllocator());
    REQUIRE(scene.Cook(input, cooked));

    // 화면 없는 대상의 결과다.
    const auto cookServer = [&](const LevelComponentCookInput& server) noexcept {
        scene.profile.graphicsBackends.Clear();
        auto result = scene.Cook(server, out);
        CHECK(scene.profile.graphicsBackends.TryEmplaceBack(env.allocator));
        CHECK(out.IsEmpty());
        return result ? ErrorCode::None : result.Error();
    };
    CHECK(cookServer(input) == ErrorCode::None);

    // 저장된 byte의 손상이다.
    Array<uint8> broken(TerrainAllocator());
    REQUIRE(broken.TryAppend(scene.bytes.View()));
    REQUIRE(broken.TryPopBack());
    scene.row.bytes = broken.View();
    CHECK(scene.Cook(input, out).Error() == ErrorCode::CorruptData && out.IsEmpty());
    CHECK(cookServer(input) == ErrorCode::CorruptData);

    // 편집 데이터가 없는 component는 0 byte로 저장된다.
    scene.row.bytes = {};
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady);
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady && out.IsEmpty());
    CHECK(cookServer(input) == ErrorCode::NotReady);

    // 병합이 남은 저장이다. 값은 멀쩡해 보여도 편집 소스보다 낡았다. 병합하면 다시 쿠킹된다.
    for (const TerrainMergeKind kind :
         {TerrainMergeKind::Heightmap, TerrainMergeKind::Weightmap, TerrainMergeKind::Collision}) {
        REQUIRE(scene.data.Subsystem().RequestMerge(DataGuid, scene.data.components[1], kind));
        input = scene.Input(1);
        CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady);
        CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady && out.IsEmpty());
        CHECK(cookServer(input) == ErrorCode::NotReady);
        TerrainMergeBatch taken;
        REQUIRE(scene.data.Subsystem().TakeMergeRequests(DataGuid, taken));
        input = scene.Input(1);
        CHECK(scene.Cook(input, out) && !out.IsEmpty());
    }

    REQUIRE(scene.data.Subsystem().RequestFullMerge(DataGuid, TerrainMergeKind::Heightmap));
    input = scene.Input(1);
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady);

    // 읽기 hook은 크기가 다르거나 잘린 byte를 거부하고 렌더 데이터를 비운다.
    const auto read = [&](Span<const uint8> bytes) noexcept {
        return ReadNodeCookedLevelData(world.Objects(), world.Access(), scene.data.components[0],
                                       bytes);
    };
    REQUIRE(read(cooked.View()));
    CHECK(static_cast<bool>(scene.data.HeightmapOf(0)));
    CHECK(read(Span<const uint8>(cooked.Data(), cooked.Size() - 1)).Error() ==
          ErrorCode::CorruptData);
    CHECK(!scene.data.HeightmapOf(0));
    auto parsed = TerrainCookedComponentData::TryRead(cooked.View());
    REQUIRE(parsed);
    parsed.Value().subsectionSizeQuads += 1;
    Array<uint8> resized(TerrainAllocator());
    REQUIRE(parsed.Value().TryWrite(resized));
    CHECK(read(resized.View()).Error() == ErrorCode::CorruptData);
    CHECK(!scene.data.HeightmapOf(0));

    // 배치가 가리키는 weightmap이 없다.
    parsed.Value().subsectionSizeQuads -= 1;
    parsed.Value().weightmaps.Clear();
    resized.Clear();
    REQUIRE(parsed.Value().TryWrite(resized));
    CHECK(read(resized.View()).Error() == ErrorCode::CorruptData);

    // 아무 배치도 쓰지 않는 weightmap이 더 있다.
    auto extra = TerrainCookedComponentData::TryRead(cooked.View());
    REQUIRE(extra && extra.Value().weightmaps.Size() == 1);
    Array<uint8> unused(TerrainAllocator());
    REQUIRE(unused.TryAppend(extra.Value().weightmaps[0].View()));
    REQUIRE(extra.Value().weightmaps.TryPushBack(Move(unused)));
    resized.Clear();
    REQUIRE(extra.Value().TryWrite(resized));
    CHECK(read(resized.View()).Error() == ErrorCode::CorruptData);

    // 두 layer가 한 channel을 가리킨다.
    REQUIRE(read(cooked.View()));
    REQUIRE(world.With<TerrainComponent>(
        scene.data.components[0], [](TerrainComponent& value) noexcept {
            value.weightmapLayerAllocations[1].channel = value.weightmapLayerAllocations[0].channel;
        }));
    CHECK(read(cooked.View()).Error() == ErrorCode::CorruptData);
    CHECK(!scene.data.HeightmapOf(0));
    REQUIRE(world.Shutdown());
}

// 색인에 없는 layer와 이름이 바뀐 layer는 쿠킹을 막지 않고 경고를 남긴다. 이름이 바뀌면 키도
// 바뀌어 다시 알린다.
TEST(TerrainTools_CookedComponentWarnsAboutLayers) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    Array<uint8> before(TerrainAllocator());
    Array<uint8> after(TerrainAllocator());
    const LevelComponentCookInput input = scene.Input(0);
    REQUIRE(scene.Cook(input, before));
    REQUIRE(scene.warnings.Size() == 1);
    CHECK(scene.warnings[0].warning &&
          scene.warnings[0].code == AssetDiagnosticCode::MissingDependency &&
          scene.warnings[0].related == FixedId(CookRockId));
    auto key = scene.Key(input);
    auto same = scene.Key(input);
    REQUIRE(key && same);
    CHECK(key.Value() == same.Value());

    auto meadow = env.names.TryIntern("Meadow");
    REQUIRE(meadow && scene.SaveGrassName(meadow.Value()));
    auto renamed = scene.Key(input);
    REQUIRE(renamed);
    CHECK(renamed.Value() != key.Value());
    REQUIRE(scene.Cook(input, after));
    REQUIRE(scene.warnings.Size() == 2);
    CHECK(scene.warnings[0].related == FixedId(CookGrassId) &&
          scene.warnings[0].code == AssetDiagnosticCode::InvalidSetting);
    // 결과는 저장된 값 그대로다.
    CHECK(DataSameBytes(before.View(), after.View()));

    // 이름이 없는 layer info는 색인에 이름 태그가 없다. 바뀐 이름을 알 수 없으므로 알린다. 구멍
    // layer는 색인을 보지 않으므로 알리지 않는다.
    REQUIRE(scene.SaveGrassName(Name{}));
    auto untagged = scene.Key(input);
    REQUIRE(untagged);
    CHECK(untagged.Value() != key.Value() && untagged.Value() != renamed.Value());
    REQUIRE(scene.Cook(input, after));
    REQUIRE(scene.warnings.Size() == 2);
    CHECK(scene.warnings[0].related == FixedId(CookGrassId) &&
          scene.warnings[0].code == AssetDiagnosticCode::InvalidSetting);

    auto hole = scene.data.GetWorld().Objects().Names()->TryIntern(EngineTerrainHoleLayerName);
    REQUIRE(hole);
    REQUIRE(scene.data.GetWorld().With<TerrainComponent>(
        scene.data.components[0], [&](TerrainComponent& value) noexcept {
            for (TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
                allocation.layerInfo.asset = EngineTerrainHoleLayerId;
                allocation.layerName = hole.Value();
            }
        }));
    REQUIRE(scene.Cook(input, after));
    CHECK(scene.warnings.IsEmpty());
    REQUIRE(scene.data.GetWorld().Shutdown());
}

// subsection 넷, 칠 layer 다섯과 구멍 layer가 텍스처 두 장에 놓인 component의 mip 0 texel을 정점
// 값과 하나하나 맞춰 본다. layer가 쓰지 않는 channel은 0이다.
TEST(TerrainTools_CookedComponentLargeLayout) {
    constexpr int32 SubsectionQuads = 7;
    constexpr int32 Subsections = 2;
    constexpr usize Layers = 6;
    // 여섯째는 구멍 layer다. 앞 넷은 첫 텍스처, 나머지는 둘째 텍스처의 channel 2와 0이다.
    constexpr int32 Textures[Layers] = {0, 0, 0, 0, 1, 1};
    constexpr int32 Channels[Layers] = {3, 1, 0, 2, 2, 0};
    auto texels = TerrainComponentTexels::Create(SubsectionQuads, Subsections);
    REQUIRE(texels);
    const int32 side = texels.Value().VerticesPerSide();
    auto created = TerrainComponentEditData::TryCreate(SubsectionQuads * Subsections);
    REQUIRE(created);
    TerrainMergedData& merged = created.Value().merged;
    const auto heightAt = [](usize vertex) noexcept {
        return static_cast<uint16>(30000 + vertex * 37);
    };
    const auto weightAt = [](usize layer, usize vertex) noexcept {
        return static_cast<uint8>(vertex * (layer * 2 + 3) + layer * 29);
    };
    for (usize vertex = 0; vertex < merged.heights.Size(); ++vertex) {
        merged.heights[vertex] = heightAt(vertex);
        merged.normalX[vertex] = static_cast<uint8>(vertex * 3);
        merged.normalY[vertex] = static_cast<uint8>(vertex * 5);
    }

    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    for (usize layer = 0; layer < Layers; ++layer) {
        TerrainWeightmapAllocation allocation(TerrainAllocator());
        allocation.layerInfo.asset =
            layer + 1 == Layers ? EngineTerrainHoleLayerId : FixedId(CookGrassId + layer);
        allocation.textureIndex = Textures[layer];
        allocation.channel = Channels[layer];
        TerrainMergedWeights weights;
        weights.layerInfo = allocation.layerInfo.asset;
        REQUIRE(weights.weights.TryResize(merged.heights.Size()));
        for (usize vertex = 0; vertex < weights.weights.Size(); ++vertex) {
            weights.weights[vertex] = weightAt(layer, vertex);
        }

        REQUIRE(allocations.TryPushBack(Move(allocation)));
        REQUIRE(merged.weights.TryPushBack(Move(weights)));
    }

    auto cooked = TerrainComponentCook::Build(texels.Value(), merged, allocations.View());
    REQUIRE(cooked);
    REQUIRE(cooked.Value().weightmaps.Size() == 2);
    CHECK(cooked.Value().componentSizeQuads == SubsectionQuads * Subsections &&
          cooked.Value().numSubsections == Subsections);
    Array<uint8> height(TerrainAllocator());
    Array<uint8> first(TerrainAllocator());
    Array<uint8> second(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryUnpack(cooked.Value().heightmap.View(), height));
    REQUIRE(TerrainTextureCodec::TryUnpack(cooked.Value().weightmaps[0].View(), first));
    REQUIRE(TerrainTextureCodec::TryUnpack(cooked.Value().weightmaps[1].View(), second));
    REQUIRE(height.Size() == texels.Value().MipChainByteSize() && first.Size() == height.Size() &&
            second.Size() == height.Size());
    const int32 width = texels.Value().ComponentTexels();
    usize wrong = 0;
    for (int32 y = 0; y < width; ++y) {
        for (int32 x = 0; x < width; ++x) {
            const usize vertex = static_cast<usize>(texels.Value().TexelVertex(y) * side +
                                                    texels.Value().TexelVertex(x));
            const usize at = static_cast<usize>(y * width + x) * CookTexelBytes;
            const uint16 value = heightAt(vertex);
            // BGRA8: 법선 X, 높이 하위, 높이 상위, 법선 Y다(2.4절 규칙 1).
            const bool sameHeight = height[at] == static_cast<uint8>(vertex * 3) &&
                                    height[at + 1] == static_cast<uint8>(value & 0xffu) &&
                                    height[at + 2] == static_cast<uint8>(value >> 8) &&
                                    height[at + 3] == static_cast<uint8>(vertex * 5);
            bool sameWeights = true;
            for (usize layer = 0; layer < Layers; ++layer) {
                const Array<uint8>& texture = Textures[layer] == 0 ? first : second;
                sameWeights = sameWeights &&
                              texture[at + TerrainRenderData::WeightChannelByte(Channels[layer])] ==
                                  weightAt(layer, vertex);
            }

            const bool sameEmpty = second[at + TerrainRenderData::WeightChannelByte(1)] == 0 &&
                                   second[at + TerrainRenderData::WeightChannelByte(3)] == 0;
            wrong += sameHeight && sameWeights && sameEmpty ? 0 : 1;
        }
    }

    CHECK(wrong == 0);
}

} // namespace rocks::test::terrain_component_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
