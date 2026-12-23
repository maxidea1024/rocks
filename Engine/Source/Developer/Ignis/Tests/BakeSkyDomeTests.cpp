// CapturedScene 하늘의 sky 재질 시험이다(Docs/Design/Ignis 14.14.9절): 방향, cube 표본과 에너지,
// 위치와 화면 값, 앞뒤, 대기와 광원 노드, 덮기와 가리기, 스위치, 조건. 문맥 값마다의 대조는
// BakeSkyMaterialTests.cpp이고 진단과 지문은 BakeSkyDomeExtractTests.cpp다.
#include "IgnisSkyDomeFixture.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.generated.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.h>
#include <MaterialSchema/Nodes/Sky/SkyAtmosphereLightDirectionProperties.generated.h>
#include <MaterialSchema/Nodes/Sky/SkyAtmosphereLightDirectionProperties.h>
#include <MaterialSchema/Nodes/Sky/SkyAtmosphereLightIlluminanceProperties.generated.h>
#include <MaterialSchema/Nodes/Sky/SkyAtmosphereLightIlluminanceProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameterCubeProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameterCubeProperties.h>

#include <stdio.h>

using namespace rocks;
namespace bake_sky_dome_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

constexpr AssetId OtherId = TestMaterialId(401);
constexpr AssetId ThirdId = TestMaterialId(402);
constexpr LinearColor Bright(3.0f, 2.0f, 1.0f);
constexpr LinearColor Dim(0.25f, 0.5f, 0.75f);
// texel 안에서 방향이 변하는 몫이다(16 texel 면).
constexpr double DirectionTolerance = 0.02;

Vec3d DirectionValue(const Vec3d& direction) noexcept {
    return direction * 0.5 + Vec3d(0.5, 0.5, 0.5);
}

bool MakeDirectionDome(Fixture& fixture, AssetId id = DomeId,
                       StringView path = "/Game/Ignis/M_Dome") noexcept {
    return MakeDomeMaterial(fixture, id, path, [](DomeGraph& dome, Material&) noexcept {
        dome.Emit(dome.DirectionColor());
    });
}

// 시선 방향의 색을 내는 돔의 cube는 texel 방향의 색이다. 돔의 크기와 중심은 상관없다.
TEST(BakeSkyDome_Direction) {
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeDirectionDome(fixture)));
    const ObjectHandle dome = fixture.AddDome();
    REQUIRE(!dome.IsNull());
    const Optional<BakeSky> centered = DomeSky(fixture);
    CHECK(SkyNear(centered, DirectionTolerance, DirectionValue));
    REQUIRE(fixture.Edit<StaticMeshComponent>(dome, [](StaticMeshComponent& value) noexcept {
        if (auto moved = value.SetRelativeLocation(Vec3d(300.0, -200.0, 100.0)); !moved) {
            return moved;
        }

        return value.SetRelativeScale(Vec3d(-7000.0, 9000.0, 8000.0));
    }));
    const Optional<BakeSky> shifted = DomeSky(fixture);
    CHECK(SkyNear(shifted, DirectionTolerance, DirectionValue));
}

// 한 줄의 광선이 여러 인스턴스에 나뉘어 닿아도 값이 자기 자리에 온다. 구운 표면은 값이 하나라
// 다르다.
TEST(BakeSkyDome_SplitInstances) {
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeDirectionDome(fixture) &&
             MakeDomeMaterial(fixture, OtherId, "/Game/Ignis/M_DomeSwapped",
                              [](DomeGraph& dome, Material&) noexcept {
                                  // 1 − 방향색이다.
                                  dome.Emit(dome.Bias(dome.Node("Material.CameraVector"), "Result",
                                                      0.5f));
                              })));
    // +X 면을 넷으로 나눈다. 대각선끼리 재질이 같다.
    constexpr double Half = FarSize * 0.5;
    for (const double y : {-0.5, 0.5}) {
        for (const double z : {-0.5, 0.5}) {
            REQUIRE(!fixture
                         .AddBox(Vec3d(FarDistance + FarThickness * 0.5, y * Half, z * Half),
                                 Vec3d(FarThickness, Half, Half), y * z > 0.0 ? DomeId : OtherId)
                         .IsNull());
        }
    }

    const Optional<BakeSky> sky = DomeSky(fixture);
    REQUIRE(sky.HasValue());
    ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
        const Vec3d direction = texel.Direction(SkyCubeSize);
        if (texel.face != 0) {
            return;
        }

        const Vec3d expected = direction.y * direction.z > 0.0 ? DirectionValue(direction)
                                                               : DirectionValue(-direction);
        CHECK(NearAbsolute(SkyValue(sky.Value(), texel), expected, DirectionTolerance));
    });
}

