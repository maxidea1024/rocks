#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PackedArrayTestSupport.h"

// 묶음 배열(WireType::PackedRecords)을 그래프에서 읽는 시험이다(Docs/Design/PackedStructArray.ko.md
// 4.2·4.4절). 구성에 관한 규칙은 같은 내용을 RecordList로 저장해 읽은 결과와 견준다.
using namespace rocks;

namespace packed_array_graph_tests_file {

using namespace packed_array_fixture;

namespace {

// Spot의 숫자 잎을 모두 담은 구성이다(스키마와 다른 순서).
void SpotLayout(PackedSample& sample, uint32 spotVersion = 1, uint32 plateVersion = 1) noexcept {
    PackedRecordLayout& layout = sample.layout;
    sample.Need(layout.Begin(SpotId, spotVersion));
    sample.Need(layout.AddLeaf(OnId, WireType::Bool));
    sample.Need(layout.AddLeaf(XId, WireType::F32));
    sample.Need(layout.AddLeaf(YId, WireType::F64));
    sample.Need(layout.BeginStruct(PlateFieldId, PlateId, plateVersion));
    sample.Need(layout.AddLeaf(WidthId, WireType::F32));
    sample.Need(layout.AddLeaf(HeightId, WireType::F32));
    sample.Need(layout.EndStruct());
    sample.Need(layout.AddLeaf(CountId, WireType::U32));
    sample.Need(layout.AddLeaf(MaskId, WireType::U64));
    sample.Need(layout.AddLeaf(OffsetId, WireType::I64));
    sample.Need(layout.AddLeaf(SmallId, WireType::I64));
    sample.Need(layout.AddLeaf(GroupId, WireType::I64));
    sample.Need(layout.Finish());
}

void SpotRow(PackedSample& sample, uint32 index, int64 small = -5, int64 group = 0) noexcept {
    ArchiveWriter& rows = sample.rows;
    const float value = static_cast<float>(index);
    sample.Need(rows.WriteBool(index % 2 == 0));
    sample.Need(rows.WriteF32(value + 0.5f));
    sample.Need(rows.WriteF64(value + 0.25));
    sample.Need(rows.WriteF32(value + 10.0f));
    sample.Need(rows.WriteF32(value + 20.0f));
    sample.Need(rows.WriteU32(index + 100));
    sample.Need(rows.WriteU64(uint64{index} << 40));
    sample.Need(rows.WriteI64(-static_cast<int64>(index)));
    sample.Need(rows.WriteI64(small));
    sample.Need(rows.WriteI64(group));
}

// Plate 두 잎의 구성과 원소들이다.
void PlateSample(PackedSample& sample, uint32 count, float first = 1.0f) noexcept {
    sample.Need(sample.layout.Begin(PlateId, 1));
    sample.Need(sample.layout.AddLeaf(WidthId, WireType::F32));
    sample.Need(sample.layout.AddLeaf(HeightId, WireType::F32));
    sample.Need(sample.layout.Finish());
    for (uint32 index = 0; index < count; ++index) {
        sample.Need(sample.rows.WriteF32(first + static_cast<float>(index)));
        sample.Need(sample.rows.WriteF32(static_cast<float>(index) * 2.0f));
    }
}

// 같은 배열을 두 형식으로 읽은 결과가 같고, 기대한 오류(성공이면 nullptr)와 맞는지 본다. 구성에
// 대한 진단은 묶음이 배열마다 한 번, RecordList가 원소마다 한 번이다.
struct Comparison {
    bool same = false;
    bool loaded = false;
    ErrorCode error = ErrorCode::OutOfMemory;
};

Comparison Compare(Allocator& allocator, Fixture& fixture, PackedSample& sample, uint32 count,
                   Guid field, const FieldDecodePolicy& policy, DiagnosticLog* packedLog = nullptr,
                   bool inner = false) noexcept {
    Comparison result;
    const Array<uint8> packed = sample.Packed(count);
    const Array<uint8> tagged = sample.Tagged(count);
    auto packedGraph = HolderGraph(allocator, field, WireType::PackedRecords, packed.View(), inner);
    auto taggedGraph = HolderGraph(allocator, field, WireType::RecordList, tagged.View(), inner);
    if (!sample.ok || !packedGraph || !taggedGraph) {
        return result;
    }

    DiagnosticLog ownLog;
    DiagnosticLog taggedLog;
    ObjectGraphLoadOptions options;
    options.policy = policy;
    options.hooks = packedLog != nullptr ? packedLog : &ownLog;
    auto fromPacked = LoadAndSave(allocator, fixture, packedGraph.Value().View(), options);
    options.hooks = &taggedLog;
    auto fromTagged = LoadAndSave(allocator, fixture, taggedGraph.Value().View(), options);
    result.same = SameOutcome(fromPacked, fromTagged);
    result.loaded = static_cast<bool>(fromPacked);
    result.error = fromPacked ? ErrorCode::OutOfMemory : fromPacked.Error();
    return result;
}

} // namespace

// 숫자 잎의 모든 종류와 중첩 struct, 구성에 없는 멤버의 기본값, 구간 하나로 복사하는 배열이다.
TEST(PackedArrayGraph_ReadsEveryLeafKindLikeTheTaggedForm) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        PackedSample sample(allocator);
        SpotLayout(sample);
        for (uint32 index = 0; index < 5; ++index) {
            SpotRow(sample, index);
        }

