#pragma once

#include "IgnisSkyCaptureFixture.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.h>
#include <MaterialSchema/Nodes/Outputs/VolumetricAdvancedOutputProperties.generated.h>
#include <MaterialSchema/Nodes/Outputs/VolumetricAdvancedOutputProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceVolumetricFogCloudProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceVolumetricFogCloudProperties.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <Renderer/VolumetricCloudTrace.h>
#include <World/Environment/VolumetricCloud.generated.h>
#include <World/Environment/VolumetricCloud.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>

// CapturedScene 하늘의 볼륨 구름 시험이 쓰는 장면과 기준 값이다(Docs/Design/Ignis 14.13.10절 — 시험
// 지원, 공개 헤더가 아니다). 기준은 머티리얼과 같은 식을 C++로 쓴 매질로 렌더러의 CPU 참조를 직접
// 부른 값이다.
namespace rocks::ignis_extract_test {

inline constexpr AssetId CloudId = TestMaterialId(300);
// 층은 2–5 km다. 관측 위치(원점)는 그 아래다.
inline constexpr float CloudBottomKm = 2.0f;
inline constexpr float CloudHeightKm = 3.0f;
inline constexpr double KmToCm = 1.0e5;
// 시험 구름의 매질이다(1/m, 비율, 휘도/m).
inline constexpr LinearColor CloudExtinction(0.0002f, 0.0003f, 0.0004f);
inline constexpr LinearColor CloudAlbedo(0.9f, 0.8f, 0.7f);
inline constexpr LinearColor CloudEmissive(0.00002f, 0.00001f, 0.00004f);

inline Vec3d ToVec3d(const LinearColor& color) noexcept {
    return Vec3d(color.r, color.g, color.b);
}

// 구름 머티리얼 그래프를 짓는 도우미다. 첫 실패를 status에 두고 나머지는 하지 않는다.
struct CloudGraph {
    static constexpr Guid Surface = TestMaterialNode(80);

    TestMaterialGraph& graph;
    Result<void> status = Result<void>::Success();
    uint64 nextNode = 100;

    Guid Node(StringView type) noexcept {
        const Guid id = TestMaterialNode(nextNode++);
        if (status) {
            status = graph.Add(id, type);
        }

        return id;
    }

    template <typename Properties>
    Guid Node(StringView type, const Properties& properties) noexcept {
        const Guid id = TestMaterialNode(nextNode++);
        if (status) {
            status = graph.Add(id, type, properties);
        }

        return id;
    }

    Guid Scalar(float value) noexcept {
        material::ConstantProperties constant;
        constant.r = value;
        return Node("Material.Constant", constant);
    }

    Guid Color(const LinearColor& value) noexcept {
        material::Constant3Properties constant;
        constant.constant = value;
        return Node("Material.Constant3", constant);
    }

    void Link(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        if (status) {
            status = graph.Connect(from, fromPin, to, toPin);
        }
    }

    // a(aPin)와 b(bPin)를 받는 이항 노드다.
    Guid Binary(StringView type, Guid a, StringView aPin, Guid b, StringView bPin) noexcept {
        const Guid node = Node(type);
        Link(a, aPin, node, "A");
        Link(b, bPin, node, "B");
        return node;
    }

    void ToCloud(Guid from, StringView pin, StringView fromPin = "Result") noexcept {
        Link(from, fromPin, Surface, pin);
    }

    // 고른 매질이다.
    void Constant() noexcept {
        ToCloud(Color(CloudExtinction), "Extinction");
        ConstantLook();
    }