// 시선 방향으로 TextureCube를 읽는 HDRI 돔 재질이다.
bool MakeCubeDome(Fixture& fixture, AssetId texture) noexcept {
    return MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeHdri",
                            [&](DomeGraph& dome, Material&) noexcept {
                                material::TextureSampleParameterCubeProperties sample(
                                    dome.graph.registry.ObjectAllocator());
                                sample.texture.assetId = texture;
                                sample.parameterId = Guid{TestMaterialGraphHigh, 0x997};
                                auto name = dome.graph.registry.Names()->TryIntern("Hdri");
                                if (!name) {
                                    dome.status = Result<void>::Failure(name.Error());
                                    return;
                                }

                                sample.parameterName = name.Value();
                                const Guid node =
                                    dome.Node("Material.TextureSampleParameterCube", sample);
                                const Guid view = dome.Binary(
                                    "Material.Multiply", dome.Node("Material.CameraVector"),
                                    "Result", dome.Scalar(-1.0f), "Result");
                                dome.Link(view, "Result", node, "Coordinates");
                                dome.Emit(node, "RGB");
                            }) &&
           SyncReferences(fixture, DomeId);
}

// 면마다 색이 다른 cube의 돔이다.
TEST(BakeSkyDome_CubeFaces) {
    constexpr uint32 Side = 4;
    constexpr LinearColor Faces[bake_texture::BakeCubeFaces] = {
        LinearColor(1.0f, 0.0f, 0.0f), LinearColor(0.0f, 1.0f, 0.0f),
        LinearColor(0.0f, 0.0f, 1.0f), LinearColor(1.0f, 1.0f, 0.0f),
        LinearColor(0.0f, 1.0f, 1.0f), LinearColor(2.0f, 0.0f, 3.0f)};
    DomeFixture fixture;
    REQUIRE(fixture.ready);
    LinearColor texels[Side * Side * bake_texture::BakeCubeFaces];
    for (usize index = 0; index < Side * Side * bake_texture::BakeCubeFaces; ++index) {
        texels[index] = Faces[index / (Side * Side)];
    }

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/T_DomeFaces";
    spec.size = Side;
    spec.texels = texels;
    auto texture = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(texture));
    REQUIRE((MakeCubeDome(fixture, texture.Value()) && !fixture.AddDome().IsNull()));
    const Optional<BakeSky> sky = DomeSky(fixture);
    REQUIRE(sky.HasValue());
    for (uint32 face = 0; face < bake_texture::BakeCubeFaces; ++face) {
        // 가장자리의 bilinear에서 먼 가운데다.
        CHECK(NearAbsolute(SkyValue(sky.Value(), SkyTexel{face, SkyCubeSize / 2, SkyCubeSize / 2}),
                           ToVec3d(Faces[face]), 1.0e-5));
    }
}

// 작고 밝은 원반들이 있는 cube의 총에너지는 원본과 5% 안에서 같다(mip 0과 표본 64개 — IGD94).
TEST(BakeSkyDome_CubeEnergy) {
    constexpr uint32 Side = 256;
    constexpr double DiskRadius = 4.0;
    constexpr double DiskValue = 1000.0;
    constexpr uint32 DisksPerSide = 2;
    constexpr usize FaceTexels = static_cast<usize>(Side) * Side;
    DomeFixture fixture;
    REQUIRE(fixture.ready);
    Array<LinearColor> texels(fixture.env.allocator);
    REQUIRE(texels.TryResize(FaceTexels * bake_texture::BakeCubeFaces).IsOk());
    // texel의 입체각에 비례하는 무게다(면의 중심이 1).
    const auto weightOf = [](uint32 x, uint32 y, uint32 size) noexcept {
        const double u = (x + 0.5) * 2.0 / size - 1.0;
        const double v = (y + 0.5) * 2.0 / size - 1.0;
        const double length = platform::PlatformMath::Sqrt(1.0 + u * u + v * v);
        return 4.0 / (length * length * length * size * size);
    };
    double expected = 0.0;
    for (usize index = 0; index < texels.Size(); ++index) {
        const uint32 x = static_cast<uint32>(index % Side);
        const uint32 y = static_cast<uint32>(index % FaceTexels / Side);
        // 원반의 가운데는 texel 격자와 어긋난다.
        constexpr double Pitch = static_cast<double>(Side) / DisksPerSide;
        const auto offset = [](uint32 texel) noexcept {
            const double at = texel + 0.5;
            return at - platform::PlatformMath::Floor(at / Pitch) * Pitch - Pitch * 0.37;
        };
        const double dx = offset(x);
        const double dy = offset(y);
        const bool isLit = dx * dx + dy * dy <= DiskRadius * DiskRadius;
        texels[index] = isLit ? LinearColor(static_cast<float>(DiskValue), 0.0f, 0.0f)
                              : LinearColor(0.0f, 0.0f, 0.0f);
        expected += isLit ? DiskValue * weightOf(x, y, Side) : 0.0;
    }

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/T_DomeDisks";
    spec.size = Side;
    spec.texels = texels.View();
    auto texture = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(texture));
    REQUIRE((MakeCubeDome(fixture, texture.Value()) && !fixture.AddDome().IsNull()));
    const Optional<BakeSky> sky = DomeSky(fixture);
    REQUIRE(sky.HasValue());
    double baked = 0.0;
    ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
        baked += SkyValue(sky.Value(), texel).x * weightOf(texel.x, texel.y, SkyCubeSize);
    });
    printf("  energy %.6f, source %.6f\n", baked, expected);
    CHECK((expected > 0.0 && math::Abs(baked - expected) <= 0.05 * expected));
}

