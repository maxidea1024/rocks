// 패치의 "Edit Layer"에 고를 layer(Docs/Design/Terrain 15.11절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchLayerChoices.h"

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueText.h>
#include <TerrainTools/Patch/TerrainPatchBinding.h>
#include <TerrainTools/Patch/TerrainPatchLayerEntry.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr TextLiteral PatchLayerMissingText =
    Loc("TerrainEditor.PatchDetails.LayerNotFound", "Layer Not Found");

} // namespace

Result<void> TerrainPatchLayerChoices::Read(World& world, Array<String>& out) const noexcept {
    ObjectHandle common;
    for (usize index = 0; index < patches.Size(); ++index) {
        const auto terrain = TerrainPatchBinding::FindTerrain(world, patches[index]);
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
    if (auto listed = TerrainPatchBinding::ListLayers(world, common, layers); !listed) {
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

Result<void> TerrainPatchLayerChoices::Describe(World& world, StringView layer,
                                                String& out) const noexcept {
    const auto guid = TryParseGuid(layer);
    NamePool* const pool = world.Objects().Names();
    Array<TerrainPatchLayerEntry> layers(TerrainAllocator());
    ObjectHandle last;
    for (usize index = 0; guid && pool != nullptr && index < patches.Size(); ++index) {
        const auto terrain = TerrainPatchBinding::FindTerrain(world, patches[index]);
        if (!terrain) {
            return Result<void>::Failure(terrain.Error());
        }

        // 한 지형의 패치를 많이 골라도 한 번만 본다.
        if (terrain.Value().IsNull() || terrain.Value() == last) {
            continue;
        }

        last = terrain.Value();
        layers.Clear();
        if (auto listed = TerrainPatchBinding::ListLayers(world, last, layers); !listed) {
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
        ResolveText(Text(PatchLayerMissingText),
                    provider != nullptr ? provider->Acquire() : TextContextSnapshot::Source());
    return resolved ? out.TryAssign(resolved.Value().value.View())
                    : Result<void>::Failure(resolved.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
