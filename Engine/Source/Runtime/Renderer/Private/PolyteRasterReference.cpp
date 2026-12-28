#include <Renderer/PolyteRasterReference.h>

#include "PolyteReferenceTransform.h"
#include "PolyteSkinReference.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <PolyteData/PolytePageView.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace polyte_raster_reference {

namespace layout = polyte_layout;
using platform::PlatformMath;
using polyte_reference::ClipPosition;

// 정점의 반올림(1/512 픽셀)과 float 계산이 가장자리를 옮길 수 있는 폭이다.
constexpr double EdgeTolerance = 1.0 / 128.0;
// 이보다 납작한 삼각형은 반올림이 앞뒤를 바꿀 수 있다.
constexpr double FacingTolerance = 1.0 / 32.0;
constexpr double DepthTolerance = 8.0e-6;

// 화면 (x, y, 1)에 곱하는 식이다.
struct Plane {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    double At(double px, double py) const noexcept {
        return x * px + y * py + z;
    }

    double Slope() const noexcept {
        return PlatformMath::Sqrt(x * x + y * y);
    }
};

struct ScreenTriangle {
    // 안쪽이 양수이고 값은 가장자리까지의 픽셀 거리다.
    Plane edges[3];
    Plane depth;
    // 픽셀 범위다(끝은 포함하지 않는다).
    IntVec2 first;
    IntVec2 end;
    uint32 code = 0;
    bool front = false;
    // 반올림이 앞뒤를 바꿀 수 있다.
    bool flat = false;

    // 가장자리까지의 가장 짧은 거리다.
    double Inside(double px, double py) const noexcept {
        return math::Min(edges[0].At(px, py), math::Min(edges[1].At(px, py), edges[2].At(px, py)));
    }
};

Plane CrossOf(const ClipPosition& a, const ClipPosition& b) noexcept {
    return Plane{a.y * b.w - a.w * b.y, a.w * b.x - a.x * b.w, a.x * b.y - a.y * b.x};
}

Plane Scaled(const Plane& plane, double scale) noexcept {
    return Plane{plane.x * scale, plane.y * scale, plane.z * scale};
}

// clip의 x, y를 픽셀 × w로 바꾼다.
ClipPosition ToPixels(const ClipPosition& clip, IntVec2 size) noexcept {
    return ClipPosition{(clip.x + clip.w) * 0.5 * size.x, (clip.w - clip.y) * 0.5 * size.y, clip.z,
                        clip.w};
}

ScreenTriangle MakeScreenTriangle(const ClipPosition (&corners)[3], IntVec2 size) noexcept {
    ScreenTriangle triangle;
    const ClipPosition points[3] = {ToPixels(corners[0], size), ToPixels(corners[1], size),
                                    ToPixels(corners[2], size)};
    // 가까운 평면에 걸친 삼각형도 맞도록 w로 나누지 않는다.
    Plane weights[3];
    for (uint32 corner = 0; corner < 3; ++corner) {
        weights[corner] = CrossOf(points[(corner + 1) % 3], points[(corner + 2) % 3]);
    }

    const double determinant =
        weights[0].x * points[0].x + weights[0].y * points[0].y + weights[0].z * points[0].w;
    // 화면의 y는 아래로 가므로 양수면 시계 방향, 곧 뒷면이다.
    triangle.front = determinant < 0.0;
    const double sign = triangle.front ? -1.0 : 1.0;
    double longest = 0.0;
    for (uint32 corner = 0; corner < 3; ++corner) {
        const double slope = weights[corner].Slope();
        triangle.edges[corner] = Scaled(weights[corner], slope > 0.0 ? sign / slope : 0.0);
        const double share = points[corner].z / determinant;
        triangle.depth.x += weights[corner].x * share;
        triangle.depth.y += weights[corner].y * share;
        triangle.depth.z += weights[corner].z * share;
    }

    if (!(math::Min(points[0].w, math::Min(points[1].w, points[2].w)) > 0.0)) {
        triangle.end = size;
        return triangle;
    }

    double low[2] = {1.0e30, 1.0e30};
    double high[2] = {-1.0e30, -1.0e30};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const ClipPosition& from = points[corner];
        const ClipPosition& to = points[(corner + 1) % 3];
        const double at[2] = {from.x / from.w, from.y / from.w};
        const double dx = to.x / to.w - at[0];
        const double dy = to.y / to.w - at[1];
        longest = math::Max(longest, dx * dx + dy * dy);
        for (uint32 axis = 0; axis < 2; ++axis) {
            low[axis] = math::Min(low[axis], at[axis]);
            high[axis] = math::Max(high[axis], at[axis]);
        }
    }

    const double area = math::Abs(determinant) / (points[0].w * points[1].w * points[2].w);
    triangle.flat = area < PlatformMath::Sqrt(longest) * FacingTolerance;
    const auto clamped = [](double value, int32 most) noexcept {
        return static_cast<int32>(math::Clamp(value, 0.0, static_cast<double>(most)));
    };
    triangle.first = IntVec2(clamped(low[0] - 1.0, size.x), clamped(low[1] - 1.0, size.y));
    triangle.end = IntVec2(clamped(high[0] + 1.0, size.x), clamped(high[1] + 1.0, size.y));
    return triangle;
}

