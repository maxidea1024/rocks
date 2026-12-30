#include <Base/Compiler.h>

#include "../../../../../Core/Source/Runtime/Config/Tests/ConfigTestSupport.h"
#include "../Private/MaterialNodeFavorites.h"
#include "../Private/PlatformStats/MaterialPlatformChoice.h"
#include "../Private/PlatformStats/MaterialPlatforms.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "../Private/Preview/MaterialPreviewChoice.h"

#include <Base/InitializerList.h>
#include <EditorMaterial/EditorMaterial.module.generated.h>
#include <EditorMaterial/MaterialEditorSettings.generated.h>
#include <EditorMaterial/MaterialFavoriteSettings.generated.h>
#include <EditorMaterial/MaterialPlatformStatsSettings.generated.h>

// 미리보기 도형 고르기와 사용자 설정 시험이다(Docs/Design/MaterialEditor 6.2절 MED16, 6.3절 7):
// 처음 도형의 순서(머티리얼 메시 → 설정 → Sphere), 도형 표, 붙지 않은 설정은 자기 값, 붙으면 사용자
// 층에 쓰고 저장, 떼면 마지막 값.
namespace material_preview_choice_tests_file {

using namespace rocks;
using editor::MaterialEditorPreferences;
using editor::MaterialEditorSettings;
using editor::MaterialNodeFavorites;
using editor::MaterialPreviewChoice;
using editor::MaterialPreviewShape;
using editor::MaterialPreviewShapeInfo;
using test::config::ConfigFixture;
using test::config::ScratchTree;

namespace {

constexpr AssetId ChoiceMesh{Guid{0x4d50, 1}};
constexpr AssetId ChoiceOtherMesh{Guid{0x4d50, 2}};
constexpr const char* ChoiceUserFile = "User/Game/Config/Editor.json";

// 읽을 수만 있는 폴더다.
class ReadOnlyFiles final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        return inner_.Open(path, pathBytes, mode, out);
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return inner_.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return inner_.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return inner_.Stat(path, pathBytes, info);
    }

    platform::FileStatus MakeDirectory(const char*, usize) noexcept override {
        return platform::FileStatus{platform::FileCode::AccessDenied, 0};
    }

    platform::FileStatus Replace(const char*, usize, const char*, usize) noexcept override {
        return platform::FileStatus{platform::FileCode::AccessDenied, 0};
    }

private:
    platform::FileSystem& inner_ = platform::PhysicalFileSystem();
};

} // namespace

TEST(MaterialPreview_InitialChoice) {
    MaterialEditorSettings settings;
    CHECK(editor::InitialMaterialPreviewChoice({}, settings) == MaterialPreviewChoice{});

    settings.previewShape = MaterialPreviewShape::Cube;
    CHECK(editor::InitialMaterialPreviewChoice({}, settings) ==
          MaterialPreviewChoice{.shape = MaterialPreviewShape::Cube});

    // 고른 메시가 비었으면 Sphere다.
    settings.previewShape = MaterialPreviewShape::Mesh;
    CHECK(editor::InitialMaterialPreviewChoice({}, settings) == MaterialPreviewChoice{});
    settings.previewMesh = ChoiceMesh;
    CHECK(editor::InitialMaterialPreviewChoice({}, settings) ==
          (MaterialPreviewChoice{.shape = MaterialPreviewShape::Mesh, .mesh = ChoiceMesh}));

    // 머티리얼의 메시가 먼저다.
    CHECK(editor::InitialMaterialPreviewChoice(ChoiceOtherMesh, settings) ==
          (MaterialPreviewChoice{.shape = MaterialPreviewShape::Mesh, .mesh = ChoiceOtherMesh}));
}

// 표는 enum 순서이고, 도형마다 이름·아이콘이 있다. 엔진 메시 경로는 Mesh에만 없다.
TEST(MaterialPreview_ShapeTable) {
    const Span<const MaterialPreviewShapeInfo> rows = editor::MaterialPreviewShapes();
    REQUIRE(rows.Size() == static_cast<usize>(MaterialPreviewShape::Mesh) + 1);
    for (usize index = 0; index < rows.Size(); ++index) {
        const MaterialPreviewShapeInfo& row = rows[index];
        CHECK(static_cast<usize>(row.shape) == index);
        CHECK(!row.label.Source().IsEmpty() && !(row.icon == ui::VectorImageKey{}));
        CHECK(row.path.IsEmpty() == (row.shape == MaterialPreviewShape::Mesh));
        CHECK(&editor::MaterialPreviewShapeInfoOf(row.shape) == &row);
    }
}

