#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/EntityLinkTable.h>

// 연결 표의 색인이 넣고 빼는 어떤 차례에도 맞는지, 단순한 목록과 견주는 시험이다. 채우고 놓는
// 규칙은 WorldEntityLinkTests.cpp와 WorldEntityLinkStartTests.cpp에 있다.
namespace rocks::entity_link_table_tests_file {

using detail::EntityLink;
using detail::EntityLinkTable;

namespace {

constexpr uint32 Entities = 5;
constexpr uint32 Actors = 4;
constexpr usize MostLinks = 40;

Guid EntityAt(uint32 index) noexcept {
    return Guid{0x454c5454ull, index + 1ull};
}

// 0번은 Actor 안의 것이 아닌 연결의 null이다.
ObjectHandle ActorAt(uint32 index) noexcept {
    ObjectHandle actor;
    if (index != 0) {
        actor.registry = 1;
        actor.slot = index;
        actor.generation = 1;
    }

    return actor;
}

ObjectHandle ReferrerAt(uint32 serial) noexcept {
    ObjectHandle referrer;
    referrer.registry = 1;
    referrer.slot = 1000 + serial;
    referrer.generation = 1;
    return referrer;
}

struct Expected {
    ObjectHandle referrer;
    uint32 entity = 0;
    uint32 actor = 0;
};

struct Model {
    explicit Model(Allocator& allocator) noexcept
        : allocator(allocator), table(allocator), rows(allocator) {
    }

    uint32 Next(uint32 limit) noexcept {
        random ^= random << 13;
        random ^= random >> 7;
        random ^= random << 17;
        return static_cast<uint32>(random % limit);
    }

    Result<void> Add() noexcept {
        const Expected row{ReferrerAt(serial), Next(Entities), Next(Actors)};
        EntityLink link(allocator);
        link.referrer = row.referrer;
        link.entity = EntityAt(row.entity);
        link.actor = ActorAt(row.actor);
        auto added = table.Add(Move(link));
        if (added) {
            ++serial;
            CHECK(rows.TryPushBack(row));
        }

        return added;
    }

    void Forget(ObjectHandle referrer) noexcept {
        for (usize index = 0; index < rows.Size(); ++index) {
            if (rows[index].referrer == referrer) {
                CHECK(rows.TryRemoveAt(index));
                return;
            }
        }

        CHECK(false);
    }

    bool Has(const EntityLink& link) const noexcept {
        for (const Expected& row : rows) {
            if (row.referrer == link.referrer) {
                return EntityAt(row.entity) == link.entity && ActorAt(row.actor) == link.actor;
            }
        }

        return false;
    }

    // 표의 두 색인이 rows와 같은지다. 사슬의 앞뒤 번호가 서로 맞는지도 본다.
    bool Agrees() const noexcept {
        const Span<const EntityLink> links = table.Links();
        bool same = links.Size() == rows.Size();
        for (const EntityLink& link : links) {
            same = same && Has(link);
        }

        for (uint32 entity = 0; entity < Entities; ++entity) {
            usize expected = 0;
            for (const Expected& row : rows) {
                expected += row.entity == entity ? 1 : 0;
            }

            same = same && Walk(table.First(EntityAt(entity)), &EntityLink::byEntity, expected,
                                [&](const EntityLink& link) noexcept {
                                    return link.entity == EntityAt(entity);
                                });
        }

        for (uint32 actor = 0; actor < Actors; ++actor) {
            usize expected = 0;
            for (const Expected& row : rows) {
                expected += row.actor == actor ? 1 : 0;
            }

            same = same && Walk(table.FirstOf(ActorAt(actor)), &EntityLink::byActor, expected,
                                [&](const EntityLink& link) noexcept {
                                    return link.actor == ActorAt(actor);
                                });
        }

        return same;
    }

    template <typename Matches>
    bool Walk(uint32 first, detail::EntityLinkChain EntityLink::* chain, usize expected,
              Matches&& matches) const noexcept {
        const Span<const EntityLink> links = table.Links();
        uint32 previous = EntityLinkTable::None;
        usize count = 0;
        for (uint32 at = first; at != EntityLinkTable::None; at = (links[at].*chain).next) {
            if (at >= links.Size() || (links[at].*chain).previous != previous ||
                !matches(links[at]) || ++count > expected) {
                return false;
            }

            previous = at;
        }

        return count == expected;
    }

