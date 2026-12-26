#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReferenceIndex.h>

// 어느 필드가 어느 대상을 가리키는지의 기록의 시험이다(Docs/Design/GameNetworking 6.17절).
namespace rocks::net::test {
namespace net_reference_index_tests_file {

constexpr uint32 States = 5;
constexpr uint32 Fields = 3;
constexpr uint64 Targets = 7;

NetReferenceUser User(uint32 state, uint32 field) noexcept {
    return NetReferenceUser{
        .state = NetStateRef{.pool = state % 2, .cell = state}, .field = field, .owner = state};
}

uint32 UsersOf(const NetReferenceIndex& index, uint64 target) noexcept {
    uint32 count = 0;
    index.VisitUsers(target, [&](const NetReferenceUser&) noexcept { ++count; });
    return count;
}

TEST(NetReferenceIndex_FieldsAreFoundByTarget) {
    NetReferenceIndex index;
    const NetReferenceTarget first[] = {{.key = 4}, {.key = 9, .missing = true}, {.key = 4}};
    REQUIRE(index.Assign(User(1, 2), first));
    CHECK((index.Count() == 3 && index.MissingCount() == 1));
    CHECK((UsersOf(index, 4) == 2 && UsersOf(index, 9) == 1 && UsersOf(index, 5) == 0));
    index.VisitUsers(9, [](const NetReferenceUser& user) noexcept {
        CHECK((user.state == User(1, 2).state && user.field == 2 && user.owner == 1));
    });

    // 같은 상태의 다른 필드는 그대로 있다.
    const NetReferenceTarget second[] = {{.key = 9}};
    REQUIRE(index.Assign(User(1, 0), second));
    REQUIRE(index.Assign(User(1, 2), second));
    CHECK((index.Count() == 2 && index.MissingCount() == 0));
    CHECK((UsersOf(index, 4) == 0 && UsersOf(index, 9) == 2));
    REQUIRE(index.Assign(User(1, 2), {}));
    CHECK((index.Count() == 1 && UsersOf(index, 9) == 1));
    REQUIRE(index.Assign(User(2, 2), first));
    index.RemoveState(User(1, 0).state);
    CHECK((index.Count() == 3 && UsersOf(index, 9) == 1));
    index.RemoveState(User(1, 0).state);
    index.Clear();
    CHECK((index.Count() == 0 && index.MissingCount() == 0 && UsersOf(index, 4) == 0));
}

// 쓸 때마다 다시 세는 단순한 기록과 견준다. 할당도 가끔 실패시킨다.
TEST(NetReferenceIndex_MatchesAPlainRecord) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetReferenceIndex index;
    InlineArray<NetReferenceTarget, 4> model[States][Fields];
    RandomStream random(77);
    uint32 failures = 0;
    for (uint32 step = 0; step < 20'000; ++step) {
        const uint32 state = random.NextUInt32Below(States);
        const uint32 field = random.NextUInt32Below(Fields);
        const uint32 pick = random.NextUInt32Below(200);
        if (pick == 0) {
            index.Clear();
            for (auto& fields : model) {
                for (auto& targets : fields) {
                    targets.Clear();
                }
            }
        } else if (pick < 20) {
            index.RemoveState(User(state, 0).state);
            for (auto& targets : model[state]) {
                targets.Clear();
            }
        } else {
            InlineArray<NetReferenceTarget, 4> targets;
            for (uint32 count = random.NextUInt32Below(5); count != 0; --count) {
                targets.PushBack(NetReferenceTarget{.key = random.NextUInt32Below(Targets),
                                                    .missing = random.NextUInt32Below(3) == 0});
            }

            if (pick < 60) {
                failing.FailOnAttempt(1 + random.NextUInt32Below(3));
            }

            const auto assigned = index.Assign(
                User(state, field), Span<const NetReferenceTarget>(targets.Data(), targets.Size()));
            failing.DisableFailure();
            if (assigned) {
                model[state][field] = targets;
            } else {
                CHECK(assigned.Error() == ErrorCode::OutOfMemory);
                ++failures;
            }
        }

        usize count = 0;
        usize missing = 0;
        uint32 users[Targets] = {};
        for (const auto& fields : model) {
            for (const auto& targets : fields) {
                for (const NetReferenceTarget& target : targets) {
                    ++count;
                    missing += target.missing ? 1 : 0;
                    ++users[target.key];
                }
            }
        }

        bool same = index.Count() == count && index.MissingCount() == missing;
        for (uint64 target = 0; target < Targets; ++target) {
            same = same && UsersOf(index, target) == users[target];
        }

        if (!same) {
            CHECK(same);
            return;
        }
    }

