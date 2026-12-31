// Inspector의 "Edit Layer"에 고를 layer(Docs/Design/Terrain 15.11절, 18.10.3절).
#include "TerrainEditLayerOptions.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueText.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchLayerEntry.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr TextLiteral ChoiceLayerMissingText =
    Loc("TerrainEditor.PatchDetails.LayerNotFound", "Layer Not Found");

Result<void> ListScriptBrushLayers(World& world, ObjectHandle terrain,
                                   Array<TerrainPatchLayerEntry>& out) noexcept {
    return world.With<Terrain>(terrain, [&](Terrain& owner) noexcept -> Result<void> {
        for (usize index = 0; index < owner.editLayers.Size(); ++index) {
            TerrainPatchLayerEntry entry;
            bool isAccepting = false;
            auto read = world.With<TerrainEditLayer>(
                owner.editLayers[index], [&](TerrainEditLayer& layer) noexcept {
                    isAccepting = layer.SupportsScriptBrushes();
                    entry = {.guid = layer.guid, .name = layer.name};
                });
            // 읽지 못한 layer는 빼고 나머지를 고를 수 있게 한다(패치의 목록과 같다).
            if (!read || !isAccepting) {
                continue;
            }

            if (auto added = out.TryPushBack(entry); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

} // namespace

TerrainEditLayerOptions::Source TerrainEditLayerOptions::ForPatches() noexcept {
    return {.findTerrain = &TerrainPatchBinding::FindTerrain,
            .listLayers = &TerrainPatchBinding::ListLayers};
}

TerrainEditLayerOptions::Source TerrainEditLayerOptions::ForScriptBrushes() noexcept {
    return {.findTerrain = &TerrainScriptBrushBinding::FindTerrain,
            .listLayers = &ListScriptBrushLayers};
}

Result<void> TerrainEditLayerOptions::Add(editor::InspectorLayoutBuilder& layout,
                                          Allocator& allocator, StringView field,
                                          const Source& source,
                                          Delegate<World*()>&& openWorld) noexcept {
    auto made = SharedPtr<TerrainEditLayerOptions>::TryMake(allocator, source, Move(openWorld));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto copied = made.Value()->targets.TryAppend(layout.Targets()); !copied) {
        return copied;
    }

    editor::InspectorFieldOptions options;
    options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
        [choices = made.Value()](Array<String>& out) noexcept { return choices->Read(out); });
    options.label = editor::InspectorOptionLabeler::CreateLambda(
        [choices = made.Value()](StringView layer, String& out) noexcept {
            return choices->Describe(layer, out);
        });
    options.empty = editor::InspectorEmptyOption::Offered;
    return layout.SetFieldOptions(field, Move(options));
}

Result<void> TerrainEditLayerOptions::Read(Array<String>& out) const noexcept {
    World* const world = openWorld_.Execute();
    if (world == nullptr) {
        return Result<void>::Success();
    }

    ObjectHandle common;
    for (usize index = 0; index < targets.Size(); ++index) {
        const auto terrain = source_.findTerrain(*world, targets[index]);
        if (!terrain) {
            return Result<void>::Failure(terrain.Error());
        }

        if (terrain.Value().IsNull() || (index != 0 && terrain.Value() != common)) {
            return Result<void>::Success();
        }

        common = terrain.Value();
    }

    if (common.IsNull()) {
        return Result<void>::Success();
    }

    Array<TerrainPatchLayerEntry> layers(TerrainAllocator());
    if (auto listed = source_.listLayers(*world, common, layers); !listed) {
        return listed;
    }

    for (const TerrainPatchLayerEntry& layer : layers) {
        char text[detail::GuidTextBytes];
        const Span<const char> written = detail::FormatGuidText(layer.guid, text);
        String option(out.GetAllocator());
        if (auto copied = option.TryAssign(StringView(written.Data(), written.Size())); !copied) {
            return copied;
        }

        if (auto added = out.TryPushBack(Move(option)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainEditLayerOptions::Describe(StringView layer, String& out) const noexcept {
    World* const world = openWorld_.Execute();
    if (world == nullptr) {
        return out.TryAssign(layer);
    }

    const auto guid = TryParseGuid(layer);
    NamePool* const pool = world->Objects().Names();
    Array<TerrainPatchLayerEntry> layers(TerrainAllocator());
    ObjectHandle last;
    for (usize index = 0; guid && pool != nullptr && index < targets.Size(); ++index) {
        const auto terrain = source_.findTerrain(*world, targets[index]);
        if (!terrain) {
            return Result<void>::Failure(terrain.Error());
        }

        // 한 지형의 것을 많이 골라도 한 번만 본다.
        if (terrain.Value().IsNull() || terrain.Value() == last) {
            continue;
        }

        last = terrain.Value();
        layers.Clear();
        if (auto listed = source_.listLayers(*world, last, layers); !listed) {
            return listed;
        }

        for (const TerrainPatchLayerEntry& entry : layers) {
            if (entry.guid != guid.Value()) {
                continue;
            }

            const auto name = pool->Acquire(entry.name);
            return name ? out.TryAssign(name.Value().View()) : Result<void>::Failure(name.Error());
        }
    }

    const TextContextProvider* const provider = DefaultTextContextProvider();
    const auto resolved =
        ResolveText(Text(ChoiceLayerMissingText),
                    provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source());
    return resolved ? out.TryAssign(resolved.Value().value.View())
                    : Result<void>::Failure(resolved.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
