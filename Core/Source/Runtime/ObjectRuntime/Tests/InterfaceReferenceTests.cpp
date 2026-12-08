#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ValidateFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// interface 대상 참조의 Core 판정 시험이다(Docs/Design/ScriptRuntime/09-EI2f10.ko.md f10-D1·D2):
// 참조 기대 타입 획득(클래스·interface만), TypeLease::SatisfiesReference(클래스는 native 파생,
// interface는 펼친 구현 표 — 조상 interface·기반 클래스가 구현한 파생, 그 밖의 종류는 거짓),
// 필드 쓰기 검증의 기대 lease(사전 거부 규칙과 값마다의 판정).
using namespace rocks;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::IFixtureScored;
using reflection_fixture::InterfaceFree;
using reflection_fixture::ScoreKeeper;
using reflection_fixture::ScoreKeeperChild;
using reflection_fixture::ValidRange;
namespace interface_reference_tests_file {

namespace {

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept : types(allocator) {
    }

    bool Start() noexcept {
        return GeneratedType<IFixtureScored>::Register(types) &&
               GeneratedType<IFixtureRanked>::Register(types) &&
               GeneratedType<ScoreKeeper>::Register(types) &&
               GeneratedType<ScoreKeeperChild>::Register(types) &&
               GeneratedType<InterfaceFree>::Register(types) &&
               GeneratedType<ValidRange>::Register(types);
    }

    // 참조 기대 lease다(실패면 시험 실패 — 빈 lease를 돌려준다).
    TypeLease Target(TypeId type) noexcept {
        auto lease = types.AcquireReferenceTarget(type);
        return lease ? Move(lease.Value()) : TypeLease();
    }

    TypeRegistry types;
};

FieldSchema WeakField(TypeId target) noexcept {
    FieldSchema field;
    field.id = Guid{0x494652, 1};
    field.kind = FieldKind::Value;
    field.value = ValueType{ValueKind::WeakObjectReference, target};
    return field;
}

} // namespace

// 참조 기대 타입은 클래스·interface만 열린다(struct는 TypeMismatch, 없으면 NotFound). 클래스만
// 여는 Acquire는 interface를 열지 않는다.
TEST(InterfaceReference_AcquireReferenceTarget) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        CHECK(fixture.types.AcquireReferenceTarget(TypeIdOf<ScoreKeeper>()));
        auto ranked = fixture.types.AcquireReferenceTarget(TypeIdOf<IFixtureRanked>());
        REQUIRE(ranked);
        CHECK(ranked.Value().Kind() == TypeKind::Interface);
        CHECK(fixture.types.AcquireReferenceTarget(TypeIdOf<ValidRange>()).Error() ==
              ErrorCode::TypeMismatch);
        CHECK(fixture.types.AcquireReferenceTarget(TypeId{0x4e4f4e45, 9}).Error() ==
              ErrorCode::NotFound);
        CHECK(fixture.types.Acquire(TypeIdOf<IFixtureRanked>()).Error() == ErrorCode::TypeMismatch);
    }
}

// SatisfiesReference: interface 기대는 구현 표(조상 interface·기반이 구현한 파생 포함), 클래스
// 기대는 native 파생, struct 기대와 interface 레코드 자신은 거짓이다.
TEST(InterfaceReference_SatisfiesReference) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        TypeLease keeper = fixture.Target(TypeIdOf<ScoreKeeper>());
        TypeLease child = fixture.Target(TypeIdOf<ScoreKeeperChild>());
        TypeLease free = fixture.Target(TypeIdOf<InterfaceFree>());
        TypeLease ranked = fixture.Target(TypeIdOf<IFixtureRanked>());
        TypeLease scored = fixture.Target(TypeIdOf<IFixtureScored>());
        auto range = fixture.types.AcquireValueType(TypeIdOf<ValidRange>(), TypeKind::Struct);
        REQUIRE(keeper.IsValid() && child.IsValid() && free.IsValid());
        REQUIRE(ranked.IsValid() && scored.IsValid() && range);
        CHECK(keeper.SatisfiesReference(ranked));
        CHECK(keeper.SatisfiesReference(scored));
        CHECK(child.SatisfiesReference(ranked));
        CHECK(!free.SatisfiesReference(ranked));
        CHECK(!ranked.SatisfiesReference(ranked));
        CHECK(child.SatisfiesReference(keeper));
        CHECK(!keeper.SatisfiesReference(child));
        CHECK(!keeper.SatisfiesReference(free));
        CHECK(!keeper.SatisfiesReference(range.Value()));
    }
}

// 쓰기 검증의 기대 lease: 원본·대상 기대가 같은 종류로 어긋나면(클래스 native·interface Id)
// null 값이어도 사전 거부, 종류가 섞이면 사전 거부 없이 값마다 둘 다 본다. non-null 대상은 기대를
// 만족해야 한다(구현·미구현).
TEST(InterfaceReference_ValidateFieldWrite) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        TypeLease keeper = fixture.Target(TypeIdOf<ScoreKeeper>());
        TypeLease child = fixture.Target(TypeIdOf<ScoreKeeperChild>());
        TypeLease free = fixture.Target(TypeIdOf<InterfaceFree>());
        TypeLease ranked = fixture.Target(TypeIdOf<IFixtureRanked>());
        TypeLease scored = fixture.Target(TypeIdOf<IFixtureScored>());
        REQUIRE(keeper.IsValid() && child.IsValid() && free.IsValid());
        REQUIRE(ranked.IsValid() && scored.IsValid());

        CHECK(!detail::ExpectedReferencesDiffer(nullptr, &ranked));
        CHECK(!detail::ExpectedReferencesDiffer(&ranked, &ranked));
        CHECK(detail::ExpectedReferencesDiffer(&ranked, &scored));
        CHECK(detail::ExpectedReferencesDiffer(&keeper, &free));
        CHECK(!detail::ExpectedReferencesDiffer(&keeper, &ranked));

        const FieldSchema field = WeakField(TypeIdOf<IFixtureRanked>());
        detail::FieldWriteBinding binding;
        binding.value = field.value;
        detail::FieldWriteTarget target;
        target.actual = &field;
        target.targetExpected = &ranked;
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        // null은 받는다. 다른 interface 기대끼리는 null이어도 사전 거부다.
        CHECK(detail::ValidateFieldWrite(binding, target, value));
        target.sourceExpected = &scored;
        CHECK(detail::ValidateFieldWrite(binding, target, value).Error() ==
              ErrorCode::TypeMismatch);

        // 구현한 대상(기반이 구현한 파생 포함)은 받고 미구현은 TypeMismatch다.
        value.reference = ObjectHandle{1, 1, 1};
        target.sourceExpected = nullptr;
        target.referenced = &keeper;
        CHECK(detail::ValidateFieldWrite(binding, target, value));
        target.referenced = &child;
        CHECK(detail::ValidateFieldWrite(binding, target, value));
        target.referenced = &free;
        CHECK(detail::ValidateFieldWrite(binding, target, value).Error() ==
              ErrorCode::TypeMismatch);

        // 섞인 기대(원본 클래스 ScoreKeeperChild, 대상 interface)는 둘 다 만족해야 한다.
        target.sourceExpected = &child;
        target.referenced = &keeper;
        CHECK(detail::ValidateFieldWrite(binding, target, value).Error() ==
              ErrorCode::TypeMismatch);
        target.referenced = &child;
        CHECK(detail::ValidateFieldWrite(binding, target, value));
    }
}

} // namespace interface_reference_tests_file
