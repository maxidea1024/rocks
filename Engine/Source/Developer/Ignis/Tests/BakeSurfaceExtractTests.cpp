// 추출한 장면의 표면 시험이다(Docs/Design/Ignis 14.9.7절 "표면 데이터" — IG4a5c): Cornell box의
// 재질 공간 표면이 머티리얼 상수 색과 같음, emissive, 라이트맵 격자와 정점 평가(UV1을 색으로 쓰는
// 머티리얼), 도메인 대체·Volume 값, 막힌 추출의 빈 표면, 나누는 방법(worker·상한)과 관계없는 byte.
#include "../Private/Surface/BakeSurfacePlan.h"
#include "../Private/Surface/BakeSurfaceTexel.h"
#include "IgnisMaterialExtractFixture.h"

#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <RenderData/MaterialEnums.h>

using namespace rocks;
namespace bake_surface_extract_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using bake_surface::StoredBakeChannelValue;

namespace {

// 라이트맵 UV 채널(Cornell 육면체의 UV 1)을 U로 읽는 머티리얼이다.
constexpr uint64 LightmapUvMaterial = 60;
constexpr uint64 GlowMaterial = 61;
constexpr uint64 DecalMaterial = 62;
constexpr uint64 VolumeMaterial = 63;
constexpr uint64 UnknownMaterial = 0xdead;
constexpr int32 LightmapUvChannel = 1;
constexpr LinearColor GlowColor(4.0f, 2.0f, 0.5f, 1.0f);
// 표면이 하나도 이어지지 않는 상한이다(표면·텍스처마다 한 묶음).
constexpr uint64 SmallestWorkingBytes = 1;
constexpr Vec3d IsmPlace(3000.0, 0.0, 0.0);
constexpr double IsmSize = 10.0;
constexpr uint32 ColorComponents = 3;
constexpr uint8 AbsentComponents = 0;

const BakeMaterialSurface* FindSurface(const BakeExtractResult& result, AssetId material) noexcept {
    const BakeScene& scene = result.scene;
    if (scene.materialSurfaces.Size() != scene.materialCombos.Size()) {
        return nullptr;
    }

    for (usize index = 0; index < scene.materialCombos.Size(); ++index) {
        if (scene.materialCombos[index].material == material) {
            return &scene.materialSurfaces[index];
        }
    }

    return nullptr;
}

// 색 채널의 모든 원소가 color를 float16으로 담은 값인지다.
bool IsSolid(const BakeSurfaceImage& image, const LinearColor& color) noexcept {
    const uint16 expected[] = {StoredBakeChannelValue(color.r), StoredBakeChannelValue(color.g),
                               StoredBakeChannelValue(color.b)};
    if (image.components != ColorComponents || image.values.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < image.values.Size(); ++index) {
        if (image.values[index] != expected[index % ColorComponents]) {
            printf("  value %zu is 0x%04x, expected 0x%04x\n", static_cast<size_t>(index),
                   static_cast<unsigned>(image.values[index]),
                   static_cast<unsigned>(expected[index % ColorComponents]));
            return false;
        }
    }

    return true;
}

// Floor에 UV1 머티리얼, Ceiling에 emissive 머티리얼을 쓰고 UV1 머티리얼의 ISM 하나를 더한다(재질
// 공간·격자·정점 평가가 모두 있는 장면).
bool BuildMixedScene(Fixture& fixture, ObjectHandle& ism) noexcept {
    const AssetId uv = TestMaterialId(LightmapUvMaterial);
    if (!fixture.Build() ||
        !MakeTexCoordMaterial(fixture, uv, "/Game/Ignis/M_LightmapUv", LightmapUvChannel) ||
        !MakeTestMaterial(fixture.set, TestMaterialId(GlowMaterial), "/Game/Ignis/M_Glow",
                          [](TestMaterialGraph& graph, Material&) noexcept {
                              material::Constant3Properties glow;
                              glow.constant = GlowColor;
                              const Guid node = TestMaterialNode(1);
                              if (auto added = graph.Add(node, "Material.Constant3", glow);
                                  !added) {
                                  return added;
                              }

                              return graph.ToSurface(node, "EmissiveColor");
                          }) ||
        !UseMaterial(fixture, CornellPart::Floor, uv) ||
        !UseMaterial(fixture, CornellPart::Ceiling, TestMaterialId(GlowMaterial))) {
        return false;
    }

    const Transform place(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0),
                          Vec3d(IsmSize, IsmSize, IsmSize));
    ism = fixture.SpawnIsm(fixture.scene.level, IsmPlace, Span<const Transform>(&place, 1));
    SoftObjectRef<MaterialBase> reference(fixture.env.allocator);
    return !ism.IsNull() && reference.TryAssign(uv, "").IsOk() &&
           fixture.Edit<InstancedStaticMeshComponent>(
               ism, [&](InstancedStaticMeshComponent& component) noexcept {
                   return component.SetMaterial(0, reference);
               });
}

} // namespace

