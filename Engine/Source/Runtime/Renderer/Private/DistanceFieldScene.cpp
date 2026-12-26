#include <Renderer/DistanceFieldScene.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderMeshDistanceField.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/MeshDistanceFieldStreaming.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Shared/GlobalDistanceFieldLayout.h>
#include <Shared/DistanceFieldSceneLayout.h>

// 장면의 거리장 객체 표다(Docs/Design/Renderer 37.5b절, UE DistanceFieldObjectManagement.cpp).
namespace rocks::render {

namespace {

// 한 갱신에 원하는 mip 수를 다시 보는 객체 수의 하한과, 전체를 도는 갱신 수다.
constexpr uint32 DistanceFieldScanMinimum = 4096;
constexpr uint32 DistanceFieldScanFrames = 8;
// 이보다 작은 변화(cm)는 바뀐 상자로 내지 않는다.
constexpr double DistanceFieldMoveTolerance = 0.01;
// 두 상자를 합친 반 크기가 이만큼(cm) 넘게 커지면 앞뒤 상자를 따로 낸다.
constexpr double DistanceFieldMergeGrowth = 100.0;
constexpr float UnlimitedDrawDistanceSquared = NumericLimits<float>::Max();
constexpr uint32 MatrixColumnCount = 3;
static_assert(DistanceFieldMaxObjects == GlobalDistanceFieldObjectRowMask + 1,
              "an object grid cell must hold every object number");

double MinimumAxisScale(const Mat4d& matrix) noexcept {
    return math::Min(math::Min(matrix.GetScaledAxis(0).Length(), matrix.GetScaledAxis(1).Length()),
                     matrix.GetScaledAxis(2).Length());
}

bool IsNearlySame(const Mat4d& a, const Mat4d& b) noexcept {
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            if (math::Abs(a.At(row, column) - b.At(row, column)) > DistanceFieldMoveTolerance) {
                return false;
            }
        }
    }

    return true;
}

bool IsNearlySame(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= DistanceFieldMoveTolerance &&
           math::Abs(a.y - b.y) <= DistanceFieldMoveTolerance &&
           math::Abs(a.z - b.z) <= DistanceFieldMoveTolerance;
}

Box<double> UnionOf(const Box<double>& a, const Box<double>& b) noexcept {
    Box<double> out;
    out.min = Vec3d(math::Min(a.min.x, b.min.x), math::Min(a.min.y, b.min.y),
                    math::Min(a.min.z, b.min.z));
    out.max = Vec3d(math::Max(a.max.x, b.max.x), math::Max(a.max.y, b.max.y),
                    math::Max(a.max.z, b.max.z));
    return out;
}

Box<double> FieldWorldBounds(const Vec3d& center, const Vec3d& extent,
                             const Mat4d& localToWorld) noexcept {
    const BoxSphereBounds<double> world = TransformBoxSphereBounds(
        BoxSphereBounds<double>{center, extent, extent.Length()}, localToWorld);
    Box<double> out;
    out.min = world.origin - world.boxExtent;
    out.max = world.origin + world.boxExtent;
    return out;
}

bool TouchesRange(const Box<double>& bounds, const Vec3d& origin, double extent) noexcept {
    return bounds.min.x <= origin.x + extent && bounds.max.x >= origin.x - extent &&
           bounds.min.y <= origin.y + extent && bounds.max.y >= origin.y - extent &&
           bounds.min.z <= origin.z + extent && bounds.max.z >= origin.z - extent;
}

// 행렬의 열 셋이다(dot(float4(p, 1), 열 j) = 결과 j).
void WriteMatrixColumns(const Mat4d& matrix, shader::ShaderFloat4* out) noexcept {
    for (uint32 column = 0; column < MatrixColumnCount; ++column) {
        const int at = static_cast<int>(column);
        out[column] = {static_cast<float>(matrix.At(0, at)), static_cast<float>(matrix.At(1, at)),
                       static_cast<float>(matrix.At(2, at)), static_cast<float>(matrix.At(3, at))};
    }
}

shader::ShaderFloat4 VectorFloat4(const Vec3d& value, float w) noexcept {
    return {static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z),
            w};
}

