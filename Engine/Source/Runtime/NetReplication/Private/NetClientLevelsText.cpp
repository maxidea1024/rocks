#include "NetStateTextParts.h"

#include <NetReplication/NetClientLevels.h>

// 받는 쪽의 레벨을 글로 쓴다(Docs/Design/GameNetworking 6.57절). 읽기만 한다.
namespace rocks::net {

Result<void> NetClientLevels::Describe(StringBuilderBase& out) const noexcept {
    if (levels_.IsEmpty()) {
        return out.TryAppend("no level with replicated actors is loaded\n");
    }

    for (const UniquePtr<Level>& level : levels_) {
        AppendQuoted(out.Append("level "), level->name.View());
        out.AppendFormat(" {} (load {}): {} actors, ", level->key, level->serial,
                         level->MemberCount());
        if (level->IsGone()) {
            out.Append("unloaded here; the server has not confirmed it\n");
        } else if (!level->reported) {
            out.Append("not reported to the server yet\n");
        } else if (level->closed) {
            out.Append("the server unloaded it; its actors no longer change\n");
        } else if (level->complete) {
            out.Append("follows the server\n");
        } else {
            out.AppendFormat("waits for its numbers for {:.1f} s; {} received\n",
                             static_cast<double>(level->waitedNs) / NanosecondsPerSecond,
                             level->nextMember);
        }

        if (level->reloadAsked && !level->IsGone()) {
            out.Append("  the server asked to load it again\n");
        }
    }

    return out.Status();
}

StringView NetClientLevels::NameOf(uint32 serial) const noexcept {
    const Level* level = Find(serial);
    return level != nullptr ? level->name.View() : StringView();
}

} // namespace rocks::net