    // 소멸만 빼고 고른 값이다.
    void ConstantLook() noexcept {
        ToCloud(Color(CloudAlbedo), "Albedo");
        ToCloud(Color(CloudEmissive), "EmissiveColor");
    }
};

// build(CloudGraph&, Material&)가 채운 Volume 머티리얼이다.
template <typename Build>
bool MakeCloudMaterial(Fixture& fixture, AssetId id, StringView path, Build&& build) noexcept {
    return MakeTestMaterial(
               fixture.set, id, path,
               [&](TestMaterialGraph& graph, Material& material) noexcept -> Result<void> {
                   material.traits.domain = MaterialDomain::Volume;
                   material.traits.blendMode = BlendMode::Additive;
                   // 기본 표면 노드와 출력을 잇는 선이다.
                   graph.document.graphs[0].edges.Clear();
                   if (auto added =
                           graph.Add(CloudGraph::Surface, "Material.SurfaceVolumetricFogCloud",
                                     material::SurfaceVolumetricFogCloudProperties{});
                       !added) {
                       return added;
                   }

                   if (auto linked = graph.Connect(CloudGraph::Surface, "Result",
                                                   TestMaterialOutputNode, "Surface");
                       !linked) {
                       return linked;
                   }

                   CloudGraph cloud{graph};
                   build(cloud, material);
                   return Move(cloud.status);
               })
        .IsOk();
}

inline bool MakeConstantCloud(Fixture& fixture, AssetId id = CloudId,
                              StringView path = "/Game/Ignis/M_Cloud") noexcept {
    return MakeCloudMaterial(fixture, id, path,
                             [](CloudGraph& cloud, Material&) noexcept { cloud.Constant(); });
}

// 머티리얼 id의 그래프가 쓰는 에셋 참조를 맞춘다(저장이 하는 일).
inline bool SyncReferences(Fixture& fixture, AssetId id) noexcept {
    auto package = fixture.set.Open(id);
    if (!package) {
        return false;
    }

    auto root = fixture.set.Registry().FindChild(fixture.set.Access(), package.Value(), "");
    if (!root) {
        return false;
    }

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return false;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(fixture.set, opens);
    const MaterialCookGatherContext gather{&fixture.set.Registry(), fixture.set.Access(), &opener,
                                           nodes.Value().Get()};
    bool changed = false;
    return SyncMaterialReferences(gather, root.Value(), changed).IsOk();
}

// 자리마다의 매질 식이다.
using CloudFormula =
    render::VolumetricCloudMediumValue (*)(const render::VolumetricCloudMediumPoint&) noexcept;

// CloudGraph::Constant와 같은 매질이다.
inline render::VolumetricCloudMediumValue
ConstantCloudFormula(const render::VolumetricCloudMediumPoint&) noexcept {
    render::VolumetricCloudMediumValue value;
    value.extinction = ToVec3d(CloudExtinction);
    value.albedo = ToVec3d(CloudAlbedo);
    value.emissive = ToVec3d(CloudEmissive);
    return value;
}

class FormulaCloud final : public render::VolumetricCloudMedium {
public:
    explicit FormulaCloud(CloudFormula formula) noexcept : formula_(formula) {
    }

    Result<void> Sample(render::VolumetricCloudMediumUse,
                        Span<const render::VolumetricCloudMediumPoint> points,
                        Span<render::VolumetricCloudMediumValue> values) noexcept override {
        for (usize index = 0; index < points.Size(); ++index) {
            values[index] = formula_(points[index]);
        }

        return Result<void>::Success();
    }

private:
    CloudFormula formula_;
};

struct CloudFixture : SkyFixture {
    using SkyFixture::SkyFixture;

    // material을 쓰는 층 2–5 km의 구름이다. 실패하면 null이다.
    ObjectHandle AddCloud(AssetId material = CloudId) noexcept {
        auto actor = GetWorld().SpawnActor<VolumetricCloud>(NextSpawn(Transform()));
        if (!actor) {
            return {};
        }

        const ObjectHandle component = RootOf(actor.Value());
        const bool done =
            EditCloud(component, [](VolumetricCloudComponent& cloud) noexcept -> Result<void> {
                if (auto bottom = cloud.SetLayerBottomAltitude(CloudBottomKm); !bottom) {
                    return bottom;
                }

                return cloud.SetLayerHeight(CloudHeightKm);
            });
        return done && UseCloudMaterial(component, material) ? component : ObjectHandle{};
    }

