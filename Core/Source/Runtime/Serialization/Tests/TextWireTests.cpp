#include <Core/Memory/SystemAllocator.h>
#include <Serialization/TextWire.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Platform/Memory.h>

using namespace rocks;
namespace text_wire_tests_file {

// Text 값(WireType::Text = 18)의 다섯 형태 형식, 손상 입력 거부와 cursor 불변, writer의 칸
// 검사·실패 시 byte 불변·자기 View 원문 시험이다(Docs/Design/ReflectionExtensions.ko.md 1.2·13절 —
// 리플렉션 B9a3).
namespace {

void AppendU64(Array<uint8>& out, uint64 value) noexcept {
    for (int index = 0; index < 8; ++index) {
        static_cast<void>(out.TryPushBack(static_cast<uint8>(value >> (8 * index))));
    }
}

void AppendBytes(Array<uint8>& out, Span<const uint8> bytes) noexcept {
    static_cast<void>(out.TryAppend(bytes));
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || platform::MemoryEquals(left.Data(), right.Data(), left.Size()));
}

} // namespace

TEST(TextWire_FormsMatchGoldenAndRoundTrip) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    TextWireValue invariant;
    invariant.form = TextWireForm::Invariant;
    invariant.source = "ab";
    TextWireValue localized;
    localized.form = TextWireForm::Localized;
    localized.textId = Guid{0x0102030405060708ull, 0x1112131415161718ull};
    localized.sourceRevision = 3;
    localized.source = "c";
    REQUIRE(WriteTextWire(out, TextWireValue{}));
    REQUIRE(WriteTextWire(out, invariant));
    REQUIRE(WriteTextWire(out, localized));
    const uint8 golden[] = {
        0,                                                            // Empty
        1,    2,    0,    0,    0,    0,    0,    0,    0,  'a', 'b', // Invariant "ab"
        2,    8,    7,    6,    5,    4,    3,    2,    1,            // Localized textId high
        0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11,               // textId low
        3,    0,    0,    0,    0,    0,    0,    0,                  // sourceRevision
        1,    0,    0,    0,    0,    0,    0,    0,    'c'};         // fallback "c"
    CHECK(SameBytes(out.View(), golden));

    // writer 출력이 아닌 golden을 읽는다.
    auto reader = ArchiveReader::Create(golden);
    REQUIRE(reader);
    auto empty = ReadTextWire(reader.Value());
    REQUIRE(empty);
    CHECK(empty.Value().form == TextWireForm::Empty && empty.Value().source.ByteCount() == 0 &&
          empty.Value().textId == Guid{} && empty.Value().sourceRevision == 0);
    auto first = ReadTextWire(reader.Value());
    REQUIRE(first);
    CHECK(first.Value().form == TextWireForm::Invariant &&
          first.Value().source == StringView("ab") && first.Value().textId == Guid{});
    auto second = ReadTextWire(reader.Value());
    REQUIRE(second);
    CHECK(second.Value().form == TextWireForm::Localized &&
          second.Value().textId == localized.textId && second.Value().sourceRevision == 3 &&
          second.Value().source == StringView("c"));
    CHECK(reader.Value().AtEnd());

    // 빈 Invariant 원문도 형태 1이다(비어 있음과 다른 값).
    ArchiveWriter blank(allocator);
    TextWireValue blankInvariant;
    blankInvariant.form = TextWireForm::Invariant;
    REQUIRE(WriteTextWire(blank, blankInvariant));
    const uint8 blankGolden[] = {1, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(SameBytes(blank.View(), blankGolden));
}