        const Comparison spots = Compare(allocator, fixture, sample, 5, SpotsId, {});
        CHECK(spots.same && spots.loaded);
        const Array<uint8> packed = sample.Packed(5);
        auto graph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, packed.View());
        REQUIRE(graph);
        CHECK(WithLoaded(allocator, fixture, graph.Value().View(), {}, [](const Holder& holder) {
            const Spot& spot = holder.spots[3];
            return holder.spots.Size() == 5 && holder.spots[0].on && !spot.on && spot.x == 3.5f &&
                   spot.y == 3.25 && spot.plate.width == 13.0f && spot.plate.height == 23.0f &&
                   spot.count == 103 && spot.mask == (uint64{3} << 40) && spot.offset == -3 &&
                   spot.small == -5 && spot.group == TextureGroup::World &&
                   spot.label.ByteCount() == 0 && spot.scratch == 9 && spot.once == 10 &&
                   spot.note == 11;
        }));

        PackedSample plates(allocator);
        PlateSample(plates, 1000);
        const Comparison whole = Compare(allocator, fixture, plates, 1000, PlatesId, {});
        CHECK(whole.same && whole.loaded);
        PackedSample nested(allocator);
        PlateSample(nested, 3);
        const Comparison inner =
            Compare(allocator, fixture, nested, 3, PlatesId, {}, nullptr, true);
        CHECK(inner.same && inner.loaded);

        // 구성에 없는 멤버는 0이 아니라 기본 생성한 값이다. 순서가 바뀐 구성도 이름표로 찾는다.
        PackedSample partial(allocator);
        partial.Need(partial.layout.Begin(PlateId, 1));
        partial.Need(partial.layout.AddLeaf(HeightId, WireType::F32));
        partial.Need(partial.layout.Finish());
        partial.Need(partial.rows.WriteF32(7.0f));
        partial.Need(partial.rows.WriteF32(8.0f));
        const Array<uint8> heights = partial.Packed(2);
        auto heightGraph =
            HolderGraph(allocator, PlatesId, WireType::PackedRecords, heights.View());
        REQUIRE(partial.ok && heightGraph);
        CHECK(WithLoaded(allocator, fixture, heightGraph.Value().View(), {},
                         [](const Holder& holder) {
                             return holder.plates.Size() == 2 && holder.plates[1].width == 1.0f &&
                                    holder.plates[1].height == 8.0f;
                         }));
    }

    CHECK(fixture.Close());
}