    bool UseCloudMaterial(ObjectHandle component, AssetId material) noexcept {
        // 빈 id는 머티리얼 없음이다.
        SoftObjectRef<Object> reference(env.allocator);
        return (material == AssetId{} || reference.TryAssign(material, "").IsOk()) &&
               EditCloud(component, [&](VolumetricCloudComponent& cloud) noexcept {
                   return cloud.SetMaterial(reference);
               });
    }

    template <typename Fn>
    bool EditCloud(ObjectHandle component, Fn&& fn) noexcept {
        return Edit<VolumetricCloudComponent>(component, fn);
    }

    template <typename Fn>
    bool EditSun(ObjectHandle component, Fn&& fn) noexcept {
        return Edit<DirectionalLightComponent>(component, fn);
    }

    render::RenderVolumetricCloudDesc CloudDescOf(ObjectHandle component) noexcept {
        render::RenderVolumetricCloudDesc desc;
        (void)EditCloud(component, [&](VolumetricCloudComponent& cloud) noexcept {
            desc = MakeRenderVolumetricCloudDesc(cloud);
            return Result<void>::Success();
        });
        desc.present = true;
        return desc;
    }

    render::RenderSkyLightDesc CloudOcclusionOf() noexcept {
        render::RenderSkyLightDesc desc;
        desc.present = true;
        (void)EditSky([&](SkyLightComponent& sky) noexcept {
            FillRenderCloudAmbientOcclusion(sky, desc);
            return Result<void>::Success();
        });
        return desc;
    }
};

// 기준이 볼 장면이다. 없는 것은 null이다.
struct CloudSceneParts {
    ObjectHandle cloud;
    ObjectHandle atmosphere;
    ObjectHandle fog;
    ObjectHandle suns[2];
    // sky light의 위치(cm)다.
    Vec3d position;
};

// 구름이 있는 하늘의 기준이다.
class CloudReference {
public:
    CloudReference(Allocator& allocator, CloudFormula formula) noexcept
        : allocator_(allocator), sky_(allocator), formula_(formula),
          shadows_{ShadowMap(allocator), ShadowMap(allocator)}, skyAo_(allocator),
          segments_(allocator) {
    }

    CloudReference(const CloudReference&) = delete;
    CloudReference& operator=(const CloudReference&) = delete;

