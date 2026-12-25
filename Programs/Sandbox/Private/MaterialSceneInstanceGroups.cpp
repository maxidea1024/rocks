#include "MaterialSceneInstanceGroups.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <Renderer/InstanceChunk.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>
#include <string.h>

// 장면 IG(인스턴스 묶음 — Docs/Design/Renderer 55.8절 RSI2c)다.
namespace sandbox {

namespace {

using namespace rocks;

// cube 격자다. 카메라 앞에 놓이고 정점 변위를 더해도 화면 안이다(화면 가장자리에서 판정이 갈리지
// 않는다).
constexpr uint32 GridColumns = 18;
constexpr uint32 GridRows = 12;
constexpr uint32 InstanceCount = GridColumns * GridRows;
constexpr double GridSpacing = 45.0;
constexpr double GridDistance = 600.0;
constexpr double GridDepthStep = 30.0;
// 이 수마다 한 자리를 비워 둔다. 묶음 하나의 자리가 chunk 하나를 넘는다.
constexpr uint32 SlotsBetweenGaps = 7;
constexpr uint32 PerGroup = InstanceCount / InstanceGroupSceneGroups;
constexpr uint32 GroupSlots = PerGroup + PerGroup / SlotsBetweenGaps;

constexpr uint32 MovePeriod = 11;
constexpr uint32 RemovePeriod = 13;
constexpr uint32 RemoveOffset = 5;
constexpr uint32 MirrorPeriod = 5;
constexpr uint32 MoveStepIndex = 2;
constexpr uint32 RemoveStepIndex = 3;
constexpr uint32 AddBackStepIndex = 4;
constexpr uint32 GrowStepIndex = 1;
constexpr uint32 MovingGroup = 1;
const Vec3d InstanceMove(0.0, 3.0, 0.0);
const Vec3d GroupMove(0.0, 0.0, 4.0);

// 묶음 컴포넌트의 변환이다. 배율이 균일해서 회전한 자식에 shear가 없다.
constexpr double ComponentScale = 2.0;
const Vec3d ComponentOrigin(640.0, 10.0, -5.0);
const Rotator<double> ComponentRotation(0.0, 20.0, 0.0);

// 그리기 거리(cm)다. 어느 프레임에서도 인스턴스 중심이 이 거리에서 LimitMargin보다 멀다.
constexpr float LimitMinimum = 520.0f;
constexpr float LimitFadeStart = 600.0f;
constexpr float LimitEnd = 640.0f;
constexpr double LimitMargin = 0.01;

// 벽과 묶음의 id다. 낱개 cube는 0부터 InstanceCount까지다.
constexpr uint32 WallIndex = InstanceCount;
constexpr uint32 FillerGroup = InstanceGroupSceneGroups;
constexpr double WallDistance = 900.0;
constexpr double WallScale = 24.0;

// 버퍼를 늘리는 run의 처음 행 수와, 그 버퍼에 들어가지 않는 묶음의 자리 수다. GPU Scene은 묶음의
// 행을 chunk로 올려 잡는다.
constexpr uint32 SceneCapacity = 4096;
constexpr uint32 SmallGrowthRows = 512;
constexpr uint32 FillerSlots = 400;
const Vec3d FillerOrigin(-5000.0, 0.0, 0.0);
constexpr uint32 RowsOfSlots(uint32 slots) noexcept {
    return (slots + render::InstanceChunkSlots - 1) / render::InstanceChunkSlots *
           render::InstanceChunkSlots;
}

constexpr uint32 FirstRows = RowsOfSlots(GroupSlots) * InstanceGroupSceneGroups + 1;
static_assert(FirstRows <= SmallGrowthRows &&
                  FirstRows + RowsOfSlots(FillerSlots) > SmallGrowthRows,
              "The groups fit in the first buffer and the filler group does not");

// 값 run이다. 자리 0–2와 5–7에 cube가 있고, 낱개 메시가 그 오른쪽에 있다.
constexpr uint32 ValueCustomCount = 3;
constexpr uint32 ValueSlots = 8;
constexpr uint32 ValueSlotList[] = {0, 1, 2, 5, 6, 7};
constexpr uint32 ValueInstanceCount = sizeof(ValueSlotList) / sizeof(ValueSlotList[0]);
constexpr double ValueCubeHalf = 50.0;
constexpr double ValueCubeScale = 0.8;
constexpr double ValueSpacing = 110.0;
constexpr double ValueDistance = 480.0;
constexpr float ValueFadeStart = 400.0f;
constexpr float ValueFadeEnd = 800.0f;
constexpr double ValueTolerance = 2.0e-3;
// M_InstanceValues의 기본값이다.
constexpr double ValueDefault = 0.9;
constexpr double ValueDefault3[3] = {0.1, 0.2, 0.3};

const Vec3d CameraLocation(100.0, 0.0, 0.0);
const Vec3d CameraMoved(130.0, 10.0, 0.0);
const Vec3d SideCameraLocation(200.0, -600.0, 0.0);
const Rotator<double> SideCameraRotation(0.0, 50.0, 0.0);
constexpr double SideCameraWidth = 850.0;

const Vec3d SpotLocation(150.0, 250.0, 200.0);
const Vec3d SpotTarget(650.0, 0.0, 0.0);
constexpr double SpotLevel = 40.0;
constexpr double SpotRadius = 1600.0;
constexpr float SpotCosOuter = 0.7f;
constexpr float SpotInvConeDifference = 10.0f;

// 변환을 float로 다시 곱한 두 그림의 허용 차이다: 값의 차이와, 그보다 크게 다른 화소의 비율(물체
// 경계의 화소)이다.
constexpr uint32 DisplayTolerance = 3;
constexpr double DepthTolerance = 2.0e-6;
constexpr double VelocityTolerance = 1.0e-4;
constexpr uint32 AtlasTolerance = 2;
// 캐시에 그려 옮긴 그림자 깊이와 atlas에 바로 그린 깊이의 차이(D16 단계)다.
constexpr double AtlasCopyTolerance = 1.0;
constexpr double EdgeFraction = 0.004;

// voxel run이다. 페이지 한 변은 640 cm와 1280 cm다. 2D 텍스처 한도가 4096인 장치도 모든 페이지를 한
// 프레임에 만든다.
constexpr float VoxelRunVoxelSize = 40.0f;
constexpr uint32 VoxelRunLevels = 2;
constexpr uint32 VoxelsPerBrick =
    render::VoxelBrickSize * render::VoxelBrickSize * render::VoxelBrickSize;
constexpr uint32 AlbedoBytes = 4;
constexpr uint32 AlbedoTolerance = 3;
// 벽과 cube가 채우는 voxel의 하한이다.
constexpr usize MinimumSetVoxels = 1000;

Vec3d CameraAt(uint32 step) noexcept {
    return step >= AddBackStepIndex ? CameraMoved : CameraLocation;
}

Vec3d GridPosition(uint32 index) noexcept {
    const uint32 column = index % GridColumns;
    const uint32 row = index / GridColumns;
    return Vec3d(GridDistance + GridDepthStep * ((column * 5 + row * 3) % 4),
                 (column - (GridColumns - 1) / 2.0) * GridSpacing,
                 (row - (GridRows - 1) / 2.0) * GridSpacing);
}

uint32 GroupOf(uint32 index) noexcept {
    return index % InstanceGroupSceneGroups;
}

uint32 SlotOf(uint32 index) noexcept {
    const uint32 order = index / InstanceGroupSceneGroups;
    return order + order / SlotsBetweenGaps;
}

bool Moves(uint32 index) noexcept {
    return index % MovePeriod == 0;
}

bool IsRemoved(uint32 index) noexcept {
    return index % RemovePeriod == RemoveOffset;
}

Mat4d ComponentAt(uint32 group, uint32 step) noexcept {
    const bool isMoved = group == MovingGroup && step >= RemoveStepIndex;
    return Transform(ComponentRotation.ToQuaternion(),
                     isMoved ? ComponentOrigin + GroupMove : ComponentOrigin,
                     Vec3d(ComponentScale, ComponentScale, ComponentScale))
        .ToMatrix();
}

// 묶음 안의 변환이다. 낱개 메시도 이 float 값에 컴포넌트 변환을 곱해 쓴다.
render::RenderInstanceMatrix LocalAt(uint32 index, uint32 step) noexcept {
    const Quatd toWorld = ComponentRotation.ToQuaternion();
    Vec3d position =
        toWorld.UnrotateVector(GridPosition(index) - ComponentOrigin) * (1.0 / ComponentScale);
    if (Moves(index) && step >= MoveStepIndex) {
        position = position + InstanceMove;
    }

    const double size = 0.14 + 0.02 * (index % 3);
    const Vec3d scale(index % MirrorPeriod == 0 ? -size : size, size * 1.3, size * 0.8);
    const Rotator<double> rotation(index * 17.0, index * 31.0, index * 7.0);
    const Mat4d matrix = Transform(rotation.ToQuaternion(), position, scale).ToMatrix();
    render::RenderInstanceMatrix local;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            local.columns[column][row] = static_cast<float>(matrix.At(row, column));
        }
    }

