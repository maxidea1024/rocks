#include "PrebakedFontBench.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 글꼴의 종류 바꾸기다(Docs/Design/Font 17.6절): 편집과 임포트가 실행 취소 하나이고, 실패하면 앞
// 상태 그대로다. 다시 구우면 앞의 페이지 에셋을 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_type_edits_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using font_test::PrebakedBench;

namespace {

// entry가 하나씩 든 보조 typeface 둘을 더한다.
bool AddSubFamilies(PrebakedBench& at, AssetEnv& env) noexcept {
    editor::CompositeFontEdits edits(env.allocator, {.document = at.font.document,
                                                     .commands = &at.font.faces.commands,
                                                     .packages = &at.font.Packages(),
                                                     .font = at.font.font});
    for (usize index = 2; index < 4; ++index) {
        if (!edits.AddSubFamily() || at.font.View().families.Size() != index + 1 ||
            !edits.AddEntry(at.font.View().families[index].ref)) {
            return false;
        }
    }

    return true;
}

bool IsOnDemandWithSubs(PrebakedBench& at) noexcept {
    return !at.IsPrebaked() && at.Pages().IsEmpty() && at.font.View().families.Size() == 4 &&
           at.font.EntryIsNamed(0, 0, "Default") && at.font.EntryIsNamed(3, 0, "Font") &&
           at.font.Object()->prebaked.characters.IsEmpty();
}

bool IsBaked(PrebakedBench& at) noexcept {
    const editor::CompositeFontView& view = at.font.View();
    return at.IsPrebaked() && at.Pages().Size() == 1 && !at.Pages()[0].texture.IsNull() &&
           view.families.Size() == 2 && view.families[0].entries.IsEmpty() &&
           // A·B·C와, 없는 문자를 그리는 칸이다.
           at.font.Object()->prebaked.characters.Size() == 4;
}

} // namespace

TEST(FontTypeEdits_SwitchesToPrebaked) {
    AssetEnv env;
    PrebakedBench at(env, "font-type-bake", "font-type-bake-engine");
    REQUIRE(at.ready && AddSubFamilies(at, env));
    REQUIRE(IsOnDemandWithSubs(at));
    const usize undoCount = at.font.History().UndoCount();
    REQUIRE(at.Switch("Title.ttf") == ErrorCode::None);
    CHECK(IsBaked(at) && at.font.UndoTitle() == editor::FontTypeEditTitle &&
          at.font.History().UndoCount() == undoCount + 1);
    // 목록에서 빠진 보조 typeface는 패키지에도 없다.
    CHECK(!at.font.faces.Registry().FindChild(at.font.Packages().Access(), at.font.font,
                                              "SubTypeface"));

    REQUIRE(at.font.Undo());
    CHECK(IsOnDemandWithSubs(at));
    REQUIRE(at.font.Redo());
    CHECK(IsBaked(at));
}

TEST(FontTypeEdits_FailedBakeKeepsFont) {
    AssetEnv env;
    PrebakedBench at(env, "font-type-fail", "font-type-fail-engine");
    REQUIRE(at.ready && AddSubFamilies(at, env));
    const usize undoCount = at.font.History().UndoCount();
    CHECK(at.Switch("Missing.ttf") != ErrorCode::None);
    CHECK(IsOnDemandWithSubs(at) && at.font.History().UndoCount() == undoCount);
    REQUIRE(at.font.faces.scene.PutSource("Broken.ttf", "not a font"));
    CHECK(at.Switch("Broken.ttf") == ErrorCode::Unsupported);
    CHECK(at.Switch("Title.ttf", "0") == ErrorCode::InvalidArgument);
    CHECK(IsOnDemandWithSubs(at) && at.font.History().UndoCount() == undoCount &&
          !at.font.History().IsOpen());
}

TEST(FontTypeEdits_ReturnsToOnDemand) {
    AssetEnv env;
    PrebakedBench at(env, "font-type-demand", "font-type-demand-engine");
    REQUIRE(at.ready && at.Switch("Title.ttf") == ErrorCode::None && at.Pages().Size() == 1);
    const AssetId page = at.Pages()[0].asset;
    editor::EditCommands& commands = at.font.faces.commands;
    REQUIRE(editor::MakeFontOnDemand(*at.font.document, commands, at.font.font));
    CHECK(!at.IsPrebaked() && at.Pages().IsEmpty() &&
          at.font.Object()->prebaked.characters.IsEmpty() &&
          at.font.UndoTitle() == editor::FontTypeEditTitle);
    // 페이지 에셋은 남는다: 실행 취소가 다시 가리킨다.
    CHECK(at.font.Packages().Find(page) != nullptr);
    REQUIRE(at.font.Undo());
    CHECK(IsBaked(at) && at.Pages()[0].asset == page);
    REQUIRE(at.font.Redo());
    CHECK(!at.IsPrebaked() && at.Pages().IsEmpty());

    // 이미 On Demand면 기록을 남기지 않는다.
    const uint64 revision = at.font.document->Revision();
    REQUIRE(editor::MakeFontOnDemand(*at.font.document, commands, at.font.font));
    CHECK(at.font.document->Revision() == revision);

    // 종류를 바꾸지 않은 재임포트는 거부하고, 다시 바꾸면 같은 페이지 에셋을 쓴다.
    CHECK(at.Rebake("24") == ErrorCode::Unsupported &&
          at.font.faces.report.diagnostic.code == AssetDiagnosticCode::FontNotPrebaked);
    CHECK(!at.IsPrebaked() && at.Pages().IsEmpty());
    REQUIRE(at.Switch("Title.ttf", "24") == ErrorCode::None);
    CHECK(IsBaked(at) && at.Pages()[0].asset == page);
}

} // namespace font_type_edits_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