// 모르는 필드, 형이 바뀐 필드, 저장된 Transient는 정책 둘 다 태그형과 같은 결과다. 진단은 배열마다
// 한 번이고 경로는 원소가 아니라 배열 필드다.
TEST(PackedArrayGraph_LayoutRulesMatchTheTaggedForm) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        struct Case {
            Guid field;
            WireType wire;
            FieldDiagnosticKind kind;
            ErrorCode rejected;
        };

        const Case cases[] = {
            {UnknownId, WireType::F64, FieldDiagnosticKind::UnknownField, ErrorCode::CorruptData},
            {WidthId, WireType::U32, FieldDiagnosticKind::RetypedField, ErrorCode::TypeMismatch}};
        for (const Case& entry : cases) {
            PackedSample sample(allocator);
            sample.Need(sample.layout.Begin(PlateId, 1));
            sample.Need(sample.layout.AddLeaf(entry.field, entry.wire));
            sample.Need(sample.layout.AddLeaf(HeightId, WireType::F32));
            sample.Need(sample.layout.Finish());
            for (uint32 index = 0; index < 3; ++index) {
                sample.Need(entry.wire == WireType::F64 ? sample.rows.WriteF64(1.0)
                                                        : sample.rows.WriteU32(1));
                sample.Need(sample.rows.WriteF32(static_cast<float>(index)));
            }

            FieldDecodePolicy skip;
            skip.retypedField = RetypedFieldPolicy::SkipAndReport;
            DiagnosticLog log;
            const Comparison skipped = Compare(allocator, fixture, sample, 3, PlatesId, skip, &log);
            CHECK(skipped.same && skipped.loaded);
            CHECK(log.count == 1 && log.entries[0].kind == entry.kind &&
                  log.entries[0].field == entry.field && log.entries[0].depth == 1 &&
                  log.entries[0].path[0].fieldId == PlatesId &&
                  log.entries[0].path[0].selector == PathSelector::None);
            FieldDecodePolicy reject;
            reject.unknownField = UnknownFieldPolicy::Reject;
            const Comparison rejected = Compare(allocator, fixture, sample, 3, PlatesId, reject);
            CHECK(rejected.same && !rejected.loaded && rejected.error == entry.rejected);
        }

        PackedSample transient(allocator);
        transient.Need(transient.layout.Begin(SpotId, 1));
        transient.Need(transient.layout.AddLeaf(ScratchId, WireType::U32));
        transient.Need(transient.layout.AddLeaf(CountId, WireType::U32));
        transient.Need(transient.layout.Finish());
        transient.Need(transient.rows.WriteU32(77));
        transient.Need(transient.rows.WriteU32(78));
        FieldDecodePolicy skip;
        skip.transientField = TransientFieldPolicy::SkipAndReport;
        const Comparison skipped = Compare(allocator, fixture, transient, 1, SpotsId, skip);
        CHECK(skipped.same && skipped.loaded);
        const Comparison rejected = Compare(allocator, fixture, transient, 1, SpotsId, {});
        CHECK(rejected.same && !rejected.loaded && rejected.error == ErrorCode::Unsupported);
    }

    CHECK(fixture.Close());
}