TEST(MaterialPreview_PreferencesDetached) {
    MaterialEditorPreferences preferences;
    REQUIRE(preferences.SetPreview({.shape = MaterialPreviewShape::Mesh, .mesh = ChoiceMesh}));
    CHECK(preferences.Values().previewShape == MaterialPreviewShape::Mesh);
    CHECK(preferences.Values().previewMesh == ChoiceMesh);

    // 기본 도형을 골라도 마지막에 고른 메시는 남는다.
    REQUIRE(preferences.SetPreview({.shape = MaterialPreviewShape::Plane}));
    CHECK(preferences.Values().previewShape == MaterialPreviewShape::Plane);
    CHECK(preferences.Values().previewMesh == ChoiceMesh);

    CHECK(preferences.Values().livePreview);
    REQUIRE(preferences.SetLivePreview(false));
    CHECK(!preferences.Values().livePreview);
    CHECK(preferences.Values().previewSlots == 1);
    REQUIRE(preferences.SetPreviewSlots(0));
    CHECK(preferences.Values().previewSlots == 0);
}

// 모든 도형이 설정 글자를 거쳐 같은 값으로 돌아오고 사용자 파일에 남는다.
TEST(MaterialPreview_PreferencesSave) {
    SystemAllocator allocator;
    ScratchTree tree;
    REQUIRE(tree.Make());
    const String engine = tree.Path(allocator, "Engine");
    const String project = tree.Path(allocator, "Game");
    const String user = tree.Path(allocator, "User");
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.engineDir = engine.View();
    options.projectDir = project.View();
    options.projectName = "Game";
    options.userDataDir = user.View();
    ConfigFixture fixture(test::config::DevelopmentRules(options));
    REQUIRE(generated::EditorMaterial::RegisterModuleTypes(fixture.registration));
    REQUIRE(fixture.Context().RegisterSettings<MaterialEditorSettings>());
    REQUIRE(fixture.Context().Sync());

    MaterialEditorPreferences preferences;
    REQUIRE(preferences.Attach(fixture.Context(), platform::PhysicalFileSystem()));
    const MaterialEditorSettings& stored = fixture.Context().Get<MaterialEditorSettings>();
    bool exists = false;
    REQUIRE(preferences.SetPreview({.shape = MaterialPreviewShape::Sphere}));
    (void)tree.Read(allocator, ChoiceUserFile, &exists);
    CHECK(!exists);

    for (usize index = editor::MaterialPreviewShapes().Size(); index > 0; --index) {
        const MaterialPreviewShape shape = editor::MaterialPreviewShapes()[index - 1].shape;
        const bool isMesh = shape == MaterialPreviewShape::Mesh;
        REQUIRE(preferences.SetPreview({.shape = shape, .mesh = isMesh ? ChoiceMesh : AssetId{}}));
        CHECK(stored.previewShape == shape);
        CHECK(stored.previewMesh == ChoiceMesh);
    }

    REQUIRE(preferences.SetPreview({.shape = MaterialPreviewShape::Cube}));
    const String saved = tree.Read(allocator, ChoiceUserFile, &exists);
    CHECK(exists);
    CHECK(saved.View().Contains("\"MaterialEditor\"") && saved.View().Contains("Cube"));
    REQUIRE(preferences.SetLivePreview(false));
    CHECK(!stored.livePreview);
    const String live = tree.Read(allocator, ChoiceUserFile, &exists);
    CHECK(live.View().Contains("livePreview") && live.View().Contains("Cube"));
    // 노드 그림은 처음에 움직이지 않고, 편집마다 모두 다시 만든다.
    CHECK(!stored.realtimeNodes && stored.allNodePreviews);
    REQUIRE(preferences.SetRealtimeNodes(true) && preferences.SetAllNodePreviews(false));
    CHECK(stored.realtimeNodes && !stored.allNodePreviews);
    const String nodes = tree.Read(allocator, ChoiceUserFile, &exists);
    CHECK(nodes.View().Contains("realtimeNodes") && nodes.View().Contains("allNodePreviews"));

    // 그래프 정리 값은 처음에 꺼져 있다(13.3절).
    CHECK(!stored.hideUnrelatedNodes && !stored.hideUnconnectedPins);
    REQUIRE(preferences.SetHideUnrelatedNodes(true) && preferences.SetHideUnconnectedPins(true));
    CHECK(stored.hideUnrelatedNodes && stored.hideUnconnectedPins);
    const String cleaned = tree.Read(allocator, ChoiceUserFile, &exists);
    CHECK(cleaned.View().Contains("hideUnrelatedNodes") &&
          cleaned.View().Contains("hideUnconnectedPins"));

    // 슬롯 비트는 64칸을 모두 쓴다. 빈 값도 0번 하나와 다른 값이다.
    constexpr uint64 HighestSlot = uint64{1} << 63;
    for (const uint64 slots : {uint64{0b101}, HighestSlot | 1, uint64{0}}) {
        REQUIRE(preferences.SetPreviewSlots(slots));
        CHECK(stored.previewSlots == slots);
        MaterialEditorPreferences next;
        REQUIRE(next.Attach(fixture.Context(), platform::PhysicalFileSystem()));
        CHECK(next.Values().previewSlots == slots);
    }

    const String slotted = tree.Read(allocator, ChoiceUserFile, &exists);
    CHECK(slotted.View().Contains("previewSlots"));

    // 떼면 마지막 값이 남는다.
    preferences.Detach();
    CHECK(preferences.Values().previewShape == MaterialPreviewShape::Cube);
    CHECK(preferences.Values().previewMesh == ChoiceMesh);
}

