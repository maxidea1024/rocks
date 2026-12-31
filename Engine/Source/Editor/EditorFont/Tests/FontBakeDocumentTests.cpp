#include "../Private/FontBakeIssueText.h"
#include "FontBakeTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 굽기 설정의 문서다(Docs/Design/Font 17.6절): 임포트 기록의 설정으로 시작하고, 고친 값 전부를
// 임포트 옵션으로 쓴다. 읽지 못하는 기록은 기본값으로 시작한다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_bake_document_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontBakeDocument;
using font_test::BakeOptions;
using font_test::PrebakedBench;
using Kind = PrebakedFontOptionIssue::Kind;

TEST(FontBakeDocument_KeepsRecordedSettings) {
    AssetEnv env;
    PrebakedBench at(env, "font-bake-document", "font-bake-document-engine");
    REQUIRE(at.ready && font_test::RegisterFontEditorTypes(env.modules));
    REQUIRE(at.Switch("Title.ttf", "24") == ErrorCode::None);
    const auto recorded = font_test::RecordOf(at.font);
    REQUIRE(recorded);
    FontBakeDocument settings(env.allocator);
    REQUIRE(settings.Start(env.types, recorded.Value().options.View()));
    CHECK(settings.Start(env.types, {}).Error() == ErrorCode::AlreadyExists);
    CHECK(BakeOptions(settings).height == 24 && BakeOptions(settings).characters.View() == "ABC");

    // 줄바꿈과 따옴표가 든 문자 목록도 그대로 간다.
    constexpr StringView Characters = "A\n\"B\" =\\C";
    FieldValue characters(env.allocator);
    characters.kind = ValueKind::Utf8String;
    REQUIRE(characters.string.TryAssign(Characters));
    REQUIRE(font_test::SetBakeOption(settings, "options.characters", characters) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.height", 31) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.padding.x", 3) &&
            font_test::SetBakeBool(settings, env.allocator, "options.antialiasing", false));
    editor::FontBakeAssignments chosen(env.allocator);
    REQUIRE(settings.Write(chosen));
    // 두 번 써도 같은 목록이다.
    const usize count = chosen.items.Size();
    REQUIRE(settings.Write(chosen) && chosen.items.Size() == count);
    REQUIRE(at.font.faces.Session().ReimportOpen(font_test::TitleFontPath, {}, chosen.items.View(),
                                                 at.font.faces.editing, at.font.faces.report));

    const auto again = font_test::RecordOf(at.font);
    REQUIRE(again);
    FontBakeDocument reopened(env.allocator);
    REQUIRE(reopened.Start(env.types, again.Value().options.View()));
    const PrebakedFontImportOptions& options = BakeOptions(reopened);
    CHECK(options.characters.View() == Characters && options.height == 31 &&
          options.padding.x == 3 && !options.antialiasing && options.includeAsciiRange);
}

TEST(FontBakeDocument_StartsFromDefaults) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterFontTypes(env.modules) &&
            font_test::RegisterFontEditorTypes(env.modules));
    // 기록이 없거나 다른 자료다.
    constexpr uint8 Garbage[] = {'n', 'o', 't', ' ', 'o', 'p', 't', 'i', 'o', 'n', 's'};
    for (const bool hasGarbage : {false, true}) {
        FontBakeDocument settings(env.allocator);
        REQUIRE(settings.Start(env.types,
                               hasGarbage ? Span<const uint8>(Garbage) : Span<const uint8>()));
        CHECK(BakeOptions(settings).height == 16 && BakeOptions(settings).characters.IsEmpty());
        const auto issue = settings.Check();
        CHECK(issue && issue.Value().kind == Kind::None);
    }
}

TEST(FontBakeDocument_ChecksSettings) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterFontTypes(env.modules) &&
            font_test::RegisterFontEditorTypes(env.modules));
    FontBakeDocument settings(env.allocator);
    REQUIRE(settings.Start(env.types, {}));
    // 거리장이 아니면 배율은 고칠 수 없다.
    CHECK(!font_test::SetBakeInteger(settings, env.allocator, "options.distanceFieldScale", 64));
    // 높이 1024의 글자를 64배로 그릴 수는 없다. 거리장이 아니면 배율을 보지 않는다.
    REQUIRE(font_test::SetBakeBool(settings, env.allocator, "options.distanceFieldAlpha", true) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.distanceFieldScale", 64) &&
            font_test::SetBakeBool(settings, env.allocator, "options.distanceFieldAlpha", false) &&
            font_test::SetBakeInteger(settings, env.allocator, "options.height", 1024));
    auto issue = settings.Check();
    CHECK(issue && issue.Value().kind == Kind::None);
    REQUIRE(font_test::SetBakeBool(settings, env.allocator, "options.distanceFieldAlpha", true));
    issue = settings.Check();
    REQUIRE(issue && issue.Value().kind == Kind::ScaleTooLarge);
    CHECK(issue.Value().option == "distanceFieldScale" && issue.Value().maximum < 64);
    CHECK(!editor::FontBakeIssueText(issue.Value()).IsEmpty() &&
          editor::FontBakeIssueText({}).IsEmpty());

    // 이 문서의 실행 취소는 자기 것이다.
    REQUIRE(settings.Document().History().Undo());
    issue = settings.Check();
    CHECK(issue && issue.Value().kind == Kind::None);
}

} // namespace font_bake_document_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
