#pragma once

#include "../../IgnisRunner/Tests/BakeRunFolder.h"
#include "IgnisExtractFixture.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakedLightmapBuildDesc.h>
#include <Ignis/RunBakeWorker.h>
#include <IgnisCore/Backend/BakeDepthMapUnitFile.h>
#include <IgnisCore/Backend/BakeShadowUnitFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/BakeTexelPoints.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Lightmap/BakedAllocationFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <IgnisRunner/RunBake.h>

namespace rocks::ignis_extract_test {

// 굽기 시험의 라이트맵 해상도다. 형태는 그대로 두고 texel 수만 줄여 짧게 끝낸다.
inline constexpr int32 CornellBakeWallResolution = 32;
inline constexpr int32 CornellBakeBlockResolution = 16;
inline constexpr uint32 CornellBakeThreads = 4;
inline constexpr uint32 CornellBakeMemoryMiB = 1024;

// 거리 감쇠 창과 barn door가 값을 바꾸지 않는 광원 값이다. 둘은 UE 고유의 식이라 물리 렌더러와
// 대조할 때 뺀다.
inline constexpr float CornellFarAttenuation = 1.0e6f;

struct CornellBakeDesc {
    ComponentMobility lightMobility = ComponentMobility::Static;
    int32 samples = 1;
    // 참이면 광원을 물리 렌더러와 같은 모양으로 둔다.
    bool isPhysicalLight = false;
    // 누적 값과 견주는 시험이 많아 기본은 denoise하지 않는다.
    LightBakeDenoiseMode denoise = LightBakeDenoiseMode::None;
    LightBakeDenoiser denoiser = LightBakeDenoiser::FireflyRemover;
    // 상자를 지은 뒤, 추출하기 전에 장면에 더한다. 거짓이면 준비가 실패한다.
    bool (*decorate)(Fixture& fixture, void* context) noexcept = nullptr;
    void* decorateContext = nullptr;
};

// Cornell box를 만들고 추출해 끝까지 굽는 시험 장면이다(Docs/Design/Ignis 14.10.13절).
//
// 예:
//   CornellBoxBake bake;
//   REQUIRE(bake.Prepare({.samples = 4}));
//   REQUIRE(bake.Run());
//   bake.Files()[0].texels ...
class CornellBoxBake {
public:
    CornellBoxBake() noexcept
        : folder_(fixture_.env.allocator), units_(fixture_.env.allocator),
          files_(fixture_.env.allocator), shadows_(fixture_.env.allocator),
          depthMaps_(fixture_.env.allocator), allocations_(fixture_.env.allocator) {
    }

    // 장면을 만들고 추출해 장면 파일을 쓴다.
    bool Prepare(const CornellBakeDesc& desc) noexcept {
        CornellBoxOptions options;
        options.lightMobility = desc.lightMobility;
        if (!fixture_.ready || !fixture_.Build(options) || !SetResolutions() ||
            (desc.isPhysicalLight && !MakeLightPhysical()) ||
            (desc.decorate != nullptr && !desc.decorate(fixture_, desc.decorateContext))) {
            return false;
        }

        const bool isSet = fixture_.EditSettings([&](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.giSamples = desc.samples;
            settings.lightBakeSettings.denoise = desc.denoise;
            settings.lightBakeSettings.denoiser = desc.denoiser;
        });
        if (!isSet || !fixture_.Extract(extracted_).IsOk()) {
            return false;
        }

        PrintDiagnostics(extracted_);
        auto units = ignis::ListBakeWorkUnits(Scene(), 0, fixture_.env.allocator);
        if (extracted_.status != BakeExtractStatus::Ok || !units) {
            return false;
        }

        units_ = Move(units.Value());
        return folder_.WriteScene(Scene());
    }

