#include "../Private/FontDetailsLayout.h"
#include "PrebakedFontBench.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/TextComboBox.h>

// Font 세부의 배치다(Docs/Design/Font 17.4·17.6·17.10절): 조합 글꼴을 숨기고, 종류는 고르면
// 바꾸기를 청하며, 범위를 벗어난 기본 크기와 배율을 그 행에 알린다. 보일 것이 달라질 때만 다시
// 짓는다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_details_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontDetailsLayout;
using editor::InspectorLayoutBuilder;
using font_test::FontBench;

namespace {

struct DetailsBench {
    DetailsBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : baked(env, projectTag, engineTag), rows(env.allocator) {
        auto made = SharedPtr<editor::InspectorRefreshSignal>::TryMake(env.allocator);
        ready = made && baked.ready;
        if (!ready) {
            return;
        }

        signal = Move(made.Value());
        DetailsBench* const self = this;
        signal->request = Delegate<void()>::CreateLambda([self]() noexcept { ++self->refreshes; });
        layout.Attach(
            *baked.font.document, baked.font.font,
            Delegate<void(FontCacheType)>::CreateLambda([self](FontCacheType to) noexcept {
                self->requested = to;
                ++self->requests;
            }));
    }

    // 세부 보기처럼 배치 함수를 부르고 행을 가져온다. 첫 행은 늘 Font Type이다.
    bool Build() noexcept {
        FontBench& font = baked.font;
        const ObjectAccessContext access = font.Packages().Access();
        auto type = font.faces.Registry().AcquireType(access, font.font);
        if (!type) {
            return false;
        }

        const ObjectHandle targets[] = {font.font};
        InspectorLayoutBuilder builder(font.faces.allocator, type.Value(), targets,
                                       font.faces.Registry(), access);
        editor::InspectorRowUi rowUi;
        rowUi.shaper = font.faces.shaper;
        rowUi.fontSize = 10.0f;
        builder.SetRowUi(rowUi);
        builder.SetRefreshSignal(WeakPtr<editor::InspectorRefreshSignal>(signal));
        const editor::InspectorInstanceLayout instance = layout.MakeLayout();
        rows.Clear();
        return instance.customize.Execute(builder) && builder.TakeCustoms(rows) &&
               builder.IsFieldHidden("compositeFont") && builder.IsFieldHidden("cacheType") &&
               !rows.IsEmpty() && !rows[0].inPlace && rows[0].tag.View() == "cacheType" &&
               rows[0].row.editsTargets;
    }

    // Font Type의 콤보를 새로 만든다. 만들지 못하면 null이다. 다음에 부를 때까지 산다.
    ui::TextComboBox* TypeCombo() noexcept {
        auto made = rows[0].row.makeValue.Execute(baked.font.faces.allocator);
        combo = made ? Move(made.Value()) : SharedPtr<ui::Element>();
        return ui::ElementCast<ui::TextComboBox>(combo.Get());
    }

    // at 번째 행이 field의 오류인지다.
    bool Warns(usize at, StringView field) const noexcept {
        return at < rows.Size() && rows[at].inPlace && rows[at].field.View() == field &&
               rows[at].row.nameWarningIsError && !rows[at].row.nameWarning.IsEmpty();
    }

    font_test::PrebakedBench baked;
    SharedPtr<editor::InspectorRefreshSignal> signal;
    FontDetailsLayout layout;
    Array<InspectorLayoutBuilder::Custom> rows;
    SharedPtr<ui::Element> combo;
    FontCacheType requested = FontCacheType::OnDemand;
    int requests = 0;
    int refreshes = 0;
    bool ready = false;
};

} // namespace

TEST(FontDetails_WarnsAboutTheSize) {
    AssetEnv env;
    DetailsBench at(env, "font-details-size", "font-details-size-engine");
    REQUIRE(at.ready && at.Build());
    Font& font = *at.baked.font.Object();
    CHECK(at.rows.Size() == 1 && !at.layout.WarnsAboutSize());
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 0);

    // 편집 칸은 범위를 지키므로 파일에서 온 값처럼 바로 쓴다.
    font.defaultSize = 0;
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 1);
    REQUIRE(at.Build());
    CHECK(at.rows.Size() == 2 && at.Warns(1, "defaultSize") && at.layout.WarnsAboutSize());
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 1);

    // 배율은 Prebaked만 본다.
    font.defaultSize = 12;
    font.scalingFactor = 0.0f;
    REQUIRE(at.Build());
    CHECK(at.rows.Size() == 1 && !at.layout.WarnsAboutScaling());

    at.layout.Detach();
    font.defaultSize = 0;
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 1);
}

TEST(FontDetails_AsksToChangeTheType) {
    AssetEnv env;
    DetailsBench at(env, "font-details-type", "font-details-type-engine");
    REQUIRE(at.ready && at.Build());
    ui::TextComboBox* combo = at.TypeCombo();
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == 2 && combo->SelectedIndex() == 1 &&
          !at.rows[0].row.resetVisible.Execute());
    // 고르면 청하고, 행은 다시 지어 지금 종류로 돌아온다.
    REQUIRE(combo->Select(0));
    CHECK(at.requests == 1 && at.requested == FontCacheType::Prebaked && at.refreshes == 1 &&
          !at.baked.IsPrebaked());
    REQUIRE(at.Build());
    combo = at.TypeCombo();
    REQUIRE(combo != nullptr && combo->SelectedIndex() == 1);

    // 종류가 바뀌면 다시 짓는다. 되돌리기 단추도 바꾸기를 청한다.
    REQUIRE(at.baked.Switch("Title.ttf") == ErrorCode::None);
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 2);
    REQUIRE(at.Build());
    combo = at.TypeCombo();
    REQUIRE(combo != nullptr && combo->SelectedIndex() == 0 &&
            at.rows[0].row.resetVisible.Execute());
    at.rows[0].row.reset.Execute();
    CHECK(at.requests == 2 && at.requested == FontCacheType::OnDemand && at.baked.IsPrebaked());

    at.baked.font.Object()->scalingFactor = 0.0f;
    REQUIRE(at.Build());
    CHECK(at.rows.Size() == 2 && at.Warns(1, "scalingFactor") && at.layout.WarnsAboutScaling());
    // 문서를 놓은 뒤의 고르기는 아무 일도 하지 않는다.
    at.layout.Detach();
    REQUIRE(combo->Select(1));
    CHECK(at.requests == 2);
}

} // namespace font_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
