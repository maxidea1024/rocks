#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Picker/AssetPathPicker.h"

#include <Base/Compiler.h>
#include <AssetTestFixtures/ValueAssets.generated.h>
#include <AssetTestFixtures/ValueAssets.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <TestSupport/Test.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 경로 선택기 시험이다(Docs/Design/RocksStrata 38장 세부 5): 트리는 /Game만, 처음 폴더가 없으면
// 가장 가까운 조상, 이름 방식은 이름 바꾸기와 같은 규칙으로 ready·오류 줄을 정하고(빈 이름은 오류
// 없이 거짓), 폴더를 바꾸면 경로가 따라간다. 처음 값·바뀜은 onChanged, 확정은 onConfirmed다.
// 색인 Revision이 바뀌면 배치 때 다시 짓고, 고른 폴더가 사라졌으면 가장 가까운 조상으로 옮긴다.
using namespace rocks;

#if ROCKS_WITH_EDITOR_DATA

namespace asset_path_picker_tests_file {

using namespace rocks::editor_session_test;
using asset_fixture::EditableAsset;
using editor::AssetPathPicker;
using editor::PathPickerChanged;
using editor::PathPickerConfig;
using editor::PathPickerMode;

namespace {

constexpr uint64 PathRockId = 3410;
constexpr uint64 PathPebbleId = 3411;
constexpr uint64 PathEngineRockId = 3412;

bool CreatePathAsset(SessionScene& scene, StringView text, uint64 id) noexcept {
    auto path = ParseLogicalPath(scene.allocator, text);
    auto scope = scene.session.BeginWrite();
    return path && scope &&
           scene.session.Packages().Create(path.Value(), GeneratedType<EditableAsset>::Id(),
                                           FixedId(id)) &&
           scene.session.Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
}

// 코드 포인트마다 폭 7인 시험 셰이퍼다(행 글자 — 모양은 보지 않는다).
class PathPickerTestShaper final : public ui::TextShaper {
public:
    explicit PathPickerTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        return ShapePlain(label, view.source, size);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize i = 0; i < plain.ByteCount(); ++i) {
            if (auto added = clusters.TryPushBack({.byteEnd = i + 1, .advance = 7.0f}); !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

// Rock(/Game/A), Pebble(/Game/B/Deep), 엔진 Rock(/Engine/Base)이다.
struct PathPickerScene {
    explicit PathPickerScene(AssetEnv& env) noexcept
        : scene(env, "asset-path-picker", "asset-path-picker-engine"),
          shaper(SharedPtr<ui::TextShaper>(
              SharedPtr<PathPickerTestShaper>::TryMake(env.allocator, env.allocator).Value())) {
        ready = scene.Prepare(env, nullptr) && scene.Open(env) &&
                CreatePathAsset(scene, "/Game/A/Rock", PathRockId) &&
                CreatePathAsset(scene, "/Game/B/Deep/Pebble", PathPebbleId) &&
                CreatePathAsset(scene, "/Engine/Base/Rock", PathEngineRockId);
    }

    SharedPtr<AssetPathPicker> Make(AssetEnv& env, PathPickerConfig&& config) noexcept {
        auto picker = SharedPtr<AssetPathPicker>::TryMake(
            env.allocator, env.allocator, scene.session, &env.types, nullptr, shaper);
        if (!picker || !picker.Value()->Initialize(Move(config))) {
            return {};
        }

        return picker.Value();
    }

    SessionScene scene;
    SharedPtr<ui::TextShaper> shaper;
    bool ready = false;
};

// 바뀜 알림을 적는다.
struct PathLog {
    explicit PathLog(Allocator& allocator) noexcept : path(allocator) {
    }

    PathPickerChanged Callback() noexcept {
        PathLog* self = this;
        return PathPickerChanged::CreateLambda([self](StringView chosen, bool ready) noexcept {
            ++self->calls;
            self->ready = ready;
            CHECK(self->path.TryAssign(chosen));
        });
    }

    uint32 calls = 0;
    bool ready = false;
    String path;
};

} // namespace

TEST(AssetPathPicker_FolderMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PathPickerScene fixture(env);
    REQUIRE(fixture.ready);

    PathLog log(env.allocator);
    uint32 confirmed = 0;
    PathPickerConfig config{.mode = PathPickerMode::Folder, .initialFolder = "/Game/A"};
    config.onChanged = log.Callback();
    config.onConfirmed = Delegate<void()>::CreateLambda([&confirmed]() noexcept { ++confirmed; });
    auto picker = fixture.Make(env, Move(config));
    REQUIRE(picker);
    // 처음 값은 한 번 알린다. /Engine 뿌리는 보이지 않는다.
    CHECK(log.calls == 1 && log.ready && log.path.View() == "/Game/A");
    CHECK(picker->IsReady() && picker->ChosenPath() == "/Game/A");
    CHECK(picker->VisibleRootCount() == 1);
    // 폴더 방식은 이름을 받지 않는다.
    CHECK(picker->SetName("Rock").Error() == ErrorCode::InvalidArgument);

    // 폴더를 바꾸면 경로가 따라간다.
    CHECK(picker->SelectFolder("/Game/B/Deep"));
    CHECK(log.calls == 2 && log.path.View() == "/Game/B/Deep" && log.ready);
    // /Engine 폴더는 고를 수 없다 — 가장 가까운 /Game 조상(뿌리)이다.
    CHECK(picker->SelectFolder("/Engine/Base").Error() == ErrorCode::NotFound);
    CHECK(picker->SelectedFolder() == "/Game");
    picker->Confirm();
    CHECK(confirmed == 1);
}

TEST(AssetPathPicker_MissingFolderUsesNearest) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PathPickerScene fixture(env);
    REQUIRE(fixture.ready);

    auto deep = fixture.Make(
        env, {.mode = PathPickerMode::Folder, .initialFolder = "/Game/B/Deep/Missing/Deeper"});
    REQUIRE(deep);
    CHECK(deep->SelectedFolder() == "/Game/B/Deep" && deep->IsReady());

    auto rooted =
        fixture.Make(env, {.mode = PathPickerMode::Folder, .initialFolder = "/Game/Maps"});
    REQUIRE(rooted);
    CHECK(rooted->SelectedFolder() == "/Game" && rooted->ChosenPath() == "/Game");

    // 비면 /Game이다.
    auto blank = fixture.Make(env, {.mode = PathPickerMode::Folder});
    REQUIRE(blank);
    CHECK(blank->SelectedFolder() == "/Game");
}

TEST(AssetPathPicker_NameValidation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PathPickerScene fixture(env);
    REQUIRE(fixture.ready);

    PathLog log(env.allocator);
    PathPickerConfig config{
        .mode = PathPickerMode::AssetName, .initialFolder = "/Game/A", .initialName = "NewLevel"};
    config.onChanged = log.Callback();
    auto picker = fixture.Make(env, Move(config));
    REQUIRE(picker);
    CHECK(log.calls == 1 && log.ready && log.path.View() == "/Game/A/NewLevel");
    CHECK(picker->ErrorMessage().IsEmpty());

    // 같은 폴더의 에셋 이름(대소문자 무시)은 차 있다.
    CHECK(picker->SetName("rock"));
    CHECK(!picker->IsReady() && !log.ready && !picker->ErrorMessage().IsEmpty());
    CHECK(log.path.View() == "/Game/A/rock");
    // 같은 폴더의 하위 폴더 이름도 차 있다(/Game/B 아래 Deep).
    CHECK(picker->SelectFolder("/Game/B"));
    CHECK(picker->SetName("Deep"));
    CHECK(!picker->IsReady() && !picker->ErrorMessage().IsEmpty());
    // 다른 폴더면 같은 이름이 비어 있다.
    CHECK(picker->SetName("Rock"));
    CHECK(picker->IsReady() && picker->ChosenPath() == "/Game/B/Rock" &&
          picker->ErrorMessage().IsEmpty());

    // '/'·경로 규칙 위반은 오류 줄과 함께 거짓이다.
    CHECK(picker->SetName("a/b"));
    CHECK(!picker->IsReady() && !picker->ErrorMessage().IsEmpty());
    CHECK(picker->SetName("bad name?"));
    CHECK(!picker->IsReady() && !picker->ErrorMessage().IsEmpty());

    // 빈 이름은 오류 줄 없이 거짓이다.
    const uint32 before = log.calls;
    CHECK(picker->SetName(""));
    CHECK(!picker->IsReady() && picker->ErrorMessage().IsEmpty());
    CHECK(log.calls == before + 1 && !log.ready && log.path.View() == "/Game/B/");
}

TEST(AssetPathPicker_RevisionRebuild) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PathPickerScene fixture(env);
    REQUIRE(fixture.ready);

