// 인스턴스 표면 만들기다(Docs/Design/Navigation 13.2절).
#include <Navigation/NavInstancedSurface.h>

#include "NavBoxCorners.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Navigation/NavigationAllocator.h>
#include <string.h>

namespace rocks {

namespace {

// 인스턴스가 많을 때 수평 격자 한 변의 칸 수다(32 × 32 = NavMaxInstanceCells).
constexpr usize CellGridSide = 32;
static_assert(CellGridSide * CellGridSide == NavMaxInstanceCells);

// 이보다 먼 상자는 원점을 뺀 float 좌표가 넘칠 수 있어 뺀다(cm).
constexpr double MaxCoordinate = 1.0e30;

bool InCoordinateRange(double value) noexcept {
    return math::Abs(value) <= MaxCoordinate;
}

// NaN도 거짓이다(비교가 거짓).
bool InCoordinateRange(const Vec3d& value) noexcept {
    return InCoordinateRange(value.x) && InCoordinateRange(value.y) && InCoordinateRange(value.z);
}

// 한 축을 CellGridSide칸으로 나눈 값의 칸 번호다. 폭이 0이면 한 칸이다.
struct CellAxis {
    CellAxis(double first, double last) noexcept
        : minimum(first), width((last - first) / static_cast<double>(CellGridSide)) {
    }

    usize Find(double value) const noexcept {
        if (width <= 0.0) {
            return 0;
        }

        return static_cast<usize>(math::Clamp(math::Floor((value - minimum) / width), 0.0,
                                              static_cast<double>(CellGridSide - 1)));
    }

    double minimum;
    double width;
};

Vec3d Center(const Box<double>& box) noexcept {
    return (box.min + box.max) * 0.5;
}

} // namespace

NavInstancedSurface::NavInstancedSurface() noexcept
    : vertices(NavigationAllocator()), indices(NavigationAllocator()),
      localBounds(Box<double>::Empty()), transforms(NavigationAllocator()),
      boxes(NavigationAllocator()), cells(NavigationAllocator()),
      cellInstances(NavigationAllocator()), bounds(Box<double>::Empty()) {
}

Result<SharedPtr<const NavInstancedSurface>>
NavInstancedSurface::Create(Array<Vec3d>&& vertices, Array<uint32>&& indices,
                            Array<Transform>&& transforms, bool fills, usize* skipped) noexcept {
    using Created = Result<SharedPtr<const NavInstancedSurface>>;
    if (skipped != nullptr) {
        *skipped = 0;
    }

    // Recast는 float와 int 배열을 받는다.
    constexpr usize Limit = static_cast<usize>(NumericLimits<int>::Max()) / 3;
    if (indices.Size() % 3 != 0 || indices.Size() > Limit || vertices.Size() > Limit ||
        transforms.Size() > Limit) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint32 index : indices) {
        if (index >= vertices.Size()) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }
    }

    Box<double> local = Box<double>::Empty();
    for (const Vec3d& vertex : vertices) {
        if (!InCoordinateRange(vertex)) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }

        local = local.ExpandedToInclude(vertex);
    }

    if (indices.IsEmpty() || transforms.IsEmpty()) {
        return Created::Success(SharedPtr<const NavInstancedSurface>());
    }

    auto made = SharedPtr<NavInstancedSurface>::TryMake(NavigationAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    NavInstancedSurface& surface = *made.Value();
    surface.vertices = Move(vertices);
    surface.indices = Move(indices);
    surface.localBounds = local;
    surface.transforms = Move(transforms);
    surface.fillUnderneath = fills;
    if (!surface.boxes.TryReserve(surface.transforms.Size())) {
        return Created::Failure(ErrorCode::OutOfMemory);
    }

    usize kept = 0;
    for (usize at = 0; at < surface.transforms.Size(); ++at) {
        const Transform toWorld = surface.transforms[at];
        const Box<double> box = surface.InstanceBox(toWorld);
        if (!box.IsValid()) {
            continue;
        }

        surface.transforms[kept++] = toWorld;
        surface.bounds = surface.bounds.ExpandedToInclude(box.min).ExpandedToInclude(box.max);
        (void)surface.boxes.TryPushBack(box);
    }

    if (skipped != nullptr) {
        *skipped = surface.transforms.Size() - kept;
    }

    (void)surface.transforms.TryResize(kept);
    if (kept == 0) {
        return Created::Success(SharedPtr<const NavInstancedSurface>());
    }

    if (Result<void> built = surface.BuildCells(); !built) {
        return Created::Failure(built.Error());
    }

    return Created::Success(SharedPtr<const NavInstancedSurface>(Move(made.Value())));
}

