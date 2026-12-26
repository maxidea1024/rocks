#include "NetStateTextParts.h"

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
    const auto shown = [&](uint32 connection) noexcept {
        return ShownConnection(options, connection);
    };
    const auto isAsked = [&](uint32 connection) noexcept {
        return options.connection == 0 || options.connection == connection;
    };
    bool any = false;
    for (usize at = 0; at < levels_.Size() && !out.HasFailed(); ++at) {
        const Level* level = levels_[at].Get();
        if (level == nullptr) {
            continue;
        }

        any = true;
        AppendQuoted(out.Append("level "), level->name.View());
        if (level->removed) {
            out.AppendFormat(" {}: removed; {} connections have not confirmed it\n", level->key,
                             level->holders);
            continue;
        }

        uint32 untouched = 0;
        uint32 ended = 0;
        for (const Member& member : level->members) {
            untouched += member.registered && owner_->slots_[member.index].untouched ? 1u : 0u;
            ended += member.end != NetMemberEnd::None ? 1u : 0u;
        }

        out.AppendFormat(" {}: {} actors, {} as placed, {} ended, {} changed after loading",
                         level->key, level->members.Size(), untouched, ended, level->lates.Size());
        {
            NetTextNotes notes(out);
            notes.AddIf(level->persistent, "main level");
            notes.AddIf(!level->published, "still being registered");
            if (level->skippedObjects != 0) {
                notes.Next().AppendFormat("{} saved objects of unknown types were skipped",
                                          level->skippedObjects);
            }
        }

        out.Append("\n");
        // 대부분은 열려 있다. 열리지 않은 것만 하나씩 적는다.
        uint32 open = 0;
        for (uint32 number = 1; number <= peers_.Size(); ++number) {
            Peer* peer = isAsked(number) ? PeerOf(number) : nullptr;
            if (peer == nullptr) {
                continue;
            }

            const uint32* serial = peer->byKey.Find(level->key);
            const Entry* latest = serial != nullptr ? FindEntry(*peer, *serial) : nullptr;
            const Entry* earlier = OpenEntry(*peer, static_cast<uint32>(at + 1));
            const bool isOpen = latest != nullptr && latest->link == NetLevelLink::Open;
            open += isOpen ? 1u : 0u;
            if (latest != nullptr && (!isOpen || options.connection != 0)) {
                AppendEntry(out, shown(number), *latest);
                out.Append("\n");
            }

            // 내렸다 다시 올린 연결에는 닫는 중인 것이 함께 있다.
            if (earlier != nullptr && earlier != latest) {
                AppendEntry(out, shown(number), *earlier);
                out.Append("\n");
            }

            if (latest == nullptr && earlier == nullptr) {
                out.AppendFormat("  conn {}: not loaded there\n", shown(number));
            }
        }

        if (options.connection == 0) {
            out.AppendFormat("  open on {} connections\n", open);
        }
    }

    if (!any) {
        out.Append("no level with replicated actors is loaded\n");
    }

    // 이쪽에 없는 레벨을 올린 연결이다.
    for (uint32 number = 1; number <= peers_.Size() && !out.HasFailed(); ++number) {
        const Peer* peer = isAsked(number) ? PeerOf(number) : nullptr;
        if (peer == nullptr) {
            continue;
        }

        for (const Entry& entry : peer->entries) {
            if (!entry.finished && !entry.unloaded && !byKey_.Contains(entry.key)) {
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

StringView NetServerLevels::LinkTextOf(uint32 connection, uint32 level) const noexcept {
    return LevelLinkText(LinkOf(connection, levels_[level - 1]->key));
}

} // namespace rocks::net
