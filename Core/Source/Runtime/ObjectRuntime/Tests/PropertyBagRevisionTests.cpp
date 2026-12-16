#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayout.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 멤버 형식 revision 뒤 묶음 배치 시험이다(리플렉션 B9n4c — Docs/Design/ReflectionExtensions.ko.md
// 28.6절): 낡은 배치는 다시 쓰지 않고 묶음 struct의 새 revision을 등록한다(옛 묶음은 옛 배치로
// 남는다), lease 0인 낡은 배치는 새 revision 등록과 함께 회수된다, 옛 revision 배치는 레코드가
// 회수된 뒤에 표에서 빠진다, 생성 스레드 밖의 낡은 배치는 WrongThread다. 그리고 B9n4a의
// RevertRevision Busy 재시도(lease 0 배치가 현재 revision을 붙잡은 채 되돌리기).
using namespace rocks;
using reflection_fixture::DefaultsMode;
using reflection_fixture::DefaultsPair;
namespace property_bag_revision_tests_file {

namespace {

constexpr Guid RevisionModeId{0x5231, 1};
constexpr Guid RevisionPairId{0x5231, 2};
constexpr Guid RevisionKeyedId{0x5231, 3};
constexpr usize RevisionModeIndex = 0;
constexpr usize RevisionPairIndex = 1;
constexpr int64 RevisionModeValue = 2;
constexpr int32 RevisionPairU = 11;

// 서술 하나를 만든다(이름 할당 실패는 시험 환경 고장이라 Fatal이다).
PropertyBagPropertyDesc RevisionDesc(Allocator& allocator, Guid id, StringView name,
                                     PropertyBagPropertyType type, TypeId typeId) noexcept {
    PropertyBagPropertyDesc desc(allocator);
    desc.id = id;
    if (!desc.name.TryAssign(name)) {
        platform::Fatal("PropertyBag revision test descriptor name allocation failed");
    }

    desc.valueType = type;
    desc.valueTypeId = typeId;
    return desc;
}

// enum·struct를 등록한 TypeRegistry와 그 둘을 담는 서술 목록이다(Mode enum, Pair struct).
struct RevisionFixture {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    TypeRegistrationToken mode{};
    TypeRegistrationToken pair{};
    PropertyBagPropertyDesc descs[2] = {
        RevisionDesc(allocator, RevisionModeId, "Mode", PropertyBagPropertyType::Enum,
                     GeneratedType<DefaultsMode>::Id()),
        RevisionDesc(allocator, RevisionPairId, "Pair", PropertyBagPropertyType::Struct,
                     GeneratedType<DefaultsPair>::Id())};

    bool Start() noexcept {
        auto registeredMode = GeneratedType<DefaultsMode>::Register(types);
        auto registeredPair = GeneratedType<DefaultsPair>::Register(types);
        if (!registeredMode || !registeredPair) {
            return false;
        }

        mode = registeredMode.Value();
        pair = registeredPair.Value();
        return true;
    }

    // enum의 새 revision이다(같은 schema·native 키 — 옛 revision 자신은 충돌에서 빠진다).
    bool ReviseMode() noexcept {
        RuntimeEnumOps ops;
        ops.nativeType = GeneratedType<DefaultsMode>::NativeKey();
        auto next = types.RegisterRevision(mode, GeneratedType<DefaultsMode>::Schema(), ops);
        if (!next) {
            return false;
        }

        mode = next.Value();
        return true;
    }

    bool RevisePair() noexcept {
        auto next = types.RegisterRevision(pair, GeneratedType<DefaultsPair>::Schema(),
                                           GeneratedType<DefaultsPair>::Ops());
        if (!next) {
            return false;
        }

        pair = next.Value();
        return true;
    }

    Span<const PropertyBagPropertyDesc> Descs() const noexcept {
        return Span<const PropertyBagPropertyDesc>(descs, 2);
    }
};

// 생성 스레드 밖에서 한 번 연다(시작 뒤 Join — 순서는 Join이 정한다).
struct RevisionOffThread {
    PropertyBagLayouts* layouts = nullptr;
    Span<const PropertyBagPropertyDesc> descs;
    ErrorCode error = ErrorCode::None;
    PropertyBagError reason = PropertyBagError::None;

