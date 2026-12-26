#include "NetRosterText.h"

#include "NetPlacedParts.h"
#include "NetWorldReceiver.h"

#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace {

void AppendType(World& world, TypeId id, StringBuilderBase& out) noexcept {
    if (const auto type = world.Objects().Types().Acquire(id)) {
        out.Append(NetTypeName(type.Value()));
    } else {
        out.AppendFormat("class {:016x}{:016x}", id.high, id.low);
    }
}

void AppendLevelName(World& world, ObjectHandle level, StringBuilderBase& out) noexcept {
    (void)world.With<Level>(level, [&](Level& value) noexcept { AppendQuoted(out, value.Name()); });
}

} // namespace

Result<void> ReadActorLabel(World& world, ObjectHandle actor, String& label) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto copied = Result<void>::Success();
    // 파괴 중이라 빌릴 수 없으면 비워 둔다.
    (void)world.With<Actor>(
        actor, [&](Actor& value) noexcept { copied = label.TryAssign(value.Label()); });
    return copied;
#else
    (void)world;
    (void)actor;
    (void)label;
    return Result<void>::Success();
#endif
}

Result<void> DescribeNetRoster(World& world, ObjectHandle level, const NetRosterNumbers& numbers,
                               StringBuilderBase& out) noexcept {
    const LevelRosterState state = world.GetLevelRosterState(level);
    const Span<const PlacedNetActor> roster = world.PlacedNetActors(level);
    const Span<const PlacedNetPart> parts = world.PlacedNetParts(level);
    AppendLevelName(world, level, out.Append("level "));
    out.AppendFormat(" {}: {} actors, hash {:016x}, {} saved objects of unknown types skipped\n",
                     world.GetLevelNetKey(level), roster.Size(), HashNetRoster(world, level),
                     state.skippedObjects);
    if (!state.IsComplete()) {
        out.AppendFormat("  not every placed actor could be loaded: {}, {} placements failed\n",
                         ErrorCodeName(state.error), state.failedPlacements);
    }

    for (usize member = 0; member < roster.Size() && !out.HasFailed(); ++member) {
        const PlacedNetActor& placed = roster[member];
        out.AppendFormat("  {} {} ", member, placed.entity);
        AppendType(world, placed.type, out);
        out.AppendFormat(", {} components ({:016x}){}", placed.componentCount,
                         placed.componentTypes, placed.replicateTransform ? ", transform" : "");
        String label(NetAllocator());
        if (auto read = ReadActorLabel(world, placed.actor, label); !read) {
            return read;
        }

        if (!label.IsEmpty()) {
            AppendQuoted(out.Append(" "), label.View());
        }

        if (numbers.server != nullptr || numbers.client != nullptr) {
            const NetObjectId id = numbers.server != nullptr ? numbers.server->Find(placed.actor)
                                                             : numbers.client->Find(placed.actor);
            out.Append(" ");
            if (id.IsNull()) {
                out.Append(world.HasActor(placed.actor) ? "not replicated" : "gone");
            } else {
                AppendObjectId(out, id);
            }
        }

        out.Append("\n");
        for (const PlacedNetPart& part : parts.Slice(placed.firstPart, placed.partCount)) {
            out.AppendFormat("    {} ", part.placedIndex);
            AppendType(world, part.type, out);
            out.AppendFormat("{}{}{}\n", part.replicated ? ", replicated" : "",
                             part.ownFields ? ", fields" : "",
                             part.replicateTransform ? ", transform" : "");
        }
    }

    return out.Status();
}

Result<void> DescribeNetRosters(World& world, StringBuilderBase& out) noexcept {
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (world.GetLevelRosterState(level).kept && !out.HasFailed()) {
            // 실패는 out이 기억한다. 표시 이름을 읽지 못했으면 그 레벨은 거기서 끊긴다.
            if (auto written = DescribeNetRoster(world, level, {}, out); !written) {
                out.Append("\n  (cut: out of memory)\n");
            }
        }
    });
    return out.Status();
}

Result<void> FindNetLevels(World& world, StringView text, Array<ObjectHandle>& levels) noexcept {
    levels.Clear();
    auto found = Result<void>::Success();
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (!found || !world.GetLevelRosterState(level).kept) {
            return;
        }

        StringBuilder<> key(NetAllocator());
        found = key.TryAppendFormat("{}", world.GetLevelNetKey(level));
        const auto named = world.With<Level>(level, [text](Level& value) noexcept {
            const StringView name = value.Name();
            return name.ByteCount() == text.ByteCount() && name.StartsWith(text);
        });
        if (found && ((named && named.Value()) || key.View() == text)) {
            found = levels.TryPushBack(level);
        }
    });
    return found;
}

ObjectHandle FindNetLevel(World& world, const Guid& key) noexcept {
    ObjectHandle found;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (world.GetLevelRosterState(level).kept && world.GetLevelNetKey(level) == key) {
            found = level;
        }
    });
    return found;
}

uint32 CountSkippedObjects(World& world) noexcept {
    uint32 count = 0;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        const LevelRosterState state = world.GetLevelRosterState(level);
        count += state.kept ? state.skippedObjects : 0;
    });
    return count;
}

} // namespace rocks::net
