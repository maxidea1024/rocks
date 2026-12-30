#pragma once

#include "NetReplicationTestSupport.h"

#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <stdio.h>

// 진단의 글을 읽는 시험 도구다(Docs/Design/GameNetworking 7.31·7.32절).
namespace rocks::net::test {

// net.why, net.scope, net.grid, net.filters의 글에 이 말이 있는지 본다. 없으면 글을 보여 준다.
class WhyReader {
public:
    explicit WhyReader(ReplicationTypes& types, const NetServerReplication& server) noexcept
        : allocator_(types.allocator), server_(&server), text_(types.allocator) {
    }

    // 다음에 읽을 때까지 산다.
    StringView Why(NetObjectId id, uint32 connection) noexcept {
        return Read([&](StringBuilderBase& out) noexcept {
            return server_->DescribeWhy(id, {.connection = connection}, out);
        });
    }

    StringView Scope(uint32 connection) noexcept {
        return Read([&](StringBuilderBase& out) noexcept {
            return server_->DescribeScope({.connection = connection}, out);
        });
    }

    StringView Grid() noexcept {
        return Read(
            [&](StringBuilderBase& out) noexcept { return server_->DescribeGrid({}, out); });
    }

    StringView Filters() noexcept {
        return Read([&](StringBuilderBase& out) noexcept { return server_->DescribeFilters(out); });
    }

    bool Says(NetObjectId id, uint32 connection, StringView expected) noexcept {
        return Has(Why(id, connection), expected);
    }

    // before와 after 사이에 이 객체의 번호가 있다.
    bool Says(NetObjectId id, uint32 connection, StringView before, NetObjectId other,
              StringView after = {}) noexcept {
        StringBuilder<> expected(allocator_);
        CHECK(expected.TryAppendFormat("{}#{}.{}{}", before, other.Index(), other.Generation(),
                                       after));
        return Has(Why(id, connection), expected.View());
    }

    static bool Has(StringView text, StringView expected) noexcept {
        if (text.Contains(expected)) {
            return true;
        }

        printf("  \"%.*s\" is not in\n%.*s", static_cast<int>(expected.ByteCount()),
               expected.Data(), static_cast<int>(text.ByteCount()), text.Data());
        return false;
    }

private:
    template <typename Fn>
    StringView Read(Fn&& describe) noexcept {
        StringBuilder<> text(allocator_);
        CHECK(describe(text));
        CHECK(text_.TryAssign(text.View()));
        return text_.View();
    }

    Allocator& allocator_;
    const NetServerReplication* server_;
    String text_;
};

} // namespace rocks::net::test
