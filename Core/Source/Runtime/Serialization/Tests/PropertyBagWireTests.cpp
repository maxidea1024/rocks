#include <Core/Memory/SystemAllocator.h>
#include <Serialization/PropertyBagWire.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <Platform/Memory.h>

using namespace rocks;
namespace property_bag_wire_tests_file {

// 매개변수 묶음 값(WireType::PropertyBag = 19)의 필드 자리·원소 자리 형식, 손상 입력 거부와 cursor·
// 서술 목록 불변, 서술 수·값 크기 상한, writer 오용 시험이다(Docs/Design/ReflectionExtensions.ko.md
// 28.2절 — 리플렉션 B9n).
namespace {

constexpr Guid LayoutSchema{0x42, 1};
constexpr Guid SpeedMember{0x42, 2};
constexpr Guid SpeedId{0x42, 3};
constexpr Guid GradeId{0x42, 4};
constexpr Guid GradeEnum{0x42, 5};
constexpr uint8 FormatVersion = 1;

// 서술 하나의 byte 수다(Guid 16 + 이름 길이 8 + 이름 + 1 + Guid 16 + 1 + 1 + Guid 16).
constexpr usize DescBytes(usize nameBytes) noexcept {
    return 16 + 8 + nameBytes + 1 + 16 + 1 + 1 + 16;
}

void AppendU64(Array<uint8>& out, uint64 value) noexcept {
    for (int index = 0; index < 8; ++index) {
        static_cast<void>(out.TryPushBack(static_cast<uint8>(value >> (8 * index))));
    }
}

void AppendU32(Array<uint8>& out, uint32 value) noexcept {
    for (int index = 0; index < 4; ++index) {
        static_cast<void>(out.TryPushBack(static_cast<uint8>(value >> (8 * index))));
    }
}

void AppendGuid(Array<uint8>& out, Guid value) noexcept {
    AppendU64(out, value.high);
    AppendU64(out, value.low);
}

void AppendBytes(Array<uint8>& out, Span<const uint8> bytes) noexcept {
    static_cast<void>(out.TryAppend(bytes));
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || platform::MemoryEquals(left.Data(), right.Data(), left.Size()));
}

// 서술 두 개(Speed: 값 종류 10, Grade: 종류 15 + enum ID, Array 컨테이너, 키 종류 3 + 키 ID)다.
PropertyBagWireDesc SpeedDesc() noexcept {
    PropertyBagWireDesc desc;
    desc.id = SpeedId;
    desc.name = "Speed";
    desc.valueType = 10;
    return desc;
}

PropertyBagWireDesc GradeDesc() noexcept {
    PropertyBagWireDesc desc;
    desc.id = GradeId;
    desc.name = "Grade";
    desc.valueType = 15;
    desc.valueTypeId = GradeEnum;
    desc.container = 1;
    desc.keyType = 3;
    desc.keyTypeId = Guid{0x42, 6};
    return desc;
}

// 손으로 서술 하나를 붙인다.
void AppendDesc(Array<uint8>& out, const PropertyBagWireDesc& desc) noexcept {
    AppendGuid(out, desc.id);
    AppendU64(out, desc.name.ByteCount());
    AppendBytes(out, Span<const uint8>(reinterpret_cast<const uint8*>(desc.name.Data()),
                                       desc.name.ByteCount()));
    static_cast<void>(out.TryPushBack(desc.valueType));
    AppendGuid(out, desc.valueTypeId);
    static_cast<void>(out.TryPushBack(desc.container));
    static_cast<void>(out.TryPushBack(desc.keyType));
    AppendGuid(out, desc.keyTypeId);
}

// 묶음 배치 Record(F32 멤버 하나)다.
Result<Array<uint8>> BuildRecord(Allocator& allocator, uint32 version = 1) noexcept {
    ArchiveWriter payload(allocator);
    if (auto written = payload.WriteF32(2.5f); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    RecordBuilder builder(allocator, LayoutSchema, version);
    if (auto added = builder.AddField(SpeedMember, WireType::F32, payload.View()); !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return builder.Build();
}

// 필드 자리 내용(버전 + 서술 둘 + record)을 손으로 조립한다.
Array<uint8> HandContent(Allocator& allocator, Span<const uint8> record,
                         uint8 version = FormatVersion) noexcept {
    Array<uint8> bytes(allocator);
    static_cast<void>(bytes.TryPushBack(version));
    AppendU32(bytes, 2);
    AppendDesc(bytes, SpeedDesc());
    AppendDesc(bytes, GradeDesc());
    AppendBytes(bytes, record);
    return bytes;
}

bool SameDesc(const PropertyBagWireDesc& left, const PropertyBagWireDesc& right) noexcept {
    return left.id == right.id && left.name == right.name && left.valueType == right.valueType &&
           left.valueTypeId == right.valueTypeId && left.container == right.container &&
           left.keyType == right.keyType && left.keyTypeId == right.keyTypeId;
}

} // namespace

// writer가 쓴 필드·원소 자리 byte가 손 조립과 같고, 읽으면 버전·서술·Record schema가 그대로다.
// 서술 0개는 Record 없는 빈 묶음이다. descs가 null이면 서술을 모으지 않는다.
TEST(PropertyBagWire_FieldAndElementRoundTrip) {
    SystemAllocator allocator;
    auto record = BuildRecord(allocator, 3);
    REQUIRE(record);
    ArchiveWriter field(allocator);
    auto writer = PropertyBagWireWriter::Begin(field, false, FormatVersion, 2);
    REQUIRE(writer);
    REQUIRE(writer.Value().AddDesc(SpeedDesc()));
    REQUIRE(writer.Value().AddDesc(GradeDesc()));
    REQUIRE(field.WriteRaw(record.Value().View()));
    REQUIRE(writer.Value().End());
    auto hand = HandContent(allocator, record.Value().View());
    CHECK(SameBytes(field.View(), hand.View()));
    CHECK(field.ByteCount() == 1 + 4 + DescBytes(5) + DescBytes(5) + record.Value().Size());

    auto reader = ArchiveReader::Create(field.View());
    REQUIRE(reader);
    Array<PropertyBagWireDesc> descs(allocator);
    auto read = ReadPropertyBagField(reader.Value(), 4096, &descs);
    REQUIRE(read);
    CHECK(read.Value().version == FormatVersion && read.Value().descCount == 2);
    CHECK(!read.Value().IsEmpty());
    CHECK(read.Value().schema == LayoutSchema && read.Value().schemaVersion == 3);
    CHECK(SameBytes(read.Value().record, record.Value().View()));
    REQUIRE(descs.Size() == 2);
    CHECK(SameDesc(descs[0], SpeedDesc()) && SameDesc(descs[1], GradeDesc()));
    CHECK(reader.Value().AtEnd());

    // 서술을 모으지 않아도 형식은 같게 읽는다.
    auto again = ArchiveReader::Create(field.View());
    REQUIRE(again);
    auto unnamed = ReadPropertyBagField(again.Value(), 4096, nullptr);
    REQUIRE(unnamed);
    CHECK(unnamed.Value().descCount == 2 && again.Value().AtEnd());

    // 빈 묶음: 버전 + 서술 수 0, Record 없음.
    ArchiveWriter empty(allocator);
    auto emptyWriter = PropertyBagWireWriter::Begin(empty, false, FormatVersion, 0);
    REQUIRE(emptyWriter && emptyWriter.Value().End());
    const uint8 emptyBytes[] = {FormatVersion, 0, 0, 0, 0};
    CHECK(SameBytes(empty.View(), emptyBytes));
    auto emptyReader = ArchiveReader::Create(empty.View());
    REQUIRE(emptyReader);
    auto none = ReadPropertyBagField(emptyReader.Value(), 4096, &descs);
    REQUIRE(none);
    CHECK(none.Value().IsEmpty() && none.Value().record.Size() == 0 &&
          none.Value().schema == Guid{} && descs.Size() == 2);

    // 원소 자리: u64 길이 + 같은 내용(빈 묶음은 길이 5).
    ArchiveWriter elements(allocator);
    auto first = PropertyBagWireWriter::Begin(elements, true, FormatVersion, 2);
    REQUIRE(first && first.Value().AddDesc(SpeedDesc()) && first.Value().AddDesc(GradeDesc()));
    REQUIRE(elements.WriteRaw(record.Value().View()) && first.Value().End());
    auto second = PropertyBagWireWriter::Begin(elements, true, FormatVersion, 0);
    REQUIRE(second && second.Value().End());
    Array<uint8> handElements(allocator);
    AppendU64(handElements, hand.Size());
    AppendBytes(handElements, hand.View());
    AppendU64(handElements, 5);
    AppendBytes(handElements, emptyBytes);
    CHECK(SameBytes(elements.View(), handElements.View()));
    auto elementReader = ArchiveReader::Create(elements.View());
    REQUIRE(elementReader);
    Array<PropertyBagWireDesc> elementDescs(allocator);
    auto element = ReadPropertyBagElement(elementReader.Value(), 4096, &elementDescs);
    REQUIRE(element);
    CHECK(element.Value().schema == LayoutSchema && elementDescs.Size() == 2);
    CHECK(SameBytes(element.Value().record, record.Value().View()));
    auto emptyElement = ReadPropertyBagElement(elementReader.Value(), 4096, &elementDescs);
    REQUIRE(emptyElement);
    CHECK(emptyElement.Value().IsEmpty() && elementDescs.Size() == 2);
    CHECK(elementReader.Value().AtEnd());
}

// 손상 입력은 cursor를 호출 전 위치에 두고 서술 목록을 부르기 전 길이로 되돌린다: 모든 잘림은
// 실패(Record 앞이면 CorruptData), 서술 수 상한 초과는 CapacityExceeded, 서술 수에 비해 모자란
// byte·서술 0개 뒤 byte는 CorruptData, 서술 뒤 Record가 아닌 byte는 Record header 오류다. 형식
// 버전 byte의 뜻은 읽는 쪽이 본다(다른 버전도 형식은 읽는다).
TEST(PropertyBagWire_MalformedContentIsRejectedWithoutSideEffects) {
    SystemAllocator allocator;
    auto record = BuildRecord(allocator);
    REQUIRE(record);
    auto hand = HandContent(allocator, record.Value().View());
    const usize recordStart = hand.Size() - record.Value().Size();
    Array<PropertyBagWireDesc> descs(allocator);
    REQUIRE(descs.TryPushBack(SpeedDesc()));
    const auto expectFailure = [&](Span<const uint8> bytes, ErrorCode expected,
                                   uint32 maxDescs) noexcept {
        auto reader = ArchiveReader::Create(bytes);
        REQUIRE(reader);
        auto read = ReadPropertyBagField(reader.Value(), maxDescs, &descs);
        CHECK(!read);
        if (expected != ErrorCode::None) {
            CHECK(!read && read.Error() == expected);
        }

        CHECK(reader.Value().Position() == 0);
        CHECK(descs.Size() == 1);
    };

    for (usize cut = 0; cut < hand.Size(); ++cut) {
        const ErrorCode expected = cut < recordStart ? ErrorCode::CorruptData : ErrorCode::None;
        expectFailure(Span<const uint8>(hand.Data(), cut), expected, 4096);
    }

    expectFailure(hand.View(), ErrorCode::CapacityExceeded, 1);

    // 서술 수 1000(모자란 byte — 할당 전에 거부), 서술 0개 뒤 byte 하나.
    Array<uint8> huge(allocator);
    REQUIRE(huge.TryPushBack(FormatVersion));
    AppendU32(huge, 1000);
    AppendDesc(huge, SpeedDesc());
    expectFailure(huge.View(), ErrorCode::CorruptData, 4096);
    const uint8 trailingEmpty[] = {FormatVersion, 0, 0, 0, 0, 7};
    expectFailure(trailingEmpty, ErrorCode::CorruptData, 4096);

    // 서술 뒤 Record가 아닌 byte.
    const uint8 junk[] = {1, 2, 3, 4};
    auto notRecord = HandContent(allocator, junk);
    expectFailure(notRecord.View(), ErrorCode::None, 4096);

    // 다른 형식 버전 byte도 형식은 읽는다(뜻은 codec이 본다).
    auto otherVersion = HandContent(allocator, record.Value().View(), 9);
    auto versionReader = ArchiveReader::Create(otherVersion.View());
    REQUIRE(versionReader);
    auto versioned = ReadPropertyBagField(versionReader.Value(), 4096, nullptr);
    REQUIRE(versioned);
    CHECK(versioned.Value().version == 9);

    // 원소 자리: 길이 prefix 잘림, 남은 byte보다 큰 길이, 길이 안에서 끝나지 않는 내용,
    // maxValueBytes 초과.
    const uint8 shortPrefix[] = {1, 0, 0};
    auto shortReader = ArchiveReader::Create(shortPrefix);
    REQUIRE(shortReader);
    CHECK(ReadPropertyBagElement(shortReader.Value(), 4096, &descs).Error() ==
          ErrorCode::CorruptData);
    CHECK(shortReader.Value().Position() == 0);
    Array<uint8> overlong(allocator);
    AppendU64(overlong, hand.Size() + 1);
    AppendBytes(overlong, hand.View());
    auto overlongReader = ArchiveReader::Create(overlong.View());
    REQUIRE(overlongReader);
    CHECK(ReadPropertyBagElement(overlongReader.Value(), 4096, &descs).Error() ==
          ErrorCode::CorruptData);
    CHECK(overlongReader.Value().Position() == 0);
    Array<uint8> clipped(allocator);
    AppendU64(clipped, recordStart - 1);
    AppendBytes(clipped, hand.View());
    auto clippedReader = ArchiveReader::Create(clipped.View());
    REQUIRE(clippedReader);
    CHECK(ReadPropertyBagElement(clippedReader.Value(), 4096, &descs).Error() ==
          ErrorCode::CorruptData);
    CHECK(clippedReader.Value().Position() == 0 && descs.Size() == 1);
    Array<uint8> exact(allocator);
    AppendU64(exact, hand.Size());
    AppendBytes(exact, hand.View());
    ArchiveLimits small;
    small.maxValueBytes = hand.Size() - 1;
    auto limited = ArchiveReader::Create(exact.View(), small);
    REQUIRE(limited);
    CHECK(ReadPropertyBagElement(limited.Value(), 4096, &descs).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(limited.Value().Position() == 0 && descs.Size() == 1);
}

// writer 오용: Begin 수보다 많은 서술, 모자란 서술로 End, 서술 0개 뒤 byte, Record가 아닌 내용,
// 두 번 End, End 뒤 AddDesc는 InvalidArgument다.
TEST(PropertyBagWire_WriterRejectsMisuse) {
    SystemAllocator allocator;
    auto record = BuildRecord(allocator);
    REQUIRE(record);
    {
        ArchiveWriter out(allocator);
        auto writer = PropertyBagWireWriter::Begin(out, false, FormatVersion, 1);
        REQUIRE(writer && writer.Value().AddDesc(SpeedDesc()));
        CHECK(writer.Value().AddDesc(GradeDesc()).Error() == ErrorCode::InvalidArgument);
        REQUIRE(out.WriteRaw(record.Value().View()));
        REQUIRE(writer.Value().End());
        CHECK(writer.Value().End().Error() == ErrorCode::InvalidArgument);
        CHECK(writer.Value().AddDesc(SpeedDesc()).Error() == ErrorCode::InvalidArgument);
    }

    {
        ArchiveWriter out(allocator);
        auto writer = PropertyBagWireWriter::Begin(out, true, FormatVersion, 2);
        REQUIRE(writer && writer.Value().AddDesc(SpeedDesc()));
        REQUIRE(out.WriteRaw(record.Value().View()));
        CHECK(writer.Value().End().Error() == ErrorCode::InvalidArgument);
    }

    {
        ArchiveWriter out(allocator);
        auto writer = PropertyBagWireWriter::Begin(out, false, FormatVersion, 0);
        REQUIRE(writer && out.WriteU8(0));
        CHECK(writer.Value().End().Error() == ErrorCode::InvalidArgument);
    }

    {
        ArchiveWriter out(allocator);
        auto writer = PropertyBagWireWriter::Begin(out, false, FormatVersion, 1);
        REQUIRE(writer && writer.Value().AddDesc(SpeedDesc()));
        REQUIRE(out.WriteU32(0x01020304u));
        CHECK(writer.Value().End().Error() == ErrorCode::InvalidArgument);
    }

    {
        // 서술 사이에 다른 byte를 쓰면 다음 AddDesc가 거부한다.
        ArchiveWriter out(allocator);
        auto writer = PropertyBagWireWriter::Begin(out, false, FormatVersion, 2);
        REQUIRE(writer && writer.Value().AddDesc(SpeedDesc()) && out.WriteU8(0));
        CHECK(writer.Value().AddDesc(GradeDesc()).Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace property_bag_wire_tests_file