// world 위치의 무늬는 sky light가 원점에서 1e7 cm 떨어져도 같다(double 계산). 무늬의 주기가 그
// 거리를 나눈다.
TEST(BakeSkyDome_FarFromOrigin) {
    constexpr double Remote = 1.0e7;
    DomeFixture fixture;
    REQUIRE(
        (fixture.ready &&
         MakeDomeMaterial(
             fixture, DomeId, "/Game/Ignis/M_DomeWorld", [](DomeGraph& dome, Material&) noexcept {
                 const Guid scaled =
                     dome.Binary("Material.Multiply", dome.Node("Material.WorldPosition"), "XYZ",
                                 dome.Scalar(1.0f / 8000.0f), "Result");
                 const Guid part = dome.Node("Material.Frac");
                 dome.Link(scaled, "Result", part, "Input");
                 // f − f²이라 주기의 이음매에서 끊기지 않는다.
                 const Guid square =
                     dome.Binary("Material.Multiply", part, "Result", part, "Result");
                 dome.Emit(dome.Binary("Material.Subtract", part, "Result", square, "Result"));
             })));
    const ObjectHandle dome = fixture.AddDome();
    REQUIRE(!dome.IsNull());
    const Optional<BakeSky> origin = DomeSky(fixture);
    REQUIRE(origin.HasValue());
    const Vec3d offset(Remote, -Remote, 0.0);
    REQUIRE(fixture.Edit<StaticMeshComponent>(dome, [&](StaticMeshComponent& value) noexcept {
        return value.SetRelativeLocation(offset);
    }));
    REQUIRE(fixture.EditSky(
        [&](SkyLightComponent& sky) noexcept { return sky.SetRelativeLocation(offset); }));
    const Optional<BakeSky> remote = DomeSky(fixture);
    REQUIRE(remote.HasValue());
    double largest = 0.0;
    ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
        const Vec3d value = SkyValue(origin.Value(), texel);
        largest = math::Max(largest, value.x);
        CHECK(NearAbsolute(SkyValue(remote.Value(), texel), value, 1.0e-4));
    });
    CHECK(largest > 0.1);
}

// PixelDepth는 면의 축으로 잰 깊이라 상자 돔의 모든 texel에서 같다. 거리는 다르다.
TEST(BakeSkyDome_PixelDepth) {
    DomeFixture fixture;
    REQUIRE(
        (fixture.ready &&
         MakeDomeMaterial(
             fixture, DomeId, "/Game/Ignis/M_DomeDepth", [](DomeGraph& dome, Material&) noexcept {
                 dome.Emit(dome.Binary("Material.Multiply", dome.Node("Material.PixelDepth"),
                                       "Result", dome.Color(LinearColor(0.001f, 0.002f, 0.004f)),
                                       "Result"));
             })));
    REQUIRE(!fixture.AddDome().IsNull());
    CHECK(SkyNear(DomeSky(fixture), 1.0e-3, [](const Vec3d&) noexcept {
        return Vec3d(0.001, 0.002, 0.004) * (DomeSize * 0.5);
    }));
}

// 양면 재질의 상자를 안에서 보면 면이 안쪽을 보는 돔은 앞면이라 TwoSidedSign이 1이고, 바깥을 보는
// 상자는 뒷면이라 −1이다. 음수 scale은 메시와 함께 면도 뒤집어 앞뒤가 그대로다(UE와 같다).
TEST(BakeSkyDome_TwoSidedSign) {
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeSign",
                                               [](DomeGraph& dome, Material& material) noexcept {
                                                   material.traits.twoSided = true;
                                                   const Guid sign = dome.Binary(
                                                       "Material.Multiply",
                                                       dome.Node("Material.TwoSidedSign"), "Result",
                                                       dome.Color(LinearColor(1.0f, 1.0f, 1.0f)),
                                                       "Result");
                                                   dome.Emit(dome.Bias(sign, "Result", 0.25f));
                                               })));
    for (const AssetId source : {fixture.innerBox, fixture.mesh}) {
        const double sign = source == fixture.innerBox ? 0.75 : 0.25;
        for (const double sizeX : {DomeSize, -DomeSize}) {
            const ObjectHandle dome =
                fixture.AddMesh(source, Vec3d(), Vec3d(sizeX, DomeSize, DomeSize), DomeId);
            REQUIRE(!dome.IsNull());
            CHECK(SkyNear(DomeSky(fixture), 1.0e-6,
                          [sign](const Vec3d&) noexcept { return Vec3d(sign, sign, sign); }));
            REQUIRE(
                fixture.Edit<StaticMeshComponent>(dome, [](StaticMeshComponent& value) noexcept {
                    value.SetVisibility(false);
                    return Result<void>::Success();
                }));
        }
    }
}

