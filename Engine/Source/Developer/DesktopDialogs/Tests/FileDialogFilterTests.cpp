#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <DesktopDialogs/FileDialogFilter.h>
#include <TestSupport/Test.h>

// 파일 대화상자 형식 필터 문자열 시험이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55
// ST8c2): 패턴은 `*.a;*.b`(ASCII 대소문자만 다른 겹침은 처음 것만, 빈 목록은 `*.*`), 레이블은
// `이름 (패턴)`, 잘못된 확장자·빈 이름은 InvalidArgument이고 out을 건드리지 않는다. 대화상자 자체는
// 사람 확인이다.
using namespace rocks;

namespace file_dialog_filter_tests_file {

namespace {

constexpr usize PatternInline = 64;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(FileDialogFilter_Pattern) {
    SystemAllocator allocator;
    const StringView images[] = {"png", "tga", "PNG", "dds", "Tga"};
    StringBuilder<PatternInline> pattern(allocator);
    REQUIRE(desktop_dialogs::AppendFileDialogPattern(images, pattern));
    CHECK(pattern.View() == "*.png;*.tga;*.dds");

    // 빈 목록은 모든 파일이다.
    StringBuilder<PatternInline> all(allocator);
    REQUIRE(desktop_dialogs::AppendFileDialogPattern({}, all));
    CHECK(all.View() == "*.*");

    // 붙이기다(앞 내용을 지우지 않는다).
    const StringView sound[] = {"wav"};
    REQUIRE(desktop_dialogs::AppendFileDialogPattern(sound, pattern));
    CHECK(pattern.View() == "*.png;*.tga;*.dds*.wav");
}

TEST(FileDialogFilter_Label) {
    SystemAllocator allocator;
    const StringView images[] = {"png", "tga"};
    StringBuilder<PatternInline> label(allocator);
    REQUIRE(desktop_dialogs::AppendFileDialogLabel({"Texture", images}, label));
    CHECK(label.View() == "Texture (*.png;*.tga)");

    StringBuilder<PatternInline> all(allocator);
    REQUIRE(desktop_dialogs::AppendFileDialogLabel({"All Files", {}}, all));
    CHECK(all.View() == "All Files (*.*)");

    // UTF-8 이름은 그대로다.
    StringBuilder<PatternInline> korean(allocator);
    REQUIRE(desktop_dialogs::AppendFileDialogLabel({"\xED\x85\x8D\xEC\x8A\xA4\xEC\xB2\x98", images},
                                                   korean));
    CHECK(korean.View() == "\xED\x85\x8D\xEC\x8A\xA4\xEC\xB2\x98 (*.png;*.tga)");
}

TEST(FileDialogFilter_Rejects) {
    SystemAllocator allocator;
    StringBuilder<PatternInline> out(allocator);
    REQUIRE(out.TryAppend("keep"));
    const StringView bad[] = {"",     ".png", "p;ng", "*",     "p?",   "a/b",
                              "a\\b", "a|b",  "a b",  "a\x01", "a\x7f"};
    for (const StringView& extension : bad) {
        const StringView one[] = {"png", extension};
        CHECK(ErrorOf(desktop_dialogs::AppendFileDialogPattern(one, out)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(desktop_dialogs::AppendFileDialogLabel({"Texture", one}, out)) ==
              ErrorCode::InvalidArgument);
    }

    const StringView images[] = {"png"};
    CHECK(ErrorOf(desktop_dialogs::AppendFileDialogLabel({StringView(), images}, out)) ==
          ErrorCode::InvalidArgument);
    CHECK(out.View() == "keep");
}

} // namespace file_dialog_filter_tests_file