    // 이 프로세스에서 굽고 결과를 읽는다.
    bool Run() noexcept {
        ignis::BakeRunDesc desc;
        desc.scenePath = folder_.ScenePath();
        desc.outDirectory = folder_.Out();
        desc.threads = CornellBakeThreads;
        desc.memoryBudgetBytes = uint64{CornellBakeMemoryMiB} << 20;
        return ignis::RunBake(desc, fixture_.env.allocator) == ignis::BakeWorkerExit::Success &&
               ReadResult() && ReadUnits();
    }

    // IgnisWorker 프로세스로 굽고 결과를 읽는다.
    bool RunInWorker() noexcept {
        BakeWorkerRunDesc desc;
        desc.scenePath = folder_.ScenePath();
        desc.sceneRevision = RevisionOf(extracted_);
        desc.outDirectory = folder_.Out();
        desc.threads = CornellBakeThreads;
        desc.memoryBudgetMiB = CornellBakeMemoryMiB;
        return RunBakeWorker(desc, run_) && run_.status == BakeWorkerRunStatus::Ok &&
               run_.diagnostics.IsEmpty() && ReadUnits();
    }

    // 구운 할당 파일을 atlas로 모으는 입력이다. 이 객체를 가리킨다.
    BakedLightmapBuildDesc AtlasDesc() const noexcept {
        BakedLightmapBuildDesc desc;
        desc.extracted = &extracted_;
        desc.run = &run_;
        desc.outDirectory = folder_.Out();
        return desc;
    }

    const BakeScene& Scene() const noexcept {
        return extracted_.scene;
    }

    Span<const ignis::BakeWorkUnit> Units() const noexcept {
        return units_.View();
    }

    // 라이트맵 단위의 결과다. 라이트맵 단위는 Units()의 앞에 모여 있으므로 번호가 같다.
    Span<const ignis::BakeUnitFile> Files() const noexcept {
        return files_.View();
    }

    // 정적 그림자 단위의 결과다. 광원이 Stationary일 때만 있다.
    Span<const ignis::BakeShadowUnitFile> Shadows() const noexcept {
        return shadows_.View();
    }

    // 정적 그림자 깊이 맵 단위의 결과다. Stationary 광원마다 하나다.
    Span<const ignis::BakeDepthMapUnitFile> DepthMaps() const noexcept {
        return depthMaps_.View();
    }

    // 후처리를 마친 할당이다. BakeScene::allocations와 번호가 같다.
    Span<const ignis::BakedAllocationFile> Allocations() const noexcept {
        return allocations_.View();
    }

    // 정적 그림자의 광원 상태와 texel 값만의 해시다.
    ContentHash HashShadows() const noexcept {
        static_assert(sizeof(ignis::BakeShadowState) == 1);
        ContentHasher hasher;
        for (const ignis::BakeShadowUnitFile& file : shadows_) {
            for (const ignis::BakeShadowLight& light : file.data.lights) {
                const uint8 values[] = {static_cast<uint8>(light.light),
                                        static_cast<uint8>(light.channel),
                                        static_cast<uint8>(light.state)};
                hasher.Update(Span<const uint8>(values));
            }

            for (const Array<float>& channel : file.data.channels) {
                hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(channel.Data()),
                                                channel.Size() * sizeof(float)));
            }
        }