// Cornell box 세 색은 재질 공간이고 albedo의 모든 texel이 머티리얼 색이다. emissive는 0, 노멀은
// (0, 0, 1)이다.
TEST(BakeSurfaceExtract_CornellBox) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.materialSurfaces.Size() == 3);
    CHECK(result.scene.instanceSurfaces.IsEmpty());
    const struct {
        AssetId material;
        LinearColor color;
    } walls[] = {{Materials.white, CornellWhite},
                 {Materials.red, CornellRed},
                 {Materials.green, CornellGreen}};
    for (const auto& wall : walls) {
        const BakeMaterialSurface* surface = FindSurface(result, wall.material);
        REQUIRE(surface != nullptr);
        CHECK(surface->blendMode == BakeBlendMode::Opaque);
        CHECK(!surface->castShadowAsMasked);
        CHECK(surface->channels.albedo.size == bake_surface::BakeColorChannelBaseSize);
        CHECK(IsSolid(surface->channels.albedo, wall.color));
        CHECK(IsSolid(surface->channels.emissive, LinearColor(0.0f, 0.0f, 0.0f, 1.0f)));
        CHECK(surface->channels.normal.size == bake_surface::BakeDetailChannelBaseSize);
        CHECK(IsSolid(surface->channels.normal, LinearColor(0.0f, 0.0f, 1.0f, 1.0f)));
        CHECK(surface->channels.opacity.components == AbsentComponents);
        CHECK(surface->channels.transmission.components == AbsentComponents);
    }
}

// emissive 머티리얼의 값은 1을 넘어도 그대로다. UV1을 읽는 조합의 재질 공간 채널은 없고, 할당이
// 있는 Floor는 라이트맵 격자, 할당이 없는 ISM은 정점마다 값이다.
TEST(BakeSurfaceExtract_InstanceSpace) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);

    const BakeMaterialSurface* glow = FindSurface(result, TestMaterialId(GlowMaterial));
    REQUIRE(glow != nullptr);
    CHECK(IsSolid(glow->channels.emissive, GlowColor));
    const BakeMaterialSurface* uv = FindSurface(result, TestMaterialId(LightmapUvMaterial));
    REQUIRE(uv != nullptr);
    CHECK(!uv->channels.albedo.IsPresent() && !uv->channels.emissive.IsPresent() &&
          !uv->channels.normal.IsPresent());

    const BakeScene& scene = result.scene;
    REQUIRE(scene.instanceSurfaces.Size() == 2);
    CHECK(scene.instanceSurfaces[0].instance < scene.instanceSurfaces[1].instance);
    const LightBakeKey ismKey = fixture.KeyOf(ism);
    usize grids = 0;
    usize vertices = 0;
    for (const BakeInstanceSurface& surface : scene.instanceSurfaces) {
        CHECK(surface.section == 0);
        const BakeInstance& instance = scene.instances[surface.instance];
        const BakeMesh& mesh = scene.meshes[instance.mesh];
        const BakeSurfaceImage& albedo = surface.channels.albedo;
        if (instance.key == ismKey) {
            ++vertices;
            CHECK(surface.sampling == BakeSurfaceSampling::Vertex);
            REQUIRE(albedo.size == mesh.positions.Size());
            REQUIRE(albedo.values.Size() == mesh.positions.Size() * ColorComponents);
            REQUIRE(mesh.lightmapUvs.Size() == mesh.positions.Size());
            for (usize vertex = 0; vertex < mesh.positions.Size(); ++vertex) {
                CHECK(albedo.values[vertex * ColorComponents] ==
                      StoredBakeChannelValue(mesh.lightmapUvs[vertex].x));
            }

            continue;
        }

        ++grids;
        CHECK(instance.key == fixture.PartKey(CornellPart::Floor));
        CHECK(surface.sampling == BakeSurfaceSampling::Grid);
        const uint32 side = BakeInstanceGridSize(static_cast<uint32>(CornellWallResolution));
        REQUIRE(albedo.size == side);
        REQUIRE(albedo.values.Size() == static_cast<usize>(side) * side * ColorComponents);
        // 중심이 덮인 texel의 U는 texel 중심이다. 육면체 여섯 면이 격자의 1/4 넘게 덮는다.
        usize centered = 0;
        for (uint32 y = 0; y < side; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                const usize element = (static_cast<usize>(y) * side + x) * ColorComponents;
                const float value = Float16::FromBits(albedo.values[element]).ToFloat();
                const float center = (static_cast<float>(x) + 0.5f) / static_cast<float>(side);
                centered += math::Abs(value - center) <= Tolerance ? 1 : 0;
            }
        }

        CHECK(centered * 4 > static_cast<usize>(side) * side);
    }

    CHECK(grids == 1);
    CHECK(vertices == 1);
}

