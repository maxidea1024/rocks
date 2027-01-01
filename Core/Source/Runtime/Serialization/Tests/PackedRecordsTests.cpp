#include <Core/Memory/SystemAllocator.h>
#include <Base/InitializerList.h>
#include <Serialization/PackedRecordsReader.h>
#include <Serialization/PackedRecordsWriter.h>
#include <Serialization/RecordList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Platform/Memory.h>

using namespace rocks;
namespace packed_records_tests_file {

// 숫자 struct 배열 묶음(WireType::PackedRecords = 20)의 형식, 손상 입력 거부, 원소 펼치기, 할당
// 실패 시험이다(Docs/Design/PackedStructArray.ko.md 3.1·4.4·4.5·7절).
namespace {

constexpr Guid ParentSchema{0x51, 1};
constexpr Guid ItemsField{0x51, 2};
constexpr Guid ItemStruct{0x51, 3};
constexpr Guid InnerStruct{0x51, 4};
constexpr Guid FlagField{0x52, 1};
constexpr Guid InnerField{0x52, 2};
constexpr Guid CountField{0x52, 3};
constexpr Guid XField{0x52, 4};
constexpr Guid YField{0x52, 5};

constexpr uint32 ItemVersion = 3;
constexpr uint32 InnerVersion = 2;

// 원소 하나의 값이다: Bool flag, 중첩 struct{F64 x, F32 y}, I64 count.
struct Item {
    bool flag;
    double x;
    float y;
    int64 count;
};

constexpr usize ItemRowBytes = 1 + 8 + 4 + 8;
constexpr usize ItemHeaderBytes = 33 + 4 * 20 + 44;

constexpr Item Items[] = {{true, 1.5, -2.0f, -7}, {false, -0.25, 8.0f, int64{1} << 40}};

constexpr uint32 Wire(WireType type) noexcept {
    return static_cast<uint32>(type);
}

void AppendU32(Array<uint8>& out, uint32 value) noexcept {
    for (int index = 0; index < 4; ++index) {
        static_cast<void>(out.TryPushBack(static_cast<uint8>(value >> (8 * index))));
    }
}

void AppendU64(Array<uint8>& out, uint64 value) noexcept {
    for (int index = 0; index < 8; ++index) {
        static_cast<void>(out.TryPushBack(static_cast<uint8>(value >> (8 * index))));
    }
}

void AppendGuid(Array<uint8>& out, Guid value) noexcept {
    AppendU64(out, value.high);
    AppendU64(out, value.low);
}

void AppendStruct(Array<uint8>& out, Guid structure, uint32 version, uint32 children) noexcept {
    AppendGuid(out, structure);
    AppendU32(out, version);
    AppendU32(out, children);
}

void AppendNode(Array<uint8>& out, Guid field, uint32 wire) noexcept {
    AppendGuid(out, field);
    AppendU32(out, wire);
}

// 형식 번호·원소 수·노드 수다.
void AppendCounts(Array<uint8>& out, uint8 format, uint32 count, uint32 nodes) noexcept {
    static_cast<void>(out.TryPushBack(format));
    AppendU32(out, count);
    AppendU32(out, nodes);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || platform::MemoryEquals(left.Data(), right.Data(), left.Size()));
}

Result<void> BuildLayout(PackedRecordLayout& layout) noexcept {
    if (auto done = layout.Begin(ItemStruct, ItemVersion); !done) {
        return done;
    }

    if (auto done = layout.AddLeaf(FlagField, WireType::Bool); !done) {
        return done;
    }

    if (auto done = layout.BeginStruct(InnerField, InnerStruct, InnerVersion); !done) {
        return done;
    }

    if (auto done = layout.AddLeaf(XField, WireType::F64); !done) {
        return done;
    }

    if (auto done = layout.AddLeaf(YField, WireType::F32); !done) {
        return done;
    }

    if (auto done = layout.EndStruct(); !done) {
        return done;
    }

    if (auto done = layout.AddLeaf(CountField, WireType::I64); !done) {
        return done;
    }

    return layout.Finish();
}

Result<void> WriteRow(ArchiveWriter& out, const Item& item) noexcept {
    if (auto done = out.WriteBool(item.flag); !done) {
        return done;
    }

    if (auto done = out.WriteF64(item.x); !done) {
        return done;
    }

    if (auto done = out.WriteF32(item.y); !done) {
        return done;
    }

    return out.WriteI64(item.count);
}

// Items를 묶음으로 쓴다.
Result<void> WriteItems(Allocator& allocator, ArchiveWriter& out) noexcept {
    PackedRecordLayout layout(allocator);
    if (auto built = BuildLayout(layout); !built) {
        return built;
    }

    auto packed = PackedRecordsWriter::Begin(out, layout, 2, 2, 1024);
    if (!packed) {
        return Result<void>::Failure(packed.Error());
    }

    for (const Item& item : Items) {
        if (auto written = WriteRow(out, item); !written) {
            return written;
        }
    }

    return packed.Value().End();
}

// 태그형 Record로 쓴 원소 하나다(지금의 RecordList 항목).
Result<void> WriteTagged(ArchiveWriter& out, const Item& item) noexcept {
    auto record = RecordWriter::Begin(out, ItemStruct, ItemVersion);
    if (!record || !record.Value().BeginField(FlagField) || !out.WriteBool(item.flag) ||
        !record.Value().EndField(WireType::Bool) || !record.Value().BeginField(InnerField)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto inner = RecordWriter::Begin(out, InnerStruct, InnerVersion);
    if (!inner || !inner.Value().BeginField(XField) || !out.WriteF64(item.x) ||
        !inner.Value().EndField(WireType::F64) || !inner.Value().BeginField(YField) ||
        !out.WriteF32(item.y) || !inner.Value().EndField(WireType::F32) || !inner.Value().End()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!record.Value().EndField(WireType::Record) || !record.Value().BeginField(CountField) ||
        !out.WriteI64(item.count) || !record.Value().EndField(WireType::I64)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return record.Value().End();
}

ErrorCode OpenError(Allocator& allocator, Span<const uint8> bytes, uint32 maxItems = 1000,
                    ArchiveLimits limits = {}) noexcept {
    auto archive = ArchiveReader::Create(bytes, limits);
    if (!archive) {
        return archive.Error();
    }

    auto opened = PackedRecordsReader::Open(allocator, Move(archive.Value()), maxItems);
    return opened ? ErrorCode::None : opened.Error();
}

// 원소 1개, U32 잎 하나로 된 올바른 입력이다(손상 시험의 바탕).
Array<uint8> Smallest(Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    AppendCounts(bytes, 1, 1, 1);
    AppendStruct(bytes, ItemStruct, 1, 1);
    AppendNode(bytes, FlagField, Wire(WireType::U32));
    AppendU32(bytes, 5);
    return bytes;
}

} // namespace

TEST(PackedRecords_BytesMatchTheDocumentedLayout) {
    SystemAllocator allocator;
    Array<uint8> expected(allocator);
    AppendCounts(expected, 1, 2, 5);
    AppendStruct(expected, ItemStruct, ItemVersion, 3);
    AppendNode(expected, FlagField, Wire(WireType::Bool));
    AppendNode(expected, InnerField, Wire(WireType::Record));
    AppendStruct(expected, InnerStruct, InnerVersion, 2);
    AppendNode(expected, XField, Wire(WireType::F64));
    AppendNode(expected, YField, Wire(WireType::F32));
    AppendNode(expected, CountField, Wire(WireType::I64));
    CHECK(expected.Size() == ItemHeaderBytes);
    // 원소 0: true, 1.5, -2.0f, -7.
    static_cast<void>(expected.TryPushBack(uint8{1}));
    AppendU64(expected, 0x3FF8000000000000ull);
    AppendU32(expected, 0xC0000000u);
    AppendU64(expected, 0xFFFFFFFFFFFFFFF9ull);
    // 원소 1: false, -0.25, 8.0f, 1 << 40.
    static_cast<void>(expected.TryPushBack(uint8{0}));
    AppendU64(expected, 0xBFD0000000000000ull);
    AppendU32(expected, 0x41000000u);
    AppendU64(expected, 0x0000010000000000ull);

    ArchiveWriter out(allocator);
    REQUIRE(WriteItems(allocator, out));
    CHECK(SameBytes(out.View(), expected.View()));

    auto archive = ArchiveReader::Create(out.View());
    REQUIRE(archive);
    auto opened = PackedRecordsReader::Open(allocator, Move(archive.Value()), 2);
    REQUIRE(opened);
    const PackedRecordsReader& packed = opened.Value();
    CHECK(packed.ItemCount() == 2);
    CHECK(packed.Layout().Structure() == ItemStruct);
    CHECK(packed.Layout().Version() == ItemVersion);
    CHECK(packed.Layout().ChildCount() == 3);
    CHECK(packed.Layout().RowBytes() == ItemRowBytes);
    CHECK(packed.Layout().HeaderBytes() == ItemHeaderBytes);
    CHECK(packed.Rows().Size() == 2 * ItemRowBytes);
    CHECK(packed.Row(1).Size() == ItemRowBytes &&
          packed.Row(1).Data() == packed.Rows().Data() + ItemRowBytes);
    CHECK(packed.Row(2).Size() == 0);
    CHECK(packed.CheckBools());

    const Span<const PackedRecordNode> nodes = packed.Layout().Nodes();
    REQUIRE(nodes.Size() == 5);
    CHECK(nodes[0].parent == PackedRecordRoot && nodes[0].next == 1 && nodes[0].rowOffset == 0);
    CHECK(nodes[1].structure == InnerStruct && nodes[1].version == InnerVersion &&
          nodes[1].childCount == 2 && nodes[1].next == 4 && nodes[1].rowOffset == 1);
    CHECK(nodes[2].parent == 1 && nodes[2].rowOffset == 1);
    CHECK(nodes[3].parent == 1 && nodes[3].rowOffset == 9);
    CHECK(nodes[4].parent == PackedRecordRoot && nodes[4].next == 5 && nodes[4].rowOffset == 13);
}

TEST(PackedRecords_WriteItemRecordMatchesTheTaggedForm) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    REQUIRE(WriteItems(allocator, out));
    auto archive = ArchiveReader::Create(out.View());
    REQUIRE(archive);
    auto packed = PackedRecordsReader::Open(allocator, Move(archive.Value()), 2);
    REQUIRE(packed);

    ArchiveWriter expanded(allocator);
    ArchiveWriter tagged(allocator);
    for (uint32 index = 0; index < 2; ++index) {
        expanded.Clear();
        tagged.Clear();
        REQUIRE(packed.Value().WriteItemRecord(index, expanded));
        REQUIRE(WriteTagged(tagged, Items[index]));
        CHECK(SameBytes(expanded.View(), tagged.View()));
    }

    CHECK(packed.Value().WriteItemRecord(2, expanded).Error() == ErrorCode::InvalidArgument);
    RecordLimits twoFields;
    twoFields.maxFields = 2;
    expanded.Clear();
    CHECK(packed.Value().WriteItemRecord(0, expanded, twoFields).Error() ==
          ErrorCode::CapacityExceeded);
}

TEST(PackedRecords_OpenFieldSharesTheParentRecord) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    REQUIRE(WriteItems(allocator, out));
    RecordBuilder builder(allocator, ParentSchema, 1);
    REQUIRE(builder.AddField(ItemsField, WireType::PackedRecords, out.View()));
    REQUIRE(builder.AddField(FlagField, WireType::Bytes, out.View()));
    auto bytes = builder.Build();
    REQUIRE(bytes);
    auto parent = RecordReader::Open(allocator, bytes.Value().View(), ParentSchema, 1, 1);
    REQUIRE(parent);
    auto field = parent.Value().Find(ItemsField);
    REQUIRE(field);

