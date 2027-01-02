#include <Renderer/VirtualShadowMeshReference.h>

#include "PolyteReferenceTransform.h"
#include "VirtualShadowPageCells.h"

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/VirtualShadowMeshLayout.h>

namespace rocks::render {

namespace virtual_shadow_mesh_reference {

using namespace virtual_shadow_cells;
using platform::PlatformMath;

// 거친 페이지뿐인 자리에서 빼는 물체의 반지름(texel)이다(5.2절).
constexpr double CoarseStaticRadius = 1.0;
constexpr double CoarseDynamicRadius = 16.0;

// 값 하나가 한계의 어느 쪽인가다. 둘 다 거짓이면 그 물체는 빠진다.
struct Answer {
    bool possible = true;
    bool certain = true;

    void Require(bool loose, bool strict) noexcept {
        possible = possible && loose;
        certain = certain && strict;
    }
};

// 물체 하나다. 자리는 world(cm)다.
struct Object {
    Vec3d corners[8];
    Vec3d center;
    // 상자의 반지름(cm)이다.
    double radius = 0.0;
    // 그리기 거리의 제곱(최소, 끝)이다. 0이면 없다.
    double least = 0.0;
    double most = 0.0;
};

// 양 끝을 포함하는 페이지 사각형이다.
struct PageRect {
    int32 low[2] = {};
    int32 high[2] = {};