uint32 ObjectFlagsOf(uint32 sceneFlags) noexcept {
    const auto flag = [sceneFlags](uint32 bit, uint32 value) noexcept {
        return (sceneFlags & bit) != 0 ? value : 0u;
    };
    return flag(RenderInstanceMovable, DistanceFieldObjectOftenMoving) |
           flag(RenderInstanceCastShadow, DistanceFieldObjectCastShadow) |
           flag(RenderInstanceVisible, DistanceFieldObjectVisible) |
           flag(RenderInstanceIndirectWhileHidden, DistanceFieldObjectIndirectWhileHidden) |
           flag(RenderInstanceEmissiveLightSource, DistanceFieldObjectEmissiveLight);
}

// 객체 칸에 담는 GPU Scene 행이다. 없으면 -1이다.
float EncodedGpuRow(uint32 gpuRow) noexcept {
    return gpuRow == NoGpuSceneRow ? -1.0f : static_cast<float>(gpuRow);
}

// DistanceFieldScene::rowLists_의 bit다.
constexpr uint8 GroupRowListed = 1u << 0u;
constexpr uint8 WaitingRowListed = 1u << 1u;

// 객체 칸을 쓴다(37.5b절 3.4). 변환을 뒤집을 수 없으면 거짓이다.
bool WriteDistanceFieldObject(const RenderScene& scene, uint32 row, const Mat4d& localToWorld,
                              uint32 gpuRow, const MeshDistanceFieldStreaming& streaming,
                              uint32 asset, const Box<double>& bounds, float surfaceExpand,
                              shader::ShaderFloat4* out) noexcept {
    const Vec3d& fieldCenter = streaming.Center(asset);
    const Vec3d& fieldExtent = streaming.Extent(asset);
    const Vec3d center = bounds.Center();
    const Vec3d extent = bounds.HalfExtents();
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(center, high, low);
    const Vec3d origin(static_cast<double>(high.x), static_cast<double>(high.y),
                       static_cast<double>(high.z));

    // 상자 공간 → 메시 공간 → 상대 world다.
    const double volumeToMesh = fieldExtent.MaxComponent();
    const Mat4d volumeToWorld = Mat4d::Scale(Vec3d::Splat(volumeToMesh)) *
                                Mat4d::Translation(fieldCenter) * localToWorld *
                                Mat4d::Translation(-origin);
    auto worldToVolume = volumeToWorld.TryInverse();
    if (!worldToVolume || !worldToVolume.Value().IsFinite()) {
        return false;
    }

    out[DistanceFieldObjectCenterHigh] = {high.x, high.y, high.z,
                                          static_cast<float>(ObjectFlagsOf(scene.Flags(row)))};
    out[DistanceFieldObjectCenterLow] = {low.x, low.y, low.z, static_cast<float>(extent.Length())};
    out[DistanceFieldObjectExtent] = VectorFloat4(extent, EncodedGpuRow(gpuRow));
    WriteMatrixColumns(worldToVolume.Value(), out + DistanceFieldObjectWorldToVolume);
    WriteMatrixColumns(volumeToWorld, out + DistanceFieldObjectVolumeToWorld);

    // 광선이 두 voxel 사이의 표면도 맞히도록 표면을 조금 넓힌다. 거의 양면이면 음수로 알린다.
    const Vec3d volumeExtent = fieldExtent * (1.0 / volumeToMesh);
    const RenderMeshDistanceFieldMip& finest = streaming.Mips(asset)[0];
    const Vec3d voxels(
        static_cast<double>(finest.brickCountX) * RenderMeshDistanceFieldUniqueBrickSize,
        static_cast<double>(finest.brickCountY) * RenderMeshDistanceFieldUniqueBrickSize,
        static_cast<double>(finest.brickCountZ) * RenderMeshDistanceFieldUniqueBrickSize);
    const double expand = (volumeExtent * static_cast<double>(surfaceExpand) / voxels).Length();
    out[DistanceFieldObjectVolumeExtent] = VectorFloat4(
        volumeExtent, static_cast<float>(streaming.IsMostlyTwoSided(asset) ? -expand : expand));

    const DrawDistanceRange& range = scene.DrawDistance(row);
    const double scale = scene.ViewDistanceScale();
    const double farthest = math::Square(range.maximum * scale);
    out[DistanceFieldObjectDrawDistance] = {
        static_cast<float>(math::Square(math::Max(range.minimum, 0.0) * scale)),
        range.maximum > 0.0 && farthest < static_cast<double>(UnlimitedDrawDistanceSquared)
            ? static_cast<float>(farthest)
            : UnlimitedDrawDistanceSquared,
        static_cast<float>(asset), scene.DistanceFieldSelfShadowBias(row)};

    const Vec3d axisScale(volumeToWorld.GetScaledAxis(0).Length(),
                          volumeToWorld.GetScaledAxis(1).Length(),
                          volumeToWorld.GetScaledAxis(2).Length());
    out[DistanceFieldObjectVolumeScale] = VectorFloat4(
        axisScale, static_cast<float>(math::Min(math::Min(axisScale.x, axisScale.y), axisScale.z)));
    return true;
}

} // namespace