    PathLog log(env.allocator);
    PathPickerConfig config{.mode = PathPickerMode::Folder, .initialFolder = "/Game/A"};
    config.onChanged = log.Callback();
    auto picker = fixture.Make(env, Move(config));
    REQUIRE(picker);
    const ui::Geometry geometry = ui::Geometry::Root({450, 450}, {1, 0, 0, 1, 0, 0});

    // 새 폴더는 배치(Revision 비교) 뒤에 고를 수 있다.
    REQUIRE(fixture.scene.session.AddFolder("/Game/C/Fresh"));
    CHECK(picker->SelectFolder("/Game/C/Fresh").Error() == ErrorCode::NotFound);
    REQUIRE(picker->Arrange(geometry));
    REQUIRE(picker->SelectFolder("/Game/C/Fresh"));
    CHECK(log.path.View() == "/Game/C/Fresh");

    // 고른 폴더가 사라지면 가장 가까운 조상으로 옮기고 알린다.
    const uint32 before = log.calls;
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(fixture.scene.session.RemoveFolder("/Game/C/Fresh", report));
    REQUIRE(picker->Arrange(geometry));
    CHECK(picker->SelectedFolder() == "/Game/C" && picker->IsReady());
    CHECK(log.calls == before + 1 && log.path.View() == "/Game/C");
}

} // namespace asset_path_picker_tests_file

#endif