// 이 데이터에 없어야 하는 멤버(excludedFlags)는 CorruptData, 건너뛰는 멤버(skippedFlags)는
// 기본값으로 남고 값은 검증한다. 건너뛰는 열 아래의 다른 버전 struct는 이관을 일으키지 않는다.
TEST(PackedArrayGraph_FlaggedMembersFollowThePolicy) {
    SystemAllocator allocator;
    FixtureOptions newer;
    newer.plateVersion = 2;
    Fixture fixture(allocator);
    Fixture newFixture(allocator, newer);
    REQUIRE(fixture.ok && newFixture.ok);
    {
        PackedSample sample(allocator);
        sample.Need(sample.layout.Begin(SpotId, 1));
        sample.Need(sample.layout.AddLeaf(OnceId, WireType::U32));
        sample.Need(sample.layout.AddLeaf(NoteId, WireType::U32));
        sample.Need(sample.layout.AddLeaf(CountId, WireType::U32));
        sample.Need(sample.layout.Finish());
        for (uint32 value : {21u, 22u, 23u, 31u, 32u, 33u}) {
            sample.Need(sample.rows.WriteU32(value));
        }

        FieldDecodePolicy skip;
        skip.skippedFlags = static_cast<uint32>(FieldFlags::DuplicateTransient);
        const Comparison skipped = Compare(allocator, fixture, sample, 2, SpotsId, skip);
        CHECK(skipped.same && skipped.loaded);
        const Array<uint8> packed = sample.Packed(2);
        auto graph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, packed.View());
        REQUIRE(graph);
        ObjectGraphLoadOptions options;
        options.policy = skip;
        CHECK(
            WithLoaded(allocator, fixture, graph.Value().View(), options, [](const Holder& holder) {
                return holder.spots.Size() == 2 && holder.spots[1].once == 10 &&
                       holder.spots[1].note == 32 && holder.spots[1].count == 33;
            }));

        // 건너뛰는 열의 값도 형식이 맞아야 한다(uint16 멤버에 70000).
        PackedSample wide(allocator);
        wide.Need(wide.layout.Begin(SpotId, 1));
        wide.Need(wide.layout.AddLeaf(OnceId, WireType::U32));
        wide.Need(wide.layout.Finish());
        wide.Need(wide.rows.WriteU32(1));
        wide.Need(wide.rows.WriteU32(70000));
        const Comparison overflow = Compare(allocator, fixture, wide, 2, SpotsId, skip);
        CHECK(overflow.same && !overflow.loaded && overflow.error == ErrorCode::Overflow);

        // 배열 자신을 건너뛰면 버전이 다른 구성은 형식만 본다(이관 함수가 없어도 읽는다).
        PackedSample session(allocator);
        session.Need(session.layout.Begin(PlateId, 1));
        session.Need(session.layout.AddLeaf(UnknownId, WireType::Bool));
        session.Need(session.layout.Finish());
        session.Need(session.rows.WriteBool(true));
        Array<uint8> sessionBytes = session.Packed(1);
        REQUIRE(session.ok);
        for (bool valid : {true, false}) {
            if (!valid) {
                sessionBytes[sessionBytes.Size() - 1] = 2;
            }

            auto sessionGraph =
                HolderGraph(allocator, SessionId, WireType::PackedRecords, sessionBytes.View());
            REQUIRE(sessionGraph);
            auto loaded = LoadAndSave(allocator, newFixture, sessionGraph.Value().View(), options);
            CHECK(valid ? static_cast<bool>(loaded)
                        : !loaded && loaded.Error() == ErrorCode::CorruptData);
        }

        FieldDecodePolicy cooked;
        cooked.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
        const Comparison excluded = Compare(allocator, fixture, sample, 2, SpotsId, cooked);
        CHECK(excluded.same && !excluded.loaded && excluded.error == ErrorCode::CorruptData);

        // 옛 버전의 중첩 struct라도 건너뛰는 열(모르는 필드) 아래면 이관이 없어도 읽는다.
        PackedSample unknown(allocator);
        unknown.Need(unknown.layout.Begin(SpotId, 1));
        unknown.Need(unknown.layout.BeginStruct(UnknownId, PlateId, 1));
        unknown.Need(unknown.layout.AddLeaf(WidthId, WireType::F32));
        unknown.Need(unknown.layout.EndStruct());
        unknown.Need(unknown.layout.AddLeaf(CountId, WireType::U32));
        unknown.Need(unknown.layout.Finish());
        unknown.Need(unknown.rows.WriteF32(1.0f));
        unknown.Need(unknown.rows.WriteU32(44));
        const Comparison ignored = Compare(allocator, newFixture, unknown, 1, SpotsId, {});
        CHECK(ignored.same && ignored.loaded);

        // 읽는 열이면 이관이 없어 Unsupported다.
        PackedSample nested(allocator);
        SpotLayout(nested);
        SpotRow(nested, 0);
        const Array<uint8> old = nested.Packed(1);
        auto oldGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, old.View());
        REQUIRE(nested.ok && oldGraph);
        auto needed = LoadAndSave(allocator, newFixture, oldGraph.Value().View());
        CHECK(!needed && needed.Error() == ErrorCode::Unsupported);
    }

    CHECK(fixture.Close());
    CHECK(newFixture.Close());
}

