#include <ReflectionTestFixtures/FieldFlagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ObjectSerialization/StructRecord.h>
#include "MapTestSupport.h"

// 복원 건너뛰기 정책 시험이다(FieldDecodePolicy::skippedFlags — Docs/Design/Prefab/
// 08-Pf2ArchetypeData.ko.md 11.3절, fixture ReflectionTestFixtures/FieldFlagFixture.h SkipHolder):
// 건너뛴 필드·struct 멤버·struct 원소 배열의 멤버는 기준 값으로 남고 나머지는 적용된다(그래프와
// 단독 struct Record), Required 실효 값 검사에서 빠진다, excludedFlags·includeFlags와 겹치면
// InvalidArgument, 건너뛰는 값도 검증한다(wire 형식 불일치·범위 밖 참조), 건너뛴 참조는 간선이
// 아니다(편의 복원의 도달 검사). 이벤트 바인딩 건너뛰기는 EventFieldGraphTests가 본다.
using namespace rocks;
namespace field_decode_skip_tests_file {

using namespace rocks::test::map;
using reflection_fixture::FlagSlot;
using reflection_fixture::SkipHolder;

namespace {

constexpr uint32 SaveGameFlag = static_cast<uint32>(FieldFlags::SaveGame);
// graph 필드 TLV 머리의 크기다(id Guid 16 + wire u32 + 길이 u64 — Serialization Record 형식).
constexpr usize FieldHeaderBytes = 28;
constexpr usize FieldWireOffset = 16;
// 범위 밖 노드 번호다(이 시험의 그래프는 노드 둘).
constexpr uint32 OutsideNode = 99;

struct SkipFixture {
    explicit SkipFixture(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~SkipFixture() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

class RequiredCount final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        missing += diagnostic.kind == FieldDiagnosticKind::RequiredMissing ? 1 : 0;
        return Result<void>::Success();
    }

    usize missing = 0;
};

Guid FieldIdOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<SkipHolder>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// bytes에서 field id(TLV 머리의 Guid — high·low LE)가 처음 나오는 위치다(없으면 bytes.Size()).
usize FindField(Span<const uint8> bytes, Guid id) noexcept {
    uint8 key[sizeof(Guid)];
    for (usize index = 0; index < 8; ++index) {
        key[index] = static_cast<uint8>(id.high >> (8 * index));
        key[8 + index] = static_cast<uint8>(id.low >> (8 * index));
    }

    for (usize at = 0; at + sizeof(Guid) <= bytes.Size(); ++at) {
        bool same = true;
        for (usize index = 0; index < sizeof(Guid) && same; ++index) {
            same = bytes[at + index] == key[index];
        }

        if (same) {
            return at;
        }
    }

    return bytes.Size();
}

// holder(노드 1)와 그 Inner child(노드 2)를 만든다. skippedLink는 늘 child, link는 alsoLink일 때만
// child다. 값 필드·struct 멤버는 기준과 다른 값이고 needed(Required)는 null이다.
struct SkipGraph {
    SkipGraph(Allocator& allocator, TypeRegistry& types, bool alsoLink) noexcept
        : objects(allocator, types, {0x534b50, 1}), holder(New<SkipHolder>(objects)) {
        auto created = objects.NewObject<SkipHolder>(objects.OwnerAccess(), TypeIdOf<SkipHolder>(),
                                                     holder.Handle(), "child");
        REQUIRE(created);
        child = Move(created.Value());
        With<SkipHolder>(objects, holder.Handle(), [&](SkipHolder& value) noexcept {
            const ObjectAccessContext access = objects.OwnerAccess();
            value.score = 4;
            value.plain = 5;
            value.slot = FlagSlot{6, 7};
            REQUIRE(value.slots.TryPushBack(FlagSlot{8, 9}));
            CHECK(objects.SetReference(access, holder.Handle(), value.skippedLink, child.Handle()));
            if (alsoLink) {
                CHECK(objects.SetReference(access, holder.Handle(), value.link, child.Handle()));
            }
        });
    }