// 보이는 목록의 삼각형을 차례로 돈다.
class Walker {
public:
    Walker(const PolyteRasterReferenceInputs& inputs, Allocator& allocator) noexcept
        : inputs_(inputs), pages_(allocator), pageOf_(allocator) {
    }

    // visit(const ScreenTriangle&)를 그려야 할 삼각형마다 부른다.
    template <typename Visit>
    Result<void> Run(const Visit& visit) noexcept {
        const usize capacity = inputs_.visible.Size() / layout::PolyteItemWords;
        if (inputs_.softwareClusters > capacity ||
            inputs_.hardwareClusters > capacity - inputs_.softwareClusters) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const uint32 back = static_cast<uint32>(capacity) - inputs_.hardwareClusters;
        auto drawn = Result<void>::Success();
        for (uint32 place = 0; drawn && place < capacity; ++place) {
            if (place < inputs_.softwareClusters || place >= back) {
                drawn = DrawCluster(place, visit);
            }
        }

        return drawn;
    }

private:
    Result<const PolytePageView*> FindPage(uint32 unit) noexcept;

    template <typename Visit>
    Result<void> DrawCluster(uint32 place, const Visit& visit) noexcept;

    const PolyteRasterReferenceInputs& inputs_;
    Array<PolytePageView> pages_;
    HashMap<uint32, uint32> pageOf_;
};