// 더 높은 struct 버전은 newerVersion 정책을 따르고 struct ID가 다르면 TypeMismatch다. 정적 배열은
// 묶음을 형이 바뀐 필드로 다룬다.
TEST(PackedArrayGraph_NewerVersionsAndForeignStructs) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        FieldDecodePolicy accept;
        accept.newerVersion = NewerVersionPolicy::LoadNewerSkippingUnknown;
        for (bool outer : {true, false}) {
            PackedSample sample(allocator);
            SpotLayout(sample, outer ? 3 : 1, outer ? 1 : 3);
            SpotRow(sample, 0);
            SpotRow(sample, 1);
            DiagnosticLog log;
            const Comparison accepted =
                Compare(allocator, fixture, sample, 2, SpotsId, accept, &log);
            CHECK(accepted.same && accepted.loaded);
            CHECK(log.count == 1 && log.entries[0].kind == FieldDiagnosticKind::NewerVersion &&
                  log.entries[0].value == 3 && log.entries[0].depth == (outer ? 1u : 2u) &&
                  log.entries[0].path[0].selector == PathSelector::None);
            const Comparison rejected = Compare(allocator, fixture, sample, 2, SpotsId, {});
            CHECK(rejected.same && !rejected.loaded && rejected.error == ErrorCode::Unsupported);
        }

        PackedSample foreign(allocator);
        PlateSample(foreign, 2);
        const Comparison root = Compare(allocator, fixture, foreign, 2, SpotsId, {});
        CHECK(root.same && !root.loaded && root.error == ErrorCode::TypeMismatch);
        PackedSample inner(allocator);
        inner.Need(inner.layout.Begin(SpotId, 1));
        inner.Need(inner.layout.BeginStruct(PlateFieldId, LinkId, 1));
        inner.Need(inner.layout.AddLeaf(WidthId, WireType::F32));
        inner.Need(inner.layout.EndStruct());
        inner.Need(inner.layout.Finish());
        inner.Need(inner.rows.WriteF32(1.0f));
        const Comparison member = Compare(allocator, fixture, inner, 1, SpotsId, {});
        CHECK(member.same && !member.loaded && member.error == ErrorCode::TypeMismatch);

        const Array<uint8> packed = foreign.Packed(2);
        auto graph = HolderGraph(allocator, FixedId, WireType::PackedRecords, packed.View());
        REQUIRE(graph);
        auto rejected = LoadAndSave(allocator, fixture, graph.Value().View());
        CHECK(!rejected && rejected.Error() == ErrorCode::TypeMismatch);
        DiagnosticLog log;
        ObjectGraphLoadOptions options;
        options.policy.retypedField = RetypedFieldPolicy::SkipAndReport;
        options.hooks = &log;
        CHECK(WithLoaded(allocator, fixture, graph.Value().View(), options,
                         [](const Holder& holder) { return holder.fixed[1].width == 1.0f; }));
        CHECK(log.count == 1 && log.entries[0].kind == FieldDiagnosticKind::RetypedField &&
              log.entries[0].value == static_cast<int64>(WireType::PackedRecords));
    }

    CHECK(fixture.Close());
}

// 값 위반은 태그형과 같은 오류이고 진단 경로가 그 원소를 가리킨다.
TEST(PackedArrayGraph_InvalidValuesNameTheirElement) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        PackedSample overflow(allocator);
        SpotLayout(overflow);
        SpotRow(overflow, 0);
        SpotRow(overflow, 1, 40000);
        const Comparison wide = Compare(allocator, fixture, overflow, 2, SpotsId, {});
        CHECK(wide.same && !wide.loaded && wide.error == ErrorCode::Overflow);

        PackedSample undeclared(allocator);
        SpotLayout(undeclared);
        SpotRow(undeclared, 0);
        SpotRow(undeclared, 1);
        SpotRow(undeclared, 2, 0, 5);
        const Comparison rejected = Compare(allocator, fixture, undeclared, 3, SpotsId, {});
        CHECK(rejected.same && !rejected.loaded && rejected.error == ErrorCode::CorruptData);
        FieldDecodePolicy defaults;
        defaults.undeclaredEnum = UndeclaredEnumPolicy::ReportAndDefault;
        DiagnosticLog log;
        const Comparison replaced =
            Compare(allocator, fixture, undeclared, 3, SpotsId, defaults, &log);
        CHECK(replaced.same && replaced.loaded);
        CHECK(log.count == 1 && log.entries[0].depth == 2 &&
              log.entries[0].path[0].selector == PathSelector::Index &&
              log.entries[0].path[0].index == 2 && log.entries[0].path[1].fieldId == GroupId);

        // Bool 값이 0·1이 아니다(첫 원소의 첫 잎).
        PackedSample boolean(allocator);
        SpotLayout(boolean);
        SpotRow(boolean, 0);
        Array<uint8> bytes = boolean.Packed(1);
        bytes[bytes.Size() - boolean.layout.RowBytes()] = 2;
        auto graph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, bytes.View());
        REQUIRE(boolean.ok && graph);
        auto loaded = LoadAndSave(allocator, fixture, graph.Value().View());
        CHECK(!loaded && loaded.Error() == ErrorCode::CorruptData);
    }

    CHECK(fixture.Close());
}