    ~SkipGraph() {
        child.Reset();
        holder.Reset();
        CHECK(objects.Collect(objects.OwnerAccess()));
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    Result<Array<uint8>> Save(Allocator& allocator) noexcept {
        ObjectGraphSaveOptions options;
        options.writeNodeTable = true;
        options.externals = GraphExternalPolicy::Include;
        return SaveObjectGraph(allocator, objects, objects.OwnerAccess(), holder.Handle(), options);
    }

    ObjectRegistry objects;
    RootRef<SkipHolder> holder;
    RootRef<SkipHolder> child;
};

// bytes를 policy로 새 Registry에 편의 복원해 check로 본다(복원 실패면 그 코드).
template <class Check>
ErrorCode LoadAndCheck(Allocator& allocator, TypeRegistry& types, Span<const uint8> bytes,
                       FieldDecodePolicy policy, FieldCodecHooks* hooks, Check&& check) noexcept {
    ObjectRegistry target(allocator, types, {0x534b50, 2});
    ErrorCode result = ErrorCode::None;
    {
        ObjectGraphLoadOptions options;
        options.policy = policy;
        options.hooks = hooks;
        auto loaded =
            LoadObjectGraph(allocator, target, types, target.OwnerAccess(), bytes, options);
        if (loaded) {
            check(target, loaded.Value().Handle());
        } else {
            result = loaded.Error();
        }
    }

    CHECK(target.Collect(target.OwnerAccess()));
    CHECK(target.Shutdown(target.OwnerAccess()));
    return result;
}

FieldDecodePolicy SkipSaveGame() noexcept {
    FieldDecodePolicy policy;
    policy.skippedFlags = SaveGameFlag;
    return policy;
}

} // namespace

// 건너뛴 SaveGame 값 필드(score)·참조(skippedLink)·플래그 없는 struct 필드와 struct 원소 배열 안의
// SaveGame 멤버(kept)는 기준 값이고, 나머지(plain·dropped·link)는 파일 값이다. 건너뛰지 않으면 모두
// 파일 값이다. 단독 struct Record도 같다. SaveGame Required 참조(needed — null)는 건너뛰면
// RequiredMissing 진단이 없다(건너뛰지 않으면 노드마다 하나).
TEST(FieldDecode_SkippedFlagsKeepBaseline) {
    SystemAllocator allocator;
    {
        SkipFixture fixture(allocator);
        SkipGraph graph(allocator, fixture.types, true);
        auto bytes = graph.Save(allocator);
        REQUIRE(bytes);
        RequiredCount skippedCount;
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), SkipSaveGame(),
                           &skippedCount, [](ObjectRegistry& target, ObjectHandle handle) noexcept {
                               With<SkipHolder>(target, handle, [](SkipHolder& value) noexcept {
                                   CHECK(value.score == 0 && value.plain == 5);
                                   CHECK(value.slot.kept == 0 && value.slot.dropped == 7);
                                   REQUIRE(value.slots.Size() == 1);
                                   CHECK(value.slots[0].kept == 0 && value.slots[0].dropped == 9);
                                   CHECK(value.skippedLink.Handle().IsNull() &&
                                         !value.link.Handle().IsNull());
                               });
                           }) == ErrorCode::None);
        CHECK(skippedCount.missing == 0);
        RequiredCount fullCount;
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), {}, &fullCount,
                           [](ObjectRegistry& target, ObjectHandle handle) noexcept {
                               With<SkipHolder>(target, handle, [](SkipHolder& value) noexcept {
                                   CHECK(value.score == 4 && value.slot.kept == 6 &&
                                         value.slots[0].kept == 8);
                                   CHECK(value.skippedLink.Handle() == value.link.Handle());
                               });
                           }) == ErrorCode::None);
        // holder와 child(같은 SkipHolder) 둘의 null needed다.
        CHECK(fullCount.missing == 2);

        // 단독 struct Record(StructRecord — 같은 DecodeStructRecord 길).
        auto lease = fixture.types.AcquireValueType(TypeIdOf<FlagSlot>(), TypeKind::Struct);
        REQUIRE(lease);
        FlagSlot source{6, 7};
        auto record = SaveStructRecord(allocator, graph.objects, graph.objects.OwnerAccess(),
                                       lease.Value(), &source);
        REQUIRE(record);
        StructRecordOptions options;
        options.decodePolicy.skippedFlags = SaveGameFlag;
        FlagSlot loaded{};
        REQUIRE(LoadStructRecord(allocator, graph.objects, graph.objects.OwnerAccess(),
                                 record.Value().View(), lease.Value(), &loaded, options));
        CHECK(loaded.kept == 0 && loaded.dropped == 7);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// skippedFlags가 excludedFlags나 includeFlags와 비트가 겹치면 그래프 로드·단독 struct Record 로드가