    return local;
}

Mat4d WorldAt(uint32 index, uint32 step) noexcept {
    const render::RenderInstanceMatrix local = LocalAt(index, step);
    Mat4d matrix = Mat4d::Identity();
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            matrix.At(row, column) = static_cast<double>(local.columns[column][row]);
        }
    }

    return matrix * ComponentAt(GroupOf(index), step);
}

render::RenderInstanceId MeshId(uint32 index, uint32 generation) noexcept {
    return render::RenderInstanceId{SlotHandle{index, generation}};
}

render::RenderInstanceId GroupId(uint32 group) noexcept {
    return MeshId(WallIndex + 1 + group, 1);
}

render::RenderInstanceDesc DescOf(render::RenderInstanceKind kind, render::RenderMeshId mesh,
                                  const Mat4d& localToWorld, const Vec3d& actor,
                                  Span<const render::RenderMaterialId> materials) noexcept {
    render::RenderInstanceDesc desc;
    desc.kind = kind;
    desc.mesh = mesh;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = actor;
    desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    desc.sectionMaterials = materials;
    return desc;
}

bool IsLimitedMode(InstanceGroupSceneMode mode) noexcept {
    return mode == InstanceGroupSceneMode::LimitedMeshes ||
           mode == InstanceGroupSceneMode::LimitedGroups;
}

// 컴포넌트가 움직이는 묶음은 voxel run에서 동적 층에 든다.
uint32 LayerFlagOf(InstanceGroupSceneMode mode, uint32 group) noexcept {
    return IsInstanceGroupSceneVoxelMode(mode) && group == MovingGroup
               ? static_cast<uint32>(render::RenderInstanceMovable)
               : 0u;
}

Vec3d ValuePosition(uint32 order) noexcept {
    const double column = order % 3;
    const double row = order / 3;
    return Vec3d(ValueDistance + 20.0 * order, (column - 1.5) * ValueSpacing,
                 (row - 0.5) * ValueSpacing);
}

float ValueCustom(uint32 slot, uint32 index) noexcept {
    return 0.05f + 0.1f * static_cast<float>(slot) + 0.03f * static_cast<float>(index);
}

float ValueRandom(uint32 slot) noexcept {
    return 0.95f - 0.11f * static_cast<float>(slot);
}

} // namespace

InstanceGroupSceneLimits InstanceGroupSceneLimitsOf(InstanceGroupSceneMode mode) noexcept {
    return InstanceGroupSceneLimits{SceneCapacity,
                                    mode == InstanceGroupSceneMode::GrowingGroups ? SmallGrowthRows
                                                                                  : SceneCapacity,
                                    mode != InstanceGroupSceneMode::UncachedGroups};
}

uint32 InstanceGroupSceneFramesOf(InstanceGroupSceneMode mode) noexcept {
    return mode == InstanceGroupSceneMode::Values ? 1 : InstanceGroupSceneFrames;
}

