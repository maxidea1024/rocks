// 지형 명령의 대상(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainCommandTarget.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainFileLayer.h"
#include "../Mode/TerrainEditBlock.h"
#include "../Mode/TerrainEditChoice.h"
#include "../Mode/TerrainEditText.h"
#include "../Mode/TerrainLayerBlock.h"
#include "TerrainCommandReport.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Text.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/World.h>

namespace rocks {

namespace {

struct CommandLayer {
    Guid guid{};
    Name name{};
};

// 주인 owner의 edit layer들을 아래부터 담는다. 오류: 할당 실패, 읽지 못하는 객체의 오류.
Result<void> CollectCommandLayers(World& world, ObjectHandle owner,
                                  Array<CommandLayer>& out) noexcept {
    for (usize index = 0;; ++index) {
        const auto layer = world.With<Terrain>(owner, [index](Terrain& terrain) noexcept {
            return index < terrain.editLayers.Size() ? terrain.editLayers[index] : ObjectHandle{};
        });
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        if (layer.Value().IsNull()) {
            return Result<void>::Success();
        }

        const auto facts =
            world.With<TerrainEditLayer>(layer.Value(), [](TerrainEditLayer& value) noexcept {
                return CommandLayer{.guid = value.guid, .name = value.name};
            });
        if (!facts) {
            return Result<void>::Failure(facts.Error());
        }

        if (auto pushed = out.TryPushBack(facts.Value()); !pushed) {
            return pushed;
        }
    }
}

// name의 원문이다. 읽지 못하면 비어 있다. holder가 사는 동안 유효하다.
StringView CommandLayerName(NamePool& pool, Name name, NameLease& holder) noexcept {
    auto acquired = pool.Acquire(name);
    if (!acquired) {
        return StringView();
    }

    holder = Move(acquired.Value());
    return holder.View();
}

} // namespace

Result<int32> TerrainCommandTarget::Choose(const TerrainCommandReport& report, StringView terrain,
                                           StringView layer) noexcept {
    auto chosen = ChooseTerrain(report, terrain);
    if (!chosen || chosen.Value() != TerrainCommandReport::Success) {
        return chosen;
    }

    return ChooseLayer(report, layer);
}

Result<int32> TerrainCommandTarget::ChooseTerrain(const TerrainCommandReport& report,
                                                  StringView name) noexcept {
    Array<TerrainEditChoice> terrains(TerrainAllocator());
    if (auto collected = CollectTerrainChoices(tool_.GetWorld(), terrains); !collected) {
        return Result<int32>::Failure(collected.Error());
    }

    if (terrains.IsEmpty()) {
        return report.Failed("the level has no terrain");
    }

    const TerrainEditChoice* found = nullptr;
    usize count = 0;
    for (const TerrainEditChoice& terrain : terrains) {
        if (name.IsEmpty() || terrain.label.View() == name) {
            found = &terrain;
            ++count;
        }
    }

    if (count != 1) {
        auto printed = Result<void>::Success();
        if (name.IsEmpty()) {
            printed = report.Line(CommandletStream::Error,
                                  "the level has {} terrains; choose one with --terrain=", count);
        } else if (count == 0) {
            printed =
                report.Line(CommandletStream::Error, "the level has no terrain named '{}'", name);
        } else {
            printed = report.Line(CommandletStream::Error,
                                  "{} terrains are named '{}'; rename them first", count, name);
        }

        for (usize index = 0; printed && index < terrains.Size(); ++index) {
            printed = report.Line(CommandletStream::Error, "  terrain '{}'",
                                  terrains[index].label.View());
        }

        return printed ? Result<int32>::Success(TerrainCommandReport::Failure)
                       : Result<int32>::Failure(printed.Error());
    }

    tool_.SetTerrain(found->terrainGuid);
    if (auto copied = terrainName_.TryAssign(found->label.View()); !copied) {
        return Result<int32>::Failure(copied.Error());
    }

    const TerrainEditBlock owner = TerrainOwnerBlock(tool_);
    return owner == TerrainEditBlock::None ? Result<int32>::Success(TerrainCommandReport::Success)
                                           : report.FailedText(TerrainEditBlockText(owner));
}

Result<int32> TerrainCommandTarget::ChooseLayer(const TerrainCommandReport& report,
                                                StringView name) noexcept {
    NamePool* pool = tool_.GetWorld().Objects().Names();
    Array<CommandLayer> layers(TerrainAllocator());
    if (pool == nullptr) {
        return report.Failed("the level has no name table");
    }

    if (auto collected = CollectCommandLayers(tool_.GetWorld(), tool_.Info()->Owner(), layers);
        !collected) {
        return report.Failed("the edit layers of '{}' could not be read ({})", TerrainName(),
                             ErrorCodeName(collected.Error()));
    }

    if (layers.IsEmpty()) {
        return report.Failed("the terrain '{}' has no edit layer", TerrainName());
    }

    // 이름은 지형 안에서 대소문자를 가리지 않고 하나뿐이다. pool에 없는 이름의 layer는 없다.
    const CommandLayer* found = name.IsEmpty() ? &layers[0] : nullptr;
    const auto wanted =
        found == nullptr ? pool->TryFind(name) : Result<Name>::Failure(ErrorCode::NotFound);
    for (usize index = 0; wanted && found == nullptr && index < layers.Size(); ++index) {
        found = layers[index].name == wanted.Value() ? &layers[index] : nullptr;
    }

    NameLease holder;
    if (found == nullptr) {
        auto printed =
            report.Line(CommandletStream::Error, "the terrain '{}' has no edit layer named '{}'",
                        TerrainName(), name);
        for (usize index = 0; printed && index < layers.Size(); ++index) {
            printed = report.Line(CommandletStream::Error, "  layer '{}'",
                                  CommandLayerName(*pool, layers[index].name, holder));
        }

        return printed ? Result<int32>::Success(TerrainCommandReport::Failure)
                       : Result<int32>::Failure(printed.Error());
    }

    tool_.SetEditLayer(found->guid);
    auto copied = layerName_.TryAssign(CommandLayerName(*pool, found->name, holder));
    return copied ? Result<int32>::Success(TerrainCommandReport::Success)
                  : Result<int32>::Failure(copied.Error());
}

Result<int32> TerrainCommandTarget::FindPaintLayer(const TerrainCommandReport& report,
                                                   StringView name, AssetId& out) const noexcept {
    Array<TerrainFileLayer> layers(TerrainAllocator());
    if (auto collected = CollectTerrainFileLayers(tool_, layers); !collected) {
        return report.Failed("the paint layers of '{}' could not be read ({})", TerrainName(),
                             ErrorCodeName(collected.Error()));
    }

    // 구멍은 마지막이다. 이름이 Visibility인 칠 layer가 있으면 그것이 먼저다.
    const auto shownName = [](const TerrainFileLayer& layer) noexcept {
        return layer.IsVisibility() ? TerrainFileLayer::VisibilityName : layer.text.View();
    };
    for (const TerrainFileLayer& layer : layers) {
        if (!EqualsIgnoringAsciiCase(shownName(layer), name)) {
            continue;
        }

        out = layer.layerInfo;
        return out.IsNull() ? report.Failed("the paint layer '{}' of '{}' has no layer info",
                                            layer.text.View(), TerrainName())
                            : Result<int32>::Success(TerrainCommandReport::Success);
    }

    auto printed =
        report.Line(CommandletStream::Error, "the terrain '{}' has no paint layer named '{}'",
                    TerrainName(), name);
    for (usize index = 0; printed && index < layers.Size(); ++index) {
        printed =
            report.Line(CommandletStream::Error, "  paint layer '{}'", shownName(layers[index]));
    }

    return printed ? Result<int32>::Success(TerrainCommandReport::Failure)
                   : Result<int32>::Failure(printed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
