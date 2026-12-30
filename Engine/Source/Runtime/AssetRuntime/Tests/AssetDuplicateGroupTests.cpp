#include "AssetFixtureValues.h"

#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/Package.h>

// 묶음 복제 문맥 시험이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G1): CopyOf와 표,
// 필요할 때 한 번만 만드는 기록(종류마다 따로), 기록 hook 안에서 다른 원본 기록 찾기, 순환
// Unsupported, 표 밖 원본 InvalidArgument, 기록 hook 없음·원본 찾기 실패 NotFound, hook 오류는 담아
// 두지 않음, null 기록 InvalidArgument, hook 문맥의 group·사본 id, 원본 bulk 읽기(ReadSourceBulk).
using namespace rocks;
namespace asset_duplicate_group_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint64 FirstOriginal = 2700;
constexpr uint64 SecondOriginal = 2701;
constexpr uint64 PlainOriginal = 2702;
constexpr uint64 ClosedOriginal = 2703;
constexpr uint64 FirstCopy = 2710;
constexpr uint64 SecondCopy = 2711;
constexpr uint64 PlainCopy = 2712;
constexpr uint64 ClosedCopy = 2713;
constexpr uint64 OutsideAsset = 2720;

// 기록 종류다(시험 hook이 종류마다 다르게 만든다).
constexpr Guid KindPlain{0x47524f5550000001ull, 1};
constexpr Guid KindOther{0x47524f5550000001ull, 2};
// 첫 원본 기록이 두 번째 원본 기록을 찾는다.
constexpr Guid KindChain{0x47524f5550000001ull, 3};
// 두 원본 기록이 서로를 찾는다(순환).
constexpr Guid KindCycle{0x47524f5550000001ull, 4};
// hook이 오류를 낸다.
constexpr Guid KindFail{0x47524f5550000001ull, 5};
// hook이 null 기록을 준다.
constexpr Guid KindNull{0x47524f5550000001ull, 6};
constexpr Guid KindUnknown{0x47524f5550000001ull, 7};

// 시험 기록이다(만든 원본의 사본 id, 만든 차례, 안에서 찾은 다른 기록).
class GroupTestRecord final : public AssetDuplicateRecord {
public:
    AssetId copy{};
    Guid kind{};
    uint32 serial = 0;
    const AssetDuplicateRecord* inner = nullptr;
};

// hook 호출 수와 마지막 문맥이다(시험 전용 전역 — 한 시험 안에서만 쓴다).
uint32 recordCalls = 0;
AssetDuplicateGroup* seenGroup = nullptr;
// 시험 Registry 안 원본 대표 객체 둘이다(순환·사슬 hook이 상대를 고른다).
ObjectHandle firstObject{};
ObjectHandle secondObject{};

Result<UniquePtr<AssetDuplicateRecord>> MakeGroupTestRecord(const AssetTypeHookContext& context,
                                                            Guid kind) noexcept {
    using Out = UniquePtr<AssetDuplicateRecord>;
    ++recordCalls;
    seenGroup = context.group;
    if (kind == KindFail) {
        return Result<Out>::Failure(ErrorCode::Busy);
    }

    if (kind == KindNull) {
        return Result<Out>::Success(Out());
    }

    if (!(kind == KindPlain) && !(kind == KindOther) && !(kind == KindChain) &&
        !(kind == KindCycle)) {
        return Result<Out>::Failure(ErrorCode::NotFound);
    }

    auto made = UniquePtr<GroupTestRecord>::TryMake(context.registry.ObjectAllocator());
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    made.Value()->copy = context.asset;
    made.Value()->kind = kind;
    made.Value()->serial = recordCalls;
    const bool first = context.object == firstObject;
    const bool chained = kind == KindChain && first;
    if (chained || kind == KindCycle) {
        const AssetId other = FixedId(first ? SecondOriginal : FirstOriginal);
        auto inner = context.group->Record(other, kind);
        if (!inner) {
            return Result<Out>::Failure(inner.Error());
        }

        made.Value()->inner = inner.Value();
    }

    return Result<Out>::Success(Out(Move(made.Value())));
}

// 결과의 오류다(성공이면 None).
template <class T>
ErrorCode GroupErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 원본 id → 시험 Registry 대표 객체다(닫힌 원본은 없다).
struct GroupTestSources {
    AssetId ids[3]{};
    ObjectHandle objects[3]{};
};

