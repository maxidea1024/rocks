#include <Renderer/RadiaScene.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RadiaMeshCardTable.h>
#include <Renderer/InstanceChunk.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>

#include "PowerOfTwo.h"

// 장면 카드다(Docs/Design/Renderer 37.5f절, UE LumenSceneRendering.cpp:434·686과
// LumenMeshCards.cpp:995).
namespace rocks::render {

struct RadiaScene::FrameValues {
    // 카드를 두는 가장 먼 거리와 해상도 배율이다.
    double maxDistance = 0.0;
    double densityScale = 0.0;
    uint32 minResolution = 1;
    uint32 maxResolution = 1;
    uint32 captures = 0;
};

namespace {

constexpr uint32 RadiaMaxCards = 1u << 24;
// RenderScene::MaterialStamp가 갖지 않는 값이다.
constexpr uint64 StaleMaterialStamp = NumericLimits<uint64>::Max();
// 축이 직각인지와 배율이 같은지 보는 오차, 축 배율의 하한이다.
constexpr double RadiaAxisTolerance = 1.0e-4;
constexpr double RadiaMinAxisScale = 1.0e-4;
// 발광 광원은 이만큼 작은 넓이까지 넣는다.
constexpr double RadiaEmissiveAreaScale = 0.2;
constexpr double RadiaFastCameraDensityScale = 0.2;
constexpr float RadiaMinCardDepth = 1.0f;
// 카드 해상도를 정하는 가장 가까운 거리(cm)다.
constexpr double RadiaMinCardDistance = 100.0;
// 요청의 거리 구간이 시작하는 거리와, 이미 보이는 카드를 멀게 치는 거리(cm)다.
constexpr double RadiaNearRequestDistance = 1000.0;
constexpr double RadiaResizeDistance = 2500.0;

Vec3d AxisLengths(const Mat4d& matrix) noexcept {
    return Vec3d(matrix.GetScaledAxis(0).Length(), matrix.GetScaledAxis(1).Length(),
                 matrix.GetScaledAxis(2).Length());
}

bool HasPerpendicularAxes(const Mat4d& matrix, const Vec3d& scale) noexcept {
    if (scale.MinComponent() < RadiaMinAxisScale) {
        return false;
    }

    const Vec3d x = matrix.GetScaledAxis(0) * (1.0 / scale.x);
    const Vec3d y = matrix.GetScaledAxis(1) * (1.0 / scale.y);
    const Vec3d z = matrix.GetScaledAxis(2) * (1.0 / scale.z);
    return math::Abs(Dot(x, y)) < RadiaAxisTolerance && math::Abs(Dot(y, z)) < RadiaAxisTolerance &&
           math::Abs(Dot(z, x)) < RadiaAxisTolerance;
}

bool IsSameScale(const Vec3d& a, const Vec3d& b) noexcept {
    const auto same = [](double left, double right) noexcept {
        return math::Abs(left - right) <= RadiaAxisTolerance * math::Max(left, right);
    };
    return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z);
}

double MinCardArea(float minCardSize, bool emissive) noexcept {
    return math::Square(static_cast<double>(minCardSize)) *
           (emissive ? RadiaEmissiveAreaScale : 1.0);
}

double LargestFaceArea(const RadiaMeshCardSet& set, const Vec3d& scale) noexcept {
    const Vec3d size = Vec3d(set.boundsMax - set.boundsMin) * scale;
    return math::Max(math::Max(size.x * size.y, size.y * size.z), size.z * size.x);
}

// 배율을 적용한 카드 축마다의 반 크기다.
Vec3d ScaledCardExtent(const RenderMeshCard& card, const Vec3d& scale) noexcept {
    const RenderMeshCardAxes axes = RenderMeshCardAxesOf(card.direction);
    return Vec3d(static_cast<double>(card.halfExtent.x) * scale[axes.x],
                 static_cast<double>(card.halfExtent.y) * scale[axes.y],
                 static_cast<double>(card.halfExtent.z) * scale[axes.z]);
}

bool IsCardLargeEnough(const Vec3d& halfExtent, double minArea) noexcept {
    return 4.0 * halfExtent.x * halfExtent.y > minArea;
}

double DistanceSquaredToBox(const Vec3d& point, const Vec3d& center,
                            const Vec3d& halfExtent) noexcept {
    const Vec3d offset = point - center;
    const Vec3d outside(math::Max(math::Abs(offset.x) - halfExtent.x, 0.0),
                        math::Max(math::Abs(offset.y) - halfExtent.y, 0.0),
                        math::Max(math::Abs(offset.z) - halfExtent.z, 0.0));
    return outside.LengthSquared();
}

// view에서 상자까지의 가장 가까운 거리의 제곱이다. view가 없으면 가장 큰 값이다.
double DistanceSquaredToViews(Span<const RadiaSceneView> views, const Box<double>& box) noexcept {
    double distanceSquared = NumericLimits<double>::Max();
    const Vec3d center = box.Center();
    const Vec3d halfExtent = box.HalfExtents();
    for (const RadiaSceneView& view : views) {
        distanceSquared =
            math::Min(distanceSquared, DistanceSquaredToBox(view.origin, center, halfExtent));
    }

    return distanceSquared;
}

Box<double> BoxOf(const BoxSphereBounds<double>& bounds) noexcept {
    return Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
}

// 머티리얼이 읽을 수 있는 인스턴스 값의 해시(FNV-1a)다. 낱개 행은 0이다.
uint64 InstanceValuesOf(const RenderScene& scene, const SceneInstance& instance) noexcept {
    constexpr uint64 HashOffset = 0xCBF2'9CE4'8422'2325ull;
    constexpr uint64 HashPrime = 0x0000'0100'0000'01B3ull;
    const RenderInstanceGroup* group = scene.InstanceGroup(instance.row);
    if (group == nullptr) {
        return 0;
    }

    uint64 hash = (HashOffset ^ group->Generation(instance.slot)) * HashPrime;
    hash = (hash ^ platform::BitCast<uint32>(group->Random(instance.slot))) * HashPrime;
    for (const float value : group->CustomData(instance.slot)) {
        hash = (hash ^ platform::BitCast<uint32>(value)) * HashPrime;
    }

    return hash;
}

constexpr uint32 SignedAxis(uint32 axis, bool positive) noexcept {
    return axis * 2 + (positive ? 1u : 0u);
}

Vec3d SignedWorldAxis(const RadiaMeshCards& owner, uint32 signedAxis) noexcept {
    const Vec3d& axis = owner.axes[signedAxis / 2];
    return (signedAxis & 1u) != 0 ? axis : -axis;
}

void SetTransform(RadiaMeshCards& placed, const Mat4d& localToWorld, const Vec3d& scale) noexcept {
    placed.origin = localToWorld.GetTranslation();
    placed.scale = scale;
    placed.axes[0] = localToWorld.GetScaledAxis(0) * (1.0 / scale.x);
    placed.axes[1] = localToWorld.GetScaledAxis(1) * (1.0 / scale.y);
    placed.axes[2] = localToWorld.GetScaledAxis(2) * (1.0 / scale.z);
}

// 카드 공간의 값을 쓴다. world 값은 TransformCards가 쓴다.
void WriteLocalCard(const RenderMeshCard& source, const RadiaMeshCards& owner,
                    RadiaCard& out) noexcept {
    const RenderMeshCardAxes axes = RenderMeshCardAxesOf(source.direction);
    const Vec3d halfExtent = ScaledCardExtent(source, owner.scale);
    out.direction = source.direction;
    out.center = Vec3(Vec3d(source.center) * owner.scale);
    out.halfExtent = Vec3(halfExtent);
    out.halfExtent.z = math::Max(out.halfExtent.z, RadiaMinCardDepth);
    // x = cross(z, y)다. 뒤집힌 변환은 외적의 방향을 바꾼다.
    const bool facesPositive = (source.direction & 1u) != 0;
    const bool crossPositive = (axes.z + 1) % 3 == axes.y;
    out.localAxisX = SignedAxis(axes.x, (facesPositive == crossPositive) != owner.mirrored);
    out.localAxisY = SignedAxis(axes.y, true);
    out.localAxisZ = SignedAxis(axes.z, facesPositive);
}

// 지형의 카드다: 위에서 내려다보고, 상자를 world로 margin(cm)만큼 넓혀 표면이 카드의 앞면에 붙지
// 않게 한다.
RenderMeshCard TerrainCardOf(const RadiaTerrain& terrain, const Vec3d& scale,
                             double margin) noexcept {
    RenderMeshCard card;
    card.center = Vec3(terrain.localBounds.center);
    card.halfExtent = Vec3(terrain.localBounds.extent +
                           Vec3d(margin / scale.x, margin / scale.y, margin / scale.z));
    card.direction = SignedAxis(2, true);
    return card;
}

// 지형이 카드를 받을 만큼 큰가다. 넓히기 전의 크기로 잰다: margin만으로 상한을 넘기는 작은 지형은
// 받지 않는다.
bool IsTerrainLargeEnough(const RadiaTerrain& terrain, const Vec3d& scale,
                          double minArea) noexcept {
    return IsCardLargeEnough(ScaledCardExtent(TerrainCardOf(terrain, scale, 0.0), scale), minArea);
}

RadiaCaptureBudget BudgetOf(const RadiaSettings& settings, uint32 captures,
                            uint32 capturePages) noexcept {
    RadiaCaptureBudget budget;
    budget.captures = captures;
    budget.keepUnusedFrames = math::Max(settings.keepUnusedFrames, 1u);
    // 되먹임이 타일의 모든 픽셀을 한 번씩 지나는 프레임 수다.
    if (const uint32 side = RadiaFeedbackTileSizeOf(settings); side != 0) {
        budget.reuseUnusedFrames = side * side;
    }

    const double fraction = math::Clamp(static_cast<double>(settings.refreshFraction), 0.0, 1.0);
    budget.refreshPages = 0;
    if (fraction > 0.0 && captures > 0) {
        // 적어도 물리 페이지 하나는 다시 찍는다.
        constexpr double PageTexels =
            static_cast<double>(RadiaPhysicalPageSize) * RadiaPhysicalPageSize;
        budget.refreshPages = static_cast<uint32>(math::Max(captures * fraction, 1.0));
        budget.refreshTexels = static_cast<uint64>(math::Max(
            math::Square(static_cast<double>(capturePages)) * PageTexels * fraction, PageTexels));
    }

    return budget;
}

} // namespace

