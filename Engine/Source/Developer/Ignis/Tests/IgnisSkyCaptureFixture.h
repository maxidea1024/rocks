#pragma once

#include "IgnisMaterialExtractFixture.h"

#include <IgnisCore/Texture/BakeCube.h>
#include <Renderer/HeightFog.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VolumetricCloud.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFog.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeightFogSettings.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SkyAtmosphereSettings.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <WorldIntegration/Rendering/RenderHeightFogReader.h>
#include <WorldIntegration/Rendering/RenderSkyAtmosphereReader.h>
#include <WorldIntegration/Rendering/RenderVolumetricCloudReader.h>

// CapturedScene 하늘 시험의 장면과 기준 값이다(Docs/Design/Ignis 14.12.8절 — 시험 지원, 공개 헤더가
// 아니다): 원점의 sky light 하나에 상자·광원·대기·안개를 더하고, 구운 cube의 texel을 방향으로
// 찾는다.
namespace rocks::ignis_extract_test {

inline constexpr uint32 SkyCubeSize = 16;
inline constexpr float SkyThreshold = 100.0f;
// 원점에서 먼 벽의 앞면까지다(cm).
inline constexpr double FarDistance = 500.0;
inline constexpr double FarThickness = 20.0;
// 원점에서 본 벽이 cube 면 하나를 다 덮는 크기다.
inline constexpr double FarSize = 4000.0;
// 이 시험이 놓는 물체의 GUID다(키의 순서 = 놓은 순서).
inline constexpr uint64 SkyObjectHigh = 0x49474e534b590000ull;
inline constexpr float SunIntensity = 8.0f;
inline constexpr double SunPitch = -20.0;
inline constexpr double FogHeight = -200.0;

// 상수 색과 발광을 가진 머티리얼이다. edit(Material&)가 traits와 굽기 설정을 고친다.
template <typename Edit>
bool MakeSkyMaterial(Fixture& fixture, AssetId id, StringView path, const LinearColor& baseColor,
                     const LinearColor& emissive, Edit&& edit) noexcept {
    return MakeTestMaterial(
               fixture.set, id, path,
               [&](TestMaterialGraph& graph, Material& material) noexcept -> Result<void> {
                   edit(material);
                   const LinearColor colors[] = {baseColor, emissive};
                   const StringView inputs[] = {"BaseColor", "EmissiveColor"};
                   for (uint32 index = 0; index < 2; ++index) {
                       material::Constant3Properties constant;
                       constant.constant = colors[index];
                       const Guid node = TestMaterialNode(index);
                       if (auto added = graph.Add(node, "Material.Constant3", constant); !added) {
                           return added;
                       }

                       if (auto connected = graph.ToSurface(node, inputs[index]); !connected) {
                           return connected;
                       }
                   }

                   return Result<void>::Success();
               })
        .IsOk();
}

inline bool MakeSkyMaterial(Fixture& fixture, AssetId id, StringView path,
                            const LinearColor& baseColor, const LinearColor& emissive) noexcept {
    return MakeSkyMaterial(fixture, id, path, baseColor, emissive, [](Material&) noexcept {});
}

struct SkyFixture : Fixture {
    explicit SkyFixture(ComponentMobility mobility = ComponentMobility::Static) noexcept {
        ready = ready && MakeSky(mobility);
    }

    // 가운데 location, 크기 size인 상자다. 실패하면 null이다.
    ObjectHandle AddBox(const Vec3d& location, const Vec3d& size, AssetId material,
                        ComponentMobility mobility = ComponentMobility::Static) noexcept {
        return AddMesh(mesh, location, size, material, mobility);
    }

    // 크기 1인 메시를 가운데 location에 size배로 놓는다. 실패하면 null이다.
    ObjectHandle AddMesh(AssetId source, const Vec3d& location, const Vec3d& size, AssetId material,
                         ComponentMobility mobility = ComponentMobility::Static) noexcept {
        auto actor = GetWorld().SpawnActor<StaticMeshActor>(
            NextSpawn(Transform(Quatd::Identity(), location, size)));
        if (!actor) {
            return {};
        }

        ObjectHandle component;
        SoftObjectRef<StaticMesh> meshRef(env.allocator);
        SoftObjectRef<MaterialBase> materialRef(env.allocator);
        const bool done =
            Edit<StaticMeshActor>(actor.Value(),
                                  [&](StaticMeshActor& value) noexcept {
                                      component = value.StaticMeshComponentHandle();
                                      return Result<void>::Success();
                                  }) &&
            meshRef.TryAssign(source, "").IsOk() && materialRef.TryAssign(material, "").IsOk() &&
            Edit<StaticMeshComponent>(
                component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
                    value.SetMobility(mobility);
                    if (auto set = value.SetStaticMesh(meshRef); !set) {
                        return set;
                    }

                    if (auto set = value.SetMaterial(0, materialRef); !set) {
                        return set;
                    }

                    value.SetOverrideLightMapRes(true);
                    return value.SetOverriddenLightMapRes(static_cast<int32>(SkyCubeSize));
                });
        return done ? component : ObjectHandle{};
    }

