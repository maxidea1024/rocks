#include "ManifestTestSupport.h"

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <TestSupport/Test.h>

// 매니페스트 v10 문구 테이블 시험이다(Docs/Design/Localization 7.6절 "LZ5b2c3 구현 규칙"): 왕복과
// 쓰기 결정성, 옛 형식 거부, 칸 규칙마다의 칸·행, 개수 칸 묶음, 마지막 행의 모든 잘림 위치, 언어로
// 찾기, 경로와 파일 대조.
using namespace rocks;

namespace manifest_text_tests_file {

using namespace rocks::asset_test;

namespace {

using F = CookedManifestField;
constexpr uint64 Head = CookedManifestNoEntry;

// en·ko·pt-BR 세 행의 매니페스트다.
bool MakeTextBase(CookedManifest& manifest) noexcept {
    FillManifestHeader(manifest);
    return AddText(manifest, "en", 100, 1) && AddText(manifest, "ko", 200, 2) &&
           AddText(manifest, "pt-BR", 300, 3);
}

struct TextViolation {
    const char* name;
    bool (*mutate)(CookedManifest& manifest) noexcept;
    CookedManifestField field;
    uint64 detail;
};

constexpr TextViolation TextViolations[] = {
    {"an empty culture",
     [](CookedManifest& manifest) noexcept {
         manifest.texts[1].culture.Clear();
         return true;
     },
     F::TextCulture, 1},
    {"a culture that is not normalized",
     [](CookedManifest& manifest) noexcept {
         return manifest.texts[2].culture.TryAssign("pt_br").IsOk();
     },
     F::TextCulture, 2},
    {"the source culture in capitals",
     [](CookedManifest& manifest) noexcept {
         return manifest.texts[0].culture.TryAssign("EN").IsOk();
     },
     F::TextCulture, 0},
    {"a pseudo culture",
     [](CookedManifest& manifest) noexcept {
         return manifest.texts[1].culture.TryAssign("en-XA").IsOk();
     },
     F::TextCulture, 1},
    {"a path instead of a culture",
     [](CookedManifest& manifest) noexcept {
         return manifest.texts[1].culture.TryAssign("../ko").IsOk();
     },
     F::TextCulture, 1},
    {"no bytes",
     [](CookedManifest& manifest) noexcept {
         manifest.texts[0].bytes = 0;
         return true;
     },
     F::TextBytes, 0},
    {"too many bytes",
     [](CookedManifest& manifest) noexcept {
         manifest.texts[2].bytes = CookedTextMaxBytes + 1;
         return true;
     },
     F::TextBytes, 2},
    {"the same culture twice",
     [](CookedManifest& manifest) noexcept {
         return manifest.texts[1].culture.TryAssign("en").IsOk();
     },
     F::TextOrder, 1},
    {"cultures out of order",
     [](CookedManifest& manifest) noexcept {
         return manifest.texts[1].culture.TryAssign("ru").IsOk();
     },
     F::TextOrder, 2},
};

} // namespace

// 빈 테이블과 행 셋이 같은 모델로 돌아오고 쓰기가 결정적이다. 크기 상한 값은 맞는 값이다. 형식 9
// 파일(문구 테이블 없는 배치)은 UnsupportedVersion이다.
TEST(CookedManifest_TextsRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    CookedManifest empty(allocator);
    FillManifestHeader(empty);
    Array<uint8> emptyBytes(allocator);
    REQUIRE(WriteCookedManifest(allocator, empty, emptyBytes));
    auto emptyRead = ReadCookedManifest(allocator, emptyBytes.View());
    REQUIRE(emptyRead);
    CHECK(emptyRead.Value().texts.IsEmpty() && emptyRead.Value().FindText("en") == nullptr);

    CookedManifest manifest(allocator);
    REQUIRE(MakeTextBase(manifest));
    manifest.texts[2].bytes = CookedTextMaxBytes;
    Array<uint8> bytes(allocator);
    REQUIRE(WriteCookedManifest(allocator, manifest, bytes));
    const Array<uint8> encoded = EncodeManifest(allocator, manifest);
    CHECK(SameBytes(encoded.View(), bytes.View()));
    auto read = ReadCookedManifest(allocator, bytes.View());
    REQUIRE(read);
    const Array<CookedManifestText>& rows = read.Value().texts;
    REQUIRE(rows.Size() == 3);
    CHECK(rows[0].culture.View() == StringView("en") && rows[0].bytes == 100 &&
          rows[0].hash == ManifestDigestOf(1));
    CHECK(rows[1].culture.View() == StringView("ko") && rows[1].bytes == 200 &&
          rows[1].hash == ManifestDigestOf(2));
    CHECK(rows[2].culture.View() == StringView("pt-BR") && rows[2].bytes == CookedTextMaxBytes &&
          rows[2].hash == ManifestDigestOf(3));

    ManifestRaw older;
    older.formatVersion = CookedManifestFormatVersion - 1;
    older.omitTextTable = true;
    AssetDiagnostic failure;
    auto old =
        ReadCookedManifest(allocator, EncodeManifest(allocator, manifest, older).View(), &failure);
    CHECK(!old && old.Error() == ErrorCode::Unsupported &&
          failure.code == AssetDiagnosticCode::UnsupportedVersion);
}

// 규칙 위반마다 검증과 쓰기는 InvalidArgument, 읽기는 CorruptData이고 칸·행이 같다. 개수 칸이
// 상한이나 남은 byte를 넘으면, 또는 지금 형식인데 테이블이 없으면 TextCount다.
TEST(CookedManifest_TextRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    for (const TextViolation& violation : TextViolations) {
        CookedManifest manifest(allocator);
        REQUIRE(MakeTextBase(manifest));
        REQUIRE(violation.mutate(manifest));
        AssetDiagnostic validated;
        CHECK(!ValidateCookedManifest(manifest, allocator, &validated));
        Array<uint8> out(allocator);
        AssetDiagnostic written;
        CHECK(WriteCookedManifest(allocator, manifest, out, &written).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(out.IsEmpty());
        AssetDiagnostic read;
        CHECK(!ReadCookedManifest(allocator, EncodeManifest(allocator, manifest).View(), &read));
        if (!ModelCorruptAt(validated, violation.field, violation.detail) ||
            !ModelCorruptAt(written, violation.field, violation.detail) ||
            !CorruptAt(read, violation.field, violation.detail)) {
            test::RecordFailure(violation.name, __FILE__, __LINE__);
        }
    }

    CookedManifest manifest(allocator);
    REQUIRE(MakeTextBase(manifest));
    auto countRefused = [&](const ManifestRaw& raw) {
        AssetDiagnostic failure;
        return !ReadCookedManifest(allocator, EncodeManifest(allocator, manifest, raw).View(),
                                   &failure) &&
               CorruptAt(failure, F::TextCount, Head);
    };
    ManifestRaw over;
    over.overrideTextCount = true;
    over.textCount = CookedManifestMaxTexts + 1;
    CHECK(countRefused(over));
    ManifestRaw more;
    more.overrideTextCount = true;
    more.textCount = 4;
    CHECK(countRefused(more));
    ManifestRaw missing;
    missing.omitTextTable = true;
    CHECK(countRefused(missing));

    // 행이 상한보다 하나 많은 모델은 검증과 쓰기가 거부한다(행 규칙보다 개수를 먼저 본다).
    CookedManifest crowded(allocator);
    FillManifestHeader(crowded);
    for (uint32 index = 0; index <= CookedManifestMaxTexts; ++index) {
        REQUIRE(AddText(crowded, "ko", 1, 1));
    }

    AssetDiagnostic crowdedFailure;
    CHECK(!ValidateCookedManifest(crowded, allocator, &crowdedFailure) &&
          ModelCorruptAt(crowdedFailure, F::TextCount, Head));
    Array<uint8> crowdedOut(allocator);
    CHECK(WriteCookedManifest(allocator, crowded, crowdedOut, &crowdedFailure).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(crowdedOut.IsEmpty() && ModelCorruptAt(crowdedFailure, F::TextCount, Head));

    // 개수 칸보다 행이 많으면 남은 byte가 있는 파일이다.
    ManifestRaw fewer;
    fewer.overrideTextCount = true;
    fewer.textCount = 2;
    AssetDiagnostic failure;
    CHECK(!ReadCookedManifest(allocator, EncodeManifest(allocator, manifest, fewer).View(),
                              &failure) &&
          CorruptAt(failure, F::File, Head));
}

// 마지막 행 안 모든 위치로 자르고 CRC를 다시 맞추면 자른 위치가 속한 칸이다. 첫 행의 culture를
// 길게(검증하지 않는 인코더) 해 개수 칸의 남은 byte 묶음을 넘긴다.
TEST(CookedManifest_TextTruncation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    constexpr usize LongCultureBytes = 64;
    String longCulture(allocator);
    for (usize index = 0; index < LongCultureBytes; ++index) {
        REQUIRE(longCulture.TryAppend("a"));
    }

    CookedManifest manifest(allocator);
    FillManifestHeader(manifest);
    REQUIRE(AddText(manifest, longCulture.View(), 1, 1) && AddText(manifest, "ko", 2, 2));
    const Array<uint8> valid = EncodeManifest(allocator, manifest);
    struct Range {
        CookedManifestField field;
        usize bytes;
    };
    constexpr Range Ranges[] = {
        {F::TextCulture, sizeof(uint64) + 2},
        {F::TextBytes, sizeof(uint64)},
        {F::TextHash, ContentHash::Bytes},
    };
    usize total = 0;
    for (const Range& range : Ranges) {
        total += range.bytes;
    }

    usize at = valid.Size() - sizeof(uint32) - total;
    for (const Range& range : Ranges) {
        for (usize end = at; end < at + range.bytes; ++end) {
            Array<uint8> cut(allocator);
            REQUIRE(cut.TryAppend(valid.View().Slice(0, end + sizeof(uint32))));
            FixManifestCrc(cut);
            AssetDiagnostic failure;
            CHECK(!ReadCookedManifest(allocator, cut.View(), &failure) &&
                  CorruptAt(failure, range.field, 1));
        }

        at += range.bytes;
    }
}

// 언어로 찾기(앞·사이·뒤의 없는 언어는 null — 사슬은 보지 않는다), 내용 주소 경로와 그 칸 규칙,
// 파일 대조(크기 먼저, 그다음 해시)다.
TEST(CookedManifest_TextPathAndFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    CookedManifest manifest(allocator);
    REQUIRE(MakeTextBase(manifest));
    CHECK(manifest.FindText("en") == &manifest.texts[0]);
    CHECK(manifest.FindText("ko") == &manifest.texts[1]);
    CHECK(manifest.FindText("pt-BR") == &manifest.texts[2]);
    for (const StringView missing : {StringView(""), StringView("de"), StringView("fr"),
                                     StringView("ko-KR"), StringView("pt"), StringView("zh")}) {
        CHECK(manifest.FindText(missing) == nullptr);
    }

    const uint8 file[] = {1, 2, 3, 4};
    CookedManifestText row(allocator);
    REQUIRE(row.culture.TryAssign("ko"));
    row.bytes = sizeof(file);
    row.hash = ContentHasher::Hash(Span<const uint8>(file));
    char hex[ContentHash::HexBytes + 1];
    row.hash.ToHex(hex);
    StringBuilder<128> expected(allocator);
    REQUIRE(expected.TryAppendFormat("root/Localization/ko-{}.textcat", StringView(hex, 16)));
    StringBuilder<128> path(allocator);
    REQUIRE(path.TryAppend("root/"));
    REQUIRE(AppendCookedTextPath(path, row));
    CHECK(path.View() == expected.View());
    for (const StringView bad : {StringView(""), StringView("KO"), StringView("../ko"),
                                 StringView("en-XA"), StringView("not a tag")}) {
        REQUIRE(row.culture.TryAssign(bad));
        StringBuilder<128> out(allocator);
        CHECK(AppendCookedTextPath(out, row).Error() == ErrorCode::InvalidArgument);
        CHECK(out.View().IsEmpty());
    }

    REQUIRE(row.culture.TryAssign("ko"));
    AssetDiagnostic failure;
    CHECK(CheckCookedTextFile(row, file, &failure) && CheckCookedTextFile(row, file, nullptr));
    CHECK(CheckCookedTextFile(row, Span<const uint8>(file, 3), &failure).Error() ==
          ErrorCode::CorruptData);
    CHECK(CorruptAt(failure, F::TextBytes, Head));
    const uint8 changed[] = {1, 2, 3, 5};
    CHECK(CheckCookedTextFile(row, changed, &failure).Error() == ErrorCode::CorruptData);
    CHECK(CorruptAt(failure, F::TextHash, Head));
}

} // namespace manifest_text_tests_file