// SkyAtmosphereViewLuminance만 내는 돔의 cube는 돔 없는 하늘과 LUT 격자의 오차 안에서 같다.
TEST(BakeSkyDome_ReproducesAtmosphere) {
    constexpr double LutTolerance = 0.12;
    DomeFixture fixture;
    REQUIRE((fixture.ready &&
             MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeSky",
                              [](DomeGraph& dome, Material&) noexcept {
                                  // 방향을 잇지 않으면 시선 방향이다.
                                  dome.Emit(dome.Node("Material.SkyAtmosphereViewLuminance"));
                              })));
    REQUIRE((!fixture.AddAtmosphere().IsNull() &&
             !fixture.AddSun(ComponentMobility::Static, 0).IsNull()));
    const Optional<BakeSky> open = DomeSky(fixture);
    REQUIRE(open.HasValue());
    REQUIRE(!fixture.AddDome().IsNull());
    const Optional<BakeSky> dome = DomeSky(fixture);
    REQUIRE(dome.HasValue());
    uint32 compared = 0;
    ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
        // 지평선이 지나는 texel은 LUT의 두 반구가 섞여 다르다.
        if (math::Abs(texel.Direction(SkyCubeSize).z) < 0.15) {
            return;
        }

        ++compared;
        CHECK(NearRelative(SkyValue(dome.Value(), texel), SkyValue(open.Value(), texel),
                           LutTolerance));
    });
    CHECK(compared > 0);
}

// 대기 광원과 주 directional, 고른 하늘빛의 노드는 렌더러 함수의 값이다.
TEST(BakeSkyDome_LightNodes) {
    DomeFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle atmosphere = fixture.AddAtmosphere();
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
    REQUIRE((!atmosphere.IsNull() && !sun.IsNull()));
    const render::RenderLightDesc sunDesc = SunDescOf(fixture, sun);
    const render::RenderLightDesc* const suns[2] = {&sunDesc, nullptr};
    SkyReference reference(fixture.env.allocator);
    const render::RenderSkyAtmosphereDesc desc = AtmosphereDescOf(fixture, atmosphere);
    REQUIRE(reference.Prepare(desc, render::RenderHeightFogDesc(), suns, &sunDesc, Vec3d()));
    const Vec3d ground =
        sunDesc.color * render::ComputeSkyTransmittanceAtGround(desc, sunDesc.direction);
    struct Case {
        const char* node;
        const char* pin;
        Vec3d expected;
    };

    const Case cases[] = {{"Material.SkyAtmosphereDistantLightScatteredLuminance", "Result",
                           reference.DistantLight()},
                          {"Material.SkyAtmosphereLightIlluminanceOnGround", "Result", ground},
                          {"Material.SkyAtmosphereLightDirection", "Result", sunDesc.direction},
                          {"Material.MainDirectionalLight", "Illuminance", ground},
                          {"Material.MainDirectionalLight", "Direction", sunDesc.direction},
                          {"Material.SkyAtmosphereLightDiskLuminance", "Result", Vec3d()}};
    const ObjectHandle dome = fixture.AddDome(Materials.white);
    REQUIRE(!dome.IsNull());
    uint32 number = 0;
    for (const Case& test : cases) {
        const AssetId id = TestMaterialId(410 + number);
        char path[64];
        (void)snprintf(path, sizeof(path), "/Game/Ignis/M_DomeLight%u", number++);
        REQUIRE(MakeDomeMaterial(fixture, id, path, [&](DomeGraph& graph, Material&) noexcept {
            // 방향의 음수 성분이 보이게 1을 더한다.
            graph.Emit(graph.Binary("Material.Add", graph.Node(test.node), test.pin,
                                    graph.Scalar(1.0f), "Result"));
        }));
        SoftObjectRef<MaterialBase> reference2(fixture.env.allocator);
        REQUIRE(reference2.TryAssign(id, "").IsOk());
        REQUIRE(fixture.Edit<StaticMeshComponent>(dome, [&](StaticMeshComponent& value) noexcept {
            return value.SetMaterial(0, reference2);
        }));
        const Optional<BakeSky> sky = DomeSky(fixture);
        REQUIRE(sky.HasValue());
        printf("  %s %s\n", test.node, test.pin);
        CHECK(NearRelative(SkyValue(sky.Value(), Vec3d::UnitZ()),
                           test.expected + Vec3d(1.0, 1.0, 1.0), 1.0e-4));
    }
}

