#include "MaterialFlatChecker.h"

#include "../EditorMaterialLog.h"
#include "MaterialFlatPixels.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

constexpr int32 CheckerTexelBytes = 4;

bool IsSecondColor(int32 column, int32 row) noexcept {
    return ((column ^ row) & 1) != 0;
}

// 그림 하나를 한 변이 side인 칸으로 나눠, 화면에 보이는 칸마다 visit(열, 행, 보이는 왼쪽 위, 보이는
// 크기)를 부른다. 자리는 그림의 왼쪽 위가 0이다.
template <class Visit>
Result<void> VisitCheckerCells(IntVec2 origin, IntVec2 size, IntVec2 viewport, int32 side,
                               Visit visit) noexcept {
    const IntVec2 first{math::Max(-origin.x, 0), math::Max(-origin.y, 0)};
    const IntVec2 last{math::Min(viewport.x - origin.x, size.x),
                       math::Min(viewport.y - origin.y, size.y)};
    for (int32 row = first.y / side; row * side < last.y; ++row) {
        for (int32 column = first.x / side; column * side < last.x; ++column) {
            const IntVec2 from{math::Max(column * side, first.x), math::Max(row * side, first.y)};
            const IntVec2 to{math::Min((column + 1) * side, last.x),
                             math::Min((row + 1) * side, last.y)};
            if (auto drawn = visit(column, row, from, IntVec2{to.x - from.x, to.y - from.y});
                !drawn) {
                return drawn;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

MaterialFlatChecker::MaterialFlatChecker(Allocator& allocator, ui::UiRenderer& renderer) noexcept
    : allocator_(allocator), renderer_(renderer) {
}

MaterialFlatChecker::~MaterialFlatChecker() noexcept {
    Release();
}

void MaterialFlatChecker::Release() noexcept {
    if (!(tile_ == ui::NoUiTexture)) {
        renderer_.ReleaseTexture(tile_);
        tile_ = ui::NoUiTexture;
    }

    tileSide_ = 0;
    cell_ = 0;
}

bool MaterialFlatChecker::Set(const MaterialCheckerColors& colors, int32 cell) noexcept {
    const int32 side = math::Max(cell, 1);
    if (side == cell_ && colors == colors_) {
        return false;
    }

    Release();
    colors_ = colors;
    cell_ = side;
    if (side >= MaterialCheckerBoxCell) {
        return true;
    }

    // 무늬는 칸 둘마다 되풀이된다.
    const int32 pattern = side * 2;
    const int32 tileSide = pattern * ((MaterialCheckerTileSize + pattern - 1) / pattern);
    auto made = MakeTile(tileSide);
    if (!made) {
        Log::Warning(LogEditorMaterial,
                     "The checkerboard of a material preview could not be made ({Error})",
                     ErrorCodeName(made.Error()));
        return true;
    }

    tile_ = made.Value();
    tileSide_ = tileSide;
    return true;
}

Result<ui::UiTextureId> MaterialFlatChecker::MakeTile(int32 side) const noexcept {
    Array<uint8> texels(allocator_);
    if (auto sized = texels.TryResize(static_cast<usize>(side) * static_cast<usize>(side) *
                                      CheckerTexelBytes);
        !sized) {
        return Result<ui::UiTextureId>::Failure(sized.Error());
    }

    usize at = 0;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            const Color& color = IsSecondColor(x / cell_, y / cell_) ? colors_.two : colors_.one;
            texels[at] = color.r;
            texels[at + 1] = color.g;
            texels[at + 2] = color.b;
            texels[at + 3] = color.a;
            at += CheckerTexelBytes;
        }
    }

    return renderer_.CreateTexture(
        {.width = static_cast<uint32>(side), .height = static_cast<uint32>(side)}, texels.View());
}

Result<void> MaterialFlatChecker::Paint(ui::PaintList& list, int32 layer,
                                        const MaterialFlatPixels& pixels, IntVec2 origin,
                                        IntVec2 size) const noexcept {
    const IntVec2 viewport = pixels.Size();
    const auto rect = [&](IntVec2 from, IntVec2 drawn) noexcept {
        return pixels.Rect({origin.x + from.x, origin.y + from.y}, drawn);
    };
    if (cell_ >= MaterialCheckerBoxCell) {
        const LinearColor one = LinearColor::FromSRGB(colors_.one);
        const LinearColor two = LinearColor::FromSRGB(colors_.two);
        return VisitCheckerCells(
            origin, size, viewport, cell_,
            [&](int32 column, int32 row, IntVec2 from, IntVec2 drawn) noexcept {
                return list.TryAddBox({.geometry = rect(from, drawn),
                                       .color = IsSecondColor(column, row) ? two : one,
                                       .layer = layer});
            });
    }

    if (tileSide_ == 0) {
        return Result<void>::Success();
    }

    const float side = static_cast<float>(tileSide_);
    return VisitCheckerCells(origin, size, viewport, tileSide_,
                             [&](int32 column, int32 row, IntVec2 from, IntVec2 drawn) noexcept {
                                 const Vec2 start{
                                     static_cast<float>(from.x - column * tileSide_) / side,
                                     static_cast<float>(from.y - row * tileSide_) / side};
                                 const Vec2 extent{static_cast<float>(drawn.x) / side,
                                                   static_cast<float>(drawn.y) / side};
                                 return list.TryAddBox({.geometry = rect(from, drawn),
                                                        .layer = layer,
                                                        .resource = tile_,
                                                        .uvStart = start,
                                                        .uvEnd = start + extent});
                             });
}

} // namespace rocks::editor
