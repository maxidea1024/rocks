#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>

#include "GraphTestSupport.h"

// registry 없는 NodeTable 읽기 시험이다(ReadGraphNodeTable — Docs/Design/Prefab/
// 08-Pf2ArchetypeData.ko.md 11.4·11.8절 PF2c): 항목이 Stage Validate의 노드 요약과 같고(선언
// subobject 노드는 타입 0·SubobjectGuid·소유 노드 outer), 손상·형식·한도·NodeTable 없음을
// 거부한다.
using namespace rocks;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;

namespace graph_node_table_tests_file {

namespace {

// NodeTable 첫 항목의 종류 byte·outer 위치다(머리 뒤 — 종류 u8, 타입 Guid 16, outer u32).
constexpr usize FirstKindOffset = test::graph::HeaderBytes;
constexpr usize FirstOuterOffset = test::graph::HeaderBytes + 1 + sizeof(Guid);
// 정의되지 않은 노드 종류다.
constexpr uint8 UnknownKind = 2;
// 자기 번호 이상을 가리키는 outer다.
constexpr uint32 ForwardOuter = 5;
// 옛 graph 형식 번호다.
constexpr uint32 OldFormatVersion = 2;
// 2^31 — 노드 수 상한을 넘는 한도다.
constexpr uint32 OversizedLimit = 0x80000000u;
// externalCount 칸에 넣는, 기본 maxExternalReferences보다 큰 값이다.
constexpr uint32 OversizedExternalCount = ObjectGraphLimits{}.maxExternalReferences + 1;
// NodeTable 항목의 고정 byte(종류 1 + Guid 16 + outer 4 + 이름 길이 8)와 이름 길이 위치다.
constexpr usize EntryFixedBytes = 1 + sizeof(Guid) + sizeof(uint32) + sizeof(uint64);
constexpr usize EntryNameLengthOffset = 1 + sizeof(Guid) + sizeof(uint32);
// 소유 객체 graph의 노드 수다(소유 객체, 선언 subobject 셋, 더한 부품).
constexpr usize OwnerNodes = 5;
constexpr usize DeclaredNodes = 3;

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : types(allocator), registry(allocator, types, {0x4e4f4445, 1}),
          target(allocator, types, {0x4e4f4445, 2}) {
    }

    ~Fixture() {
        CHECK(registry.Shutdown(registry.OwnerAccess()));
        CHECK(target.Shutdown(target.OwnerAccess()));
    }

    bool Start() noexcept {
        return GeneratedType<SubobjectPart>::Register(types) &&
               GeneratedType<SubobjectScenePart>::Register(types) &&
               GeneratedType<SubobjectOwner>::Register(types);
    }

    // 선언 subobject 셋과 실행 중 더한 Inner 부품 하나를 가진 소유 객체의 graph다.
    Result<Array<uint8>> SaveOwner(Allocator& allocator) noexcept {
        using Output = Result<Array<uint8>>;
        const ObjectAccessContext access = registry.OwnerAccess();
        RootRef<Object> owner;
        {
            ConstructionContext transaction(registry, access);
            auto created = transaction.Create<SubobjectOwner>(TypeIdOf<SubobjectOwner>());
            ObjectHandle parts[MaxClassSubobjects];
            if (!created || !transaction.CreateDeclaredSubobjects(created.Value(), parts)) {
                transaction.Rollback();
                return Output::Failure(ErrorCode::InvalidArgument);
            }

            auto committed = transaction.Commit();
            if (!committed) {
                return Output::Failure(committed.Error());
            }

            owner = Move(committed.Value());
        }

        auto extra = registry.NewObject<SubobjectPart>(access, TypeIdOf<SubobjectPart>(),
                                                       owner.Handle(), "extra");
        if (!extra) {
            return Output::Failure(extra.Error());
        }

        {
            auto view = registry.ResolveForWrite<SubobjectOwner>(access, owner.Handle());
            if (!view ||
                !registry.AddReference(access, owner.Handle(), view.Value().Get().Value()->parts,
                                       extra.Value().Handle())) {
                return Output::Failure(ErrorCode::InvalidArgument);
            }
        }

        return SaveObjectGraph(allocator, registry, access, owner.Handle());
    }

    TypeRegistry types;
    ObjectRegistry registry;
    ObjectRegistry target;
};

ErrorCode Read(Allocator& allocator, Span<const uint8> bytes,
               ObjectGraphLimits limits = {}) noexcept {
    Array<GraphNodeTableEntry> nodes(allocator);
    auto read = ReadGraphNodeTable(allocator, bytes, limits, nodes);
    CHECK(read || nodes.IsEmpty());
    return read ? ErrorCode::None : read.Error();
}

// whole의 사본에서 at 위치를 value로 바꿔 읽는다(byte면 한 byte, 아니면 u32 LE).
ErrorCode ReadPatched(Allocator& allocator, Span<const uint8> whole, usize at, uint32 value,
                      bool byte) noexcept {
    Array<uint8> copy(allocator);
    if (!copy.TryAppend(whole)) {
        return ErrorCode::OutOfMemory;
    }

    if (byte) {
        copy[at] = static_cast<uint8>(value);
    } else {
        test::graph::PatchU32(copy, at, value);
    }

    return Read(allocator, copy.View());
}

// 첫 선언 subobject 항목의 outer 위치다(항목을 이름 길이로 건너뛴다 — 없으면 0).
usize FirstDeclaredOuterOffset(Span<const uint8> whole) noexcept {
    usize at = test::graph::HeaderBytes;
    const uint32 count = test::graph::ReadU32(whole, test::graph::NodeCountOffset);
    for (uint32 index = 0; index < count; ++index) {
        if (whole[at] == GraphNodeKindDeclaredSubobject) {
            return at + 1 + sizeof(Guid);
        }

        at += EntryFixedBytes +
              static_cast<usize>(test::graph::ReadU64(whole, at + EntryNameLengthOffset));
    }

    return 0;
}

} // namespace