Result<ObjectHandle> FindGroupTestSource(void* user, AssetId original) noexcept {
    const auto* sources = static_cast<const GroupTestSources*>(user);
    for (usize index = 0; index < 3; ++index) {
        if (sources->ids[index] == original) {
            return Result<ObjectHandle>::Success(sources->objects[index]);
        }
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

// 원본 패키지 셋(시험 hook 타입 둘, hook 없는 타입 하나)과 from 정렬 표다.
struct GroupFixture {
    explicit GroupFixture(AssetEnv& env) noexcept : registry(*env.source) {
        const AssetId ids[] = {FixedId(FirstOriginal), FixedId(SecondOriginal),
                               FixedId(PlainOriginal)};
        for (usize index = 0; index < 3; ++index) {
            auto made =
                NewPackage(registry, registry.OwnerAccess(), ids[index], PackageKind::Editor);
            if (!made) {
                return;
            }

            const ObjectHandle asset =
                index == 2 ? Make<TestAsset>(registry, TestAssetType(), made.Value().Handle(), "")
                           : Make<BaseGameAsset>(registry, IdOf<BaseGameAsset>(),
                                                 made.Value().Handle(), "");
            sources.ids[index] = ids[index];
            sources.objects[index] = asset;
            packages[index] = Move(made.Value());
        }

        firstObject = sources.objects[0];
        secondObject = sources.objects[1];
        recordCalls = 0;
        seenGroup = nullptr;
    }

    bool Ready() const noexcept {
        for (const ObjectHandle object : sources.objects) {
            if (object.IsNull()) {
                return false;
            }
        }

        return true;
    }

    ObjectRegistry& registry;
    RootRef<Package> packages[3];
    GroupTestSources sources;
    // from(FixedId low) 오름차순이다.
    const PackageAssetRemap table[4] = {{FixedId(FirstOriginal), FixedId(FirstCopy)},
                                        {FixedId(SecondOriginal), FixedId(SecondCopy)},
                                        {FixedId(PlainOriginal), FixedId(PlainCopy)},
                                        {FixedId(ClosedOriginal), FixedId(ClosedCopy)}};
};

// 원본 bulk 읽기 시험 값이다(ClosedOriginal은 읽기 오류, 나머지는 같은 byte).
constexpr uint8 GroupBulkBytes[3] = {7, 8, 9};
constexpr uint32 GroupBulkId = 42;
uint32 bulkCalls = 0;
void* bulkUser = nullptr;
AssetId bulkOriginal{};
uint32 bulkSeenId = 0;

Result<Span<const uint8>> ReadGroupTestBulk(void* user, AssetId original,
                                            const BulkDataRef& ref) noexcept {
    ++bulkCalls;
    bulkUser = user;
    bulkOriginal = original;
    bulkSeenId = ref.bulkId;
    if (original == FixedId(ClosedOriginal)) {
        return Result<Span<const uint8>>::Failure(ErrorCode::CorruptData);
    }

    return Result<Span<const uint8>>::Success(Span<const uint8>(GroupBulkBytes, 3));
}

} // namespace

// 원본 bulk 읽기(16.39.2절 G1 — PA1f3b1): 표의 원본은 reader에 (user, 원본, ref)를 그대로 넘기고
// 그 결과를 준다(읽기 오류도 그대로). 표 밖 원본은 reader를 부르지 않고 InvalidArgument, 읽기
// 길이 null인 묶음은 NotFound다.
TEST(AssetDuplicateGroup_ReadSourceBulk) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    BulkDataRef ref;
    ref.bulkId = GroupBulkId;
    bulkCalls = 0;
    {
        AssetDuplicateGroup blind(env.allocator, fixture.registry, access, hooks, fixture.table,
                                  &FindGroupTestSource, &fixture.sources, nullptr);
        CHECK(GroupErrorOf(blind.ReadSourceBulk(FixedId(FirstOriginal), ref)) ==
              ErrorCode::NotFound);
        CHECK(GroupErrorOf(blind.ReadSourceBulk(FixedId(OutsideAsset), ref)) ==
              ErrorCode::InvalidArgument);
    }

    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, &ReadGroupTestBulk);
    auto read = group.ReadSourceBulk(FixedId(FirstOriginal), ref);
    REQUIRE(read);
    CHECK(read.Value().Data() == GroupBulkBytes && read.Value().Size() == 3);
    CHECK(bulkCalls == 1 && bulkUser == &fixture.sources);
    CHECK(bulkOriginal == FixedId(FirstOriginal) && bulkSeenId == GroupBulkId);
    CHECK(GroupErrorOf(group.ReadSourceBulk(FixedId(ClosedOriginal), ref)) ==
          ErrorCode::CorruptData);
    CHECK(bulkCalls == 2 && bulkOriginal == FixedId(ClosedOriginal));
    CHECK(GroupErrorOf(group.ReadSourceBulk(FixedId(OutsideAsset), ref)) ==
          ErrorCode::InvalidArgument);
    CHECK(GroupErrorOf(group.ReadSourceBulk(FixedId(FirstCopy), ref)) ==
          ErrorCode::InvalidArgument);
    CHECK(bulkCalls == 2);
}

