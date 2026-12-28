// 고른 텍스처 패치의 표시(Docs/Design/Terrain 15.11절 — UE FLandscapeTexturePatchVisualizer).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <World/Primitives/ShapeLineList.h>

namespace rocks {

namespace {

constexpr float PatchLineThickness = 3.0f;
constexpr usize PatchCornerCount = 4;

} // namespace

void TerrainTexturePatch::AppendEditorSelectionLines(ShapeLineList& lines) const noexcept {
    if (!IsPatchEnabled()) {
        return;
    }

    const Mat4d toWorld = WorldMatrix();
    const Vec2d half = UnscaledCoverage() * 0.5;
    const Vec3d corners[PatchCornerCount] = {toWorld.TransformPoint(Vec3d(-half.x, -half.y, 0.0)),
                                             toWorld.TransformPoint(Vec3d(half.x, -half.y, 0.0)),
                                             toWorld.TransformPoint(Vec3d(half.x, half.y, 0.0)),
                                             toWorld.TransformPoint(Vec3d(-half.x, half.y, 0.0))};
    for (usize index = 0; index < PatchCornerCount; ++index) {
        lines.Add({.start = corners[index],
                   .end = corners[(index + 1) % PatchCornerCount],
                   .color = Color::Red(),
                   .thickness = PatchLineThickness,
                   .isForeground = true});
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
