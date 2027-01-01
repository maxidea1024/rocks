#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetValueHash.h>
#include <Object/ClassDefaultInstance.h>
#include <Platform/FloatingPointEnvironment.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 등록하지 않은 객체의 복제 필드를 견주는 해시의 시험이다(Docs/Design/GameNetworking 6.69·6.70절).
namespace rocks::net::test {
namespace net_value_hash_tests_file {

using namespace reflection_fixture;

// 등록하지 않은 T 하나다.
template <class T>
struct Loose {
    explicit Loose(ReplicationTypes& types) noexcept : names(&types.names) {
        const uint32 number = types.table.Find(TypeIdOf<T>());
        REQUIRE(number != NetSchemaTable::NotFound);
        type = types.table.At(number).Get();
        REQUIRE(object.Create(types.allocator, type->Type()));
    }

    T& Get() noexcept {
        return static_cast<T&>(object.GetMutable());
    }

    ContentHash Hash() const noexcept {
        auto hash = HashNetValues(*type, object.Get(), names);
        CHECK(hash);
        return hash ? hash.Value() : ContentHash{};
    }

    NamePool* names;
    const NetTypeSchema* type = nullptr;
    ClassDefaultInstance object;
};

// 보내는 조건과 형식이 다른 필드마다 하나씩 바꾼다.
TEST(NetValueHash_CoversEveryReplicatedField) {
    ReplicationTypes types;
    const ContentHash base = Loose<ReplicatedModel>(types).Hash();
    CHECK(Loose<ReplicatedModel>(types).Hash() == base);

    using Change = void (*)(ReplicatedModel& model) noexcept;
    const Change changes[] = {
        [](ReplicatedModel& model) noexcept { model.health = 99; },
        [](ReplicatedModel& model) noexcept { model.ammo = 1; },                     // OwnerOnly
        [](ReplicatedModel& model) noexcept { model.team = 1; },                     // InitialOnly
        [](ReplicatedModel& model) noexcept { model.aim = Vec3(0.0f, 1.0f, 0.0f); }, // SkipOwner
        [](ReplicatedModel& model) noexcept { CHECK(model.title.TryAssign("a")); },
        [](ReplicatedModel& model) noexcept { model.stance = ReplicatedStance::Prone; },
        [](ReplicatedModel& model) noexcept { model.velocity = Vec3d(0.0, 0.0, 1.0); },
        [](ReplicatedModel& model) noexcept { CHECK(model.scores.TryPushBack(0)); },
        [](ReplicatedModel& model) noexcept { model.marker = Vec3(0.0f, 0.0f, 0.0f); },
        [](ReplicatedModel& model) noexcept { model.slots[2] = 1; },
        [](ReplicatedModel& model) noexcept { model.lastHit.damage = 1; },
        [](ReplicatedModel& model) noexcept { model.splitHit.damage = 1; },
    };
    Array<ContentHash> seen(types.allocator);
    REQUIRE(seen.TryPushBack(base));
    for (const Change change : changes) {
        Loose<ReplicatedModel> loose(types);
        change(loose.Get());
        const ContentHash hash = loose.Hash();
        for (const ContentHash& other : seen) {
            CHECK(!(hash == other));
        }

        REQUIRE(seen.TryPushBack(hash));
    }

    // 복제하지 않는 필드와, 양자화하면 같은 값이다.
    Loose<ReplicatedModel> same(types);
    same.Get().local = 7;
    same.Get().velocity = Vec3d(0.0001, 0.0, 0.0);
    CHECK(same.Hash() == base);
}

// 다른 라이브러리가 반올림을 바꿔 놓은 클라이언트도 서버와 같은 schema와 기본값의 해시를 만든다.
// 다르면 참가가 거절된다.
TEST(NetValueHash_IgnoresTheFloatingPointSettings) {
    const auto hash = []() noexcept {
        ReplicationTypes types;
        Loose<ReplicatedModel> loose(types);
        ReplicatedModel& model = loose.Get();
        model.velocity = Vec3d(0.123456789, -98.7654321, 1.0 / 3.0);
        model.look = Rotator<double>(12.3456789, 45.678, -170.0001);
        model.aim = Vec3(0.3f, -0.7f, 0.11f);
        model.facing = Quat(0.1f, 0.2f, 0.3f, 0.9f);
        model.lastHit.point = Vec3(0.123456f, -77.7777f, 1.0f / 3.0f);
        struct Hashes {
            ContentHash type;
            ContentHash value;
        };
        return Hashes{loose.type->Hash(), loose.Hash()};
    };
    const auto expected = hash();
    const uint64 usual = platform::detail::ReadFloatingPointControl();
    for (const uint64 change :
         {platform::detail::RoundTowardZeroBits(), platform::detail::FlushToZeroBit()}) {
        platform::detail::WriteFloatingPointControl(usual | change);
        const auto changed = hash();
        platform::detail::WriteFloatingPointControl(usual);
        CHECK((changed.type == expected.type && changed.value == expected.value));
    }
}

// 두 프로세스의 이름 번호는 다르다. 글자로 더해야 같다.
TEST(NetValueHash_NamesAreHashedAsText) {
    ReplicationTypes here;
    ReplicationTypes there;
    REQUIRE(there.names.TryIntern("Filler"));
    const auto entitle = [](Loose<ReplicatedReferences>& loose, const char* title,
                            const char* first, const char* second) noexcept {
        for (const char* tag : {first, second}) {
            auto name = loose.names->TryIntern(tag);
            CHECK(name && loose.Get().tags.Add(name.Value()));
        }

        auto name = loose.names->TryIntern(title);
        CHECK(name);
        loose.Get().title = name ? name.Value() : Name{};
    };
    Loose<ReplicatedReferences> left(here);
    Loose<ReplicatedReferences> right(there);
    const ContentHash untitled = left.Hash();
    CHECK(right.Hash() == untitled);
    entitle(left, "Captain", "Red", "Blue");
    entitle(right, "Captain", "Blue", "Red");
    CHECK(!(left.Get().title == right.Get().title));
    CHECK(left.Hash() == right.Hash() && !(left.Hash() == untitled));
    Loose<ReplicatedReferences> other(here);
    entitle(other, "Medic", "Red", "Blue");
    CHECK(!(other.Hash() == left.Hash()));
}

// 보낼 수 없는 값은 오류가 아니다. 처음 값과 같은 것으로 보지도 않는다.
TEST(NetValueHash_RefusedValuesAreNotTheDefault) {
    ReplicationTypes types;
    Loose<ReplicatedModel> full(types);
    const ContentHash base = full.Hash();
    // NetMaxCount가 8이다.
    for (int32 score = 0; score < 9; ++score) {
        REQUIRE(full.Get().scores.TryPushBack(score % 3));
    }

    const ContentHash refused = full.Hash();
    CHECK(!(refused == base) && full.Hash() == refused);
    full.Get().health = 1;
    CHECK(!(full.Hash() == refused));
}

TEST(NetValueHash_ReportsOutOfMemory) {
    // 상태 밖 글은 schema를 만든 allocator에서 나온다. schema도 실패하는 것으로 만든다.
    SystemAllocator allocator;
    rocks::test::NFailAllocator failing(allocator);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    Loose<ReplicatedModel> loose(types);
    // 상태 안에 담기지 않는 글이다.
    REQUIRE(loose.Get().title.TryAssign("a title of thirty two characters"));
    const ContentHash expected = loose.Hash();
    uint64 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto hash = HashNetValues(*loose.type, loose.object.Get(), loose.names);
        const bool reached = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!reached) {
            REQUIRE(hash);
            CHECK(hash.Value() == expected);
            break;
        }

        // 할당이 실패했으면 반쯤 더한 값을 주지 않는다.
        CHECK(!hash && hash.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace net_value_hash_tests_file
} // namespace rocks::net::test
