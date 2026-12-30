#include "../Private/TextLibraries.h"
#include "TextLibrariesTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayoutBackend/TextLayoutBackend.h>

using namespace rocks;
namespace text_libraries_tests_file {

// ICU 자료의 소유와 판 확인 시험이다(Docs/Design/Font 15.4절). 라이브러리가 자기 복사본을 쓴다는
// 것은 EnsureTextLibraries가 원본을 덮어쓰므로 ICU를 쓰는 다른 시험(태국어 사전 경계 등)도 함께
// 확인한다.
namespace {

// 목록의 첫 항목 이름에서 판 번호의 첫 숫자 자리("icudt" 다음)다.
constexpr usize VersionDigitInName = 5;

struct IcuFile {
    SystemAllocator allocator;
    Array<uint8> bytes{allocator};

    bool Read() noexcept {
        return textlayouttest::ReadTestFile(textlayouttest::IcuDataPath, bytes);
    }

    // 목록(머리 바로 뒤)의 시작이다.
    usize TocStart() const noexcept {
        return ByteReader(bytes.View()).ReadU16LE();
    }

    // index번째 항목의 이름이 시작하는 자리다.
    usize NameStart(usize index) const noexcept {
        ByteReader entry(bytes.View().Mid(TocStart() + 4 + index * 8));
        return TocStart() + entry.ReadU32LE();
    }

    uint32 Count() const noexcept {
        return ByteReader(bytes.View().Mid(TocStart())).ReadU32LE();
    }
};

} // namespace

TEST(TextLibraries_AcceptsTheSameContentFromAnotherBuffer) {
    CHECK(textlayouttest::EnsureTextLibraries());
    IcuFile file;
    REQUIRE(file.Read());
    // EnsureTextLibraries의 버퍼와 다른 버퍼다.
    CHECK(static_cast<bool>(text::InitializeTextLibraries(file.bytes.View())));

    // 크기가 같고 마지막 byte만 달라도 다른 자료다. 처음 자료는 그대로 남는다.
    file.bytes[file.bytes.Size() - 1] ^= 0xFF;
    auto changed = text::InitializeTextLibraries(file.bytes.View());
    CHECK(!changed && changed.Error() == ErrorCode::InvalidArgument);
    file.bytes[file.bytes.Size() - 1] ^= 0xFF;
    CHECK(static_cast<bool>(text::InitializeTextLibraries(file.bytes.View())));

    // 앞부분이 같은 짧은 자료도 거부한다.
    auto shorter = text::InitializeTextLibraries(file.bytes.View().Left(file.bytes.Size() - 1));
    CHECK(!shorter && shorter.Error() == ErrorCode::InvalidArgument);
}

TEST(TextLibraries_RejectsDataOfAnotherIcuVersion) {
    IcuFile file;
    REQUIRE(file.Read());
    CHECK(text::detail::MatchesLinkedIcu(file.bytes.View()));

    // 첫 항목과 마지막 항목 가운데 하나만 다른 판이어도 거부한다.
    const uint32 count = file.Count();
    REQUIRE(count > 1);
    const usize entries[] = {0, count - 1};
    for (const usize entry : entries) {
        const usize digit = file.NameStart(entry) + VersionDigitInName;
        const uint8 original = file.bytes[digit];
        CHECK(original == '7');
        file.bytes[digit] = '6';
        CHECK(!text::detail::MatchesLinkedIcu(file.bytes.View()));
        file.bytes[digit] = original;
    }

    CHECK(text::detail::MatchesLinkedIcu(file.bytes.View()));
}

TEST(TextLibraries_RejectsUnreadableIcuData) {
    IcuFile file;
    REQUIRE(file.Read());
    const Span<const uint8> whole = file.bytes.View();
    const usize toc = file.TocStart();
    // 머리·목록·이름의 어디에서 잘려도 범위 밖을 읽지 않고 거부한다.
    const usize namesEnd = file.NameStart(file.Count() - 1);
    for (usize size = 0; size <= namesEnd; ++size) {
        if (text::detail::MatchesLinkedIcu(whole.Left(size))) {
            CHECK(false);
            break;
        }
    }

    // 머리의 매직과 형식이 다르면 거부한다.
    const usize headerBytes[] = {2, 3, 12};
    for (const usize offset : headerBytes) {
        file.bytes[offset] ^= 0x01;
        CHECK(!text::detail::MatchesLinkedIcu(file.bytes.View()));
        file.bytes[offset] ^= 0x01;
    }

    // 항목 수가 0이거나 자료보다 크면 거부한다.
    const uint8 lowest = file.bytes[toc];
    file.bytes[toc] = 0;
    CHECK(file.Count() == 0 && !text::detail::MatchesLinkedIcu(file.bytes.View()));
    file.bytes[toc] = lowest;
    file.bytes[toc + 3] = 0xFF;
    CHECK(!text::detail::MatchesLinkedIcu(file.bytes.View()));
    file.bytes[toc + 3] = 0;
    CHECK(text::detail::MatchesLinkedIcu(file.bytes.View()));
}

} // namespace text_libraries_tests_file
