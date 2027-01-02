#include "../Fingerprint/BakeFingerprints.h"
#include "BakeTargetLevelLess.h"
#include "ExtractInstanceSurface.h"
#include "ExtractState.h"
#include "ExtractSurfaceKeys.h"
#include "SkyCaptureKey.h"

#include <AssetNugget/NuggetKey.h>
#include <Core/Algorithms.h>
#include <Core/Memory/UniquePtr.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>

// 레벨 지문이다(Docs/Design/Ignis 14.9.10절 "레벨"). 장면 원점과 굽기 집합에 기대지 않도록 조립한
// 장면이 아니라 모은 값(world 좌표, 판정 전 플래그)을 쓴다. 순서는 조립이 정한 키 순이다.
namespace rocks::bake_extract {

namespace extract_fingerprints {

namespace {

// 묶음 안에서 인스턴스와 광원을 가르는 표지다.
constexpr uint32 InstanceItem = 1;
constexpr uint32 LightItem = 2;
constexpr uint32 SkyOnlyLightItem = 3;
// 인스턴스 뒤에 붙는 bounds 확장이다.
constexpr uint32 BoundsExtensionItem = 4;
// 하늘 capture의 식이 바뀌면 올린다. 찍은 texel은 지문에 넣지 않는다(결정 IGD88).
constexpr uint32 SkyCaptureVersion = 3;
// 그림자 채널을 나누는 규칙이 바뀌면 올린다. 채널 후보가 있는 Level만 다시 굽게 된다. 2는 위치의
// 나머지와 여유를 넣은 겹침 판정이다(14.11.2절).
constexpr uint32 ShadowChannelVersion = 2;

// Level 하나(또는 Level 인스턴스 하나) 몫의 해시다.
struct LevelGroup {
    BakeTargetLevel target;
    bool main = false;
    bool inBuildSet = false;
    NuggetKeyWriter writer;
    ContentHash digest{};
};

template <typename T>
void WriteArray(NuggetKeyWriter& writer, const Array<T>& values) noexcept {
    writer.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                        values.Size() * sizeof(T)));
}

void WriteColor(NuggetKeyWriter& writer, const LinearColor& color) noexcept {
    WriteReal(writer, color.r);
    WriteReal(writer, color.g);
    WriteReal(writer, color.b);
}

void WriteKey(NuggetKeyWriter& writer, const LightBakeKey& key) noexcept {
    writer.WriteU64(key.high);
    writer.WriteU64(key.low);
}

void WriteVolume(NuggetKeyWriter& writer, const VolumeRecord& volume) noexcept {
    const VolumeShape& shape = volume.shape;
    WriteKey(writer, volume.key);
    writer.WriteU32(static_cast<uint32>(shape.kind));
    WriteReals(writer, shape.center);
    WriteReal(writer, shape.rotation.x);
    WriteReal(writer, shape.rotation.y);
    WriteReal(writer, shape.rotation.z);
    WriteReal(writer, shape.rotation.w);
    WriteReals(writer, shape.boxHalfExtent);
    WriteReal(writer, shape.radius);
    WriteReal(writer, shape.halfHeight);
    writer.WriteU32(volume.allowedMipLevelMin);
    writer.WriteU32(volume.allowedMipLevelMax);
}

// 지면 투과율을 정하는 대기 값이다. 투과율 자체는 넣지 않는다: 지수 함수의 끝자리가 CPU마다 다를 수
// 있다(결정 IGD79).
void WriteAtmosphere(NuggetKeyWriter& writer,
                     const render::RenderSkyAtmosphereDesc& value) noexcept {
    WriteReal(writer, value.bottomRadiusKm);
    WriteReal(writer, value.topRadiusKm);
    WriteReals(writer, value.rayleighScattering);
    WriteReal(writer, value.rayleighDensityExpScale);
    WriteReals(writer, value.mieExtinction);
    WriteReal(writer, value.mieDensityExpScale);
    WriteReals(writer, value.absorptionExtinction);
    WriteReal(writer, value.absorptionDensity0LayerWidth);
    WriteReal(writer, value.absorptionDensity0ConstantTerm);
    WriteReal(writer, value.absorptionDensity0LinearTerm);
    WriteReal(writer, value.absorptionDensity1ConstantTerm);
    WriteReal(writer, value.absorptionDensity1LinearTerm);
    WriteReal(writer, value.transmittanceMinLightElevationAngle);
}

// 하늘 capture가 쓰는 대기의 모든 값이다.
void WriteSkyAtmosphere(NuggetKeyWriter& writer,
                        const render::RenderSkyAtmosphereDesc& value) noexcept {
    writer.WriteBool(value.present);
    if (!value.present) {
        return;
    }

    WriteAtmosphere(writer, value);
    WriteReals(writer, value.groundAlbedo);
    WriteReal(writer, value.multiScatteringFactor);
    WriteReals(writer, value.mieScattering);
    WriteReals(writer, value.mieAbsorption);
    WriteReal(writer, value.miePhaseG);
    WriteReals(writer, value.planetCenterKm);
    WriteReals(writer, value.skyLuminanceFactor);
    WriteReals(writer, value.skyAndAerialPerspectiveLuminanceFactor);
    WriteReal(writer, value.aerialPerspectiveViewDistanceScale);
    WriteReal(writer, value.heightFogContribution);
    WriteReal(writer, value.aerialPerspectiveStartDepthKm);
    WriteReal(writer, value.traceSampleCountScale);
}

// 하늘 capture가 쓰는 안개 값이다. 볼륨 안개의 값은 쓰지 않는다.
void WriteFog(NuggetKeyWriter& writer, const render::RenderHeightFogDesc& value) noexcept {
    writer.WriteBool(value.present);
    if (!value.present) {
        return;
    }

    for (uint32 layer = 0; layer < 2; ++layer) {
        WriteReal(writer, value.density[layer]);
        WriteReal(writer, value.heightFalloff[layer]);
        WriteReal(writer, value.height[layer]);
    }

    WriteReals(writer, value.inscatteringColor);
    WriteReals(writer, value.directionalInscatteringColor);
    WriteReals(writer, value.skyAtmosphereAmbientContributionColorScale);
    WriteReal(writer, value.directionalInscatteringExponent);
    WriteReal(writer, value.directionalInscatteringStartDistance);
    WriteReal(writer, value.maxOpacity);
    WriteReal(writer, value.startDistance);
    WriteReal(writer, value.endDistance);
    WriteReal(writer, value.cutoffDistance);
}

// 하늘 capture가 쓰는 구름 값이다. 주 화면만 쓰는 칸(표본 배율 둘, renderInMainPass, holdout,
// 실시간 capture)은 뺀다.
void WriteCloud(NuggetKeyWriter& writer, const render::RenderVolumetricCloudDesc& value) noexcept {
    WriteReal(writer, value.layerBottomAltitudeKm);
    WriteReal(writer, value.layerHeightKm);
    WriteReal(writer, value.tracingStartMaxDistanceKm);
    WriteReal(writer, value.tracingStartDistanceFromCameraKm);
    writer.WriteU32(static_cast<uint32>(value.tracingMaxDistanceMode));
    WriteReal(writer, value.tracingMaxDistanceKm);
    WriteReal(writer, value.planetRadiusKm);
    WriteReals(writer, value.groundAlbedo);
    writer.WriteBool(value.usePerSampleAtmosphericLightTransmittance);
    WriteReal(writer, value.skyLightCloudBottomOcclusion);
    WriteReal(writer, value.reflectionViewSampleCountScale);
    WriteReal(writer, value.shadowReflectionViewSampleCountScale);
    WriteReal(writer, value.shadowTracingDistanceKm);
    WriteReal(writer, value.stopTracingTransmittanceThreshold);
    WriteReal(writer, value.aerialPerspectiveRayleighScatteringStartDistanceKm);
    WriteReal(writer, value.aerialPerspectiveRayleighScatteringFadeDistanceKm);
    WriteReal(writer, value.aerialPerspectiveMieScatteringStartDistanceKm);
    WriteReal(writer, value.aerialPerspectiveMieScatteringFadeDistanceKm);
}

// 대기 광원의 구름 값이다.
void WriteCloudLight(NuggetKeyWriter& writer, const DirectionalRecord* sun) noexcept {
    writer.WriteBool(sun != nullptr);
    if (sun == nullptr) {
        return;
    }

    const render::RenderLightDesc& value = sun->desc;
    WriteReals(writer, value.cloudScatteredLuminanceScale);
    writer.WriteBool(value.castCloudShadows);
    if (value.castCloudShadows) {
        WriteReal(writer, value.cloudShadowStrength);
        WriteReal(writer, value.cloudShadowOnAtmosphereStrength);
        WriteReal(writer, value.cloudShadowOnSurfaceStrength);
        WriteReal(writer, value.cloudShadowDepthBias);
        WriteReal(writer, value.cloudShadowExtent);
        WriteReal(writer, value.cloudShadowMapResolutionScale);
        WriteReal(writer, value.cloudShadowRaySampleCountScale);
    }
}

void WriteCloudOcclusion(NuggetKeyWriter& writer,
                         const render::RenderSkyLightDesc& value) noexcept {
    writer.WriteBool(value.cloudAmbientOcclusion);
    if (value.cloudAmbientOcclusion) {
        WriteReal(writer, value.cloudAmbientOcclusionStrength);
        WriteReal(writer, value.cloudAmbientOcclusionExtentKm);
        WriteReal(writer, value.cloudAmbientOcclusionMapResolutionScale);
        WriteReal(writer, value.cloudAmbientOcclusionApertureScale);
    }
}

void WriteSun(NuggetKeyWriter& writer, const DirectionalRecord* sun) noexcept {
    writer.WriteBool(sun != nullptr);
    if (sun != nullptr) {
        WriteReals(writer, sun->desc.direction);
        WriteReals(writer, sun->desc.color);
    }
}

class LevelFingerprints {
public:
    LevelFingerprints(ExtractState& state, BakeExtractResult& out) noexcept
        : state_(state), out_(out), groups_(state.allocator), keys_(state),
          meshBase_(state.allocator), meshes_(state.allocator) {
    }