    bool IsEmpty() const noexcept {
        return low[0] > high[0] || low[1] > high[1];
    }
};

// 페이지 하나의 가로세로 칸(받는 곳 mask의 한 칸) 수다.
constexpr int32 PageCells = layout::VirtualShadowMaskCells;

// 한 mip에서 물체가 덮는 사각형(16 texel 칸)이다. 모서리마다 오차 안의 두 자리를 갖는다.
struct FuzzyRect {
    int32 low[2][2] = {};
    int32 high[2][2] = {};
};

// 양 끝을 포함하는 칸 사각형이다.
struct CellRect {
    int32 low[2] = {};
    int32 high[2] = {};
};

// 칸 사각형에서 페이지 사각형 안의 몫이다.
CellRect ClipToPages(const CellRect& cells, const PageRect& pages) noexcept {
    CellRect clipped;
    for (uint32 axis = 0; axis < 2; ++axis) {
        clipped.low[axis] = math::Max(cells.low[axis], pages.low[axis] * PageCells);
        clipped.high[axis] =
            math::Min(cells.high[axis], pages.high[axis] * PageCells + PageCells - 1);
    }

    return clipped;
}

Object LoadObject(const VirtualShadowMeshReferenceInputs& inputs, uint32 row) noexcept {
    const shader::ShaderFloat4* const entry =
        inputs.scene.Data() + usize{row} * GpuSceneInstanceFloat4Count;
    const polyte_reference::Transform transform = polyte_reference::LoadTransform(entry);
    const auto place = [&transform](const Vec3d& local) noexcept {
        return transform.position + Vec3d(Dot(local, transform.columns[0]) + transform.offset.x,
                                          Dot(local, transform.columns[1]) + transform.offset.y,
                                          Dot(local, transform.columns[2]) + transform.offset.z);
    };
    // 축마다의 배율은 그 축의 단위 벡터가 옮겨 간 길이다.
    const Vec3d origin = place(Vec3d());
    const double scale[3] = {(place(Vec3d(1.0, 0.0, 0.0)) - origin).Length(),
                             (place(Vec3d(0.0, 1.0, 0.0)) - origin).Length(),
                             (place(Vec3d(0.0, 0.0, 1.0)) - origin).Length()};
    const Vec3d half = polyte_reference::Load(entry[GpuSceneBoundsExtentFloat4]);
    const Vec3d middle = polyte_reference::Load(entry[GpuSceneBoundsCenterFloat4]);
    const double pad = entry[GpuSceneBoundsPadFloat4].x;
    const auto widened = [pad](double extent, double axis) noexcept {
        return axis > 0.0 ? extent + pad / axis : extent;
    };
    const Vec3d extent(widened(half.x, scale[0]), widened(half.y, scale[1]),
                       widened(half.z, scale[2]));
    Object object;
    object.center = place(middle);
    object.radius = Vec3d(extent.x * scale[0], extent.y * scale[1], extent.z * scale[2]).Length();
    for (uint32 corner = 0; corner < 8; ++corner) {
        object.corners[corner] = place(middle + Vec3d((corner & 1) != 0 ? extent.x : -extent.x,
                                                      (corner & 2) != 0 ? extent.y : -extent.y,
                                                      (corner & 4) != 0 ? extent.z : -extent.z));
    }

    // 양수면 묶음 번호 + 1이다.
    const float link = entry[GpuSceneBoundsExtentFloat4].w;
    if (link > 0.0f) {
        const shader::ShaderFloat4& limits =
            inputs.instanceGroups[(static_cast<usize>(link) - 1) * InstanceGroupFloat4Count +
                                  InstanceGroupDistanceFloat4];
        object.least = limits.z;
        object.most = limits.w;
    }

    return object;
}

// 광원을 보는 카메라 가운데 하나에서라도 그리기 거리 안인가다.
Answer InDrawDistance(const VirtualShadowMeshReferenceInputs& inputs, const Object& object,
                      const VirtualShadowMeshLight& light) noexcept {
    Answer answer;
    if (light.cameraCount == 0 || (object.least <= 0.0 && object.most <= 0.0)) {
        return answer;
    }

    answer = Answer{false, false};
    for (uint32 index = 0; index < light.cameraCount; ++index) {
        const shader::ShaderFloat3& offset = inputs.draws.cameras[light.firstCamera + index];
        const Vec3d camera = inputs.camera + polyte_reference::Load(offset);
        const Vec3d away = object.center - camera;
        const double squared = Dot(away, away);
        const double slack = inputs.relativeTolerance * squared;
        Answer one;
        one.Require(object.least <= 0.0 || squared + slack >= object.least,
                    object.least <= 0.0 || squared - slack >= object.least);
        one.Require(object.most <= 0.0 || squared - slack <= object.most,
                    object.most <= 0.0 || squared + slack <= object.most);
        answer.possible = answer.possible || one.possible;
        answer.certain = answer.certain || one.certain;
    }

    return answer;
}

// 물체를 맵에 투영한 사각형(mip 0의 texel)이다.
struct Projected {
    Answer visible;
    Vec2d low;
    Vec2d high;
    // 반지름(mip 0의 texel)이다.
    double radius = 0.0;
    // 맵을 읽는 표면들보다 광원에 가까운 데가 있는가다. 동적 층만 본다(10.10절).
    Answer beforeEnd;
};

Projected Project(const VirtualShadowMap& map, const Object& object, double tolerance) noexcept {
    Projected out;
    double nearest = 1.0e300;
    double farthest = -1.0e300;
    double beyond[4] = {1.0e300, 1.0e300, 1.0e300, 1.0e300};
    double depth = -1.0e300;
    double magnitude = 1.0;
    out.low = Vec2d(1.0e300, 1.0e300);
    out.high = Vec2d(-1.0e300, -1.0e300);
    for (const Vec3d& corner : object.corners) {
        const Vec4d clip = VirtualShadowClipOf(map.projection, corner);
        nearest = math::Min(nearest, clip.w);
        farthest = math::Max(farthest, clip.w);
        depth = math::Max(depth, clip.z / clip.w);
        magnitude = math::Max(magnitude, math::Abs(clip.x) + math::Abs(clip.y) + math::Abs(clip.w));
        const double sides[4] = {clip.x - clip.w, clip.y - clip.w, -clip.x - clip.w,
                                 -clip.y - clip.w};
        for (uint32 side = 0; side < 4; ++side) {
            beyond[side] = math::Min(beyond[side], sides[side]);
        }

        const Vec2d texel = VirtualShadowTexelOf(clip);
        out.low = Vec2d(math::Min(out.low.x, texel.x), math::Min(out.low.y, texel.y));
        out.high = Vec2d(math::Max(out.high.x, texel.x), math::Max(out.high.y, texel.y));
    }

    const double slack = tolerance * magnitude;
    for (const double side : beyond) {
        out.visible.Require(side <= slack, side <= -slack);
    }

    if (map.clipmap) {
        // 가까운 면의 앞은 빼지 않는다.
        out.visible.Require(depth > -tolerance, depth > tolerance);
        out.beforeEnd.Require(depth > map.dynamicDepthEnd - tolerance,
                              depth > map.dynamicDepthEnd + tolerance);
    } else {
        const double nearZ = map.projection.nearZ;
        out.visible.Require(farthest > nearZ - slack, farthest > nearZ + slack);
        if (nearest <= 0.0 && farthest > 0.0) {
            const double texels = layout::VirtualShadowMapTexels;
            out.low = Vec2d(0.0, 0.0);
            out.high = Vec2d(texels, texels);
        }
    }

    const double distance = (object.center - map.projection.origin).Length();
    out.radius = object.radius / VirtualShadowTexelSize(map.projection, math::Max(distance, 1.0));
    return out;
}

// 사각형이 mip의 texel 가운데를 덮는 범위다. 하나도 덮지 않으면 거짓이다.
Answer CoverTexels(const Projected& box, uint32 mip, double tolerance, FuzzyRect& out) noexcept {
    const double side = layout::VirtualShadowMapTexels >> mip;
    const double shrink = 1.0 / static_cast<double>(1u << mip);
    const double low[2] = {box.low.x * shrink, box.low.y * shrink};
    const double high[2] = {box.high.x * shrink, box.high.y * shrink};
    Answer answer;
    for (uint32 axis = 0; axis < 2; ++axis) {
        int64 first[2] = {};
        int64 last[2] = {};
        for (uint32 strict = 0; strict < 2; ++strict) {
            // 첫 번째가 넓은 쪽이다.
            const double slack = strict != 0 ? tolerance : -tolerance;
            const double from = math::Clamp(low[axis], 0.0, side) + 0.5 + slack;
            const double to = math::Clamp(high[axis], 0.0, side) - 0.5 - slack;
            // 셰이더의 정수 변환은 0쪽으로 버린다. −0.5도 0이 된다.
            first[strict] = math::Max(math::FloorToInt64(from), int64{0});
            last[strict] = math::Min(to < 0.0 ? int64{0} : math::FloorToInt64(to),
                                     static_cast<int64>(side) - 1);
            out.low[axis][strict] =
                static_cast<int32>(first[strict] / layout::VirtualShadowMaskCellTexels);
            out.high[axis][strict] =
                static_cast<int32>(last[strict] / layout::VirtualShadowMaskCellTexels);
        }

        answer.Require(first[0] <= last[0], first[1] <= last[1]);
    }

    return answer;
}

class Builder {
public:
    Builder(const VirtualShadowMeshReferenceInputs& inputs,
            Array<VirtualShadowMeshReferenceItem>& out) noexcept
        : inputs_(inputs), out_(out), windows_(out.GetAllocator()) {
    }

