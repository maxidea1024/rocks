#include "../Private/FontDetailsLayout.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <TestSupport/Test.h>

// Font 세부의 배치다(Docs/Design/Font 17.4·17.10절): 조합 글꼴을 숨기고, 범위를 벗어난 기본 크기를
// 그 행에 알린다. 알림이 달라질 때만 다시 짓는다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_details_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontDetailsLayout;
using editor::InspectorLayoutBuilder;
using font_test::FontBench;

namespace {

// 세부 보기처럼 배치 함수를 부르고, 숨긴 필드와 고친 행을 본다.
bool BuildDetails(FontBench& font, FontDetailsLayout& layout,
                  const SharedPtr<editor::InspectorRefreshSignal>& signal, bool& hides,
                  usize& edits) noexcept {
    const ObjectAccessContext access = font.Packages().Access();
    auto type = font.faces.Registry().AcquireType(access, font.font);
    if (!type) {
        return false;
    }

    const ObjectHandle targets[] = {font.font};
    InspectorLayoutBuilder builder(font.faces.allocator, type.Value(), targets,
                                   font.faces.Registry(), access);
    builder.SetRefreshSignal(WeakPtr<editor::InspectorRefreshSignal>(signal));
    const editor::InspectorInstanceLayout instance = layout.MakeLayout();
    Array<InspectorLayoutBuilder::Custom> rows(font.faces.allocator);
    if (!instance.customize.Execute(builder) || !builder.TakeCustoms(rows)) {
        return false;
    }

    hides = builder.IsFieldHidden("compositeFont");
    edits = rows.Size();
    return edits == 0 || (rows[0].inPlace && rows[0].field.View() == "defaultSize" &&
                          rows[0].row.nameWarningIsError && !rows[0].row.nameWarning.IsEmpty());
}

} // namespace

TEST(FontDetails_WarnsAboutTheSize) {
    AssetEnv env;
    FontBench font(env, "font-details-size", "font-details-size-engine");
    auto signal = SharedPtr<editor::InspectorRefreshSignal>::TryMake(env.allocator);
    REQUIRE(font.ready && signal);
    int refreshes = 0;
    signal.Value()->request =
        Delegate<void()>::CreateLambda([&refreshes]() noexcept { ++refreshes; });
    FontDetailsLayout layout;
    layout.Attach(*font.document, font.font);
    bool hides = false;
    usize edits = 0;
    REQUIRE(BuildDetails(font, layout, signal.Value(), hides, edits));
    CHECK(hides && edits == 0 && !layout.WarnsAboutSize());
    layout.OnDocumentChanged();
    CHECK(refreshes == 0);

    // 편집 칸은 범위를 지키므로 파일에서 온 값처럼 바로 쓴다.
    font.Object()->defaultSize = 0;
    layout.OnDocumentChanged();
    CHECK(refreshes == 1);
    REQUIRE(BuildDetails(font, layout, signal.Value(), hides, edits));
    CHECK(hides && edits == 1 && layout.WarnsAboutSize());
    layout.OnDocumentChanged();
    CHECK(refreshes == 1);

    layout.Detach();
    font.Object()->defaultSize = 12;
    layout.OnDocumentChanged();
    CHECK(refreshes == 1);
}

} // namespace font_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
