// 스크립트 brush의 Inspector 배치(Docs/Design/Terrain 18.10.3절).
#include "TerrainBrushDetails.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "../Details/TerrainDetailsButton.h"
#include "../Details/TerrainEditLayerOptions.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorClassLayout.h>
#include <Localization/Loc.h>
#include <Meta/GeneratedType.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView BrushDetailsOwner("TerrainEditorBrush");
constexpr StringView BrushDetailsCategory("Settings");
constexpr TextLiteral BrushDetailsUpdateName =
    Loc("TerrainEditor.BrushDetails.Update", "Update Terrain");
constexpr TextLiteral BrushDetailsUpdateTip =
    Loc("TerrainEditor.BrushDetails.Update.ToolTip",
        "Draws the brushes of this edit layer again. A brush that failed is tried once more.");

} // namespace

Result<void> TerrainBrushDetails::Register(editor::InspectorClassLayouts& layouts) noexcept {
    Unregister();
    auto added = layouts.Register(
        GeneratedType<TerrainBrush>::Id(), BrushDetailsOwner,
        editor::InspectorClassLayoutCall::CreateRaw(this, &TerrainBrushDetails::Customize));
    if (added) {
        layouts_ = &layouts;
    }

    return added;
}

void TerrainBrushDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(BrushDetailsOwner);
        layouts_ = nullptr;
    }
}

Result<void> TerrainBrushDetails::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    auto added = TerrainEditLayerOptions::Add(
        layout, allocator_, "editLayer", TerrainEditLayerOptions::ForScriptBrushes(),
        Delegate<World*()>::CreateLambda([weak = WeakPtr<TerrainBrushDetails>(WeakFromThis()),
                                          registry = &layout.Registry()]() noexcept -> World* {
            const SharedPtr<TerrainBrushDetails> self = weak.Lock();
            return self ? self->service_.FindOpenWorld(*registry).world : nullptr;
        }));
    return added ? AddUpdate(layout) : Move(added);
}

Result<void> TerrainBrushDetails::AddUpdate(editor::InspectorLayoutBuilder& layout) noexcept {
    auto brushes = SharedPtr<Array<ObjectHandle>>::TryMake(allocator_, TerrainAllocator());
    if (!brushes) {
        return Result<void>::Failure(brushes.Error());
    }

    if (auto copied = brushes.Value()->TryAppend(layout.Targets()); !copied) {
        return copied;
    }

    const WeakPtr<TerrainBrushDetails> weak = WeakFromThis();
    const ObjectRegistry* const registry = &layout.Registry();
    auto cell = MakeTerrainDetailsButton(
        allocator_, layout.RowUi(), Text(BrushDetailsUpdateName),
        Delegate<void()>::CreateLambda([weak, registry, brushes = brushes.Value()]() noexcept {
            const SharedPtr<TerrainBrushDetails> self = weak.Lock();
            for (usize index = 0; self && index < brushes->Size(); ++index) {
                self->Update(*registry, (*brushes)[index]);
            }
        }));
    if (!cell) {
        return Result<void>::Failure(cell.Error());
    }

    editor::InspectorCustomRow row;
    row.tag = "UpdateTerrain";
    row.name = Text(BrushDetailsUpdateName);
    row.toolTip = Text(BrushDetailsUpdateTip);
    row.editsTargets = true;
    row.enabled = Delegate<bool()>::CreateLambda([weak, registry]() noexcept {
        const SharedPtr<TerrainBrushDetails> self = weak.Lock();
        return self && self->service_.FindOpenWorld(*registry).world != nullptr;
    });
    row.makeWholeRow = Move(cell.Value());
    return layout.AddCustomRow(BrushDetailsCategory, Move(row));
}

void TerrainBrushDetails::Update(const ObjectRegistry& registry, ObjectHandle brush) noexcept {
    World* const world = service_.FindOpenWorld(registry).world;
    TerrainEditorMerge* const merge = world != nullptr ? service_.Find(*world) : nullptr;
    if (merge == nullptr) {
        return;
    }

    Guid terrainGuid{};
    Guid layer{};
    const auto terrain = TerrainScriptBrushBinding::FindTerrain(*world, brush);
    auto read = terrain ? Result<void>::Success() : Result<void>::Failure(terrain.Error());
    if (read && terrain.Value().IsNull()) {
        return;
    }

    if (read) {
        read = world->With<Terrain>(
            terrain.Value(), [&](Terrain& value) noexcept { terrainGuid = value.terrainGuid; });
    }

    if (read) {
        read = world->With<TerrainBrush>(
            brush, [&](TerrainBrush& value) noexcept { layer = value.EditLayer(); });
    }

    if (!read) {
        Log::Error(LogTerrainEditor, "A script brush could not be updated: {Error}",
                   ErrorCodeName(read.Error()));
        return;
    }

    merge->Brushes().RequestStage(terrainGuid, layer);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