    // adjust(VolumetricCloudTraceInput&)가 머티리얼의 고급 출력 칸을 정한다.
    template <typename Adjust>
    bool Prepare(CloudFixture& fixture, const CloudSceneParts& parts, Adjust&& adjust) noexcept {
        const render::VolumetricCloudSettings settings;
        const render::RenderSkyAtmosphereDesc atmosphere =
            parts.atmosphere.IsNull() ? render::RenderSkyAtmosphereDesc()
                                      : AtmosphereDescOf(fixture, parts.atmosphere);
        const render::RenderHeightFogDesc fog =
            parts.fog.IsNull() ? render::RenderHeightFogDesc() : FogDescOf(fixture, parts.fog);
        const render::RenderLightDesc* suns[2] = {};
        for (uint32 index = 0; index < 2; ++index) {
            if (!parts.suns[index].IsNull()) {
                suns_[index] = SunDescOf(fixture, parts.suns[index]);
                suns[index] = &suns_[index];
            }
        }

        if (!sky_.Prepare(atmosphere, fog, suns, suns[0], parts.position)) {
            return false;
        }

        cloud_ = fixture.CloudDescOf(parts.cloud);
        cameraCm_ = parts.position;
        const render::VolumetricCloudLayer layer =
            render::VolumetricCloudLayerOf(cloud_, atmosphere);
        input_ = render::VolumetricCloudTraceInput();
        input_.layer = layer;
        input_.cameraKm = cameraCm_ / KmToCm;
        input_.depthCm = platform::PlatformMath::Infinity<double>();
        input_.sampleCountMax = render::VolumetricCloudSampleCountMax(settings, cloud_, true);
        input_.shadowSampleCount = render::VolumetricCloudShadowSampleCount(settings, cloud_, true);
        input_.shadowTracingDistanceCm = cloud_.shadowTracingDistanceKm * KmToCm;
        input_.stopTracingTransmittanceThreshold = cloud_.stopTracingTransmittanceThreshold;
        input_.distantSkyLuminance = sky_.DistantLight();
        input_.skyLightBottomVisibility = 1.0 - cloud_.skyLightCloudBottomOcclusion;
        input_.groundAlbedo = cloud_.groundAlbedo;
        const bool isPerSample =
            atmosphere.present && cloud_.usePerSampleAtmosphericLightTransmittance;
        for (uint32 index = 0; index < 2; ++index) {
            if (suns[index] == nullptr) {
                continue;
            }

            const Vec3d ground =
                atmosphere.present && !isPerSample
                    ? render::ComputeSkyTransmittanceAtGround(atmosphere, suns[index]->direction)
                    : Vec3d(1.0, 1.0, 1.0);
            input_.lights[index] = render::MakeVolumetricCloudLight(
                *suns[index], suns[index]->color * ground, settings);
        }

        if (isPerSample) {
            input_.atmosphereTransmittance = [](uint32 light, const Vec3d& position,
                                                const void* context) noexcept {
                return static_cast<const SkyReference*>(context)->TransmittanceToLight(light,
                                                                                       position);
            };
            input_.atmosphereTransmittanceContext = &sky_;
        }

        input_.lightTransmittance = render::VolumetricCloudLightTransmittance::ShadowMap;
        adjust(input_);
        return BuildMaps(fixture.CloudOcclusionOf(), suns, layer, settings);
    }

    // 구름 앞뒤를 모두 넣은, 먼 표면이 없는 방향의 하늘이다.
    Vec3d Sky(const Vec3d& direction) noexcept {
        double transmittance = 1.0;
        const Vec3d cloud =
            Front(direction, platform::PlatformMath::Infinity<double>(), transmittance);
        return cloud + sky_.Sky(direction) * transmittance;
    }

    // direction 쪽 distance(cm)에 있는 휘도 surface를 구름·대기·안개 너머로 본 값이다. 구간을
    // distance까지로 다시 나눠 추적한다.
    Vec3d Through(const Vec3d& direction, double distance, const Vec3d& surface) noexcept {
        double transmittance = 1.0;
        const Vec3d cloud = Front(direction, distance, transmittance);
        return cloud + sky_.Through(direction, distance, surface) * transmittance;
    }

    // direction 쪽 distance(cm) 앞의 구름(대기와 안개를 덮은 휘도)과 회색 투과율이다.
    Vec3d Front(const Vec3d& direction, double distance, double& transmittance) noexcept {
        FormulaCloud medium(formula_);
        input_.direction = direction;
        input_.depthCm = distance;
        segments_.Clear();
        auto column = render::TraceVolumetricCloudColumn(input_, medium, segments_);
        CHECK(static_cast<bool>(column));
        transmittance = 1.0;
        if (!column || !column.Value().isTraced) {
            return Vec3d();
        }

        const render::VolumetricCloudColumn& value = column.Value();
        const Vec3d& rgb = value.transmittance;
        const double mean = (rgb.x + rgb.y + rgb.z) / 3.0;
        transmittance = mean < cloud_.stopTracingTransmittanceThreshold ? 0.0 : mean;
        return value.weights > 0.0
                   ? sky_.CoverCloud(cloud_, direction, value.weightedDistance / value.weights,
                                     mean, value.luminance)
                   : value.luminance;
    }