    // +X 쪽 FarDistance에서 원점을 보는 벽이다. cube의 +X 면을 다 덮는다.
    ObjectHandle AddFarWall(AssetId material,
                            ComponentMobility mobility = ComponentMobility::Static) noexcept {
        return AddBox(Vec3d(FarDistance + FarThickness * 0.5, 0.0, 0.0),
                      Vec3d(FarThickness, FarSize, FarSize), material, mobility);
    }

    // pitch로 내리비추는 directional이다. atmosphereIndex가 음수면 대기 광원이 아니다.
    ObjectHandle AddSun(ComponentMobility mobility, int32 atmosphereIndex,
                        float intensity = SunIntensity, double pitch = SunPitch,
                        double yaw = 0.0) noexcept {
        auto actor = GetWorld().SpawnActor<DirectionalLight>(NextSpawn(Transform()));
        if (!actor) {
            return {};
        }

        const ObjectHandle component = RootOf(actor.Value());
        const bool done = Edit<DirectionalLightComponent>(
            component, [&](DirectionalLightComponent& light) noexcept -> Result<void> {
                light.SetMobility(mobility);
                if (auto turned =
                        light.SetRelativeRotation(Rotator<double>(pitch, yaw, 0.0).ToQuaternion());
                    !turned) {
                    return turned;
                }

                if (auto bright = light.SetIntensity(intensity); !bright) {
                    return bright;
                }

                if (atmosphereIndex < 0) {
                    return light.SetAtmosphereSunLight(false);
                }

                if (auto index = light.SetAtmosphereSunLightIndex(atmosphereIndex); !index) {
                    return index;
                }

                return light.SetAtmosphereSunLight(true);
            });
        return done ? component : ObjectHandle{};
    }

    // edit(SkyAtmosphereSettings&)가 기본 설정을 고친다.
    template <typename Edit>
    ObjectHandle AddAtmosphere(Edit&& edit) noexcept {
        return AddEnvironment<SkyAtmosphere, SkyAtmosphereComponent>(Vec3d(), edit);
    }

    ObjectHandle AddAtmosphere() noexcept {
        return AddAtmosphere([](SkyAtmosphereSettings&) noexcept {});
    }

    // 높이 height(cm)에 놓은 안개다.
    template <typename Edit>
    ObjectHandle AddFog(double height, Edit&& edit) noexcept {
        return AddEnvironment<HeightFog, HeightFogComponent>(Vec3d(0.0, 0.0, height), edit);
    }

    template <typename Fn>
    bool EditSky(Fn&& fn) noexcept {
        return Edit<SkyLightComponent>(box.sky, fn);
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        ObjectHandle root;
        (void)Edit<Actor>(actor, [&](Actor& value) noexcept {
            root = value.RootComponent();
            return Result<void>::Success();
        });
        return root;
    }

    // 다음 물체의 자리다. GUID가 놓은 순서라 같은 순서면 같은 키다.
    SpawnParams NextSpawn(const Transform& transform) noexcept {
        SpawnParams params = SpawnParams::At(transform, scene.level);
        params.entityGuid = Guid{SkyObjectHigh, nextObject++};
        return params;
    }

    uint64 nextObject = 1;

private:
    bool MakeSky(ComponentMobility mobility) noexcept {
        auto made = MakeCornellBoxMesh(set, Seed);
        if (!made) {
            return false;
        }

        mesh = made.Value();
        CornellBoxOptions options;
        if (!ignis_test::detail::SpawnSky(GetWorld(), scene.level, options, box)) {
            return false;
        }

        return EditSky([&](SkyLightComponent& sky) noexcept -> Result<void> {
            sky.SetMobility(mobility);
            if (auto source = sky.SetSourceType(SkyLightSourceType::CapturedScene); !source) {
                return source;
            }

            if (auto size = sky.SetCubemapResolution(static_cast<int32>(SkyCubeSize)); !size) {
                return size;
            }

            if (auto near = sky.SetSkyDistanceThreshold(SkyThreshold); !near) {
                return near;
            }

            return sky.SetLowerHemisphereIsBlack(false);
        });
    }

