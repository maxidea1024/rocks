#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"
#include "../Private/Views/AssetBrowserImportDialog.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetImporter.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>

#include <Base/InitializerList.h>

// Asset Browser 파일 열기 대화상자의 필터와 요청 상태다(Docs/Design/RocksStrata 23.5절 세부 3):
// "All Import Files"(모든 임포터 확장자 한 목록) 다음 출력 타입마다 하나(같은 출력 타입 임포터의
// 확장자를 합침, 확장자 없는 임포터는 뺌), 타입을 풀지 못하면 임포터 이름, 임포터 표가 없으면 필터
// 없음, 요청 Prepare·Busy·Cancel·빈 대상. OS 대화상자 자체(Run)는 사람 확인이다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_browser_import_dialog_tests_file {

using namespace rocks::asset_test;
using namespace rocks::import_test;
using editor::AssetBrowserFileDialogPurpose;
using editor::AssetBrowserImportDialog;

namespace {

// 확장자 없이 이름으로만 고르는 임포터 id다(필터에서 빠진다).
constexpr Guid QuietImporterId{0x494d50540001ull, 90};

AssetImporterInfo QuietImporterInfo() noexcept {
    AssetImporterInfo info = TestImporterInfo();
    info.id = QuietImporterId;
    info.name = "QuietImporter";
    info.extensions = {};
    return info;
}

bool HasExtensions(const desktop_dialogs::FileDialogFilter& filter,
                   std::initializer_list<StringView> expected) noexcept {
    if (filter.extensions.Size() != expected.size()) {
        return false;
    }

    usize at = 0;
    for (const StringView extension : expected) {
        if (filter.extensions[at++] != extension) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(AssetBrowserImportDialog_Filters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    // 글자를 푸는 요소다(트리 밖이라 원문 문맥).
    ui::Element textOwner(env.allocator);
    AssetImporterTable table(env.allocator, env.types);
    TestImporter rock(TestImporterInfo());
    TestImporter quiet(QuietImporterInfo());
    TestImporter cube(CubeImporterInfo());
    auto rockToken = table.Register(rock);
    auto quietToken = table.Register(quiet);
    auto cubeToken = table.Register(cube);
    REQUIRE(rockToken && quietToken && cubeToken);

    // 같은 출력 타입(TestAsset)의 둘은 한 필터로 합치고, 확장자 없는 임포터는 뺀다.
    AssetBrowserImportDialog dialog(env.allocator, &table, &env.types, textOwner);
    REQUIRE(dialog.BuildFilters());
    const auto filters = dialog.Filters();
    REQUIRE(filters.Size() == 2);
    CHECK(filters[0].name == "All Import Files" && HasExtensions(filters[0], {"trock", "tcube"}));
    CHECK(HasExtensions(filters[1], {"trock", "tcube"}));
    CHECK(!filters[1].name.IsEmpty() && filters[1].name != "TestImporter");

    // 다시 만들어도 같다(재료를 비우고 채운다).
    REQUIRE(dialog.BuildFilters());
    CHECK(dialog.Filters().Size() == 2);

    // 타입 등록부가 없으면 임포터 이름이다(Warning).
    AssetBrowserImportDialog unnamed(env.allocator, &table, nullptr, textOwner);
    REQUIRE(unnamed.BuildFilters());
    REQUIRE(unnamed.Filters().Size() == 2);
    CHECK(unnamed.Filters()[1].name == "TestImporter");

    // 임포터 표가 없으면 필터가 없다(모든 파일).
    AssetBrowserImportDialog empty(env.allocator, nullptr, &env.types, textOwner);
    REQUIRE(empty.BuildFilters());
    CHECK(empty.Filters().IsEmpty());
}

TEST(AssetBrowserImportDialog_Requests) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ui::Element textOwner(env.allocator);
    AssetBrowserImportDialog dialog(env.allocator, nullptr, nullptr, textOwner);
    CHECK(dialog.Prepare(AssetBrowserFileDialogPurpose::Import, "").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!dialog.IsPending());
    REQUIRE(dialog.Prepare(AssetBrowserFileDialogPurpose::Import, "/Game/Props"));
    CHECK(dialog.IsPending());
    // 맡긴 요청이 돌기 전 두 번째 요청은 Busy다.
    CHECK(dialog.Prepare(AssetBrowserFileDialogPurpose::ReimportWithFile, "/Game/Rock").Error() ==
          ErrorCode::Busy);
    // Post가 실패하면 버린다.
    dialog.Cancel();
    CHECK(!dialog.IsPending());
    REQUIRE(dialog.Prepare(AssetBrowserFileDialogPurpose::ReimportWithFile, "/Game/Rock"));
    CHECK(dialog.LastDirectory().IsEmpty());

    // 이어짐(Deliver)은 Run이 둔 결과만 넘긴다 — Run 전에는 콜백을 부르지 않는다(STD59 (6)).
    int picked = 0;
    int* counter = &picked;
    dialog.SetOnPicked(AssetBrowserImportDialog::PickedCallback::CreateLambda(
        [counter](AssetBrowserFileDialogPurpose, StringView, const Result<bool>&,
                  Span<const String>) noexcept { ++*counter; }));
    dialog.Deliver();
    CHECK(picked == 0 && dialog.IsPending());
}

} // namespace asset_browser_import_dialog_tests_file

#endif