// 즐겨 찾는 노드도 같은 파일에 남는다. 없는 종류의 이름도 그대로고, 떼면 마지막 목록이 남는다.
TEST(MaterialNodeFavorites_Save) {
    SystemAllocator allocator;
    MaterialNodeFavorites favorites(allocator);
    ScratchTree tree;
    REQUIRE(tree.Make());
    const String engine = tree.Path(allocator, "Engine");
    const String project = tree.Path(allocator, "Game");
    const String user = tree.Path(allocator, "User");
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.engineDir = engine.View();
    options.projectDir = project.View();
    options.projectName = "Game";
    options.userDataDir = user.View();
    {
        ConfigFixture fixture(test::config::DevelopmentRules(options));
        REQUIRE(generated::EditorMaterial::RegisterModuleTypes(fixture.registration));
        REQUIRE(fixture.Context().RegisterSettings<editor::MaterialFavoriteSettings>());
        REQUIRE(fixture.Context().Sync());
        REQUIRE(favorites.Attach(fixture.Context(), platform::PhysicalFileSystem()));
        CHECK(favorites.Types().IsEmpty());
        REQUIRE(favorites.Set("Material.Multiply", true) &&
                favorites.Set("Material.NoSuchNode", true) && favorites.Set("Material.Add", true));
        REQUIRE(favorites.Types().Size() == 3);
        CHECK(favorites.Types()[1].View() == "Material.NoSuchNode");
        const uint64 revision = favorites.Revision();
        REQUIRE(favorites.Set("Material.Add", true));
        CHECK(favorites.Revision() == revision);
        REQUIRE(favorites.Set("Material.Multiply", false));
        CHECK(!favorites.Contains("Material.Multiply") && favorites.Contains("Material.Add"));

        bool exists = false;
        const String saved = tree.Read(allocator, ChoiceUserFile, &exists);
        CHECK(exists && saved.View().Contains("\"MaterialFavorites\"") &&
              saved.View().Contains("Material.NoSuchNode") &&
              !saved.View().Contains("Material.Multiply"));
        REQUIRE(favorites.Set("Material.NoSuchNode", false));
        favorites.Detach();
    }

    CHECK(favorites.Types().Size() == 1 && favorites.Contains("Material.Add"));
    {
        // 저장하지 못해도 이번 실행의 목록은 바뀌고 열린 화면이 그것을 안다.
        ConfigFixture fixture(test::config::DevelopmentRules(options));
        REQUIRE(generated::EditorMaterial::RegisterModuleTypes(fixture.registration));
        REQUIRE(fixture.Context().RegisterSettings<editor::MaterialFavoriteSettings>());
        REQUIRE(fixture.Context().Sync());
        ReadOnlyFiles files;
        MaterialNodeFavorites unsaved(allocator);
        REQUIRE(unsaved.Attach(fixture.Context(), files));
        const uint64 revision = unsaved.Revision();
        CHECK(!unsaved.Set("Material.Constant", true));
        CHECK(unsaved.Contains("Material.Constant") && unsaved.Revision() != revision);
        unsaved.Detach();
    }

    // 하나 남은 이름을 빼면 빈 목록이다.
    REQUIRE(favorites.Set("Material.Add", false));
    CHECK(favorites.Types().IsEmpty());
}