// 점마다의 대기 광원 조도는 그 자리에서 광원 쪽의 투과율이다. 행성에 가린 자리는 0이다. 광원 둘이
// 섞이지 않고, 대기가 없으면 광원의 색 그대로다.
TEST(BakeSkyDome_LightIlluminance) {
    constexpr double RemoteSize = 4.0e6;
    constexpr double LowPitch = -4.0;
    constexpr double SideYaw = 90.0;
    for (const uint32 light : {0u, 1u}) {
        DomeFixture fixture;
        REQUIRE((fixture.ready &&
                 MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeIlluminance",
                                  [light](DomeGraph& dome, Material&) noexcept {
                                      material::SkyAtmosphereLightIlluminanceProperties properties;
                                      properties.lightIndex = static_cast<int32>(light);
                                      const Guid node = dome.Node(
                                          "Material.SkyAtmosphereLightIlluminance", properties);
                                      dome.Link(dome.Node("Material.WorldPosition"), "XYZ", node,
                                                "WorldPosition");
                                      dome.Emit(node);
                                  })));
        const ObjectHandle suns[] = {
            fixture.AddSun(ComponentMobility::Static, 0),
            fixture.AddSun(ComponentMobility::Static, 1, 3.0f, LowPitch, SideYaw)};
        REQUIRE((!suns[0].IsNull() && !suns[1].IsNull() &&
                 !fixture.AddDome(DomeId, Vec3d(), RemoteSize).IsNull()));
        const render::RenderLightDesc descs[] = {SunDescOf(fixture, suns[0]),
                                                 SunDescOf(fixture, suns[1])};
        const Vec3d color = descs[light].color;
        CHECK(SkyNear(DomeSky(fixture), 1.0e-4, [&color](const Vec3d&) noexcept { return color; }));

        const ObjectHandle atmosphere = fixture.AddAtmosphere();
        REQUIRE(!atmosphere.IsNull());
        const render::RenderLightDesc* const pointers[2] = {&descs[0], &descs[1]};
        SkyReference reference(fixture.env.allocator);
        const render::RenderSkyAtmosphereDesc desc = AtmosphereDescOf(fixture, atmosphere);
        REQUIRE(
            reference.Prepare(desc, render::RenderHeightFogDesc(), pointers, &descs[0], Vec3d()));
        const Optional<BakeSky> sky = DomeSky(fixture);
        REQUIRE(sky.HasValue());
        // 위쪽은 밝고, 광원 쪽에서 볼 때 행성 뒤인 아래쪽은 어둡다.
        for (const Vec3d& aim : {Vec3d(0.1, 0.1, 1.0), Vec3d(1.0, 0.3, 0.4), Vec3d(-0.3, -1.0, 0.2),
                                 Vec3d(0.1, 0.1, -1.0)}) {
            const SkyTexel texel = NearestSkyTexel(SkyCubeSize, aim);
            const Vec3d direction = texel.Direction(SkyCubeSize);
            const double largest = math::Max(
                math::Max(math::Abs(direction.x), math::Abs(direction.y)), math::Abs(direction.z));
            const Vec3d positionKm =
                direction * (RemoteSize * 0.5 / largest * render::SkyKilometersPerCentimeter);
            const Vec3d transmittance = reference.TransmittanceToLight(
                light, positionKm + Vec3d(0.0, 0.0, desc.bottomRadiusKm));
            const Vec3d expected = color * transmittance;
            printf("  light %u direction z %g transmittance %g\n", light, direction.z,
                   transmittance.x);
            // 값이 텍스처를 거치지 않으므로 texel 안의 변화만큼만 다르다.
            CHECK(NearAbsolute(SkyValue(sky.Value(), texel), expected, color.x * 0.02));
        }
    }
}

