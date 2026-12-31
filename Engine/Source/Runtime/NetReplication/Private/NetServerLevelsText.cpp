#include "NetStateTextParts.h"

#include <NetBase/NetTime.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetServerLevels.h>

// 권한 쪽의 레벨을 글로 쓴다(Docs/Design/GameNetworking 6.57절). 읽기만 한다.
namespace rocks::net {
namespace {

StringView LevelLinkText(NetLevelLink link) noexcept {
    switch (link) {
    case NetLevelLink::None:
        return "not reported";
    case NetLevelLink::Waiting:
        return "waiting for the numbers";
    case NetLevelLink::Sending:
        return "receiving the numbers";
    case NetLevelLink::Open:
        return "open";
    case NetLevelLink::Closing:
        return "closing";
    }

    return "not reported";
}

} // namespace

void NetServerLevels::AppendEntry(StringBuilderBase& out, uint32 shown,
                                  const Entry& entry) const noexcept {
    out.AppendFormat("  conn {}: {} for {} ticks (load {})", shown, LevelLinkText(entry.link),
                     owner_->serverTick_ - entry.linkTick, entry.serial);
    NetTextNotes notes(out);
    notes.AddIf(entry.unloaded, "unloaded there");
    notes.AddIf(entry.reloadWanted, "has to load it again");
    notes.AddIf(entry.link == NetLevelLink::Sending && !entry.rosterSent, "partly sent");
}

Result<void> NetServerLevels::Describe(const NetObjectTextOptions& options,
                                       StringBuilderBase& out) const noexcept {
    if (owner_->IsSending()) {
        return out.TryAppend(NetJudgingText);
    }

    const auto shown = [&](uint32 connection) noexcept {
        return ShownConnection(options, connection);
    };
    const auto isAsked = [&](uint32 connection) noexcept {
        return options.connection == 0 || options.connection == connection;
    };
    for (usize at = 0; at < levels_.Size() && !out.HasFailed(); ++at) {
        const Level* level = levels_[at].Get();
        if (level == nullptr) {
            continue;
        }

        AppendQuoted(out.Append("level "), level->name.View());
        if (level->removed) {
            out.AppendFormat(" {}: removed; {} connections have not confirmed it\n", level->key,
                             level->holders);
        } else {
            DescribeLevel(*level, out);
        }

        // 대부분은 열려 있다. 연결을 고르지 않았으면 열리지 않은 것만 하나씩 적는다.
        uint32 open = 0;
        for (uint32 number = 1; number <= peers_.Size(); ++number) {
            const Peer* peer = isAsked(number) ? PeerOf(number) : nullptr;
            if (peer == nullptr) {
                continue;
            }

            bool any = false;
            for (const Entry& entry : peer->entries) {
                // 내렸다 다시 올린 연결에는 닫는 중인 것이 함께 있다. 번호를 보낸 적이 없는 것은
                // key로 가린다.
                const bool same = entry.level != 0 ? entry.level == at + 1
                                                   : !level->removed && entry.key == level->key;
                if (!same || entry.finished) {
                    continue;
                }

                any = true;
                const bool isOpen = entry.link == NetLevelLink::Open;
                open += isOpen ? 1u : 0u;
                if (!isOpen || options.connection != 0) {
                    AppendEntry(out, shown(number), entry);
                    out.Append("\n");
                }
            }

            if (!any && !level->removed) {
                out.AppendFormat("  conn {}: not loaded there\n", shown(number));
            }
        }

        if (options.connection == 0 && !level->removed) {
            out.AppendFormat("  open on {} connections\n", open);
        }
    }

    // 이쪽에 없는 레벨을 올린 연결이다.
    for (uint32 number = 1; number <= peers_.Size() && !out.HasFailed(); ++number) {
        const Peer* peer = isAsked(number) ? PeerOf(number) : nullptr;
        if (peer == nullptr) {
            continue;
        }

        for (const Entry& entry : peer->entries) {
            if (!entry.finished && entry.level == 0 && !byKey_.Contains(entry.key)) {
                AppendEntry(out, shown(number), entry);
                out.AppendFormat(": level {} with {} actors is not loaded here\n", entry.key,
                                 entry.memberCount);
            }
        }

        if (peer->mismatched) {
            out.AppendFormat("  conn {}: its level {} differs from the one here\n", shown(number),
                             peer->mismatch.key);
        }
    }

    return out.Status();
}

void NetServerLevels::DescribeLevel(const Level& level, StringBuilderBase& out) const noexcept {
    uint32 untouched = 0;
    uint32 ended = 0;
    for (const Member& member : level.members) {
        untouched += member.registered && owner_->slots_[member.index].untouched ? 1u : 0u;
        ended += member.end != NetMemberEnd::None ? 1u : 0u;
    }

    out.AppendFormat(" {}: {} actors, {} as placed, {} ended, {} changed after loading", level.key,
                     level.members.Size(), untouched, ended, level.lates.Size());
    {
        NetTextNotes notes(out);
        notes.AddIf(level.persistent, "main level");
        notes.AddIf(!level.published, "still being registered");
        if (level.skippedObjects != 0) {
            notes.Next().AppendFormat("{} saved objects of unknown types were skipped",
                                      level.skippedObjects);
        }
    }

    out.Append("\n");
}

void NetServerLevels::DescribeMember(uint32 index, StringBuilderBase& out) const noexcept {
    const NetServerReplication::Slot& slot = owner_->slots_[index];
    if (slot.level == 0) {
        return;
    }

    const Level& level = *levels_[slot.level - 1];
    AppendQuoted(out.Append("  placed in level "), level.name.View());
    const bool late = (slot.entry & LateEntry) != 0;
    const uint32 member = late ? level.lates[slot.entry & ~LateEntry].member : slot.entry;
    if (member != NetLateMemberDesc::NotInRoster) {
        out.AppendFormat(", actor {}", member);
    }

    out.Append(late ? ", replication turned on after loading\n" : "\n");
    if (slot.untouched) {
        out.Append("  as placed: its values are not sent\n");
        return;
    }

    out.Append("  sent because ").Append(NetTouchText(slot.touch));
    if (slot.touch == NetTouch::Value && slot.touchPart < slot.parts.Size()) {
        const NetSchema& schema = owner_->table_->At(slot.parts[slot.touchPart].schema)->Schema();
        out.AppendFormat(": part {} {}", slot.touchPart, schema.Name());
        if (slot.touchField < schema.Fields().Size()) {
            out.AppendFormat(".{}", schema.Fields()[slot.touchField].name);
        }
    }

    out.Append("\n");
}

void NetServerLevels::AppendCell(StringBuilderBase& out, uint32 connection,
                                 NetServerLevelId id) const noexcept {
    const Level* level = LevelOf(id);
    if (level == nullptr) {
        out.Append("a level that was removed is not counted");
        return;
    }

    Peer& peer = *PeerOf(connection);
    AppendQuoted(out, level->name.View());
    if (!level->published) {
        out.Append(" is still being registered and is not counted");
        return;
    }

    if (Holds(peer, level->key)) {
        out.Append(" is loaded there");
        return;
    }

    out.Append(LinkOf(connection, level->key) == NetLevelLink::Closing ? " is closing there"
                                                                       : " is not loaded there");
    if (peer.awaited[id.number - 1]) {
        // 판정이 시작을 적기 앞이면 아직 하나도 지나지 않았다.
        const uint64 waited =
            level->hasWaitStart ? watched_.NsSince(level->waitStart) / NetMsToNs(1) : 0;
        const uint32 limit = owner_->interest_.CellWaitMs();
        out.AppendFormat(" but is awaited for {} ms more, so what is near already stays",
                         waited < limit ? limit - waited : uint64{0});
    }
}

void NetServerLevels::AppendMissingCells(StringBuilderBase& out, uint32 connection,
                                         Span<const NetServerLevelId> levels,
                                         bool isKept) const noexcept {
    Peer& peer = *PeerOf(connection);
    bool isFirst = true;
    for (const NetServerLevelId id : levels) {
        if (IsMissing(peer, id, isKept)) {
            AppendCell(out.Append(isFirst ? "cell " : "; cell "), connection, id);
            isFirst = false;
        }
    }
}

void NetServerLevels::DescribeCells(StringBuilderBase& out, uint32 connection,
                                    Span<const NetServerLevelId> levels) const noexcept {
    for (usize at = 0; at < levels.Size(); ++at) {
        AppendCell(out.Append(at == 0 ? "" : "; "), connection, levels[at]);
    }

    out.Append(levels.IsEmpty() ? "none at its place\n" : "\n");
}

bool NetServerLevels::IsOpen(uint32 connection, uint32 level) const noexcept {
    return LinkOf(connection, levels_[level - 1]->key) == NetLevelLink::Open;
}

StringView NetServerLevels::LinkTextOf(uint32 connection, uint32 level) const noexcept {
    return LevelLinkText(LinkOf(connection, levels_[level - 1]->key));
}

} // namespace rocks::net