namespace {

uint32 PlateChecks = 0;

Result<void> RejectNegativeWidth(const void* value) noexcept {
    ++PlateChecks;
    return static_cast<const Plate*>(value)->width >= 0.0f
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

uint32 SpotChecks = 0;

// 안쪽 Plate의 검증이 먼저 끝나 있어야 받는다.
Result<void> CountSpot(const void*) noexcept {
    ++SpotChecks;
    return PlateChecks == SpotChecks ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

// 적용한 struct 노드의 검증 hook을 원소마다 부른다. 거부하면 그래프 전체가 되돌아간다.
TEST(PackedArrayGraph_ValidatesAppliedStructs) {
    SystemAllocator allocator;
    FixtureOptions hooks;
    hooks.validatePlate = &RejectNegativeWidth;
    hooks.validateSpot = &CountSpot;
    Fixture fixture(allocator, hooks);
    REQUIRE(fixture.ok);
    {
        PackedSample good(allocator);
        SpotLayout(good);
        SpotRow(good, 0);
        SpotRow(good, 1);
        const Array<uint8> goodBytes = good.Packed(2);
        auto goodGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, goodBytes.View());
        REQUIRE(good.ok && goodGraph);
        SpotChecks = 0;
        PlateChecks = 0;
        CHECK(WithLoaded(allocator, fixture, goodGraph.Value().View(), {},
                         [](const Holder& holder) { return holder.spots.Size() == 2; }));
        CHECK(SpotChecks == 2 && PlateChecks == 2);

        // 거부는 원소 struct 안의 멤버에서도 난다.
        PackedSample bad(allocator);
        bad.Need(bad.layout.Begin(SpotId, 1));
        bad.Need(bad.layout.BeginStruct(PlateFieldId, PlateId, 1));
        bad.Need(bad.layout.AddLeaf(WidthId, WireType::F32));
        bad.Need(bad.layout.EndStruct());
        bad.Need(bad.layout.Finish());
        bad.Need(bad.rows.WriteF32(1.0f));
        bad.Need(bad.rows.WriteF32(-1.0f));
        const Array<uint8> badBytes = bad.Packed(2);
        auto badGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, badBytes.View());
        REQUIRE(bad.ok && badGraph);
        SpotChecks = 0;
        PlateChecks = 0;
        auto refused = LoadAndSave(allocator, fixture, badGraph.Value().View());
        CHECK(!refused && refused.Error() == ErrorCode::CorruptData);
        CHECK(SpotChecks == 1 && PlateChecks == 2);

        PackedSample plates(allocator);
        PlateSample(plates, 3, -1.0f);
        const Comparison rejected = Compare(allocator, fixture, plates, 3, PlatesId, {});
        CHECK(rejected.same && !rejected.loaded && rejected.error == ErrorCode::CorruptData);
        const Comparison nested =
            Compare(allocator, fixture, plates, 3, PlatesId, {}, nullptr, true);
        CHECK(nested.same && !nested.loaded && nested.error == ErrorCode::CorruptData);
    }

    CHECK(fixture.Close());
}

// 참조 struct의 배열(StructRefArray)도 저장된 묶음을 읽는다. 관찰 대상 struct는 값을 빠뜨리지 않고
// 거부한다.
TEST(PackedArrayGraph_ReferenceStructArraysAndObservation) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        PackedSample links(allocator);
        links.Need(links.layout.Begin(LinkId, 1));
        links.Need(links.layout.AddLeaf(WeightId, WireType::F32));
        links.Need(links.layout.Finish());
        links.Need(links.rows.WriteF32(5.0f));
        links.Need(links.rows.WriteF32(6.0f));
        links.Need(links.rows.WriteF32(7.0f));
        const Comparison read = Compare(allocator, fixture, links, 3, LinksId, {});
        CHECK(read.same && read.loaded);
        const Array<uint8> packed = links.Packed(3);
        auto graph = HolderGraph(allocator, LinksId, WireType::PackedRecords, packed.View());
        REQUIRE(graph);
        CHECK(WithLoaded(allocator, fixture, graph.Value().View(), {}, [](const Holder& holder) {
            return holder.links.Size() == 3 && holder.links[2].weight == 7.0f &&
                   holder.links[2].target.Handle().IsNull();
        }));

