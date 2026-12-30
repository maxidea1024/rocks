#include <UiCore/Checkerboard.h>

namespace rocks::ui {

namespace {

// 바탕이나 칸 하나를 기록한다. 둥글면 전체 모양의 UV 구간이다.
Result<void> AddCheckerPiece(PaintList& list, const Geometry& geometry, Vec2 start, Vec2 end,
                             LinearColor color, Vec4 cornerRadius, int32 layer) noexcept {
    const Vec2 size = geometry.size;
    PaintBox box;
    box.layer = layer;
    box.color = color;
    box.geometry = geometry.MakeChild(end - start, {1, 0, 0, 1, start.x, start.y}, {}, {});
    if (cornerRadius != Vec4{}) {
        box.roundedBox = true;
        box.roundedSize = size;
        box.cornerRadius = cornerRadius;
        box.uvStart = {start.x / size.x, start.y / size.y};
        box.uvEnd = {end.x / size.x, end.y / size.y};
    }

    return list.TryAddBox(box);
}

} // namespace

Result<void> PaintCheckerboard(PaintList& list, const Geometry& geometry, Vec4 cornerRadius,
                               int32 layer) noexcept {
    const Vec2 size = geometry.size;
    if (!size.IsFinite() || size.x < 0 || size.y < 0 || !cornerRadius.IsFinite() ||
        cornerRadius.x < 0 || cornerRadius.y < 0 || cornerRadius.z < 0 || cornerRadius.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (size.x == 0 || size.y == 0) {
        return Result<void>::Success();
    }

    auto added = AddCheckerPiece(list, geometry, {}, size, LinearColor::FromSRGB(CheckerLightSrgb),
                                 cornerRadius, layer);
    const LinearColor dark = LinearColor::FromSRGB(CheckerDarkSrgb);
    const auto columns = static_cast<uint32>(math::Ceil(size.x / CheckerCellSize));
    const auto rows = static_cast<uint32>(math::Ceil(size.y / CheckerCellSize));
    for (uint32 row = 0; added && row < rows; ++row) {
        // 첫 줄은 오른쪽 칸부터 어둡다(밝은 칸이 왼쪽 위).
        for (uint32 column = (row + 1) % 2; added && column < columns; column += 2) {
            const Vec2 start{static_cast<float>(column) * CheckerCellSize,
                             static_cast<float>(row) * CheckerCellSize};
            const Vec2 end{math::Min(start.x + CheckerCellSize, size.x),
                           math::Min(start.y + CheckerCellSize, size.y)};
            added = AddCheckerPiece(list, geometry, start, end, dark, cornerRadius, layer);
        }
    }

    return added;
}

} // namespace rocks::ui