bool IsInstanceGroupSceneVoxelMode(InstanceGroupSceneMode mode) noexcept {
    return mode == InstanceGroupSceneMode::VoxelMeshes ||
           mode == InstanceGroupSceneMode::VoxelGroups;
}

render::VoxelConeTracingSettings InstanceGroupSceneVoxelSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = VoxelRunLevels;
    settings.pagesPerAxis = 8;
    settings.minVoxelSize = VoxelRunVoxelSize;
    settings.brickPoolResolution = 128;
    settings.brickUpdatesPerFrame = 512;
    settings.integrationMode = 1;
    settings.bounces = 1;
    settings.temporalFilter = false;
    settings.translucencyVolume = false;
    settings.relightBudget = 0;
    settings.sunShadowMap = true;
    return settings;
}

void MakeInstanceGroupSceneViews(render::RenderPath path, uint32 step,
                                 render::ViewDesc (&views)[InstanceGroupSceneViewCount]) noexcept {
    for (uint32 index = 0; index < InstanceGroupSceneViewCount; ++index) {
        render::ViewDesc& view = views[index];
        view = render::ViewDesc{};
        view.id = render::ViewId{SlotHandle{index, 1}};
        view.renderSize = InstanceGroupSceneSize;
        view.bufferSize = InstanceGroupSceneSize;
        view.renderPath = path;
        view.realtimeUpdate = true;
        view.motionBlur = false;
        view.post.antiAliasing = render::AntiAliasingMethod::None;
        view.post.ambientOcclusionIntensity = 0.0f;
        view.post.screenSpaceReflectionIntensity = 0.0f;
        view.post.exposureMethod = render::AutoExposureMethod::Manual;
        view.post.applyPhysicalCameraExposure = false;
    }

    views[0].cameraLocation = CameraAt(step);
    views[1].cameraLocation = SideCameraLocation;
    views[1].cameraRotation = SideCameraRotation;
    views[1].projection = render::ViewProjection::Orthographic;
    views[1].orthoWidth = SideCameraWidth;
}

void MakeInstanceGroupSceneLights(
    render::RenderLightAdd (&lights)[InstanceGroupSceneLightCount]) noexcept {
    // direction은 광원 쪽을 가리킨다.
    const auto place = [](render::RenderLightDesc& light, const Vec3d& toward) noexcept {
        const Vec3d up(0.0, 0.0, 1.0);
        light.direction = toward.TryNormalize().Value();
        light.tangent = (up - light.direction * Dot(up, light.direction)).TryNormalize().Value();
        light.castShadows = true;
    };
    lights[0].id = render::RenderLightId{SlotHandle{0, 1}};
    render::RenderLightDesc& sun = lights[0].desc;
    sun.kind = render::RenderLightKind::Directional;
    place(sun, Vec3d(-1.0, 0.3, 0.8));
    sun.color = Vec3d(2.0, 2.0, 2.0);
    sun.dynamicShadowDistance = 1500.0;

    lights[1].id = render::RenderLightId{SlotHandle{1, 1}};
    render::RenderLightDesc& spot = lights[1].desc;
    spot.kind = render::RenderLightKind::Spot;
    spot.position = SpotLocation;
    place(spot, SpotLocation - SpotTarget);
    spot.color = Vec3d(SpotLevel, SpotLevel, SpotLevel);
    spot.attenuationRadius = SpotRadius;
    spot.cosOuterCone = SpotCosOuter;
    spot.invCosConeDifference = SpotInvConeDifference;
}

InstanceGroupSceneChanges::GroupArrays::GroupArrays(Allocator& allocator) noexcept
    : slots(allocator), transforms(allocator), flags(allocator), generations(allocator),
      randomSlots(allocator), randoms(allocator), customSlots(allocator), customData(allocator),
      emptied(allocator) {
}

bool InstanceGroupSceneChanges::GroupArrays::Place(uint32 slot,
                                                   const render::RenderInstanceMatrix& local,
                                                   bool isNew, float random) noexcept {
    const uint8 flag = isNew ? static_cast<uint8>(render::RenderInstanceSlotReset) : uint8{0};
    const bool placed = slots.TryPushBack(slot) && transforms.TryPushBack(local) &&
                        flags.TryPushBack(flag) && generations.TryPushBack(1u);
    return placed && (!isNew || (randomSlots.TryPushBack(slot) && randoms.TryPushBack(random)));
}

void InstanceGroupSceneChanges::GroupArrays::AppendTo(
    render::RenderInstanceGroupUpdate& update) const noexcept {
    update.transformSlots = slots.View();
    update.transforms = transforms.View();
    update.transformFlags = flags.View();
    update.generations = generations.View();
    update.randomSlots = randomSlots.View();
    update.randoms = randoms.View();
    update.customSlots = customSlots.View();
    update.customData = customData.View();
    update.emptied = emptied.View();
}

InstanceGroupSceneChanges::InstanceGroupSceneChanges(Allocator& allocator) noexcept
    : groups_{GroupArrays(allocator), GroupArrays(allocator), GroupArrays(allocator),
              GroupArrays(allocator)},
      removes_(allocator), adds_(allocator), transforms_(allocator), updates_(allocator) {
}

bool InstanceGroupSceneChanges::Build(InstanceGroupSceneMode mode, uint32 step,
                                      const InstanceGroupSceneMaterials& materials,
                                      render::RenderMeshId cube,
                                      render::RenderMeshId plane) noexcept {
    if (mode == InstanceGroupSceneMode::Values) {
        return BuildValues(materials, cube);
    }

    static constexpr render::RenderMaterialId NoMaterial{};
    if (step == 0) {
        // 앞면이 카메라를 보는 벽이다.
        const Vec3d position(WallDistance, 0.0, 0.0);
        const Mat4d transform = Transform(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion(), position,
                                          Vec3d(WallScale, WallScale, WallScale))
                                    .ToMatrix();
        if (!adds_.TryPushBack(render::RenderInstanceAdd{
                MeshId(WallIndex, 1),
                DescOf(render::RenderInstanceKind::StaticMesh, plane, transform, position,
                       Span<const render::RenderMaterialId>(&NoMaterial, 1))})) {
            return false;
        }
    }

    if (mode == InstanceGroupSceneMode::Meshes || mode == InstanceGroupSceneMode::LimitedMeshes ||
        mode == InstanceGroupSceneMode::VoxelMeshes) {
        return BuildMeshes(mode, step, materials, cube);
    }

    return BuildGroups(mode, step, materials, cube) &&
           (mode != InstanceGroupSceneMode::GrowingGroups || step != GrowStepIndex ||
            BuildFiller(cube));
}

