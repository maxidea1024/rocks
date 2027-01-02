#include "MaterialScenePrimitiveData.h"

#include "MaterialSceneSplineMesh.h"
#include "MaterialSceneTerrainContent.h"
#include "MaterialSceneVirtualShadow.h"
#include "SceneImageDifference.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <stdio.h>

// 장면 CP(custom primitive data — Docs/Design/Renderer 58.9절)다.
namespace sandbox {

namespace {

using namespace rocks;

constexpr uint32 LiftStep = PrimitiveDataSceneLiftStep;
constexpr uint32 ColorStep = PrimitiveDataSceneColorStep;

// bounds를 넓히는 거리(메시 공간)다. 배율이 0.5인 물체도 미는 높이를 덮는다.
constexpr double BoundsReach = 100.0;
static_assert(BoundsReach * 0.5 > PrimitiveDataSceneSecondLift,
              "The widened bounds cover the largest offset");

// ColorStep 앞의 표면의 색과, ColorStep부터의 볼륨의 albedo다. 기준과 다르다.
constexpr float OtherTint[3] = {0.1f, 0.3f, 0.8f};
constexpr float OtherAlbedo[3] = {0.1f, 0.2f, 0.9f};
constexpr uint32 FirstTintValue = 1;
constexpr uint32 LiftValue = 6;
// 머티리얼이 읽지 않는 번호의 값이다. 번호가 어긋나면 색과 높이가 크게 달라진다.
constexpr float UnusedValue = -300.0f;

enum class PrimitiveObject : uint8 {
    Mesh,
    Group,
    Spline,
    Skinned,
    Polyte,
    FogBox,
    Count
};

constexpr uint32 ObjectCount = static_cast<uint32>(PrimitiveObject::Count);
constexpr uint32 WallIndex = ObjectCount;

constexpr double ObjectDistance = 560.0;
// 물체의 중심이다. 순서는 PrimitiveObject다.
const Vec3d ObjectCenters[ObjectCount] = {
    Vec3d(ObjectDistance, -280.0, 130.0), Vec3d(ObjectDistance, -280.0, -160.0),
    Vec3d(ObjectDistance, 40.0, 130.0),   Vec3d(ObjectDistance, 280.0, -60.0),
    Vec3d(ObjectDistance, 0.0, 0.0),      Vec3d(ObjectDistance, 0.0, 0.0)};
constexpr double PolyteScale = 0.5;
constexpr double FogBoxScale = 3.0;
constexpr double GroupSpacing = 90.0;
constexpr double GroupCubeScale = 0.5;

constexpr double WallDistance = 900.0;
constexpr double WallScale = 24.0;

constexpr double TerrainQuad = 35.0;
constexpr uint8 TerrainLods[TerrainSceneLastLod + 1] = {};
const Vec3d TerrainCenter(ObjectDistance, 0.0, 0.0);

constexpr usize PixelCount =
    static_cast<usize>(InstanceGroupSceneSize.x) * static_cast<usize>(InstanceGroupSceneSize.y);

render::RenderInstanceId ObjectId(uint32 index) noexcept {
    return render::RenderInstanceId{SlotHandle{index, 1}};
}

double LiftAt(uint32 step) noexcept {
    return step < LiftStep ? PrimitiveDataSceneFirstLift : PrimitiveDataSceneSecondLift;
}

bool DrawsObject(PrimitiveDataScenePart part, PrimitiveObject object) noexcept {
    switch (part) {
    case PrimitiveDataScenePart::Meshes:
        return object != PrimitiveObject::Polyte && object != PrimitiveObject::FogBox;
    case PrimitiveDataScenePart::Polyte:
        return object == PrimitiveObject::Polyte;
    case PrimitiveDataScenePart::Fog:
        return object == PrimitiveObject::FogBox;
    case PrimitiveDataScenePart::Rays:
        // 묶음은 광선 추적 장면에서 정점 변위를 평가하지 않는다.
        return object == PrimitiveObject::Mesh || object == PrimitiveObject::Spline ||
               object == PrimitiveObject::Skinned;
    default:
        return false;
    }
}

// 물체의 자리에 놓인 변환이다. lift만큼 위로 옮긴다.
Mat4d ObjectTransform(PrimitiveObject object, double lift) noexcept {
    const Vec3d center = ObjectCenters[static_cast<uint32>(object)] + Vec3d(0.0, 0.0, lift);
    switch (object) {
    case PrimitiveObject::Skinned:
        // 기둥은 원점이 바닥이다.
        return Mat4d::Translation(center - Vec3d(0.0, 0.0, SkinnedSceneHeight * 0.5));
    case PrimitiveObject::Polyte:
        return Mat4d::Scale(Vec3d::Splat(PolyteScale)) * Mat4d::Translation(center);
    case PrimitiveObject::FogBox:
        return Mat4d::Scale(Vec3d::Splat(FogBoxScale)) * Mat4d::Translation(center);
    default:
        return Mat4d::Translation(center);
    }
}

// 볼륨의 그림은 앞 프레임의 이력을 섞는다.
bool HasHistory(PrimitiveDataScenePart part) noexcept {
    return part == PrimitiveDataScenePart::Volume || part == PrimitiveDataScenePart::Fog;
}

// WPO가 미는 물체가 velocity를 쓰는 부분이다.
bool WritesVelocity(PrimitiveDataScenePart part) noexcept {
    return part == PrimitiveDataScenePart::Meshes || part == PrimitiveDataScenePart::Polyte;
}

} // namespace

const char* PrimitiveDataScenePartName(PrimitiveDataScenePart part) noexcept {
    static constexpr const char* Names[PrimitiveDataSceneParts] = {"meshes", "Polyte", "terrain",
                                                                   "volume", "fog",    "rays"};
    return Names[static_cast<uint32>(part)];
}

void WidenPrimitiveDataSceneBounds(render::RenderMeshDesc& desc) noexcept {
    desc.bounds.extent += Vec3d::Splat(BoundsReach);
    desc.bounds.sphereRadius += Vec3d::Splat(BoundsReach).Length();
}

PrimitiveDataSceneChanges::PrimitiveDataSceneChanges(Allocator& allocator) noexcept
    : adds_(allocator), transforms_(allocator), updates_(allocator), groups_(allocator) {
}

bool PrimitiveDataSceneChanges::Build(PrimitiveDataScenePart part, PrimitiveDataSceneMode mode,
                                      uint32 step, const PrimitiveDataSceneMaterials& materials,
                                      const PrimitiveDataSceneAssets& assets) noexcept {
    part_ = part;
    mode_ = mode;
    step_ = step;
    const bool isVolume = HasHistory(part);
    FillValues(isVolume);
    const bool isReference = mode == PrimitiveDataSceneMode::Constants;
    render::RenderMaterialId material =
        isReference ? materials.surfaceReference : materials.surface;
    if (isVolume) {
        material = isReference ? materials.volumeReference : materials.volume;
    }

    for (render::RenderMaterialId& section : sections_) {
        section = material;
    }

    if (step == 0 && !assets.plane.slot.IsNull() && !AddWall(assets.plane)) {
        return false;
    }

    for (uint32 object = 0; object < ObjectCount; ++object) {
        if (DrawsObject(part, static_cast<PrimitiveObject>(object)) &&
            !BuildObject(object, assets)) {
            return false;
        }
    }

    if (part == PrimitiveDataScenePart::Terrain) {
        BuildTerrain(assets.heightmap);
    } else if (part == PrimitiveDataScenePart::Volume) {
        BuildVolume();
    }

    return true;
}

void PrimitiveDataSceneChanges::FillValues(bool isVolume) noexcept {
    for (float& value : values_) {
        value = UnusedValue;
    }

    const bool isChanged = step_ >= ColorStep;
    const float (&tint)[3] = isVolume ? (isChanged ? OtherAlbedo : PrimitiveDataSceneAlbedo)
                                      : (isChanged ? PrimitiveDataSceneTint : OtherTint);
    for (uint32 channel = 0; channel < 3; ++channel) {
        values_[FirstTintValue + channel] = tint[channel];
    }

    values_[LiftValue] =
        isVolume ? PrimitiveDataSceneExtinction : static_cast<float>(LiftAt(step_));
}

Span<const float> PrimitiveDataSceneChanges::Values() const noexcept {
    return mode_ == PrimitiveDataSceneMode::Values ? Span<const float>(values_)
                                                   : Span<const float>();
}

bool PrimitiveDataSceneChanges::AddWall(render::RenderMeshId plane) noexcept {
    static constexpr render::RenderMaterialId NoMaterial{};
    // 앞면이 카메라를 보는 벽이다.
    render::RenderInstanceDesc wall;
    wall.mesh = plane;
    wall.actorWorldPosition = Vec3d(WallDistance, 0.0, 0.0);
    wall.localToWorld = Transform(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion(),
                                  wall.actorWorldPosition, Vec3d::Splat(WallScale))
                            .ToMatrix();
    wall.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    wall.sectionMaterials = Span<const render::RenderMaterialId>(&NoMaterial, 1);
    return adds_.TryPushBack(render::RenderInstanceAdd{ObjectId(WallIndex), wall}).IsOk();
}

bool PrimitiveDataSceneChanges::BuildObject(uint32 index,
                                            const PrimitiveDataSceneAssets& assets) noexcept {
    const PrimitiveObject object = static_cast<PrimitiveObject>(index);
    const bool isReference = mode_ == PrimitiveDataSceneMode::Constants;
    const bool isLifted = !HasHistory(part_);
    const Mat4d transform = ObjectTransform(object, isReference && isLifted ? LiftAt(step_) : 0.0);
    const render::RenderInstanceId id = ObjectId(index);
    if (step_ != 0) {
        if (isReference) {
            return step_ != LiftStep || !isLifted ||
                   transforms_
                       .TryPushBack(render::RenderInstanceTransform{
                           id, transform, transform.GetTranslation(), false})
                       .IsOk();
        }

        const bool changesValues = mode_ == PrimitiveDataSceneMode::Values &&
                                   (step_ == ColorStep || (step_ == LiftStep && isLifted));
        return !changesValues ||
               updates_.TryPushBack(render::RenderCustomPrimitiveDataUpdate{id, Values()}).IsOk();
    }

    render::RenderInstanceDesc desc;
    desc.mesh = assets.cube;
    uint32 sections = 1;
    switch (object) {
    case PrimitiveObject::Group:
        desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
        break;
    case PrimitiveObject::Spline:
        desc = SplineMeshSceneTube(Vec3d());
        desc.mesh = assets.tube;
        desc.localBounds.extent += Vec3d::Splat(BoundsReach);
        desc.localBounds.sphereRadius += Vec3d::Splat(BoundsReach).Length();
        break;
    case PrimitiveObject::Skinned:
        desc.kind = render::RenderInstanceKind::SkinnedMesh;
        desc.mesh = assets.column;
        SkinnedScenePose(1.0, bones_);
        pose_.id = id;
        pose_.bones = bones_;
        pose_.teleport = true;
        hasPose_ = true;
        break;
    case PrimitiveObject::Polyte:
        desc.mesh = assets.polyte;
        sections = assets.polyteSections;
        break;
    default:
        break;
    }

    if (sections > MaxSections) {
        return false;
    }

    desc.localToWorld = transform;
    desc.actorWorldPosition = transform.GetTranslation();
    desc.flags = render::RenderInstanceVisible;
    if (object != PrimitiveObject::FogBox) {
        desc.flags |= render::RenderInstanceCastShadow;
    }

    desc.sectionMaterials = Span<const render::RenderMaterialId>(sections_, sections);
    desc.customPrimitiveData = Values();
    return adds_.TryPushBack(render::RenderInstanceAdd{id, desc}) &&
           (object != PrimitiveObject::Group || BuildGroup(id));
}

bool PrimitiveDataSceneChanges::BuildGroup(render::RenderInstanceId id) noexcept {
    for (uint32 slot = 0; slot < GroupSlots; ++slot) {
        slots_[slot] = slot;
        slotFlags_[slot] = static_cast<uint8>(render::RenderInstanceSlotReset);
        generations_[slot] = 1;
        randoms_[slot] = 0.0f;
        render::RenderInstanceMatrix& local = matrices_[slot];
        for (uint32 axis = 0; axis < 3; ++axis) {
            local.columns[axis][axis] = static_cast<float>(GroupCubeScale);
        }

        const double side = slot % 2 == 0 ? -0.5 : 0.5;
        const double height = slot / 2 == 0 ? -0.5 : 0.5;
        local.columns[1][3] = static_cast<float>(GroupSpacing * side);
        local.columns[2][3] = static_cast<float>(GroupSpacing * height);
    }

    render::RenderInstanceGroupUpdate update;
    update.id = id;
    update.values.slotCount = GroupSlots;
    update.transformSlots = slots_;
    update.transforms = matrices_;
    update.transformFlags = slotFlags_;
    update.generations = generations_;
    update.randomSlots = slots_;
    update.randoms = randoms_;
    return groups_.TryPushBack(update).IsOk();
}

void PrimitiveDataSceneChanges::BuildTerrain(render::RenderHandle heightmap) noexcept {
    const bool isReference = mode_ == PrimitiveDataSceneMode::Constants;
    const render::RenderTerrainId id{SlotHandle{0, 1}};
    render::TerrainRenderDesc desc = TerrainSceneFlatDesc(
        heightmap, Span<const render::RenderMaterialId>(sections_, 1), TerrainLods);
    PlaceTerrainSceneUpright(TerrainCenter + Vec3d(0.0, 0.0, isReference ? LiftAt(step_) : 0.0),
                             TerrainQuad, desc);
    desc.localBounds.extent += Vec3d::Splat(BoundsReach / TerrainQuad);
    desc.localBounds.sphereRadius += Vec3d::Splat(BoundsReach / TerrainQuad).Length();
    desc.bounds.boxExtent += Vec3d::Splat(BoundsReach);
    desc.bounds.sphereRadius += Vec3d::Splat(BoundsReach).Length();
    desc.customPrimitiveData = Values();
    if (step_ == 0) {
        terrain_ = render::RenderTerrainAdd{id, desc};
        addsTerrain_ = true;
    } else if (isReference) {
        terrainUpdate_.id = id;
        terrainUpdate_.desc = desc;
        updatesTerrain_ = step_ == LiftStep;
    } else {
        terrainValues_ = render::RenderTerrainCustomPrimitiveDataUpdate{id, Values()};
        updatesTerrainValues_ =
            mode_ == PrimitiveDataSceneMode::Values && (step_ == LiftStep || step_ == ColorStep);
    }
}

void PrimitiveDataSceneChanges::BuildVolume() noexcept {
    // 장면 VS의 볼륨은 바닥에 넓게 깔린다. 카메라 앞에서 벽과 겹치지 않게 줄인다.
    constexpr double VolumeScale = 0.4;
    const render::RenderHeterogeneousVolumeId id{SlotHandle{0, 1}};
    render::RenderHeterogeneousVolumeDesc desc = VirtualShadowSceneVolume(sections_[0]);
    desc.localToWorld.At(3, 0) = 0.0;
    desc.localToWorld.At(3, 1) = 0.0;
    desc.localToWorld.At(3, 2) = 0.0;
    desc.localToWorld = desc.localToWorld * Mat4d::Scale(Vec3d::Splat(VolumeScale)) *
                        Mat4d::Translation(Vec3d(ObjectDistance, 0.0, 0.0));
    const Span<const float> values = Values();
    for (usize index = 0; index < values.Size(); ++index) {
        desc.customPrimitiveData[index] = values[index];
    }

    if (step_ == 0) {
        volume_ = render::RenderHeterogeneousVolumeAdd{id, desc};
        addsVolume_ = true;
    } else {
        volumeUpdate_ = render::RenderHeterogeneousVolumeUpdate{id, desc};
        updatesVolume_ = mode_ == PrimitiveDataSceneMode::Values && step_ == ColorStep;
    }
}

void PrimitiveDataSceneChanges::AppendTo(render::SceneChangeList& changes) const noexcept {
    changes.adds = adds_.View();
    changes.transforms = transforms_.View();
    changes.customPrimitiveDataUpdates = updates_.View();
    changes.instanceGroupUpdates = groups_.View();
    changes.skinPoses = Span<const render::RenderSkinPose>(&pose_, hasPose_ ? 1u : 0u);
    changes.terrainAdds = Span<const render::RenderTerrainAdd>(&terrain_, addsTerrain_ ? 1u : 0u);
    changes.terrainUpdates =
        Span<const render::RenderTerrainUpdate>(&terrainUpdate_, updatesTerrain_ ? 1u : 0u);
    changes.terrainCustomPrimitiveDataUpdates =
        Span<const render::RenderTerrainCustomPrimitiveDataUpdate>(&terrainValues_,
                                                                   updatesTerrainValues_ ? 1u : 0u);
    changes.heterogeneousVolumeAdds =
        Span<const render::RenderHeterogeneousVolumeAdd>(&volume_, addsVolume_ ? 1u : 0u);
    changes.heterogeneousVolumeUpdates = Span<const render::RenderHeterogeneousVolumeUpdate>(
        &volumeUpdate_, updatesVolume_ ? 1u : 0u);
    if (part_ == PrimitiveDataScenePart::Fog && step_ == 0) {
        changes.fogChanged = true;
        changes.fog = VirtualShadowSceneFog();
    }
}

void CheckPrimitiveDataScene(PrimitiveDataScenePart part,
                             const InstanceGroupSceneReadback& constants,
                             const InstanceGroupSceneReadback& values,
                             InstanceGroupSceneCheck check) noexcept {
    const bool isPresent = constants.present && values.present &&
                           constants.frames.Size() == PrimitiveDataSceneFrames &&
                           values.frames.Size() == PrimitiveDataSceneFrames;
    check(isPresent, "scene CP runs read back every frame");
    if (!isPresent) {
        return;
    }

    const char* name = PrimitiveDataScenePartName(part);
    const double pixels = static_cast<double>(PixelCount);
    // 물체가 차지하는 화소의 일부다. 색이 다른 프레임은 이만큼은 달라야 한다.
    constexpr usize VisiblePixels = PixelCount / 100;
    for (uint32 step = 0; step < PrimitiveDataSceneFrames; ++step) {
        const InstanceGroupSceneReadback::Frame& left = constants.frames[step];
        const InstanceGroupSceneReadback::Frame& right = values.frames[step];
        const bool isSized =
            left.display.Size() == PixelCount * 4 && right.display.Size() == PixelCount * 4 &&
            left.side.Size() == right.side.Size() && left.depth.Size() == PixelCount &&
            right.depth.Size() == PixelCount && left.velocity.IsEmpty() == (step == 0) &&
            left.velocity.Size() == right.velocity.Size() && !left.atlas.IsEmpty() &&
            left.atlas.Size() == right.atlas.Size();
        check(isSized, "scene CP outputs have the same size in both runs");
        if (!isSized) {
            return;
        }

        const uint32 polyteCount = part == PrimitiveDataScenePart::Polyte ? 1u : 0u;
        check(left.polyteInstances == polyteCount && right.polyteInstances == polyteCount,
              "scene CP draws Polyte only in its Polyte part");
        const SceneImageDifference display = CompareSceneDisplay(left.display, right.display);
        const SceneImageDifference side = CompareSceneDisplay(left.side, right.side);
        const SceneImageDifference depth = CompareSceneDepth(left.depth, right.depth);
        const SceneImageDifference velocity = CompareSceneVelocity(left.velocity, right.velocity);
        const SceneImageDifference atlas = CompareSceneShadowAtlas(left.atlas, right.atlas);
        printf("    scene CP %s frame %u: display %llu (largest %.0f), side view %llu (largest "
               "%.0f), depth %llu (largest %.7f), velocity %llu (largest %.5f), shadow atlas %llu "
               "(largest %.0f) beyond tolerance\n",
               name, step + 1, static_cast<unsigned long long>(display.beyond), display.largest,
               static_cast<unsigned long long>(side.beyond), side.largest,
               static_cast<unsigned long long>(depth.beyond), depth.largest,
               static_cast<unsigned long long>(velocity.beyond), velocity.largest,
               static_cast<unsigned long long>(atlas.beyond), atlas.largest);
        const bool hasSameColor = HasHistory(part) == (step < ColorStep);
        if (hasSameColor) {
            check(display.beyond <= pixels * 4.0 * SceneImageEdgeFraction &&
                      side.beyond <= pixels * 4.0 * SceneImageEdgeFraction,
                  "scene CP custom primitive data draws the same picture as constants");
        } else if (!HasHistory(part) || step + 1 == PrimitiveDataSceneFrames) {
            // 이력을 섞는 부분은 새 색이 한 프레임 더 쌓인 마지막 프레임에서 본다.
            check(display.beyond > VisiblePixels,
                  "scene CP custom primitive data with another color draws another picture");
        }

        check(depth.beyond <= pixels * SceneImageEdgeFraction,
              "scene CP custom primitive data writes the same depth as moved objects");
        // WPO가 있는 물체는 멈춰 있어도 velocity를 쓰고 기준의 물체는 움직인 프레임에만 쓰므로,
        // 메시와 Polyte는 움직인 프레임만 견준다. 지형은 velocity를 쓰지 않는데 기준의 지형은 값
        // 교체로 옮기므로 그 프레임을 뺀다.
        const bool comparesVelocity =
            WritesVelocity(part) ? step == LiftStep
                                 : part != PrimitiveDataScenePart::Terrain || step != LiftStep;
        check(!comparesVelocity || velocity.beyond <= pixels * 2.0 * SceneImageEdgeFraction,
              "scene CP custom primitive data writes the same velocity as moved objects");
        check(atlas.beyond <= static_cast<double>(left.atlas.Size() / 2) * SceneImageEdgeFraction,
              "scene CP custom primitive data casts the same shadows as moved objects");
    }

    if (HasHistory(part)) {
        return;
    }

    // 높이가 바뀐 프레임에 깊이, velocity, 그림자가 정말 바뀌어야 위의 대조가 뜻이 있다.
    const InstanceGroupSceneReadback::Frame& still = values.frames[LiftStep - 1];
    const InstanceGroupSceneReadback::Frame& lifted = values.frames[LiftStep];
    const usize visible = CountPixelsBeforeWall(values.frames[0].depth);
    const SceneImageDifference moved = CompareSceneDepth(still.depth, lifted.depth);
    const SceneImageDifference shadows = CompareSceneShadowAtlas(still.atlas, lifted.atlas);
    const usize stillVelocity = CountMovingVelocity(still.velocity);
    const usize liftedVelocity = CountMovingVelocity(lifted.velocity);
    // 높이가 그대로인 다음 프레임에는 이전 값도 새 값이어야 한다.
    const usize settledVelocity = CountMovingVelocity(values.frames[LiftStep + 1].velocity);
    printf("    scene CP %s: near pixels %llu, the offset changed depth %llu and shadows %llu, "
           "moving pixels %llu, %llu, then %llu\n",
           name, static_cast<unsigned long long>(visible),
           static_cast<unsigned long long>(moved.beyond),
           static_cast<unsigned long long>(shadows.beyond),
           static_cast<unsigned long long>(stillVelocity),
           static_cast<unsigned long long>(liftedVelocity),
           static_cast<unsigned long long>(settledVelocity));
    check(visible > VisiblePixels, "scene CP objects are visible");
    check(moved.beyond != 0 && shadows.beyond != 0,
          "scene CP a changed offset moves the objects and their shadows");
    const usize edgePixels = static_cast<usize>(pixels * SceneImageEdgeFraction);
    check(stillVelocity <= edgePixels && settledVelocity <= edgePixels,
          "scene CP an unchanged offset writes no motion");
    check(!WritesVelocity(part) || liftedVelocity > VisiblePixels,
          "scene CP a changed offset writes velocity");
}

void CheckPrimitiveDataSceneRays(const char* name, const InstanceGroupSceneReadback& constants,
                                 const InstanceGroupSceneReadback& values,
                                 PrimitiveDataSceneColorMatch hasSameColor,
                                 InstanceGroupSceneCheck check) noexcept {
    // RGBA16Float다. 알파는 견주지 않는다.
    constexpr usize Channels = 4;
    constexpr double ColorTolerance = 0.01;
    constexpr usize VisiblePixels = PixelCount / 100;
    bool isPresent = constants.present && values.present &&
                     constants.frames.Size() == PrimitiveDataSceneFrames &&
                     values.frames.Size() == PrimitiveDataSceneFrames;
    for (uint32 step = 0; isPresent && step < PrimitiveDataSceneFrames; ++step) {
        constexpr usize Bytes = PixelCount * Channels * sizeof(uint16);
        isPresent = constants.frames[step].sceneColor.Size() == Bytes &&
                    values.frames[step].sceneColor.Size() == Bytes;
    }

    check(isPresent, "the scene ray runs read back every frame");
    if (!isPresent) {
        return;
    }

    for (uint32 step = 0; step < PrimitiveDataSceneFrames; ++step) {
        const InstanceGroupSceneReadback::Frame& left = constants.frames[step];
        const InstanceGroupSceneReadback::Frame& right = values.frames[step];
        SceneImageDifference color;
        for (usize index = 0; index < PixelCount * Channels; ++index) {
            if (index % Channels != Channels - 1) {
                color.Add(SceneHalfAt(left.sceneColor, index), SceneHalfAt(right.sceneColor, index),
                          ColorTolerance);
            }
        }

        printf(
            "    %s rays frame %u: surface color %llu beyond tolerance (largest %.4f), %u and %u "
            "instances\n",
            name, step + 1, static_cast<unsigned long long>(color.beyond), color.largest,
            left.rayInstances, right.rayInstances);
        check(right.rayInstances != 0 && left.rayInstances == right.rayInstances,
              "the scene ray runs hold the same instances");
        if (hasSameColor(step)) {
            check(static_cast<double>(color.beyond) <=
                      static_cast<double>(PixelCount * (Channels - 1)) * SceneImageEdgeFraction,
                  "scene rays see the same surface color as constants");
        } else {
            check(color.beyond > VisiblePixels, "scene rays see another color when it changes");
        }
    }
}

} // namespace sandbox