        // 참조 멤버와 tag가 같은 숫자 잎은 참조가 아니라 형이 바뀐 필드다. null 번호도 같다.
        PackedSample numbers(allocator);
        numbers.Need(numbers.layout.Begin(LinkId, 1));
        numbers.Need(numbers.layout.AddLeaf(TargetId, WireType::U32));
        numbers.Need(numbers.layout.AddLeaf(WeightId, WireType::F32));
        numbers.Need(numbers.layout.Finish());
        for (uint32 value : {0u, 1u}) {
            numbers.Need(numbers.rows.WriteU32(value));
            numbers.Need(numbers.rows.WriteF32(8.0f));
        }

        const Array<uint8> numberBytes = numbers.Packed(2);
        auto numberGraph =
            HolderGraph(allocator, LinksId, WireType::PackedRecords, numberBytes.View());
        REQUIRE(numbers.ok && numberGraph);
        auto retyped = LoadAndSave(allocator, fixture, numberGraph.Value().View());
        CHECK(!retyped && retyped.Error() == ErrorCode::TypeMismatch);
        DiagnosticLog skippedLog;
        ObjectGraphLoadOptions skip;
        skip.policy.retypedField = RetypedFieldPolicy::SkipAndReport;
        skip.hooks = &skippedLog;
        CHECK(WithLoaded(allocator, fixture, numberGraph.Value().View(), skip,
                         [](const Holder& holder) {
                             return holder.links.Size() == 2 && holder.links[1].weight == 8.0f &&
                                    holder.links[1].target.Handle().IsNull();
                         }));
        CHECK(skippedLog.count == 1 &&
              skippedLog.entries[0].kind == FieldDiagnosticKind::RetypedField &&
              skippedLog.entries[0].field == TargetId &&
              skippedLog.entries[0].value == static_cast<int64>(WireType::U32));

        PackedSample plates(allocator);
        PlateSample(plates, 2);
        const Array<uint8> observed = plates.Packed(2);
        auto observedGraph =
            HolderGraph(allocator, PlatesId, WireType::PackedRecords, observed.View());
        REQUIRE(observedGraph);
        DiagnosticLog log;
        const TypeId ids[] = {PlateId};
        log.observe = ids;
        ObjectGraphLoadOptions options;
        options.hooks = &log;
        auto refused = LoadAndSave(allocator, fixture, observedGraph.Value().View(), options);
        CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
    }

    CHECK(fixture.Close());
}

