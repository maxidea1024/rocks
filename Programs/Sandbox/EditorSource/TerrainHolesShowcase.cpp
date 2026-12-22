#include "TerrainHolesShowcase.h"

#include "SandboxSpawn.h"
#include "SandboxTestAssets.h"
#include "ScreenHost.h"
#include "ScreenTerrainShadowDraws.h"

#include <AssetRuntime/DerivedAsset.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Text/NamePool.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateParams.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <World/Actor.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogTerrainHoles{"Sandbox.TerrainHoles"};

// 지형은 component 3×2, component 한 변 15 quad다. scale 기본값이라 quad 한 칸은 100 cm다.
constexpr int32 HolesComponentQuads = 15;
constexpr int32 HolesComponentCountX = 3;
constexpr int32 HolesComponentCountY = 2;
constexpr int32 HolesQuadCountX = HolesComponentQuads * HolesComponentCountX;
constexpr int32 HolesQuadCountY = HolesComponentQuads * HolesComponentCountY;
constexpr double HolesQuadSize = TerrainCreateParams::DefaultScale;

// 구멍 원의 반지름(quad)이다. 지형 가운데에 두어 네 정점이 모두 구멍인 칸이 component 여섯에 모두
// 있다.
constexpr double HolesRadius = 11.5;

// 바닥은 지형 아래 50 cm다. 화면 끝 칸에서도 구멍으로 보이는 바닥이 그 칸 바로 아래에 남는다.
constexpr double HolesFloorHeight = -50.0;
constexpr double HolesFloorScale = 80.0;

// 카메라 높이(cm)다. 가로 시야 90°에서 지형의 가로가 화면을 거의 채운다. 똑바로 아래를 보면 yaw가
// 정해지지 않으므로 Pawn의 pitch 한계만큼만 숙인다.
constexpr double HolesCameraHeight = 2400.0;
constexpr double HolesCameraPitch = -89.9;

// 지형의 긴 변(X)을 화면의 가로에 맞춘다. 똑바로 아래를 볼 때 yaw 0이면 화면의 가로가 Y다.
constexpr double HolesCameraYaw = 90.0;

// 해가 똑바로 아래를 비춘다.
constexpr double HolesSunPitch = -90.0;

// 고정 노출(EV100)이다. 기본 해 10 lux가 비추는 중간 밝기 면이 화면의 중간쯤에 온다.
constexpr float HolesExposureEv100 = 4.0f;

// 셰이더 공급이 가라앉은 뒤 화면을 남길 때까지 더 그리는 프레임 수다. 시간 누적 AA가 앞 단계의
// 그림을 잊기에 넉넉하다.
constexpr uint64 HolesSettleFrames = 64;

// 단계 사이에 capture를 받는 자리다(판정에 쓰지 않는다).
constexpr uint32 HolesScratchSlot = 3;

// 광선을 칸 가운데 너머로 더 늘이는 배율이다.
constexpr double HolesTraceReach = 1.5;

// 구멍으로 보이는 바닥 자리의 둘레까지 해가 비쳐야 그 칸을 본다(그림자 경계의 번짐을 피한다).
constexpr double HolesLitMargin = 15.0;
constexpr double HolesSunTraceLength = 200.0;

// 칸마다 가운데 둘레의 픽셀을 평균한다(반지름 픽셀).
constexpr int32 HolesPatchRadius = 3;
constexpr usize HolesPixelBytes = 4;
constexpr usize HolesColorChannels = 3;

// 같은 화면으로 보는 채널 평균 차이의 상한과, 지형과 바닥이 갈린다고 보는 하한이다(0–255).
constexpr double HolesSameLimit = 8.0;
constexpr double HolesDifferentLimit = 24.0;

// 본 칸이 이보다 적으면 장면이 잘못된 것이다.
constexpr uint32 HolesMinimumHoleProbes = 100;
constexpr uint32 HolesMinimumGroundProbes = 600;

// Error로 자세히 남기는 어긋난 칸 수의 상한이다.
constexpr uint32 HolesMaxReported = 8;