        return hasher.Finish();
    }

    // 정적 그림자 단위의 texel마다 visit(Span<const BakeTexelPoint>, 값, texel의 반대각선 cm)을
    // 부른다. 표본점이 없는 texel은 지나간다.
    template <class Visit>
    bool ForEachShadowTexel(uint32 channel, Visit&& visit) noexcept {
        for (const ignis::BakeShadowUnitFile& file : shadows_) {
            const Array<float>& values = file.data.channels[channel];
            Optional<ignis::BakeTexelPoints> points;
            if (!BuildPoints(file.header.unit, points)) {
                return false;
            }

            for (usize texel = 0; texel < values.Size(); ++texel) {
                const Span<const ignis::BakeTexelPoint> own =
                    points.Value().PointsOf(static_cast<uint32>(texel));
                if (!own.IsEmpty()) {
                    visit(own, values[texel],
                          TexelReachOf(file.header.unit.allocation, own[0].triangle));
                }
            }
        }

        return true;
    }

    // 누적 값만의 해시다. 단위 파일의 해시와 달리 장면 형식의 판이 올라도 바뀌지 않는다.
    ContentHash HashTexels() const noexcept {
        using ignis::BakeTexelAccumulator;
        // 사이에 빈 byte가 없어 그대로 해시할 수 있다.
        constexpr usize GatheredGroups = 3;
        constexpr usize SampleCounters = 4;
        static_assert(sizeof(ignis::GatheredLightmapSample) % sizeof(float) == 0);
        static_assert(sizeof(BakeTexelAccumulator) ==
                      GatheredGroups * sizeof(ignis::GatheredLightmapSample) + sizeof(Vec3) +
                          SampleCounters * sizeof(uint32));
        ContentHasher hasher;
        for (const ignis::BakeUnitFile& file : files_) {
            hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(file.texels.Data()),
                                            file.texels.Size() * sizeof(BakeTexelAccumulator)));
        }

        return hasher.Finish();
    }

    // 벽의 안쪽 면이나 블록의 닿을 수 있는 면에 있는 유효한 texel마다
    // visit(CornellPart, Span<const BakeTexelPoint>, 조도)를 부른다.
    template <class Visit>
    bool ForEachVisibleTexel(Visit&& visit) noexcept {
        return ForEachBakedTexel([&](CornellPart part, Span<const ignis::BakeTexelPoint> points,
                                     const Vec3& irradiance, const ignis::BakedAllocation&,
                                     usize) noexcept { visit(part, points, irradiance); });
    }

    // 위와 같고 그 texel이 든 할당과 할당 안 texel 번호도 준다.
    template <class Visit>
    bool ForEachBakedTexel(Visit&& visit) noexcept {
        for (usize index = 0; index < files_.Size(); ++index) {
            const ignis::BakeWorkUnit& unit = units_[index];
            CornellPart part = CornellPart::Divider;
            Optional<ignis::BakeTexelPoints> points;
            if (!FindPart(unit.allocation, part) || !BuildPoints(unit, points)) {
                return false;
            }

            for (uint32 texel = 0; texel < unit.rect.width * unit.rect.height; ++texel) {
                const Span<const ignis::BakeTexelPoint> own = points.Value().PointsOf(texel);
                const ignis::BakeTexelAccumulator& value = files_[index].texels[texel];
                if (own.IsEmpty() || value.IsInvalid() || !AreVisible(part, own)) {
                    continue;
                }

                const ignis::BakedAllocation& baked = allocations_[unit.allocation].baked;
                const usize x = unit.rect.x + texel % unit.rect.width;
                const usize y = unit.rect.y + texel / unit.rect.width;
                visit(part, own, IrradianceOf(value), baked, y * baked.key.width + x);
            }
        }

        return true;
    }