    const uint64 before = parent.Value().WorkUsed();
    auto packed = PackedRecordsReader::OpenField(allocator, parent.Value(), field.Value(), 2);
    REQUIRE(packed);
    CHECK(packed.Value().ItemCount() == 2);
    CHECK(parent.Value().WorkUsed() > before);
    // 값 범위는 부모 Record의 byte를 그대로 가리킨다.
    CHECK(packed.Value().Rows().Data() == field.Value().payload.Data() + ItemHeaderBytes);
    CHECK(PackedRecordsReader::OpenField(allocator, parent.Value(), field.Value(), 1).Error() ==
          ErrorCode::CapacityExceeded);

    auto other = parent.Value().Find(FlagField);
    REQUIRE(other);
    CHECK(PackedRecordsReader::OpenField(allocator, parent.Value(), other.Value(), 2).Error() ==
          ErrorCode::TypeMismatch);
    const FieldView outside{ItemsField, Wire(WireType::PackedRecords), out.View()};
    CHECK(PackedRecordsReader::OpenField(allocator, parent.Value(), outside, 2).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(PackedRecords_RejectsEveryTruncationAndTrailingByte) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    REQUIRE(WriteItems(allocator, out));
    for (usize size = 0; size < out.ByteCount(); ++size) {
        CHECK(OpenError(allocator, out.View().Slice(0, size)) == ErrorCode::CorruptData);
    }

    Array<uint8> longer(allocator);
    REQUIRE(longer.TryAppend(out.View()));
    REQUIRE(longer.TryPushBack(uint8{0}));
    CHECK(OpenError(allocator, longer.View()) == ErrorCode::CorruptData);
}

TEST(PackedRecords_RejectsMalformedHeaders) {
    SystemAllocator allocator;
    CHECK(OpenError(allocator, Smallest(allocator).View()) == ErrorCode::None);

    // 한 칸만 바꾼 입력이다. 칸은 형식 번호, 원소 수, 노드 수, struct ID, 버전, 자식 수, 필드 ID,
    // tag 순서다.
    struct Change {
        usize offset;
        usize bytes;
        uint8 value;
        ErrorCode expected;
    };

    const Change changes[] = {
        {0, 1, 0, ErrorCode::Unsupported},  {0, 1, 2, ErrorCode::Unsupported},
        {1, 4, 0, ErrorCode::CorruptData},  {5, 4, 0, ErrorCode::CorruptData},
        {5, 1, 2, ErrorCode::CorruptData},  {5, 4, 0xFF, ErrorCode::CorruptData},
        {9, 16, 0, ErrorCode::CorruptData}, {25, 4, 0, ErrorCode::CorruptData},
        {29, 4, 0, ErrorCode::CorruptData}, {29, 1, 2, ErrorCode::CorruptData},
        {33, 16, 0, ErrorCode::CorruptData}};
    for (const Change& change : changes) {
        Array<uint8> bytes = Smallest(allocator);
        platform::MemorySet(bytes.Data() + change.offset, change.value, change.bytes);
        CHECK(OpenError(allocator, bytes.View()) == change.expected);
    }

    // 숫자 잎이 아닌 tag는 모두 거부한다. Record는 뒤의 struct 머리가 없어 잘린 입력이 된다.
    for (uint32 tag = 0; tag < 24; ++tag) {
        Array<uint8> bytes = Smallest(allocator);
        bytes[49] = static_cast<uint8>(tag);
        const bool sameWidth = PackedRecordLeafBytes(tag) == 4;
        CHECK(OpenError(allocator, bytes.View()) ==
              (sameWidth ? ErrorCode::None : ErrorCode::CorruptData));
    }
}

TEST(PackedRecords_RejectsMalformedTrees) {
    SystemAllocator allocator;
    // 자식 없는 struct 노드(끝과 가운데)다.
    Array<uint8> bytes(allocator);
    AppendCounts(bytes, 1, 1, 1);
    AppendStruct(bytes, ItemStruct, 1, 1);
    AppendNode(bytes, InnerField, Wire(WireType::Record));
    AppendStruct(bytes, InnerStruct, 1, 0);
    CHECK(OpenError(allocator, bytes.View()) == ErrorCode::CorruptData);
    bytes.Clear();
    AppendCounts(bytes, 1, 1, 2);
    AppendStruct(bytes, ItemStruct, 1, 2);
    AppendNode(bytes, InnerField, Wire(WireType::Record));
    AppendStruct(bytes, InnerStruct, 1, 0);
    AppendNode(bytes, FlagField, Wire(WireType::U32));
    AppendU32(bytes, 0);
    CHECK(OpenError(allocator, bytes.View()) == ErrorCode::CorruptData);

    // 같은 부모 안의 중복은 거부하고, 부모가 다르면 같은 필드 ID도 받는다.
    for (const bool sameParent : {true, false}) {
        bytes.Clear();
        AppendCounts(bytes, 1, 1, 3);
        AppendStruct(bytes, ItemStruct, 1, 2);
        AppendNode(bytes, FlagField, Wire(WireType::U32));
        AppendNode(bytes, sameParent ? FlagField : InnerField, Wire(WireType::Record));
        AppendStruct(bytes, InnerStruct, 1, 1);
        AppendNode(bytes, FlagField, Wire(WireType::U32));
        AppendU64(bytes, 0);
        CHECK(OpenError(allocator, bytes.View()) ==
              (sameParent ? ErrorCode::CorruptData : ErrorCode::None));
    }

    // 중첩 struct의 ID·버전 0이다.
    for (const bool zeroId : {true, false}) {
        bytes.Clear();
        AppendCounts(bytes, 1, 1, 2);
        AppendStruct(bytes, ItemStruct, 1, 1);
        AppendNode(bytes, InnerField, Wire(WireType::Record));
        AppendStruct(bytes, zeroId ? Guid{} : InnerStruct, zeroId ? 1u : 0u, 1);
        AppendNode(bytes, FlagField, Wire(WireType::U32));
        AppendU32(bytes, 0);
        CHECK(OpenError(allocator, bytes.View()) == ErrorCode::CorruptData);
    }

    // 깊이 16은 받고 17은 거부한다.
    for (const uint32 depth : {MaxPackedRecordDepth, MaxPackedRecordDepth + 1}) {
        bytes.Clear();
        AppendCounts(bytes, 1, 1, depth);
        AppendStruct(bytes, ItemStruct, 1, 1);
        for (uint32 level = 1; level < depth; ++level) {
            AppendNode(bytes, InnerField, Wire(WireType::Record));
            AppendStruct(bytes, InnerStruct, 1, 1);
        }

        AppendNode(bytes, FlagField, Wire(WireType::U32));
        AppendU32(bytes, 0);
        CHECK(OpenError(allocator, bytes.View()) ==
              (depth == MaxPackedRecordDepth ? ErrorCode::None : ErrorCode::CorruptData));
    }
}

TEST(PackedRecords_HugeCountsFailWithoutAllocating) {
    SystemAllocator backing;
    test::NFailAllocator counting(backing);
    counting.DisableFailure();
    // 노드 수만 큰 머리는 남은 byte와 견주어 할당 전에 거부한다.
    Array<uint8> bytes = Smallest(backing);
    platform::MemorySet(bytes.Data() + 5, 0x0F, 2);
    CHECK(OpenError(counting, bytes.View()) == ErrorCode::CorruptData);
    CHECK(counting.Attempts() == 0);

    // 원소 수만 큰 머리는 한도 안이어도 값 크기가 맞지 않아 거부한다(원소 메모리는 잡지 않는다).
    bytes = Smallest(backing);
    platform::MemorySet(bytes.Data() + 1, 0xFF, 4);
    ArchiveLimits wide;
    wide.maxWork = NumericLimits<uint64>::Max();
    CHECK(OpenError(counting, bytes.View(), NumericLimits<uint32>::Max(), wide) ==
          ErrorCode::CorruptData);
    CHECK(OpenError(counting, bytes.View(), 1000) == ErrorCode::CapacityExceeded);

    // 원소 수만큼의 작업량을 먼저 청구한다.
    ArchiveLimits small;
    small.maxWork = 1000;
    bytes = Smallest(backing);
    platform::MemorySet(bytes.Data() + 2, 0x10, 1);
    CHECK(OpenError(counting, bytes.View(), 1u << 20, small) == ErrorCode::CapacityExceeded);
}

TEST(PackedRecords_CheckBoolsFindsOtherValues) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    REQUIRE(WriteItems(allocator, out));
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryAppend(out.View()));
    // 둘째 원소의 Bool만 2로 바꾼다. 값은 Open이 읽지 않는다.
    bytes[ItemHeaderBytes + ItemRowBytes] = 2;
    auto archive = ArchiveReader::Create(bytes.View());
    REQUIRE(archive);
    auto packed = PackedRecordsReader::Open(allocator, Move(archive.Value()), 2);
    REQUIRE(packed);
    CHECK(packed.Value().CheckBools().Error() == ErrorCode::CorruptData);
}