// InvalidArgument다(겹치지 않는 비트는 된다).
TEST(FieldDecode_SkippedFlagsOverlapRejected) {
    SystemAllocator allocator;
    {
        SkipFixture fixture(allocator);
        SkipGraph graph(allocator, fixture.types, true);
        auto bytes = graph.Save(allocator);
        REQUIRE(bytes);
        auto none = [](ObjectRegistry&, ObjectHandle) noexcept {};
        FieldDecodePolicy excluded = SkipSaveGame();
        excluded.excludedFlags = SaveGameFlag | static_cast<uint32>(FieldFlags::EditorOnly);
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), excluded, nullptr,
                           none) == ErrorCode::InvalidArgument);
        FieldDecodePolicy included = SkipSaveGame();
        included.includeFlags = SaveGameFlag;
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), included, nullptr,
                           none) == ErrorCode::InvalidArgument);
        FieldDecodePolicy apart = SkipSaveGame();
        apart.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), apart, nullptr, none) ==
              ErrorCode::None);

        auto lease = fixture.types.AcquireValueType(TypeIdOf<FlagSlot>(), TypeKind::Struct);
        REQUIRE(lease);
        FlagSlot source{6, 7};
        auto record = SaveStructRecord(allocator, graph.objects, graph.objects.OwnerAccess(),
                                       lease.Value(), &source);
        REQUIRE(record);
        StructRecordOptions options;
        options.decodePolicy = included;
        FlagSlot loaded{};
        CHECK(LoadStructRecord(allocator, graph.objects, graph.objects.OwnerAccess(),
                               record.Value().View(), lease.Value(), &loaded, options)
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 건너뛰는 값도 검증한다: 건너뛰는 score의 wire 형식을 바꾸거나 건너뛰는 skippedLink를 범위 밖
// 노드로 바꾸면 건너뛰어도 거부한다(손상 계열 오류).
TEST(FieldDecode_SkippedValueStillValidated) {
    SystemAllocator allocator;
    {
        SkipFixture fixture(allocator);
        SkipGraph graph(allocator, fixture.types, true);
        auto bytes = graph.Save(allocator);
        REQUIRE(bytes);
        auto none = [](ObjectRegistry&, ObjectHandle) noexcept {};

        Array<uint8> wire(allocator);
        REQUIRE(wire.TryAppend(bytes.Value().View()));
        const usize score = FindField(wire.View(), FieldIdOf("score"));
        REQUIRE(score < wire.Size());
        test::graph::PatchU32(wire, score + FieldWireOffset, static_cast<uint32>(WireType::String));
        const ErrorCode wrongWire =
            LoadAndCheck(allocator, fixture.types, wire.View(), SkipSaveGame(), nullptr, none);
        CHECK(wrongWire != ErrorCode::None);

        Array<uint8> range(allocator);
        REQUIRE(range.TryAppend(bytes.Value().View()));
        const usize link = FindField(range.View(), FieldIdOf("skippedLink"));
        REQUIRE(link < range.Size());
        test::graph::PatchU32(range, link + FieldHeaderBytes, OutsideNode);
        CHECK(LoadAndCheck(allocator, fixture.types, range.View(), SkipSaveGame(), nullptr, none) ==
              ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 건너뛴 참조는 간선이 아니다: child가 skippedLink로만 닿으면 건너뛰는 편의 복원이 도달하지 못한
// 노드로 거부하고(CorruptData), 건너뛰지 않으면 된다. link로도 닿으면 건너뛰어도 된다.
TEST(FieldDecode_SkippedReferenceIsNotAnEdge) {
    SystemAllocator allocator;
    {
        SkipFixture fixture(allocator);
        auto none = [](ObjectRegistry&, ObjectHandle) noexcept {};
        SkipGraph only(allocator, fixture.types, false);
        auto bytes = only.Save(allocator);
        REQUIRE(bytes);
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), SkipSaveGame(), nullptr,
                           none) == ErrorCode::CorruptData);
        CHECK(LoadAndCheck(allocator, fixture.types, bytes.Value().View(), {}, nullptr, none) ==
              ErrorCode::None);
        SkipGraph both(allocator, fixture.types, true);
        auto linked = both.Save(allocator);
        REQUIRE(linked);
        CHECK(LoadAndCheck(allocator, fixture.types, linked.Value().View(), SkipSaveGame(), nullptr,
                           none) == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace field_decode_skip_tests_file