    Allocator& allocator;
    EntityLinkTable table;
    Array<Expected> rows;
    uint64 random = 0x9E3779B97F4A7C15ull;
    uint32 serial = 0;
};

} // namespace

// 넣기, 하나 빼기, 훑으면서 빼기, Actor째 빼기, 버린 것 치우기, Actor를 바꾸고 다시 짓기를 아무
// 차례로나 해도 목록과 같다.
TEST(EntityLinkTable_AgreesWithAPlainList) {
    SystemAllocator allocator;
    Model model(allocator);
    for (uint32 step = 0; step < 20000; ++step) {
        const uint32 action = model.Next(16);
        const uint32 size = static_cast<uint32>(model.rows.Size());
        if (action < 8) {
            if (size < MostLinks) {
                REQUIRE(model.Add());
            }
        } else if (action < 11) {
            if (size != 0) {
                const uint32 index = model.Next(size);
                model.Forget(model.table.Links()[index].referrer);
                CHECK(model.table.Remove(index) == EntityLinkTable::None);
            }
        } else if (action < 13) {
            // 문서의 사용 예처럼 훑으면서 뺀다. 남은 것을 빠짐없이 본다.
            const bool byEntity = action == 11;
            const uint32 key = model.Next(byEntity ? Entities : Actors);
            const auto chain = byEntity ? &EntityLink::byEntity : &EntityLink::byActor;
            usize visited = 0;
            usize expected = 0;
            for (const Expected& row : model.rows) {
                expected += (byEntity ? row.entity : row.actor) == key ? 1 : 0;
            }

            uint32 at =
                byEntity ? model.table.First(EntityAt(key)) : model.table.FirstOf(ActorAt(key));
            while (at != EntityLinkTable::None) {
                const EntityLink& link = model.table.Links()[at];
                const uint32 next = (link.*chain).next;
                ++visited;
                if (model.Next(2) == 0) {
                    model.Forget(link.referrer);
                    at = model.table.Remove(at, next);
                } else {
                    at = next;
                }
            }

            CHECK(visited == expected);
        } else if (action == 13) {
            const uint32 actor = model.Next(Actors);
            model.table.RemoveOf(ActorAt(actor));
            for (usize index = model.rows.Size(); index > 0; --index) {
                if (model.rows[index - 1].actor == actor) {
                    REQUIRE(model.rows.TryRemoveAt(index - 1));
                }
            }
        } else if (action == 14) {
            for (EntityLink& link : model.table.Links()) {
                if (model.Next(3) == 0) {
                    model.Forget(link.referrer);
                    link.referrer = ObjectHandle{};
                }
            }

            model.table.Compact();
        } else {
            // 재생성이 Actor를 서로 바꾸거나 하나로 모은다.
            uint32 to[Actors] = {};
            for (uint32 actor = 1; actor < Actors; ++actor) {
                to[actor] = 1 + model.Next(Actors - 1);
            }

            for (EntityLink& link : model.table.Links()) {
                link.actor = ActorAt(link.actor.IsNull() ? 0 : to[link.actor.slot]);
            }

            for (Expected& row : model.rows) {
                row.actor = to[row.actor];
            }

            model.table.ReindexActors();
        }

        REQUIRE(model.Agrees());
    }

    model.table.Clear();
    REQUIRE(model.rows.TryResize(0));
    CHECK(model.Agrees());
}

// 어느 할당이 실패해도 표는 그대로다.
TEST(EntityLinkTable_FailedAddsLeaveNothing) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    uint32 failures = 0;
    {
        Model model(failing);
        // 목록 자신의 할당은 실패시키지 않는다.
        REQUIRE(model.rows.TryReserve(MostLinks));
        while (model.rows.Size() < MostLinks) {
            for (uint64 attempt = 1; attempt < 16; ++attempt) {
                failing.FailOnAttempt(attempt);
                const auto added = model.Add();
                failing.DisableFailure();
                REQUIRE(model.Agrees());
                if (added) {
                    break;
                }

                CHECK(added.Error() == ErrorCode::OutOfMemory);
                ++failures;
            }
        }
    }

    CHECK(failures > 3);
    CHECK(system.Stats().liveAllocations == 0);
}

} // namespace rocks::entity_link_table_tests_file