#if ROCKS_WITH_EDITOR_DATA
// Platform Stats에서 고른 형식은 처음 값과 다른 것만 남고, 품질은 값마다 남는다. 떼면 마지막
// 값이다.
TEST(MaterialPlatformChoice_Save) {
    SystemAllocator allocator;
    editor::MaterialPlatform drawn;
    editor::MaterialPlatform other;
    REQUIRE(shader::SetShaderFormatFactsId(drawn.facts, "D3D12_SM6") &&
            shader::SetShaderFormatFactsId(other.facts, "VULKAN_SM5"));
    drawn.canCompile = drawn.isShownByDefault = true;
    other.canCompile = true;
    editor::MaterialPlatformChoice choice(allocator);
    ScratchTree tree;
    REQUIRE(tree.Make());
    const String engine = tree.Path(allocator, "Engine");
    const String project = tree.Path(allocator, "Game");
    const String user = tree.Path(allocator, "User");
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.engineDir = engine.View();
    options.projectDir = project.View();
    options.projectName = "Game";
    options.userDataDir = user.View();
    {
        ConfigFixture fixture(test::config::DevelopmentRules(options));
        REQUIRE(generated::EditorMaterial::RegisterModuleTypes(fixture.registration));
        REQUIRE(fixture.Context().RegisterSettings<editor::MaterialPlatformStatsSettings>());
        REQUIRE(fixture.Context().Sync());
        REQUIRE(choice.Attach(fixture.Context(), platform::PhysicalFileSystem()));
        const uint64 revision = choice.Revision();
        REQUIRE(choice.Show(drawn, false) && choice.Show(other, true) &&
                choice.Show(material::MaterialQualityLevel::Epic, true) &&
                choice.SetDerivedInstances(editor::MaterialDerivedInstanceStats::Compile));
        CHECK(!choice.IsShown(drawn) && choice.IsShown(other));
        CHECK(choice.IsShown(material::MaterialQualityLevel::Epic));
        CHECK(choice.Revision() > revision);

        bool exists = false;
        const String saved = tree.Read(allocator, ChoiceUserFile, &exists);
        CHECK(exists && saved.View().Contains("\"MaterialPlatformStats\"") &&
              saved.View().Contains("D3D12_SM6") && saved.View().Contains("VULKAN_SM5") &&
              saved.View().Contains("epicQuality"));

        // 다른 창의 등록이 같은 값을 읽는다.
        editor::MaterialPlatformChoice next(allocator);
        REQUIRE(next.Attach(fixture.Context(), platform::PhysicalFileSystem()));
        CHECK(!next.IsShown(drawn) && next.IsShown(other));
        CHECK(next.DerivedInstances() == editor::MaterialDerivedInstanceStats::Compile);
        next.Detach();

        // 시험 삼아 고르는 동안은 파일에 쓰지 않는다.
        choice.BeginTrial();
        REQUIRE(choice.Show(material::MaterialQualityLevel::Low, true));
        CHECK(tree.Read(allocator, ChoiceUserFile, &exists).View() == saved.View());
        choice.EndTrial();
        CHECK(!choice.IsShown(material::MaterialQualityLevel::Low) && !choice.IsShown(drawn));
        choice.Detach();
    }

    CHECK(!choice.IsShown(drawn) && choice.IsShown(other));
    CHECK(choice.IsShown(material::MaterialQualityLevel::Epic) &&
          choice.IsShown(material::MaterialQualityLevel::High));
}
#endif // ROCKS_WITH_EDITOR_DATA

} // namespace material_preview_choice_tests_file