bool InstanceGroupSceneChanges::BuildMeshes(InstanceGroupSceneMode mode, uint32 step,
                                            const InstanceGroupSceneMaterials& materials,
                                            render::RenderMeshId cube) noexcept {
    for (uint32 index = 0; index < InstanceCount; ++index) {
        const uint32 group = GroupOf(index);
        const bool isRemoved = IsRemoved(index);
        const bool isAddedBack = isRemoved && step == AddBackStepIndex;
        const render::RenderInstanceId id =
            MeshId(index, step == AddBackStepIndex && isRemoved ? 2 : 1);
        bool ok = true;
        if (step == 0 || isAddedBack) {
            render::RenderInstanceDesc desc =
                DescOf(render::RenderInstanceKind::StaticMesh, cube, WorldAt(index, step),
                       ComponentAt(group, step).GetTranslation(),
                       Span<const render::RenderMaterialId>(&materials.groups[group], 1));
            desc.flags |= LayerFlagOf(mode, group);
            if (IsLimitedMode(mode)) {
                desc.minDrawDistance = static_cast<double>(LimitMinimum);
                desc.maxDrawDistance = static_cast<double>(LimitEnd);
            }

            ok = adds_.TryPushBack(render::RenderInstanceAdd{id, desc}).IsOk();
        } else if (step == RemoveStepIndex && isRemoved) {
            ok = removes_.TryPushBack(id).IsOk();
        } else if ((step == MoveStepIndex && Moves(index)) ||
                   (step == RemoveStepIndex && group == MovingGroup)) {
            ok =
                transforms_
                    .TryPushBack(render::RenderInstanceTransform{
                        id, WorldAt(index, step), ComponentAt(group, step).GetTranslation(), false})
                    .IsOk();
        }

        if (!ok) {
            return false;
        }
    }

    return true;
}

bool InstanceGroupSceneChanges::BuildGroups(InstanceGroupSceneMode mode, uint32 step,
                                            const InstanceGroupSceneMaterials& materials,
                                            render::RenderMeshId cube) noexcept {
    render::RenderInstanceGroupValues values;
    values.slotCount = GroupSlots;
    if (IsLimitedMode(mode)) {
        values.minDrawDistance = LimitMinimum;
        values.fadeStartDistance = LimitFadeStart;
        values.fadeEndDistance = LimitEnd;
    }

    for (uint32 group = 0; group < InstanceGroupSceneGroups; ++group) {
        const Mat4d component = ComponentAt(group, step);
        if (step == 0) {
            render::RenderInstanceDesc desc =
                DescOf(render::RenderInstanceKind::InstancedStaticMesh, cube, component,
                       component.GetTranslation(),
                       Span<const render::RenderMaterialId>(&materials.groups[group], 1));
            desc.flags |= LayerFlagOf(mode, group);
            if (!adds_.TryPushBack(render::RenderInstanceAdd{GroupId(group), desc})) {
                return false;
            }
        }

        if (step == RemoveStepIndex && group == MovingGroup &&
            !transforms_.TryPushBack(render::RenderInstanceTransform{
                GroupId(group), component, component.GetTranslation(), false})) {
            return false;
        }
    }

    for (uint32 index = 0; index < InstanceCount; ++index) {
        GroupArrays& arrays = groups_[GroupOf(index)];
        const uint32 slot = SlotOf(index);
        bool ok = true;
        if (step == 0 || (step == AddBackStepIndex && IsRemoved(index))) {
            ok = arrays.Place(slot, LocalAt(index, step), true, 0.0f);
        } else if (step == MoveStepIndex && Moves(index)) {
            ok = arrays.Place(slot, LocalAt(index, step), false, 0.0f);
        } else if (step == RemoveStepIndex && IsRemoved(index)) {
            ok = arrays.emptied.TryPushBack(slot).IsOk();
        }

        if (!ok) {
            return false;
        }
    }

    for (uint32 group = 0; group < InstanceGroupSceneGroups; ++group) {
        const GroupArrays& arrays = groups_[group];
        if ((!arrays.slots.IsEmpty() || !arrays.emptied.IsEmpty()) &&
            !PushUpdate(GroupId(group), values, arrays)) {
            return false;
        }
    }

    return true;
}

bool InstanceGroupSceneChanges::BuildFiller(render::RenderMeshId cube) noexcept {
    static constexpr render::RenderMaterialId NoMaterial{};
    const Mat4d transform = Mat4d::Translation(FillerOrigin);
    render::RenderInstanceDesc desc =
        DescOf(render::RenderInstanceKind::InstancedStaticMesh, cube, transform, FillerOrigin,
               Span<const render::RenderMaterialId>(&NoMaterial, 1));
    // 카메라 뒤에 있고 그림자도 드리우지 않는다.
    desc.flags = render::RenderInstanceVisible;
    GroupArrays& arrays = groups_[FillerGroup];
    for (uint32 slot = 0; slot < FillerSlots; ++slot) {
        render::RenderInstanceMatrix local;
        local.columns[1][3] = static_cast<float>(slot);
        if (!arrays.Place(slot, local, true, 0.0f)) {
            return false;
        }
    }

    render::RenderInstanceGroupValues values;
    values.slotCount = FillerSlots;
    return adds_.TryPushBack(render::RenderInstanceAdd{GroupId(FillerGroup), desc}) &&
           PushUpdate(GroupId(FillerGroup), values, arrays);
}