    Result<void> Run() noexcept {
        // 구름의 요약이 텍스처 부분을 쓴다.
        if (auto ready = keys_.Initialize(); !ready) {
            return ready;
        }

        if (auto digested = DigestGroups(); !digested) {
            return digested;
        }

        if (auto finished = FinishLevels(); !finished) {
            return finished;
        }

        if (auto finished = FinishBake(); !finished) {
            return finished;
        }

        return ListInstances();
    }

    // SkyCaptureKey다. Run과 함께 부르지 않는다.
    Result<ContentHash> SkyKey(bool hasTargets) noexcept {
        using Out = Result<ContentHash>;
        if (auto ready = keys_.Initialize(); !ready) {
            return Out::Failure(ready.Error());
        }

        const BakeSky& sky = out_.scene.sky.Value();
        NuggetKeyWriter writer;
        if (auto written = WriteSkyCapture(writer); !written) {
            return Out::Failure(written.Error());
        }

        writer.WriteU32(sky.resolution);
        writer.WriteBool(sky.lowerHemisphereIsBlack);
        WriteColor(writer, sky.lowerHemisphereColor);
        WriteReals(writer, out_.scene.origin);
        // 상한이 모자라면 찍지 않고 IGN019다.
        writer.WriteU32(state_.cpuMemoryBudgetMiB);
        writer.WriteBool(hasTargets);
        if (!hasTargets) {
            return writer.Finish();
        }

        // 물체를 찍는 광선이 쓰는 값이다. 레벨 지문은 seed를 품질로 보아 넣지 않는다.
        writer.WriteU64(state_.settings.seed);
        WriteReal(writer, state_.settings.maxRayDistance);
        WriteKey(writer, sky.key);

        if (auto digested = DigestGroups(); !digested) {
            return Out::Failure(digested.Error());
        }

        writer.WriteList(groups_.Size());
        // 레벨 지문에는 굽기 집합 판정 전의 값만 들지만, 표면의 색은 실제로 할당한 라이트맵의
        // 칸마다 평가한 것이다.
        writer.WriteList(state_.instanceOrder.Size());
        for (const uint32 number : state_.instanceOrder) {
            writer.WriteU32(state_.instances[number].flags);
            writer.WriteU32(state_.instances[number].resolution);
        }

        writer.WriteList(groups_.Size());
        for (const UniquePtr<LevelGroup>& group : groups_) {
            writer.WriteDigest(group->digest);
        }

        return writer.Finish();
    }

private:
    // Level마다 인스턴스와 광원의 해시를 낸다.
    Result<void> DigestGroups() noexcept {
        if (auto grouped = MakeGroups(); !grouped) {
            return grouped;
        }

        if (auto digested = DigestMeshes(); !digested) {
            return digested;
        }

        for (usize number = 0; number < state_.instanceOrder.Size(); ++number) {
            WriteInstance(number);
        }

        for (usize number = 0; number < state_.lights.Size(); ++number) {
            WriteLight(state_.lights[number], out_.scene.lights[number], LightItem);
        }

        // 하늘에 비출 표면이 없으면 하늘 전용 광원은 하는 일이 없다. sky 재질이 읽는 광원은 하늘
        // 항목에 든다.
        if (HasLitSkyTarget()) {
            for (const LightRecord& record : state_.skyOnlyLights) {
                WriteLight(record, record.light, SkyOnlyLightItem);
            }
        }

        for (const UniquePtr<LevelGroup>& group : groups_) {
            auto digest = group->writer.Finish();
            if (!digest) {
                return Result<void>::Failure(digest.Error());
            }

            group->digest = digest.Value();
        }

        return Result<void>::Success();
    }