    CHECK(failures != 0);
}

// 앞에서 본 것만 나온다. 다시 적은 것과 자리를 다시 쓴 것은 새것이다.
TEST(NetReferenceIndex_LastingMissingTargetsAreVisited) {
    NetReferenceIndex index;
    const auto visited = [&index](uint64 expected) noexcept {
        uint32 count = 0;
        index.VisitLastingMissing([&](const NetReferenceUser&, uint64 target) noexcept {
            CHECK(target == expected);
            ++count;
        });
        return count;
    };
    const NetReferenceTarget missing[] = {{.key = 4}, {.key = 9, .missing = true}};
    const NetReferenceTarget known[] = {{.key = 4}, {.key = 9}};
    CHECK(visited(0) == 0);
    REQUIRE(index.Assign(User(1, 2), missing));
    CHECK(visited(9) == 0);
    CHECK(visited(9) == 1);
    CHECK(visited(9) == 1);

    // 생겼다가 다시 없어졌다.
    REQUIRE(index.Assign(User(1, 2), known));
    CHECK(visited(9) == 0);
    REQUIRE(index.Assign(User(1, 2), missing));
    CHECK(visited(9) == 0);
    CHECK(visited(9) == 1);

    // 빈 자리는 지나치고, 그 자리를 다시 쓴 것은 처음 보는 것이다.
    REQUIRE(index.Assign(User(2, 0), missing));
    index.RemoveState(User(1, 2).state);
    CHECK(visited(9) == 0);
    CHECK(visited(9) == 1);
    index.RemoveState(User(2, 0).state);
    CHECK((visited(9) == 0 && index.MissingCount() == 0));
    REQUIRE(index.Assign(User(3, 1), missing));
    CHECK(visited(9) == 0);
    CHECK(visited(9) == 1);
    index.Clear();
    CHECK(visited(9) == 0);
}

// 여럿을 적다가 도중에 실패하면 전의 기록만 남는다.
TEST(NetReferenceIndex_FailuresKeepThePreviousRecord) {
    constexpr usize Many = 100;
    NetReferenceTarget many[Many];
    for (usize at = 0; at < Many; ++at) {
        many[at] = NetReferenceTarget{.key = at + 1, .missing = true};
    }

    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    const NetReferenceTarget previous[] = {{.key = 1}, {.key = 500}};
    uint32 failures = 0;
    for (uint32 attempt = 1;; ++attempt) {
        NetReferenceIndex index;
        REQUIRE(index.Assign(User(1, 1), previous));
        failing.FailOnAttempt(attempt);
        const auto assigned = index.Assign(User(1, 1), many);
        failing.DisableFailure();
        if (assigned) {
            CHECK((index.Count() == Many && index.MissingCount() == Many));
            CHECK((UsersOf(index, 500) == 0 && UsersOf(index, Many) == 1));
            break;
        }

        ++failures;
        CHECK(assigned.Error() == ErrorCode::OutOfMemory);
        CHECK((index.Count() == 2 && index.MissingCount() == 0));
        CHECK((UsersOf(index, 1) == 1 && UsersOf(index, 2) == 0 && UsersOf(index, 500) == 1));
    }

    CHECK(failures > 3);
}

// 한 번 쓴 만큼은 다시 쓴다. 오래 도는 서버에서 기록이 자라지 않는다.
TEST(NetReferenceIndex_WarmRecordsNeedNoMemory) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetReferenceIndex index;
    const NetReferenceTarget even[] = {{.key = 2}, {.key = 4}, {.key = 6}};
    const NetReferenceTarget odd[] = {{.key = 1}, {.key = 3, .missing = true}, {.key = 5}};
    const auto churn = [&]() noexcept {
        bool assigned = true;
        for (uint32 state = 0; state < States; ++state) {
            assigned = assigned && index.Assign(User(state, 0), even) &&
                       index.Assign(User(state, 0), odd) && index.Assign(User(state, 1), even);
            index.RemoveState(User(state, 0).state);
        }

        return assigned;
    };
    REQUIRE(churn());
    failing.FailFromAttempt(1);
    for (uint32 round = 0; round < 1'000; ++round) {
        REQUIRE(churn());
    }

    failing.DisableFailure();
    CHECK((index.Count() == 0 && index.MissingCount() == 0));
}

} // namespace net_reference_index_tests_file
} // namespace rocks::net::test