Result<const PolytePageView*> Walker::FindPage(uint32 unit) noexcept {
    using Out = Result<const PolytePageView*>;
    if (const uint32* known = pageOf_.Find(unit)) {
        return Out::Success(&pages_[*known]);
    }

    const usize first = usize{unit} * layout::PolyteRootPageWords;
    if (first >= inputs_.pages.Size()) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    // 루트 page면 뒤에 다른 page가 이어지지만 자리는 모두 page 안을 가리킨다.
    const usize count =
        math::Min(usize{layout::PolyteStreamingPageWords}, inputs_.pages.Size() - first);
    auto page = PolytePageView::Open(inputs_.pages.Slice(first, count), inputs_.sectionCount,
                                     inputs_.boneCount);
    if (!page) {
        return Out::Failure(page.Error());
    }

    const uint32 index = static_cast<uint32>(pages_.Size());
    if (!pages_.TryPushBack(page.Value()) || !pageOf_.FindOrAdd(unit, index)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(&pages_[index]);
}

template <typename Visit>
Result<void> Walker::DrawCluster(uint32 place, const Visit& visit) noexcept {
    const uint32* item = &inputs_.visible[usize{place} * layout::PolyteItemWords];
    const usize row = item[0] & layout::PolyteRowMask;
    const usize entryPlace = row * GpuSceneInstanceFloat4Count;
    if (entryPlace + GpuSceneInstanceFloat4Count > inputs_.scene.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto page = FindPage(item[1] >> layout::PolytePlaceUnitShift);
    if (!page) {
        return Result<void>::Failure(page.Error());
    }

    const PolytePageView& view = *page.Value();
    const uint32 number = item[1] & layout::PolytePlaceClusterBits;
    if (number >= view.ClusterCount()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const shader::ShaderFloat4* entry = &inputs_.scene[entryPlace];
    const polyte_reference::Transform transform = polyte_reference::LoadTransform(entry);
    auto bend = polyte_reference::LoadBend(entry, inputs_.instanceCustomData);
    if (!bend) {
        return Result<void>::Failure(bend.Error());
    }

    const bool negative = (static_cast<uint32>(entry[GpuSceneCurrentPositionFloat4].w) &
                           GpuSceneInstanceFlagNegativeDeterminant) != 0;
    const bool flipped = negative != bend.Value().IsMirrored();
    const uint32 table = static_cast<uint32>(entry[GpuSceneWorldOffsetFloat4].w);
    const PolyteCullCamera& camera = inputs_.view->current;
    const auto pose = polyte_reference::SkinPose::Open(entry, inputs_.skin);
    if (!pose) {
        return Result<void>::Failure(pose.Error());
    }

    const PolytePageCluster cluster = view.Cluster(number);
    for (uint32 range = 0; range < cluster.sectionRangeCount; ++range) {
        const PolyteSectionRange section = view.SectionRange(number, range);
        const usize statePlace = usize{table} + section.section;
        if (table != 0 && statePlace > inputs_.sections.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const uint32 state = table != 0 ? inputs_.sections[statePlace - 1] : 0u;
        if ((state & (layout::PolyteSectionHidden | layout::PolyteSectionMaterialRaster)) != 0) {
            continue;
        }

        const uint32 end = section.firstTriangle + section.triangleCount;
        for (uint32 index = section.firstTriangle; index < end; ++index) {
            uint32 vertices[3] = {};
            view.Triangle(cluster, index, vertices);
            ClipPosition corners[3];
            for (uint32 corner = 0; corner < 3; ++corner) {
                const auto posed = pose.Value().Position(view, cluster, vertices[corner]);
                if (!posed) {
                    return Result<void>::Failure(posed.Error());
                }

                const Vec3d local = bend.Value().DeformPoint(posed.Value());
                corners[corner] = polyte_reference::ToClip(
                    camera, polyte_reference::Translate(transform, camera, local));
            }

            ScreenTriangle triangle = MakeScreenTriangle(corners, camera.viewSize);
            triangle.front = triangle.front != flipped;
            triangle.code = (place + 1) << layout::PolyteVisibilityTriangleBits | index;
            if (triangle.front || triangle.flat || (state & layout::PolyteSectionTwoSided) != 0) {
                visit(triangle);
            }
        }
    }

    return Result<void>::Success();
}

bool IsImageValid(const PolyteRasterReferenceInputs& inputs, usize pixels) noexcept {
    return inputs.view != nullptr && inputs.view->current.viewSize.x > 0 &&
           inputs.view->current.viewSize.y > 0 &&
           pixels == static_cast<usize>(inputs.view->current.viewSize.x) *
                         static_cast<usize>(inputs.view->current.viewSize.y);
}

// 삼각형의 픽셀마다 visit(픽셀 번호, 가장자리까지의 거리, 깊이)를 부른다.
template <typename Visit>
void VisitPixels(const ScreenTriangle& triangle, int32 width, const Visit& visit) noexcept {
    for (int32 y = triangle.first.y; y < triangle.end.y; ++y) {
        for (int32 x = triangle.first.x; x < triangle.end.x; ++x) {
            const double inside = triangle.Inside(x + 0.5, y + 0.5);
            if (inside > -EdgeTolerance) {
                visit(static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x),
                      inside, triangle.depth.At(x + 0.5, y + 0.5));
            }
        }
    }
}

} // namespace polyte_raster_reference

Result<void> DrawPolyteReference(const PolyteRasterReferenceInputs& inputs, Allocator& allocator,
                                 Span<uint64> out) noexcept {
    using namespace polyte_raster_reference;
    if (!IsImageValid(inputs, out.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint64& pixel : out) {
        pixel = 0;
    }

    Walker walker(inputs, allocator);
    return walker.Run([&](const ScreenTriangle& triangle) noexcept {
        VisitPixels(triangle, inputs.view->current.viewSize.x,
                    [&](usize pixel, double inside, double depth) noexcept {
                        if (inside >= 0.0 && depth >= 0.0 && depth <= 1.0) {
                            const uint32 bits =
                                platform::BitCast<uint32>(static_cast<float>(depth));
                            out[pixel] = math::Max(out[pixel], uint64{bits} << 32 | triangle.code);
                        }
                    });
    });
}

Result<PolyteRasterMismatch> ComparePolyteRaster(const PolyteRasterReferenceInputs& inputs,
                                                 Allocator& allocator,
                                                 Span<const uint64> pixels) noexcept {
    using namespace polyte_raster_reference;
    using Out = Result<PolyteRasterMismatch>;
    if (!IsImageValid(inputs, pixels.Size())) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 픽셀마다 확인한 것이다.
    constexpr uint8 SurfaceFound = 1;
    constexpr uint8 DepthWrong = 2;
    constexpr uint8 Missed = 4;
    Array<uint8> marks(allocator);
    if (!marks.TryResize(pixels.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    Walker walker(inputs, allocator);
    auto walked = walker.Run([&](const ScreenTriangle& triangle) noexcept {
        const double slope = triangle.depth.Slope() * EdgeTolerance;
        VisitPixels(triangle, inputs.view->current.viewSize.x,
                    [&](usize pixel, double inside, double depth) noexcept {
                        const uint64 value = pixels[pixel];
                        const double drawn = static_cast<double>(
                            platform::BitCast<float>(static_cast<uint32>(value >> 32)));
                        const double tolerance = slope + DepthTolerance * math::Abs(depth);
                        if (static_cast<uint32>(value) == triangle.code) {
                            // 기울기가 무한히 크면 어떤 깊이든 맞다.
                            const bool wrong = math::Abs(drawn - depth) > tolerance;
                            marks[pixel] |= wrong ? SurfaceFound | DepthWrong : SurfaceFound;
                        }

                        const bool covers = inside > EdgeTolerance && !triangle.flat &&
                                            depth > 0.0 && depth < 1.0 - tolerance;
                        if (covers && depth - tolerance > drawn) {
                            marks[pixel] |= Missed;
                        }
                    });
    });
    if (!walked) {
        return Out::Failure(walked.Error());
    }

    PolyteRasterMismatch mismatch;
    for (usize pixel = 0; pixel < pixels.Size(); ++pixel) {
        const bool drawn = pixels[pixel] != 0;
        mismatch.covered += drawn ? 1u : 0u;
        mismatch.wrongSurface += drawn && (marks[pixel] & SurfaceFound) == 0 ? 1u : 0u;
        mismatch.wrongDepth += (marks[pixel] & DepthWrong) != 0 ? 1u : 0u;
        mismatch.missing += (marks[pixel] & Missed) != 0 ? 1u : 0u;
    }

    return Out::Success(mismatch);
}

} // namespace rocks::render
