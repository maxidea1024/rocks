#include "../../../../Shaders/Shared/GpuSceneLayout.h"
#include "RendererTestMaterials.h"
#include "SplineMeshBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderLightmapAtlasTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <TestSupport/Test.h>

// RS7e1 장면 데이터 시험이다(Docs/Design/Renderer 30.6.3·30.6.13절): atlas 테이블의 수명과 사용자
// 수, 라이트맵 값을 가진 인스턴스의 추가 검사, 라이트맵 GPU 행의 배정·내용·격리·대기·재동기화.
using namespace rocks;

namespace render_lightmap_tests_file {

using render::GpuScene;
using render::GpuSceneDesc;
using render::NoGpuSceneRow;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderLightmapAtlasDesc;
using render::RenderLightmapAtlasId;
using render::RenderMeshId;
using render::RenderScene;
using render::RenderStaticLightingDesc;
using render::SceneChangeList;

constexpr render::RenderSceneId Scene{9, 1, 0};
constexpr uint32 FrameSlots = 2;
constexpr uint32 MeshTexCoordCount = 2;
constexpr uint32 LightmapTexCoord = 1;
constexpr uint32 AtlasWidth = 512;
constexpr uint32 AtlasHeight = 256;

RenderLightmapAtlasId Atlas(uint32 index, uint32 generation = 1) noexcept {
    return RenderLightmapAtlasId{SlotHandle{index, generation}};
}

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

RenderLightmapAtlasDesc AtlasDesc(bool highQuality = false) noexcept {
    RenderLightmapAtlasDesc desc;
    desc.highQuality = highQuality;
    desc.coefficients = render::RenderTextureRef{SlotHandle{7, 1}};
    desc.width = AtlasWidth;
    desc.height = AtlasHeight;
    return desc;
}

RenderStaticLightingDesc Lighting(RenderLightmapAtlasId atlas) noexcept {
    RenderStaticLightingDesc lighting;
    lighting.atlas = atlas;
    lighting.texCoordIndex = LightmapTexCoord;
    lighting.coordinateScaleBias = Vec4(0.25f, 0.5f, 0.125f, 0.0625f);
    lighting.scaleVectors[0] = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    lighting.scaleVectors[1] = Vec4(5.0f, 6.0f, 7.0f, 8.0f);
    lighting.addVectors[0] = Vec4(-1.0f, -2.0f, -3.0f, -4.0f);
    lighting.addVectors[1] = Vec4(-5.0f, -6.0f, -7.0f, -8.0f);
    lighting.shadowChannelMask = 0x5;
    lighting.invUniformPenumbraSize = Vec4(10.0f, 20.0f, 30.0f, 40.0f);
    return lighting;
}

// entry가 다음 행에 라이트맵을 가진 인스턴스인가다.
bool HasLightmapFlag(const shader::ShaderFloat4* entry) noexcept {
    const uint32 flags = static_cast<uint32>(entry[render::GpuSceneCurrentPositionFloat4].w);
    return (flags & render::GpuSceneInstanceFlagLightmap) != 0;
}

bool SameFloat4(const shader::ShaderFloat4& left, const Vec4& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z && left.w == right.w;
}

// 장면·메시·atlas 테이블·GPU Scene 묶음이다.
struct Bench {
    explicit Bench(uint32 capacity = 64) noexcept
        : meshes(allocator), materials(allocator), atlases(allocator), scene(allocator, Scene),
          gpu(allocator, GpuSceneDesc{capacity, FrameSlots}) {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.texCoordCount = MeshTexCoordCount;
        (void)meshes.Add(MeshId(), mesh);
        (void)atlases.Add(Atlas(0), AtlasDesc());
        scene.SetLightmapAtlases(&atlases);
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    static RenderMeshId MeshId() noexcept {
        return RenderMeshId{SlotHandle{0, 1}};
    }

    render::RenderInstanceDesc Desc(RenderLightmapAtlasId atlas = {}) const noexcept {
        render::RenderInstanceDesc desc;
        desc.mesh = MeshId();
        desc.localToWorld = Mat4d::Identity();
        desc.sectionMaterials = renderer_test::DrawSectionMaterials;
        if (!atlas.IsNull()) {
            desc.staticLighting = Lighting(atlas);
        }

        return desc;
    }

    // upload가 거짓이면 올리지 않은 프레임이다(다음 Update가 재동기화한다).
    bool Apply(const SceneChangeList& changes, bool upload = true) noexcept {
        ++frame;
        const bool applied = scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk() &&
                             gpu.Update(scene, meshes, frame).IsOk();
        if (applied && upload) {
            gpu.MarkUploaded();
        }

        return applied;
    }

    bool Add(Span<const RenderInstanceAdd> adds, bool upload = true) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes, upload);
    }