    // 대기 광원 sun이 world 위치(cm)의 표면을 비출 때 구름이 남기는 비율이다.
    double SurfaceTransmittance(uint32 sun, const Vec3d& worldCm) const noexcept {
        return shadows_[sun].texels.IsEmpty()
                   ? 1.0
                   : WithStrength(shadows_[sun].Sample(worldCm),
                                  suns_[sun].cloudShadowOnSurfaceStrength);
    }

private:
    struct ShadowMap {
        explicit ShadowMap(Allocator& allocator) noexcept : texels(allocator) {
        }

        double Sample(const Vec3d& worldCm, double* opticalDepth = nullptr) const noexcept {
            return render::SampleVolumetricCloudShadow(texels.View(), size, space.worldToLightClip,
                                                       space.farDepthKm, worldCm, opticalDepth);
        }

        Array<render::VolumetricCloudShadowTexel> texels;
        IntVec2 size;
        render::VolumetricCloudShadowMap space;
    };

    static double WithStrength(double transmittance, float strength) noexcept {
        return math::Clamp(1.0 + (transmittance - 1.0) * strength, 0.0, 1.0);
    }

    // 줄마다 추적하고 넷씩 한 번 거른다.
    bool BuildMap(const render::VolumetricCloudLayer& layer,
                  const render::VolumetricCloudShadowMap& space, bool isFiltered,
                  ShadowMap& out) noexcept {
        FormulaCloud medium(formula_);
        out.space = space;
        const uint32 side = space.tracingResolution;
        out.size = IntVec2(static_cast<int32>(side), static_cast<int32>(side));
        Array<render::VolumetricCloudShadowTexel> traced(allocator_);
        if (!traced.TryResize(static_cast<usize>(side) * side)) {
            return false;
        }

        for (uint32 row = 0; row < side; ++row) {
            const Span<render::VolumetricCloudShadowTexel> texels(
                traced.Data() + static_cast<usize>(row) * side, side);
            if (!render::TraceVolumetricCloudShadowRow(layer, space, static_cast<int32>(row),
                                                       medium, texels)) {
                return false;
            }
        }

        if (!isFiltered) {
            out.texels = Move(traced);
            return true;
        }

        const uint32 half = side / 2;
        out.size = IntVec2(static_cast<int32>(half), static_cast<int32>(half));
        for (uint32 y = 0; y < half; ++y) {
            for (uint32 x = 0; x < half; ++x) {
                const auto at = [&](uint32 dx, uint32 dy) noexcept {
                    return traced[(static_cast<usize>(y) * 2 + dy) * side + x * 2 + dx];
                };
                const render::VolumetricCloudShadowTexel quad[4] = {at(0, 0), at(1, 0), at(1, 1),
                                                                    at(0, 1)};
                if (!out.texels.TryPushBack(render::FilterVolumetricCloudShadowQuad(quad))) {
                    return false;
                }
            }
        }

        return true;
    }

