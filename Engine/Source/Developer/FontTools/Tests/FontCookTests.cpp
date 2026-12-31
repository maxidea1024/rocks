#include "../../AssetCooker/Tests/CookProjectTestSupport.h"
#include "FontCookRig.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <FontTools/FontCook.h>
#include <FontTools/FontFaceCook.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Font 쿠킹 처리기의 시험이다(Docs/Design/Font 14.5절): 의존, 거부와 로그, 프로젝트 쿠킹에서
// FontFace가 바뀌면 Font도 다시 쿠킹하기.
using namespace rocks;
namespace font_cook_tests_file {

namespace {

using cook_project_test::ProjectScene;
using font_cook_test::CollectionPath;
using font_cook_test::CookOutput;
using font_cook_test::FontCookLogs;
using font_cook_test::FontCookRig;
using font_cook_test::RobotoPath;
using font_test::FontAssetScene;
using Kind = FontIssue::Kind;

constexpr StringView FacePath = "Content/Face.rasset";
constexpr StringView FontPath = "Content/Font.rasset";

// rig의 에디터 패키지를 project의 파일로 쓴다.
bool Save(FontCookRig& rig, ProjectScene& project, StringView path, ObjectHandle package) noexcept {
    PackageWriteOptions options = asset_test::EditorOptions();
    options.bulkSource = &rig.bulk;
    const Array<uint8> bytes =
        asset_test::Write(rig.scene.env.allocator, rig.scene.Registry(), package, options);
    project.files.Remove(path);
    ++project.files.modifiedShift;
    return !bytes.IsEmpty() && project.files.AddFile(path, bytes.View());
}

bool Rebuild(ProjectScene& project) noexcept {
    return project.index.Rebuild(project.files, ProjectScene::ReadOptions()).IsOk();
}

} // namespace

TEST(FontCook_KeepsTheFaceAsAHardDependency) {
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(CollectionPath, 2));
    rig.scene.AddDefaultEntry("Latin", 0);
    rig.scene.AddDefaultEntry("Arabic", 1);
    REQUIRE(rig.scene.ready);
    FontCookLogs logs;
    const CookOutput cooked = rig.CookFont();
    REQUIRE(cooked.error == ErrorCode::None);
    PackageReadOptions options;
    options.expectedKind = PackageKind::Cooked;
    auto contents =
        ReadPackage(rig.scene.env.allocator, cooked.asset.package.View(), options, nullptr);
    REQUIRE(contents && contents.Value().dependencies.Size() == 1);
    CHECK(contents.Value().dependencies[0].asset ==
          asset_test::FixedId(FontAssetScene::FacePackage));
    CHECK(contents.Value().dependencies[0].kind == PackageDependencyKind::Hard);
    CHECK(contents.Value().bulkEntries.IsEmpty() && cooked.asset.sidecar.IsEmpty());
    CHECK(logs.Count() == 0);
}

// 잘못을 모두 남기고, 진단에는 첫 잘못의 종류를 적는다. 하위 face 수를 모르는 글꼴도 거부한다.
TEST(FontCook_RefusesWhatCannotBeUsed) {
    struct Row {
        void (*edit)(FontCookRig& rig) noexcept;
        Kind first;
        uint32 logs;
    };
    const Row rows[] = {
        {[](FontCookRig&) noexcept {}, Kind::EmptyDefaultTypeface, 1},
        {[](FontCookRig& rig) noexcept { rig.scene.AddDefaultEntry("Regular", 1); },
         Kind::SubFaceOutOfRange, 1},
        {[](FontCookRig& rig) noexcept { rig.scene.AddDefaultEntry("Regular", -1); },
         Kind::SubFaceOutOfRange, 1},
        {[](FontCookRig& rig) noexcept {
             rig.scene.EditFace().subFaceCount = 0;
             rig.scene.AddDefaultEntry("Regular");
         },
         Kind::SubFaceCountUnknown, 1},
        {[](FontCookRig& rig) noexcept {
             rig.scene.AddDefaultEntry("Regular");
             rig.scene.AddDefaultEntry("Regular", 1);
         },
         Kind::RepeatedEntryName, 2},
        {[](FontCookRig& rig) noexcept {
             rig.scene.AddDefaultEntry("Regular", 1);
             rig.scene.AddEntry<Font>(rig.scene.font,
                                      rig.scene.EditFont().compositeFont.defaultTypeface, "Bold",
                                      ObjectHandle{});
         },
         Kind::SubFaceOutOfRange, 2},
    };
    for (const bool server : {false, true}) {
        for (const Row& row : rows) {
            FontCookRig rig;
            REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
            row.edit(rig);
            REQUIRE(rig.scene.ready);
            if (server) {
                rig.UseServerProfile();
            }

            FontCookLogs logs;
            const CookOutput cooked = rig.CookFont();
            CHECK(cooked.error == ErrorCode::InvalidArgument);
            CHECK(cooked.failure.code == AssetDiagnosticCode::InvalidFontAsset);
            CHECK(cooked.failure.asset == rig.entry.id);
            CHECK(cooked.failure.detail == static_cast<uint64>(row.first));
            CHECK(logs.Count() == row.logs);
        }
    }

    FontCookRig rig;
    REQUIRE(rig.ready);
    const CookOutput wrong =
        rig.Cook(FontCookProcessor(), FontAssetScene::FacePackage, rig.scene.packages[0].Handle());
    CHECK(wrong.error == ErrorCode::TypeMismatch &&
          wrong.failure.code == AssetDiagnosticCode::TypeMismatch);
}