bool IsRadiaRow(const RenderScene& scene, uint32 row) noexcept {
    const uint32 flags = scene.Flags(row);
    const RenderInstanceKind kind = scene.Kind(row);
    return (kind == RenderInstanceKind::StaticMesh ||
            kind == RenderInstanceKind::InstancedStaticMesh) &&
           (flags & (RenderInstanceNoDynamicIndirect | RenderInstanceNoDistanceField |
                     RenderInstancePolyteOnly)) == 0 &&
           (flags & (RenderInstanceVisible | RenderInstanceIndirectWhileHidden)) != 0 &&
           scene.HasDistanceFieldMaterials(row);
}

RadiaScene::RadiaScene(Allocator& allocator) noexcept
    : groups_(allocator), groupOf_(allocator), groupOfTerrain_(allocator),
      candidateRows_(allocator), isRowListed_(allocator), meshCards_(allocator), cards_(allocator),
      cardRanges_(allocator, RadiaMaxCards), cache_(allocator), dirtyMeshCards_(allocator),
      placements_(allocator), removals_(allocator), levelRequests_(allocator), requests_(allocator),
      localViews_(allocator), feedback_(allocator), feedbackPages_(allocator),
      allocator_(&allocator) {
}

void RadiaScene::Clear() noexcept {
    // 0페이지는 할당하지 않는다.
    (void)cache_.Reset(0, 0);
    groups_.Clear();
    groupOf_.Clear();
    groupOfTerrain_.Clear();
    candidateRows_.Clear();
    isRowListed_.Clear();
    meshCards_.Clear();
    cards_.Clear();
    cardRanges_ = ElementRangeAllocator(*allocator_, RadiaMaxCards);
    dirtyMeshCards_.Clear();
    ++resetCount_;
    synced_ = false;
}

