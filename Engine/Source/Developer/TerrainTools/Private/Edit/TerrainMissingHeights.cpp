// 빈 칸 높이 잇기(Docs/Design/Terrain 7.9.3절).
#include <TerrainTools/Edit/TerrainMissingHeights.h>

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

constexpr usize MissingCorner0 = 0;
constexpr usize MissingCorner1 = 1;
constexpr usize MissingCorner2 = 2;
constexpr usize MissingCorner3 = 3;

// 모서리마다 맞닿은 두 모서리다(값을 옮기는 순서 — UE FillCornerValues).
constexpr usize MissingAdjacent[TerrainMissingHeights::CornerCount][2] = {
    {MissingCorner1, MissingCorner2},
    {MissingCorner0, MissingCorner3},
    {MissingCorner0, MissingCorner3},
    {MissingCorner1, MissingCorner2}};

// from과 to를 잇는 직선에서 distance만큼 간 값이다. 정수로 더하고 float로 나눈 뒤 버린다(UE와 같은
// 순서 — 곱의 합은 510 × 65535라 int32에 든다).
uint16 MissingEdgeValue(uint16 from, uint16 to, int32 distance, int32 length) noexcept {
    const int32 sum =
        (length - distance) * static_cast<int32>(from) + distance * static_cast<int32>(to);
    return static_cast<uint16>(static_cast<float>(sum) / static_cast<float>(length));
}

// 마주 보는 두 변의 값을 잇는다(버리지 않는다 — UE CalcInterpValue).
float MissingAcross(uint16 from, uint16 to, int32 distance, int32 length) noexcept {
    const int32 sum =
        (length - distance) * static_cast<int32>(from) + distance * static_cast<int32>(to);
    return static_cast<float>(sum) / static_cast<float>(length);
}

// 변의 값이다. 이웃이 있으면 이웃의 값이고 없으면 모서리를 이은 값이다.
uint16 MissingBorder(Span<const uint16> line, uint16 from, uint16 to, int32 distance,
                     int32 length) noexcept {
    return line.IsEmpty() ? MissingEdgeValue(from, to, distance, length)
                          : line[static_cast<usize>(distance)];
}

void MissingTakeCorner(Optional<uint16>& corner, Span<const uint16> line, usize index) noexcept {
    if (!corner.HasValue() && !line.IsEmpty()) {
        corner = line[index];
    }
}

} // namespace

bool TerrainMissingHeights::SpreadCorners(Optional<uint16> (&corners)[CornerCount]) noexcept {
    for (;;) {
        bool known[CornerCount];
        usize count = 0;
        for (usize index = 0; index < CornerCount; ++index) {
            known[index] = corners[index].HasValue();
            count += known[index] ? 1 : 0;
        }

        if (count == 0) {
            return false;
        }

        if (count == CornerCount) {
            return true;
        }

        // 이번 바퀴를 시작할 때 있던 값만 옮긴다.
        for (usize from = 0; from < CornerCount; ++from) {
            if (!known[from]) {
                continue;
            }

            for (const usize to : MissingAdjacent[from]) {
                if (!corners[to].HasValue()) {
                    corners[to] = *corners[from];
                }
            }
        }
    }
}

Result<void> TerrainMissingHeights::Fill(int32 componentSizeQuads,
                                         Span<uint16> out) const noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 quads = componentSizeQuads;
    const usize last = static_cast<usize>(quads);
    const usize verts = last + 1;
    const Span<const uint16> lines[] = {left, right, top, bottom};
    for (const Span<const uint16>& line : lines) {
        if (!line.IsEmpty() && line.Size() != verts) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (out.Size() != verts * verts) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 모서리는 대각선 이웃, 변 이웃 순으로 얻는다.
    Optional<uint16> known[CornerCount];
    for (usize index = 0; index < CornerCount; ++index) {
        known[index] = corners[index];
    }

    MissingTakeCorner(known[MissingCorner0], left, 0);
    MissingTakeCorner(known[MissingCorner0], top, 0);
    MissingTakeCorner(known[MissingCorner1], right, 0);
    MissingTakeCorner(known[MissingCorner1], top, last);
    MissingTakeCorner(known[MissingCorner2], left, last);
    MissingTakeCorner(known[MissingCorner2], bottom, 0);
    MissingTakeCorner(known[MissingCorner3], right, last);
    MissingTakeCorner(known[MissingCorner3], bottom, last);
    if (!SpreadCorners(known)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint16 corner0 = *known[MissingCorner0];
    const uint16 corner1 = *known[MissingCorner1];
    const uint16 corner2 = *known[MissingCorner2];
    const uint16 corner3 = *known[MissingCorner3];
    for (int32 y = 0; y < static_cast<int32>(verts); ++y) {
        const uint16 atLeft = MissingBorder(left, corner0, corner2, y, quads);
        const uint16 atRight = MissingBorder(right, corner1, corner3, y, quads);
        const int32 distanceY = math::Min(y, quads - y);
        for (int32 x = 0; x < static_cast<int32>(verts); ++x) {
            uint16& height = out[static_cast<usize>(y) * verts + static_cast<usize>(x)];
            const int32 distanceX = math::Min(x, quads - x);
            if (distanceX + distanceY == 0) {
                // 네 모서리다.
                height = y == 0 ? (x == 0 ? corner0 : corner1) : (x == 0 ? corner2 : corner3);
                continue;
            }

            const uint16 atTop = MissingBorder(top, corner0, corner1, x, quads);
            const uint16 atBottom = MissingBorder(bottom, corner2, corner3, x, quads);
            const float acrossX = MissingAcross(atLeft, atRight, x, quads);
            const float acrossY = MissingAcross(atTop, atBottom, y, quads);
            const float blended = (acrossX * static_cast<float>(distanceY) +
                                   acrossY * static_cast<float>(distanceX)) /
                                  static_cast<float>(distanceX + distanceY);
            height = static_cast<uint16>(blended);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