// 구운 뒤에 화소만 바뀐 페이지는 알리고 쿠킹한다. 크기가 바뀐 페이지는 문자 표와 맞지 않으므로
// 막는다.
TEST(FontCook_WarnsAboutEditedPages) {
    FontCookRig rig;
    REQUIRE(rig.ready);
    rig.scene.AddPage(rig.scene.page, 8, 4);
    REQUIRE(rig.scene.ready);
    Font& font = rig.scene.EditFont();
    font.cacheType = FontCacheType::Prebaked;
    font.prebaked.pageInfos[0].sourceHash.bytes[0] = 1;
    Texture2D& page = *asset_test::Pointer<Texture2D>(rig.scene.Registry(), rig.scene.page);
    page.source.sizeX = 8;
    page.source.sizeY = 4;
    FontCookLogs logs;
    CHECK(rig.CookFont().error == ErrorCode::None);
    CHECK(logs.Warnings() == 1 && logs.Count() == 0);

    page.source.sizeX = 4;
    const CookOutput cooked = rig.CookFont();
    CHECK(cooked.error == ErrorCode::InvalidArgument);
    CHECK(logs.Warnings() == 1 && logs.Count() == 1);
    CHECK(cooked.failure.code == AssetDiagnosticCode::InvalidFontAsset);
    CHECK(cooked.failure.detail == static_cast<uint64>(Kind::PageSizeChanged));
}

TEST(FontCook_ReportsOutOfMemory) {
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(RobotoPath, 1));
    rig.scene.AddDefaultEntry("Regular");
    REQUIRE(rig.scene.ready);
    test::NFailAllocator limited(rig.scene.env.allocator);
    ErrorCode error = ErrorCode::OutOfMemory;
    uint32 failures = 0;
    for (uint32 attempt = 1; error == ErrorCode::OutOfMemory && attempt < 1000; ++attempt) {
        limited.FailOnAttempt(attempt);
        const CookOutput cooked = rig.CookFont({.allocator = &limited});
        error = cooked.error;
        failures += error == ErrorCode::OutOfMemory ? 1u : 0u;
        CHECK(error == ErrorCode::None || cooked.failure.code == AssetDiagnosticCode::None);
    }

    CHECK(error == ErrorCode::None && failures > 0);
}

// 글꼴 파일이 바뀌면 그것을 쓰는 Font도 다시 검사한다. Font 파일은 그대로다.
TEST(FontCook_RecooksWhenTheFaceChanges) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterFontTypes(env.modules));
    ProjectScene project(env, "font-cook");
    REQUIRE(project.ready);
    FontFaceCookProcessor face;
    FontCookProcessor font;
    REQUIRE(RegisterFontFaceCookProcessor(&face, project.processors));
    REQUIRE(RegisterFontCookProcessor(&font, project.processors));
    FontCookRig rig;
    REQUIRE(rig.ready && rig.SetFile(CollectionPath, 2));
    rig.scene.AddDefaultEntry("Arabic", 1);
    REQUIRE(rig.scene.ready);
    REQUIRE(Save(rig, project, FacePath, rig.scene.packages[0].Handle()) &&
            Save(rig, project, FontPath, rig.scene.packages[2].Handle()) && Rebuild(project));

    const auto cook = [&](CookProjectResult& result) noexcept {
        auto done = CookProject(env.allocator, project.Request(), result);
        return done ? ErrorCode::None : done.Error();
    };
    CookProjectResult first(env.allocator);
    REQUIRE(cook(first) == ErrorCode::None && first.published);
    const uint64 total = first.cooked;
    CookProjectResult again(env.allocator);
    REQUIRE(cook(again) == ErrorCode::None);
    CHECK(again.cooked == 0 && again.reused == total);

    rig.scene.EditFace().strikeHeightPercent = 40;
    REQUIRE(Save(rig, project, FacePath, rig.scene.packages[0].Handle()) && Rebuild(project));
    CookProjectResult changed(env.allocator);
    REQUIRE(cook(changed) == ErrorCode::None);
    CHECK(changed.cooked == 2 && changed.reused == total - 2);

    // 하위 face가 줄어 Font의 번호가 파일에 없다. Font가 쿠킹을 막는다.
    REQUIRE(rig.SetFile(RobotoPath, 1));
    REQUIRE(Save(rig, project, FacePath, rig.scene.packages[0].Handle()) && Rebuild(project));
    CookProjectResult refused(env.allocator);
    (void)cook(refused);
    CHECK(!refused.published);
    bool reported = false;
    for (const CookDiagnostic& diagnostic : refused.diagnostics) {
        reported =
            reported || (diagnostic.code == AssetDiagnosticCode::InvalidFontAsset &&
                         diagnostic.asset == asset_test::FixedId(FontAssetScene::FontPackage));
    }

    CHECK(reported);
}

} // namespace font_cook_tests_file
