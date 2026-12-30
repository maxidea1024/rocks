// "Polyte" 범주의 상태 줄(Docs/Design/Terrain 16.7절).
#include "TerrainPolyteStatusText.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Localization/Loc.h>
#include <Terrain/Polyte/TerrainPolyteGroupCounts.h>
#include <Terrain/Polyte/TerrainPolyteGroupState.h>

namespace rocks {

namespace {

constexpr TextLiteral PolyteStatusReady =
    Loc("TerrainEditor.PolyteStatus.Ready", "Ready {Count} of {Total}");
constexpr TextLiteral PolyteStatusJoin = Loc("TerrainEditor.PolyteStatus.Join", "{Status}, {Next}");
constexpr TextLiteral PolyteStatusToolTipText =
    Loc("TerrainEditor.PolyteStatus.ToolTip",
        "The Polyte meshes of the selected terrain actors. Parts without a ready mesh are drawn "
        "as a heightmap.\n"
        "Need a save: the terrain changed since the level was saved. Saving the level builds the "
        "meshes.\n"
        "Loading: the mesh is being built or loaded.\n"
        "Checking: the terrain is being compared with the saved mesh.\n"
        "Without a mesh: the mesh or its material could not be made. See the log.\n"
        "Mixed draw settings: the terrain components of one mesh use different draw settings, "
        "such as shadows.\n"
        "With a draw distance: components with a maximum draw distance are always drawn as a "
        "heightmap.");

struct PolyteStatusPart {
    TerrainPolyteGroupState state;
    TextLiteral text;
};

// 사용자가 할 일이 있는 것부터다.
constexpr PolyteStatusPart PolyteStatusParts[] = {
    {TerrainPolyteGroupState::Stale,
     Loc("TerrainEditor.PolyteStatus.Stale", "{Count} need a save")},
    {TerrainPolyteGroupState::Missing,
     Loc("TerrainEditor.PolyteStatus.Missing", "{Count} without a mesh")},
    {TerrainPolyteGroupState::Mixed,
     Loc("TerrainEditor.PolyteStatus.Mixed", "{Count} with mixed draw settings")},
    {TerrainPolyteGroupState::DrawDistance,
     Loc("TerrainEditor.PolyteStatus.DrawDistance", "{Count} with a draw distance")},
    {TerrainPolyteGroupState::Hidden, Loc("TerrainEditor.PolyteStatus.Hidden", "{Count} hidden")},
    {TerrainPolyteGroupState::Checking,
     Loc("TerrainEditor.PolyteStatus.Checking", "{Count} checking")},
    {TerrainPolyteGroupState::Loading,
     Loc("TerrainEditor.PolyteStatus.Loading", "{Count} loading")}};

} // namespace

Text TerrainPolyteStatusText(const TerrainPolyteGroupCounts& counts) noexcept {
    const uint32 total = counts.Total() - counts.Of(TerrainPolyteGroupState::Empty);
    if (total == 0) {
        return Text();
    }

    Text status = PolyteStatusReady.Format(
        {{"Count", counts.Of(TerrainPolyteGroupState::Ready)}, {"Total", total}});
    for (const PolyteStatusPart& part : PolyteStatusParts) {
        const uint32 count = counts.Of(part.state);
        if (count != 0) {
            status = PolyteStatusJoin.Format(
                {{"Status", status}, {"Next", part.text.Format({{"Count", count}})}});
        }
    }

    return status;
}

Text TerrainPolyteStatusToolTip() noexcept {
    return Text(PolyteStatusToolTipText);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