// 메시에 그리지 않는 도메인은 엔진 기본 머티리얼의 값이고(원래 색이 아니다), Volume은 빛이 그대로
// 지나간다.
TEST(BakeSurfaceExtract_Domains) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const struct {
        uint64 number;
        StringView path;
        MaterialDomain domain;
    } cases[] = {{DecalMaterial, "/Game/Ignis/M_Decal", MaterialDomain::DeferredDecal},
                 {VolumeMaterial, "/Game/Ignis/M_Volume", MaterialDomain::Volume}};
    for (const auto& item : cases) {
        const AssetId id = TestMaterialId(item.number);
        REQUIRE(MakeTestMaterial(
            fixture.set, id, item.path, [&](TestMaterialGraph& graph, Material& value) noexcept {
                value.traits.domain = item.domain;
                material::Constant3Properties color;
                color.constant = CornellRed;
                const Guid node = TestMaterialNode(1);
                if (auto added = graph.Add(node, "Material.Constant3", color); !added) {
                    return added;
                }

                return graph.ToSurface(node, "BaseColor");
            }));
        BakeExtractResult result;
        REQUIRE(ExtractWith(fixture, id, result));
        PrintDiagnostics(result);
        REQUIRE(result.status == BakeExtractStatus::Ok);
        const BakeMaterialSurface* surface = FindSurface(result, id);
        REQUIRE(surface != nullptr);
        if (item.domain == MaterialDomain::Volume) {
            const LinearColor white(1.0f, 1.0f, 1.0f, 1.0f);
            CHECK(IsSolid(surface->channels.transmission, white));
            CHECK(IsSolid(surface->channels.emissive, LinearColor(0.0f, 0.0f, 0.0f, 1.0f)));
            CHECK(!surface->channels.albedo.IsPresent());
        } else {
            // 시험 기본 머티리얼은 흰색이다.
            CHECK(IsSolid(surface->channels.albedo, CornellWhite));
        }
    }
}

// Error 진단이 있으면 평가하지 않고 표면을 비워 둔다.
TEST(BakeSurfaceExtract_BlockedHasNoSurfaces) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult result;
    REQUIRE(ExtractWith(fixture, TestMaterialId(UnknownMaterial), result));
    CHECK(result.status == BakeExtractStatus::Blocked);
    CHECK(!result.scene.materialCombos.IsEmpty());
    CHECK(result.scene.materialSurfaces.IsEmpty());
    CHECK(result.scene.instanceSurfaces.IsEmpty());
}

// worker 수와 작업 자료 상한이 달라도 장면 byte가 같다.
TEST(BakeSurfaceExtract_SameBytesHoweverSplit) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    BakeExtractResult serial;
    REQUIRE(fixture.Extract(serial).IsOk());
    REQUIRE(serial.status == BakeExtractStatus::Ok);
    const ContentHash revision = RevisionOf(serial);

    WorkerScheduler workers(fixture.env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = TestWorkerCount;
    REQUIRE(workers.Start(config));
    const struct {
        bool parallel;
        bool small;
    } cases[] = {{false, true}, {true, false}, {true, true}};
    for (const auto& item : cases) {
        BakeExtractOptions options = fixture.Options();
        options.scheduler = item.parallel ? &workers : nullptr;
        if (item.small) {
            options.textureWorkingBytes = SmallestWorkingBytes;
            options.surfaceWorkingBytes = SmallestWorkingBytes;
        }

        BakeExtractResult result;
        CHECK(ExtractBakeScene(fixture.GetWorld(), options, result).IsOk());
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(RevisionOf(result) == revision);
    }

    CHECK(workers.Shutdown().IsOk());
}

} // namespace bake_surface_extract_tests_file
