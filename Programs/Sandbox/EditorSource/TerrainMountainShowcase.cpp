#include "TerrainMountainShowcase.h"

#include "MountainAssets.h"
#include "MountainJudge.h"
#include "MountainViewFinder.h"
#include "PngFile.h"
#include "SandboxSpawn.h"
#include "SandboxTestAssets.h"
#include "ScreenHost.h"
#include "ShowcasePicture.h"
#include "TerrainShowcaseSupport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateParams.h>
#include <TerrainTools/World/TerrainPackageLayers.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

using mountain::MountainLayerCount;
using mountain::MountainSample;
using mountain::MountainViewCount;
using mountain::MountainViewKind;
using mountain::MountainViewSamples;

inline constexpr LogCategory LogTerrainMountain{"Sandbox.TerrainMountain"};

// 산맥의 seed다. 다른 값이어도 장면이 선다.
constexpr uint32 MountainSeed = 3;

// 지형은 component 8×8, subsection 63칸 둘이다(정점 1009², UE 권장 크기). 산맥의 네 단계 격자와
// 정점 수가 같다.
constexpr int32 MountainSubsectionQuads = 63;
constexpr int32 MountainSubsections = 2;
constexpr int32 MountainComponents = 8;
constexpr double CentimetersPerMeter = 100.0;

// 재현을 확인하는 작은 산맥의 단계 수다.
constexpr int32 MountainRepeatLevels = 2;

// 해의 그림자가 지형 전체(5 km)에 닿는다. 첫 cascade가 약 30 m만 덮어 발밑의 돌(반지름 25 cm
// 안팎)도 그림자가 진다.
constexpr ShowcaseSunShadow MountainSunShadow = {
    .distance = 500000.0f,
    .cascadeExponent = 5.0f,
    .contactLength = 30.0f,
};

// 고정 노출(EV100)이다. 낮은 해 10 lux가 비추는 풀밭이 화면의 중간쯤에 온다.
constexpr float MountainExposureEv100 = 1.4f;

// 상자를 두른 화면의 고정 노출(EV100)이다. 상자의 빛(40 nit)이 흰색으로 날아가지 않고 자홍으로
// 남는다. 지형은 거의 검게 나와 틈이 더 잘 갈린다.
constexpr float MountainShellExposureEv100 = 7.0f;

// 틈을 찾는 상자의 한 변이 지형의 한 변의 몇 배인가다. 카메라와 지형을 모두 감싼다.
constexpr double MountainShellScale = 1.5;
// 상자를 둔 화면의 후처리 볼륨이 장면의 것을 덮는 우선순위다.
constexpr float MountainShellPriority = 1.0f;

// 카메라를 바꾸고 셰이더 공급이 가라앉은 뒤 화면을 남길 때까지 더 그리는 프레임 수다. 시간 누적
// AA가 앞 화면을 잊고, 하늘빛과 텍스처 mip이 자리를 잡는다.
constexpr uint64 MountainSettleFrames = 240;

// 화면마다 두 번 찍는다: 먼저 셋을 그대로, 그다음 셋을 상자로 감싸고 찍는다. 자리의 번호는 찍는
// 차례이고, 남기지 않는 프레임은 그 다음 자리를 쓴다.
constexpr usize MountainShotCount = MountainViewCount * 2;
constexpr uint32 MountainScratchSlot = MountainShotCount;

// 화면의 카메라가 고른 자리와 달라도 되는 정도다(cm, 회전 축의 내적, 도).
constexpr double MountainCameraDistance = 1.0;
constexpr double MountainCameraAlignment = 0.99999;
constexpr double MountainCameraFieldOfView = 0.01;

// 카메라 광선의 길이(cm)다. 지형의 대각선보다 길다.
constexpr double MountainTraceLength = 800000.0;

// 칠한 weight와 병합한 weight가 달라도 되는 정도다. FinalWeightBlending은 합이 255가 되게 나눈
// 값을 반올림한다.
constexpr int32 MountainWeightTolerance = 1;

// 격자의 모서리에서 잰 자리(m)를 월드 자리(cm)로 바꾼다. 지형의 가운데가 원점이다.
Vec3d MountainToWorld(const Vec3d& meters, const mountain::MountainGrid& grid) noexcept {
    const double half = (grid.size - 1) * static_cast<double>(grid.cell) * 0.5;
    return Vec3d(meters.x - half, meters.y - half, meters.z) * CentimetersPerMeter;
}

} // namespace