Box<double> NavInstancedSurface::InstanceBox(const Transform& toWorld) const noexcept {
    Box<double> box = Box<double>::Empty();
    bool finite = true;
    navigation::ForEachCorner(localBounds, [&](const Vec3d& corner) noexcept {
        const Vec3d point = toWorld.TransformPoint(corner);
        finite = finite && InCoordinateRange(point);
        box = box.ExpandedToInclude(point);
    });
    return finite ? box : Box<double>::Empty();
}

Result<void> NavInstancedSurface::BuildCells() noexcept {
    const usize count = boxes.Size();
    if (!cellInstances.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (count <= NavMaxInstanceCells) {
        if (!cells.TryResize(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize at = 0; at < count; ++at) {
            cellInstances[at] = static_cast<uint32>(at);
            cells[at] = NavInstanceCell{static_cast<uint32>(at), 1, boxes[at]};
        }

        return Result<void>::Success();
    }

    Box<double> centers = Box<double>::Empty();
    for (const Box<double>& box : boxes) {
        centers = centers.ExpandedToInclude(Center(box));
    }

    const CellAxis axisX(centers.min.x, centers.max.x);
    const CellAxis axisY(centers.min.y, centers.max.y);
    auto cellOf = [&](const Box<double>& box) noexcept {
        const Vec3d center = Center(box);
        return axisY.Find(center.y) * CellGridSide + axisX.Find(center.x);
    };

    // 칸마다 세고 번호 차례로 채우므로 칸 안은 오름차순이다.
    if (!cells.TryResize(NavMaxInstanceCells)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (NavInstanceCell& cell : cells) {
        cell = NavInstanceCell{0, 0, Box<double>::Empty()};
    }

    for (const Box<double>& box : boxes) {
        NavInstanceCell& cell = cells[cellOf(box)];
        ++cell.count;
        cell.bounds = cell.bounds.ExpandedToInclude(box.min).ExpandedToInclude(box.max);
    }

    uint32 next = 0;
    for (NavInstanceCell& cell : cells) {
        cell.first = next;
        next += cell.count;
        cell.count = 0;
    }

    for (usize at = 0; at < count; ++at) {
        NavInstanceCell& cell = cells[cellOf(boxes[at])];
        cellInstances[cell.first + cell.count] = static_cast<uint32>(at);
        ++cell.count;
    }

    usize kept = 0;
    for (usize at = 0; at < cells.Size(); ++at) {
        if (cells[at].count != 0) {
            cells[kept++] = cells[at];
        }
    }

    return cells.TryResize(kept);
}

bool NavInstancedSurface::SameShape(const NavInstancedSurface& other) const noexcept {
    if (fillUnderneath != other.fillUnderneath || vertices.Size() != other.vertices.Size() ||
        indices.Size() != other.indices.Size() ||
        memcmp(indices.Data(), other.indices.Data(), indices.Size() * sizeof(uint32)) != 0) {
        return false;
    }

    for (usize at = 0; at < vertices.Size(); ++at) {
        if (vertices[at] != other.vertices[at]) {
            return false;
        }
    }

    return true;
}

bool NavInstancedSurface::Touches(const Box<double>& box) const noexcept {
    auto overlaps = [&](const Box<double>& other) noexcept {
        return box.min.x <= other.max.x && other.min.x <= box.max.x && box.min.y <= other.max.y &&
               other.min.y <= box.max.y && box.min.z <= other.max.z && other.min.z <= box.max.z;
    };
    if (!overlaps(bounds)) {
        return false;
    }

    for (const NavInstanceCell& cell : cells) {
        if (overlaps(cell.bounds)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