// 항목마다 Stage Validate의 NodeSummary와 같다: 객체 노드는 타입·outer, 선언 subobject 노드는
// 타입 0·SubobjectGuid·소유 노드 outer. 노드 수도 같다.
TEST(Graph_ReadNodeTableMatchesStage) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto bytes = fixture.SaveOwner(allocator);
        REQUIRE(bytes);
        Array<GraphNodeTableEntry> nodes(allocator);
        REQUIRE(ReadGraphNodeTable(allocator, bytes.Value().View(), {}, nodes));
        REQUIRE(nodes.Size() == OwnerNodes);

        ObjectGraphStage stage(allocator, fixture.target, fixture.types,
                               fixture.target.OwnerAccess());
        ObjectGraphInput input;
        input.bytes = bytes.Value().View();
        REQUIRE(stage.Validate(input));
        usize declared = 0;
        for (usize index = 0; index < nodes.Size(); ++index) {
            auto summary = stage.NodeSummary(index);
            REQUIRE(summary);
            const GraphNodeTableEntry& entry = nodes[index];
            CHECK(entry.outer == summary.Value().outer);
            CHECK((entry.kind == GraphNodeKindDeclaredSubobject) ==
                  summary.Value().declaredSubobject);
            if (entry.kind == GraphNodeKindDeclaredSubobject) {
                ++declared;
                CHECK(entry.type == TypeId{});
                CHECK(entry.subobject == summary.Value().subobjectId);
                CHECK(entry.subobject != Guid{} && entry.outer != 0);
            } else {
                CHECK(entry.type == summary.Value().type);
                CHECK(entry.subobject == Guid{});
            }
        }

        CHECK(!stage.NodeSummary(nodes.Size()));
        CHECK(declared == DeclaredNodes);
        CHECK(nodes[0].outer == 0 && nodes[0].type == TypeIdOf<SubobjectOwner>());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 자른 입력·magic 손상·모르는 노드 종류·자기 번호 이상의 outer·소유 노드 없는 선언
// subobject CorruptData, formatVersion 2 Unsupported, maxObjects보다 많은 노드·
// maxExternalReferences보다 많은 외부 참조 CapacityExceeded, 2^31 한도(노드·외부 참조)
// InvalidArgument, NodeTable 없는 graph InvalidArgument. 실패하면 out은 빈다.
TEST(Graph_ReadNodeTableRejectsCorrupt) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto bytes = fixture.SaveOwner(allocator);
        REQUIRE(bytes);
        const Span<const uint8> whole = bytes.Value().View();
        CHECK(Read(allocator, whole) == ErrorCode::None);
        CHECK(Read(allocator, {whole.Data(), whole.Size() - 1}) == ErrorCode::CorruptData);
        CHECK(ReadPatched(allocator, whole, FirstKindOffset, UnknownKind, true) ==
              ErrorCode::CorruptData);
        CHECK(ReadPatched(allocator, whole, FirstOuterOffset, ForwardOuter, false) ==
              ErrorCode::CorruptData);
        CHECK(ReadPatched(allocator, whole, test::graph::VersionOffset, OldFormatVersion, false) ==
              ErrorCode::Unsupported);
        CHECK(ReadPatched(allocator, whole, 0, 0, true) == ErrorCode::CorruptData);
        CHECK(ReadPatched(allocator, whole, test::graph::ExternalCountOffset,
                          OversizedExternalCount, false) == ErrorCode::CapacityExceeded);
        const usize declaredOuter = FirstDeclaredOuterOffset(whole);
        REQUIRE(declaredOuter != 0);
        CHECK(ReadPatched(allocator, whole, declaredOuter, 0, false) == ErrorCode::CorruptData);

        ObjectGraphLimits few;
        few.maxObjects = OwnerNodes - 1;
        CHECK(Read(allocator, whole, few) == ErrorCode::CapacityExceeded);
        ObjectGraphLimits oversized;
        oversized.maxObjects = OversizedLimit;
        CHECK(Read(allocator, whole, oversized) == ErrorCode::InvalidArgument);
        ObjectGraphLimits oversizedExternals;
        oversizedExternals.maxExternalReferences = OversizedLimit;
        CHECK(Read(allocator, whole, oversizedExternals) == ErrorCode::InvalidArgument);

        // NodeTable 없는 graph(패키지 형태 — 노드 표는 바깥이 가진다).
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        auto lone = fixture.registry.NewObject<SubobjectPart>(access, TypeIdOf<SubobjectPart>());
        REQUIRE(lone);
        const ObjectHandle set[] = {lone.Value().Handle()};
        auto bare = SaveObjectGraphSet(allocator, fixture.registry, access, set);
        REQUIRE(bare);
        CHECK(Read(allocator, bare.Value().Bytes()) == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace graph_node_table_tests_file