Result<void> RadiaScene::SetFeedback(Span<const uint8> board) noexcept {
    feedback_.Clear();
    return feedback_.TryAppend(board);
}

void RadiaScene::MarkUploaded() noexcept {
    dirtyMeshCards_.Clear();
    cache_.DirtyCards().Clear();
    cache_.DirtyPages().Clear();
}

Result<void> RadiaScene::Update(const RenderScene& scene, const RadiaMeshCardTable& meshes,
                                const RadiaSceneInput& input) noexcept {
    const bool follows =
        synced_ && scene.ApplyCount() == appliedCount_ + 1 &&
        input.settings.minCardSize == minCardSize_ &&
        input.settings.terrainMargin == terrainMargin_ &&
        input.settings.cachedExposure == cachedExposure_ && input.settings.dilation == dilation_ &&
        cache_.AtlasPages() == RadiaAtlasPagesOf(input.settings, input.resolution) &&
        !input.settings.recaptureEveryFrame;
    if (!follows) {
        Clear();
    }

    synced_ = follows;
    Result<void> refreshed = Refresh(scene, meshes, input);
    feedback_.Clear();
    if (!refreshed) {
        Clear();
        return refreshed;
    }

    appliedCount_ = scene.ApplyCount();
    minCardSize_ = input.settings.minCardSize;
    terrainMargin_ = input.settings.terrainMargin;
    cachedExposure_ = input.settings.cachedExposure;
    dilation_ = input.settings.dilation;
    synced_ = true;
    return Result<void>::Success();
}

Result<void> RadiaScene::Refresh(const RenderScene& scene, const RadiaMeshCardTable& meshes,
                                 const RadiaSceneInput& input) noexcept {
    const RadiaSettings& settings = input.settings;
    const uint32 atlasPages = RadiaAtlasPagesOf(settings, input.resolution);
    const uint32 capturePages = RadiaCapturePagesOf(settings, input.resolution);
    if (cache_.AtlasPages() != atlasPages) {
        if (auto reset = cache_.Reset(atlasPages, capturePages); !reset) {
            return reset;
        }
    } else if (cache_.CapturePages() != capturePages) {
        if (auto resized = cache_.ResizeCaptureAtlas(capturePages); !resized) {
            return resized;
        }
    }

    if (auto grown = isRowListed_.TryEnsureCapacity(scene.RowCount()); !grown) {
        return grown;
    }

    while (isRowListed_.Size() < scene.RowCount()) {
        (void)isRowListed_.TryPushBack(uint8{0});
    }

    if (synced_) {
        for (const uint32 row : scene.RemovedRows()) {
            if (auto removed = RemoveRow(row); !removed) {
                return removed;
            }
        }

        for (const uint32 row : scene.DirtyRows()) {
            if (scene.IsRowAlive(row)) {
                if (auto updated = UpdateRow(row, scene, meshes, settings.minCardSize); !updated) {
                    return updated;
                }
            }
        }
    } else {
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            if (scene.IsRowAlive(row)) {
                if (auto updated = UpdateRow(row, scene, meshes, settings.minCardSize); !updated) {
                    return updated;
                }
            }
        }
    }

    if (auto updated = UpdateTerrains(input); !updated) {
        return updated;
    }

    requests_.Clear();
    RadiaCaptureBudget budget;
    if (settings.freeze) {
        budget.captures = 0;
        budget.refreshPages = 0;
        budget.keepUnusedFrames = NumericLimits<uint32>::Max();
    } else {
        FrameValues values;
        values.captures = settings.recaptureEveryFrame ? NumericLimits<uint32>::Max()
                          : settings.fastCamera        ? settings.capturesPerFrame * 2
                                                       : settings.capturesPerFrame;
        values.maxResolution = RadiaMaxCardResolutionOf(settings, input.resolution);
        values.densityScale = static_cast<double>(settings.texelDensityScale) * input.resolution *
                              (settings.fastCamera ? RadiaFastCameraDensityScale : 1.0);
        float detail = 0.0f;
        bool orthographic = false;
        for (const RadiaSceneView& view : input.views) {
            values.maxDistance = math::Max(values.maxDistance, view.maxDistance);
            detail = math::Max(detail, view.detail);
            orthographic = orthographic || view.orthographic;
        }

        const float wanted = orthographic && settings.orthographicMinResolution != 0
                                 ? static_cast<float>(settings.orthographicMinResolution)
                                 : static_cast<float>(settings.minResolution) /
                                       math::Clamp(detail, 0.125f, 8.0f) * input.resolution;
        values.minResolution = static_cast<uint32>(math::Clamp(wanted + 0.5f, 1.0f, 1024.0f));
        if (!input.views.IsEmpty()) {
            if (auto culled = CullGroups(scene, meshes, input, values); !culled) {
                return culled;
            }

            if (auto selected = SelectLevels(input, values); !selected) {
                return selected;
            }
        }

        budget = BudgetOf(settings, values.captures, capturePages);
    }

    if (auto processed = cache_.Process(input.frame, requests_.View(), budget); !processed) {
        return processed;
    }

    if (auto built = dirtyMeshCards_.BuildRanges(meshCards_.SlotCount()); !built) {
        return built;
    }

    if (auto built = cache_.DirtyCards().BuildRanges(cardRanges_.Size()); !built) {
        return built;
    }

    return cache_.DirtyPages().BuildRanges(cache_.PageCount());
}