    template <typename ActorType, typename Component, typename EditFn>
    ObjectHandle AddEnvironment(const Vec3d& location, EditFn&& edit) noexcept {
        auto actor = GetWorld().SpawnActor<ActorType>(
            NextSpawn(Transform(Quatd::Identity(), location, Vec3d::One())));
        if (!actor) {
            return {};
        }

        const ObjectHandle component = RootOf(actor.Value());
        const bool done = Edit<Component>(component, [&](Component& value) noexcept {
            auto settings = value.Settings();
            edit(settings);
            return value.SetSettings(settings);
        });
        return done ? component : ObjectHandle{};
    }
};

// cube texel 하나의 자리다.
struct SkyTexel {
    uint32 face = 0;
    uint32 x = 0;
    uint32 y = 0;

    Vec3d Direction(uint32 size) const noexcept {
        const double step = 2.0 / size;
        return bake_texture::BakeCubeDirection(face, (x + 0.5) * step - 1.0, (y + 0.5) * step - 1.0)
            .NormalizedOr(Vec3d::UnitX());
    }

    usize Index(uint32 size) const noexcept {
        return (static_cast<usize>(face) * size + y) * size + x;
    }
};

// visit(SkyTexel)을 cube의 모든 texel에 부른다.
template <typename Visit>
void ForEachSkyTexel(uint32 size, Visit&& visit) noexcept {
    for (uint32 face = 0; face < bake_texture::BakeCubeFaces; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                visit(SkyTexel{face, x, y});
            }
        }
    }
}

// direction에 가장 가까운 texel이다.
inline SkyTexel NearestSkyTexel(uint32 size, const Vec3d& direction) noexcept {
    SkyTexel best;
    double largest = -2.0;
    ForEachSkyTexel(size, [&](const SkyTexel& texel) noexcept {
        const double cosine = Dot(texel.Direction(size), direction);
        if (cosine > largest) {
            largest = cosine;
            best = texel;
        }
    });
    return best;
}

inline Vec3d SkyValue(const BakeSky& sky, const SkyTexel& texel) noexcept {
    const LinearColor& value = sky.faces[texel.Index(sky.resolution)];
    return Vec3d(value.r, value.g, value.b);
}

inline Vec3d SkyValue(const BakeSky& sky, const Vec3d& direction) noexcept {
    return SkyValue(sky, NearestSkyTexel(sky.resolution, direction));
}

inline bool NearRelative(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    const auto near = [&](double a, double b) noexcept {
        return math::Abs(a - b) <= tolerance * math::Max(math::Abs(b), 1.0e-6);
    };
    const bool same =
        near(value.x, expected.x) && near(value.y, expected.y) && near(value.z, expected.z);
    if (!same) {
        printf("  value (%g, %g, %g), expected (%g, %g, %g)\n", value.x, value.y, value.z,
               expected.x, expected.y, expected.z);
    }

    return same;
}

// 진단이 없고 cube가 다 찼으면 하늘이다. 아니면 null이다.
inline const BakeSky* CapturedSky(const BakeExtractResult& result) noexcept {
    if (result.status != BakeExtractStatus::Ok || !result.scene.sky.HasValue()) {
        PrintDiagnostics(result);
        return nullptr;
    }

    const BakeSky& sky = result.scene.sky.Value();
    const usize texels =
        static_cast<usize>(sky.resolution) * sky.resolution * bake_texture::BakeCubeFaces;
    return sky.faces.Size() == texels ? &sky : nullptr;
}

inline bool SameFaces(const BakeSky& a, const BakeSky& b) noexcept {
    return a.faces.Size() == b.faces.Size() &&
           platform::MemoryCompare(a.faces.Data(), b.faces.Data(),
                                   a.faces.Size() * sizeof(LinearColor)) == 0;
}

// 색이 뚜렷한 짙은 안개다.
inline void DenseFog(HeightFogSettings& settings) noexcept {
    settings.fogDensity = 0.05f;
    settings.fogInscatteringLuminance = LinearColor(0.25f, 0.5f, 1.0f);
    settings.directionalInscatteringLuminance = LinearColor(1.0f, 0.5f, 0.25f);
    settings.directionalInscatteringStartDistance = 0.0f;
}

