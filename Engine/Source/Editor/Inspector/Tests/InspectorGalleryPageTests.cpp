#include "../Private/InspectorGalleryPage.h"
#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorSinglePropertyView.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/TextComboBox.h>

// 갤러리 Inspector 쪽 시험이다(Docs/Design/RocksStrata 29장 ST6e3 — 창 없이): 쪽이 장면을 세워 한
// 객체를 보이고 단일 속성 셋이 유효하며, 고르기로 두 객체(달리 둔 행 Multiple Values)와 한 객체를
// 오가고, 범위 밖 수는 거부, self-test 검사(캡처 없이)가 통과한다. 쪽은 받은 크기를 기록한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_gallery_page_tests_file {

using editor::InspectorClassLayouts;
using editor::InspectorGalleryPage;
using editor::InspectorPreferences;
using editor::InspectorValueEditors;
using editor::InspectorValueState;
using inspector_test_fixture::InspectorTestShaper;

namespace {

constexpr StringView CountRow = "InspectorGalleryComponent/Basic/count";
constexpr Vec2 PageTestSize{1000.0f, 600.0f};

} // namespace

TEST(InspectorGallery_PageSwitchesTargets) {
    SystemAllocator allocator;
    InspectorValueEditors editors(allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors));
    InspectorClassLayouts layouts(allocator);
    InspectorPreferences settings;
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<InspectorGalleryPage>::TryMake(
        allocator, allocator, shaper.Value(), ui::Platform{}, editors, layouts, settings);
    REQUIRE(made);
    InspectorGalleryPage& page = *made.Value();
    CHECK(page.ShowObjects(1).Error() == ErrorCode::NotReady);
    REQUIRE(page.Initialize());
    CHECK(page.Initialize().Error() == ErrorCode::AlreadyExists);

    // 한 객체와 단일 속성 셋.
    REQUIRE(page.View() != nullptr && page.TargetChoice() != nullptr);
    CHECK(page.View()->TargetCount() == 1u && page.View()->IsShowingGrid());
    CHECK(page.TargetChoice()->OptionCount() == 2u && page.TargetChoice()->SelectedIndex() == 0);
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(page.SingleAt(index) != nullptr);
        CHECK(page.SingleAt(index)->HasValidProperty());
    }

    CHECK(page.SingleAt(3) == nullptr);
    // 되돌리기를 끈 셋째 줄(speed)에는 되돌리기 화살표가 없다.
    CHECK(page.SingleAt(2)->ResetButton() == nullptr);

    // 고르기로 두 객체: 달리 둔 count는 Multiple Values.
    REQUIRE(page.TargetChoice()->Select(1));
    CHECK(page.View()->TargetCount() == 2u);
    page.View()->FlushPending();
    FieldValue value(allocator);
    auto read = page.View()->FindField(CountRow).Read(value);
    REQUIRE(read);
    CHECK(read.Value() == InspectorValueState::Multiple);

    // ShowObjects도 고르기를 맞춘다. 범위 밖은 거부다.
    REQUIRE(page.ShowObjects(1));
    CHECK(page.TargetChoice()->SelectedIndex() == 0 && page.View()->TargetCount() == 1u);
    CHECK(page.ShowObjects(0).Error() == ErrorCode::InvalidArgument);
    CHECK(page.ShowObjects(3).Error() == ErrorCode::InvalidArgument);

    // self-test 검사(캡처 없이)는 한 객체로 끝난다.
    CHECK(page.SelfCheck({}));
    CHECK(page.View()->TargetCount() == 1u);
}

// 쪽이 받은 크기를 자기 크기로 기록한다(좁은 폭 화면 검사가 이 폭으로 옆 열 폭을 정한다).
TEST(InspectorGallery_PageKeepsItsSize) {
    SystemAllocator allocator;
    InspectorValueEditors editors(allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors));
    InspectorClassLayouts layouts(allocator);
    InspectorPreferences settings;
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<InspectorGalleryPage>::TryMake(
        allocator, allocator, shaper.Value(), ui::Platform{}, editors, layouts, settings);
    REQUIRE(made && made.Value()->Initialize());

    ui::Application app(allocator);
    app.SetRoot(made.Value());
    app.BeginFrame();
    const bool laid = app.PrepareLayout(ui::Geometry::Root(PageTestSize, {}), 1).IsOk();
    CHECK(laid);
    CHECK(made.Value()->GetGeometry().size == PageTestSize);
    app.Shutdown();
}

} // namespace inspector_gallery_page_tests_file

#endif