bool InstanceGroupSceneChanges::BuildValues(const InstanceGroupSceneMaterials& materials,
                                            render::RenderMeshId cube) noexcept {
    const Span<const render::RenderMaterialId> sections(&materials.values, 1);
    GroupArrays& arrays = groups_[0];
    for (uint32 order = 0; order < ValueInstanceCount; ++order) {
        const uint32 slot = ValueSlotList[order];
        const Vec3d position = ValuePosition(order);
        render::RenderInstanceMatrix local;
        const double translation[3] = {position.x, position.y, position.z};
        for (int axis = 0; axis < 3; ++axis) {
            local.columns[axis][axis] = static_cast<float>(ValueCubeScale);
            local.columns[axis][3] = static_cast<float>(translation[axis]);
        }

        if (!arrays.Place(slot, local, true, ValueRandom(slot)) ||
            !arrays.customSlots.TryPushBack(slot)) {
            return false;
        }

        for (uint32 index = 0; index < ValueCustomCount; ++index) {
            if (!arrays.customData.TryPushBack(ValueCustom(slot, index))) {
                return false;
            }
        }
    }

    render::RenderInstanceGroupValues values;
    values.slotCount = ValueSlots;
    values.customDataCount = ValueCustomCount;
    values.fadeStartDistance = ValueFadeStart;
    values.fadeEndDistance = ValueFadeEnd;
    const Vec3d single(ValueDistance, 1.5 * ValueSpacing, 0.0);
    const Mat4d transform =
        Transform(Quatd(), single, Vec3d(ValueCubeScale, ValueCubeScale, ValueCubeScale))
            .ToMatrix();
    return adds_.TryPushBack(render::RenderInstanceAdd{
               GroupId(0), DescOf(render::RenderInstanceKind::InstancedStaticMesh, cube,
                                  Mat4d::Identity(), Vec3d(), sections)}) &&
           adds_.TryPushBack(render::RenderInstanceAdd{
               MeshId(0, 1), DescOf(render::RenderInstanceKind::StaticMesh, cube, transform, single,
                                    sections)}) &&
           PushUpdate(GroupId(0), values, arrays);
}

bool InstanceGroupSceneChanges::PushUpdate(render::RenderInstanceId id,
                                           const render::RenderInstanceGroupValues& values,
                                           const GroupArrays& arrays) noexcept {
    render::RenderInstanceGroupUpdate update;
    update.id = id;
    update.values = values;
    arrays.AppendTo(update);
    return updates_.TryPushBack(update).IsOk();
}

void InstanceGroupSceneChanges::AppendTo(render::SceneChangeList& changes) const noexcept {
    changes.removes = removes_.View();
    changes.adds = adds_.View();
    changes.transforms = transforms_.View();
    changes.instanceGroupUpdates = updates_.View();
}

namespace {

constexpr usize PixelCount =
    static_cast<usize>(InstanceGroupSceneSize.x) * static_cast<usize>(InstanceGroupSceneSize.y);

// 두 값 목록의 대조 결과다.
struct Difference {
    // 허용을 넘은 원소와 조금이라도 다른 원소의 수다.
    usize beyond = 0;
    usize any = 0;
    double largest = 0.0;

    void Add(double left, double right, double tolerance) noexcept {
        const double difference = math::Abs(left - right);
        any += left != right ? 1u : 0u;
        beyond += difference <= tolerance ? 0u : 1u;
        largest = math::Max(largest, difference);
    }
};

Difference CompareBytes(const Array<uint8>& left, const Array<uint8>& right,
                        uint32 tolerance) noexcept {
    Difference result;
    for (usize index = 0; index < left.Size(); ++index) {
        result.Add(left[index], right[index], tolerance);
    }

    return result;
}

double Unorm16At(const Array<uint8>& bytes, usize at) noexcept {
    return bytes[at] | (bytes[at + 1] << 8);
}

double HalfAt(const Array<uint8>& bytes, usize index) noexcept {
    const uint16* const halves = reinterpret_cast<const uint16*>(bytes.Data());
    return static_cast<double>(platform::PlatformMath::HalfToFloat(halves[index]));
}

Difference CompareAtlas(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    Difference result;
    for (usize at = 0; at + 1 < left.Size(); at += 2) {
        result.Add(Unorm16At(left, at), Unorm16At(right, at), AtlasTolerance);
    }

    return result;
}

Difference CompareVelocity(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    Difference result;
    for (usize index = 0; index < left.Size() / sizeof(uint16); ++index) {
        result.Add(HalfAt(left, index), HalfAt(right, index), VelocityTolerance);
    }

    return result;
}

Difference CompareDepth(const Array<float>& left, const Array<float>& right) noexcept {
    Difference result;
    for (usize index = 0; index < left.Size(); ++index) {
        result.Add(static_cast<double>(left[index]), static_cast<double>(right[index]),
                   DepthTolerance);
    }

    return result;
}

// 물체가 velocity를 쓴 화소 수다.
usize WrittenVelocity(const Array<uint8>& velocity) noexcept {
    usize written = 0;
    for (usize pixel = 0; pixel < velocity.Size() / (2 * sizeof(uint16)); ++pixel) {
        written += HalfAt(velocity, pixel * 2) <
                           static_cast<double>(render::RendererVelocityNotWrittenMarker)
                       ? 1u
                       : 0u;
    }

    return written;
}

// 벽보다 가까운 화소 수다(역 z).
usize NearPixels(const Array<float>& depth) noexcept {
    // 화면 귀퉁이는 벽이다.
    const float wall = depth.IsEmpty() ? 0.0f : depth[0];
    usize count = 0;
    for (const float value : depth) {
        count += value > wall * 1.05f ? 1u : 0u;
    }

    return count;
}

} // namespace