private:
    // 직접 항은 표본 수로, 모음은 뒷면에 닿지 않은 표본 수로 나눈다(14.10.10절).
    static Vec3 IrradianceOf(const ignis::BakeTexelAccumulator& value) noexcept {
        const auto samples = static_cast<float>(value.sampleCount);
        const auto open = static_cast<float>(value.sampleCount - value.backfaceCount);
        return value.direct.incidentLighting * (1.0f / samples) +
               value.gathered.incidentLighting * (1.0f / open);
    }

    // 두 면이 한 texel을 나눠 가지면 거짓이다.
    static bool AreVisible(CornellPart part, Span<const ignis::BakeTexelPoint> points) noexcept {
        for (const ignis::BakeTexelPoint& point : points) {
            if (!IsVisible(part, point)) {
                return false;
            }
        }

        return true;
    }

    static bool IsVisible(CornellPart part, const ignis::BakeTexelPoint& point) noexcept {
        constexpr float SameSide = 0.5f;
        const Vec3& normal = point.geometricNormal;
        switch (part) {
        case CornellPart::Floor:
            return normal.z > SameSide;
        case CornellPart::Ceiling:
            return normal.z < -SameSide;
        case CornellPart::Back:
            return normal.x < -SameSide;
        case CornellPart::Left:
            return normal.y > SameSide;
        case CornellPart::Right:
            return normal.y < -SameSide;
        case CornellPart::ShortBlock:
        case CornellPart::TallBlock:
            return normal.z > -SameSide;
        case CornellPart::Divider:
            break;
        }

        return false;
    }

    bool SetResolutions() noexcept {
        for (usize index = 0; index < CornellInstances; ++index) {
            const auto part = static_cast<CornellPart>(index);
            const bool isBlock = index >= CornellWallCount;
            if (!fixture_.EditPart(part, [&](StaticMeshComponent& component) noexcept {
                    return component.SetOverriddenLightMapRes(isBlock ? CornellBakeBlockResolution
                                                                      : CornellBakeWallResolution);
                })) {
                return false;
            }
        }

        return true;
    }

    bool MakeLightPhysical() noexcept {
        return fixture_.Edit<RectLightComponent>(
            fixture_.box.light, [](RectLightComponent& light) noexcept -> Result<void> {
                if (auto set = light.SetAttenuationRadius(CornellFarAttenuation); !set) {
                    return set;
                }

                return light.SetBarnDoorLength(RectLightComponent::MinBarnDoorLength);
            });
    }

    // worker 프로세스 없이 구웠을 때 result.rigr을 직접 읽는다.
    bool ReadResult() noexcept {
        Array<uint8> bytes(fixture_.env.allocator);
        if (!folder_.Read(ignis::BakeResultFileName, bytes)) {
            return false;
        }

        auto file = ignis::ReadBakeResultFile(bytes.View(), fixture_.env.allocator);
        if (!file) {
            return false;
        }

        run_.file = Move(file.Value());
        run_.status = BakeWorkerRunStatus::Ok;
        return true;
    }

    bool ReadUnits() noexcept {
        Allocator& allocator = fixture_.env.allocator;
        files_.Clear();
        shadows_.Clear();
        depthMaps_.Clear();
        const uint32 lightCount = static_cast<uint32>(Scene().lights.Size());
        for (const ignis::BakeWorkUnit& unit : units_) {
            auto name = ignis::BakeUnitFileName(unit.index, allocator);
            auto path =
                name ? TryFormat(allocator, "{}/{}", ignis::BakeUnitFolderName, name.Value().View())
                     : Result<String>::Failure(name.Error());
            Array<uint8> bytes(allocator);
            if (!path || !folder_.Read(path.Value().View(), bytes)) {
                return false;
            }

            bool isRead = false;
            switch (unit.kind) {
            case ignis::BakeWorkUnitKind::Lightmap:
                isRead = Keep(ignis::ReadBakeUnitFile(bytes.View(), allocator), unit, files_);
                break;
            case ignis::BakeWorkUnitKind::StaticShadow:
                isRead = Keep(ignis::ReadBakeShadowUnitFile(bytes.View(), lightCount, allocator),
                              unit, shadows_);
                break;
            case ignis::BakeWorkUnitKind::ShadowDepthMap:
                isRead = Keep(ignis::ReadBakeDepthMapUnitFile(bytes.View(), allocator), unit,
                              depthMaps_);
                break;
            case ignis::BakeWorkUnitKind::VolumeBricks:
                break;
            }

            if (!isRead) {
                return false;
            }
        }

        return !files_.IsEmpty() && ReadAllocations(lightCount);
    }

    bool ReadAllocations(uint32 lightCount) noexcept {
        Allocator& allocator = fixture_.env.allocator;
        allocations_.Clear();
        Array<uint8> bytes(allocator);
        for (uint32 index = 0; index < Scene().allocations.Size(); ++index) {
            auto name = ignis::BakeAllocationFileName(index, allocator);
            if (!name) {
                return false;
            }

            auto path =
                TryFormat(allocator, "{}/{}", ignis::BakeAllocationFolderName, name.Value().View());
            if (!path || !folder_.Read(path.Value().View(), bytes)) {
                return false;
            }

            auto file = ignis::ReadBakedAllocationFile(bytes.View(), lightCount, allocator);
            if (!file || file.Value().baked.key.allocation != index ||
                !allocations_.TryPushBack(Move(file.Value()))) {
                return false;
            }
        }

        return true;
    }

    template <class File>
    static bool Keep(Result<File> file, const ignis::BakeWorkUnit& unit,
                     Array<File>& out) noexcept {
        return file && file.Value().header.unit == unit && out.TryPushBack(Move(file.Value()));
    }

    bool FindPart(uint32 allocation, CornellPart& part) noexcept {
        const LightBakeKey& key = Scene().instances[Scene().allocations[allocation].instance].key;
        for (usize index = 0; index < CornellInstances; ++index) {
            part = static_cast<CornellPart>(index);
            if (fixture_.PartKey(part) == key) {
                return true;
            }
        }

        return false;
    }

    // 삼각형 위에서 texel 하나가 차지하는 평행사변형의 긴 대각선 절반(cm)이다.
    float TexelReachOf(uint32 allocation, uint32 triangle) const noexcept {
        // 할당의 바깥 한 줄은 여백이라 UV가 닿지 않는다.
        constexpr uint32 MarginTexels = 2;
        const BakeAllocation& target = Scene().allocations[allocation];
        const BakeInstance& instance = Scene().instances[target.instance];
        const BakeMesh& mesh = Scene().meshes[instance.mesh];
        const uint32* corners = mesh.indices.Data() + static_cast<usize>(triangle) * 3;
        const auto edgeTo = [&](uint32 corner) noexcept {
            return ignis::TransformBakePoint(instance.localToWorld,
                                             mesh.positions[corners[corner]]) -
                   ignis::TransformBakePoint(instance.localToWorld, mesh.positions[corners[0]]);
        };
        const Vec2 uvB = mesh.lightmapUvs[corners[1]] - mesh.lightmapUvs[corners[0]];
        const Vec2 uvC = mesh.lightmapUvs[corners[2]] - mesh.lightmapUvs[corners[0]];
        const float texels = static_cast<float>(target.resolution - MarginTexels);
        const float scale = 1.0f / ((uvB.x * uvC.y - uvB.y * uvC.x) * texels);
        const Vec3 alongU = (edgeTo(1) * uvC.y - edgeTo(2) * uvB.y) * scale;
        const Vec3 alongV = (edgeTo(2) * uvB.x - edgeTo(1) * uvC.x) * scale;
        return math::Max((alongU + alongV).Length(), (alongU - alongV).Length()) * 0.5f;
    }

    bool BuildPoints(const ignis::BakeWorkUnit& unit,
                     Optional<ignis::BakeTexelPoints>& out) noexcept {
        ignis::RunDeterministicBody([&]() noexcept {
            auto points = ignis::BuildTexelSamplePoints(Scene(), unit.allocation, unit.rect,
                                                        fixture_.env.allocator);
            if (points) {
                out.Emplace(Move(points.Value()));
            }
        });
        return out.HasValue();
    }

    Fixture fixture_;
    BakeExtractResult extracted_;
    BakeWorkerRunResult run_;
    ignis::test::BakeRunFolder folder_;
    Array<ignis::BakeWorkUnit> units_;
    Array<ignis::BakeUnitFile> files_;
    Array<ignis::BakeShadowUnitFile> shadows_;
    Array<ignis::BakeDepthMapUnitFile> depthMaps_;
    Array<ignis::BakedAllocationFile> allocations_;
};

} // namespace rocks::ignis_extract_test
