#include "NetRpcHold.h"

#include <Core/Move.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

NetHeldRpc::NetHeldRpc(NetRpcArguments&& arguments, NetRpcLiterals&& others) noexcept
    : values(Move(arguments)), literals(Move(others)) {
}

NetRpcHold::Line::Line(ObjectHandle object) noexcept : root(object), calls(NetAllocator()) {
}

NetRpcHold::NetRpcHold() noexcept : lines_(NetAllocator()), byRoot_(NetAllocator()) {
}

NetRpcHold::Line* NetRpcHold::Find(ObjectHandle root) const noexcept {
    Line* const* line = byRoot_.Find(root);
    return line != nullptr ? *line : nullptr;
}

Result<void> NetRpcHold::TryAdd(ObjectHandle root, UniquePtr<NetHeldRpc> call) noexcept {
    Line* line = Find(root);
    UniquePtr<Line> fresh;
    if (line == nullptr) {
        auto made = UniquePtr<Line>::TryMake(NetAllocator(), root);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        fresh = Move(made.Value());
        line = fresh.Get();
    }

    const usize bytes = call->bytes;
    usize& total = call->large ? line->largeBytes : line->bytes;
    if (auto added = line->calls.TryPushBack(Move(call)); !added) {
        return added;
    }

    if (fresh) {
        if (auto listed = lines_.TryPushBack(Move(fresh)); !listed) {
            return listed;
        }

        if (auto known = byRoot_.Insert(root, line); !known) {
            (void)lines_.TryPopBack();
            return Result<void>::Failure(known.Error());
        }
    }

    total += bytes;
    ++count_;
    return Result<void>::Success();
}

void NetRpcHold::Trim() noexcept {
    usize kept = 0;
    for (usize at = 0; at < lines_.Size(); ++at) {
        if (lines_[at]->calls.IsEmpty()) {
            (void)byRoot_.Erase(lines_[at]->root);
            lines_[at].Reset();
        } else {
            if (kept != at) {
                lines_[kept] = Move(lines_[at]);
            }

            ++kept;
        }
    }

    (void)lines_.TryResize(kept);
}

} // namespace rocks::net