void CheckInstanceGroupScenePair(const char* name, const InstanceGroupSceneReadback& expected,
                                 const InstanceGroupSceneReadback& actual,
                                 InstanceGroupSceneMatch match,
                                 InstanceGroupSceneCheck check) noexcept {
    const bool isPresent = expected.present && actual.present &&
                           expected.frames.Size() == InstanceGroupSceneFrames &&
                           actual.frames.Size() == InstanceGroupSceneFrames;
    check(isPresent, "scene IG runs read back every frame");
    if (!isPresent) {
        return;
    }

    for (uint32 step = 0; step < InstanceGroupSceneFrames; ++step) {
        const InstanceGroupSceneReadback::Frame& left = expected.frames[step];
        const InstanceGroupSceneReadback::Frame& right = actual.frames[step];
        const bool isSized =
            left.display.Size() == PixelCount * 4 && right.display.Size() == PixelCount * 4 &&
            left.side.Size() == PixelCount * 4 && right.side.Size() == PixelCount * 4 &&
            left.depth.Size() == PixelCount && right.depth.Size() == PixelCount &&
            left.velocity.IsEmpty() == (step == 0) &&
            left.velocity.Size() == right.velocity.Size() && !left.atlas.IsEmpty() &&
            left.atlas.Size() == right.atlas.Size();
        check(isSized, "scene IG outputs have the same size in both runs");
        if (!isSized) {
            return;
        }

        const Difference display = CompareBytes(left.display, right.display, DisplayTolerance);
        const Difference side = CompareBytes(left.side, right.side, DisplayTolerance);
        const Difference depth = CompareDepth(left.depth, right.depth);
        const Difference velocity = CompareVelocity(left.velocity, right.velocity);
        const Difference atlas = CompareAtlas(left.atlas, right.atlas);
        printf("    scene IG %s frame %u: display %llu (largest %.0f), side view %llu (largest "
               "%.0f), depth %llu (largest %.7f), "
               "velocity %llu (largest %.5f), shadow atlas %llu (largest %.0f) beyond tolerance\n",
               name, step + 1, static_cast<unsigned long long>(display.beyond), display.largest,
               static_cast<unsigned long long>(side.beyond), side.largest,
               static_cast<unsigned long long>(depth.beyond), depth.largest,
               static_cast<unsigned long long>(velocity.beyond), velocity.largest,
               static_cast<unsigned long long>(atlas.beyond), atlas.largest);
        const double pixels = static_cast<double>(PixelCount);
        if (match == InstanceGroupSceneMatch::Bits) {
            check(display.any == 0 && side.any == 0 && depth.any == 0 && velocity.any == 0 &&
                      atlas.any == 0,
                  "scene IG draws the same bits with a growing GPU Scene");
            continue;
        }

        if (match == InstanceGroupSceneMatch::ShadowDepthStep) {
            check(depth.any == 0 && velocity.any == 0 && atlas.largest <= AtlasCopyTolerance &&
                      display.beyond <= pixels * 4.0 * EdgeFraction &&
                      side.beyond <= pixels * 4.0 * EdgeFraction,
                  "scene IG shadow caches keep the groups' shadows within one depth step");
            continue;
        }

        check(display.beyond <= pixels * 4.0 * EdgeFraction &&
                  side.beyond <= pixels * 4.0 * EdgeFraction,
              "scene IG instance groups draw the same picture as single meshes");
        check(depth.beyond <= pixels * EdgeFraction,
              "scene IG instance groups write the same depth as single meshes");
        check(velocity.beyond <= pixels * 2.0 * EdgeFraction,
              "scene IG instance groups write the same velocity as single meshes");
        check(atlas.beyond <= static_cast<double>(left.atlas.Size() / 2) * EdgeFraction,
              "scene IG instance groups cast the same shadows as single meshes");
    }
}

void CheckInstanceGroupSceneRuns(Span<const InstanceGroupSceneReadback> runs,
                                 InstanceGroupSceneCheck check) noexcept {
    // 기준 식이 두 경로에서 다른 답을 내지 않게, 거리가 한도에 붙은 인스턴스가 없는지 먼저 본다.
    bool isClear = true;
    uint32 kept = 0;
    for (uint32 step = 0; step < InstanceGroupSceneFrames; ++step) {
        const Vec3d camera = CameraAt(step);
        for (uint32 index = 0; index < InstanceCount; ++index) {
            const double distance = (WorldAt(index, step).GetTranslation() - camera).Length();
            const double end = static_cast<double>(LimitEnd);
            const double minimum = static_cast<double>(LimitMinimum);
            isClear = isClear && math::Abs(distance - end) > LimitMargin &&
                      math::Abs(distance - minimum) > LimitMargin;
            kept += step == 0 && distance >= minimum && distance <= end ? 1u : 0u;
        }
    }

    check(isClear && kept > InstanceCount / 4 && kept < InstanceCount * 3 / 4 + InstanceCount / 8,
          "scene IG distance limits cut some instances and none lies on a limit");

    const auto run =
        [&runs](InstanceGroupSceneMode mode) noexcept -> const InstanceGroupSceneReadback& {
        return runs[static_cast<uint32>(mode)];
    };
    const InstanceGroupSceneReadback& groups = run(InstanceGroupSceneMode::Groups);
    const InstanceGroupSceneReadback& limited = run(InstanceGroupSceneMode::LimitedGroups);
    const InstanceGroupSceneReadback& growing = run(InstanceGroupSceneMode::GrowingGroups);
    const InstanceGroupSceneReadback& uncached = run(InstanceGroupSceneMode::UncachedGroups);
    if (!groups.present || !limited.present || !growing.present || !uncached.present) {
        return;
    }

    // 묶음의 정적 그림자가 캐시에 담겨야 캐시를 끈 run과의 대조가 뜻이 있다.
    uint32 cachedViews = 0;
    for (const InstanceGroupSceneReadback::Frame& frame : uncached.frames) {
        cachedViews += frame.shadowRefreshes + frame.shadowReuses;
    }

    printf("    scene IG shadow views: first frame %u refreshed, still frame %u reused, moved "
           "frame %u refreshed, %u cached in the run without caches\n",
           groups.frames[0].shadowRefreshes, groups.frames[1].shadowReuses,
           groups.frames[MoveStepIndex].shadowRefreshes, cachedViews);
    check(groups.frames[0].shadowRefreshes > 0 && groups.frames[1].shadowReuses > 0 &&
              groups.frames[1].shadowRefreshes == 0 &&
              groups.frames[MoveStepIndex].shadowRefreshes > 0 && cachedViews == 0,
          "scene IG groups stay in the shadow caches until they change");

    const usize all = NearPixels(groups.frames[0].depth);
    const usize within = NearPixels(limited.frames[0].depth);
    // 정점 변위가 있는 묶음은 서 있어도 velocity를 쓴다. 움직인 프레임에는 그보다 많다.
    const usize still = WrittenVelocity(groups.frames[1].velocity);
    const usize moving = WrittenVelocity(groups.frames[MoveStepIndex].velocity);
    const usize component = WrittenVelocity(groups.frames[RemoveStepIndex].velocity);
    printf("    scene IG: near pixels %llu, within limits %llu, velocity pixels still %llu, moved "
           "%llu, component moved %llu, capacity %u -> %u\n",
           static_cast<unsigned long long>(all), static_cast<unsigned long long>(within),
           static_cast<unsigned long long>(still), static_cast<unsigned long long>(moving),
           static_cast<unsigned long long>(component), growing.frames[0].capacity,
           growing.frames[InstanceGroupSceneFrames - 1].capacity);
    check(all > PixelCount / 10 && within > 0 && within < all,
          "scene IG distance limits remove a part of the picture");
    check(moving > still && component > moving,
          "scene IG moved instances and a moved component write velocity");
    check(growing.frames[0].capacity == SmallGrowthRows && growing.frames[0].waiting == 0 &&
              growing.frames[GrowStepIndex].waiting > 0 &&
              growing.frames[InstanceGroupSceneFrames - 1].capacity > SmallGrowthRows &&
              growing.frames[InstanceGroupSceneFrames - 1].waiting == 0,
          "scene IG GPU Scene buffer grows and every group gets its rows");
}