// 원본 대표 객체(16.39.2절 G9 — PA1f3c2 리뷰): 표의 원본은 찾기 결과 그대로(닫힌 원본 NotFound),
// 표 밖·사본 id는 찾기를 부르지 않고 InvalidArgument다.
TEST(AssetDuplicateGroup_Source) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, nullptr);
    auto first = group.Source(FixedId(FirstOriginal));
    REQUIRE(first);
    CHECK(first.Value() == fixture.sources.objects[0]);
    auto plain = group.Source(FixedId(PlainOriginal));
    REQUIRE(plain);
    CHECK(plain.Value() == fixture.sources.objects[2]);
    CHECK(GroupErrorOf(group.Source(FixedId(ClosedOriginal))) == ErrorCode::NotFound);
    CHECK(GroupErrorOf(group.Source(FixedId(OutsideAsset))) == ErrorCode::InvalidArgument);
    CHECK(GroupErrorOf(group.Source(FixedId(FirstCopy))) == ErrorCode::InvalidArgument);
}

// 표와 CopyOf: 표의 원본은 사본 id, 표 밖·null id는 null이다. 표는 받은 그대로다.
TEST(AssetDuplicateGroup_CopyOfAndTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, nullptr);
    CHECK(group.Table().Data() == fixture.table && group.Table().Size() == 4);
    CHECK(group.CopyOf(FixedId(FirstOriginal)) == FixedId(FirstCopy));
    CHECK(group.CopyOf(FixedId(ClosedOriginal)) == FixedId(ClosedCopy));
    CHECK(group.CopyOf(FixedId(OutsideAsset)).IsNull());
    CHECK(group.CopyOf(FixedId(FirstCopy)).IsNull());
    CHECK(group.CopyOf(AssetId{}).IsNull());
}

// 필요할 때 한 번: 같은 (원본, 종류)는 hook을 한 번만 부르고 같은 기록을 준다. 다른 종류·다른
// 원본은 따로 만든다. hook 문맥은 사본 id와 그 묶음이다. 기록 hook은 base 사슬로 찾는다(Derived가
// 아닌 Base에 등록).
TEST(AssetDuplicateGroup_RecordMadeOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetTypeHooks entry;
    entry.duplicateRecord = &MakeGroupTestRecord;
    auto registration = hooks.Register(IdOf<BaseGameAsset>(), entry);
    REQUIRE(registration);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, nullptr);
    auto first = group.Record(FixedId(FirstOriginal), KindPlain);
    REQUIRE(first);
    REQUIRE(first.Value() != nullptr);
    const auto& made = static_cast<const GroupTestRecord&>(*first.Value());
    CHECK(made.copy == FixedId(FirstCopy) && made.kind == KindPlain && made.serial == 1);
    CHECK(recordCalls == 1 && seenGroup == &group);
    auto again = group.Record(FixedId(FirstOriginal), KindPlain);
    REQUIRE(again);
    CHECK(again.Value() == first.Value() && recordCalls == 1);
    auto other = group.Record(FixedId(FirstOriginal), KindOther);
    REQUIRE(other);
    CHECK(other.Value() != first.Value() && recordCalls == 2);
    auto second = group.Record(FixedId(SecondOriginal), KindPlain);
    REQUIRE(second);
    CHECK(static_cast<const GroupTestRecord&>(*second.Value()).copy == FixedId(SecondCopy));
    CHECK(recordCalls == 3);
    // 앞 기록은 뒤 기록이 더해져도 그대로다(담아 둔 포인터).
    CHECK(made.copy == FixedId(FirstCopy) && made.serial == 1);
}

