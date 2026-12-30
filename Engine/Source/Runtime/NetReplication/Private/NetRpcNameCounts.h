#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

// 기다리는 RPC를 이름마다 센다: "Door::Open x3, Pawn::Hit x1". 로그에만 쓴다. 넣은 이름은 이것보다
// 오래 살아야 한다.
class NetRpcNameCounts {
public:
    NetRpcNameCounts() noexcept : entries_(NetAllocator()) {
    }

    void Add(StringView name) noexcept {
        for (Entry& entry : entries_) {
            if (entry.name == name) {
                ++entry.count;
                return;
            }
        }

        if (!entries_.TryPushBack(Entry{.name = name, .count = 1})) {
            ++unlisted_;
        }
    }

    // 오류: out의 것.
    Result<void> Write(StringBuilderBase& out) const noexcept {
        StringView separator = "";
        for (const Entry& entry : entries_) {
            out.AppendFormat("{}{} x{}", separator, entry.name, entry.count);
            separator = ", ";
        }

        if (unlisted_ != 0) {
            out.AppendFormat("{}{} more", separator, unlisted_);
        }

        return out.Status();
    }

private:
    struct Entry {
        StringView name;
        uint32 count = 0;
    };

    Array<Entry> entries_;
    uint32 unlisted_ = 0; // 적을 메모리가 없었다
};

} // namespace rocks::net