bool CollectInstanceGroupSceneVoxels(const render::VoxelConeTracingSettings& settings,
                                     Span<const uint32> pageTable, Span<const uint8> opacityAtlas,
                                     Span<const uint8> albedoAtlas,
                                     InstanceGroupSceneVoxels& out) noexcept {
    const usize side = settings.brickPoolResolution;
    const usize bytes = side * side * side * AlbedoBytes;
    if (pageTable.IsEmpty() || opacityAtlas.Size() != bytes || albedoAtlas.Size() != bytes) {
        return false;
    }

    for (usize entry = 0; entry < pageTable.Size(); ++entry) {
        const uint32 bricks[2] = {render::VoxelStaticBrickOf(pageTable[entry]),
                                  render::VoxelDynamicBrickOf(pageTable[entry])};
        for (uint32 layer = 0; layer < 2; ++layer) {
            if (bricks[layer] == render::VoxelNoBrick) {
                continue;
            }

            const usize opacityBase = out.opacity.Size();
            const usize albedoBase = out.albedo.Size();
            if (!out.pages.TryPushBack(static_cast<uint32>(entry * 2 + layer)) ||
                !out.opacity.TryResize(opacityBase + VoxelsPerBrick) ||
                !out.albedo.TryResize(albedoBase + VoxelsPerBrick * AlbedoBytes)) {
                return false;
            }

            const IntVec3 origin = render::VoxelBrickOrigin(settings, bricks[layer]);
            for (uint32 index = 0; index < VoxelsPerBrick; ++index) {
                constexpr uint32 Size = render::VoxelBrickSize;
                const usize texel =
                    ((origin.z + index / (Size * Size)) * side + origin.y + index / Size % Size) *
                        side +
                    origin.x + index % Size;
                out.opacity[opacityBase + index] = opacityAtlas[texel * AlbedoBytes];
                for (uint32 channel = 0; channel < AlbedoBytes; ++channel) {
                    out.albedo[albedoBase + index * AlbedoBytes + channel] =
                        albedoAtlas[texel * AlbedoBytes + channel];
                }
            }
        }
    }

    return true;
}

namespace {

// 두 run의 voxel 차이다.
struct VoxelDifference {
    // 어느 한 run에서 채워진 voxel과, 한 run에서만 채워진 voxel이다.
    usize set = 0;
    usize opacity = 0;
    // 허용보다 다른 albedo 성분이다.
    usize albedo = 0;
};

// left의 brick l과 right의 brick r을 더한다. 없는 쪽은 brick 수를 넘은 번호다.
void AddBrickDifference(const InstanceGroupSceneVoxels& left, usize l,
                        const InstanceGroupSceneVoxels& right, usize r,
                        VoxelDifference& out) noexcept {
    const bool hasLeft = l < left.pages.Size();
    const bool hasRight = r < right.pages.Size();
    for (uint32 index = 0; index < VoxelsPerBrick; ++index) {
        const uint8 a = hasLeft ? left.opacity[l * VoxelsPerBrick + index] : uint8{0};
        const uint8 b = hasRight ? right.opacity[r * VoxelsPerBrick + index] : uint8{0};
        out.set += a != 0 || b != 0 ? 1u : 0u;
        out.opacity += a != b ? 1u : 0u;
        for (uint32 channel = 0; hasLeft && hasRight && channel < AlbedoBytes; ++channel) {
            const usize at = index * AlbedoBytes + channel;
            const int32 difference =
                static_cast<int32>(left.albedo[l * VoxelsPerBrick * AlbedoBytes + at]) -
                static_cast<int32>(right.albedo[r * VoxelsPerBrick * AlbedoBytes + at]);
            out.albedo += math::Abs(difference) > static_cast<int32>(AlbedoTolerance) ? 1u : 0u;
        }
    }
}

// 페이지 번호가 같은 brick끼리 대조한다. 한 run에만 있는 brick은 비어 있어야 한다(묶음은 chunk
// 상자로 점유해 빈 페이지가 더 있을 수 있다).
VoxelDifference CompareVoxels(const InstanceGroupSceneVoxels& left,
                              const InstanceGroupSceneVoxels& right) noexcept {
    VoxelDifference result;
    usize l = 0;
    usize r = 0;
    while (l < left.pages.Size() || r < right.pages.Size()) {
        const bool takesLeft =
            l < left.pages.Size() && (r >= right.pages.Size() || left.pages[l] <= right.pages[r]);
        const bool takesRight =
            r < right.pages.Size() && (l >= left.pages.Size() || right.pages[r] <= left.pages[l]);
        AddBrickDifference(left, takesLeft ? l : left.pages.Size(), right,
                           takesRight ? r : right.pages.Size(), result);
        l += takesLeft ? 1u : 0u;
        r += takesRight ? 1u : 0u;
    }

    return result;
}

} // namespace