    static void Run(void* context) noexcept {
        RevisionOffThread& self = *static_cast<RevisionOffThread*>(context);
        auto lease = self.layouts->Acquire(self.descs, &self.reason);
        self.error = lease ? ErrorCode::None : lease.Error();
    }
};

// 생성 스레드 밖 Acquire의 결과다.
RevisionOffThread AcquireOffThread(RevisionFixture& fixture) noexcept {
    RevisionOffThread job;
    job.layouts = &fixture.types.PropertyBags();
    job.descs = fixture.Descs();
    platform::Thread thread;
    if (thread.Start(&RevisionOffThread::Run, &job) != platform::ThreadStatus::Success ||
        thread.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("PropertyBag revision test thread failed");
    }

    return job;
}

// 묶음을 만들고 Mode·Pair.u를 채운다.
bool FillRevisionBag(RevisionFixture& fixture, PropertyBag& bag) noexcept {
    DefaultsPair value;
    value.u = RevisionPairU;
    return bag.MigrateTo(fixture.types, fixture.allocator, fixture.Descs()).IsOk() &&
           bag.SetEnum("Mode", GeneratedType<DefaultsMode>::Id(), RevisionModeValue).IsOk() &&
           bag.SetStruct("Pair", GeneratedType<DefaultsPair>::Id(), &value).IsOk();
}

// 묶음의 Mode·Pair.u가 채운 값 그대로인지다.
bool RevisionBagIntact(const PropertyBag& bag) noexcept {
    auto mode = bag.GetEnum("Mode", GeneratedType<DefaultsMode>::Id());
    auto pair = bag.GetStruct("Pair", GeneratedType<DefaultsPair>::Id());
    return mode && mode.Value() == RevisionModeValue && pair &&
           static_cast<const DefaultsPair*>(pair.Value())->u == RevisionPairU;
}

} // namespace

// 옛 묶음이 살아 있으면: struct 멤버 revision 뒤 같은 서술은 새 revision 배치(같은 TypeId, 새 멤버
// lease)를 쓰고 옛 묶음은 옛 배치로 값을 그대로 읽는다. 생성 스레드 밖에서는 낡은 배치를 열지
// 않는다(WrongThread). enum revision도 같다. 묶음을 모두 놓은 뒤 Collect가 현재·옛 배치를 모두
// 거두고 Shutdown이 닫힌다.
TEST(PropertyBag_RevisedMembersGetNewLayout) {
    RevisionFixture fixture;
    REQUIRE(fixture.Start());
    TypeRegistry& types = fixture.types;
    PropertyBagLayouts& layouts = types.PropertyBags();
    {
        PropertyBag first;
        REQUIRE(FillRevisionBag(fixture, first));
        const PropertyBagLayout* firstLayout = first.Layout();
        REQUIRE(firstLayout != nullptr);
        CHECK(firstLayout->Revision() == 1 && !firstLayout->HoldsRetiredType());
        CHECK(AcquireOffThread(fixture).error == ErrorCode::None);

        REQUIRE(fixture.RevisePair());
        CHECK(firstLayout->HoldsRetiredType());
        const RevisionOffThread stale = AcquireOffThread(fixture);
        CHECK(stale.error == ErrorCode::WrongThread);
        CHECK(stale.reason == PropertyBagError::LayoutNotRegistered);

        PropertyBag second;
        REQUIRE(FillRevisionBag(fixture, second));
        const PropertyBagLayout* secondLayout = second.Layout();
        REQUIRE(secondLayout != nullptr);
        CHECK(secondLayout != firstLayout);
        CHECK(secondLayout->Type() == firstLayout->Type());
        CHECK(secondLayout->Revision() == 2 && !secondLayout->HoldsRetiredType());
        CHECK(secondLayout->MemberTypeLease(RevisionPairIndex).Revision() == 2);
        CHECK(firstLayout->MemberTypeLease(RevisionPairIndex).Revision() == 1);
        CHECK(layouts.Count() == 2);
        CHECK(RevisionBagIntact(first) && RevisionBagIntact(second));
        CHECK(AcquireOffThread(fixture).error == ErrorCode::None);

        // 같은 서술의 다음 Acquire는 새 배치를 다시 쓴다(더 올리지 않는다).
        PropertyBag same;
        REQUIRE(FillRevisionBag(fixture, same));
        CHECK(same.Layout() == secondLayout);

        // 묶음이 남은 동안은 아무것도 거두지 않는다.
        auto none = layouts.Collect();
        REQUIRE(none);
        CHECK(none.Value() == 0);
        CHECK(layouts.Count() == 2);

        // enum revision: 두 번째 배치도 낡아 세 번째 revision이 된다.
        REQUIRE(fixture.ReviseMode());
        CHECK(secondLayout->HoldsRetiredType());
        PropertyBag third;
        REQUIRE(FillRevisionBag(fixture, third));
        REQUIRE(third.Layout() != nullptr);
        CHECK(third.Layout()->Revision() == 3);
        CHECK(third.Layout()->MemberTypeLease(RevisionModeIndex).Revision() == 2);
        CHECK(layouts.Count() == 3);
        CHECK(RevisionBagIntact(first) && RevisionBagIntact(second) && RevisionBagIntact(third));
    }

    auto collected = layouts.Collect();
    REQUIRE(collected);
    CHECK(collected.Value() == 3);
    CHECK(layouts.Count() == 0);
    CHECK(types.Shutdown());
}

// 옛 묶음이 없으면(lease 0): 낡은 배치는 새 revision 등록 끝의 회수로 바로 사라지고 표에는 새
// 배치 하나만 남는다.
TEST(PropertyBag_IdleRevisedLayoutIsReplaced) {
    RevisionFixture fixture;
    REQUIRE(fixture.Start());
    TypeRegistry& types = fixture.types;
    PropertyBagLayouts& layouts = types.PropertyBags();
    {
        PropertyBag first;
        REQUIRE(FillRevisionBag(fixture, first));
    }

    CHECK(layouts.Count() == 1);
    REQUIRE(fixture.ReviseMode());
    {
        PropertyBag second;
        REQUIRE(FillRevisionBag(fixture, second));
        REQUIRE(second.Layout() != nullptr);
        CHECK(second.Layout()->Revision() == 2);
        CHECK(!second.Layout()->HoldsRetiredType());
        CHECK(layouts.Count() == 1);
        CHECK(RevisionBagIntact(second));
    }

    // 옛 enum revision은 옛 배치가 빠진 뒤 회수된다.
    REQUIRE(types.CollectRetired());
    CHECK(types.Stats().retiredTypes == 0);
    CHECK(types.Shutdown());
}

// Map 키 형식도 멤버 형식이다: 키 enum revision 뒤 같은 서술은 새 revision 배치(새 키 lease)를
// 쓰고 옛 묶음은 옛 배치로 남는다.
TEST(PropertyBag_RevisedMapKeyGetsNewLayout) {
    RevisionFixture fixture;
    REQUIRE(fixture.Start());
    TypeRegistry& types = fixture.types;
    PropertyBagPropertyDesc keyed = RevisionDesc(fixture.allocator, RevisionKeyedId, "Keyed",
                                                 PropertyBagPropertyType::Int32, TypeId{});
    keyed.container = PropertyBagContainerType::Map;
    keyed.keyType = PropertyBagPropertyType::Enum;
    keyed.keyTypeId = GeneratedType<DefaultsMode>::Id();
    const Span<const PropertyBagPropertyDesc> descs(&keyed, 1);
    {
        PropertyBag first;
        REQUIRE(first.MigrateTo(types, fixture.allocator, descs));
        REQUIRE(first.Layout() != nullptr);
        CHECK(!first.Layout()->HoldsRetiredType());
        REQUIRE(fixture.ReviseMode());
        CHECK(first.Layout()->HoldsRetiredType());
        PropertyBag second;
        REQUIRE(second.MigrateTo(types, fixture.allocator, descs));
        REQUIRE(second.Layout() != nullptr);
        CHECK(second.Layout() != first.Layout());
        CHECK(second.Layout()->Revision() == 2);
        CHECK(second.Layout()->MemberKeyLease(0).Revision() == 2);
        CHECK(first.Layout()->MemberKeyLease(0).Revision() == 1);
        CHECK(types.PropertyBags().Count() == 2);
    }

    CHECK(types.Shutdown());
}

// retired 배치는 번호가 아니라 레코드로 가린다: 옛 묶음이 옛 배치(rev 1)를 쥔 채 현재 배치가
// 거둬지고(멤버 enum RevertRevision의 재시도) 같은 서술의 새 등록이 다시 revision 1이 되어도, 옛
// 묶음을 놓으면 옛 배치가 표에서 빠진다. 되돌린 enum은 옛 배치에 다시 현재지만 옛 배치는 retired로
// 남아 새 묶음이 쓰지 않는다.
TEST(PropertyBag_RetiredLayoutTrackedByRecord) {
    RevisionFixture fixture;
    REQUIRE(fixture.Start());
    TypeRegistry& types = fixture.types;
    PropertyBagLayouts& layouts = types.PropertyBags();
    {
        auto previous = types.AcquireValueType(GeneratedType<DefaultsMode>::Id(), TypeKind::Enum);
        REQUIRE(previous);
        PropertyBag third;
        {
            PropertyBag first;
            REQUIRE(FillRevisionBag(fixture, first));
            const PropertyBagLayout* firstLayout = first.Layout();
            REQUIRE(fixture.ReviseMode());
            {
                PropertyBag second;
                REQUIRE(FillRevisionBag(fixture, second));
                CHECK(second.Layout()->Revision() == 2);
            }

            // 두 번째 배치(lease 0)는 되돌리기 재시도가 거둔다.
            auto reverted = types.RevertRevision(fixture.mode, previous.Value());
            REQUIRE(reverted);
            fixture.mode = reverted.Value();
            CHECK(!firstLayout->HoldsRetiredType());
            CHECK(layouts.Count() == 1);

            REQUIRE(FillRevisionBag(fixture, third));
            CHECK(third.Layout() != firstLayout);
            CHECK(third.Layout()->Revision() == 1);
            CHECK(layouts.Count() == 2);
            CHECK(RevisionBagIntact(first) && RevisionBagIntact(third));
        }

        // 옛 묶음을 놓으면 옛 레코드가 회수되고 옛 배치가 빠진다(같은 번호의 새 배치가 살아
        // 있어도).
        auto collected = layouts.Collect();
        REQUIRE(collected);
        CHECK(collected.Value() == 1);
        CHECK(layouts.Count() == 1);
        CHECK(RevisionBagIntact(third));
    }

    auto rest = layouts.Collect();
    REQUIRE(rest);
    CHECK(layouts.Count() == 0);
    CHECK(types.Shutdown());
}

// RevertRevision(B9n4a): lease 0 배치가 현재 enum revision을 붙잡아도 되돌리기는 그 배치를 거두고
// 한 번 다시 해 성공한다. 묶음이 남은 동안은 Busy이고 배치도 그대로다.
TEST(PropertyBag_RevertRevisionCollectsIdleLayouts) {
    RevisionFixture fixture;
    REQUIRE(fixture.Start());
    TypeRegistry& types = fixture.types;
    PropertyBagLayouts& layouts = types.PropertyBags();
    {
        auto previous = types.AcquireValueType(GeneratedType<DefaultsMode>::Id(), TypeKind::Enum);
        REQUIRE(previous);
        REQUIRE(fixture.ReviseMode());
        {
            PropertyBag kept;
            REQUIRE(FillRevisionBag(fixture, kept));
            auto busy = types.RevertRevision(fixture.mode, previous.Value());
            CHECK(!busy && busy.Error() == ErrorCode::Busy);
            CHECK(layouts.Count() == 1);
        }

        CHECK(layouts.Count() == 1);
        auto reverted = types.RevertRevision(fixture.mode, previous.Value());
        REQUIRE(reverted);
        fixture.mode = reverted.Value();
        CHECK(layouts.Count() == 0);
    }

    auto current = types.AcquireValueType(GeneratedType<DefaultsMode>::Id(), TypeKind::Enum);
    REQUIRE(current);
    CHECK(current.Value().Revision() == 1);
    current.Value().Reset();
    CHECK(types.Shutdown());
}

} // namespace property_bag_revision_tests_file