// 대기가 없으면 대기를 읽는 노드는 0이고(공중 원근의 투과율은 1), 광원 0이 없으면 그 방향은 주
// directional의 방향이다. 광원 1은 대신하지 않는다.
TEST(BakeSkyDome_NoAtmosphere) {
    DomeFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, -1);
    const ObjectHandle dome = fixture.AddDome(Materials.white);
    REQUIRE((!sun.IsNull() && !dome.IsNull()));
    const render::RenderLightDesc sunDesc = SunDescOf(fixture, sun);
    uint32 number = 0;
    const auto shows = [&](const Vec3d& expected, auto&& build) noexcept {
        const AssetId id = TestMaterialId(430 + number);
        char path[64];
        (void)snprintf(path, sizeof(path), "/Game/Ignis/M_DomeNoAir%u", number++);
        SoftObjectRef<MaterialBase> assigned(fixture.env.allocator);
        return MakeDomeMaterial(fixture, id, path,
                                [&build](DomeGraph& graph, Material&) noexcept {
                                    // 방향의 음수 성분이 보이게 1을 더한다.
                                    graph.Emit(graph.Binary("Material.Add", build(graph), "Result",
                                                            graph.Scalar(1.0f), "Result"));
                                }) &&
               assigned.TryAssign(id, "").IsOk() &&
               fixture.Edit<StaticMeshComponent>(dome,
                                                 [&](StaticMeshComponent& value) noexcept {
                                                     return value.SetMaterial(0, assigned);
                                                 }) &&
               SkyNear(DomeSky(fixture), 1.0e-4, [&expected](const Vec3d&) noexcept {
                   return expected + Vec3d(1.0, 1.0, 1.0);
               });
    };
    const auto lightDirection = [](DomeGraph& graph, int32 index) noexcept {
        material::SkyAtmosphereLightDirectionProperties properties;
        properties.lightIndex = index;
        return graph.Node("Material.SkyAtmosphereLightDirection", properties);
    };
    CHECK(shows(Vec3d(), [](DomeGraph& graph) noexcept {
        return graph.Node("Material.SkyAtmosphereViewLuminance");
    }));
    CHECK(shows(Vec3d(), [](DomeGraph& graph) noexcept {
        return graph.Node("Material.SkyAtmosphereDistantLightScatteredLuminance");
    }));
    CHECK(shows(Vec3d(), [](DomeGraph& graph) noexcept {
        return graph.Node("Material.SkyAtmosphereLightIlluminanceOnGround");
    }));
    for (const bool isAlpha : {false, true}) {
        const double expected = isAlpha ? 1.0 : 0.0;
        CHECK(shows(Vec3d(expected, expected, expected), [isAlpha](DomeGraph& graph) noexcept {
            material::ComponentMaskProperties mask;
            mask.r = !isAlpha;
            mask.g = !isAlpha;
            mask.b = !isAlpha;
            mask.a = isAlpha;
            const Guid color = graph.Node("Material.ComponentMask", mask);
            graph.Link(graph.Node("Material.SkyAtmosphereAerialPerspective"), "Result", color,
                       "Input");
            return color;
        }));
    }

    CHECK(shows(sunDesc.direction,
                [&lightDirection](DomeGraph& graph) noexcept { return lightDirection(graph, 0); }));
    // 없는 광원의 방향은 위쪽이다(UE DefaultSunDirection).
    CHECK(shows(Vec3d::UnitZ(),
                [&lightDirection](DomeGraph& graph) noexcept { return lightDirection(graph, 1); }));
}

// 공중 원근 노드는 돔까지의 대기다. 카메라 볼륨을 읽으므로 격자의 오차가 있다.
TEST(BakeSkyDome_AerialPerspective) {
    constexpr double RemoteSize = 2.0e6;
    constexpr double VolumeTolerance = 0.1;
    DomeFixture fixture;
    REQUIRE((fixture.ready &&
             MakeDomeMaterial(
                 fixture, DomeId, "/Game/Ignis/M_DomeAir", [](DomeGraph& dome, Material&) noexcept {
                     const Guid air = dome.Node("Material.SkyAtmosphereAerialPerspective");
                     dome.Link(dome.Node("Material.WorldPosition"), "XYZ", air, "WorldPosition");
                     material::ComponentMaskProperties mask;
                     mask.r = true;
                     mask.g = true;
                     mask.b = true;
                     const Guid color = dome.Node("Material.ComponentMask", mask);
                     dome.Link(air, "Result", color, "Input");
                     dome.Emit(color);
                 })));
    const ObjectHandle atmosphere = fixture.AddAtmosphere();
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
    REQUIRE((!atmosphere.IsNull() && !sun.IsNull() &&
             !fixture.AddDome(DomeId, Vec3d(), RemoteSize).IsNull()));
    const render::RenderLightDesc sunDesc = SunDescOf(fixture, sun);
    const render::RenderLightDesc* const suns[2] = {&sunDesc, nullptr};
    SkyReference reference(fixture.env.allocator);
    REQUIRE(reference.Prepare(AtmosphereDescOf(fixture, atmosphere), render::RenderHeightFogDesc(),
                              suns, &sunDesc, Vec3d()));
    const Optional<BakeSky> sky = DomeSky(fixture);
    REQUIRE(sky.HasValue());
    for (const Vec3d& aim : {Vec3d(1.0, 0.1, 0.3), Vec3d(-0.2, 1.0, 0.4), Vec3d(0.1, 0.2, 1.0),
                             Vec3d(-1.0, -0.3, 0.2)}) {
        const SkyTexel texel = NearestSkyTexel(SkyCubeSize, aim);
        const Vec3d direction = texel.Direction(SkyCubeSize);
        const double largest = math::Max(math::Max(math::Abs(direction.x), math::Abs(direction.y)),
                                         math::Abs(direction.z));
        const Vec3d expected = reference.Through(direction, RemoteSize * 0.5 / largest, Vec3d());
        CHECK(expected.x > 0.0);
        CHECK(NearRelative(SkyValue(sky.Value(), texel), expected, VolumeTolerance));
    }
}