TEST(TextWire_MalformedFormsAreRejectedWithoutMovingCursor) {
    SystemAllocator allocator;
    // 없는 형태 byte와 빈 조합 이력(형태 4)은 CorruptData다.
    const uint8 badForms[] = {4, 5, 255};
    for (uint8 form : badForms) {
        const uint8 bytes[] = {form, 0, 0, 0, 0, 0, 0, 0, 0};
        auto reader = ArchiveReader::Create(bytes);
        REQUIRE(reader);
        CHECK(ReadTextWire(reader.Value()).Error() == ErrorCode::CorruptData);
        CHECK(reader.Value().Position() == 0);
    }

    // 빈 입력, 잘린 Invariant 원문, 잘못된 UTF-8.
    auto none = ArchiveReader::Create(Span<const uint8>());
    REQUIRE(none);
    CHECK(ReadTextWire(none.Value()).Error() == ErrorCode::CorruptData);
    const uint8 truncated[] = {1, 3, 0, 0, 0, 0, 0, 0, 0, 'a', 'b'};
    auto truncatedReader = ArchiveReader::Create(truncated);
    REQUIRE(truncatedReader);
    CHECK(ReadTextWire(truncatedReader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(truncatedReader.Value().Position() == 0);
    const uint8 badUtf8[] = {1, 2, 0, 0, 0, 0, 0, 0, 0, 0xc3, 0x28};
    auto utf8Reader = ArchiveReader::Create(badUtf8);
    REQUIRE(utf8Reader);
    CHECK(ReadTextWire(utf8Reader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(utf8Reader.Value().Position() == 0);

    // Localized: textId 0, sourceRevision 0, 각 칸의 잘림은 InvalidArgument이고 cursor는 그대로다.
    Array<uint8> localized(allocator);
    REQUIRE(localized.TryPushBack(2));
    AppendU64(localized, 1);
    AppendU64(localized, 2);
    AppendU64(localized, 5);
    AppendU64(localized, 1);
    REQUIRE(localized.TryPushBack('z'));
    auto valid = ArchiveReader::Create(localized.View());
    REQUIRE(valid);
    CHECK(ReadTextWire(valid.Value()));
    for (usize length = 1; length < localized.Size(); ++length) {
        auto reader = ArchiveReader::Create(Span<const uint8>(localized.Data(), length));
        REQUIRE(reader);
        CHECK(ReadTextWire(reader.Value()).Error() == ErrorCode::CorruptData);
        CHECK(reader.Value().Position() == 0);
    }

    Array<uint8> zeroId(allocator);
    AppendBytes(zeroId, localized.View());
    for (usize index = 1; index < 17; ++index) {
        zeroId[index] = 0;
    }

    auto zeroIdReader = ArchiveReader::Create(zeroId.View());
    REQUIRE(zeroIdReader);
    CHECK(ReadTextWire(zeroIdReader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(zeroIdReader.Value().Position() == 0);
    Array<uint8> zeroRevision(allocator);
    AppendBytes(zeroRevision, localized.View());
    zeroRevision[17] = 0;
    auto zeroRevisionReader = ArchiveReader::Create(zeroRevision.View());
    REQUIRE(zeroRevisionReader);
    CHECK(ReadTextWire(zeroRevisionReader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(zeroRevisionReader.Value().Position() == 0);

    // 원문 길이가 maxValueBytes를 넘으면 CapacityExceeded다.
    const uint8 longSource[] = {1, 4, 0, 0, 0, 0, 0, 0, 0, 'a', 'b', 'c', 'd'};
    ArchiveLimits small;
    small.maxValueBytes = 3;
    auto limited = ArchiveReader::Create(longSource, small);
    REQUIRE(limited);
    CHECK(ReadTextWire(limited.Value()).Error() == ErrorCode::CapacityExceeded);
    CHECK(limited.Value().Position() == 0);
}

TEST(TextWire_WriterRejectsInconsistentValuesWithoutPartialBytes) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    REQUIRE(out.WriteU32(0xfeedfaceu));
    TextWireValue emptyWithSource;
    emptyWithSource.source = "x";
    TextWireValue emptyWithId;
    emptyWithId.textId = Guid{1, 1};
    TextWireValue invariantWithRevision;
    invariantWithRevision.form = TextWireForm::Invariant;
    invariantWithRevision.sourceRevision = 1;
    TextWireValue localizedWithoutId;
    localizedWithoutId.form = TextWireForm::Localized;
    localizedWithoutId.sourceRevision = 1;
    TextWireValue localizedWithoutRevision;
    localizedWithoutRevision.form = TextWireForm::Localized;
    localizedWithoutRevision.textId = Guid{1, 1};
    TextWireValue unknownForm;
    unknownForm.form = static_cast<TextWireForm>(3);
    const TextWireValue* rejected[] = {&emptyWithSource,          &emptyWithId,
                                       &invariantWithRevision,    &localizedWithoutId,
                                       &localizedWithoutRevision, &unknownForm};
    for (const TextWireValue* value : rejected) {
        CHECK(WriteTextWire(out, *value).Error() == ErrorCode::InvalidArgument);
        CHECK(out.ByteCount() == 4);
    }

    // 잘못된 UTF-8 원문은 InvalidArgument이고 out은 호출 전 그대로다(형태 byte도 남지 않는다).
    const char malformed[] = {static_cast<char>(0xc3), static_cast<char>(0x28)};
    TextWireValue badSource;
    badSource.form = TextWireForm::Localized;
    badSource.textId = Guid{2, 3};
    badSource.sourceRevision = 4;
    badSource.source = StringView(malformed, 2);
    CHECK(WriteTextWire(out, badSource).Error() == ErrorCode::InvalidArgument);
    CHECK(out.ByteCount() == 4);

    // 크기 한도: 전체가 maxTotalBytes를 넘으면 CapacityExceeded이고 형태 byte도 남지 않는다.
    ArchiveLimits small;
    small.maxTotalBytes = 20;
    ArchiveWriter limited(allocator, small);
    TextWireValue longText;
    longText.form = TextWireForm::Invariant;
    longText.source = "0123456789abc";
    CHECK(WriteTextWire(limited, longText).Error() == ErrorCode::CapacityExceeded);
    CHECK(limited.ByteCount() == 0);

    // 할당 실패의 모든 지점에서 out은 호출 전 byte 그대로이고, 다시 쓰면 같은 byte가 나온다.
    SystemAllocator backing;
    TextWireValue localized;
    localized.form = TextWireForm::Localized;
    localized.textId = Guid{7, 8};
    localized.sourceRevision = 9;
    localized.source = "longer fallback source text";
    ArchiveWriter reference(backing);
    REQUIRE(WriteTextWire(reference, localized));
    for (uint64 attempt = 1; attempt < 16; ++attempt) {
        test::NFailAllocator failing(backing);
        ArchiveWriter writer(failing);
        failing.FailOnAttempt(attempt);
        const auto written = WriteTextWire(writer, localized);
        if (!written) {
            CHECK(written.Error() == ErrorCode::OutOfMemory);
            CHECK(writer.ByteCount() == 0);
            failing.DisableFailure();
            REQUIRE(WriteTextWire(writer, localized));
        }

        CHECK(SameBytes(writer.View(), reference.View()));
    }
}

// 형태 3 CodeLiteral(코드 문구 참조 — Docs/Design/Localization 4.9절): String 키 + String 원문이다.
// textId·revision은 저장하지 않는다. 키는 비어 있지 않고 TextWireMaxKeyBytes 이하다.
TEST(TextWire_CodeLiteralRoundTripsAndRejectsBadKeys) {
    SystemAllocator allocator;
    ArchiveWriter out(allocator);
    TextWireValue code;
    code.form = TextWireForm::CodeLiteral;
    code.key = "A.B";
    code.source = "x";
    REQUIRE(WriteTextWire(out, code));
    const uint8 golden[] = {3, 3, 0, 0, 0, 0, 0, 0, 0,  'A', '.', 'B', // key "A.B"
                            1, 0, 0, 0, 0, 0, 0, 0, 'x'};              // source "x"
    CHECK(SameBytes(out.View(), golden));
    auto reader = ArchiveReader::Create(golden);
    REQUIRE(reader);
    auto read = ReadTextWire(reader.Value());
    REQUIRE(read);
    CHECK(read.Value().form == TextWireForm::CodeLiteral && read.Value().key == StringView("A.B") &&
          read.Value().source == StringView("x") && read.Value().textId == Guid{} &&
          read.Value().sourceRevision == 0);
    CHECK(reader.Value().Position() == sizeof(golden));

    // 잘림·빈 키·긴 키는 CorruptData이고 cursor는 그대로다.
    for (usize length = 1; length < sizeof(golden); ++length) {
        auto cut = ArchiveReader::Create(Span<const uint8>(golden, length));
        REQUIRE(cut);
        CHECK(ReadTextWire(cut.Value()).Error() == ErrorCode::CorruptData);
        CHECK(cut.Value().Position() == 0);
    }

    const uint8 emptyKey[] = {3, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 'x'};
    auto emptyReader = ArchiveReader::Create(emptyKey);
    REQUIRE(emptyReader);
    CHECK(ReadTextWire(emptyReader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(emptyReader.Value().Position() == 0);
    Array<uint8> longKey(allocator);
    REQUIRE(longKey.TryPushBack(3));
    AppendU64(longKey, TextWireMaxKeyBytes + 1);
    for (usize index = 0; index <= TextWireMaxKeyBytes; ++index) {
        REQUIRE(longKey.TryPushBack('K'));
    }

    AppendU64(longKey, 0);
    auto longReader = ArchiveReader::Create(longKey.View());
    REQUIRE(longReader);
    CHECK(ReadTextWire(longReader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(longReader.Value().Position() == 0);

    // writer는 형태에 맞지 않는 칸을 거부하고 byte를 남기지 않는다.
    ArchiveWriter rejected(allocator);
    TextWireValue withId = code;
    withId.textId = Guid{1, 2};
    TextWireValue withRevision = code;
    withRevision.sourceRevision = 1;
    TextWireValue noKey = code;
    noKey.key = StringView();
    TextWireValue badUtf8Key = code;
    badUtf8Key.key = StringView("\xFF", 1);
    char tooLong[TextWireMaxKeyBytes + 1];
    for (char& value : tooLong) {
        value = 'K';
    }

    TextWireValue tooLongKey = code;
    tooLongKey.key = StringView(tooLong, sizeof(tooLong));
    TextWireValue localizedWithKey;
    localizedWithKey.form = TextWireForm::Localized;
    localizedWithKey.textId = Guid{1, 2};
    localizedWithKey.sourceRevision = 1;
    localizedWithKey.key = "A.B";
    TextWireValue invariantWithKey;
    invariantWithKey.form = TextWireForm::Invariant;
    invariantWithKey.key = "A.B";
    TextWireValue emptyWithKey;
    emptyWithKey.key = "A.B";
    const TextWireValue* inconsistent[] = {&withId,           &withRevision, &noKey,
                                           &badUtf8Key,       &tooLongKey,   &localizedWithKey,
                                           &invariantWithKey, &emptyWithKey};
    for (const TextWireValue* value : inconsistent) {
        CHECK(WriteTextWire(rejected, *value).Error() == ErrorCode::InvalidArgument);
        CHECK(rejected.View().Size() == 0);
    }

    // 최대 길이 키는 받는다.
    TextWireValue longest = code;
    longest.key = StringView(tooLong, TextWireMaxKeyBytes);
    CHECK(WriteTextWire(rejected, longest));

    // 읽을 때 키의 잘못된 UTF-8은 reader가 거부한다.
    const uint8 badKey[] = {3, 1, 0, 0, 0, 0, 0, 0, 0, 0xFF, 1, 0, 0, 0, 0, 0, 0, 0, 'x'};
    auto badKeyReader = ArchiveReader::Create(badKey);
    REQUIRE(badKeyReader);
    CHECK(ReadTextWire(badKeyReader.Value()).Error() == ErrorCode::CorruptData);
    CHECK(badKeyReader.Value().Position() == 0);

    // 키와 원문이 writer 자신의 버퍼를 가리켜도 된다(키는 prefix로 먼저 복사한다).
    ArchiveWriter self(allocator);
    REQUIRE(self.WriteU32(0));
    REQUIRE(self.WriteString("K.Ey"));
    const Span<const uint8> bytes = self.View();
    const StringView aliased(reinterpret_cast<const char*>(bytes.Data()) + 4 + 8, 4);
    TextWireValue alias;
    alias.form = TextWireForm::CodeLiteral;
    alias.key = aliased;
    alias.source = aliased;
    REQUIRE(WriteTextWire(self, alias));
    auto aliasReader = ArchiveReader::Create(self.View());
    REQUIRE(aliasReader);
    REQUIRE(aliasReader.Value().ReadU32());
    REQUIRE(aliasReader.Value().ReadStringView());
    auto aliasRead = ReadTextWire(aliasReader.Value());
    REQUIRE(aliasRead);
    CHECK(aliasRead.Value().key == StringView("K.Ey") &&
          aliasRead.Value().source == StringView("K.Ey"));
}

// 조합 이력(형태 4)은 길이 붙은 byte 덩어리다: 이 계층은 안을 보지 않고 이력 없는 값과 다른 칸이
// 섞인 값을 거부한다.
TEST(TextWire_ComposedCarriesOpaqueHistory) {
    SystemAllocator allocator;
    const uint8 history[] = {5, 0xFF, 0};
    TextWireValue composed;
    composed.form = TextWireForm::Composed;
    composed.history = history;
    ArchiveWriter out(allocator);
    REQUIRE(WriteTextWire(out, composed));
    const uint8 golden[] = {4, 3, 0, 0, 0, 0, 0, 0, 0, 5, 0xFF, 0};
    CHECK(SameBytes(out.View(), golden));

    auto reader = ArchiveReader::Create(golden);
    REQUIRE(reader);
    auto read = ReadTextWire(reader.Value());
    REQUIRE(read);
    CHECK(read.Value().form == TextWireForm::Composed && read.Value().source.IsEmpty() &&
          read.Value().key.IsEmpty() && read.Value().textId == Guid{} &&
          read.Value().sourceRevision == 0);
    CHECK(SameBytes(read.Value().history, history));
    CHECK(reader.Value().AtEnd());

    // 잘린 이력과 값 한도다.
    for (usize size = 1; size < sizeof(golden); ++size) {
        auto cut = ArchiveReader::Create(Span<const uint8>(golden, size));
        REQUIRE(cut);
        CHECK(ReadTextWire(cut.Value()).Error() == ErrorCode::CorruptData);
        CHECK(cut.Value().Position() == 0);
    }

    ArchiveLimits limits;
    limits.maxValueBytes = 2;
    auto limited = ArchiveReader::Create(golden, limits);
    REQUIRE(limited);
    CHECK(ReadTextWire(limited.Value()).Error() == ErrorCode::CapacityExceeded);
    CHECK(limited.Value().Position() == 0);

    const usize before = out.View().Size();
    const auto refused = [&](const TextWireValue& value) noexcept {
        return WriteTextWire(out, value).Error() == ErrorCode::InvalidArgument &&
               out.View().Size() == before;
    };
    TextWireValue noHistory = composed;
    noHistory.history = {};
    TextWireValue withSource = composed;
    withSource.source = "x";
    TextWireValue withKey = composed;
    withKey.key = "K";
    TextWireValue withId = composed;
    withId.textId = Guid{1, 2};
    TextWireValue invariantWithHistory;
    invariantWithHistory.form = TextWireForm::Invariant;
    invariantWithHistory.history = history;
    TextWireValue emptyWithHistory;
    emptyWithHistory.history = history;
    CHECK(refused(noHistory) && refused(withSource) && refused(withKey) && refused(withId) &&
          refused(invariantWithHistory) && refused(emptyWithHistory));
}

TEST(TextWire_SourceMayAliasTheWriterBuffer) {
    // ArchiveWriter의 Write*처럼 원문이 out 자신의 View를 가리켜도 된다: 형태 byte·고정 칸·원문을
    // 한 번에 붙이므로 성장이 옛 버퍼를 해제한 뒤 원문을 읽지 않는다.
    SystemAllocator allocator;
    const char text[] = "0123456789abcdef";
    const TextWireForm forms[] = {TextWireForm::Invariant, TextWireForm::Localized};
    for (TextWireForm form : forms) {
        ArchiveWriter out(allocator);
        REQUIRE(out.Reserve(16));
        REQUIRE(out.WriteRaw(Span<const uint8>(reinterpret_cast<const uint8*>(text), 16)));
        REQUIRE(out.View().Data() != nullptr);
        TextWireValue value;
        value.form = form;
        value.source = StringView(reinterpret_cast<const char*>(out.View().Data()), 16);
        if (form == TextWireForm::Localized) {
            value.textId = Guid{3, 4};
            value.sourceRevision = 5;
        }

        REQUIRE(WriteTextWire(out, value)); // 용량 16이 꽉 차 있어 쓰기마다 성장한다
        auto reader = ArchiveReader::Create(out.View());
        REQUIRE(reader);
        REQUIRE(reader.Value().ReadRaw(16));
        auto read = ReadTextWire(reader.Value());
        REQUIRE(read);
        CHECK(read.Value().form == form);
        CHECK(read.Value().source == StringView(text, 16));
        CHECK(reader.Value().AtEnd());
    }

    // 자기 View의 부분 범위(가운데 4 byte)도 같다.
    ArchiveWriter partial(allocator);
    REQUIRE(partial.Reserve(8));
    REQUIRE(partial.WriteRaw(Span<const uint8>(reinterpret_cast<const uint8*>(text), 8)));
    TextWireValue middle;
    middle.form = TextWireForm::Invariant;
    middle.source = StringView(reinterpret_cast<const char*>(partial.View().Data()) + 2, 4);
    REQUIRE(WriteTextWire(partial, middle));
    auto reader = ArchiveReader::Create(
        Span<const uint8>(partial.View().Data() + 8, partial.ByteCount() - 8));
    REQUIRE(reader);
    auto read = ReadTextWire(reader.Value());
    CHECK(read && read.Value().source == StringView("2345"));
}
} // namespace text_wire_tests_file