    Result<void> Add(const VirtualShadowMeshCandidate& listed) noexcept;

private:
    // 사각형 하나에서 나온 창이다. variants는 이 창을 낸 사각형의 수다.
    struct Window {
        uint32 size = 0;
        uint32 word = 0;
        uint32 variants = 0;
    };

    Result<void> AddMip(const VirtualShadowMeshCandidate& candidate, uint32 number, uint32 mip,
                        const Projected& box) noexcept;
    PageRect DrawRect(uint32 number, uint32 mip) const noexcept;
    bool HasDetail(const VirtualShadowMap& map, uint32 mip, const PageRect& rect) const noexcept;
    bool IsRead(const VirtualShadowMap& map, const CellRect& cells) const noexcept;
    Answer DrawsSize(const VirtualShadowMap& map, const Projected& box, uint32 mip, bool detail,
                     bool still) const noexcept;
    Result<void> AddWindows(const VirtualShadowMap& map, uint32 mip, const PageRect& rect,
                            bool still) noexcept;

    const VirtualShadowMeshReferenceInputs& inputs_;
    Array<VirtualShadowMeshReferenceItem>& out_;
    Array<Window> windows_;
};

Result<void> Builder::Add(const VirtualShadowMeshCandidate& listed) noexcept {
    const VirtualShadowMeshLight& light = inputs_.draws.lights[listed.light];
    const uint32 row = listed.row & polyte_layout::PolyteRowMask;
    const Object object = LoadObject(inputs_, row);
    const float disableDistanceSquared =
        inputs_.scene[usize{row} * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].y;
    VirtualShadowMeshCandidate candidate = listed;
    const Answer near = InDrawDistance(inputs_, object, light);
    if (!near.possible) {
        return Result<void>::Success();
    }

    for (uint32 bit = 0; bit < 32; ++bit) {
        if ((candidate.maps >> bit & 1u) == 0) {
            continue;
        }

        const uint32 number = light.firstMap + bit;
        const VirtualShadowMap& map = inputs_.maps[number];
        candidate.row = VirtualShadowRowInMap(listed.row, disableDistanceSquared, map);
        Projected box = Project(map, object, inputs_.relativeTolerance);
        if ((candidate.row & polyte_layout::PolyteAlwaysVisible) != 0) {
            // 늘 보이는 물체는 맵 전체를 덮는 것으로 본다.
            const double texels = layout::VirtualShadowMapTexels;
            box.visible = Answer{};
            box.beforeEnd = Answer{};
            box.low = Vec2d(-texels, -texels);
            box.high = Vec2d(2.0 * texels, 2.0 * texels);
            // 작아서 빠지지도 않는다.
            box.radius = texels;
        }

        box.visible.Require(near.possible, near.certain);
        if (!box.visible.possible) {
            continue;
        }

        for (uint32 mip = map.firstMip; mip <= LastMipOf(map); ++mip) {
            if (auto added = AddMip(candidate, number, mip, box); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

PageRect Builder::DrawRect(uint32 number, uint32 mip) const noexcept {
    const uint32* const words =
        inputs_.flags.Data() + number * layout::VirtualShadowMapRectWords +
        (mip * layout::VirtualShadowRectKinds + layout::VirtualShadowRectDraw) *
            layout::VirtualShadowRectWords;
    PageRect rect;
    if (words[2] == 0) {
        rect.low[0] = 1;
        return rect;
    }

    for (uint32 axis = 0; axis < 2; ++axis) {
        rect.low[axis] = static_cast<int32>(layout::VirtualShadowMapPages - words[axis]);
        rect.high[axis] = static_cast<int32>(words[axis + 2]) - 1;
    }

    return rect;
}

// 피라미드는 사각형이 2 × 2칸 안에 드는 가장 또렷한 단을 읽으므로 둘레의 페이지까지 본다.
bool Builder::HasDetail(const VirtualShadowMap& map, uint32 mip,
                        const PageRect& rect) const noexcept {
    uint32 shift = 0;
    while ((rect.high[0] >> shift) - (rect.low[0] >> shift) > 1 ||
           (rect.high[1] >> shift) - (rect.low[1] >> shift) > 1) {
        ++shift;
    }

    for (int32 y = rect.low[1] >> shift << shift; y < ((rect.high[1] >> shift) + 1) << shift; ++y) {
        for (int32 x = rect.low[0] >> shift << shift; x < ((rect.high[0] >> shift) + 1) << shift;
             ++x) {
            const uint32 cell =
                FlagCellOf(map, mip, mip, static_cast<uint32>(x), static_cast<uint32>(y));
            if ((inputs_.flags[cell] & layout::VirtualShadowPageDetail) != 0) {
                return true;
            }
        }
    }

    return false;
}

// 받는 곳 mask의 피라미드는 사각형이 8 × 8칸 안에 드는 가장 또렷한 단을 읽으므로 둘레의 칸까지
// 본다. 위의 단에는 페이지가 있는 자리의 칸만 들어 있다.
bool Builder::IsRead(const VirtualShadowMap& map, const CellRect& cells) const noexcept {
    uint32 shift = 0;
    while ((cells.high[0] >> shift) - (cells.low[0] >> shift) >= PageCells ||
           (cells.high[1] >> shift) - (cells.low[1] >> shift) >= PageCells) {
        ++shift;
    }

    int32 low[2] = {};
    int32 high[2] = {};
    for (uint32 axis = 0; axis < 2; ++axis) {
        low[axis] = cells.low[axis] >> shift << shift;
        high[axis] = (((cells.high[axis] >> shift) + 1) << shift) - 1;
    }

    for (int32 y = low[1]; y <= high[1]; ++y) {
        for (int32 x = low[0]; x <= high[0]; ++x) {
            const uint32 page =
                static_cast<uint32>(y / PageCells) * SideOf(0) + static_cast<uint32>(x / PageCells);
            const uint32 bit = static_cast<uint32>(y % PageCells * PageCells + x % PageCells);
            const uint32 word =
                inputs_.flags[map.mask + page * layout::VirtualShadowMaskWords + bit / 32];
            if ((word >> (bit % 32) & 1u) != 0 &&
                (shift == 0 ||
                 (inputs_.table[map.table + page] & layout::VirtualShadowTableHere) != 0)) {
                return true;
            }
        }
    }

    return false;
}

Answer Builder::DrawsSize(const VirtualShadowMap& map, const Projected& box, uint32 mip,
                          bool detail, bool still) const noexcept {
    Answer answer;
    const double coarse = still ? CoarseStaticRadius : CoarseDynamicRadius;
    const double radius = box.radius / static_cast<double>(1u << mip);
    const double slack = inputs_.relativeTolerance * radius;
    answer.Require(detail || radius + slack >= coarse, detail || radius - slack >= coarse);
    // 캐시하는 맵에서는 texel 하나보다 작은 물체도 빼지 않는다.
    if (!map.usesStaticLayer) {
        answer.Require((radius + slack) * 2.0 >= 1.0, (radius - slack) * 2.0 >= 1.0);
    }

    return answer;
}

Result<void> Builder::AddWindows(const VirtualShadowMap& map, uint32 mip, const PageRect& rect,
                                 bool still) noexcept {
    constexpr int32 Cell = static_cast<int32>(layout::VirtualShadowLargeWindowPages);
    const uint32 draws =
        still ? layout::VirtualShadowTableDrawStatic : layout::VirtualShadowTableDrawDynamic;
    for (int32 cellY = rect.low[1] / Cell; cellY <= rect.high[1] / Cell; ++cellY) {
        for (int32 cellX = rect.low[0] / Cell; cellX <= rect.high[0] / Cell; ++cellX) {
            IntVec2 low(Cell * 8, Cell * 8);
            IntVec2 high(-1, -1);
            for (int32 y = math::Max(rect.low[1], cellY * Cell);
                 y <= math::Min(rect.high[1], cellY * Cell + Cell - 1); ++y) {
                for (int32 x = math::Max(rect.low[0], cellX * Cell);
                     x <= math::Min(rect.high[0], cellX * Cell + Cell - 1); ++x) {
                    const uint32 entry = inputs_.table[CellOf(map, mip, static_cast<uint32>(x),
                                                              static_cast<uint32>(y))];
                    if ((entry & draws) != 0) {
                        low = IntVec2(math::Min(low.x, x), math::Min(low.y, y));
                        high = IntVec2(math::Max(high.x, x), math::Max(high.y, y));
                    }
                }
            }

            if (high.x < 0) {
                continue;
            }

            const uint32 width = static_cast<uint32>(high.x - low.x) + 1;
            const uint32 height = static_cast<uint32>(high.y - low.y) + 1;
            const uint32 side = math::Max(width, height);
            Window window;
            window.size = side <= layout::VirtualShadowSmallWindowPages    ? 0u
                          : side <= layout::VirtualShadowMiddleWindowPages ? 1u
                                                                           : 2u;
            window.word = static_cast<uint32>(low.x) |
                          static_cast<uint32>(low.y) << layout::VirtualShadowMeshWindowPageYShift |
                          (width - 1) << layout::VirtualShadowMeshWindowWidthShift |
                          (height - 1) << layout::VirtualShadowMeshWindowHeightShift |
                          (still ? layout::VirtualShadowPoolStaticLayer
                                 : layout::VirtualShadowPoolDynamicLayer)
                              << layout::VirtualShadowMeshWindowLayerShift |
                          mip << layout::VirtualShadowMeshWindowMipShift;
            window.variants = 1;
            bool found = false;
            for (Window& before : windows_) {
                if (before.word == window.word) {
                    ++before.variants;
                    found = true;
                }
            }

            if (!found) {
                if (auto pushed = windows_.TryPushBack(window); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Builder::AddMip(const VirtualShadowMeshCandidate& candidate, uint32 number, uint32 mip,
                             const Projected& box) noexcept {
    const VirtualShadowMap& map = inputs_.maps[number];
    // 정적 층을 쓰지 않는 맵은 모두 읽는 층에 그린다.
    const bool still =
        map.usesStaticLayer && (candidate.row & polyte_layout::PolyteDrawsStatic) != 0;
    FuzzyRect fuzzy;
    Answer covered = CoverTexels(box, mip, inputs_.texelTolerance, fuzzy);
    if (!still && CullsByVirtualShadowMask(map)) {
        covered.Require(box.beforeEnd.possible, box.beforeEnd.certain);
    }

    if (!covered.possible) {
        return Result<void>::Success();
    }

    // 네 모서리가 저마다 어느 쪽 칸에 들지 모르므로 모든 짝을 본다. 대부분은 짝이 모두 같다.
    windows_.Clear();
    const PageRect drawn = DrawRect(number, mip);
    uint32 variants = 0;
    uint32 sure = 0;
    for (uint32 choice = 0; choice < 16; ++choice) {
        PageRect rect;
        CellRect cells;
        bool repeated = false;
        for (uint32 axis = 0; axis < 2; ++axis) {
            const uint32 lowSide = choice >> axis & 1u;
            const uint32 highSide = choice >> (axis + 2) & 1u;
            repeated = repeated || (lowSide != 0 && fuzzy.low[axis][0] == fuzzy.low[axis][1]) ||
                       (highSide != 0 && fuzzy.high[axis][0] == fuzzy.high[axis][1]);
            cells.low[axis] = fuzzy.low[axis][lowSide];
            cells.high[axis] = fuzzy.high[axis][highSide];
            rect.low[axis] = math::Max(cells.low[axis] / PageCells, drawn.low[axis]);
            rect.high[axis] = math::Min(cells.high[axis] / PageCells, drawn.high[axis]);
        }

        if (repeated) {
            continue;
        }

        ++variants;
        if (rect.IsEmpty() ||
            (!still && CullsByVirtualShadowMask(map) && !IsRead(map, ClipToPages(cells, rect)))) {
            continue;
        }

        const Answer sized = DrawsSize(map, box, mip, HasDetail(map, mip, rect), still);
        if (!sized.possible) {
            continue;
        }

        sure += sized.certain ? 1u : 0u;
        if (auto added = AddWindows(map, mip, rect, still); !added) {
            return added;
        }
    }

    for (const Window& window : windows_) {
        VirtualShadowMeshReferenceItem item;
        item.row = candidate.row & polyte_layout::PolyteRowMask;
        item.window = window.word;
        item.map = number;
        item.certain = box.visible.certain && covered.certain && sure == variants &&
                       window.variants == variants;
        for (const uint32 draw :
             inputs_.draws.drawLists.Slice(candidate.firstDraw, candidate.drawCount)) {
            item.slot = draw * layout::VirtualShadowMeshWindowSizes + window.size;
            if (auto pushed = out_.TryPushBack(item); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace virtual_shadow_mesh_reference

Result<void> ExpandVirtualShadowMeshRuns(const VirtualShadowMeshDrawView& draws,
                                         Array<VirtualShadowMeshCandidate>& out) noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    usize nextRun = 0;
    for (usize number = 0; number < draws.batches.Size(); ++number) {
        const uint32 batch = draws.batches[number];
        const uint32 count = batch & InstanceRun::CountMask;
        if (count == 0 || batch >> InstanceRun::CountBits != nextRun ||
            count > draws.runs.Size() - nextRun) {
            return corrupt();
        }

        uint32 filled = 0;
        for (const InstanceRun& run : draws.runs.Slice(nextRun, count)) {
            if (run.Count() == 0 || run.Prefix() != filled ||
                run.Count() > InstanceRun::BatchSize - filled ||
                run.Payload() >= draws.groups.Size()) {
                return corrupt();
            }

            const VirtualShadowMeshGroup& group = draws.groups[run.Payload()];
            for (uint32 index = 0; index < run.Count(); ++index) {
                if (auto pushed = out.TryPushBack(VirtualShadowMeshCandidate{
                        (run.FirstRow() + index) | group.flags, group.light, run.mask,
                        group.firstDraw, group.drawCount});
                    !pushed) {
                    return pushed;
                }
            }

            filled += run.Count();
        }

        nextRun += count;
        if (filled != InstanceRun::BatchSize && number + 1 != draws.batches.Size()) {
            return corrupt();
        }
    }

    return nextRun == draws.runs.Size() ? Result<void>::Success() : corrupt();
}

Result<void> BuildVirtualShadowMeshReference(const VirtualShadowMeshReferenceInputs& inputs,
                                             Array<VirtualShadowMeshReferenceItem>& out) noexcept {
    Array<VirtualShadowMeshCandidate> candidates(out.GetAllocator());
    if (auto expanded = ExpandVirtualShadowMeshRuns(inputs.draws, candidates); !expanded) {
        return expanded;
    }

    virtual_shadow_mesh_reference::Builder builder(inputs, out);
    for (const VirtualShadowMeshCandidate& candidate : candidates) {
        if (auto added = builder.Add(candidate); !added) {
            return added;
        }
    }

    out.Sort([](const VirtualShadowMeshReferenceItem& left,
                const VirtualShadowMeshReferenceItem& right) noexcept {
        if (left.slot != right.slot) {
            return left.slot < right.slot;
        }

        if (left.row != right.row) {
            return left.row < right.row;
        }

        return left.window != right.window ? left.window < right.window : left.map < right.map;
    });
    return Result<void>::Success();
}

} // namespace rocks::render