// 오류: 표 밖 원본 InvalidArgument(hook 부르지 않음), 기록 hook 없는 타입 NotFound, 열리지 않은
// 원본(찾기 실패) NotFound, 모르는 종류는 hook의 NotFound, hook 오류는 담아 두지 않아 다시 찾으면
// 다시 부른다, null 기록 InvalidArgument.
TEST(AssetDuplicateGroup_RecordErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetTypeHooks entry;
    entry.duplicateRecord = &MakeGroupTestRecord;
    auto registration = hooks.Register(IdOf<BaseGameAsset>(), entry);
    REQUIRE(registration);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, nullptr);
    CHECK(GroupErrorOf(group.Record(FixedId(OutsideAsset), KindPlain)) ==
          ErrorCode::InvalidArgument);
    CHECK(GroupErrorOf(group.Record(AssetId{}, KindPlain)) == ErrorCode::InvalidArgument);
    CHECK(recordCalls == 0);
    CHECK(GroupErrorOf(group.Record(FixedId(PlainOriginal), KindPlain)) == ErrorCode::NotFound);
    CHECK(GroupErrorOf(group.Record(FixedId(ClosedOriginal), KindPlain)) == ErrorCode::NotFound);
    CHECK(recordCalls == 0);
    CHECK(GroupErrorOf(group.Record(FixedId(FirstOriginal), KindUnknown)) == ErrorCode::NotFound);
    CHECK(GroupErrorOf(group.Record(FixedId(FirstOriginal), KindFail)) == ErrorCode::Busy);
    CHECK(GroupErrorOf(group.Record(FixedId(FirstOriginal), KindFail)) == ErrorCode::Busy);
    CHECK(recordCalls == 3);
    CHECK(GroupErrorOf(group.Record(FixedId(FirstOriginal), KindNull)) ==
          ErrorCode::InvalidArgument);
    CHECK(recordCalls == 4);
    // 실패한 기록이 남지 않으므로 같은 원본의 다른 종류는 그대로 만든다.
    auto plain = group.Record(FixedId(FirstOriginal), KindPlain);
    REQUIRE(plain);
    CHECK(static_cast<const GroupTestRecord&>(*plain.Value()).copy == FixedId(FirstCopy));
}

// 기록 hook 안에서 다른 원본 기록을 찾으면 그 자리에서 만든다(쓰기 차례 무관). 안에서 만든 기록은
// 담겨 다음 찾기가 hook을 부르지 않는다. 서로 찾으면(순환) Unsupported이고 실패한 두 기록 모두
// 남지 않아 다른 종류는 계속 만든다.
TEST(AssetDuplicateGroup_NestedRecordsAndCycle) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    AssetTypeHooks entry;
    entry.duplicateRecord = &MakeGroupTestRecord;
    auto registration = hooks.Register(IdOf<BaseGameAsset>(), entry);
    REQUIRE(registration);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, nullptr);
    auto outer = group.Record(FixedId(FirstOriginal), KindChain);
    REQUIRE(outer);
    const auto& chained = static_cast<const GroupTestRecord&>(*outer.Value());
    REQUIRE(chained.inner != nullptr);
    CHECK(static_cast<const GroupTestRecord*>(chained.inner)->copy == FixedId(SecondCopy));
    CHECK(recordCalls == 2);
    auto inner = group.Record(FixedId(SecondOriginal), KindChain);
    REQUIRE(inner);
    CHECK(inner.Value() == chained.inner && recordCalls == 2);

    CHECK(GroupErrorOf(group.Record(FixedId(FirstOriginal), KindCycle)) == ErrorCode::Unsupported);
    const uint32 afterCycle = recordCalls;
    CHECK(afterCycle == 4);
    // 순환은 담아 두지 않는다 — 다시 찾으면 다시 순환을 찾는다.
    CHECK(GroupErrorOf(group.Record(FixedId(SecondOriginal), KindCycle)) == ErrorCode::Unsupported);
    CHECK(recordCalls == afterCycle + 2);
    auto plain = group.Record(FixedId(SecondOriginal), KindPlain);
    REQUIRE(plain);
    CHECK(static_cast<const GroupTestRecord&>(*plain.Value()).copy == FixedId(SecondCopy));
}

// MakeDuplicateRecord는 기록 hook이 없는 타입에 NotFound이고, hook 문맥에 group을 넘긴다.
TEST(AssetDuplicateGroup_HookTableMakeRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GroupFixture fixture(env);
    REQUIRE(fixture.Ready());
    AssetTypeHookTable hooks(env.allocator, env.types);
    const ObjectAccessContext access = fixture.registry.OwnerAccess();
    AssetDuplicateGroup group(env.allocator, fixture.registry, access, hooks, fixture.table,
                              &FindGroupTestSource, &fixture.sources, nullptr);
    CHECK(GroupErrorOf(hooks.MakeDuplicateRecord(fixture.registry, access, firstObject,
                                                 IdOf<DerivedGameAsset>(), FixedId(FirstCopy),
                                                 group, KindPlain)) == ErrorCode::NotFound);
    AssetTypeHooks entry;
    entry.duplicateRecord = &MakeGroupTestRecord;
    auto registration = hooks.Register(IdOf<BaseGameAsset>(), entry);
    REQUIRE(registration);
    auto made =
        hooks.MakeDuplicateRecord(fixture.registry, access, firstObject, IdOf<DerivedGameAsset>(),
                                  FixedId(FirstCopy), group, KindPlain);
    REQUIRE(made);
    REQUIRE(made.Value().Get() != nullptr);
    CHECK(static_cast<GroupTestRecord*>(made.Value().Get())->copy == FixedId(FirstCopy));
    CHECK(seenGroup == &group);
}

} // namespace asset_duplicate_group_tests_file