    // 대상 Level마다 묶음 하나다((에셋 id, 인스턴스 Guid) 순, 겹치지 않음).
    Result<void> MakeGroups() noexcept {
        algo::Sort(state_.levels.View(),
                   [](const TargetLevelRecord& left, const TargetLevelRecord& right) noexcept {
                       return BakeTargetLevelLess(left.target, right.target);
                   });
        for (const TargetLevelRecord& level : state_.levels) {
            if (!groups_.IsEmpty() && groups_[groups_.Size() - 1]->target == level.target) {
                groups_[groups_.Size() - 1]->main |= level.main;
                groups_[groups_.Size() - 1]->inBuildSet |= level.inBuildSet;
                continue;
            }

            auto made = UniquePtr<LevelGroup>::TryMake(state_.allocator);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value()->target = level.target;
            made.Value()->main = level.main;
            made.Value()->inBuildSet = level.inBuildSet;
            if (auto pushed = groups_.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 원소는 모두 순회한 Level에서 왔으므로 늘 있다.
    NuggetKeyWriter& WriterOf(const BakeTargetLevel& target) noexcept {
        const usize at = algo::LowerBound(
            groups_.View(), target,
            [](const UniquePtr<LevelGroup>& group, const BakeTargetLevel& key) noexcept {
                return BakeTargetLevelLess(group->target, key);
            });
        return groups_[at]->writer;
    }

    // (메시, LOD)마다 빌드 결과와 section 범위, 라이트맵 채널의 해시다.
    Result<void> DigestMeshes() noexcept {
        if (auto reserved = meshBase_.TryReserve(state_.meshes.Size()); !reserved) {
            return reserved;
        }

        for (uint32 number = 0; number < state_.meshes.Size(); ++number) {
            const MeshAsset& mesh = state_.meshes[number];
            (void)meshBase_.TryPushBack(meshes_.Size());
            for (uint32 lod = 0; lod < mesh.lods.Size(); ++lod) {
                auto built = keys_.MeshDigest(number, lod);
                if (!built) {
                    return Result<void>::Failure(built.Error());
                }

                NuggetKeyWriter writer;
                writer.WriteDigest(built.Value());
                writer.WriteU32(mesh.lightmapChannel);
                writer.WriteList(mesh.lods[lod].sections.Size());
                for (const MeshBuildSection& section : mesh.lods[lod].sections) {
                    writer.WriteU32(section.firstIndex);
                    writer.WriteU32(section.triangleCount);
                    writer.WriteBool(section.castShadow);
                }

                auto digest = writer.Finish();
                if (!digest) {
                    return Result<void>::Failure(digest.Error());
                }

                if (auto pushed = meshes_.TryPushBack(digest.Value()); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 하늘에 찍는 인스턴스에 sky 재질이 아닌 구획이 있는지다.
    bool HasLitSkyTarget() const noexcept {
        const BakeScene& scene = out_.scene;
        for (usize number = 0; number < state_.instanceOrder.Size(); ++number) {
            const InstanceRecord& record = state_.instances[state_.instanceOrder[number]];
            if ((record.flags & BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture)) == 0) {
                continue;
            }

            const MeshAsset& mesh = state_.meshes[state_.meshComponents[record.component].mesh];
            const usize sections = mesh.lods[record.lod].sections.Size();
            const uint32 first = scene.instances[number].firstMaterial;
            for (usize section = 0; section < sections; ++section) {
                const uint32 combo = scene.instanceMaterials[first + section];
                if (state_.materials[combo].skyMaterial == NoSkyMaterial) {
                    return true;
                }
            }
        }

        return false;
    }

    // 장면 인스턴스 number다. 플래그와 해상도는 굽기 집합 판정 전의 값이다(고른 Level만 구워도
    // 지문이 같다).
    void WriteInstance(usize number) noexcept {
        const BakeScene& scene = out_.scene;
        const InstanceRecord& record = state_.instances[state_.instanceOrder[number]];
        const MeshComponent& component = state_.meshComponents[record.component];
        const MeshAsset& mesh = state_.meshes[component.mesh];
        NuggetKeyWriter& writer = WriterOf(component.level);
        writer.WriteU32(InstanceItem);
        WriteKey(writer, record.key);
        writer.WriteU32(record.subIndex);
        writer.WriteU32(record.lod);
        WriteReals(writer, InstanceWorld(component, record.subIndex));
        WriteReals(writer, component.actorPosition);
        writer.WriteU32(component.flags);
        // 굽는 물체가 하늘 전용이 되면(또는 그 반대) 라이트맵과 그림자가 바뀐다.
        writer.WriteBool(component.skyOnly);
        writer.WriteBool((record.flags & BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture)) != 0);
        WriteReal(writer, component.diffuseBoost);
        WriteReal(writer, component.emissiveBoost);
        writer.WriteU32(static_cast<uint32>(component.lightmapType));
        writer.WriteI64(component.overridesResolution ? component.overriddenResolution
                                                      : mesh.resolution);
        // 항목 지문에만 드는 값이다. 항목이 달라지면 레벨도 달라져야 한다(라이트맵이 떨어졌는데
        // 다시 구우라는 알림이 없으면 안 된다).
        writer.WriteBool(component.overridesResolution);
        writer.WriteDigest(mesh.shapeKey);
        writer.WriteDigest(meshes_[meshBase_[component.mesh] + record.lod]);
        const usize sections = mesh.lods[record.lod].sections.Size();
        const uint32 first = scene.instances[number].firstMaterial;
        for (usize section = 0; section < sections; ++section) {
            const MaterialRecord& material =
                state_.materials[scene.instanceMaterials[first + section]];
            writer.WriteDigest(material.digest);
            // 읽는 값만 쓴다. 읽지 않는 물체의 지문은 값과 관계없이 그대로다.
            uint64 reads = CustomPrimitiveDataReadsOf(state_, material);
            if (material.skyMaterial != NoSkyMaterial) {
                reads |=
                    CustomPrimitiveDataReadsOf(state_, state_.skyMaterials[material.skyMaterial]);
            }

            WriteCustomPrimitiveData(writer, reads, component.customPrimitiveData);
        }

        // 물체 경계를 읽는 머티리얼의 결과가 확장을 따른다. 확장이 없는 메시는 적지 않아, 이 값이
        // 없던 때 구운 레벨의 지문이 그대로다.
        if (mesh.hasBoundsExtension) {
            writer.WriteU32(BoundsExtensionItem);
            WriteReals(writer, mesh.materialBounds.boxMin);
            WriteReals(writer, mesh.materialBounds.boxMax);
        }
    }

    void WriteLight(const LightRecord& record, const BakeLight& light, uint32 item) noexcept {
        NuggetKeyWriter& writer = WriterOf(record.level);
        writer.WriteU32(item);
        WriteKey(writer, light.key);
        writer.WriteU64(record.fingerprint);
        // 항목 지문에 없는 값이다. 채널 후보는 광원 함수를 붙이거나 떼면 바뀐다(14.11.2절).
        const bool isCandidate = IsShadowChannelCandidate(light);
        writer.WriteBool(isCandidate);
        if (isCandidate) {
            writer.WriteU32(ShadowChannelVersion);
        }

        WriteReals(writer, record.worldPosition);
        WriteReal(writer, record.intensity);
        WriteColor(writer, record.color);
        WriteReal(writer, light.sourceRadius);
        WriteReal(writer, light.softSourceRadius);
        WriteReal(writer, light.sourceLength);
        WriteReal(writer, light.lightSourceAngle);
        writer.WriteBool(light.iesProfile.HasValue());
        if (light.iesProfile.HasValue()) {
            writer.WriteU32(light.iesProfile.Value().width);
            writer.WriteU32(light.iesProfile.Value().height);
            WriteArray(writer, light.iesProfile.Value().values);
        }

        writer.WriteBool(record.iesBrightness.present);
        WriteReal(writer, record.iesBrightness.brightness);
        WriteReal(writer, record.iesBrightness.textureMultiplier);
        writer.WriteBool(light.sourceTexture.HasValue());
        if (light.sourceTexture.HasValue()) {
            writer.WriteU32(light.sourceTexture.Value().width);
            writer.WriteU32(light.sourceTexture.Value().height);
            WriteArray(writer, light.sourceTexture.Value().texels);
        }

        writer.WriteBool(record.isAtmosphereSun);
        if (record.isAtmosphereSun) {
            WriteAtmosphere(writer, state_.atmosphere);
        }
    }

    // CapturedScene 하늘을 정하는 값이다. 먼 기하는 인스턴스와 광원 항목에 있다.
    Result<void> WriteSkyCapture(NuggetKeyWriter& writer) noexcept {
        const SkyRecord& sky = state_.skies[0];
        writer.WriteU32(SkyCaptureVersion);
        WriteReals(writer, sky.position);
        WriteReal(writer, sky.distanceThreshold);
        writer.WriteBool(sky.emissiveOnly);
        WriteReal(writer, out_.scene.sky.Value().lowerHemisphereColor.a);
        WriteSkyAtmosphere(writer, state_.atmosphere);
        WriteFog(writer, state_.fog);
        // 쓰는 매질이 없는 태양은 하늘을 바꾸지 않는다.
        const bool usesSuns = state_.atmosphere.present || state_.cloud.present;
        for (const DirectionalRecord* sun : state_.atmosphereSuns) {
            WriteSun(writer, usesSuns ? sun : nullptr);
        }

        WriteSun(writer, state_.fog.present ? state_.fogSun : nullptr);
        if (auto written = WriteSkyMaterials(writer); !written) {
            return written;
        }

        writer.WriteBool(state_.cloud.present);
        if (!state_.cloud.present) {
            return Result<void>::Success();
        }

        auto material = keys_.CloudDigest();
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        writer.WriteDigest(material.Value());
        WriteCloud(writer, state_.cloud);
        for (const DirectionalRecord* sun : state_.atmosphereSuns) {
            WriteCloudLight(writer, sun);
        }

        WriteCloudOcclusion(writer, sky.cloudOcclusion);
        return Result<void>::Success();
    }

    // 하늘에 찍는 sky 재질과, 그 재질이 읽는 광원이다.
    Result<void> WriteSkyMaterials(NuggetKeyWriter& writer) noexcept {
        bake_material::BakeSkyReads reads;
        writer.WriteList(state_.skyMaterials.Size());
        for (uint32 number = 0; number < state_.skyMaterials.Size(); ++number) {
            auto digest = keys_.SkyDigest(number);
            if (!digest) {
                return Result<void>::Failure(digest.Error());
            }

            writer.WriteDigest(digest.Value());
            reads |= state_.translations[state_.skyMaterials[number].translation]->scan.skyReads;
        }

        writer.WriteBool(reads.lights);
        if (reads.lights) {
            WriteSun(writer, state_.mainDirectional);
            for (const DirectionalRecord* sun : state_.atmosphereSuns) {
                WriteSun(writer, sun);
            }
        }

        return Result<void>::Success();
    }

    // World 전체에 걸친 값이다: 답을 바꾸는 설정, 하늘, 볼륨, portal.
    Result<ContentHash> EnvironmentDigest() noexcept {
        const BakeSceneSettings& settings = state_.settings;
        NuggetKeyWriter writer;
        writer.WriteI64(settings.maxBounces);
        WriteColor(writer, settings.environmentColor);
        WriteReal(writer, settings.environmentIntensity);
        WriteReal(writer, settings.maxRayDistance);
        writer.WriteBool(settings.forceVolumeLightmapsOnly);
        // 볼륨의 격자와 벽돌이 달라진다. 품질을 정하는 설정은 넣지 않는다.
        WriteReal(writer, settings.volumeLightmapDetailCellSize);
        WriteReal(writer, settings.volumeLightmapMaximumBrickMemoryMiB);
        writer.WriteBool(out_.scene.sky.HasValue());
        if (out_.scene.sky.HasValue()) {
            const BakeSky& sky = out_.scene.sky.Value();
            WriteKey(writer, sky.key);
            writer.WriteU32(static_cast<uint32>(sky.mobility));
            writer.WriteBool(sky.castShadow);
            writer.WriteU32(sky.resolution);
            writer.WriteBool(state_.CapturesSky());
            if (state_.CapturesSky()) {
                if (auto written = WriteSkyCapture(writer); !written) {
                    return Result<ContentHash>::Failure(written.Error());
                }
            } else {
                WriteArray(writer, sky.faces);
            }

            writer.WriteBool(sky.lowerHemisphereIsBlack);
            WriteColor(writer, sky.lowerHemisphereColor);
            WriteColor(writer, sky.color);
            WriteReal(writer, sky.intensity);
            WriteReal(writer, sky.indirectLightingIntensity);
        }

        writer.WriteList(state_.importanceVolumes.Size());
        for (const VolumeRecord& volume : state_.importanceVolumes) {
            WriteVolume(writer, volume);
        }

        writer.WriteList(state_.densityVolumes.Size());
        for (const VolumeRecord& volume : state_.densityVolumes) {
            WriteVolume(writer, volume);
        }

        writer.WriteList(state_.portals.Size());
        for (const PortalRecord& portal : state_.portals) {
            WriteKey(writer, portal.key);
            WriteReals(writer, portal.world);
        }

        return writer.Finish();
    }

    // Level 인스턴스가 아닌 Level마다 지문을 낸다. 인스턴스의 결과는 주 Level 자료에
    // 있으므로(9.6절) 주 Level 지문에 이어 쓴다.
    Result<void> FinishLevels() noexcept {
        auto environment = EnvironmentDigest();
        if (!environment) {
            return Result<void>::Failure(environment.Error());
        }

        for (const UniquePtr<LevelGroup>& group : groups_) {
            if (!(group->target.levelInstance == Guid{})) {
                continue;
            }

            NuggetKeyWriter writer;
            WriteFingerprintHead(writer, FingerprintKind::Level);
            writer.WriteDigest(environment.Value());
            writer.WriteDigest(group->digest);
            if (group->main) {
                WriteInstanceGroups(writer);
            }

            auto fingerprint = FinishFingerprint(writer);
            if (!fingerprint) {
                return Result<void>::Failure(fingerprint.Error());
            }

            if (group->main) {
                out_.mainLevel = group->target.level;
            }

            if (group->inBuildSet) {
                if (auto pushed = out_.publishLevels.TryPushBack(group->target.level); !pushed) {
                    return pushed;
                }
            }

            const BakeLevelFingerprint made{group->target.level, fingerprint.Value()};
            if (auto pushed = out_.levelFingerprints.TryPushBack(made); !pushed) {
                return pushed;
            }

            if (group->target.level.IsNull()) {
                continue;
            }

            if (auto pushed = out_.bakedLevels.TryPushBack(group->target.level); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 모든 Level의 지문을 하나로 합친다. 한 Level의 빛은 다른 Level의 물체와 광원에도 달렸다.
    // Level 인스턴스는 주 Level의 지문에 들어 있다.
    Result<void> FinishBake() noexcept {
        NuggetKeyWriter writer;
        WriteFingerprintHead(writer, FingerprintKind::Bake);
        writer.WriteBool(state_.settings.supportLowQualityLightmaps);
        writer.WriteList(out_.levelFingerprints.Size());
        for (const BakeLevelFingerprint& level : out_.levelFingerprints) {
            writer.WriteGuid(level.level.value);
            writer.WriteU64(level.fingerprint);
        }

        auto fingerprint = FinishFingerprint(writer);
        if (!fingerprint) {
            return Result<void>::Failure(fingerprint.Error());
        }

        out_.bakeFingerprint = fingerprint.Value();
        return Result<void>::Success();
    }

    Result<void> ListInstances() noexcept {
        for (const UniquePtr<LevelGroup>& group : groups_) {
            if (group->target.levelInstance == Guid{}) {
                continue;
            }

            if (auto pushed = out_.bakedLevelInstances.TryPushBack(group->target.levelInstance);
                !pushed) {
                return pushed;
            }
        }

        // 묶음은 에셋 id가 먼저라 Guid 순이 아니다.
        algo::Sort(
            out_.bakedLevelInstances.View(),
            [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
        return Result<void>::Success();
    }

    // 묶음 순((에셋 id, 인스턴스 Guid))이라 편입 순서와 관계없다.
    void WriteInstanceGroups(NuggetKeyWriter& writer) noexcept {
        for (const UniquePtr<LevelGroup>& group : groups_) {
            if (group->target.levelInstance == Guid{}) {
                continue;
            }

            writer.WriteGuid(group->target.level.value);
            writer.WriteGuid(group->target.levelInstance);
            writer.WriteDigest(group->digest);
        }
    }

    ExtractState& state_;
    BakeExtractResult& out_;
    Array<UniquePtr<LevelGroup>> groups_;
    SurfaceKeys keys_;
    // 메시마다 meshes_에서의 시작 자리와 (메시, LOD) 해시다.
    Array<usize> meshBase_;
    Array<ContentHash> meshes_;
};

} // namespace

} // namespace extract_fingerprints

Result<ContentHash> SkyCaptureKey(ExtractState& state, BakeExtractResult& out,
                                  bool hasTargets) noexcept {
    return extract_fingerprints::LevelFingerprints(state, out).SkyKey(hasTargets);
}

Result<void> FingerprintLevels(ExtractState& state, BakeExtractResult& out) noexcept {
    if (HasError(state)) {
        out.instanceFingerprints.Clear();
        out.lightFingerprints.Clear();
        return Result<void>::Success();
    }

    return extract_fingerprints::LevelFingerprints(state, out).Run();
}

} // namespace rocks::bake_extract