// 주 directional: 우선순위가 큰 것, 같으면 밝은 것이다. Static sky light는 Movable을 보지 않는다.
TEST(BakeSkyDome_MainDirectional) {
    const auto material = [](DomeGraph& dome, Material&) noexcept {
        dome.Emit(dome.Node("Material.MainDirectionalLight"), "Illuminance");
    };
    for (const bool isStatic : {true, false}) {
        DomeFixture fixture(isStatic ? ComponentMobility::Static : ComponentMobility::Stationary);
        REQUIRE((fixture.ready &&
                 MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeMain", material) &&
                 !fixture.AddDome().IsNull()));
        const auto seen = [&fixture]() noexcept {
            const Optional<BakeSky> sky = DomeSky(fixture);
            return sky.HasValue() ? SkyValue(sky.Value(), Vec3d::UnitZ()).x : -1.0;
        };
        CHECK(seen() == 0.0);
        const ObjectHandle weak = fixture.AddSun(ComponentMobility::Static, -1, 2.0f);
        const ObjectHandle strong = fixture.AddSun(ComponentMobility::Static, -1, 5.0f);
        const ObjectHandle movable = fixture.AddSun(ComponentMobility::Movable, -1, 7.0f);
        REQUIRE((!weak.IsNull() && !strong.IsNull() && !movable.IsNull()));
        CHECK(math::Abs(seen() - (isStatic ? 5.0 : 7.0)) < 1.0e-4);
        REQUIRE(fixture.EditSun(weak, [](DirectionalLightComponent& light) noexcept {
            return light.SetForwardShadingPriority(1);
        }));
        CHECK(math::Abs(seen() - 2.0) < 1.0e-4);
    }
}

// 돔 앞의 더하는 유리는 돔 위에 더해지고, 돔 뒤의 벽과 유리는 보이지 않는다. 겹친 돔은 가까운
// 쪽이다.
TEST(BakeSkyDome_Occlusion) {
    DomeFixture fixture;
    REQUIRE((
        fixture.ready && MakeDirectionDome(fixture) &&
        MakeSkyMaterial(
            fixture, OtherId, "/Game/Ignis/M_DomeGlass", LinearColor::Black(), Dim,
            [](Material& material) noexcept { material.traits.blendMode = BlendMode::Additive; }) &&
        MakeSkyMaterial(fixture, ThirdId, "/Game/Ignis/M_DomeWall", LinearColor::Black(), Bright)));
    REQUIRE(!fixture.AddDome().IsNull());
    const Optional<BakeSky> plain = DomeSky(fixture);
    REQUIRE(plain.HasValue());
    const auto wallAt = [&fixture](double distance, AssetId material) noexcept {
        return fixture.AddBox(Vec3d(distance, 0.0, 0.0), Vec3d(20.0, 20000.0, 20000.0), material);
    };
    REQUIRE((!wallAt(3000.0, OtherId).IsNull() && !wallAt(4000.0, ThirdId).IsNull() &&
             !fixture.AddDome(DomeId, Vec3d(), 3.0 * DomeSize).IsNull()));
    const Optional<BakeSky> behind = DomeSky(fixture);
    REQUIRE(behind.HasValue());
    CHECK(SameFaces(behind.Value(), plain.Value()));

    REQUIRE(
        !fixture.AddBox(Vec3d(1000.0, 0.0, 0.0), Vec3d(20.0, 3000.0, 3000.0), OtherId).IsNull());
    const Optional<BakeSky> glass = DomeSky(fixture);
    REQUIRE(glass.HasValue());
    CHECK(NearAbsolute(SkyValue(glass.Value(), Vec3d::UnitX()),
                       SkyValue(plain.Value(), Vec3d::UnitX()) + ToVec3d(Dim), 1.0e-3));
    CHECK(NearAbsolute(SkyValue(glass.Value(), -Vec3d::UnitX()),
                       SkyValue(plain.Value(), -Vec3d::UnitX()), 1.0e-6));
}

