#include "LevelViewportLegend.h"

#include <Localization/Loc.h>
#include <Platform/PlatformMath.h>
#include <Renderer/LightmapDensitySettings.h>
#include <Renderer/LightmapTexelMarkColors.h>
#include <Renderer/StationaryLightOverlap.h>

namespace rocks::editor {

namespace LevelViewportLegend_cpp {

namespace {

// 조명 없는 view가 저장할 때 입히는 gamma다. 화면에 저장된 값을 선형으로 되돌린다.
constexpr float StoredGamma = 2.2f;

struct OverlapRow {
    render::StationaryLightOverlapCount count;
    TextLiteral label;
};

// 채널은 넷이라, 다섯째부터는 채널을 받지 못한 광원이 있다.
constexpr OverlapRow OverlapRows[] = {
    {{0, 0}, Loc("LevelEditor.Viewport.OverlapNone", "0 lights")},
    {{1, 0}, Loc("LevelEditor.Viewport.OverlapOne", "1 light")},
    {{2, 0}, Loc("LevelEditor.Viewport.OverlapTwo", "2 lights")},
    {{3, 0}, Loc("LevelEditor.Viewport.OverlapThree", "3 lights")},
    {{4, 0}, Loc("LevelEditor.Viewport.OverlapFour", "4 lights")},
    {{4, 1}, Loc("LevelEditor.Viewport.OverlapFive", "5 lights: 1 without a shadow map channel")},
    {{4, 2}, Loc("LevelEditor.Viewport.OverlapSix", "6 lights: 2 without a shadow map channel")},
};

struct TexelRow {
    render::RenderLightmapTexelMark mark;
    TextLiteral label;
};

constexpr TexelRow TexelRows[] = {
    {render::RenderLightmapTexelMark::Valid, Loc("LevelEditor.Viewport.TexelValid", "Valid")},
    {render::RenderLightmapTexelMark::Invalid, Loc("LevelEditor.Viewport.TexelInvalid", "Invalid")},
    {render::RenderLightmapTexelMark::Empty, Loc("LevelEditor.Viewport.TexelEmpty", "Empty")},
    {render::RenderLightmapTexelMark::Border, Loc("LevelEditor.Viewport.TexelBorder", "Border")},
    {render::RenderLightmapTexelMark::Outside, Loc("LevelEditor.Viewport.TexelUnused", "Unused")},
    {render::RenderLightmapTexelMark::Unknown, Loc("LevelEditor.Viewport.TexelUnknown", "Unknown")},
};

constexpr TextLiteral NoLightmapLabel = Loc("LevelEditor.Viewport.TexelNoLightmap", "No lightmap");

constexpr usize OverlapRowCount = sizeof(OverlapRows) / sizeof(OverlapRows[0]);
constexpr usize TexelRowCount = sizeof(TexelRows) / sizeof(TexelRows[0]);
static_assert(OverlapRowCount <= LevelViewportLegendMaxRows);
static_assert(TexelRowCount + 1 <= LevelViewportLegendMaxRows);
// 상태마다 줄이 하나다.
static_assert(TexelRowCount == render::RenderLightmapTexelMarkCount);

LinearColor Opaque(const Vec3& color) noexcept {
    return {color.x, color.y, color.z, 1.0f};
}

LinearColor FromStored(const Vec3& stored) noexcept {
    return {platform::PlatformMath::Pow(stored.x, StoredGamma),
            platform::PlatformMath::Pow(stored.y, StoredGamma),
            platform::PlatformMath::Pow(stored.z, StoredGamma), 1.0f};
}

} // namespace

} // namespace LevelViewportLegend_cpp

usize MakeLevelViewportLegend(render::RenderViewMode mode,
                              LevelViewportLegendRow (&out)[LevelViewportLegendMaxRows]) noexcept {
    using namespace LevelViewportLegend_cpp;
    if (mode == render::RenderViewMode::StationaryLightOverlap) {
        for (usize index = 0; index < OverlapRowCount; ++index) {
            const OverlapRow& row = OverlapRows[index];
            out[index] = {FromStored(render::ReferenceStationaryLightOverlapColor(row.count)),
                          Text(row.label)};
        }

        return OverlapRowCount;
    }

    if (mode != render::RenderViewMode::LightmapTexels) {
        return 0;
    }

    for (usize index = 0; index < TexelRowCount; ++index) {
        const TexelRow& row = TexelRows[index];
        out[index] = {Opaque(render::LightmapTexelMarkColors[static_cast<uint32>(row.mark)]),
                      Text(row.label)};
    }

    out[TexelRowCount] = {Opaque(render::LightmapDensityUnmappedColor), Text(NoLightmapLabel)};
    return TexelRowCount + 1;
}

} // namespace rocks::editor
