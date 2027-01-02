#include "MaterialSceneCollections.h"

#include "MaterialSceneVolumetricCloud.h"
#include "SceneImageDifference.h"

#include <Base/Guid.h>
#include <MaterialSchema/MaterialCollectionEntry.h>
#include <stdio.h>

// 장면 PC(파라미터 컬렉션 — Docs/Design/MaterialSystem 9.9절)다.
namespace sandbox {

namespace {

using namespace rocks;

// 컬렉션 파라미터의 id다(TestContent/Sources/Collections/make_collections.py).
constexpr Guid TintParameter{0x9c40, 0x0001000000000003ull};
constexpr Guid LiftParameter{0x9c40, 0x0002000000000002ull};

constexpr uint32 LastStep = PrimitiveDataSceneFrames - 1;

// PrimitiveDataSceneColorStep에 보내는 다른 색이다.
constexpr float OtherSurfaceTint[3] = {0.1f, 0.3f, 0.8f};
constexpr float OtherVolumeTint[3] = {0.1f, 0.2f, 0.9f};
constexpr float OtherLightTint[3] = {1.0f, 1.0f, 1.0f};
constexpr float OtherPostTint[3] = {1.0f, 0.1f, 0.1f};
// M_LightFunctionConstant의 색과 M_PostScale의 배율이다.
constexpr float LightTint[3] = {0.25f, 0.25f, 0.25f};
constexpr float PostTint[3] = {0.5f, 0.5f, 0.5f};

constexpr usize PixelCount =
    static_cast<usize>(InstanceGroupSceneSize.x) * static_cast<usize>(InstanceGroupSceneSize.y);

// 물체가 컬렉션을 읽는 부분이다. 나머지는 물체를 상수로 그린다.
bool DrawsCollectionObjects(CollectionScenePart part) noexcept {
    return part <= CollectionScenePart::Rays;
}

// 그림이 앞 프레임의 이력을 섞는 부분이다. 볼륨의 값(albedo, 소광 계수)을 읽는다.
bool BlendsHistory(CollectionScenePart part) noexcept {
    return part == CollectionScenePart::Volume || part == CollectionScenePart::Fog ||
           part == CollectionScenePart::Cloud;
}

// 기본값부터 그리는 부분이다. 정점 셰이더가 높이를 읽는다.
bool ReadsDefaults(CollectionScenePart part) noexcept {
    return DrawsCollectionObjects(part) && !BlendsHistory(part);
}

// 정점 변위가 velocity를 쓸 수 있는 부분이다.
bool DrawsOffsetVelocity(CollectionScenePart part) noexcept {
    return part == CollectionScenePart::Meshes || part == CollectionScenePart::Polyte;
}

PrimitiveDataScenePart ObjectsOf(CollectionScenePart part) noexcept {
    switch (part) {
    case CollectionScenePart::Polyte:
        return PrimitiveDataScenePart::Polyte;
    case CollectionScenePart::Terrain:
        return PrimitiveDataScenePart::Terrain;
    case CollectionScenePart::Volume:
        return PrimitiveDataScenePart::Volume;
    case CollectionScenePart::Fog:
        return PrimitiveDataScenePart::Fog;
    case CollectionScenePart::Rays:
        return PrimitiveDataScenePart::Rays;
    default:
        return PrimitiveDataScenePart::Meshes;
    }
}

// 기준 머티리얼이 상수로 적은 색이다.
const float (&ReferenceTintOf(CollectionScenePart part) noexcept)[3] {
    switch (part) {
    case CollectionScenePart::LightFunction:
        return LightTint;
    case CollectionScenePart::PostProcess:
        return PostTint;
    default:
        return BlendsHistory(part) ? PrimitiveDataSceneAlbedo : PrimitiveDataSceneTint;
    }
}

const float (&OtherTintOf(CollectionScenePart part) noexcept)[3] {
    switch (part) {
    case CollectionScenePart::LightFunction:
        return OtherLightTint;
    case CollectionScenePart::PostProcess:
        return OtherPostTint;
    default:
        return BlendsHistory(part) ? OtherVolumeTint : OtherSurfaceTint;
    }
}

bool IsReferenceColorStep(uint32 step) noexcept {
    return step != PrimitiveDataSceneColorStep;
}

// 파라미터의 자리다. 없으면 null이다.
const material::MaterialCollectionEntry* FindEntry(const TestParameterCollection& collection,
                                                   const Guid& parameter) noexcept {
    for (const material::MaterialCollectionEntry& entry : collection.entries) {
        if (entry.parameterId == parameter) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

const char* CollectionScenePartName(CollectionScenePart part) noexcept {
    static constexpr const char* Names[CollectionSceneParts] = {
        "meshes", "Polyte", "terrain",        "volume",      "fog",
        "rays",   "cloud",  "light function", "post process"};
    return Names[static_cast<uint32>(part)];
}

bool FindCollectionSceneCollections(const TestParameterCollections& all,
                                    CollectionSceneCollections& out) noexcept {
    out.tint = all.FindByParameter(TintParameter);
    out.motion = all.FindByParameter(LiftParameter);
    if (out.tint == nullptr || out.motion == nullptr) {
        return false;
    }

    const material::MaterialCollectionEntry& tint = *FindEntry(*out.tint, TintParameter);
    const material::MaterialCollectionEntry& lift = *FindEntry(*out.motion, LiftParameter);
    return tint.component == material::MaterialCollectionWholeVector &&
           tint.vector < out.tint->values.Size() && lift.component < 4 &&
           lift.vector < out.motion->values.Size() && out.tint != out.motion;
}

CollectionSceneChanges::CollectionSceneChanges(Allocator& allocator) noexcept
    : objects_(allocator), tint_(allocator), motion_(allocator) {
}

bool CollectionSceneChanges::Build(CollectionScenePart part, CollectionSceneMode mode, uint32 step,
                                   const PrimitiveDataSceneMaterials& materials,
                                   const PrimitiveDataSceneAssets& assets,
                                   const CollectionSceneCollections& collections) noexcept {
    const bool readsCollections = mode == CollectionSceneMode::Collections;
    PrimitiveDataSceneAssets objectAssets = assets;
    if (part == CollectionScenePart::Cloud) {
        // 벽이 하늘을 가리지 않게 한다.
        objectAssets.plane = render::RenderMeshId{};
        if (step == 0) {
            cloud_ = VolumetricCloudSceneCloud();
            cloud_.material = readsCollections ? materials.volume : materials.volumeReference;
            addsCloud_ = true;
        }
    }

    const PrimitiveDataSceneMode objectMode = readsCollections && DrawsCollectionObjects(part)
                                                  ? PrimitiveDataSceneMode::Collections
                                                  : PrimitiveDataSceneMode::Constants;
    if (!objects_.Build(ObjectsOf(part), objectMode, step, materials, objectAssets)) {
        return false;
    }

    if (!readsCollections) {
        return true;
    }

    const bool sendsReference = ReadsDefaults(part)
                                    ? step == LastStep
                                    : step == 0 || (step == LastStep && !BlendsHistory(part));
    if (step == PrimitiveDataSceneColorStep) {
        return SendTint(*collections.tint, OtherTintOf(part));
    }

    if (sendsReference && !SendTint(*collections.tint, ReferenceTintOf(part))) {
        return false;
    }

    if (ReadsDefaults(part)) {
        return step != PrimitiveDataSceneLiftStep ||
               SendLift(*collections.motion, PrimitiveDataSceneSecondLift);
    }

    return step != 0 || SendLift(*collections.motion, PrimitiveDataSceneExtinction);
}

bool CollectionSceneChanges::SendTint(const TestParameterCollection& collection,
                                      const float (&tint)[3]) noexcept {
    if (!tint_.TryAppend(collection.values.View())) {
        return false;
    }

    tint_[FindEntry(collection, TintParameter)->vector] = Vec4(tint[0], tint[1], tint[2], 1.0f);
    AddUpdate(collection, tint_);
    return true;
}

bool CollectionSceneChanges::SendLift(const TestParameterCollection& collection,
                                      float lift) noexcept {
    if (!motion_.TryAppend(collection.values.View())) {
        return false;
    }

    const material::MaterialCollectionEntry& entry = *FindEntry(collection, LiftParameter);
    Vec4& value = motion_[entry.vector];
    float* const components[] = {&value.x, &value.y, &value.z, &value.w};
    *components[entry.component] = lift;
    AddUpdate(collection, motion_);
    return true;
}

void CollectionSceneChanges::AddUpdate(const TestParameterCollection& collection,
                                       const Array<Vec4>& values) noexcept {
    updates_[updateCount_++] =
        render::RenderParameterCollectionUpdate{collection.asset, collection.layout, values.View()};
}

void CollectionSceneChanges::AppendTo(render::SceneChangeList& changes) const noexcept {
    objects_.AppendTo(changes);
    changes.parameterCollectionUpdates =
        Span<const render::RenderParameterCollectionUpdate>(updates_, updateCount_);
    if (addsCloud_) {
        changes.volumetricCloudChanged = true;
        changes.volumetricCloud = cloud_;
    }
}

void CheckCollectionScene(CollectionScenePart part, const InstanceGroupSceneReadback& constants,
                          const InstanceGroupSceneReadback& collections,
                          InstanceGroupSceneCheck check) noexcept {
    const char* name = CollectionScenePartName(part);
    if (part == CollectionScenePart::Rays) {
        CheckPrimitiveDataSceneRays("scene PC", constants, collections, &IsReferenceColorStep,
                                    check);
        return;
    }

    const bool isPresent = constants.present && collections.present &&
                           constants.frames.Size() == PrimitiveDataSceneFrames &&
                           collections.frames.Size() == PrimitiveDataSceneFrames;
    check(isPresent, "scene PC runs read back every frame");
    if (!isPresent) {
        return;
    }

    const double pixels = static_cast<double>(PixelCount);
    const double edgePixels = pixels * SceneImageEdgeFraction;
    constexpr usize VisiblePixels = PixelCount / 100;
    for (uint32 step = 0; step < PrimitiveDataSceneFrames; ++step) {
        const InstanceGroupSceneReadback::Frame& left = constants.frames[step];
        const InstanceGroupSceneReadback::Frame& right = collections.frames[step];
        const bool isSized =
            left.display.Size() == PixelCount * 4 && right.display.Size() == PixelCount * 4 &&
            left.side.Size() == right.side.Size() && left.depth.Size() == PixelCount &&
            right.depth.Size() == PixelCount && left.velocity.Size() == right.velocity.Size() &&
            !left.atlas.IsEmpty() && left.atlas.Size() == right.atlas.Size();
        check(isSized, "scene PC outputs have the same size in both runs");
        if (!isSized) {
            return;
        }

        const uint32 polyteCount = part == CollectionScenePart::Polyte ? 1u : 0u;
        check(left.polyteInstances == polyteCount && right.polyteInstances == polyteCount,
              "scene PC draws Polyte only in its Polyte part");
        const SceneImageDifference display = CompareSceneDisplay(left.display, right.display);
        const SceneImageDifference side = CompareSceneDisplay(left.side, right.side);
        const SceneImageDifference depth = CompareSceneDepth(left.depth, right.depth);
        const SceneImageDifference atlas = CompareSceneShadowAtlas(left.atlas, right.atlas);
        const usize moving = CountMovingVelocity(right.velocity);
        printf("    scene PC %s frame %u: display %llu (largest %.0f), side view %llu (largest "
               "%.0f), depth %llu (largest %.7f), shadow atlas %llu (largest %.0f) beyond "
               "tolerance, moving pixels %llu, shadow views redrawn %u and %u, reused %u and %u\n",
               name, step + 1, static_cast<unsigned long long>(display.beyond), display.largest,
               static_cast<unsigned long long>(side.beyond), side.largest,
               static_cast<unsigned long long>(depth.beyond), depth.largest,
               static_cast<unsigned long long>(atlas.beyond), atlas.largest,
               static_cast<unsigned long long>(moving), left.shadowRefreshes, right.shadowRefreshes,
               left.shadowReuses, right.shadowReuses);
        // 이력을 섞는 부분은 바꾼 색이 한 프레임 더 쌓인 마지막 프레임에서 다른지 본다.
        const bool hasSameColor =
            BlendsHistory(part) ? step < PrimitiveDataSceneColorStep : IsReferenceColorStep(step);
        if (hasSameColor) {
            check(display.beyond <= 4.0 * edgePixels && side.beyond <= 4.0 * edgePixels,
                  "scene PC parameter collections draw the same picture as constants");
        } else if (!BlendsHistory(part) || step == LastStep) {
            check(display.beyond > VisiblePixels,
                  "scene PC a changed collection color draws another picture in that frame");
        }

        check(depth.beyond <= edgePixels,
              "scene PC parameter collections write the same depth as moved objects");
        check(atlas.beyond <= static_cast<double>(left.atlas.Size() / 2) * SceneImageEdgeFraction,
              "scene PC parameter collections cast the same shadows as moved objects");
        // 마지막 프레임은 카메라가 움직인다.
        check(!DrawsOffsetVelocity(part) || step == LastStep || moving <= edgePixels,
              "scene PC an offset read from a collection writes no motion");
    }

    if (!ReadsDefaults(part)) {
        return;
    }

    // 높이가 바뀐 프레임에 깊이와 그림자가 정말 바뀌어야 위의 대조가 뜻이 있다.
    const InstanceGroupSceneReadback::Frame& still =
        collections.frames[PrimitiveDataSceneLiftStep - 1];
    const InstanceGroupSceneReadback::Frame& lifted =
        collections.frames[PrimitiveDataSceneLiftStep];
    check(CountPixelsBeforeWall(still.depth) > VisiblePixels, "scene PC objects are visible");
    check(CompareSceneDepth(still.depth, lifted.depth).beyond != 0 &&
              CompareSceneShadowAtlas(still.atlas, lifted.atlas).beyond != 0,
          "scene PC a changed offset moves the objects and their shadows");
}

} // namespace sandbox