    bool Remove(RenderInstanceId id) noexcept {
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    // 이번에 올린 GPU 행의 항목이다(올리지 않았으면 null).
    const shader::ShaderFloat4* Uploaded(uint32 gpuRow) const noexcept {
        for (const render::GpuSceneUploadRange& range : gpu.UploadRanges()) {
            if (gpuRow >= range.firstRow && gpuRow < range.firstRow + range.rowCount) {
                return gpu.UploadData().Data() + range.firstFloat4 +
                       (gpuRow - range.firstRow) * render::GpuSceneInstanceFloat4Count;
            }
        }

        return nullptr;
    }

    SystemAllocator allocator;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderLightmapAtlasTable atlases;
    RenderScene scene;
    GpuScene gpu;
    uint64 frame = 0;
};

TEST(RenderLightmapAtlasTable_LifetimeAndUsers) {
    SystemAllocator allocator;
    render::RenderLightmapAtlasTable atlases(allocator);
    CHECK(atlases.Add({}, AtlasDesc()).Error() == ErrorCode::InvalidArgument);
    CHECK(atlases.Add(Atlas(0), RenderLightmapAtlasDesc{}).Error() == ErrorCode::InvalidArgument);
    RenderLightmapAtlasDesc noSize = AtlasDesc();
    noSize.height = 0;
    CHECK(atlases.Add(Atlas(0), noSize).Error() == ErrorCode::InvalidArgument);
    CHECK(atlases.Add(Atlas(render::RenderIdIndexLimit), AtlasDesc()).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(atlases.Add(Atlas(2, 3), AtlasDesc()));
    CHECK(atlases.LiveCount() == 1);
    CHECK(atlases.Add(Atlas(2, 4), AtlasDesc()).Error() == ErrorCode::AlreadyExists);
    CHECK(atlases.Find(Atlas(2, 2)) == nullptr);
    REQUIRE(atlases.Find(Atlas(2, 3)) != nullptr);
    CHECK(atlases.Find(Atlas(2, 3))->coefficients == AtlasDesc().coefficients);

    atlases.AddUser(Atlas(2, 3));
    CHECK(atlases.UserCount(Atlas(2, 3)) == 1);
    CHECK(atlases.Remove(Atlas(2, 3)).Error() == ErrorCode::Busy);
    atlases.RemoveUser(Atlas(2, 3));
    REQUIRE(atlases.Remove(Atlas(2, 3)));
    CHECK(atlases.LiveCount() == 0);
    CHECK(atlases.Remove(Atlas(2, 3)).Error() == ErrorCode::StaleHandle);
    CHECK(atlases.Add(Atlas(2, 3), AtlasDesc()).Error() == ErrorCode::StaleHandle);
    CHECK(atlases.Add(Atlas(2, 4), AtlasDesc()).IsOk());
}

// 교체는 텍스처만 바꾸고 id·사용자 수·살아 있는 수를 지킨다. 거부하면 행이 그대로다.
TEST(RenderLightmapAtlasTable_ReplaceKeepsIdAndUsers) {
    SystemAllocator allocator;
    render::RenderLightmapAtlasTable atlases(allocator);
    RenderLightmapAtlasDesc next = AtlasDesc();
    next.coefficients = render::RenderTextureRef{SlotHandle{7, 2}};
    next.staticShadow = render::RenderTextureRef{SlotHandle{8, 1}};
    CHECK(atlases.Replace(Atlas(0), next).Error() == ErrorCode::StaleHandle);
    REQUIRE(atlases.Add(Atlas(0), AtlasDesc()));
    atlases.AddUser(Atlas(0));
    CHECK(atlases.Replace(Atlas(0, 2), next).Error() == ErrorCode::StaleHandle);
    CHECK(atlases.Replace(Atlas(0), RenderLightmapAtlasDesc{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(atlases.Replace(Atlas(0), AtlasDesc(true)).Error() == ErrorCode::InvalidArgument);
    CHECK(atlases.Find(Atlas(0))->coefficients == AtlasDesc().coefficients);

    REQUIRE(atlases.Replace(Atlas(0), next));
    CHECK(atlases.Find(Atlas(0))->coefficients == next.coefficients);
    CHECK(atlases.Find(Atlas(0))->staticShadow == next.staticShadow);
    CHECK((atlases.UserCount(Atlas(0)) == 1 && atlases.LiveCount() == 1));
    atlases.RemoveUser(Atlas(0));
    CHECK(atlases.Remove(Atlas(0)).IsOk());
    CHECK(atlases.Replace(Atlas(0), next).Error() == ErrorCode::StaleHandle);
}

// 값이 틀린 추가는 그 추가만 거부하고 atlas 사용자 수를 바꾸지 않는다.
TEST(RenderScene_LightmapValuesAreChecked) {
    Bench bench;
    render::RenderInstanceDesc wrongAtlas = bench.Desc(Atlas(5));
    render::RenderInstanceDesc wrongChannel = bench.Desc(Atlas(0));
    wrongChannel.staticLighting.texCoordIndex = MeshTexCoordCount;
    render::RenderInstanceDesc wrongMask = bench.Desc(Atlas(0));
    wrongMask.staticLighting.shadowChannelMask = 0x10;
    render::RenderInstanceDesc notFinite = bench.Desc(Atlas(0));
    notFinite.staticLighting.addVectors[1].y = platform::PlatformMath::Infinity<float>();
    const RenderInstanceAdd adds[] = {{Instance(0), wrongAtlas},
                                      {Instance(1), wrongChannel},
                                      {Instance(2), wrongMask},
                                      {Instance(3), notFinite},
                                      {Instance(4), bench.Desc(Atlas(0))},
                                      {Instance(5), bench.Desc()}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.LiveCount() == 2);
    CHECK(bench.atlases.UserCount(Atlas(0)) == 1);
    CHECK(bench.scene.HasLightmap(4) && !bench.scene.HasLightmap(5));
    CHECK(bench.scene.HasLightmapInstances());

    // 굽지 않은 라이트맵의 채널과 상한도 본다.
    render::RenderInstanceDesc unbuiltChannel = bench.Desc();
    unbuiltChannel.unbuiltLightmap = {64, MeshTexCoordCount};
    render::RenderInstanceDesc unbuiltSize = bench.Desc();
    unbuiltSize.unbuiltLightmap = {render::RenderUnbuiltLightmapMaxResolution + 1,
                                   LightmapTexCoord};
    render::RenderInstanceDesc unbuiltMark = bench.Desc();
    unbuiltMark.unbuiltLightmap = {
        64, LightmapTexCoord,
        static_cast<render::RenderLightmapTexelMark>(render::RenderLightmapTexelMarkCount)};
    const RenderInstanceAdd unbuilt[] = {
        {Instance(7), unbuiltChannel}, {Instance(8), unbuiltSize}, {Instance(9), unbuiltMark}};
    REQUIRE(bench.Add(unbuilt));
    CHECK(bench.scene.LiveCount() == 2);

    // 라이트맵이 없으면 나머지 값은 읽지 않는다.
    render::RenderInstanceDesc unread = bench.Desc();
    unread.staticLighting.texCoordIndex = MeshTexCoordCount;
    const RenderInstanceAdd ignored[] = {{Instance(6), unread}};
    REQUIRE(bench.Add(ignored));
    CHECK(bench.scene.LiveCount() == 3);

    REQUIRE(bench.Remove(Instance(4)));
    CHECK(bench.atlases.UserCount(Atlas(0)) == 0);
    CHECK(!bench.scene.HasLightmapInstances());
}

// 첫 라이트맵 인스턴스가 켜고 마지막이 지워질 때 끈다(30.6.8절 RS7e3).
TEST(RenderScene_LightmapInstancesAreCounted) {
    Bench bench;
    const RenderInstanceAdd plain[] = {{Instance(0), bench.Desc()}};
    REQUIRE(bench.Add(plain));
    CHECK(!bench.scene.HasLightmapInstances());
    const RenderInstanceAdd lit[] = {{Instance(1), bench.Desc(Atlas(0))},
                                     {Instance(2), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(lit));
    CHECK(bench.scene.HasLightmapInstances());
    REQUIRE(bench.Remove(Instance(1)));
    CHECK(bench.scene.HasLightmapInstances());
    REQUIRE(bench.Remove(Instance(2)));
    CHECK(!bench.scene.HasLightmapInstances() && bench.scene.LiveCount() == 1);
    const RenderInstanceAdd again[] = {{Instance(1, 2), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(again));
    CHECK(bench.scene.HasLightmapInstances());
    bench.scene.Clear(bench.meshes, bench.materials);
    CHECK(!bench.scene.HasLightmapInstances());
}

TEST(GpuScene_LightmapRowHoldsTheInstanceValues) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), bench.Desc()},
                                      {Instance(1), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.gpu.GpuRowOf(0) == 0 && bench.gpu.LightmapRowOf(0) == NoGpuSceneRow);
    CHECK(bench.gpu.GpuRowOf(1) == 1 && bench.gpu.LightmapRowOf(1) == 2);
    CHECK(bench.gpu.InstanceCount() == 3);

    const shader::ShaderFloat4* plain = bench.Uploaded(0);
    const shader::ShaderFloat4* lit = bench.Uploaded(1);
    const shader::ShaderFloat4* row = bench.Uploaded(2);
    REQUIRE(plain != nullptr && lit != nullptr && row != nullptr);
    CHECK(!HasLightmapFlag(plain) && HasLightmapFlag(lit) && !HasLightmapFlag(row));
    // 이 자리는 인스턴스 묶음과 스플라인 메시의 것이다.
    CHECK(lit[render::GpuSceneBoundsExtentFloat4].w == 0.0f);

    const RenderStaticLightingDesc expected = Lighting(Atlas(0));
    CHECK(row[render::GpuSceneLightmapHeaderFloat4].x == 5.0f);
    CHECK(row[render::GpuSceneLightmapHeaderFloat4].y == static_cast<float>(AtlasWidth));
    CHECK(row[render::GpuSceneLightmapHeaderFloat4].z == static_cast<float>(AtlasHeight));
    CHECK(row[render::GpuSceneLightmapHeaderFloat4].w ==
          static_cast<float>(render::GpuSceneInstanceFlagFree));
    CHECK(SameFloat4(row[render::GpuSceneLightmapCoordinateFloat4], expected.coordinateScaleBias));
    for (uint32 index = 0; index < render::RenderLightmapCoefficientCount; ++index) {
        CHECK(SameFloat4(row[render::GpuSceneLightmapScaleFloat4 + index],
                         expected.scaleVectors[index]));
        CHECK(
            SameFloat4(row[render::GpuSceneLightmapAddFloat4 + index], expected.addVectors[index]));
    }

    CHECK(SameFloat4(row[render::GpuSceneLightmapPenumbraFloat4], expected.invUniformPenumbraSize));
    CHECK(row[render::GpuSceneLightmapMeshFloat4].x == static_cast<float>(LightmapTexCoord));
    CHECK(row[render::GpuSceneLightmapMeshFloat4].y == 0.0f);
}

// 행에는 texel 상태 테이블을 찾는 atlas 번호도 실린다(Ignis 14.19.6절).
TEST(GpuScene_LightmapRowTellsTheAtlasIndex) {
    constexpr uint32 AtlasIndex = 5;
    Bench bench;
    REQUIRE(bench.atlases.Add(Atlas(AtlasIndex), AtlasDesc()));
    const RenderInstanceAdd adds[] = {{Instance(0), bench.Desc(Atlas(AtlasIndex))}};
    REQUIRE(bench.Add(adds));
    const shader::ShaderFloat4* row = bench.Uploaded(bench.gpu.LightmapRowOf(0));
    REQUIRE(row != nullptr);
    CHECK(row[render::GpuSceneLightmapMeshFloat4].y == static_cast<float>(AtlasIndex));
}

// 라이트맵이 없는 인스턴스의 다음 행은 굽기 전 라이트맵 행이다: 굽지 않은 해상도, UV 채널, 물체의
// texel 상태를 싣는다(Ignis 14.19.3·14.19.6절). 스플라인 메시도 같다. 그런 인스턴스의 base pass
// 항목도 그 채널의 UV 쌍을 갖는다.
TEST(GpuScene_UnbuiltLightmapHasItsOwnRow) {
    constexpr uint32 Resolution = 62;
    constexpr uint32 SecondPairChannel = 2;
    Bench bench;
    render::RenderMeshDesc wide = bench.mesh;
    wide.texCoordCount = SecondPairChannel + 1;
    const RenderMeshId wideMesh{SlotHandle{1, 1}};
    REQUIRE(bench.meshes.Add(wideMesh, wide));
    render::RenderInstanceDesc unbuilt = bench.Desc();
    unbuilt.unbuiltLightmap = {Resolution, LightmapTexCoord};
    render::RenderInstanceDesc largest = bench.Desc();
    largest.mesh = wideMesh;
    largest.unbuiltLightmap = {render::RenderUnbuiltLightmapMaxResolution, SecondPairChannel,
                               render::RenderLightmapTexelMark::Unknown};
    // 라이트맵이 있으면 굽지 않은 값은 쓰지 않는다.
    render::RenderInstanceDesc lit = bench.Desc(Atlas(0));
    lit.unbuiltLightmap = {Resolution, 0};
    render::RenderInstanceDesc spline = unbuilt;
    spline.kind = render::RenderInstanceKind::SplineMesh;
    spline.splineMesh = renderer_test::BentSpline(100.0f);
    spline.localBounds = renderer_test::BentBounds(100.0f);
    const RenderInstanceAdd adds[] = {
        {Instance(0), unbuilt}, {Instance(1), largest}, {Instance(2), lit}, {Instance(3), spline}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.scene.LiveCount() == 4);
    constexpr uint32 BothFlags =
        render::GpuSceneInstanceFlagLightmap | render::GpuSceneInstanceFlagUnbuiltLightmap;
    const auto flagsOf = [&bench](uint32 row) noexcept {
        const shader::ShaderFloat4* uploaded = bench.Uploaded(bench.gpu.GpuRowOf(row));
        CHECK(uploaded != nullptr);
        return uploaded == nullptr
                   ? 0u
                   : static_cast<uint32>(uploaded[render::GpuSceneCurrentPositionFloat4].w) &
                         BothFlags;
    };
    const auto isUnbuiltRow = [&bench](uint32 row, uint32 resolution, uint32 channel,
                                       render::RenderLightmapTexelMark mark) noexcept {
        const uint32 lightmapRow = bench.gpu.LightmapRowOf(row);
        const shader::ShaderFloat4* uploaded = bench.Uploaded(lightmapRow);
        if (lightmapRow != bench.gpu.GpuRowOf(row) + 1 || uploaded == nullptr) {
            return false;
        }

        const shader::ShaderFloat4& coordinate = uploaded[render::GpuSceneLightmapCoordinateFloat4];
        const shader::ShaderFloat4& mesh = uploaded[render::GpuSceneLightmapMeshFloat4];
        const auto side = static_cast<float>(resolution);
        return uploaded[render::GpuSceneLightmapHeaderFloat4].w ==
                   static_cast<float>(render::GpuSceneInstanceFlagFree) &&
               coordinate.x == side && coordinate.y == side && coordinate.z == 0.0f &&
               coordinate.w == 0.0f && mesh.x == static_cast<float>(channel) &&
               mesh.y == static_cast<float>(static_cast<uint32>(mark));
    };
    CHECK(flagsOf(0) == render::GpuSceneInstanceFlagUnbuiltLightmap);
    CHECK(flagsOf(1) == render::GpuSceneInstanceFlagUnbuiltLightmap);
    CHECK(flagsOf(2) == render::GpuSceneInstanceFlagLightmap);
    CHECK(flagsOf(3) == render::GpuSceneInstanceFlagUnbuiltLightmap);
    CHECK(isUnbuiltRow(0, Resolution, LightmapTexCoord, unbuilt.unbuiltLightmap.mark));
    CHECK(isUnbuiltRow(1, render::RenderUnbuiltLightmapMaxResolution, SecondPairChannel,
                       render::RenderLightmapTexelMark::Unknown));
    CHECK(!isUnbuiltRow(2, Resolution, 0, lit.unbuiltLightmap.mark));
    CHECK(isUnbuiltRow(3, Resolution, LightmapTexCoord, unbuilt.unbuiltLightmap.mark));
    // 스플라인의 곡선 자리는 라이트맵 행과 따로다.
    CHECK(bench.gpu.Groups().SplineElementOf(3) != render::NoSplineMeshElement);

    uint32 basePassItems = 0;
    for (uint32 row = 0; row < 4; ++row) {
        for (const render::DrawItemKey& item : bench.scene.DrawItems(row)) {
            if (item.pass != render::MeshPass::BasePass) {
                CHECK(item.lightmapTexCoordPair == 0);
                continue;
            }

            ++basePassItems;
            CHECK(item.lightmapTexCoordPair == (row == 1 ? 1u : 0u));
            CHECK(item.lightmapAtlas.IsNull());
        }
    }

    CHECK(basePassItems == 4);
}

// 행 머리 x는 그림자 채널 mask에 atlas 품질 bit를 더한 값이다. 셰이더가 복원 식을 이 bit로 고른다.
// 하늘 가림 텍스처가 있으면 그 bit도 더한다.
TEST(GpuScene_LightmapRowTellsTheAtlasQuality) {
    Bench bench;
    REQUIRE(bench.atlases.Add(Atlas(1), AtlasDesc(true)));
    RenderLightmapAtlasDesc occluded = AtlasDesc(true);
    occluded.skyOcclusion = render::RenderTextureRef{SlotHandle{8, 1}};
    REQUIRE(bench.atlases.Add(Atlas(2), occluded));
    const RenderInstanceAdd adds[] = {{Instance(0), bench.Desc(Atlas(0))},
                                      {Instance(1), bench.Desc(Atlas(1))},
                                      {Instance(2), bench.Desc(Atlas(2))}};
    REQUIRE(bench.Add(adds));
    const shader::ShaderFloat4* low = bench.Uploaded(bench.gpu.LightmapRowOf(0));
    const shader::ShaderFloat4* high = bench.Uploaded(bench.gpu.LightmapRowOf(1));
    const shader::ShaderFloat4* sky = bench.Uploaded(bench.gpu.LightmapRowOf(2));
    REQUIRE(low != nullptr && high != nullptr && sky != nullptr);
    CHECK(low[render::GpuSceneLightmapHeaderFloat4].x == 5.0f);
    CHECK(high[render::GpuSceneLightmapHeaderFloat4].x ==
          5.0f + static_cast<float>(render::GpuSceneLightmapHighQualityBit));
    CHECK(sky[render::GpuSceneLightmapHeaderFloat4].x ==
          5.0f + static_cast<float>(render::GpuSceneLightmapHighQualityBit |
                                    render::GpuSceneLightmapSkyOcclusionBit));
}

// base pass 묶음은 atlas마다 나뉘고(묶는 텍스처가 다르다) 같은 atlas의 인스턴스는 한 묶음이다.
// 조명을 받지 않는 머티리얼과 다른 pass는 atlas를 싣지 않는다.
TEST(InstanceBatches_BasePassSplitsByLightmapAtlas) {
    constexpr render::RenderMaterialId LitMaterial{SlotHandle{1, 1}};
    constexpr render::RenderMaterialId LitSections[] = {LitMaterial};
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    renderer_test::TestMaterial lit(bench.allocator, options);
    REQUIRE((lit.ready && bench.materials.table.Add(LitMaterial, lit.Desc())));
    REQUIRE(bench.atlases.Add(Atlas(1), AtlasDesc()));
    render::RenderInstanceDesc plain = bench.Desc();
    render::RenderInstanceDesc first = bench.Desc(Atlas(0));
    render::RenderInstanceDesc second = bench.Desc(Atlas(1));
    for (render::RenderInstanceDesc* desc : {&plain, &first, &second}) {
        desc->sectionMaterials = LitSections;
    }

    // 마지막 인스턴스는 Unlit 머티리얼(DrawMaterialId)에 라이트맵 값을 가졌다.
    const RenderInstanceAdd adds[] = {{Instance(0), plain},
                                      {Instance(1), first},
                                      {Instance(2), second},
                                      {Instance(3), first},
                                      {Instance(4), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(adds));
    const uint32 rows[] = {0, 1, 2, 3, 4};
    const auto batches = [&](render::MeshPass pass) noexcept {
        Array<uint32> indices(bench.allocator);
        Array<render::InstanceBatch> result(bench.allocator);
        CHECK(render::AppendInstanceBatches(bench.scene, bench.gpu, rows, pass, 1024,
                                            bench.allocator, indices, result));
        return result;
    };

    const Array<render::InstanceBatch> base = batches(render::MeshPass::BasePass);
    REQUIRE(base.Size() == 4);
    uint32 firstAtlasInstances = 0;
    uint32 secondAtlasInstances = 0;
    uint32 unlitInstances = 0;
    for (const render::InstanceBatch& batch : base) {
        if (batch.lightmapAtlas == Atlas(0)) {
            firstAtlasInstances += batch.count;
        } else if (batch.lightmapAtlas == Atlas(1)) {
            secondAtlasInstances += batch.count;
        } else {
            CHECK(batch.lightmapAtlas.IsNull());
            unlitInstances += batch.count;
        }

        // UV 채널 1은 첫 정점 스트림의 쌍이다.
        CHECK(batch.lightmapTexCoordPair == 0);
    }

    CHECK(firstAtlasInstances == 2);
    CHECK(secondAtlasInstances == 1);
    CHECK(unlitInstances == 2);
    for (const render::InstanceBatch& batch : batches(render::MeshPass::PositionDepth)) {
        CHECK(batch.lightmapAtlas.IsNull());
    }
}

// 투명과 물 묶음도 atlas와 UV 쌍을 싣는다(30.7절 RS7e5b). 조명을 받지 않는 투명 머티리얼은 싣지
// 않는다.
TEST(InstanceBatches_TranslucentAndWaterCarryTheLightmapAtlas) {
    constexpr render::RenderMaterialId GlassMaterial{SlotHandle{1, 1}};
    constexpr render::RenderMaterialId GlowMaterial{SlotHandle{2, 1}};
    constexpr render::RenderMaterialId WaterMaterial{SlotHandle{3, 1}};
    constexpr render::RenderMaterialId GlassSections[] = {GlassMaterial};
    constexpr render::RenderMaterialId GlowSections[] = {GlowMaterial};
    constexpr render::RenderMaterialId WaterSections[] = {WaterMaterial};
    Bench bench;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial glow(bench.allocator, options);
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    renderer_test::TestMaterial glass(bench.allocator, options);
    options.blendMode = BlendMode::Opaque;
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    renderer_test::TestMaterial water(bench.allocator, options);
    REQUIRE((glow.ready && bench.materials.table.Add(GlowMaterial, glow.Desc())));
    REQUIRE((glass.ready && bench.materials.table.Add(GlassMaterial, glass.Desc())));
    REQUIRE((water.ready && bench.materials.table.Add(WaterMaterial, water.Desc())));

    render::RenderInstanceDesc bakedGlass = bench.Desc(Atlas(0));
    bakedGlass.sectionMaterials = GlassSections;
    render::RenderInstanceDesc plainGlass = bench.Desc();
    plainGlass.sectionMaterials = GlassSections;
    render::RenderInstanceDesc bakedGlow = bench.Desc(Atlas(0));
    bakedGlow.sectionMaterials = GlowSections;
    render::RenderInstanceDesc bakedWater = bench.Desc(Atlas(0));
    bakedWater.sectionMaterials = WaterSections;
    const RenderInstanceAdd adds[] = {{Instance(0), bakedGlass},
                                      {Instance(1), plainGlass},
                                      {Instance(2), bakedGlow},
                                      {Instance(3), bakedWater}};
    REQUIRE(bench.Add(adds));

    // 투명 묶음은 인스턴스마다 하나다.
    const auto translucentBatch = [&](uint32 row) noexcept {
        Array<uint32> indices(bench.allocator);
        Array<render::InstanceBatch> result(bench.allocator);
        CHECK(render::AppendTranslucentBatches(bench.scene, bench.gpu, Span<const uint32>(&row, 1),
                                               render::MeshPass::Translucent, Vec3d(), 1024,
                                               bench.allocator, indices, result));
        CHECK(result.Size() == 1);
        return result.Size() == 1 ? result[0] : render::InstanceBatch{};
    };
    CHECK(translucentBatch(0).lightmapAtlas == Atlas(0));
    CHECK(translucentBatch(0).lightmapTexCoordPair == 0);
    CHECK(translucentBatch(1).lightmapAtlas.IsNull());
    CHECK(translucentBatch(2).lightmapAtlas.IsNull());

    const uint32 rows[] = {0, 1, 2, 3};
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> waterBatches(bench.allocator);
    REQUIRE(render::AppendInstanceBatches(bench.scene, bench.gpu, rows,
                                          render::MeshPass::SingleLayerWater, 1024, bench.allocator,
                                          indices, waterBatches));
    REQUIRE(waterBatches.Size() == 1);
    CHECK(waterBatches[0].lightmapAtlas == Atlas(0));
}

// 변환만 바뀌면 인스턴스 행만 다시 올리고, 라이트맵 행 번호는 그대로 남는다.
TEST(GpuScene_MovingALitInstanceKeepsItsLightmapRow) {
    Bench bench;
    const RenderInstanceAdd adds[] = {{Instance(0), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(adds));
    render::RenderInstanceTransform moved;
    moved.id = Instance(0);
    moved.localToWorld = Mat4d::Translation(Vec3d(10.0, 0.0, 0.0));
    SceneChangeList changes;
    changes.transforms = Span<const render::RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.Uploaded(0) != nullptr);
    CHECK(HasLightmapFlag(bench.Uploaded(0)));
    CHECK(bench.Uploaded(1) == nullptr);
}

// 두 행은 함께 격리되고 해제 표시로 올라가며, 격리가 끝난 뒤에만 다시 쓴다.
TEST(GpuScene_LightmapRowIsQuarantinedWithTheInstance) {
    Bench bench;
    const RenderInstanceAdd first[] = {{Instance(0), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(first));
    REQUIRE(bench.Remove(Instance(0)));
    CHECK(bench.gpu.QuarantinedCount() == 2);
    CHECK(bench.gpu.LightmapRowOf(0) == NoGpuSceneRow);
    REQUIRE(bench.Uploaded(1) != nullptr);
    CHECK(bench.Uploaded(1)[render::GpuSceneLightmapCoordinateFloat4].x == 0.0f);

    const RenderInstanceAdd second[] = {{Instance(0, 2), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(second));
    CHECK(bench.gpu.GpuRowOf(0) == 2 && bench.gpu.LightmapRowOf(0) == 3);

    const RenderInstanceAdd third[] = {{Instance(1), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(third));
    CHECK(bench.gpu.GpuRowOf(1) == 0 && bench.gpu.LightmapRowOf(1) == 1);
}

// 행이 하나만 남으면 라이트맵 인스턴스는 기다리고, 라이트맵 없는 인스턴스는 그 행을 받는다.
TEST(GpuScene_LitInstanceWaitsForTwoRows) {
    Bench bench(2);
    const RenderInstanceAdd adds[] = {{Instance(0), bench.Desc()},
                                      {Instance(1), bench.Desc(Atlas(0))}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.gpu.GpuRowOf(1) == NoGpuSceneRow && bench.gpu.LightmapRowOf(1) == NoGpuSceneRow);
    CHECK(bench.gpu.WaitingRows().Size() == 1);

    REQUIRE(bench.Remove(Instance(0)));
    for (uint32 frame = 0; frame < FrameSlots; ++frame) {
        CHECK(bench.gpu.GpuRowOf(1) == NoGpuSceneRow);
        REQUIRE(bench.Apply(SceneChangeList{}));
    }

    CHECK(bench.gpu.GpuRowOf(1) != NoGpuSceneRow && bench.gpu.LightmapRowOf(1) != NoGpuSceneRow);
    CHECK(bench.gpu.WaitingRows().IsEmpty());
}

// 올리지 못한 프레임 뒤의 재동기화는 두 행을 모두 다시 올린다. 그 사이 같은 자리에 라이트맵을 가진
// 인스턴스가 들어와도 라이트맵 행을 받는다.
TEST(GpuScene_ResyncRestoresLightmapRows) {
    Bench bench;
    const RenderInstanceAdd first[] = {{Instance(0), bench.Desc(Atlas(0))},
                                       {Instance(1), bench.Desc()}};
    REQUIRE(bench.Add(first, false));
    REQUIRE(bench.gpu.NeedsResync());
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.Uploaded(bench.gpu.GpuRowOf(0)) != nullptr);
    CHECK(bench.Uploaded(bench.gpu.LightmapRowOf(0)) != nullptr);
    CHECK(bench.gpu.QuarantinedCount() == 0);

    // 장면만 바뀌고 GPU Scene이 그 프레임을 보지 못했다: 행 0은 라이트맵을 잃고 행 1은 얻는다.
    const RenderInstanceId removes[] = {Instance(0), Instance(1)};
    const RenderInstanceAdd swapped[] = {{Instance(0, 2), bench.Desc()},
                                         {Instance(1, 2), bench.Desc(Atlas(0))}};
    SceneChangeList changes;
    changes.removes = removes;
    changes.adds = swapped;
    ++bench.frame;
    REQUIRE(bench.scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, bench.frame));
    REQUIRE(bench.Apply(SceneChangeList{}, false));
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.gpu.LightmapRowOf(0) == NoGpuSceneRow);
    REQUIRE(bench.gpu.GpuRowOf(1) != NoGpuSceneRow);
    REQUIRE(bench.gpu.LightmapRowOf(1) != NoGpuSceneRow);
    const shader::ShaderFloat4* lit = bench.Uploaded(bench.gpu.GpuRowOf(1));
    REQUIRE(lit != nullptr);
    CHECK(HasLightmapFlag(lit) && bench.gpu.LightmapRowOf(1) == bench.gpu.GpuRowOf(1) + 1);
    CHECK(bench.Uploaded(bench.gpu.LightmapRowOf(1)) != nullptr);
}

} // namespace render_lightmap_tests_file