inline render::RenderSkyAtmosphereDesc AtmosphereDescOf(SkyFixture& fixture,
                                                        ObjectHandle component) noexcept {
    render::RenderSkyAtmosphereDesc desc;
    (void)fixture.Edit<SkyAtmosphereComponent>(component,
                                               [&](SkyAtmosphereComponent& value) noexcept {
                                                   desc = MakeRenderSkyAtmosphereDesc(value);
                                                   return Result<void>::Success();
                                               });
    return desc;
}

inline render::RenderHeightFogDesc FogDescOf(SkyFixture& fixture, ObjectHandle component) noexcept {
    render::RenderHeightFogDesc desc;
    (void)fixture.Edit<HeightFogComponent>(component, [&](HeightFogComponent& value) noexcept {
        desc = MakeRenderHeightFogDesc(value);
        return Result<void>::Success();
    });
    return desc;
}

// directional의 렌더 값이다(대기 투과율을 곱하기 전).
inline render::RenderLightDesc SunDescOf(SkyFixture& fixture, ObjectHandle component) noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    (void)fixture.Edit<DirectionalLightComponent>(
        component, [&](DirectionalLightComponent& light) noexcept {
            const LinearColor color = light.LinearLightColor() * light.Intensity();
            desc.color = Vec3d(color.r, color.g, color.b);
            desc.direction = -light.Direction();
            desc.atmosphereSunLightIndex =
                light.IsAtmosphereSunLight() ? light.AtmosphereSunLightIndex() : -1;
            FillRenderCloudLight(light, desc);
            return Result<void>::Success();
        });
    return desc;
}

// 렌더러의 CPU 참조를 직접 불러 만든 하늘이다(LUT 없는 ray march와 높이 안개).
class SkyReference {
public:
    explicit SkyReference(Allocator& allocator) noexcept : luts_(allocator) {
    }

    // suns는 대기 광원 0·1이고 fogSun은 안개의 방향광이다. 없으면 null이다.
    bool Prepare(const render::RenderSkyAtmosphereDesc& atmosphere,
                 const render::RenderHeightFogDesc& fog,
                 const render::RenderLightDesc* const suns[2],
                 const render::RenderLightDesc* fogSun, const Vec3d& position) noexcept {
        atmosphere_ = atmosphere;
        fogDesc_ = fog;
        render::HeightFogAtmosphereInputs inputs;
        if (atmosphere.present) {
            if (!render::BuildSkyTransmittanceLut(atmosphere, luts_.transmittance) ||
                !render::BuildSkyMultiScatteringLut(atmosphere, luts_.transmittance.View(),
                                                    luts_.multiScattering)) {
                return false;
            }

            view_ = render::ComputeSkyAtmosphereViewData(atmosphere, position, Vec3d::UnitX(),
                                                         SkyThreshold);
            inputs.heightFogContribution = atmosphere.heightFogContribution;
            for (uint32 index = 0; index < 2; ++index) {
                lights_[index] = render::MakeSkyAtmosphereLight(suns[index]);
                if (suns[index] == nullptr) {
                    continue;
                }

                const Vec3d ground =
                    render::ComputeSkyTransmittanceAtGround(atmosphere, suns[index]->direction);
                const Vec3d& color = suns[index]->color;
                inputs.lightPresent[index] = true;
                inputs.lightIlluminanceOnGround[index] =
                    Vec3d(color.x * ground.x, color.y * ground.y, color.z * ground.z);
                inputs.lightDirection[index] = suns[index]->direction;
            }

            distant_ = render::ComputeSkyDistantLight(atmosphere, lights_, luts_);
        }

        if (fog.present) {
            fog_ = render::ComputeHeightFogConstants(fog, position.z, fogSun, inputs);
        }

        return true;
    }

    // 이 뒤의 하늘과 공중 원근에 구름 그림자를 넣는다. 문맥은 이 객체보다 오래 살아야 한다.
    void SetCloudShadow(const render::SkyCloudShadowSampler& shadow) noexcept {
        cloudShadow_ = shadow;
    }

    const Vec3d& DistantLight() const noexcept {
        return distant_;
    }

    // 행성 중심 기준 위치(km)에서 대기 광원 쪽의 투과율이다.
    Vec3d TransmittanceToLight(uint32 light, const Vec3d& planetPositionKm) const noexcept {
        return render::ComputeSkyAtmosphereTransmittance(
            atmosphere_, luts_.transmittance.View(), planetPositionKm, lights_[light].direction);
    }