TEST(PackedRecordLayout_RejectsMisuse) {
    SystemAllocator allocator;
    PackedRecordLayout layout(allocator);
    CHECK(layout.AddLeaf(FlagField, WireType::U32).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.Finish().Error() == ErrorCode::InvalidArgument);
    CHECK(layout.Begin(Guid{}, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.Begin(ItemStruct, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.AddLeaf(FlagField, WireType::U32).Error() == ErrorCode::InvalidArgument);

    REQUIRE(layout.Begin(ItemStruct, 1));
    CHECK(layout.Finish().Error() == ErrorCode::InvalidArgument); // 자식이 없다
    CHECK(layout.EndStruct().Error() == ErrorCode::InvalidArgument);
    CHECK(layout.AddLeaf(Guid{}, WireType::U32).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.AddLeaf(FlagField, WireType::Guid).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.AddLeaf(FlagField, WireType::Record).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.BeginStruct(InnerField, Guid{}, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(layout.BeginStruct(InnerField, InnerStruct, 0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(layout.BeginStruct(InnerField, InnerStruct, 1));
    CHECK(layout.EndStruct().Error() == ErrorCode::InvalidArgument); // 자식이 없다
    REQUIRE(layout.AddLeaf(FlagField, WireType::U32));
    CHECK(layout.Finish().Error() == ErrorCode::InvalidArgument); // 안쪽이 열려 있다
    REQUIRE(layout.EndStruct());
    REQUIRE(layout.AddLeaf(InnerField, WireType::U32));
    CHECK(layout.Finish().Error() == ErrorCode::AlreadyExists);
    CHECK(!layout.IsFinished());

    // 노드 4,096개는 받고 하나 더는 거부한다.
    REQUIRE(layout.Begin(ItemStruct, 1));
    for (uint32 index = 0; index < MaxPackedRecordNodes; ++index) {
        REQUIRE(layout.AddLeaf(Guid{1, index + 1ull}, WireType::F64));
    }

    CHECK(layout.AddLeaf(FlagField, WireType::F64).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(layout.Finish());
    CHECK(layout.RowBytes() == 8 * MaxPackedRecordNodes);
    CHECK(layout.AddLeaf(FlagField, WireType::F64).Error() == ErrorCode::InvalidArgument);
}

TEST(PackedRecordsWriter_ChecksLimitsAndSize) {
    SystemAllocator allocator;
    PackedRecordLayout layout(allocator);
    ArchiveWriter out(allocator);
    CHECK(PackedRecordsWriter::Begin(out, layout, 1, 1, 1024).Error() ==
          ErrorCode::InvalidArgument); // 끝나지 않은 구성
    REQUIRE(BuildLayout(layout));
    CHECK(PackedRecordsWriter::Begin(out, layout, 0, 1, 1024).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PackedRecordsWriter::Begin(out, layout, 3, 2, 1024).Error() ==
          ErrorCode::CapacityExceeded);
    const usize exact = ItemHeaderBytes + 2 * ItemRowBytes;
    CHECK(PackedRecordsWriter::Begin(out, layout, 2, 2, exact - 1).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(out.ByteCount() == 0);

    auto packed = PackedRecordsWriter::Begin(out, layout, 2, 2, exact);
    REQUIRE(packed);
    REQUIRE(WriteRow(out, Items[0]));
    CHECK(packed.Value().End().Error() == ErrorCode::InvalidArgument);
    REQUIRE(WriteRow(out, Items[1]));
    CHECK(packed.Value().End());
    REQUIRE(out.WriteU8(0));
    CHECK(packed.Value().End().Error() == ErrorCode::InvalidArgument);
}

TEST(PackedRecords_AllocationFailuresLeaveNothingBehind) {
    SystemAllocator backing;
    ArchiveWriter source(backing);
    REQUIRE(WriteItems(backing, source));
    const uint64 baseline = backing.Stats().liveAllocations;
    test::NFailAllocator failing(backing);
    uint32 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt < 64 && !finished; ++attempt) {
        failing.FailOnAttempt(attempt);
        // 안에서 끝나 모든 지역 객체가 파괴된 뒤 누수를 본다.
        const ErrorCode error = [&]() noexcept {
            ArchiveWriter out(failing);
            if (auto written = WriteItems(failing, out); !written) {
                return written.Error();
            }

            auto archive = ArchiveReader::Create(source.View());
            if (!archive) {
                return archive.Error();
            }

            auto packed = PackedRecordsReader::Open(failing, Move(archive.Value()), 2);
            if (!packed) {
                return packed.Error();
            }

            ArchiveWriter expanded(failing);
            auto written = packed.Value().WriteItemRecord(1, expanded);
            return written ? ErrorCode::None : written.Error();
        }();
        finished = error == ErrorCode::None;
        failures += finished ? 0 : 1;
        CHECK(finished || error == ErrorCode::OutOfMemory);
        CHECK(backing.Stats().liveAllocations == baseline);
    }

    CHECK(finished);
    CHECK(failures > 4);
}

} // namespace packed_records_tests_file
