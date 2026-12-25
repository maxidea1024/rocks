#include "../Private/GraphEditing/GraphNodeDocument.h"
#include "../Private/GraphEditing/GraphNodeRecord.h"

#include <Core/Memory/SystemAllocator.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>

// 노드 속성 Record의 필드 비교·옮기기 시험이다(Docs/Design/MaterialEditor 7.3절 — 되돌리기).
namespace graph_node_record_tests_file {

using namespace rocks;
using editor::detail::CopyGraphNodeField;
using editor::detail::RebaseGraphNodeRecord;
using editor::detail::SameGraphNodeBytes;
using editor::detail::SameGraphNodeField;

namespace {

constexpr Guid OuterStruct{1, 1};
constexpr Guid InnerStruct{1, 2};
constexpr Guid LevelField{2, 1};
constexpr Guid InnerField{2, 2};
constexpr Guid TailField{2, 3};
constexpr Guid RedField{3, 1};
constexpr Guid BlueField{3, 2};
constexpr uint32 OuterVersion = 1;
constexpr uint32 NextVersion = 2;

// Outer{level, inner{red, blue}, tail} Record다. withLevel이 거짓이면 level 필드가 없다.
Array<uint8> MakeRecord(Allocator& allocator, uint32 level, uint32 red, uint32 blue, uint32 tail,
                        bool withLevel = true, uint32 version = OuterVersion) noexcept {
    const auto value = [&allocator](RecordBuilder& builder, Guid field, uint32 number) noexcept {
        ArchiveWriter payload(allocator);
        CHECK(payload.WriteU32(number));
        CHECK(builder.AddField(field, WireType::U32, payload.View()));
    };
    RecordBuilder inner(allocator, InnerStruct, 1);
    value(inner, RedField, red);
    value(inner, BlueField, blue);
    auto innerBytes = inner.Build();
    CHECK(innerBytes);
    RecordBuilder outer(allocator, OuterStruct, version);
    if (withLevel) {
        value(outer, LevelField, level);
    }

    if (innerBytes) {
        CHECK(outer.AddField(InnerField, WireType::Record, innerBytes.Value().View()));
    }

    value(outer, TailField, tail);
    auto bytes = outer.Build();
    CHECK(bytes);
    return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
}

bool SameField(Allocator& allocator, const Array<uint8>& left, const Array<uint8>& right,
               Span<const PathStep> path) noexcept {
    auto same = SameGraphNodeField(allocator, left.View(), right.View(), path);
    CHECK(same);
    return same && same.Value();
}

} // namespace

// 필드 하나만 견준다: 단일 값, 중첩 struct 전체, 중첩 struct 안쪽 필드.
TEST(GraphNodeRecord_Compares) {
    SystemAllocator allocator;
    const Array<uint8> left = MakeRecord(allocator, 1, 2, 3, 4);
    const Array<uint8> right = MakeRecord(allocator, 1, 2, 9, 4);
    const PathStep level[] = {{LevelField}};
    const PathStep inner[] = {{InnerField}};
    const PathStep red[] = {{InnerField}, {RedField}};
    const PathStep blue[] = {{InnerField}, {BlueField}};
    CHECK(SameField(allocator, left, right, level));
    CHECK(!SameField(allocator, left, right, inner));
    CHECK(SameField(allocator, left, right, red));
    CHECK(!SameField(allocator, left, right, blue));

    // 한쪽에만 있으면 다르고, 양쪽에 없으면 같다.
    const Array<uint8> without = MakeRecord(allocator, 0, 2, 3, 4, false);
    CHECK(!SameField(allocator, left, without, level));
    CHECK(SameField(allocator, without, without, level));

    // 선택자가 있는 단계와 빈 경로는 받지 않는다. 값 안으로는 내려가지 않는다.
    const PathStep indexed[] = {{LevelField, 0, PathSelector::Index}};
    const PathStep deep[] = {{LevelField}, {RedField}};
    CHECK(SameGraphNodeField(allocator, left.View(), right.View(), {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(SameGraphNodeField(allocator, left.View(), right.View(), indexed).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(SameGraphNodeField(allocator, left.View(), right.View(), deep).Error() ==
          ErrorCode::TypeMismatch);
}

// 고른 필드만 옮긴다. 나머지 값과 순서는 그대로다.
TEST(GraphNodeRecord_Copies) {
    SystemAllocator allocator;
    const Array<uint8> record = MakeRecord(allocator, 1, 2, 3, 4);
    const Array<uint8> source = MakeRecord(allocator, 11, 12, 13, 14);
    const PathStep level[] = {{LevelField}};
    const PathStep inner[] = {{InnerField}};
    const PathStep blue[] = {{InnerField}, {BlueField}};
    Array<uint8> out(allocator);
    REQUIRE(CopyGraphNodeField(allocator, record.View(), source.View(), level, out));
    CHECK(SameGraphNodeBytes(out.View(), MakeRecord(allocator, 11, 2, 3, 4).View()));
    REQUIRE(CopyGraphNodeField(allocator, record.View(), source.View(), inner, out));
    CHECK(SameGraphNodeBytes(out.View(), MakeRecord(allocator, 1, 12, 13, 4).View()));
    REQUIRE(CopyGraphNodeField(allocator, record.View(), source.View(), blue, out));
    CHECK(SameGraphNodeBytes(out.View(), MakeRecord(allocator, 1, 2, 13, 4).View()));
}

// before에서 edited로 바뀐 최상위 필드만 옮긴다. 빠진 필드는 빠지고, 실패하면 out이 그대로다.
TEST(GraphNodeRecord_Rebases) {
    SystemAllocator allocator;
    const Array<uint8> before = MakeRecord(allocator, 1, 2, 3, 4);
    const Array<uint8> record = MakeRecord(allocator, 1, 2, 3, 40);
    Array<uint8> out(allocator);
    REQUIRE(RebaseGraphNodeRecord(allocator, record.View(), before.View(),
                                  MakeRecord(allocator, 9, 2, 8, 4).View(), out));
    CHECK(SameGraphNodeBytes(out.View(), MakeRecord(allocator, 9, 2, 8, 40).View()));
    REQUIRE(RebaseGraphNodeRecord(allocator, record.View(), before.View(),
                                  MakeRecord(allocator, 0, 2, 3, 4, false).View(), out));
    CHECK(SameGraphNodeBytes(out.View(), MakeRecord(allocator, 0, 2, 3, 40, false).View()));
    CHECK(!RebaseGraphNodeRecord(allocator, record.View(), before.View(),
                                 MakeRecord(allocator, 9, 2, 3, 4, true, NextVersion).View(), out));
    CHECK(SameGraphNodeBytes(out.View(), MakeRecord(allocator, 0, 2, 3, 40, false).View()));
}

// source에 없는 필드는 빠지고, record에 없는 필드는 더해진다. 실패하면 out이 그대로다.
TEST(GraphNodeRecord_CopiesAbsentFields) {
    SystemAllocator allocator;
    const Array<uint8> record = MakeRecord(allocator, 1, 2, 3, 4);
    const Array<uint8> without = MakeRecord(allocator, 0, 2, 3, 4, false);
    const PathStep level[] = {{LevelField}};
    Array<uint8> out(allocator);
    REQUIRE(CopyGraphNodeField(allocator, record.View(), without.View(), level, out));
    CHECK(SameGraphNodeBytes(out.View(), without.View()));
    Array<uint8> added(allocator);
    REQUIRE(CopyGraphNodeField(allocator, without.View(), record.View(), level, added));
    CHECK(SameField(allocator, added, record, level));

    const PathStep missing[] = {{BlueField}, {RedField}};
    CHECK(CopyGraphNodeField(allocator, record.View(), record.View(), missing, out).Error() ==
          ErrorCode::NotFound);
    const PathStep deep[] = {{LevelField}, {RedField}};
    CHECK(CopyGraphNodeField(allocator, record.View(), record.View(), deep, out).Error() ==
          ErrorCode::TypeMismatch);
    const Array<uint8> newer = MakeRecord(allocator, 1, 2, 3, 4, true, NextVersion);
    CHECK(CopyGraphNodeField(allocator, record.View(), newer.View(), level, out).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(!CopyGraphNodeField(allocator, record.View(), {}, level, out));
    CHECK(SameGraphNodeBytes(out.View(), without.View()));
}

} // namespace graph_node_record_tests_file