Result<void> RadiaScene::UpdateRow(uint32 row, const RenderScene& scene,
                                   const RadiaMeshCardTable& meshes, float minCardSize) noexcept {
    const RadiaMeshCardSet* set =
        IsRadiaRow(scene, row) ? meshes.Find(scene.Mesh(row).slot.index) : nullptr;
    if (set == nullptr) {
        return RemoveRow(row);
    }

    const RenderInstanceGroup* group = scene.InstanceGroup(row);
    // 처음 보는 행은 바뀐 자리 목록에 없는 인스턴스도 넣어야 한다.
    const bool isNew = groupOf_.SlotCount(row) == 0;
    if (auto opened = groupOf_.Open(row, group != nullptr ? group->SlotCount() : 1); !opened) {
        return opened;
    }

    if (!isRowListed_[row]) {
        if (auto pushed = candidateRows_.TryPushBack(row); !pushed) {
            return pushed;
        }

        isRowListed_[row] = 1;
    }

    if (group == nullptr) {
        return UpdateInstance(SceneInstance{row, 0}, *set, scene, minCardSize);
    }

    const auto updateSlot = [&](uint32 slot) noexcept {
        const SceneInstance instance{row, slot};
        return group->IsOccupied(slot) ? UpdateInstance(instance, *set, scene, minCardSize)
                                       : RemoveInstance(instance);
    };
    const uint64 frame = scene.LastFrame();
    if (isNew || !synced_ || group->AllChanged(frame)) {
        // 자리 수가 줄었을 수 있다. 연 자리를 모두 본다.
        for (uint32 slot = 0; slot < groupOf_.SlotCount(row); ++slot) {
            if (auto updated = updateSlot(slot); !updated) {
                return updated;
            }
        }

        return Result<void>::Success();
    }

    for (const uint32 slot : group->ChangedSlots(frame)) {
        if (auto updated = updateSlot(slot); !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

Result<void> RadiaScene::UpdateInstance(const SceneInstance& instance, const RadiaMeshCardSet& set,
                                        const RenderScene& scene, float minCardSize) noexcept {
    const uint32 row = instance.row;
    const uint32 meshIndex = scene.Mesh(row).slot.index;
    const Mat4d localToWorld = SceneInstanceToWorld(scene, instance);
    const Vec3d scale = AxisLengths(localToWorld);
    const bool emissive = (scene.Flags(row) & RenderInstanceEmissiveLightSource) != 0;
    if (LargestFaceArea(set, scale) <= MinCardArea(minCardSize, emissive)) {
        return RemoveInstance(instance);
    }

    uint32 index = groupOf_.Get(instance);
    if (index != NoGroup && groups_[index].meshIndex != meshIndex) {
        if (auto removed = RemoveGroup(index); !removed) {
            return removed;
        }

        index = NoGroup;
    }

    if (index == NoGroup) {
        index = CandidateCount();
        Group added;
        added.instance = instance;
        added.meshIndex = meshIndex;
        if (auto pushed = groups_.TryPushBack(added); !pushed) {
            return pushed;
        }

        groupOf_.Set(instance, index);
    }

    Group& group = groups_[index];
    const BoxSphereBounds<double> bounds = SceneInstanceWorldBounds(scene, instance);
    group.bounds.min = bounds.origin - bounds.boxExtent;
    group.bounds.max = bounds.origin + bounds.boxExtent;
    group.largestHalfExtent = bounds.boxExtent.MaxComponent();
    group.placeable = true;
    group.emissive = emissive;
    if (group.meshCards == NoRadiaMeshCards) {
        return Result<void>::Success();
    }

    RadiaMeshCards& placed = meshCards_[group.meshCards];
    if (!HasPerpendicularAxes(localToWorld, scale) || !IsSameScale(placed.scale, scale) ||
        placed.mirrored != IsSceneInstanceMirrored(scene, instance) ||
        placed.emissive != emissive) {
        // 단계와 넓이 판정이 달라진다. 카드를 다시 놓는다.
        return RemoveMeshCards(index);
    }

    if (const uint64 values = InstanceValuesOf(scene, instance); placed.instanceValues != values) {
        // 다음 CollectRemovals가 머티리얼이 바뀐 것과 같이 다시 찍게 한다.
        placed.instanceValues = values;
        placed.materialStamp = StaleMaterialStamp;
    }

    SetTransform(placed, localToWorld, placed.scale);
    return TransformCards(group.meshCards);
}

Result<void> RadiaScene::UpdateTerrains(const RadiaSceneInput& input) noexcept {
    for (Group& group : groups_) {
        group.terrainIndex = NoGroup;
    }

    for (uint32 number = 0; number < input.terrains.Size(); ++number) {
        const RadiaTerrain& terrain = input.terrains[number];
        while (groupOfTerrain_.Size() <= terrain.row) {
            if (auto pushed = groupOfTerrain_.TryPushBack(NoGroup); !pushed) {
                return pushed;
            }
        }

        uint32 index = groupOfTerrain_[terrain.row];
        if (index == NoGroup) {
            index = CandidateCount();
            Group added;
            added.instance = SceneInstance{terrain.row, 0};
            added.terrain = true;
            if (auto pushed = groups_.TryPushBack(added); !pushed) {
                return pushed;
            }

            groupOfTerrain_[terrain.row] = index;
        }

        groups_[index].terrainIndex = number;
        if (auto updated = UpdateTerrain(index, terrain, input.settings); !updated) {
            return updated;
        }
    }

    // 뒤에서부터 보면 빈 자리로 옮겨 온 무리를 이미 보았다.
    for (uint32 index = CandidateCount(); index-- > 0;) {
        if (groups_[index].terrain && groups_[index].terrainIndex == NoGroup) {
            if (auto removed = RemoveGroup(index); !removed) {
                return removed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RadiaScene::UpdateTerrain(uint32 index, const RadiaTerrain& terrain,
                                       const RadiaSettings& settings) noexcept {
    Group& group = groups_[index];
    group.bounds = terrain.bounds;
    group.largestHalfExtent = terrain.bounds.HalfExtents().MaxComponent();
    const Vec3d scale = AxisLengths(terrain.localToWorld);
    // 놓지 못할 지형을 프레임마다 다시 고르지 않는다.
    group.placeable =
        HasPerpendicularAxes(terrain.localToWorld, scale) &&
        IsTerrainLargeEnough(terrain, scale, MinCardArea(settings.minCardSize, group.emissive));
    if (group.meshCards == NoRadiaMeshCards) {
        return Result<void>::Success();
    }

    RadiaMeshCards& placed = meshCards_[group.meshCards];
    const RadiaCard& card = cards_[placed.firstCard];
    bool keeps =
        group.placeable && placed.mirrored == terrain.mirrored && IsSameScale(placed.scale, scale);
    if (keeps) {
        RadiaCard wanted;
        WriteLocalCard(TerrainCardOf(terrain, placed.scale, settings.terrainMargin), placed,
                       wanted);
        keeps = wanted.center == card.center && wanted.halfExtent == card.halfExtent;
    }

    if (!keeps) {
        // 카드의 상자가 달라지면 깊이의 뜻이 바뀐다. 카드를 다시 놓는다.
        return RemoveMeshCards(index);
    }

    placed.terrainGpuRow = terrain.gpuRow;
    placed.terrainCastsShadow = terrain.castShadow;
    const Vec3d origin = placed.origin;
    const Vec3d axes[3] = {placed.axes[0], placed.axes[1], placed.axes[2]};
    SetTransform(placed, terrain.localToWorld, placed.scale);
    const bool moved = placed.origin != origin || placed.axes[0] != axes[0] ||
                       placed.axes[1] != axes[1] || placed.axes[2] != axes[2];
    return moved ? TransformCards(group.meshCards) : Result<void>::Success();
}

bool RadiaScene::CapturesTerrain() const noexcept {
    for (const RadiaCapture& capture : cache_.Captures()) {
        if (meshCards_[cards_[capture.card].meshCards].terrain) {
            return true;
        }
    }

    return false;
}

Result<void> RadiaScene::RemoveInstance(const SceneInstance& instance) noexcept {
    const uint32 group = groupOf_.Get(instance);
    return group != NoGroup ? RemoveGroup(group) : Result<void>::Success();
}

Result<void> RadiaScene::RemoveRow(uint32 row) noexcept {
    for (uint32 slot = 0; slot < groupOf_.SlotCount(row); ++slot) {
        if (auto removed = RemoveInstance(SceneInstance{row, slot}); !removed) {
            return removed;
        }
    }

    groupOf_.Close(row);
    return Result<void>::Success();
}

Result<void> RadiaScene::RemoveGroup(uint32 index) noexcept {
    if (groups_[index].meshCards != NoRadiaMeshCards) {
        if (auto removed = RemoveMeshCards(index); !removed) {
            return removed;
        }
    }

    SetGroupNumber(groups_[index], NoGroup);
    if (index + 1 != groups_.Size()) {
        groups_[index] = groups_.Last();
        SetGroupNumber(groups_[index], index);
    }

    (void)groups_.TryPopBack();
    return Result<void>::Success();
}

bool RadiaScene::IsVisible(const Group& group, double distanceSquared,
                           const FrameValues& values) const noexcept {
    const double resolution = values.densityScale * group.largestHalfExtent /
                                  math::Sqrt(math::Max(distanceSquared, 1.0)) +
                              0.01;
    const double minResolution = group.emissive ? 1.0 : values.minResolution;
    return distanceSquared <= math::Square(values.maxDistance) && resolution >= minResolution;
}

Result<void> RadiaScene::CollectRemovals(const RenderScene& scene, const RadiaSceneInput& input,
                                         const FrameValues& values) noexcept {
    removals_.Clear();
    for (uint32 index = 0; index < meshCards_.SlotCount(); ++index) {
        if (!meshCards_.IsLive(index)) {
            continue;
        }

        RadiaMeshCards& placed = meshCards_[index];
        const uint32 owner = GroupOf(placed);
        if (!IsVisible(groups_[owner], DistanceSquaredToViews(input.views, groups_[owner].bounds),
                       values)) {
            if (removals_.Size() < input.settings.removesPerFrame) {
                if (auto pushed = removals_.TryPushBack(owner); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        const uint64 stamp = placed.terrain
                                 ? input.terrains[groups_[owner].terrainIndex].contentStamp
                                 : scene.MaterialStamp(placed.instance.row);
        if (placed.materialStamp != stamp) {
            placed.materialStamp = stamp;
            const uint32 stale = input.settings.invalidation ? placed.cardCount : 0;
            for (uint32 card = 0; card < stale; ++card) {
                cache_.Invalidate(placed.firstCard + card);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RadiaScene::CollectPlacements(const RenderScene& scene, const RadiaSceneInput& input,
                                           const FrameValues& values) noexcept {
    placements_.Clear();
    const uint32 placementLimit = values.captures > NumericLimits<uint32>::Max() / 2
                                      ? NumericLimits<uint32>::Max()
                                      : values.captures * 2;
    // 가까운 것만 남긴다. 상한의 두 배가 차면 줄이고, 그 뒤로는 남긴 것보다 먼 것을 넣지 않는다.
    double farthest = NumericLimits<double>::Max();
    const auto keepNearest = [&]() noexcept -> Result<void> {
        algo::Sort(placements_.View(), [](const Placement& a, const Placement& b) noexcept {
            return a.distanceSquared < b.distanceSquared ||
                   (a.distanceSquared == b.distanceSquared && a.group < b.group);
        });
        if (placements_.Size() < placementLimit || placementLimit == 0) {
            return placementLimit == 0 ? placements_.TryResize(0) : Result<void>::Success();
        }

        farthest = placements_[placementLimit - 1].distanceSquared;
        return placements_.TryResize(placementLimit);
    };
    const auto consider = [&](uint32 index) noexcept -> Result<void> {
        const Group& group = groups_[index];
        if (group.meshCards != NoRadiaMeshCards || !group.placeable) {
            return Result<void>::Success();
        }

        const double distanceSquared = DistanceSquaredToViews(input.views, group.bounds);
        if (distanceSquared >= farthest || !IsVisible(group, distanceSquared, values)) {
            return Result<void>::Success();
        }

        if (auto pushed = placements_.TryPushBack(Placement{distanceSquared, index}); !pushed) {
            return pushed;
        }

        return placementLimit <= NumericLimits<uint32>::Max() / 2 &&
                       placements_.Size() >= usize{placementLimit} * 2
                   ? keepNearest()
                   : Result<void>::Success();
    };
    // 이 상자 안에 놓을 후보가 있을 수 있는가다.
    const double maxDistanceSquared = math::Square(values.maxDistance);
    const auto reaches = [&](const Box<double>& bounds) noexcept {
        const double distanceSquared = DistanceSquaredToViews(input.views, bounds);
        return distanceSquared <= maxDistanceSquared && distanceSquared < farthest;
    };
    for (usize at = candidateRows_.Size(); at-- > 0;) {
        const uint32 row = candidateRows_[at];
        if (groupOf_.SlotCount(row) == 0) {
            isRowListed_[row] = 0;
            candidateRows_[at] = candidateRows_.Last();
            (void)candidateRows_.TryPopBack();
            continue;
        }

        // 기다리는 머티리얼이 있으면 빈 카드를 찍지 않도록 미룬다.
        const RenderInstanceGroup* instances = scene.InstanceGroup(row);
        if (scene.HasWaitingSections(row) ||
            (instances != nullptr && !reaches(BoxOf(scene.WorldBounds(row))))) {
            continue;
        }

        if (instances == nullptr) {
            const uint32 index = groupOf_.Get(SceneInstance{row, 0});
            if (auto considered = index != NoGroup ? consider(index) : Result<void>::Success();
                !considered) {
                return considered;
            }

            continue;
        }

        const Vec3d origin = scene.LocalToWorld(row).GetTranslation();
        const Vec3d pad = Vec3d::Splat(scene.WorldOffsetExtent(row));
        for (uint32 chunk = 0; chunk < instances->ChunkCount(); ++chunk) {
            const uint64 occupied = instances->OccupiedMask(chunk);
            const InstanceChunk& box = instances->Chunk(chunk);
            if (occupied == 0 || !reaches(Box<double>{origin + Vec3d(box.relativeMin) - pad,
                                                      origin + Vec3d(box.relativeMax) + pad})) {
                continue;
            }

            for (uint64 left = occupied; left != 0; left &= left - 1) {
                const uint32 slot =
                    chunk * InstanceChunkSlots +
                    static_cast<uint32>(platform::PlatformMath::CountTrailingZeros64(left));
                const uint32 index = groupOf_.Get(SceneInstance{row, slot});
                if (auto considered = index != NoGroup ? consider(index) : Result<void>::Success();
                    !considered) {
                    return considered;
                }
            }
        }
    }

    for (const RadiaTerrain& terrain : input.terrains) {
        const uint32 index = groupOfTerrain_[terrain.row];
        if (auto considered =
                index != NoGroup && !terrain.waiting ? consider(index) : Result<void>::Success();
            !considered) {
            return considered;
        }
    }

    return keepNearest();
}

Result<void> RadiaScene::CullGroups(const RenderScene& scene, const RadiaMeshCardTable& meshes,
                                    const RadiaSceneInput& input,
                                    const FrameValues& values) noexcept {
    if (auto collected = CollectRemovals(scene, input, values); !collected) {
        return collected;
    }

    if (auto collected = CollectPlacements(scene, input, values); !collected) {
        return collected;
    }

    for (const uint32 group : removals_) {
        if (auto removed = RemoveMeshCards(group); !removed) {
            return removed;
        }
    }

    for (const Placement& placement : placements_) {
        if (auto placed = PlaceMeshCards(placement.group, scene, meshes, input); !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> RadiaScene::PlaceMeshCards(uint32 groupIndex, const RenderScene& scene,
                                        const RadiaMeshCardTable& meshes,
                                        const RadiaSceneInput& input) noexcept {
    Group& group = groups_[groupIndex];
    const SceneInstance instance = group.instance;
    const RadiaTerrain* const terrain =
        group.terrain ? &input.terrains[group.terrainIndex] : nullptr;
    const RadiaMeshCardSet* set = terrain == nullptr ? meshes.Find(group.meshIndex) : nullptr;
    const Mat4d localToWorld =
        terrain != nullptr ? terrain->localToWorld : SceneInstanceToWorld(scene, instance);
    const Vec3d scale = AxisLengths(localToWorld);
    const double minArea = MinCardArea(input.settings.minCardSize, group.emissive);
    RenderMeshCard terrainCard;
    Span<const RenderMeshCard> sources;
    if (HasPerpendicularAxes(localToWorld, scale)) {
        if (terrain != nullptr) {
            if (IsTerrainLargeEnough(*terrain, scale, minArea)) {
                terrainCard = TerrainCardOf(*terrain, scale, input.settings.terrainMargin);
                sources = Span<const RenderMeshCard>(&terrainCard, 1);
            }
        } else if (set != nullptr) {
            sources = set->cards.View();
        }
    }

    uint32 count = 0;
    for (const RenderMeshCard& card : sources) {
        count += IsCardLargeEnough(ScaledCardExtent(card, scale), minArea) ? 1u : 0u;
    }

    if (count == 0) {
        group.placeable = false;
        return Result<void>::Success();
    }

    auto first = cardRanges_.Allocate(count);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (cards_.Size() < cardRanges_.Size()) {
        if (auto grown = cards_.TryResize(cardRanges_.Size()); !grown) {
            return grown;
        }
    }

    auto slot = meshCards_.TryAllocate();
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    const uint32 index = slot.Value();
    RadiaMeshCards& placed = meshCards_[index];
    placed.instance = instance;
    placed.meshIndex = group.meshIndex;
    placed.terrain = terrain != nullptr;
    placed.terrainGpuRow = terrain != nullptr ? terrain->gpuRow : 0;
    placed.terrainCastsShadow = terrain != nullptr && terrain->castShadow;
    placed.mirrored =
        terrain != nullptr ? terrain->mirrored : IsSceneInstanceMirrored(scene, instance);
    placed.mostlyTwoSided = set != nullptr && set->mostlyTwoSided;
    placed.emissive = group.emissive;
    placed.firstCard = first.Value();
    placed.cardCount = count;
    placed.materialStamp =
        terrain != nullptr ? terrain->contentStamp : scene.MaterialStamp(instance.row);
    placed.instanceValues = terrain != nullptr ? 0 : InstanceValuesOf(scene, instance);
    SetTransform(placed, localToWorld, scale);
    group.meshCards = index;
    uint32 written = 0;
    for (uint32 source = 0; source < sources.Size(); ++source) {
        const RenderMeshCard& card = sources[source];
        if (!IsCardLargeEnough(ScaledCardExtent(card, scale), minArea)) {
            continue;
        }

        RadiaCard& out = cards_[placed.firstCard + written];
        out = RadiaCard{};
        out.meshCards = index;
        out.sourceCard = source;
        WriteLocalCard(card, placed, out);
        placed.directionMasks[card.direction] |= 1u << written;
        if (auto added = cache_.AddCard(placed.firstCard + written,
                                        RadiaCardLevelBiasOf(out.halfExtent.x, out.halfExtent.y));
            !added) {
            return added;
        }

        ++written;
    }

    return TransformCards(index);
}

Result<void> RadiaScene::RemoveMeshCards(uint32 groupIndex) noexcept {
    Group& group = groups_[groupIndex];
    const uint32 index = group.meshCards;
    const uint32 firstCard = meshCards_[index].firstCard;
    const uint32 cardCount = meshCards_[index].cardCount;
    for (uint32 card = firstCard; card < firstCard + cardCount; ++card) {
        if (auto removed = cache_.RemoveCard(card); !removed) {
            return removed;
        }

        cards_[card] = RadiaCard{};
    }

    cardRanges_.Free(firstCard, cardCount);
    meshCards_.Free(index);
    group.meshCards = NoRadiaMeshCards;
    return dirtyMeshCards_.Mark(index);
}

Result<void> RadiaScene::TransformCards(uint32 index) noexcept {
    const RadiaMeshCards& owner = meshCards_[index];
    for (uint32 number = 0; number < owner.cardCount; ++number) {
        RadiaCard& card = cards_[owner.firstCard + number];
        card.origin = owner.origin + owner.axes[0] * static_cast<double>(card.center.x) +
                      owner.axes[1] * static_cast<double>(card.center.y) +
                      owner.axes[2] * static_cast<double>(card.center.z);
        card.axisX = Vec3(SignedWorldAxis(owner, card.localAxisX));
        card.axisY = Vec3(SignedWorldAxis(owner, card.localAxisY));
        card.axisZ = Vec3(SignedWorldAxis(owner, card.localAxisZ));
        if (auto marked = cache_.DirtyCards().Mark(owner.firstCard + number); !marked) {
            return marked;
        }
    }

    return dirtyMeshCards_.Mark(index);
}

Result<void> RadiaScene::SelectLevels(const RadiaSceneInput& input,
                                      const FrameValues& values) noexcept {
    levelRequests_.Clear();
    for (uint32& count : binCounts_) {
        count = 0;
    }

    for (uint32 index = 0; index < meshCards_.SlotCount(); ++index) {
        if (!meshCards_.IsLive(index)) {
            continue;
        }

        const RadiaMeshCards& owner = meshCards_[index];
        if (auto filled = FillLocalViews(owner, input); !filled) {
            return filled;
        }

        for (uint32 number = 0; number < owner.cardCount; ++number) {
            if (auto selected = SelectCardLevel(owner.firstCard + number, owner, input, values);
                !selected) {
                return selected;
            }
        }
    }

    if (auto selected = SelectDetailPages(input); !selected) {
        return selected;
    }

    return BuildRequests(values.captures);
}

Result<void> RadiaScene::FillLocalViews(const RadiaMeshCards& owner,
                                        const RadiaSceneInput& input) noexcept {
    localViews_.Clear();
    for (const RadiaSceneView& view : input.views) {
        const Vec3d offset = view.origin - owner.origin;
        if (auto pushed = localViews_.TryPushBack(Vec3d(Dot(offset, owner.axes[0]),
                                                        Dot(offset, owner.axes[1]),
                                                        Dot(offset, owner.axes[2])));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

double RadiaScene::DistanceToCard(const RadiaCard& card) const noexcept {
    // 카드 공간의 축마다 반 크기다.
    double halfExtent[3] = {};
    halfExtent[card.localAxisX / 2] = card.halfExtent.x;
    halfExtent[card.localAxisY / 2] = card.halfExtent.y;
    halfExtent[card.localAxisZ / 2] = card.halfExtent.z;
    double distanceSquared = NumericLimits<double>::Max();
    for (const Vec3d& view : localViews_) {
        distanceSquared =
            math::Min(distanceSquared,
                      DistanceSquaredToBox(view, Vec3d(card.center),
                                           Vec3d(halfExtent[0], halfExtent[1], halfExtent[2])));
    }

    return math::Sqrt(distanceSquared);
}

Result<void> RadiaScene::AddRequest(uint32 card, uint32 level, uint32 page,
                                    double distance) noexcept {
    const double beyond = math::Clamp(distance - RadiaNearRequestDistance, 1.0, 2.0e9);
    LevelRequest request;
    request.card = card;
    request.level = level;
    request.page = page;
    request.bin = math::Min(FloorLog2(static_cast<uint32>(beyond)), DistanceBins - 1);
    ++binCounts_[request.bin];
    return levelRequests_.TryPushBack(request);
}

Result<void> RadiaScene::SelectDetailPages(const RadiaSceneInput& input) noexcept {
    if (feedback_.IsEmpty() || !input.settings.feedback.enabled) {
        return Result<void>::Success();
    }

    if (auto counted = feedbackPages_.Count(feedback_.View(), cache_); !counted) {
        return counted;
    }

    // 원한 단계가 거칠어도 읽는 것은 가장 고운 페이지다. 그것이 묵어서 버려지면 화면이 바뀐다.
    for (const uint32 page : feedbackPages_.ReadPages()) {
        cache_.MarkRead(page, input.frame);
    }

    const double elements =
        static_cast<double>(math::Max(feedback_.Size() / RadiaFeedbackElementBytes, usize{1}));
    for (const RadiaFeedbackPage& wanted : feedbackPages_.Pages()) {
        if (wanted.hits <= input.settings.feedback.minPageHits) {
            continue;
        }

        const RadiaResidentLevel& resident = cache_.Level(wanted.card, wanted.level);
        const uint32 page = resident.firstPage + wanted.page;
        if (resident.pageCount != 0 && cache_.Page(page).mapped) {
            cache_.Touch(page, input.frame);
            continue;
        }

        const RadiaCard& card = cards_[wanted.card];
        if (auto filled = FillLocalViews(meshCards_[card.meshCards], input); !filled) {
            return filled;
        }

        // 거친 페이지의 요청보다 뒤이고, 많이 읽힌 것이 먼저다.
        const double distance = DistanceToCard(card) + RadiaResizeDistance +
                                RadiaResizeDistance * (1.0 - wanted.hits / elements);
        if (auto added = AddRequest(wanted.card, wanted.level, wanted.page, distance); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RadiaScene::SelectCardLevel(uint32 index, const RadiaMeshCards& owner,
                                         const RadiaSceneInput& input,
                                         const FrameValues& values) noexcept {
    const RadiaCard& card = cards_[index];
    const double viewDistance = math::Max(DistanceToCard(card), RadiaMinCardDistance);
    const double largest = math::Max(card.halfExtent.x, card.halfExtent.y);
    double size = math::Min(values.densityScale * largest / viewDistance,
                            static_cast<double>(input.settings.maxTexelDensity) * largest);
    size = input.settings.fixedResolution != 0 ? input.settings.fixedResolution : size;
    const uint32 snapped = RoundUpToPowerOfTwo(
        static_cast<uint32>(math::Min(size, static_cast<double>(values.maxResolution))));
    const uint32 minResolution = owner.emissive ? 1u : values.minResolution;
    if (viewDistance >= values.maxDistance || snapped < minResolution) {
        return cache_.BaseLevel(index) != 0 ? cache_.ReleasePages(index) : Result<void>::Success();
    }

    const uint32 level = math::Clamp(FloorLog2(snapped), RadiaMinCardLevel, RadiaMaxCardLevel);
    const uint32 accepted = cache_.AcceptedLevel(index);
    if (level == accepted) {
        return Result<void>::Success();
    }

    // 이미 보이는 카드의 작은 단계 차이는 늦춘다.
    double priority = viewDistance;
    if (cache_.BaseLevel(index) != 0) {
        const uint32 difference = level > accepted ? level - accepted : accepted - level;
        priority += (1.0 - math::Clamp((difference + 1.0) / 3.0, 0.0, 1.0)) * RadiaResizeDistance;
    }

    return AddRequest(index, level, RadiaAllPages, priority);
}

Result<void> RadiaScene::BuildRequests(uint32 limit) noexcept {
    // 가까운 구간부터, 한 구간 안은 카드를 본 순서대로 담는다.
    const uint32 count = static_cast<uint32>(math::Min(levelRequests_.Size(), usize{limit}));
    if (auto sized = requests_.TryResize(count); !sized) {
        return sized;
    }

    uint32 next[DistanceBins] = {};
    for (uint32 bin = 1; bin < DistanceBins; ++bin) {
        next[bin] = next[bin - 1] + binCounts_[bin - 1];
    }

    for (const LevelRequest& request : levelRequests_) {
        const uint32 at = next[request.bin]++;
        if (at < count) {
            requests_[at] = RadiaPageRequest{request.card, request.level, request.page};
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