TerrainMountainShowcase::TerrainMountainShowcase(Allocator& allocator, EditorPackageSet& packages,
                                                 const char* capturePath) noexcept
    : allocator_(allocator), packages_(packages), capturePath_(capturePath), supply_(allocator),
      mountain_(allocator), merged_(allocator),
      samples_{MountainViewSamples(allocator), MountainViewSamples(allocator),
               MountainViewSamples(allocator)} {
}

Result<void> TerrainMountainShowcase::Populate(World& world) noexcept {
    if (auto built = BuildMountain(); !built) {
        return built;
    }

    if (auto surrounded = SpawnSurroundings(world); !surrounded) {
        return surrounded;
    }

    if (auto cameras = SpawnCameras(world); !cameras) {
        return cameras;
    }

    if (auto spawned = SpawnTerrain(world); !spawned) {
        return spawned;
    }

    Array<AssetId> materials(allocator_);
    if (auto collected = CollectTerrainMaterials(world, terrainGuid_, allocator_, materials);
        !collected) {
        return collected;
    }

    return supply_.SetMaterials(materials.View());
}

Result<void> TerrainMountainShowcase::BuildMountain() noexcept {
    mountain::MountainTerrainDesc desc;
    desc.seed = MountainSeed;
    if (auto built = mountain_.Build(desc); !built) {
        return built;
    }

    if (const StringView fault = mountain_.FindFault(); !fault.IsEmpty()) {
        Log::Error(LogTerrainMountain, "The mountain with seed {Seed} is broken: {Fault}",
                   MountainSeed, fault);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    char hash[ContentHash::HexBytes + 1] = {};
    mountain_.HashContents().ToHex(hash);
    Log::Info(LogTerrainMountain,
              "Mountain seed {Seed}: {Width}x{Height} vertices, contents {Hash}", MountainSeed,
              mountain_.grid.size, mountain_.grid.size, StringView(hash));

    if (capturePath_ != nullptr) {
        // 같은 입력이 같은 산맥을 내는지는 작은 산맥으로 본다.
        desc.levels = MountainRepeatLevels;
        mountain::MountainTerrain first(allocator_);
        mountain::MountainTerrain second(allocator_);
        if (auto built = first.Build(desc); !built) {
            return built;
        }

        if (auto built = second.Build(desc); !built) {
            return built;
        }

        if (first.HashContents() != second.HashContents()) {
            Log::Error(LogTerrainMountain,
                       "The same seed made two different mountains; the generator must be "
                       "repeatable");
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    mountain::MountainViewFinder finder(allocator_, mountain_);
    return finder.Find(shots_);
}

Result<void> TerrainMountainShowcase::SpawnTerrain(World& world) noexcept {
    // scale이 세 축에서 같아야 옆에서 투영한 텍스처가 찌그러지지 않는다.
    const double scale = static_cast<double>(mountain_.grid.cell) * CentimetersPerMeter;
    Array<uint16> heights(allocator_);
    if (auto sized = heights.TryResize(mountain_.heights.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < heights.Size(); ++index) {
        heights[index] = TerrainHeightCodec::FromLocalHeight(static_cast<float>(
            static_cast<double>(mountain_.heights[index]) * CentimetersPerMeter / scale));
    }

    TerrainCreateTargetLayer layers[MountainLayerCount];
    for (usize layer = 0; layer < MountainLayerCount; ++layer) {
        auto name = world.Objects().Names()->TryIntern(mountain::MountainLayerNames[layer]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        layers[layer].name = name.Value();
        layers[layer].layerInfo = mountain::MountainLayerInfos[layer];
    }

    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = MountainSubsectionQuads;
    params.sizing.numSubsections = MountainSubsections;
    params.sizing.componentCountX = MountainComponents;
    params.sizing.componentCountY = MountainComponents;
    params.scale = Vec3d(scale, scale, scale);
    params.material = mountain::MountainTerrainMaterial;
    params.targetLayers = Span<const TerrainCreateTargetLayer>(layers, MountainLayerCount);
    TerrainDiscardChangeSink sink;
    auto terrain = CreateTerrain(world, params, heights.View(), sink);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    auto guid = world.With<Terrain>(terrain.Value(),
                                    [](Terrain& value) noexcept { return value.terrainGuid; });
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    terrain_ = terrain.Value();
    terrainGuid_ = guid.Value();
    if (auto named = CheckLayerNames(world); !named) {
        return named;
    }

    if (auto painted = PaintLayers(world); !painted) {
        return painted;
    }

    if (auto processed = ProcessShowcaseTerrain(world, terrainGuid_, packages_); !processed) {
        return processed;
    }

    return CheckMerge(world);
}

Result<void> TerrainMountainShowcase::CheckLayerNames(World& world) noexcept {
    NamePool& names = *world.Objects().Names();
    TerrainPackageLayers source(packages_, names);
    for (usize layer = 0; layer < MountainLayerCount; ++layer) {
        TerrainPaintLayerBlend blend;
        if (auto found = source.Find(mountain::MountainLayerInfos[layer], blend); !found) {
            return found;
        }

        auto expected = names.TryIntern(mountain::MountainLayerNames[layer]);
        if (!expected) {
            return Result<void>::Failure(expected.Error());
        }

        if (blend.layerName != expected.Value()) {
            Log::Error(LogTerrainMountain,
                       "Layer info {Asset} is not named {Name}; import the terrain content again",
                       mountain::MountainLayerInfos[layer], mountain::MountainLayerNames[layer]);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainMountainShowcase::PaintLayers(World& world) noexcept {
    {
        // 편집 묶음은 component를 빌리므로 병합 전에 놓는다.
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, terrainGuid_, sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        const int32 last = mountain_.grid.size - 1;
        const TerrainVertexRect rect{IntVec2(0, 0), IntVec2(last, last)};
        const Guid layerGuid = edit.Value().LayerAt(0).state.layerGuid;
        for (usize layer = 0; layer < MountainLayerCount; ++layer) {
            auto written =
                edit.Value().Data().WriteWeights(layerGuid, mountain::MountainLayerInfos[layer],
                                                 rect, mountain_.weights[layer].View());
            if (!written) {
                return Result<void>::Failure(written.Error());
            }
        }
    }

    return world.GetSubsystem<TerrainWorldSubsystem>()->RequestFullMerge(
        terrainGuid_, TerrainMergeKind::Weightmap);
}

Result<void> TerrainMountainShowcase::CheckMerge(World& world) noexcept {
    if (auto gathered =
            merged_.Gather(world, terrainGuid_,
                           Span<const AssetId>(mountain::MountainLayerInfos, MountainLayerCount));
        !gathered) {
        return gathered;
    }

    // 지형이 받은 값과 병합한 값이 같아야 화면의 어긋남을 그리기의 잘못으로 볼 수 있다.
    uint32 mismatches = 0;
    if (merged_.Size() == IntVec2(mountain_.grid.size, mountain_.grid.size)) {
        for (usize vertex = 0; vertex < mountain_.grid.Count(); ++vertex) {
            bool same = true;
            for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                same &=
                    math::Abs(int32{merged_.Weight(layer, vertex)} -
                              int32{mountain_.weights[layer][vertex]}) <= MountainWeightTolerance;
            }

            mismatches += same ? 0 : 1;
        }
    } else {
        mismatches = static_cast<uint32>(mountain_.grid.Count());
    }

    if (mismatches != 0 || merged_.SeamMismatches() != 0) {
        Log::Error(LogTerrainMountain,
                   "The merged terrain is wrong: {Weights} vertices differ from the painted "
                   "weights, {Seams} vertices differ across component borders",
                   mismatches, merged_.SeamMismatches());
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

Result<void> TerrainMountainShowcase::SpawnSurroundings(World& world) noexcept {
    if (auto sun = SpawnShowcaseSun(world, Rotator<double>(shots_.sunPitch, shots_.sunYaw, 0.0),
                                    MountainSunShadow);
        !sun) {
        return sun;
    }

    if (auto sky = SpawnSkyEnvironment(world, SandboxSky::Atmosphere); !sky) {
        return sky;
    }

    return SpawnShowcaseExposure(world, MountainExposureEv100);
}

Result<void> TerrainMountainShowcase::SpawnShell(World& world) noexcept {
    // 정육면체 메시는 한 변 100 cm(1 m)다.
    const double side =
        (mountain_.grid.size - 1) * static_cast<double>(mountain_.grid.cell) * MountainShellScale;
    Transform shell = Transform::Identity();
    shell.scale = Vec3d(side, side, side);
    if (auto spawned = SpawnMesh(world, SandboxCubeMesh, shell, mountain::MountainGapMaterial);
        !spawned) {
        return spawned;
    }

    // 밝은 상자의 bloom이 지형 위로 번지면 틈처럼 보인다.
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto volume = world.AddComponent<PostProcessComponent>(actor.Value());
    if (!volume) {
        return Result<void>::Failure(volume.Error());
    }

    auto set = world.With<PostProcessComponent>(
        volume.Value(), [](PostProcessComponent& value) noexcept -> Result<void> {
            PostProcessSettings settings;
            settings.overrideBloomIntensity = true;
            settings.bloomIntensity = 0.0f;
            settings.overrideAutoExposureMinBrightness = true;
            settings.autoExposureMinBrightness = MountainShellExposureEv100;
            settings.overrideAutoExposureMaxBrightness = true;
            settings.autoExposureMaxBrightness = MountainShellExposureEv100;
            value.SetUnbound(true);
            if (auto raised = value.SetPriority(MountainShellPriority); !raised) {
                return raised;
            }

            return value.SetSettings(settings);
        });
    if (!set) {
        return set;
    }

    return supply_.SetMaterials(Span<const AssetId>(&mountain::MountainGapMaterial, 1));
}

Result<void> TerrainMountainShowcase::SpawnCameras(World& world) noexcept {
    for (usize view = 0; view < MountainViewCount; ++view) {
        const mountain::MountainView& shot = shots_.views[view];
        Transform at = Transform::Identity();
        at.translation = MountainToWorld(shot.eye, mountain_.grid);
        at.rotation = Rotator<double>(shot.pitch, shot.yaw, 0.0).ToQuaternion();
        if (view == static_cast<usize>(MountainViewKind::Overview)) {
            if (auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(at)); !start) {
                return Result<void>::Failure(start.Error());
            }
        }

        auto actor = world.SpawnActor<Actor>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto camera = world.AddComponent<CameraComponent>(actor.Value());
        if (!camera) {
            return Result<void>::Failure(camera.Error());
        }

        auto set = world.With<CameraComponent>(
            camera.Value(), [&](CameraComponent& value) noexcept -> Result<void> {
                if (auto placed = value.SetRelativeTransform(at); !placed) {
                    return placed;
                }

                return value.SetFieldOfView(shot.fieldOfView);
            });
        if (!set) {
            return set;
        }

        // 저장한 레벨을 여는 게임이 태그로 시점을 고른다(`--view-tag` — Terrain 9.7.7절).
        auto tag = world.Objects().Names()->TryIntern(
            mountain::NameOf(static_cast<MountainViewKind>(view)));
        if (!tag) {
            return Result<void>::Failure(tag.Error());
        }

        auto tagged = world.With<Actor>(
            actor.Value(), [&tag](Actor& value) noexcept { return value.AddTag(tag.Value()); });
        if (!tagged) {
            return tagged;
        }

        cameras_[view] = actor.Value();
        Log::Info(LogTerrainMountain,
                  "The {View} camera is at ({X}, {Y}, {Z}) cm, pitch {Pitch}, yaw {Yaw}",
                  mountain::NameOf(static_cast<MountainViewKind>(view)), at.translation.x,
                  at.translation.y, at.translation.z, shot.pitch, shot.yaw);
    }

    return Result<void>::Success();
}

bool TerrainMountainShowcase::Fail(const char* what, ErrorCode error) noexcept {
    Log::Error(LogTerrainMountain, "The terrain mountain showcase could not {What}: {Error}",
               StringView(what), ErrorCodeName(error));
    failed_ = true;
    return true;
}

bool TerrainMountainShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    if (failed_ || shot_ == MountainShotCount) {
        return true;
    }

    (void)supply_.Update(frame.connection, frame.shaders, frame.sourceBusy, frame.number);
    if (supply_.IsSettled() && supply_.Counts().failed != 0) {
        return Fail("draw its materials", ErrorCode::NotFound);
    }

    if (capturePath_ == nullptr) {
        return false;
    }

    if (!captureRequested_) {
        if (auto requested = frame.screen.RequestCapture(); !requested) {
            return Fail("request screen captures", requested.Error());
        }

        captureRequested_ = true;
    }

    frame.screen.SetCaptureSlot(MountainScratchSlot);
    if (captured_) {
        // 앞 프레임에 이 화면을 남겼다.
        captured_ = false;
        viewFrame_ = 0;
        ++shot_;
        if (shot_ == MountainShotCount) {
            return true;
        }

        if (shot_ == MountainViewCount) {
            if (auto spawned = SpawnShell(frame.world); !spawned) {
                return Fail("surround its terrain", spawned.Error());
            }

            return false;
        }
    }

    const usize view = shot_ % MountainViewCount;
    if (viewFrame_ == 0) {
        if (frame.player.IsNull()) {
            return false;
        }

        auto switched =
            frame.world.With<PlayerController>(frame.player, [&](PlayerController& value) noexcept {
                value.SetViewTargetWithBlend(cameras_[view]);
            });
        if (!switched) {
            return Fail("switch its camera", switched.Error());
        }

        viewFrame_ = frame.number;
        wait_.Restart();
        return false;
    }

    if (!supply_.IsSettled() ||
        frame.number < math::Max(supply_.SettledFrame(), viewFrame_) + MountainSettleFrames ||
        !wait_.IsReady(frame.screen)) {
        return false;
    }

    // PlayerController는 카메라를 바꾸지 못해도 알리지 않는다.
    if (!IsLookingThrough(view, frame.screen.SceneCamera())) {
        return Fail("look through its camera", ErrorCode::NotReady);
    }

    frame.screen.SetCaptureSlot(static_cast<uint32>(shot_));
    if (shot_ < MountainViewCount) {
        if (auto collected = CollectSamples(frame, samples_[view]); !collected) {
            return Fail("look at its terrain", collected.Error());
        }
    }

    captured_ = true;
    return false;
}

bool TerrainMountainShowcase::IsLookingThrough(usize view,
                                               const CameraView& camera) const noexcept {
    const mountain::MountainView& shot = shots_.views[view];
    const Vec3d offset = camera.location - MountainToWorld(shot.eye, mountain_.grid);
    const Quatd wanted = Rotator<double>(shot.pitch, shot.yaw, 0.0).ToQuaternion();
    const Quatd actual = camera.rotation.ToQuaternion();
    return Dot(offset, offset) <= MountainCameraDistance * MountainCameraDistance &&
           Dot(wanted.GetAxisX(), actual.GetAxisX()) >= MountainCameraAlignment &&
           Dot(wanted.GetAxisZ(), actual.GetAxisZ()) >= MountainCameraAlignment &&
           math::Abs(static_cast<double>(camera.fov) - shot.fieldOfView) <=
               MountainCameraFieldOfView;
}

Result<void> TerrainMountainShowcase::CollectSamples(const SourceShowcaseFrame& frame,
                                                     MountainViewSamples& samples) noexcept {
    const auto width = static_cast<int32>(frame.screen.Width());
    const auto height = static_cast<int32>(frame.screen.Height());
    samples.columns = width / MountainViewSamples::CellPixels;
    samples.rows = height / MountainViewSamples::CellPixels;
    if (samples.columns == 0 || samples.rows == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto sized = samples.cells.TryResize(static_cast<usize>(samples.columns) *
                                             static_cast<usize>(samples.rows));
        !sized) {
        return sized;
    }

    const CameraView& camera = frame.screen.SceneCamera();
    const Quatd rotation = camera.rotation.ToQuaternion();
    const Vec3d forward = rotation.GetAxisX();
    const Vec3d right = rotation.GetAxisY();
    const Vec3d up = rotation.GetAxisZ();
    const double halfWidth = math::Tan(math::DegreesToRadians(camera.fov) * 0.5);
    const QueryFilter filter = QueryFilter::ByChannel(CollisionChannel::Visibility);
    const double quad = static_cast<double>(mountain_.grid.cell) * CentimetersPerMeter;
    const double half = (mountain_.grid.size - 1) * 0.5;
    for (int32 row = 0; row < samples.rows; ++row) {
        for (int32 column = 0; column < samples.columns; ++column) {
            // 화면의 가로 절반이 1인 자리다. 세로도 같은 자로 잰다.
            const double pixelX = (column + 0.5) * MountainViewSamples::CellPixels;
            const double pixelY = (row + 0.5) * MountainViewSamples::CellPixels;
            const double screenX = (pixelX * 2.0 - width) / width;
            const double screenY = (height - pixelY * 2.0) / width;
            const Vec3d ray = forward + right * (screenX * halfWidth) + up * (screenY * halfWidth);
            const Vec3d end =
                camera.location + ray * (MountainTraceLength / math::Sqrt(Dot(ray, ray)));
            MountainSample& sample =
                samples.cells[static_cast<usize>(row) * static_cast<usize>(samples.columns) +
                              static_cast<usize>(column)];
            sample = MountainSample{};
            HitResult hit;
            if (!LineTraceFirst(frame.world, camera.location, end, filter, {}, hit) ||
                hit.actor != terrain_) {
                continue;
            }

            sample.ground = true;
            for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                sample.weights[layer] =
                    static_cast<uint8>(merged_.SampleWeight(layer, hit.location.x / quad + half,
                                                            hit.location.y / quad + half) +
                                       0.5);
            }
        }
    }

    return Result<void>::Success();
}

bool TerrainMountainShowcase::WritePicture(StringView viewName, StringView suffix,
                                           Span<const uint8> pixels, int32 width,
                                           int32 height) noexcept {
    constexpr StringView Extension = ".png";
    StringView base(capturePath_);
    if (base.EndsWith(Extension, StringComparison::IgnoreAsciiCase)) {
        base = base.SliceBytes(0, base.ByteCount() - Extension.ByteCount());
    }

    String path(allocator_);
    if (!path.TryAppend(base) || !path.TryAppend("_") || !path.TryAppend(viewName) ||
        !path.TryAppend(suffix) || !path.TryAppend(Extension)) {
        Log::Error(LogTerrainMountain, "Out of memory while naming the {View} picture", viewName);
        return false;
    }

    if (!WritePngFile(allocator_, path.CStr(), pixels, static_cast<uint32>(width),
                      static_cast<uint32>(height))) {
        return false;
    }

    Log::Info(LogTerrainMountain, "Picture written: {Path}", path.View());
    return true;
}

bool TerrainMountainShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    if (capturePath_ == nullptr || failed_) {
        return !failed_;
    }

    if (shot_ != MountainShotCount) {
        const ShowcaseSupplyCounts& counts = supply_.Counts();
        Log::Error(LogTerrainMountain,
                   "The run ended before shot {Shot} of {Count} ({Compiling} material(s) "
                   "compiling, {Loading} loading)",
                   shot_ + 1, MountainShotCount, counts.compiling, counts.loading);
        return false;
    }

    mountain::MountainViewReport reports[MountainViewCount];
    bool written = true;
    for (usize view = 0; view < MountainViewCount; ++view) {
        const auto kind = static_cast<MountainViewKind>(view);
        const StringView name = mountain::NameOf(kind);
        const ShowcasePicture picture = ShowcasePicture::Of(renderer, static_cast<uint32>(view));
        const ShowcasePicture shell =
            ShowcasePicture::Of(renderer, static_cast<uint32>(view + MountainViewCount));
        const MountainViewSamples& samples = samples_[view];
        if (!picture.IsComplete() || !shell.IsComplete() || shell.width != picture.width ||
            shell.height != picture.height ||
            samples.columns != picture.width / MountainViewSamples::CellPixels ||
            samples.rows != picture.height / MountainViewSamples::CellPixels) {
            Log::Error(LogTerrainMountain,
                       "The {View} screen capture is missing (window resized or read failed)",
                       name);
            return false;
        }

        reports[view] = mountain::MountainJudge::Measure(picture, samples);
        mountain::MountainJudge::MeasureGaps(shell, samples, reports[view]);
        written &= WritePicture(name, "Gaps", shell.pixels, shell.width, shell.height);

        // 전경의 화면은 호스트가 쓴다.
        if (kind != MountainViewKind::Overview) {
            written &=
                WritePicture(name, StringView(), picture.pixels, picture.width, picture.height);
        }

        Array<uint8> weights(allocator_);
        if (!mountain::MountainJudge::PaintWeights(samples, picture.width, picture.height,
                                                   weights)) {
            Log::Error(LogTerrainMountain, "Out of memory while painting the {View} weights", name);
            return false;
        }

        written &= WritePicture(name, "Layers", weights.View(), picture.width, picture.height);
    }

    return mountain::MountainJudge::Accept(reports) && written;
}

} // namespace sandbox
