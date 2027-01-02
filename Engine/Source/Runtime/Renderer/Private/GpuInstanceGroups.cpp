#include <Renderer/GpuInstanceGroups.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/ElementRangeList.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RowCustomPrimitiveData.h>
#include <Renderer/SplineMeshValues.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/SplineMeshLayout.h>

#include "GpuSceneTransform.h"

namespace rocks::render {

namespace {

// 정수를 float로 정확히 담는 상한이다(2^24).
constexpr uint32 FloatIntegerLimit = 1u << 24;
constexpr uint32 FloatsPerElement = 4;
// 배율 0의 끝 거리²(cm²)다. 0은 끝 거리가 없다는 뜻이다.
constexpr double MinEndDistanceSquared = 1e-6;

// out의 elements개를 값으로 채운다. 값이 모자라면 0이고, 넘는 값은 버린다.
void PackFloats(Span<const float> values, uint32 elements, shader::ShaderFloat4* out) noexcept {
    for (uint32 element = 0; element < elements; ++element) {
        float packed[FloatsPerElement] = {};
        for (uint32 index = 0; index < FloatsPerElement; ++index) {
            const usize at = usize{element} * FloatsPerElement + index;
            packed[index] = at < values.Size() ? values[at] : 0.0f;
        }

        out[element] = {packed[0], packed[1], packed[2], packed[3]};
    }
}

} // namespace

shader::ShaderFloat4 InstanceGroupDistances(const RenderInstanceGroupValues& values,
                                            double scale) noexcept {
    if (values.fadeEndDistance <= 0.0f) {
        return shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    }

    // 기울기는 UE GetInstancingFadeOutParams와 같다.
    const double start = math::Max(values.fadeStartDistance, 0.0f) * scale;
    const double end = values.fadeEndDistance * scale;
    double slope = 0.0;
    if (values.fadeStartDistance > 0.0f) {
        slope = end > start ? 1.0 / (end - start) : 1.0;
    }

    const double minimum = math::Max(values.minDrawDistance, 0.0f) * scale;
    return shader::ShaderFloat4{
        static_cast<float>(start), static_cast<float>(slope),
        static_cast<float>(math::Square(minimum)),
        static_cast<float>(math::Max(math::Square(end), MinEndDistanceSquared))};
}

bool IsInstanceInDrawDistance(const shader::ShaderFloat4& distances,
                              double distanceSquared) noexcept {
    return (distances.z <= 0.0f || distanceSquared >= distances.z) &&
           (distances.w <= 0.0f || distanceSquared <= distances.w);
}

GpuInstanceGroups::GpuInstanceGroups(Allocator& allocator, uint32 elementLimit,
                                     uint32 frameSlots) noexcept
    : numberOf_(allocator), splineOf_(allocator), groups_(allocator),
      numbers_(allocator, math::Min(elementLimit, FloatIntegerLimit) / InstanceGroupFloat4Count,
               frameSlots),
      customRanges_(allocator, math::Min(elementLimit, FloatIntegerLimit), frameSlots),
      values_(allocator), custom_(allocator), dirtyValues_(allocator), dirtyCustom_(allocator) {
}

Result<void> GpuInstanceGroups::Reserve(usize sceneRows, const UpdateBounds& bounds) noexcept {
    Result<void> reserved = numbers_.Reserve(bounds.placed, bounds.removed);
    if (reserved) {
        reserved = customRanges_.Reserve(
            bounds.placed + bounds.splinesPlaced + bounds.primitiveDataPlaced,
            bounds.removed + bounds.splinesRemoved + bounds.primitiveDataRemoved);
    }

    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    // 가장 낮은 빈 자리부터 주므로 끝은 지금 끝 + 새로 줄 수를 넘지 않는다.
    const usize numbers =
        math::Min<usize>(numbers_.HighWater() + bounds.placed, numbers_.Capacity());
    const usize custom = math::Min<usize>(customRanges_.HighWater() + bounds.customElements +
                                              bounds.splinesPlaced * SplineMeshElementCount +
                                              bounds.primitiveDataElements,
                                          customRanges_.Capacity());
    ensure(numberOf_, sceneRows);
    ensure(splineOf_, sceneRows);
    ensure(groups_, numbers);
    ensure(values_, numbers * InstanceGroupFloat4Count);
    ensure(custom_, custom);
    ensure(dirtyValues_, dirtyValues_.Size() + bounds.writes);
    ensure(dirtyCustom_, dirtyCustom_.Size() + bounds.writes);
    return reserved;
}

void GpuInstanceGroups::Begin(usize sceneRows, uint64 frame) noexcept {
    numbers_.ReturnReleased(frame);
    customRanges_.ReturnReleased(frame);
    const usize old = numberOf_.Size();
    (void)numberOf_.TryResize(sceneRows);
    (void)splineOf_.TryResize(sceneRows);
    for (usize row = old; row < sceneRows; ++row) {
        numberOf_[row] = NoGroup;
        splineOf_[row] = NoSplineMeshElement;
    }
}

void GpuInstanceGroups::Finish() noexcept {
    // 올리지 못한 프레임이 이어져도 목록은 테이블 크기를 넘지 않는다.
    MergeElementRanges(dirtyValues_);
    MergeElementRanges(dirtyCustom_);
}

const GpuInstanceGroupRows* GpuInstanceGroups::Find(uint32 sceneRow) const noexcept {
    const uint32 number = sceneRow < numberOf_.Size() ? numberOf_[sceneRow] : NoGroup;
    return number != NoGroup ? &groups_[number] : nullptr;
}

bool GpuInstanceGroups::CanPlace(bool isNew, uint32 customElements) const noexcept {
    return (!isNew || numbers_.CanTake(1)) &&
           (customElements == 0 || customRanges_.CanTake(customElements));
}

void GpuInstanceGroups::Place(uint32 sceneRow, const ElementRange& rows, uint32 customDataCount,
                              uint64 frame) noexcept {
    uint32 number = numberOf_[sceneRow];
    if (number == NoGroup) {
        number = numbers_.Take(1);
        numberOf_[sceneRow] = number;
        ++live_;
        (void)groups_.TryResize(numbers_.HighWater());
        (void)values_.TryResize(groups_.Size() * InstanceGroupFloat4Count);
    } else if (groups_[number].custom.count != 0) {
        customRanges_.Release(groups_[number].custom, frame);
    }

    GpuInstanceGroupRows& group = groups_[number];
    group.rows = rows;
    group.number = number;
    group.customDataCount = customDataCount;
    group.elementsPerSlot = (customDataCount + FloatsPerElement - 1) / FloatsPerElement;
    group.custom = ElementRange{0, rows.count * group.elementsPerSlot};
    if (group.custom.count != 0) {
        group.custom.first = customRanges_.Take(group.custom.count);
        (void)custom_.TryResize(customRanges_.HighWater());
    }
}

void GpuInstanceGroups::Remove(uint32 sceneRow, uint64 frame) noexcept {
    if (Find(sceneRow) == nullptr) {
        return;
    }

    const uint32 number = numberOf_[sceneRow];
    numberOf_[sceneRow] = NoGroup;
    --live_;
    if (groups_[number].custom.count != 0) {
        customRanges_.Release(groups_[number].custom, frame);
    }

    numbers_.Release(ElementRange{number, 1}, frame);
    groups_[number] = GpuInstanceGroupRows{};
}

void GpuInstanceGroups::WriteValues(const RenderScene& scene, uint32 sceneRow) noexcept {
    const GpuInstanceGroupRows* group = Find(sceneRow);
    const RenderInstanceGroup* source = scene.InstanceGroup(sceneRow);
    if (group == nullptr || source == nullptr) {
        return;
    }

    const RenderLocalBounds& bounds = source->LocalBounds();
    const Mat4d& current = scene.LocalToWorld(sceneRow);
    const Mat4d& previous = scene.PreviousLocalToWorld(sceneRow);
    const Vec3d previousHigh = GpuScenePositionHigh(previous.GetTranslation());
    shader::ShaderFloat4* out = values_.Data() + usize{group->number} * InstanceGroupFloat4Count;
    out[InstanceGroupDistanceFloat4] =
        InstanceGroupDistances(source->Values(), scene.ViewDistanceScale());
    out[InstanceGroupRowsFloat4] = {static_cast<float>(group->rows.first),
                                    static_cast<float>(group->custom.first),
                                    static_cast<float>(group->customDataCount), 0.0f};
    out[InstanceGroupBoundsCenterFloat4] =
        GpuScenePositionFloat4(bounds.center, static_cast<float>(bounds.sphereRadius));
    WriteGpuSceneMatrixColumns(current, GpuScenePositionHigh(current.GetTranslation()),
                               out + InstanceGroupMatrixFloat4);
    out[InstanceGroupBoundsExtentFloat4] = GpuScenePositionFloat4(bounds.extent, 0.0f);
    out[InstanceGroupPreviousPositionFloat4] = GpuScenePositionFloat4(previousHigh, 0.0f);
    WriteGpuSceneMatrixColumns(previous, previousHigh, out + InstanceGroupPreviousMatrixFloat4);
    (void)dirtyValues_.TryPushBack(ElementRange{group->number, 1});
}

void GpuInstanceGroups::WriteCustom(const RenderInstanceGroup& group, uint32 sceneRow,
                                    uint32 firstSlot, uint32 count) noexcept {
    const GpuInstanceGroupRows* rows = Find(sceneRow);
    if (rows == nullptr || rows->elementsPerSlot == 0 || count == 0 ||
        rows->customDataCount != group.Values().customDataCount) {
        return;
    }

    const uint32 first = rows->custom.first + firstSlot * rows->elementsPerSlot;
    shader::ShaderFloat4* out = custom_.Data() + first;
    for (uint32 slot = firstSlot; slot < firstSlot + count; ++slot) {
        PackFloats(group.CustomData(slot), rows->elementsPerSlot, out);
        out += rows->elementsPerSlot;
    }

    (void)dirtyCustom_.TryPushBack(ElementRange{first, count * rows->elementsPerSlot});
}

bool GpuInstanceGroups::CanPlaceSpline() const noexcept {
    return customRanges_.CanTake(SplineMeshElementCount);
}

void GpuInstanceGroups::PlaceSpline(uint32 sceneRow) noexcept {
    splineOf_[sceneRow] = customRanges_.Take(SplineMeshElementCount);
    (void)custom_.TryResize(customRanges_.HighWater());
}

void GpuInstanceGroups::RemoveSpline(uint32 sceneRow, uint64 frame) noexcept {
    const uint32 first = SplineElementOf(sceneRow);
    if (first == NoSplineMeshElement) {
        return;
    }

    customRanges_.Release(ElementRange{first, SplineMeshElementCount}, frame);
    splineOf_[sceneRow] = NoSplineMeshElement;
}

void GpuInstanceGroups::WriteSpline(const RenderScene& scene, uint32 sceneRow) noexcept {
    const uint32 first = SplineElementOf(sceneRow);
    const RenderSplineMeshDesc* current = scene.SplineMesh(sceneRow);
    if (first == NoSplineMeshElement || current == nullptr) {
        return;
    }

    PackSplineMesh(*current, custom_.Data() + first);
    PackSplineMesh(*scene.PreviousSplineMesh(sceneRow),
                   custom_.Data() + first + SplineMeshFloat4Count);
    (void)dirtyCustom_.TryPushBack(ElementRange{first, SplineMeshElementCount});
}

uint32 GpuInstanceGroups::PrimitiveDataElements(const RowCustomPrimitiveData* data) noexcept {
    if (data == nullptr) {
        return 0;
    }

    const usize floats = math::Max(data->Current().Size(), data->Previous().Size());
    return static_cast<uint32>((floats + FloatsPerElement - 1) / FloatsPerElement) * 2u;
}

GpuInstanceGroups::PrimitiveDataPlacement
GpuInstanceGroups::PlacePrimitiveData(const RowCustomPrimitiveData* data, uint64 frame,
                                      ElementRange& held) noexcept {
    const uint32 needed = PrimitiveDataElements(data);
    if (needed <= held.count && (needed != 0 || held.count == 0)) {
        return PrimitiveDataPlacement::Kept;
    }

    if (needed != 0 && !customRanges_.CanTake(needed)) {
        return PrimitiveDataPlacement::Full;
    }

    RemovePrimitiveData(held, frame);
    if (needed != 0) {
        held = ElementRange{customRanges_.Take(needed), needed};
        (void)custom_.TryResize(customRanges_.HighWater());
    }

    return PrimitiveDataPlacement::Moved;
}

void GpuInstanceGroups::RemovePrimitiveData(ElementRange& held, uint64 frame) noexcept {
    if (held.count != 0) {
        customRanges_.Release(held, frame);
        held = ElementRange{};
    }
}

void GpuInstanceGroups::WritePrimitiveData(const RowCustomPrimitiveData* data,
                                           const ElementRange& held) noexcept {
    if (data == nullptr || held.count == 0) {
        return;
    }

    const uint32 half = held.count / 2u;
    PackFloats(data->Current(), half, custom_.Data() + held.first);
    PackFloats(data->Previous(), half, custom_.Data() + held.first + half);
    (void)dirtyCustom_.TryPushBack(held);
}

SceneTableContents GpuInstanceGroups::Values() const noexcept {
    SceneTableContents contents;
    contents.bytes = Span<const uint8>(reinterpret_cast<const uint8*>(values_.Data()),
                                       values_.Size() * sizeof(shader::ShaderFloat4));
    contents.dirty = dirtyValues_.View();
    contents.strideBytes = InstanceGroupFloat4Count * sizeof(shader::ShaderFloat4);
    contents.format = graphics::PixelFormat::RGBA32Float;
    contents.name = "InstanceGroupData";
    return contents;
}

SceneTableContents GpuInstanceGroups::Custom() const noexcept {
    SceneTableContents contents;
    contents.bytes = Span<const uint8>(reinterpret_cast<const uint8*>(custom_.Data()),
                                       custom_.Size() * sizeof(shader::ShaderFloat4));
    contents.dirty = dirtyCustom_.View();
    contents.strideBytes = sizeof(shader::ShaderFloat4);
    contents.format = graphics::PixelFormat::RGBA32Float;
    contents.name = "InstanceCustomData";
    return contents;
}

} // namespace rocks::render