bool IsDistanceFieldRow(const RenderScene& scene, uint32 row) noexcept {
    const uint32 flags = scene.Flags(row);
    const RenderInstanceKind kind = scene.Kind(row);
    if ((kind != RenderInstanceKind::StaticMesh &&
         kind != RenderInstanceKind::InstancedStaticMesh) ||
        (flags & (RenderInstanceNoDistanceField | RenderInstancePolyteOnly)) != 0 ||
        !scene.HasDistanceFieldMaterials(row)) {
        return false;
    }

    // 숨은 객체는 그림자를 드리우거나 숨은 채 간접 조명에 기여할 때만 들어간다.
    const bool shadow = (flags & RenderInstanceCastShadow) != 0;
    const bool indirect = (flags & RenderInstanceNoDynamicIndirect) == 0;
    const bool visible = (flags & RenderInstanceVisible) != 0;
    return shadow || (indirect && (visible || (flags & RenderInstanceIndirectWhileHidden) != 0));
}

uint32 DistanceFieldWantedMips(const Box<double>& bounds,
                               Span<const DistanceFieldViewRange> views) noexcept {
    uint32 wanted = 1;
    for (const DistanceFieldViewRange& view : views) {
        if (TouchesRange(bounds, view.origin, view.threeMipExtent)) {
            return RenderMeshDistanceFieldMips;
        }

        if (TouchesRange(bounds, view.origin, view.twoMipExtent)) {
            wanted = 2;
        }
    }

    return wanted;
}

DistanceFieldScene::DistanceFieldScene(Allocator& allocator, uint32 maxObjects) noexcept
    : objects_(allocator), objectOf_(allocator), groupRows_(allocator), waitingRows_(allocator),
      rowLists_(allocator), objectOfGpuRow_(allocator), dirtyGpuRows_(allocator), rows_(allocator),
      dirty_(allocator), modified_{Array<Box<double>>(allocator), Array<Box<double>>(allocator)},
      refined_{Array<Box<double>>(allocator), Array<Box<double>>(allocator)},
      firstOfAsset_(allocator), maxObjects_(maxObjects) {
}

Result<void> DistanceFieldScene::Update(const RenderScene& scene, const GpuScene& gpuScene,
                                        MeshDistanceFieldStreaming& streaming,
                                        const DistanceFieldSceneInput& input) noexcept {
    modified_[0].Clear();
    modified_[1].Clear();
    const bool follows = synced_ && scene.ApplyCount() == appliedCount_ + 1 &&
                         scene.ViewDistanceScale() == viewDistanceScale_ &&
                         input.surfaceExpand == surfaceExpand_;
    if (!follows) {
        Clear(streaming);
    }

    synced_ = false;
    everythingChanged_ = !follows;
    if (auto refreshed = Refresh(scene, gpuScene, streaming, input); !refreshed) {
        return refreshed;
    }

    if (auto collected = CollectRefined(streaming); !collected) {
        return collected;
    }

    if (auto built = dirty_.BuildRanges(ObjectCount()); !built) {
        return built;
    }

    if (auto built = dirtyGpuRows_.BuildRanges(static_cast<uint32>(objectOfGpuRow_.Size()));
        !built) {
        return built;
    }

    appliedCount_ = scene.ApplyCount();
    viewDistanceScale_ = scene.ViewDistanceScale();
    surfaceExpand_ = input.surfaceExpand;
    synced_ = true;
    return Result<void>::Success();
}