// 돔에는 안개가 무한 거리로 덮인다. 돔이 덮지 않은 방향은 돔이 없는 하늘 그대로다.
TEST(BakeSkyDome_FogAndOpenSky) {
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeDirectionDome(fixture)));
    const ObjectHandle fog = fixture.AddFog(FogHeight, [](HeightFogSettings& settings) noexcept {
        DenseFog(settings);
        settings.fogDensity = 0.0005f;
        settings.fogHeightFalloff = 0.001f;
    });
    REQUIRE(!fog.IsNull());
    const Optional<BakeSky> open = DomeSky(fixture);
    REQUIRE((open.HasValue() && !fixture.AddFarWall(DomeId).IsNull()));
    const Optional<BakeSky> sky = DomeSky(fixture);
    REQUIRE(sky.HasValue());
    SkyReference reference(fixture.env.allocator);
    const render::RenderLightDesc* const suns[2] = {};
    REQUIRE(reference.Prepare(render::RenderSkyAtmosphereDesc(), FogDescOf(fixture, fog), suns,
                              nullptr, Vec3d()));
    const SkyTexel seen = NearestSkyTexel(SkyCubeSize, Vec3d(1.0, 0.3, 0.4));
    const Vec3d direction = seen.Direction(SkyCubeSize);
    const render::HeightFogSample cover = reference.Fog(direction, render::HeightFogSkyDistance);
    CHECK(cover.transmittance < 1.0);
    CHECK(NearRelative(SkyValue(sky.Value(), seen),
                       cover.color + DirectionValue(direction) * cover.transmittance, 0.03));
    CHECK(SkyValue(sky.Value(), -Vec3d::UnitX()) == SkyValue(open.Value(), -Vec3d::UnitX()));
    CHECK(SkyValue(sky.Value(), Vec3d::UnitZ()) == SkyValue(open.Value(), Vec3d::UnitZ()));
}

// 굽기 pass 스위치는 보통 쪽, 반사 capture 스위치는 capture 쪽이다.
TEST(BakeSkyDome_Switches) {
    struct Case {
        const char* node;
        const char* used;
        const char* unused;
    };

    const Case cases[] = {{"Material.LightBakePassSwitch", "Realtime", "Lightmass"},
                          {"Material.GlobalIlluminationPassSwitch", "Default", "StaticIndirect"},
                          {"Material.ReflectionCaptureSwitch", "Reflection", "Default"}};
    for (const Case& test : cases) {
        DomeFixture fixture;
        REQUIRE((fixture.ready &&
                 MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeSwitch",
                                  [&](DomeGraph& dome, Material&) noexcept {
                                      const Guid pass = dome.Node(test.node);
                                      dome.Link(dome.Color(Dim), "Result", pass, test.used);
                                      dome.Link(dome.Color(Bright), "Result", pass, test.unused);
                                      dome.Emit(pass);
                                  }) &&
                 !fixture.AddDome().IsNull()));
        printf("  %s\n", test.node);
        CHECK(
            SkyNear(DomeSky(fixture), 1.0e-6, [](const Vec3d&) noexcept { return ToVec3d(Dim); }));
    }
}

// Unlit과 lit을 함께 내는 동적 shading model의 isSky 재질은 보통 표면이다. isSky를 끈 것과 같은
// 하늘이다. Lit뿐이거나 반투명인 sky 재질은 번역 오류다(BakeSkyDomeExtract_MaterialErrors).
TEST(BakeSkyDome_MixedModelIsSurface) {
    DomeFixture fixture;
    REQUIRE((fixture.ready &&
             MakeTestMaterial(
                 fixture.set, DomeId, "/Game/Ignis/M_DomeMixed",
                 [](TestMaterialGraph& graph, Material& material) noexcept -> Result<void> {
                     material.traits.isSky = true;
                     DomeGraph dome{{graph}};
                     const auto model = [&dome](material::ShadingModelPreset preset) noexcept {
                         material::ShadingModelProperties properties;
                         properties.shadingModel = preset;
                         return dome.Node("Material.ShadingModel", properties);
                     };
                     const Guid choice = dome.Node("Material.ShadowPassSwitch");
                     dome.Link(model(material::ShadingModelPreset::Unlit), "Result", choice,
                               "Default");
                     dome.Link(model(material::ShadingModelPreset::DefaultLit), "Result", choice,
                               "Shadow");
                     dome.Link(choice, "Result", TestMaterialSurfaceNode, "ShadingModel");
                     dome.Link(dome.DirectionColor(), "Result", TestMaterialSurfaceNode,
                               "EmissiveColor");
                     return Move(dome.status);
                 })
                 .IsOk()));
    REQUIRE((!fixture.AddFog(FogHeight, DenseFog).IsNull() && !fixture.AddDome().IsNull()));
    const Optional<BakeSky> marked = DomeSky(fixture);
    REQUIRE(EditAsset<Material>(
        fixture, DomeId, [](Material& material) noexcept { material.traits.isSky = false; }));
    const Optional<BakeSky> plain = DomeSky(fixture);
    REQUIRE((marked.HasValue() && plain.HasValue()));
    CHECK(SameFaces(marked.Value(), plain.Value()));
}

} // namespace bake_sky_dome_tests_file
