#include "LevelViewportLegend.h"

#include <Localization/Loc.h>
#include <Platform/PlatformMath.h>
#include <Renderer/LightmapDensitySettings.h>
#include <Renderer/LightmapTexelMarkColors.h>
#include <Renderer/StationaryLightOverlap.h>
#include <Renderer/VirtualTextureViewColors.h>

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

// 요청한 level과 읽은 level의 차이마다 한 줄이다.
constexpr TextLiteral ResidencyRows[] = {
    Loc("LevelEditor.Viewport.ResidencyReady", "All detail loaded"),
    Loc("LevelEditor.Viewport.ResidencyOne", "1 mip level missing"),
    Loc("LevelEditor.Viewport.ResidencyTwo", "2 mip levels missing"),
    Loc("LevelEditor.Viewport.ResidencyThree", "3 or more mip levels missing"),
};

// 색은 여섯마다 되풀이하고 level은 20까지다.
constexpr TextLiteral PageRows[] = {
    Loc("LevelEditor.Viewport.PageLevelZero", "Mip level 0, 6, 12 or 18"),
    Loc("LevelEditor.Viewport.PageLevelOne", "Mip level 1, 7, 13 or 19"),
    Loc("LevelEditor.Viewport.PageLevelTwo", "Mip level 2, 8, 14 or 20"),
    Loc("LevelEditor.Viewport.PageLevelThree", "Mip level 3, 9 or 15"),
    Loc("LevelEditor.Viewport.PageLevelFour", "Mip level 4, 10 or 16"),
    Loc("LevelEditor.Viewport.PageLevelFive", "Mip level 5, 11 or 17"),
};

constexpr TextLiteral NoVirtualTextureLabel =
    Loc("LevelEditor.Viewport.NoVirtualTexture", "No virtual texture");

constexpr usize OverlapRowCount = sizeof(OverlapRows) / sizeof(OverlapRows[0]);
constexpr usize TexelRowCount = sizeof(TexelRows) / sizeof(TexelRows[0]);
constexpr usize ResidencyRowCount = sizeof(ResidencyRows) / sizeof(ResidencyRows[0]);
constexpr usize PageRowCount = sizeof(PageRows) / sizeof(PageRows[0]);
static_assert(OverlapRowCount <= LevelViewportLegendMaxRows);
static_assert(TexelRowCount + 1 <= LevelViewportLegendMaxRows);
static_assert(ResidencyRowCount + 1 <= LevelViewportLegendMaxRows);
static_assert(PageRowCount + 1 <= LevelViewportLegendMaxRows);
static_assert(PageRowCount == render::VirtualTextureLevelColorCount);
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

    if (mode == render::RenderViewMode::VirtualTextureResidency) {
        for (usize index = 0; index < ResidencyRowCount; ++index) {
            out[index] = {Opaque(render::VirtualTextureResidencyColor(static_cast<uint32>(index))),
                          Text(ResidencyRows[index])};
        }

        out[ResidencyRowCount] = {Opaque(render::VirtualTextureUnreadColor()),
                                  Text(NoVirtualTextureLabel)};
        return ResidencyRowCount + 1;
    }

    if (mode == render::RenderViewMode::VirtualTexturePages) {
        for (usize index = 0; index < PageRowCount; ++index) {
            out[index] = {Opaque(render::VirtualTextureLevelColor(static_cast<uint32>(index))),
                          Text(PageRows[index])};
        }

        out[PageRowCount] = {Opaque(render::VirtualTextureUnreadColor()),
                             Text(NoVirtualTextureLabel)};
        return PageRowCount + 1;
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