// 필드 누계는 배열마다 노드 수만, 원소 누계는 원소 수를 센다. 작은 입력이 큰 원소 배열을 만들지
// 못한다.
TEST(PackedArrayGraph_TotalsAndInflationAreLimited) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        PackedSample plates(allocator);
        PlateSample(plates, 500);
        const Array<uint8> packed = plates.Packed(500);
        auto graph = HolderGraph(allocator, PlatesId, WireType::PackedRecords, packed.View());
        REQUIRE(plates.ok && graph);
        ObjectGraphLoadOptions options;
        options.limits.maxTotalElements = 500;
        CHECK(WithLoaded(allocator, fixture, graph.Value().View(), options,
                         [](const Holder& holder) { return holder.plates.Size() == 500; }));

        // 객체의 필드 하나와 구성 노드들만 센다. 원소마다 세면 훨씬 넘는다.
        PackedSample spots(allocator);
        SpotLayout(spots);
        SpotRow(spots, 0);
        SpotRow(spots, 1);
        const Array<uint8> spotBytes = spots.Packed(2);
        auto spotGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, spotBytes.View());
        REQUIRE(spots.ok && spotGraph);
        ObjectGraphLoadOptions counted;
        counted.limits.maxTotalFields = static_cast<uint32>(1 + spots.layout.Nodes().Size());
        CHECK(WithLoaded(allocator, fixture, spotGraph.Value().View(), counted,
                         [](const Holder& holder) { return holder.spots.Size() == 2; }));
        const uint32 constructed = Holder::Constructed;
        --counted.limits.maxTotalFields;
        auto fields = LoadAndSave(allocator, fixture, spotGraph.Value().View(), counted);
        CHECK(!fields && fields.Error() == ErrorCode::CapacityExceeded);
        options.limits.maxTotalElements = 499;
        auto elements = LoadAndSave(allocator, fixture, graph.Value().View(), options);
        CHECK(!elements && elements.Error() == ErrorCode::CapacityExceeded);

        // 원소 하나가 1 byte인 구성이다. 원소 메모리가 입력 한도의 4배를 넘으면 만들지 않는다.
        PackedSample flags(allocator);
        flags.Need(flags.layout.Begin(SpotId, 1));
        flags.Need(flags.layout.AddLeaf(OnId, WireType::Bool));
        flags.Need(flags.layout.Finish());
        constexpr uint32 Flags = 4000;
        for (uint32 index = 0; index < Flags; ++index) {
            flags.Need(flags.rows.WriteBool(true));
        }

        const Array<uint8> small = flags.Packed(Flags);
        auto smallGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, small.View());
        REQUIRE(flags.ok && smallGraph);
        ObjectGraphLoadOptions narrow;
        narrow.limits.maxBytes = Flags * sizeof(Spot) / 4;
        CHECK(WithLoaded(allocator, fixture, smallGraph.Value().View(), narrow,
                         [](const Holder& holder) { return holder.spots.Size() == Flags; }));
        const uint32 before = Holder::Constructed;
        narrow.limits.maxBytes -= 1;
        auto inflated = LoadAndSave(allocator, fixture, smallGraph.Value().View(), narrow);
        CHECK(!inflated && inflated.Error() == ErrorCode::CapacityExceeded);
        CHECK(Holder::Constructed == before && before == constructed + 1);
    }

    CHECK(fixture.Close());
}

// 모든 할당 자리에서 실패해도 객체·할당이 남지 않는다. 잘린 입력은 어디서 잘려도 실패한다.
TEST(PackedArrayGraph_AllocationFailuresAndTruncationRollBack) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        PackedSample sample(allocator);
        SpotLayout(sample);
        SpotRow(sample, 0);
        SpotRow(sample, 1);
        const Array<uint8> packed = sample.Packed(2);
        auto graph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, packed.View());
        REQUIRE(sample.ok && graph);
        test::NFailAllocator failure(allocator);
        REQUIRE(LoadAndSave(failure, fixture, graph.Value().View()));
        const uint64 attempts = failure.Attempts();
        const auto baseline = allocator.Stats().liveAllocations;
        bool clean = attempts != 0;
        for (uint64 index = 1; index <= attempts; ++index) {
            failure.FailOnAttempt(index);
            auto loaded = LoadAndSave(failure, fixture, graph.Value().View());
            clean = clean && !loaded && loaded.Error() == ErrorCode::OutOfMemory &&
                    allocator.Stats().liveAllocations == baseline;
        }

        CHECK(clean);
        for (usize size = 0; size < packed.Size(); ++size) {
            auto cut = HolderGraph(allocator, SpotsId, WireType::PackedRecords,
                                   packed.View().Slice(0, size));
            REQUIRE(cut);
            auto loaded = LoadAndSave(allocator, fixture, cut.Value().View());
            clean = clean && !loaded && loaded.Error() == ErrorCode::CorruptData;
        }

        CHECK(clean);
    }

    CHECK(fixture.Close());
}

} // namespace packed_array_graph_tests_file