Result<void> DistanceFieldScene::Refresh(const RenderScene& scene, const GpuScene& gpuScene,
                                         MeshDistanceFieldStreaming& streaming,
                                         const DistanceFieldSceneInput& input) noexcept {
    if (everythingChanged_) {
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            if (scene.IsRowAlive(row)) {
                if (auto updated = UpdateRow(row, scene, gpuScene, streaming, input); !updated) {
                    return updated;
                }
            }
        }
    } else {
        for (const uint32 row : scene.RemovedRows()) {
            if (auto removed = RemoveRow(row, streaming); !removed) {
                return removed;
            }
        }

        for (const uint32 row : scene.DirtyRows()) {
            if (scene.IsRowAlive(row)) {
                if (auto updated = UpdateRow(row, scene, gpuScene, streaming, input); !updated) {
                    return updated;
                }
            }
        }
    }

    // GPU Scene 행이 늦게 배정됐거나 구간이 옮겨진 객체다(장면 행은 바뀌지 않는다).
    if (auto rebound = RebindMovedGroups(scene, gpuScene); !rebound) {
        return rebound;
    }

    if (auto rebound = RebindWaitingRows(gpuScene); !rebound) {
        return rebound;
    }

    // view가 움직이면 원하는 mip 수가 바뀐다. 객체를 나눠 훑는다.
    const uint32 count = ObjectCount();
    if (!input.views.IsEmpty() && count != 0) {
        const uint32 scan =
            math::Min(count, math::Max(DistanceFieldScanMinimum, count / DistanceFieldScanFrames));
        for (uint32 step = 0; step < scan; ++step) {
            scanCursor_ = scanCursor_ + 1 < count ? scanCursor_ + 1 : 0;
            Object& object = objects_[scanCursor_];
            SetWanted(object, DistanceFieldWantedMips(object.bounds, input.views), streaming);
        }
    }

    return Result<void>::Success();
}