// 구멍 layer만 칠하는 지형의 섞기 값 소스다. 다른 layer를 물으면 NotFound다.
class HolesPaintLayers final : public TerrainPaintLayerSource {
public:
    explicit HolesPaintLayers(Name holeName) noexcept : holeName_(holeName) {
    }

    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        if (layerInfo != EngineTerrainHoleLayerId) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        out.layerInfo = layerInfo;
        out.layerName = holeName_;
        out.hole = true;
        return Result<void>::Success();
    }

private:
    Name holeName_;
};

// 구멍 layer와 기본 물리 재질만 쓰는 지형의 충돌 값 소스다. 구멍 layer는 묻지 않는다.
class HolesCollisionAssets final : public TerrainCollisionSource {
public:
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override {
        (void)layerInfo;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override {
        (void)physicalMaterial;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

// 정점이 구멍 원 안인지다.
bool HolesVertexInside(int32 x, int32 y) noexcept {
    const double dx = x - HolesQuadCountX * 0.5;
    const double dy = y - HolesQuadCountY * 0.5;
    return dx * dx + dy * dy <= HolesRadius * HolesRadius;
}

// 칸의 네 정점 가운데 구멍 원 안에 든 수다.
int32 HolesInsideCorners(IntVec2 quad) noexcept {
    int32 inside = 0;
    for (int32 y = quad.y; y <= quad.y + 1; ++y) {
        for (int32 x = quad.x; x <= quad.x + 1; ++x) {
            inside += HolesVertexInside(x, y) ? 1 : 0;
        }
    }

    return inside;
}

constexpr int32 HolesQuadCorners = 4;

Result<void> SpawnHolesSun(World& world) noexcept {
    auto sun = world.SpawnActorDeferred<DirectionalLight>(SpawnParams::At(Transform::Identity()));
    if (!sun) {
        return Result<void>::Failure(sun.Error());
    }

    auto root =
        world.With<Actor>(sun.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto set = world.With<DirectionalLightComponent>(
        root.Value(), [](DirectionalLightComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            return value.SetRelativeRotation(
                Rotator<double>(HolesSunPitch, 0.0, 0.0).ToQuaternion());
        });
    if (!set) {
        return set;
    }

    return world.FinishSpawning(sun.Value());
}

// 범위 없는 후처리 볼륨으로 노출을 고정한다. 세 화면을 같은 노출로 찍어야 픽셀을 견줄 수 있다.
Result<void> SpawnHolesExposure(World& world) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto volume = world.AddComponent<PostProcessComponent>(actor.Value());
    if (!volume) {
        return Result<void>::Failure(volume.Error());
    }

    PostProcessSettings settings;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = HolesExposureEv100;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = HolesExposureEv100;
    return world.With<PostProcessComponent>(volume.Value(),
                                            [&settings](PostProcessComponent& value) noexcept {
                                                value.SetUnbound(true);
                                                return value.SetSettings(settings);
                                            });
}

// 화면 하나와 그 크기다. 픽셀은 행 우선 RGBA8이다.
struct HolesPicture {
    Span<const uint8> pixels;
    int32 width = 0;
    int32 height = 0;
};

// 칸 가운데 둘레의 채널마다 평균이다. 둘레가 화면을 벗어나면 거짓이다.
bool HolesPatchMean(const HolesPicture& picture, const TerrainHolesProbe& probe,
                    double (&mean)[HolesColorChannels]) noexcept {
    const double half = picture.width * 0.5;
    const auto centerX = static_cast<int32>(half + probe.screenX * half);
    const auto centerY = static_cast<int32>(picture.height * 0.5 - probe.screenY * half);
    if (centerX < HolesPatchRadius || centerY < HolesPatchRadius ||
        centerX + HolesPatchRadius >= picture.width ||
        centerY + HolesPatchRadius >= picture.height) {
        return false;
    }

    double sums[HolesColorChannels] = {};
    uint32 count = 0;
    for (int32 y = centerY - HolesPatchRadius; y <= centerY + HolesPatchRadius; ++y) {
        for (int32 x = centerX - HolesPatchRadius; x <= centerX + HolesPatchRadius; ++x) {
            const usize pixel = (static_cast<usize>(y) * static_cast<usize>(picture.width) +
                                 static_cast<usize>(x)) *
                                HolesPixelBytes;
            for (usize channel = 0; channel < HolesColorChannels; ++channel) {
                sums[channel] += picture.pixels[pixel + channel];
            }

            ++count;
        }
    }

    for (usize channel = 0; channel < HolesColorChannels; ++channel) {
        mean[channel] = sums[channel] / count;
    }

    return true;
}

// 두 색에서 가장 크게 벌어진 채널의 차이다.
double HolesDifference(const double (&a)[HolesColorChannels],
                       const double (&b)[HolesColorChannels]) noexcept {
    double largest = 0.0;
    for (usize channel = 0; channel < HolesColorChannels; ++channel) {
        largest = math::Max(largest, math::Abs(a[channel] - b[channel]));
    }

    return largest;
}

// component가 그리는 조합 머티리얼을 out에 더한다.
Result<void> AddHolesCombinations(World& world, ObjectHandle component, Allocator& allocator,
                                  Array<AssetId>& out) noexcept {
    TerrainCombinations combinations(allocator);
    auto built = world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            return world.With<TerrainProxy>(
                value.GetOwner(), [&](TerrainProxy& proxy) noexcept -> Result<void> {
                    return combinations.Build(TerrainCombinationSource::Of(value, proxy),
                                              value.subsectionSizeQuads, *world.Objects().Names());
                });
        });
    if (!built) {
        return built;
    }

    for (usize index = 0; index < combinations.Count(); ++index) {
        if (!combinations.HasRecipe(index)) {
            continue;
        }

        auto id = DerivedAssetId(combinations.Recipe(index));
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto pushed = out.TryPushBack(id.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

TerrainHolesShowcase::TerrainHolesShowcase(Allocator& allocator, bool judge) noexcept
    : allocator_(allocator), supply_(allocator), probes_(allocator), judge_(judge) {
}

uint32 TerrainHolesShowcase::CaptureSlotOf(Stage stage) noexcept {
    switch (stage) {
    case Stage::Holes:
        return 0;
    case Stage::Covered:
        return 1;
    case Stage::Floor:
        return 2;
    case Stage::Done:
    case Stage::Failed:
        break;
    }

    return HolesScratchSlot;
}

Result<void> TerrainHolesShowcase::Populate(World& world) noexcept {
    Transform eye = Transform::Identity();
    eye.translation = Vec3d(0.0, 0.0, HolesCameraHeight);
    eye.rotation = Rotator<double>(HolesCameraPitch, HolesCameraYaw, 0.0).ToQuaternion();
    if (auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(eye)); !start) {
        return Result<void>::Failure(start.Error());
    }

    if (auto sun = SpawnHolesSun(world); !sun) {
        return sun;
    }

    if (auto exposure = SpawnHolesExposure(world); !exposure) {
        return exposure;
    }

    Transform floor = Transform::Identity();
    floor.translation = Vec3d(0.0, 0.0, HolesFloorHeight);
    floor.scale = Vec3d(HolesFloorScale, HolesFloorScale, 1.0);
    if (auto spawned = SpawnMesh(world, SandboxPlaneMesh, floor, SandboxLitMaterial); !spawned) {
        return spawned;
    }

    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = HolesComponentQuads;
    params.sizing.numSubsections = 1;
    params.sizing.componentCountX = HolesComponentCountX;
    params.sizing.componentCountY = HolesComponentCountY;
    params.material = SandboxTerrainHolesMaterial;
    TerrainDiscardChangeSink sink;
    auto terrain = CreateTerrain(world, params, Span<const uint16>(), sink);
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
    if (auto processed = ProcessTerrain(world); !processed) {
        return processed;
    }

    Log::Info(LogTerrainHoles, "Terrain holes showcase: {X}x{Y} quads over a floor",
              HolesQuadCountX, HolesQuadCountY);
    return WatchMaterials(world);
}

bool TerrainHolesShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    if (stage_ == Stage::Done || stage_ == Stage::Failed) {
        return judge_ || stage_ == Stage::Failed;
    }

    const auto fail = [this](const char* what, ErrorCode error) noexcept {
        Log::Error(LogTerrainHoles, "The terrain holes showcase could not {What}: {Error}",
                   StringView(what), ErrorCodeName(error));
        stage_ = Stage::Failed;
        return true;
    };

    if (judge_ && !captureRequested_) {
        if (auto requested = frame.screen.RequestCapture(); !requested) {
            return fail("request screen captures", requested.Error());
        }

        captureRequested_ = true;
    }

    frame.screen.SetCaptureSlot(HolesScratchSlot);
    (void)supply_.Update(frame.connection, frame.shaders, frame.sourceBusy, frame.number);
    if (!supply_.IsSettled() || frame.number < supply_.SettledFrame() + HolesSettleFrames) {
        return false;
    }

    if (supply_.Counts().failed != 0) {
        return fail("draw its materials", ErrorCode::NotFound);
    }

    if (frame.number == supply_.SettledFrame() + HolesSettleFrames) {
        // 이 프레임을 남긴다. 다음 프레임에 다음 단계로 간다.
        frame.screen.SetCaptureSlot(CaptureSlotOf(stage_));
        if (judge_ && stage_ == Stage::Holes) {
            if (auto collected = CollectProbes(frame); !collected) {
                return fail("collect the quads to compare", collected.Error());
            }
        }

        return false;
    }

    const auto next = static_cast<Stage>(static_cast<uint8>(stage_) + 1);
    if (next == Stage::Done || (!judge_ && next == Stage::Floor)) {
        stage_ = Stage::Done;
        return judge_;
    }

    if (auto entered = Enter(frame.world, next); !entered) {
        return fail(next == Stage::Holes ? "paint its holes" : "hide its terrain", entered.Error());
    }

    return false;
}

Result<void> TerrainHolesShowcase::Enter(World& world, Stage stage) noexcept {
    stage_ = stage;
    if (stage == Stage::Holes) {
        if (auto painted = PaintHoles(world); !painted) {
            return painted;
        }
    } else if (stage == Stage::Floor) {
        auto hidden = world.With<Actor>(
            terrain_, [](Actor& value) noexcept { return value.SetActorHiddenInGame(true); });
        if (!hidden) {
            return hidden;
        }
    }

    return WatchMaterials(world);
}

Result<void> TerrainHolesShowcase::WatchMaterials(World& world) noexcept {
    Array<AssetId> materials(allocator_);
    if (auto pushed = materials.TryPushBack(SandboxLitMaterial); !pushed) {
        return pushed;
    }

    if (stage_ != Stage::Floor) {
        const auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
        const TerrainInfo* info = terrains != nullptr ? terrains->FindInfo(terrainGuid_) : nullptr;
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        Array<ObjectHandle> components(allocator_);
        if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
            return listed;
        }

        for (const ObjectHandle component : components) {
            if (auto added = AddHolesCombinations(world, component, allocator_, materials);
                !added) {
                return added;
            }
        }
    }

    return supply_.SetMaterials(materials.View());
}

Result<void> TerrainHolesShowcase::PaintHoles(World& world) noexcept {
    const int32 columns = HolesQuadCountX + 1;
    const int32 rows = HolesQuadCountY + 1;
    Array<uint8> weights(allocator_);
    if (auto sized = weights.TryResize(static_cast<usize>(columns) * static_cast<usize>(rows));
        !sized) {
        return sized;
    }

    for (int32 y = 0; y < rows; ++y) {
        for (int32 x = 0; x < columns; ++x) {
            weights[static_cast<usize>(y) * static_cast<usize>(columns) + static_cast<usize>(x)] =
                HolesVertexInside(x, y) ? uint8{255} : uint8{0};
        }
    }

    {
        // 편집 묶음은 component를 빌리므로 병합 전에 놓는다.
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, terrainGuid_, sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        const TerrainVertexRect rect{IntVec2(0, 0), IntVec2(HolesQuadCountX, HolesQuadCountY)};
        auto written =
            edit.Value().Data().WriteWeights(edit.Value().LayerAt(0).state.layerGuid,
                                             EngineTerrainHoleLayerId, rect, weights.View());
        if (!written) {
            return Result<void>::Failure(written.Error());
        }
    }

    if (auto requested = world.GetSubsystem<TerrainWorldSubsystem>()->RequestFullMerge(
            terrainGuid_, TerrainMergeKind::Weightmap);
        !requested) {
        return requested;
    }

    return ProcessTerrain(world);
}

Result<void> TerrainHolesShowcase::ProcessTerrain(World& world) noexcept {
    auto holeName = world.Objects().Names()->TryIntern(EngineTerrainHoleLayerName);
    if (!holeName) {
        return Result<void>::Failure(holeName.Error());
    }

    HolesPaintLayers paintLayers(holeName.Value());
    HolesCollisionAssets collision;
    auto merged =
        TerrainWorldMerge::Process(world, terrainGuid_, paintLayers, collision, world.Access());
    if (!merged) {
        return Result<void>::Failure(merged.Error());
    }

    auto built = TerrainWorldRenderData::Process(world, terrainGuid_);
    return built ? Result<void>::Success() : Result<void>::Failure(built.Error());
}

Result<void> TerrainHolesShowcase::CollectProbes(const SourceShowcaseFrame& frame) noexcept {
    const World& world = frame.world;
    const CameraView& camera = frame.screen.SceneCamera();
    const Quatd rotation = camera.rotation.ToQuaternion();
    const Vec3d forward = rotation.GetAxisX();
    const Vec3d right = rotation.GetAxisY();
    const Vec3d up = rotation.GetAxisZ();
    const double halfWidth = math::Tan(math::DegreesToRadians(camera.fov) * 0.5);
    const QueryFilter filter = QueryFilter::ByChannel(CollisionChannel::Visibility);
    const auto hitsTerrain = [&](const Vec3d& start, const Vec3d& end) noexcept {
        HitResult hit;
        return LineTraceFirst(world, start, end, filter, {}, hit) && hit.actor == terrain_;
    };

    probes_.Clear();
    collisionMismatches_ = 0;
    for (int32 y = 0; y < HolesQuadCountY; ++y) {
        for (int32 x = 0; x < HolesQuadCountX; ++x) {
            const IntVec2 quad(x, y);
            const int32 inside = HolesInsideCorners(quad);
            if (inside != 0 && inside != HolesQuadCorners) {
                continue;
            }

            const Vec3d center((x + 0.5 - HolesQuadCountX * 0.5) * HolesQuadSize,
                               (y + 0.5 - HolesQuadCountY * 0.5) * HolesQuadSize, 0.0);
            const Vec3d ray = center - camera.location;
            const double depth = Dot(ray, forward);
            TerrainHolesProbe probe;
            probe.quad = quad;
            probe.screenX = Dot(ray, right) / (depth * halfWidth);
            probe.screenY = Dot(ray, up) / (depth * halfWidth);
            probe.hole = !hitsTerrain(camera.location, camera.location + ray * HolesTraceReach);
            if (probe.hole != (inside == HolesQuadCorners)) {
                ++collisionMismatches_;
                if (collisionMismatches_ <= HolesMaxReported) {
                    Log::Error(
                        LogTerrainHoles,
                        "Quad ({X}, {Y}) is {Painted} but the collision ray {Traced}", x, y,
                        StringView(inside == 0 ? "not painted as a hole" : "painted as a hole"),
                        StringView(probe.hole ? "passed through" : "hit the terrain"));
                }

                continue;
            }

            if (probe.hole) {
                // 구멍으로 보이는 바닥 자리와 그 둘레에 해가 비쳐야 한다.
                const Vec3d seen = camera.location + ray * ((HolesFloorHeight - camera.location.z) /
                                                            (center.z - camera.location.z));
                bool lit = true;
                for (int32 corner = 0; corner < HolesQuadCorners; ++corner) {
                    const Vec3d at =
                        seen + Vec3d((corner & 1) != 0 ? HolesLitMargin : -HolesLitMargin,
                                     (corner & 2) != 0 ? HolesLitMargin : -HolesLitMargin, 1.0);
                    lit &= !hitsTerrain(at, at + Vec3d(0.0, 0.0, HolesSunTraceLength));
                }

                if (!lit) {
                    continue;
                }
            }

            if (auto pushed = probes_.TryPushBack(probe); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

bool TerrainHolesShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    if (!judge_) {
        return stage_ != Stage::Failed;
    }

    if (stage_ != Stage::Done) {
        if (stage_ != Stage::Failed) {
            const ShowcaseSupplyCounts& counts = supply_.Counts();
            Log::Error(LogTerrainHoles,
                       "The run ended at step {Step} of 3 before the comparison ({Compiling} "
                       "material(s) compiling, {Loading} loading)",
                       static_cast<uint32>(stage_) + 1, counts.compiling, counts.loading);
        }

        return false;
    }

    const auto pictureOf = [&renderer](Stage stage) noexcept {
        HolesPicture picture;
        picture.pixels = renderer.CapturedPixels(CaptureSlotOf(stage)).View();
        picture.width = static_cast<int32>(renderer.CaptureWidth());
        picture.height = static_cast<int32>(renderer.CaptureHeight());
        return picture;
    };
    const HolesPicture covered = pictureOf(Stage::Covered);
    const HolesPicture holes = pictureOf(Stage::Holes);
    const HolesPicture floor = pictureOf(Stage::Floor);
    const usize bytes =
        static_cast<usize>(covered.width) * static_cast<usize>(covered.height) * HolesPixelBytes;
    if (bytes == 0 || covered.pixels.Size() != bytes || holes.pixels.Size() != bytes ||
        floor.pixels.Size() != bytes) {
        Log::Error(LogTerrainHoles, "A screen capture is missing (window resized or read failed)");
        return false;
    }

    uint32 holeCount = 0;
    uint32 groundCount = 0;
    uint32 mismatches = 0;
    for (const TerrainHolesProbe& probe : probes_) {
        double before[HolesColorChannels];
        double after[HolesColorChannels];
        double bare[HolesColorChannels];
        if (!HolesPatchMean(covered, probe, before) || !HolesPatchMean(holes, probe, after) ||
            !HolesPatchMean(floor, probe, bare)) {
            continue;
        }

        (probe.hole ? holeCount : groundCount) += 1;
        const double toTerrain = HolesDifference(after, before);
        const double toFloor = HolesDifference(after, bare);
        const bool matched = probe.hole
                                 ? toFloor <= HolesSameLimit && toTerrain >= HolesDifferentLimit
                                 : toTerrain <= HolesSameLimit && toFloor >= HolesDifferentLimit;
        if (matched) {
            continue;
        }

        ++mismatches;
        if (mismatches <= HolesMaxReported) {
            Log::Error(LogTerrainHoles,
                       "Quad ({X}, {Y}) should show the {Wanted}: it differs by {ToTerrain} from "
                       "the unpainted terrain and by {ToFloor} from the bare floor",
                       probe.quad.x, probe.quad.y, StringView(probe.hole ? "floor" : "terrain"),
                       toTerrain, toFloor);
        }
    }

    bool passed = mismatches == 0 && collisionMismatches_ == 0;
    if (holeCount < HolesMinimumHoleProbes || groundCount < HolesMinimumGroundProbes) {
        Log::Error(LogTerrainHoles,
                   "Too few quads were compared: {Holes} hole (at least {MinHoles}), {Ground} "
                   "ground (at least {MinGround})",
                   holeCount, HolesMinimumHoleProbes, groundCount, HolesMinimumGroundProbes);
        passed = false;
    }

    // 구멍을 칠하기 앞의 프레임은 캐시한 그림자를 복사했고, 칠한 뒤 캐시를 다시 그렸다.
    const screen::ScreenTerrainShadowDraws before =
        renderer.CapturedTerrainShadowDraws(CaptureSlotOf(Stage::Covered));
    const screen::ScreenTerrainShadowDraws after =
        renderer.CapturedTerrainShadowDraws(CaptureSlotOf(Stage::Holes));
    const bool cached = before.cache == 0 && before.atlas == 0 && before.cacheTotal != 0;
    const bool refreshed = after.cacheTotal > before.cacheTotal;
    if (!cached || !refreshed) {
        Log::Error(LogTerrainHoles,
                   "The terrain shadow was {Cached} before painting ({Cache} cache and {Atlas} "
                   "atlas draws in that frame) and {Refreshed} after it",
                   StringView(cached ? "cached" : "not cached"), before.cache, before.atlas,
                   StringView(refreshed ? "was drawn again" : "was not drawn again"));
        passed = false;
    }

    if (passed) {
        Log::Info(LogTerrainHoles,
                  "Terrain holes match the collision: {Holes} hole and {Ground} ground quads, "
                  "the cached shadow opened",
                  holeCount, groundCount);
    } else {
        Log::Error(LogTerrainHoles,
                   "Terrain holes do not match: {Pixels} of {Total} quads on screen, {Collision} "
                   "in collision",
                   mismatches, holeCount + groundCount, collisionMismatches_);
    }

    return passed;
}

} // namespace sandbox