void CheckInstanceGroupSceneVoxels(const InstanceGroupSceneReadback& meshes,
                                   const InstanceGroupSceneReadback& groups,
                                   InstanceGroupSceneCheck check) noexcept {
    if (!meshes.present || !groups.present) {
        return;
    }

    for (uint32 step = 0; step < InstanceGroupSceneFrames; ++step) {
        const InstanceGroupSceneVoxels& left = meshes.frames[step].voxels;
        const InstanceGroupSceneVoxels& right = groups.frames[step].voxels;
        const VoxelDifference difference = CompareVoxels(left, right);
        printf(
            "    scene IG voxels frame %u: %llu set, %llu opacity and %llu albedo values differ, "
            "pages rebuilt %u (meshes), %u (groups)\n",
            step + 1, static_cast<unsigned long long>(difference.set),
            static_cast<unsigned long long>(difference.opacity),
            static_cast<unsigned long long>(difference.albedo), left.updates, right.updates);
        const double allowed = static_cast<double>(difference.set) * EdgeFraction;
        check(difference.set >= MinimumSetVoxels &&
                  static_cast<double>(difference.opacity) <= allowed &&
                  static_cast<double>(difference.albedo) <= allowed * AlbedoBytes,
              "scene IG instance groups fill the same voxels as single meshes");
    }

    // 둘째 프레임에는 바뀐 것이 없다. 셋째 프레임은 몇 개가 움직인다.
    const uint32 still = groups.frames[1].voxels.updates;
    const uint32 moved = groups.frames[MoveStepIndex].voxels.updates;
    check(groups.frames[0].voxels.updates > 0 && still == 0 && moved > 0,
          "scene IG instance groups rebuild voxel pages only when they change");

    // 컴포넌트가 움직인 프레임의 voxel은 그 전 프레임과 다르다.
    const VoxelDifference motion =
        CompareVoxels(groups.frames[MoveStepIndex].voxels, groups.frames[AddBackStepIndex].voxels);
    check(motion.opacity > 0, "scene IG moved instances change the voxels");
}

void CheckInstanceGroupSceneValues(const InstanceGroupSceneReadback& read,
                                   InstanceGroupSceneCheck check) noexcept {
    constexpr usize Channels = 4;
    const bool isPresent = read.present && read.frames.Size() == 1 &&
                           read.frames[0].sceneColor.Size() == PixelCount * Channels * 2;
    check(isPresent, "scene IG value run reads back its color");
    if (!isPresent) {
        return;
    }

    const Array<uint8>& color = read.frames[0].sceneColor;
    // cube 앞면에서 중심보다 위나 아래로 반쯤 간 점의 화소다. 수평 화각은 90°다.
    const auto error = [&color](const Vec3d& center, double side, const Vec3d& expected) noexcept {
        const double half = ValueCubeHalf * ValueCubeScale;
        const Vec3d offset = center + Vec3d(-half, 0.0, side * half * 0.5) - CameraLocation;
        const double halfWidth = InstanceGroupSceneSize.x * 0.5;
        const int32 x = static_cast<int32>(halfWidth + offset.y / offset.x * halfWidth);
        const int32 y =
            static_cast<int32>(InstanceGroupSceneSize.y * 0.5 - offset.z / offset.x * halfWidth);
        const usize at = (static_cast<usize>(y) * static_cast<usize>(InstanceGroupSceneSize.x) +
                          static_cast<usize>(x)) *
                         Channels;
        const Vec3d value(HalfAt(color, at), HalfAt(color, at + 1), HalfAt(color, at + 2));
        const Vec3d difference = value - expected;
        return math::Max(math::Abs(difference.x),
                         math::Max(math::Abs(difference.y), math::Abs(difference.z)));
    };

    double upper = 0.0;
    double lower = 0.0;
    for (uint32 order = 0; order < ValueInstanceCount; ++order) {
        const uint32 slot = ValueSlotList[order];
        const Vec3d center = ValuePosition(order);
        const double distance = (center - CameraLocation).Length();
        const double fadeStart = static_cast<double>(ValueFadeStart);
        const double fade =
            1.0 - math::Max(0.0, (distance - fadeStart) /
                                     (static_cast<double>(ValueFadeEnd) - fadeStart));
        const double first = static_cast<double>(ValueCustom(slot, 1));
        upper = math::Max(
            upper, error(center, 1.0, Vec3d(first, static_cast<double>(ValueRandom(slot)), fade)));
        // 범위 밖의 셋째 성분만 기본값이다.
        lower = math::Max(lower, error(center, -1.0,
                                       Vec3d(first, static_cast<double>(ValueCustom(slot, 2)),
                                             ValueDefault3[2])));
    }

    const Vec3d single(ValueDistance, 1.5 * ValueSpacing, 0.0);
    const double singleLower =
        error(single, -1.0, Vec3d(ValueDefault3[0], ValueDefault3[1], ValueDefault3[2]));
    // 낱개 메시의 random은 0이다.
    const double singleUpper = error(single, 1.0, Vec3d(ValueDefault, 0.0, 1.0));
    printf("    scene IG values: group errors %.5f, %.5f, single mesh errors %.5f, %.5f\n", upper,
           lower, singleUpper, singleLower);
    check(upper <= ValueTolerance,
          "scene IG materials read custom data, random and fade of each instance");
    check(lower <= ValueTolerance,
          "scene IG materials read vector custom data and the default past its end");
    check(singleUpper <= ValueTolerance && singleLower <= ValueTolerance,
          "scene IG single meshes read the default instance values");
}

} // namespace sandbox