    // 회색 투과율이 cloudTransmittance인 구름의 휘도 cloud에 distance(cm)까지의 대기와 안개를
    // 덮는다.
    Vec3d CoverCloud(const render::RenderVolumetricCloudDesc& desc, const Vec3d& direction,
                     double distance, double cloudTransmittance,
                     const Vec3d& cloud) const noexcept {
        const double coverage = 1.0 - cloudTransmittance;
        const double distanceKm = distance * render::SkyKilometersPerCentimeter;
        Vec3d value = cloud;
        if (atmosphere_.present) {
            const bool isSplit = desc.aerialPerspectiveRayleighScatteringStartDistanceKm > 0.0f ||
                                 desc.aerialPerspectiveMieScatteringStartDistanceKm > 0.0f;
            const auto startOf = [](float start, float fade) noexcept {
                return render::SkyAerialComponentStart{
                    .startKm = start,
                    .fadeInvKm = render::VolumetricCloudAerialPerspectiveFadeInverse(fade)};
            };
            const render::SkyAtmospherePixel air =
                isSplit
                    ? render::EvaluateSkySeparatedAerialPerspective(
                          atmosphere_, view_, lights_, luts_, direction, distanceKm,
                          startOf(desc.aerialPerspectiveRayleighScatteringStartDistanceKm,
                                  desc.aerialPerspectiveRayleighScatteringFadeDistanceKm),
                          startOf(desc.aerialPerspectiveMieScatteringStartDistanceKm,
                                  desc.aerialPerspectiveMieScatteringFadeDistanceKm),
                          &cloudShadow_)
                    : render::EvaluateSkyAerialPerspective(atmosphere_, view_, lights_, luts_,
                                                           direction, distanceKm, &cloudShadow_);
            value = air.luminance * coverage + value * air.transmittance;
        }

        if (fogDesc_.present) {
            const render::HeightFogSample fog = Fog(direction, distance);
            value = fog.color * coverage + value * fog.transmittance;
        }

        return value;
    }

    Vec3d Atmosphere(const Vec3d& direction) const noexcept {
        if (!atmosphere_.present) {
            return Vec3d();
        }

        return render::EvaluateSkyAtmosphereRayMarch(atmosphere_, view_, lights_, luts_, direction,
                                                     &cloudShadow_)
            .luminance;
    }

    render::HeightFogSample Fog(const Vec3d& direction, double distance) const noexcept {
        return render::EvaluateHeightFog(fog_, direction * distance, distant_);
    }

    // 먼 표면이 없는 방향의 값이다.
    Vec3d Sky(const Vec3d& direction) const noexcept {
        const Vec3d sky = Atmosphere(direction);
        if (!fogDesc_.present) {
            return sky;
        }

        const render::HeightFogSample fog = Fog(direction, render::HeightFogSkyDistance);
        return fog.color + sky * fog.transmittance;
    }

    // direction 쪽 distance(cm)에 있는 휘도 surface를 대기와 안개 너머로 본 값이다.
    Vec3d Through(const Vec3d& direction, double distance, const Vec3d& surface) const noexcept {
        Vec3d value = surface;
        if (atmosphere_.present) {
            const render::SkyAtmospherePixel air = render::EvaluateSkyAerialPerspective(
                atmosphere_, view_, lights_, luts_, direction,
                distance * render::SkyKilometersPerCentimeter, &cloudShadow_);
            value = air.luminance + surface * air.transmittance;
        }

        if (!fogDesc_.present) {
            return value;
        }

        const render::HeightFogSample fog = Fog(direction, distance);
        return fog.color + value * fog.transmittance;
    }

    // 렌더러의 360도 공중 원근 볼륨에서 읽은 (휘도, 투과율)이다. 격자라 오차가 있다.
    bool SampleAerialVolume(const Vec3d& direction, double distance, Vec4d& out) const noexcept {
        Array<float> volume(luts_.transmittance.GetAllocator());
        if (!render::BuildSkyAerialPerspectiveVolume360(atmosphere_, view_, lights_, luts_,
                                                        volume)) {
            return false;
        }

        out = render::SampleSkyAerialPerspective360(view_, volume.View(), direction * distance,
                                                    view_.aerialPerspectiveStartDepthKm,
                                                    render::SkyAerialPerspectiveNearFadeInvKm);
        return true;
    }

private:
    render::RenderSkyAtmosphereDesc atmosphere_;
    render::RenderHeightFogDesc fogDesc_;
    render::SkyAtmosphereViewData view_;
    render::SkyAtmosphereLight lights_[2];
    render::SkyAtmosphereLuts luts_;
    Vec3d distant_;
    render::HeightFogConstants fog_ = render::NoHeightFogConstants();
    render::SkyCloudShadowSampler cloudShadow_;
};

} // namespace rocks::ignis_extract_test
