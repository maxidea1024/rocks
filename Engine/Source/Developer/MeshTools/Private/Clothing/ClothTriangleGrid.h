#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 천 매핑의 원천 삼각형 공간 격자다(Docs/Design/ClothSimulation 8.12절 — CX2c). 가까운 삼각형과
// 상자 겹침 후보를 전수와 같은 결과로 빠르게 찾는다. 매핑 호출(GenerateClothMeshToMeshMappings)마다
// 한 번 만들고 그 호출 안에서만 쓴다.
//
// 사용 예:
//   ClothTriangleGrid grid(scratch);
//   if (auto built = grid.Build(positions, indices); !built) { ... }
//   const usize baseIndex = grid.ClosestTriangle(point);
//
// 스레드: 질의가 표지 배열을 바꾸므로 한 스레드에서 쓴다.
namespace rocks {

class ROCKS_MESHTOOLS_API ClothTriangleGrid {
public:
    // 칸 항목 예산(삼각형마다)이다. 넘으면 칸을 굵게 다시 나눈다(8.12절).
    static constexpr uint64 EntriesPerTriangle = 64;
    // 먼 삼각형 건너뛰기의 묶음 크기(연속 번호 수)다(8.12절 CX2c2).
    static constexpr usize TrianglesPerBlock = 64;

    explicit ClothTriangleGrid(Allocator& allocator) noexcept;

    // positions·indices(삼각형 목록 — 번호는 positions 범위 안, 위치는 유한)로 격자를 만든다.
    // 둘은 격자보다 오래 살아야 한다. 오류: 할당 실패(실패하면 격자는 빈다).
    Result<void> Build(Span<const Vec3> positions, Span<const uint32> indices) noexcept;

    // point에서 가장 가까운 삼각형의 첫 index 위치다(UE GetBestTriangleBaseIndex의 전수 결과 —
    // float 거리²가 가장 작고 같으면 번호가 가장 작은 것, FLT_MAX 미만이 없거나 삼각형이 없으면 0).
    usize ClosestTriangle(const Vec3d& point) noexcept;

    // 넓히지 않은 double AABB가 상자 [boxMin, boxMax]와 겹치는(경계 포함) 삼각형 번호를
    // 오름차순으로 out에 쓴다(out을 비우고 채운다 — 전수와 같은 집합·순서). 오류: 할당 실패.
    Result<void> GatherOverlaps(const Vec3d& boxMin, const Vec3d& boxMax,
                                Array<int32>& out) noexcept;

    // 삼각형 하나까지 float 거리²다(double 최근접점 거리²를 float로 — 전수 탐색과 같은 식).
    float DistanceSquared(const Vec3d& point, usize triangle) const noexcept;

    // from 이상 번호 가운데 point까지 float 거리(double 최근접점 거리를 float로)가 bound보다 작을
    // 수 있는 첫 삼각형 번호다. 없으면 삼각형 수다. bound 이상임이 확실한 삼각형·64개 묶음만
    // 건너뛰므로(8.12절 CX2c2), 돌려준 번호 앞의 삼각형은 모두 거리 ≥ bound다. bound가 0 이하면
    // 더 작은 거리가 없어 삼각형 수다.
    usize NextPossiblyCloser(const Vec3d& point, usize from, float bound) const noexcept;

    // 칸 나눔 확인용이다(시험이 고리 배치·굵게 다시 나누기를 확인한다): axis(0–2) 축의 칸 수와
    // 칸 항목 수(삼각형마다 겹치는 칸 수의 합)다. Build 전에는 칸 하나·항목 0이다.
    uint32 CellCount(usize axis) const noexcept {
        return dims_[axis];
    }
    usize EntryCount() const noexcept {
        return cellTriangles_.Size();
    }

private:
    // 칸 번호 범위다(축마다 포함 구간).
    struct CellRange {
        uint32 min[3] = {0, 0, 0};
        uint32 max[3] = {0, 0, 0};
    };

    uint32 CellCoordinate(double value, usize axis) const noexcept;
    CellRange RangeOf(const Vec3d& boxMin, const Vec3d& boxMax) const noexcept;
    // 삼각형 하나의 넓힌 AABB가 겹치는 칸 범위다.
    CellRange InflatedRange(usize triangle) const noexcept;
    // 지금 칸 나눔의 칸 항목 수(삼각형마다 겹치는 칸 수의 합)다.
    uint64 CountEntries() const noexcept;
    usize CellIndex(uint32 x, uint32 y, uint32 z) const noexcept;
    // 원천 좌표 크기보다 아주 먼 점인지다(최근접점 반올림이 ε를 넘을 수 있다 — 8.12절).
    bool IsFarPoint(const Vec3d& point) const noexcept;
    // 새 질의 표지다(돌면 표지 배열을 비운다).
    uint32 NextStamp() noexcept;
    // 칸 하나의 삼각형을 최근접 후보로 본다.
    void VisitClosest(usize cell, const Vec3d& point, uint32 stamp, float& best,
                      usize& bestTriangle, bool& found) noexcept;
    // 삼각형 하나를 최근접 후보로 본다(이번 질의에 이미 보았으면 건너뛴다).
    void VisitTriangle(uint32 triangle, const Vec3d& point, uint32 stamp, float& best,
                       usize& bestTriangle, bool& found) noexcept;

    Allocator* allocator_;
    Span<const Vec3> positions_;
    Span<const uint32> indices_;
    usize triangleCount_ = 0;
    // 삼각형마다 넓히지 않은 double AABB다(min, max 순서로 둘씩).
    Array<Vec3d> bounds_;
    // 칸마다 시작 위치(칸 수 + 1)와 삼각형 번호(칸 안 오름차순)다.
    Array<uint32> cellStarts_;
    Array<uint32> cellTriangles_;
    // 면 법선이 0인 삼각형(번호 오름차순)이다 — 거리가 AABB와 상관없어 질의마다 본다(8.12절).
    Array<uint32> unbounded_;
    // 삼각형마다 늘 보는 목록에 있는지(1)다(먼 삼각형 건너뛰기가 건너뛰지 않는다).
    Array<uint8> unboundedFlags_;
    // 번호 TrianglesPerBlock개 묶음마다 넓히지 않은 double AABB 합(min, max)과 늘 보는 삼각형이
    // 있는지(1)다.
    Array<Vec3d> blockBounds_;
    Array<uint8> blockUnbounded_;
    Array<uint32> stamps_;
    uint32 stamp_ = 0;
    // 격자 상자(넓힌 AABB 전체)의 두 끝이다.
    Vec3d origin_{};
    Vec3d end_{};
    double cellSize_[3] = {1.0, 1.0, 1.0};
    uint32 dims_[3] = {1, 1, 1};
    // 넓힌 여유다(8.12절 ε).
    double margin_ = 0.0;
    // 원천 좌표 크기(1 + 최대 절댓값)다. 이보다 아주 먼 점은 거리 하한으로 거르지 않는다(8.12절).
    double coordinateScale_ = 1.0;
};

} // namespace rocks