    bool BuildMaps(const render::RenderSkyLightDesc& sky,
                   const render::RenderLightDesc* const (&suns)[2],
                   const render::VolumetricCloudLayer& layer,
                   const render::VolumetricCloudSettings& settings) noexcept {
        render::SkyCloudShadowSampler sampler;
        sampler.context = this;
        for (uint32 index = 0; index < 2; ++index) {
            if (suns[index] == nullptr || !suns[index]->castCloudShadows) {
                continue;
            }

            if (!BuildMap(layer,
                          render::VolumetricCloudShadowMapOf(
                              layer, *suns[index], settings, cameraCm_,
                              render::VolumetricCloudCaptureShadowFrameIndex),
                          true, shadows_[index])) {
                return false;
            }

            sampler.function = [](uint32 light, const Vec3d& translated, const void* context) {
                const auto& self = *static_cast<const CloudReference*>(context);
                return self.shadows_[light].texels.IsEmpty()
                           ? 1.0
                           : WithStrength(self.shadows_[light].Sample(self.cameraCm_ + translated),
                                          self.suns_[light].cloudShadowOnAtmosphereStrength);
            };
        }

        if (sky.cloudAmbientOcclusion) {
            ShadowMap traced(allocator_);
            if (!BuildMap(layer, render::VolumetricCloudSkyAoMapOf(layer, sky, settings, cameraCm_),
                          false, traced)) {
                return false;
            }

            skyAo_.space = traced.space;
            skyAo_.size = traced.size;
            for (int32 y = 0; y < traced.size.y; ++y) {
                for (int32 x = 0; x < traced.size.x; ++x) {
                    if (!skyAo_.texels.TryPushBack(render::FilterVolumetricCloudSkyAoTexel(
                            traced.texels.View(), traced.size, IntVec2(x, y), layer, sky))) {
                        return false;
                    }
                }
            }

            sampler.skyAo = [](const Vec3d& translated, const void* context) {
                const auto& self = *static_cast<const CloudReference*>(context);
                return self.skyAo_.Sample(self.cameraCm_ + translated);
            };
        }

        sky_.SetCloudShadow(sampler);
        input_.shadowOpticalDepth = [](uint32 light, const Vec3d& translated,
                                       const void* context) noexcept {
            const auto& self = *static_cast<const CloudReference*>(context);
            double depth = 0.0;
            if (!self.shadows_[light].texels.IsEmpty()) {
                (void)self.shadows_[light].Sample(self.cameraCm_ + translated, &depth);
            }

            return depth;
        };
        input_.shadowContext = this;
        return true;
    }

    Allocator& allocator_;
    SkyReference sky_;
    CloudFormula formula_;
    render::RenderVolumetricCloudDesc cloud_;
    render::RenderLightDesc suns_[2];
    Vec3d cameraCm_;
    render::VolumetricCloudTraceInput input_;
    ShadowMap shadows_[2];
    ShadowMap skyAo_;
    Array<render::VolumetricCloudColumnSegment> segments_;
};

// 굽기의 값은 float이고 구름은 구간마다 float로 쌓는다.
inline constexpr double CloudTolerance = 5.0e-4;

// 모든 texel이 기준의 하늘과 같은지다. 틀린 texel은 몇 개만 찍는다.
inline bool MatchesCloudSky(const BakeSky& sky, CloudReference& reference,
                            double tolerance = CloudTolerance) noexcept {
    constexpr uint32 MaxPrints = 4;
    uint32 wrong = 0;
    ForEachSkyTexel(sky.resolution, [&](const SkyTexel& texel) noexcept {
        if (wrong < MaxPrints) {
            wrong += NearRelative(SkyValue(sky, texel),
                                  reference.Sky(texel.Direction(sky.resolution)), tolerance)
                         ? 0
                         : 1;
        }
    });
    return wrong == 0;
}

// 장면을 찍어 formula의 기준과 견준다. adjust는 CloudReference::Prepare와 같다.
template <typename Adjust>
bool CaptureMatches(CloudFixture& fixture, const CloudSceneParts& parts, CloudFormula formula,
                    Adjust&& adjust, double tolerance = CloudTolerance) noexcept {
    BakeExtractResult result;
    if (!fixture.Extract(result)) {
        return false;
    }

    const BakeSky* sky = CapturedSky(result);
    CloudReference reference(fixture.env.allocator, formula);
    return sky != nullptr && reference.Prepare(fixture, parts, adjust) &&
           MatchesCloudSky(*sky, reference, tolerance);
}

inline bool CaptureMatches(CloudFixture& fixture, const CloudSceneParts& parts,
                           CloudFormula formula = &ConstantCloudFormula) noexcept {
    return CaptureMatches(fixture, parts, formula,
                          [](render::VolumetricCloudTraceInput&) noexcept {});
}

} // namespace rocks::ignis_extract_test