Result<void> DistanceFieldScene::UpdateRow(uint32 row, const RenderScene& scene,
                                           const GpuScene& gpuScene,
                                           MeshDistanceFieldStreaming& streaming,
                                           const DistanceFieldSceneInput& input) noexcept {
    const uint32 asset = IsDistanceFieldRow(scene, row)
                             ? streaming.AssetOf(scene.Mesh(row).slot.index)
                             : NoDistanceFieldAsset;
    if (asset == NoDistanceFieldAsset) {
        return RemoveRow(row, streaming);
    }

    const RenderInstanceGroup* group = scene.InstanceGroup(row);
    const uint32 slots = group != nullptr ? group->SlotCount() : 1;
    // 처음 보는 행은 바뀐 자리 목록에 없는 인스턴스도 넣어야 한다.
    const bool isNew = objectOf_.SlotCount(row) == 0;
    if (auto opened = objectOf_.Open(row, slots); !opened) {
        return opened;
    }

    if (group != nullptr && isNew) {
        if (auto listed = ListRow(groupRows_, GroupRowListed, row, GroupRow{row, {}}); !listed) {
            return listed;
        }
    }

    if (group == nullptr) {
        return UpdateInstance(SceneInstance{row, 0}, asset, scene, gpuScene, streaming, input);
    }

    const auto updateSlot = [&](uint32 slot) noexcept {
        const SceneInstance instance{row, slot};
        return group->IsOccupied(slot)
                   ? UpdateInstance(instance, asset, scene, gpuScene, streaming, input)
                   : RemoveInstance(instance, streaming);
    };
    const uint64 frame = scene.LastFrame();
    if (isNew || everythingChanged_ || group->AllChanged(frame)) {
        // 자리 수가 줄었을 수 있다. 연 자리를 모두 본다.
        for (uint32 slot = 0; slot < objectOf_.SlotCount(row); ++slot) {
            if (auto updated = updateSlot(slot); !updated) {
                return updated;
            }
        }
    } else {
        for (const uint32 slot : group->ChangedSlots(frame)) {
            if (auto updated = updateSlot(slot); !updated) {
                return updated;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> DistanceFieldScene::UpdateInstance(const SceneInstance& instance, uint32 asset,
                                                const RenderScene& scene, const GpuScene& gpuScene,
                                                MeshDistanceFieldStreaming& streaming,
                                                const DistanceFieldSceneInput& input) noexcept {
    const uint32 row = instance.row;
    uint32 index = objectOf_.Get(instance);
    const bool moving = (scene.Flags(row) & RenderInstanceMovable) != 0;
    if (index != NoDistanceFieldObject &&
        (objects_[index].asset != asset || objects_[index].moving != moving)) {
        if (auto removed = RemoveObject(index, streaming); !removed) {
            return removed;
        }

        index = NoDistanceFieldObject;
    }

    const Mat4d localToWorld = SceneInstanceToWorld(scene, instance);
    if (MinimumAxisScale(localToWorld) < DistanceFieldMinObjectScale ||
        SceneInstanceWorldBounds(scene, instance).sphereRadius >= DistanceFieldMaxObjectRadius) {
        return RemoveInstance(instance, streaming);
    }

    const Box<double> bounds =
        FieldWorldBounds(streaming.Center(asset), streaming.Extent(asset), localToWorld);
    const uint32 gpuRow = SceneInstanceGpuRow(gpuScene, instance);
    shader::ShaderFloat4 encoded[DistanceFieldObjectFloat4Count] = {};
    if (!WriteDistanceFieldObject(scene, row, localToWorld, gpuRow, streaming, asset, bounds,
                                  input.surfaceExpand, encoded)) {
        return RemoveInstance(instance, streaming);
    }

    if (index == NoDistanceFieldObject && ObjectCount() >= maxObjects_) {
        if (!limitReported_) {
            limitReported_ = true;
            Log::Warning(LogRenderer,
                         "A scene has more than {Count} distance field objects; the rest cast no "
                         "distance field shadows or indirect light (reported once)",
                         maxObjects_);
        }

        return Result<void>::Success();
    }

    const bool composited =
        (scene.Flags(row) & (RenderInstanceVisible | RenderInstanceIndirectWhileHidden)) != 0;
    const bool emissive = (scene.Flags(row) & RenderInstanceEmissiveLightSource) != 0;
    if (index == NoDistanceFieldObject) {
        const usize count = objects_.Size() + 1;
        if (auto grown = objects_.TryEnsureCapacity(count); !grown) {
            return grown;
        }

        if (auto grown = rows_.TryEnsureCapacity(count * DistanceFieldObjectFloat4Count); !grown) {
            return grown;
        }

        if (auto reserved = ReserveAsset(asset); !reserved) {
            return reserved;
        }

        if (auto marked = dirty_.Mark(ObjectCount()); !marked) {
            return marked;
        }

        if (auto added = AddModified(moving, bounds); !added) {
            return added;
        }

        index = ObjectCount();
        Object object;
        object.instance = instance;
        object.asset = asset;
        object.moving = moving;
        object.localToWorld = localToWorld;
        object.bounds = bounds;
        object.composited = composited;
        object.emissive = emissive;
        (void)objects_.TryPushBack(object);
        LinkAsset(index);
        (void)rows_.TryResize(count * DistanceFieldObjectFloat4Count);
        objectOf_.Set(instance, index);
        streaming.AddObject(asset, object.wanted);
    } else {
        Object& object = objects_[index];
        if (auto marked = dirty_.Mark(index); !marked) {
            return marked;
        }

        const bool same = IsNearlySame(object.localToWorld, localToWorld) &&
                          IsNearlySame(object.bounds.HalfExtents(), bounds.HalfExtents());
        if (!same) {
            // 조금 움직였으면 합친 상자 하나, 멀리 갔으면 앞뒤 상자 둘이다.
            const Box<double> merged = UnionOf(object.bounds, bounds);
            const Vec3d growth =
                merged.HalfExtents() - object.bounds.HalfExtents() - bounds.HalfExtents();
            const bool together = growth.MaxComponent() < DistanceFieldMergeGrowth;
            if (auto added = AddModified(moving, together ? merged : object.bounds); !added) {
                return added;
            }

            if (!together) {
                if (auto added = AddModified(moving, bounds); !added) {
                    return added;
                }
            }

            object.localToWorld = localToWorld;
            object.bounds = bounds;
        } else if (object.composited != composited || object.emissive != emissive ||
                   object.gpuRow != gpuRow) {
            // GPU 행이 달라지면 전역 거리장의 object grid 칸이 옛 행을 담고 있다.
            if (auto added = AddModified(moving, object.bounds); !added) {
                return added;
            }
        }

        object.composited = composited;
        object.emissive = emissive;
    }

    if (auto bound = BindGpuRow(index, gpuRow); !bound) {
        return bound;
    }

    // 묶음은 구간을 받는 때를 RebindMovedGroups가 안다.
    if (gpuRow == NoGpuSceneRow && scene.InstanceGroup(row) == nullptr) {
        if (auto listed = ListRow(waitingRows_, WaitingRowListed, row, row); !listed) {
            return listed;
        }
    }

    Object& object = objects_[index];
    for (uint32 at = 0; at < DistanceFieldObjectFloat4Count; ++at) {
        rows_[usize{index} * DistanceFieldObjectFloat4Count + at] = encoded[at];
    }

    // 새로 왔거나 움직인 객체는 바로 본다.
    if (!input.views.IsEmpty()) {
        SetWanted(object, DistanceFieldWantedMips(bounds, input.views), streaming);
    }

    return Result<void>::Success();
}

Result<void> DistanceFieldScene::RemoveInstance(const SceneInstance& instance,
                                                MeshDistanceFieldStreaming& streaming) noexcept {
    const uint32 object = objectOf_.Get(instance);
    return object != NoDistanceFieldObject ? RemoveObject(object, streaming)
                                           : Result<void>::Success();
}

Result<void> DistanceFieldScene::RemoveRow(uint32 row,
                                           MeshDistanceFieldStreaming& streaming) noexcept {
    for (uint32 slot = 0; slot < objectOf_.SlotCount(row); ++slot) {
        if (auto removed = RemoveInstance(SceneInstance{row, slot}, streaming); !removed) {
            return removed;
        }
    }

    objectOf_.Close(row);
    return Result<void>::Success();
}

template <typename Entry>
Result<void> DistanceFieldScene::ListRow(Array<Entry>& list, uint8 bit, uint32 row,
                                         const Entry& entry) noexcept {
    while (rowLists_.Size() <= row) {
        if (auto pushed = rowLists_.TryPushBack(uint8{0}); !pushed) {
            return pushed;
        }
    }

    if ((rowLists_[row] & bit) != 0) {
        return Result<void>::Success();
    }

    if (auto pushed = list.TryPushBack(entry); !pushed) {
        return pushed;
    }

    rowLists_[row] |= bit;
    return Result<void>::Success();
}

Result<void> DistanceFieldScene::RebindMovedGroups(const RenderScene& scene,
                                                   const GpuScene& gpuScene) noexcept {
    for (usize index = groupRows_.Size(); index-- > 0;) {
        GroupRow& entry = groupRows_[index];
        const uint32 row = entry.row;
        if (objectOf_.SlotCount(row) == 0 || scene.InstanceGroup(row) == nullptr) {
            rowLists_[row] &= static_cast<uint8>(~GroupRowListed);
            entry = groupRows_.Last();
            (void)groupRows_.TryPopBack();
            continue;
        }

        const ElementRange gpuRows = gpuScene.GroupRowsOf(row);
        if (gpuRows == entry.gpuRows) {
            continue;
        }

        // 바뀌지 않은 인스턴스의 행도 달라진다.
        entry.gpuRows = gpuRows;
        for (uint32 slot = 0; slot < objectOf_.SlotCount(row); ++slot) {
            const uint32 object = objectOf_.Get(SceneInstance{row, slot});
            if (object != NoDistanceFieldObject) {
                if (auto rebound = RebindObject(object, gpuScene); !rebound) {
                    return rebound;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> DistanceFieldScene::RebindWaitingRows(const GpuScene& gpuScene) noexcept {
    for (usize index = waitingRows_.Size(); index-- > 0;) {
        const uint32 row = waitingRows_[index];
        const uint32 object = objectOf_.Get(SceneInstance{row, 0});
        // 그 사이 묶음이 다시 쓴 행이어도 맞는 행을 잇는다.
        if (object != NoDistanceFieldObject) {
            if (auto rebound = RebindObject(object, gpuScene); !rebound) {
                return rebound;
            }

            if (objects_[object].gpuRow == NoGpuSceneRow) {
                continue;
            }
        }

        rowLists_[row] &= static_cast<uint8>(~WaitingRowListed);
        waitingRows_[index] = waitingRows_.Last();
        (void)waitingRows_.TryPopBack();
    }

    return Result<void>::Success();
}

Result<void> DistanceFieldScene::RebindObject(uint32 object, const GpuScene& gpuScene) noexcept {
    const uint32 gpuRow = SceneInstanceGpuRow(gpuScene, objects_[object].instance);
    if (gpuRow == objects_[object].gpuRow) {
        return Result<void>::Success();
    }

    if (auto marked = dirty_.Mark(object); !marked) {
        return marked;
    }

    if (auto bound = BindGpuRow(object, gpuRow); !bound) {
        return bound;
    }

    rows_[usize{object} * DistanceFieldObjectFloat4Count + DistanceFieldObjectExtent].w =
        EncodedGpuRow(gpuRow);
    // 전역 거리장의 object grid 칸이 옛 행을 담고 있다. 다시 합쳐야 새 행의 재질을 읽는다.
    return AddModified(objects_[object].moving, objects_[object].bounds);
}

Result<void> DistanceFieldScene::RemoveObject(uint32 object,
                                              MeshDistanceFieldStreaming& streaming) noexcept {
    // 할당이 필요한 것을 먼저 한다(실패하면 객체가 그대로다).
    const Object removed = objects_[object];
    const uint32 last = ObjectCount() - 1;
    if (object != last) {
        if (auto marked = dirty_.Mark(object); !marked) {
            return marked;
        }

        if (auto marked = dirtyGpuRows_.Mark(objects_[last].gpuRow); !marked) {
            return marked;
        }
    }

    if (auto unbound = BindGpuRow(object, NoGpuSceneRow); !unbound) {
        return unbound;
    }

    if (auto added = AddModified(removed.moving, removed.bounds); !added) {
        return added;
    }

    streaming.RemoveObject(removed.asset, removed.wanted);
    objectOf_.Set(removed.instance, NoDistanceFieldObject);
    UnlinkAsset(object);
    if (object != last) {
        UnlinkAsset(last);
        objects_[object] = objects_[last];
        LinkAsset(object);
        objectOf_.Set(objects_[object].instance, object);
        // 아직 다시 잇지 않은 객체의 옛 행은 이미 다른 객체의 것일 수 있다.
        if (const uint32 gpuRow = objects_[object].gpuRow;
            gpuRow != NoGpuSceneRow && objectOfGpuRow_[gpuRow] == last) {
            objectOfGpuRow_[gpuRow] = object;
        }

        for (uint32 at = 0; at < DistanceFieldObjectFloat4Count; ++at) {
            rows_[usize{object} * DistanceFieldObjectFloat4Count + at] =
                rows_[usize{last} * DistanceFieldObjectFloat4Count + at];
        }
    }

    (void)objects_.TryPopBack();
    (void)rows_.TryResize(usize{last} * DistanceFieldObjectFloat4Count);
    return Result<void>::Success();
}

void DistanceFieldScene::Clear(MeshDistanceFieldStreaming& streaming) noexcept {
    for (const Object& object : objects_) {
        streaming.RemoveObject(object.asset, object.wanted);
    }

    objectOf_.Clear();
    groupRows_.Clear();
    waitingRows_.Clear();
    rowLists_.Clear();

    // 지운 행을 하나씩 적지 않는다(할당에 실패할 수 있다).
    objectOfGpuRow_.Clear();
    dirtyGpuRows_.Clear();
    gpuRowsStale_ = true;
    objects_.Clear();
    rows_.Clear();
    dirty_.Clear();
    modified_[0].Clear();
    modified_[1].Clear();
    refined_[0].Clear();
    refined_[1].Clear();
    firstOfAsset_.Clear();
    scanCursor_ = 0;
    synced_ = false;
}

Result<void> DistanceFieldScene::BindGpuRow(uint32 object, uint32 gpuRow) noexcept {
    const uint32 previous = objects_[object].gpuRow;
    if (previous == gpuRow) {
        return Result<void>::Success();
    }

    // 표시와 자리를 먼저 얻는다(실패하면 표가 그대로다).
    for (const uint32 row : {previous, gpuRow}) {
        if (row != NoGpuSceneRow) {
            if (auto marked = dirtyGpuRows_.Mark(row); !marked) {
                return marked;
            }
        }
    }

    if (gpuRow != NoGpuSceneRow) {
        if (auto grown = objectOfGpuRow_.TryEnsureCapacity(usize{gpuRow} + 1); !grown) {
            return grown;
        }

        // 새 칸의 빈 값도 올린다.
        while (objectOfGpuRow_.Size() <= gpuRow) {
            const uint32 added = static_cast<uint32>(objectOfGpuRow_.Size());
            if (auto marked = dirtyGpuRows_.Mark(added); !marked) {
                return marked;
            }

            (void)objectOfGpuRow_.TryPushBack(NoDistanceFieldObject);
        }

        objectOfGpuRow_[gpuRow] = object;
    }

    // 그 행을 이미 다른 객체가 받았으면 두다.
    if (previous != NoGpuSceneRow && objectOfGpuRow_[previous] == object) {
        objectOfGpuRow_[previous] = NoDistanceFieldObject;
    }

    objects_[object].gpuRow = gpuRow;
    return Result<void>::Success();
}

Result<void> DistanceFieldScene::AddModified(bool moving, const Box<double>& bounds) noexcept {
    // 전체가 바뀌었으면 목록이 뜻이 없다.
    return everythingChanged_ ? Result<void>::Success()
                              : modified_[moving ? 1 : 0].TryPushBack(bounds);
}

Result<void> DistanceFieldScene::ReserveAsset(uint32 asset) noexcept {
    const usize count = usize{asset} + 1;
    if (auto grown = firstOfAsset_.TryEnsureCapacity(count); !grown) {
        return grown;
    }

    while (firstOfAsset_.Size() < count) {
        (void)firstOfAsset_.TryPushBack(NoDistanceFieldObject);
    }

    return Result<void>::Success();
}

void DistanceFieldScene::LinkAsset(uint32 object) noexcept {
    Object& linked = objects_[object];
    uint32& first = firstOfAsset_[linked.asset];
    linked.previousOfAsset = NoDistanceFieldObject;
    linked.nextOfAsset = first;
    if (first != NoDistanceFieldObject) {
        objects_[first].previousOfAsset = object;
    }

    first = object;
}

void DistanceFieldScene::UnlinkAsset(uint32 object) noexcept {
    const Object& linked = objects_[object];
    if (linked.previousOfAsset != NoDistanceFieldObject) {
        objects_[linked.previousOfAsset].nextOfAsset = linked.nextOfAsset;
    } else {
        firstOfAsset_[linked.asset] = linked.nextOfAsset;
    }

    if (linked.nextOfAsset != NoDistanceFieldObject) {
        objects_[linked.nextOfAsset].previousOfAsset = linked.previousOfAsset;
    }
}

Result<void>
DistanceFieldScene::CollectRefined(const MeshDistanceFieldStreaming& streaming) noexcept {
    refined_[0].Clear();
    refined_[1].Clear();
    refinedEverything_ = false;
    const uint64 count = streaming.ResidentChangeCount();
    const uint64 seen = seenResidentChanges_;
    seenResidentChanges_ = count;
    if (everythingChanged_ || seen == count) {
        return Result<void>::Success();
    }

    if (count - seen > MeshDistanceFieldResidentLogSize) {
        // 놓친 기록이 있다. 표면이 새로 생긴 것이 있었으면 모든 자리가 달라졌을 수 있다.
        refinedEverything_ = true;
        if (streaming.LastFirstMipChange() > seen) {
            everythingChanged_ = true;
            modified_[0].Clear();
            modified_[1].Clear();
        }

        return Result<void>::Success();
    }

    for (uint64 number = seen; number < count; ++number) {
        const MeshDistanceFieldResidentChange change = streaming.ResidentChange(number);
        uint32 index = change.asset < firstOfAsset_.Size() ? firstOfAsset_[change.asset]
                                                           : NoDistanceFieldObject;
        while (index != NoDistanceFieldObject) {
            const Object& object = objects_[index];
            Array<Box<double>>* lists = change.firstMip ? modified_ : refined_;
            if (object.composited) {
                if (auto pushed = lists[object.moving ? 1 : 0].TryPushBack(object.bounds);
                    !pushed) {
                    return pushed;
                }
            }

            index = object.nextOfAsset;
        }
    }

    return Result<void>::Success();
}

void DistanceFieldScene::SetWanted(Object& object, uint32 wanted,
                                   MeshDistanceFieldStreaming& streaming) noexcept {
    if (object.wanted != wanted) {
        streaming.ChangeObject(object.asset, object.wanted, wanted);
        object.wanted = wanted;
    }
}

void DistanceFieldScene::MarkUploaded() noexcept {
    dirty_.Clear();
    dirtyGpuRows_.Clear();
    gpuRowsStale_ = false;
}

} // namespace rocks::render
