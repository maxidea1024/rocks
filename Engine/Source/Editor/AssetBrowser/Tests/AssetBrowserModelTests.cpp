#include "../../../Developer/AssetDatabase/Tests/PluginTypeTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Model/AssetBrowserModel.h"

#include <Base/Compiler.h>
#include <AssetTestFixtures/ValueAssets.generated.h>
#include <AssetTestFixtures/ValueAssets.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// Asset Browser 화면 모델 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a3·
// ST8a4): 디스크 임시 프로젝트 세션(EditorAssetSessionTestSupport의 장면)에서 모델을 만든다. 마운트
// 뿌리 순서(게임 위)·뿌리 이름, 대소문자만 다른 같은 폴더가 한 폴더, 자식 정렬(이름 순), 두 키
// 공간(폴더·에셋 — 0·All 아님·서로 다름·역조회), 폴더 목록(하위 폴더 먼저 + 바로 아래 에셋), 검색
// (대소문자 무시·아래 전부·에셋만), 형식 필터(이름 OR), 정렬(Name 내림은 묶음마다 역순·Path),
// Show Engine Content, 조상·경로, 모르는 번호 거부, 형식 등록부 이름·Type 정렬·같은 이름 2차
// 키·필터 모드 엔진 숨김, 종류 등록부(표시 이름·아이콘·범주, 표시 이름 Type 정렬, 색인에 없는 종류
// 형식 칸, 놓은 뒤 되돌림 — 33장 ST8d1), revision 뒤 다시 만들기(키 유지·사라진 폴더).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_browser_model_tests_file {

using namespace rocks::editor_session_test;
using asset_fixture::SimpleAsset;
using editor::AssetBrowserAllViewKey;
using editor::AssetBrowserFolder;
using editor::AssetBrowserModel;
using editor::AssetBrowserNoFolder;
using editor::AssetBrowserQuery;
using editor::AssetBrowserSortColumn;
using editor::AssetBrowserType;
using editor::AssetBrowserViewEntry;
using editor::AssetDeleteMode;
using editor::AssetOperationReport;
using editor::UnknownAssetTypeName;

namespace {

constexpr uint64 PropAId = 3300;
constexpr uint64 PropBId = 3301;
constexpr uint64 ZetaId = 3302;
constexpr uint64 AlphaId = 3303;
constexpr uint64 SubEId = 3304;
constexpr uint64 SubFId = 3305;
constexpr uint64 RockAId = 3306;
constexpr uint64 StoneId = 3307;
constexpr uint64 RockBId = 3308;
constexpr uint64 EngineRockId = 3309;
constexpr uint64 RockId = 3310;
constexpr uint64 Rock2Id = 3311;
constexpr uint64 Rock10Id = 3312;

// type 패키지를 text에 만들어 저장한다(SessionScene::CreateSaved의 형식 지정판).
bool CreateTyped(SessionScene& scene, StringView text, TypeId type, uint64 id) noexcept {
    auto path = ParseLogicalPath(scene.allocator, text);
    auto scope = scene.session.BeginWrite();
    return path && scope && scene.session.Packages().Create(path.Value(), type, FixedId(id)) &&
           scene.session.Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
}

StringView PathOf(const AssetBrowserModel& model, uint32 folder) noexcept {
    const AssetBrowserFolder* found = model.Folder(folder);
    return found != nullptr ? found->path.View() : StringView();
}

// 목록 키의 표시 이름이다(폴더면 폴더 이름, 에셋이면 에셋 이름, 모르면 빈 값).
StringView NameOf(const AssetBrowserModel& model, uint64 key) noexcept {
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    if (!entry.IsValid()) {
        return StringView();
    }

    return entry.folder ? model.Folder(entry.index)->Name() : model.ItemAt(entry.index).Name();
}

// 장면: /Game/Props/A, /Game/props/B(같은 폴더), /Game/Zeta/C, /Game/Alpha/D, /Game/Props/Sub/E.
bool PrepareScene(AssetEnv& env, SessionScene& scene) noexcept {
    return scene.Prepare(env, nullptr) && scene.Open(env) &&
           scene.CreateSaved("/Game/Props/A", PropAId) &&
           scene.CreateSaved("/Game/props/B", PropBId) &&
           scene.CreateSaved("/Game/Zeta/C", ZetaId) &&
           scene.CreateSaved("/Game/Alpha/D", AlphaId) &&
           scene.CreateSaved("/Game/Props/Sub/E", SubEId);
}

} // namespace

TEST(AssetBrowserModel_BuildsFolders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-model", "browser-model-engine");
    REQUIRE(PrepareScene(env, scene));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    // 뿌리: 게임이 위, 엔진은 에셋이 없어도 배치의 마운트라 있다. 뿌리 이름은 Content·Engine이다.
    REQUIRE(model.RootCount() == 2);
    CHECK(PathOf(model, model.RootAt(0)) == "/Game" && PathOf(model, model.RootAt(1)) == "/Engine");
    CHECK(model.Folder(model.RootAt(0))->Name() == "Content" &&
          model.Folder(model.RootAt(1))->Name() == "Engine");
    CHECK(model.ItemCount() == 5);

    // 대소문자만 다른 Props·props는 한 폴더다(Game·Engine·Alpha·Props·Sub·Zeta).
    CHECK(model.FolderCount() == 6);
    const uint32 props = model.FindFolderByPath("/Game/Props");
    REQUIRE(props != AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/game/PROPS") == props);
    CHECK(model.FindFolderByKey(model.Folder(props)->key.View()) == props);
    CHECK(model.FindFolderByPath("/Game/Missing") == AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/Engine") == model.RootAt(1));

    // 자식은 이름 순이다.
    const AssetBrowserFolder* game = model.Folder(model.RootAt(0));
    REQUIRE(game != nullptr && game->children.Size() == 3);
    CHECK(model.Folder(game->children[0])->Name() == "Alpha" && game->children[1] == props &&
          model.Folder(game->children[2])->Name() == "Zeta");
    const AssetBrowserFolder* propsFolder = model.Folder(props);
    REQUIRE(propsFolder != nullptr && propsFolder->children.Size() == 1);
    const uint32 sub = propsFolder->children[0];
    CHECK(PathOf(model, sub) == "/Game/Props/Sub" && propsFolder->parent == model.RootAt(0));

    // 폴더 목록: 하위 폴더가 먼저, 바로 아래 에셋이 이름 순으로 뒤다(Sub/E는 없다).
    Array<uint64> shown(env.allocator);
    REQUIRE(model.Collect({.folder = props}, shown));
    REQUIRE(shown.Size() == 3);
    CHECK(NameOf(model, shown[0]) == "Sub" && NameOf(model, shown[1]) == "A" &&
          NameOf(model, shown[2]) == "B");
    // All은 보이는 뿌리만이다.
    REQUIRE(model.Collect({}, shown));
    CHECK(shown.Size() == 2 && shown[0] == game->viewKey);

    // 두 키 공간: 0·All이 아니고 서로 다르며 역조회된다.
    Array<uint64> keys(env.allocator);
    for (uint32 folder = 0; folder < model.FolderCount(); ++folder) {
        const uint64 viewKey = model.Folder(folder)->viewKey;
        const AssetBrowserViewEntry entry = model.FindEntryByViewKey(viewKey);
        CHECK(viewKey != 0 && viewKey != AssetBrowserAllViewKey &&
              model.FindFolderByViewKey(viewKey) == folder && entry.folder &&
              entry.index == folder);
        REQUIRE(keys.TryPushBack(viewKey));
    }

    for (usize item = 0; item < model.ItemCount(); ++item) {
        const uint64 viewKey = model.ItemAt(item).viewKey;
        const AssetBrowserViewEntry entry = model.FindEntryByViewKey(viewKey);
        CHECK(viewKey != 0 && viewKey != AssetBrowserAllViewKey && entry.IsValid() &&
              !entry.folder && entry.index == item &&
              model.FindFolderByViewKey(viewKey) == AssetBrowserNoFolder);
        REQUIRE(keys.TryPushBack(viewKey));
    }

    bool distinct = true;
    for (usize i = 0; i < keys.Size(); ++i) {
        for (usize j = i + 1; j < keys.Size(); ++j) {
            distinct = distinct && keys[i] != keys[j];
        }
    }

    CHECK(distinct);
    CHECK(!model.FindEntryByViewKey(0).IsValid() &&
          !model.FindEntryByViewKey(AssetBrowserAllViewKey).IsValid());

    // 형식 등록부가 없으면 모두 Unknown 형식 하나다.
    REQUIRE(model.TypeCount() == 1);
    CHECK(model.Type(0).name.View() == UnknownAssetTypeName && model.Type(0).count == 5);

    // 조상·경로다.
    CHECK(model.IsBelow(sub, props) && model.IsBelow(sub, sub) &&
          model.IsBelow(sub, AssetBrowserNoFolder) && !model.IsBelow(props, sub));
    Array<uint32> path(env.allocator);
    REQUIRE(model.PathTo(sub, path));
    CHECK(path.Size() == 3 && path[0] == model.RootAt(0) && path[1] == props && path[2] == sub);

    // 모르는 번호는 거부한다.
    const auto unknownFolder = static_cast<uint32>(model.FolderCount());
    const Result<void> unknown = model.Collect({.folder = unknownFolder}, shown);
    CHECK(!unknown && unknown.Error() == ErrorCode::InvalidArgument && shown.IsEmpty());
    CHECK(!model.PathTo(unknownFolder, path));
    CHECK(model.Folder(unknownFolder) == nullptr);
    CHECK(model.FindFolderByViewKey(0) == AssetBrowserNoFolder);
}

TEST(AssetBrowserModel_CollectQueries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-query", "browser-query-engine");
    REQUIRE(PrepareScene(env, scene));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    const uint32 props = model.FindFolderByPath("/Game/Props");
    REQUIRE(props != AssetBrowserNoFolder);
    Array<uint64> shown(env.allocator);

    // 검색: 대소문자 무시 부분 일치, 그 폴더 아래 전부, 에셋만이다.
    REQUIRE(model.Collect({.search = "e"}, shown));
    CHECK(shown.Size() == 1 && NameOf(model, shown[0]) == "E");
    REQUIRE(model.Collect({.folder = props, .search = "b"}, shown));
    CHECK(shown.Size() == 1 && NameOf(model, shown[0]) == "B");
    REQUIRE(model.Collect({.folder = props, .search = "C"}, shown));
    CHECK(shown.IsEmpty());
    // 폴더 이름은 검색되지 않는다(Props 아래 Sub — 에셋만).
    REQUIRE(model.Collect({.search = "Sub"}, shown));
    CHECK(shown.IsEmpty());

    // 형식 필터: 이름 OR이다. 없는 형식 이름은 아무것도 보이지 않는다.
    const StringView unknown[] = {UnknownAssetTypeName};
    REQUIRE(model.Collect({.folder = props, .types = unknown}, shown));
    CHECK(shown.Size() == 3);
    const StringView missing[] = {"Material"};
    REQUIRE(model.Collect({.types = missing}, shown));
    CHECK(shown.IsEmpty());
    const StringView either[] = {"Material", UnknownAssetTypeName};
    REQUIRE(model.Collect({.types = either}, shown));
    CHECK(shown.Size() == 5);

    // Name 내림은 폴더 묶음·에셋 묶음 안에서 각각 오름의 역순이다(폴더가 늘 먼저).
    Array<uint64> ascending(env.allocator);
    REQUIRE(model.Collect({.folder = props}, ascending));
    REQUIRE(model.Collect({.folder = props, .ascending = false}, shown));
    REQUIRE(shown.Size() == 3);
    CHECK(shown[0] == ascending[0] && shown[1] == ascending[2] && shown[2] == ascending[1]);

    // Path 정렬: 아래 전부를 경로 순으로(Props/A, props/B, Props/Sub/E).
    REQUIRE(model.Collect(
        {.folder = props, .search = "", .types = unknown, .sort = AssetBrowserSortColumn::Path},
        shown));
    REQUIRE(shown.Size() == 3);
    CHECK(NameOf(model, shown[0]) == "A" && NameOf(model, shown[1]) == "B" &&
          NameOf(model, shown[2]) == "E");

    // Show Engine Content를 끄면 /Engine 뿌리가 All에서 빠진다.
    REQUIRE(model.Collect({.showEngine = false}, shown));
    CHECK(shown.Size() == 1 && shown[0] == model.Folder(model.RootAt(0))->viewKey);
}

// 이름 끝의 숫자는 값이다(Docs/Design/Localization 5.11절 "이름 순서" — 폴더 트리, 이름 열·경로 열,
// 내림).
TEST(AssetBrowserModel_NumbersSortByValue) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-numbers", "browser-numbers-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    REQUIRE(scene.CreateSaved("/Game/Rock10", Rock10Id));
    REQUIRE(scene.CreateSaved("/Game/rock2", Rock2Id));
    REQUIRE(scene.CreateSaved("/Game/Rock", RockId));
    REQUIRE(scene.session.AddFolder("/Game/Level10"));
    REQUIRE(scene.session.AddFolder("/Game/Level2"));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    const uint32 game = model.RootAt(0);
    const AssetBrowserFolder* folder = model.Folder(game);
    REQUIRE(folder != nullptr && folder->children.Size() == 2);
    CHECK(model.Folder(folder->children[0])->Name() == "Level2");
    CHECK(model.Folder(folder->children[1])->Name() == "Level10");

    Array<uint64> shown(env.allocator);
    const auto shows = [&](Span<const StringView> names) noexcept {
        bool same = shown.Size() == names.Size();
        for (usize index = 0; same && index < names.Size(); ++index) {
            same = NameOf(model, shown[index]) == names[index];
        }

        return same;
    };
    const StringView ascending[] = {"Level2", "Level10", "Rock", "rock2", "Rock10"};
    REQUIRE(model.Collect({.folder = game}, shown));
    CHECK(shows(ascending));
    const StringView descending[] = {"Level10", "Level2", "Rock10", "rock2", "Rock"};
    REQUIRE(model.Collect({.folder = game, .ascending = false}, shown));
    CHECK(shows(descending));
    const StringView unknown[] = {UnknownAssetTypeName};
    const StringView byPath[] = {"Rock", "rock2", "Rock10"};
    REQUIRE(model.Collect({.folder = game, .types = unknown, .sort = AssetBrowserSortColumn::Path},
                          shown));
    CHECK(shows(byPath));
}

TEST(AssetBrowserModel_TypesAndEngine) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-types", "browser-types-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    // 같은 이름 Rock이 세 폴더(엔진 하나)에, 형식은 EditableAsset·SimpleAsset 둘이다.
    REQUIRE(CreateTyped(scene, "/Game/A/Rock", GeneratedType<EditableAsset>::Id(), RockAId));
    REQUIRE(CreateTyped(scene, "/Game/A/Stone", GeneratedType<SimpleAsset>::Id(), StoneId));
    REQUIRE(CreateTyped(scene, "/Game/B/Rock", GeneratedType<SimpleAsset>::Id(), RockBId));
    REQUIRE(
        CreateTyped(scene, "/Engine/Base/Rock", GeneratedType<EditableAsset>::Id(), EngineRockId));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, &env.types));
    // 형식 등록부로 이름을 푼다(Unknown 아님 — 엔진 표에 없는 시험 형식이라 일반 아이콘).
    REQUIRE(model.TypeCount() == 2);
    for (uint32 at = 0; at < 2; ++at) {
        const AssetBrowserType& type = model.Type(at);
        CHECK(type.name.View() != UnknownAssetTypeName && !type.name.IsEmpty() && !type.hasKind &&
              type.icon == editor::UnknownAssetTypeIcon && type.label.View() == type.name.View() &&
              type.count == 2);
        CHECK(type.id == GeneratedType<EditableAsset>::Id() ||
              type.id == GeneratedType<SimpleAsset>::Id());
    }

    // 검색 결과의 같은 이름은 경로 비교 키 오름이다(방향과 무관 — 2차 키).
    Array<uint64> shown(env.allocator);
    const auto pathOf = [&model](uint64 key) noexcept {
        const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
        return entry.IsValid() && !entry.folder ? model.ItemAt(entry.index).path.View()
                                                : StringView();
    };
    for (const bool ascending : {true, false}) {
        REQUIRE(model.Collect({.search = "rock", .ascending = ascending}, shown));
        REQUIRE(shown.Size() == 3);
        CHECK(pathOf(shown[0]) == "/Engine/Base/Rock" && pathOf(shown[1]) == "/Game/A/Rock" &&
              pathOf(shown[2]) == "/Game/B/Rock");
    }

    // 필터 모드의 Show Engine Content 끔은 엔진 에셋을 뺀다.
    REQUIRE(model.Collect({.search = "rock", .showEngine = false}, shown));
    CHECK(shown.Size() == 2 && pathOf(shown[0]) == "/Game/A/Rock");
    const uint32 editable = model.Type(0).id == GeneratedType<EditableAsset>::Id() ? 0 : 1;
    const StringView editableName[] = {model.Type(editable).name.View()};
    REQUIRE(model.Collect({.types = editableName, .showEngine = false}, shown));
    CHECK(shown.Size() == 1 && pathOf(shown[0]) == "/Game/A/Rock");
    REQUIRE(model.Collect({.types = editableName}, shown));
    CHECK(shown.Size() == 2);

    // Type 정렬: 형식 이름(대소문자 무시) 순, 내림은 역순이다.
    const uint32 folderA = model.FindFolderByPath("/Game/A");
    REQUIRE(folderA != AssetBrowserNoFolder);
    REQUIRE(model.Collect({.folder = folderA, .sort = AssetBrowserSortColumn::Type}, shown));
    REQUIRE(shown.Size() == 2);
    const auto typeOf = [&model](uint64 key) noexcept {
        return model.Type(model.ItemAt(model.FindEntryByViewKey(key).index).type).name.View();
    };
    CHECK(CompareIgnoringAsciiCase(typeOf(shown[0]), typeOf(shown[1])) < 0);
    const uint64 first = shown[0];
    REQUIRE(model.Collect(
        {.folder = folderA, .sort = AssetBrowserSortColumn::Type, .ascending = false}, shown));
    CHECK(shown.Size() == 2 && shown[1] == first);

    // 종류 등록부: 종류가 있는 형식은 표시 이름·아이콘·범주를 쓰고 Type 정렬도 표시 이름 순이다.
    // 색인에 없는 종류 형식도 칸이 생긴다(count 0 — Filters 메뉴용).
    editor::AssetKindRegistry kinds(env.allocator, &env.types);
    auto editableKind =
        kinds.Register({.type = GeneratedType<EditableAsset>::Id(),
                        .displayName = Text::FromValue("Zz Editable"),
                        .icon = ui::VectorImageKey::FromPath("AssetBrowser/DataAsset"),
                        .tint = ui::ThemeSlot::AccentYellow,
                        .categories = editor::AssetCategoryBit(editor::AssetCategory::Input),
                        .open = {},
                        .lease = {}});
    auto valueKind = kinds.Register({.type = GeneratedType<asset_fixture::ValueAsset>::Id(),
                                     .displayName = Text::FromValue("Value"),
                                     .icon = {},
                                     .tint = ui::ThemeSlot::Foreground,
                                     .categories = 0,
                                     .open = {},
                                     .lease = {}});
    REQUIRE(editableKind);
    REQUIRE(valueKind);
    REQUIRE(model.Rebuild(scene.session, &env.types, &kinds));
    REQUIRE(model.TypeCount() == 3);
    const AssetBrowserType& editableType = model.Type(editable);
    CHECK(editableType.hasKind && editableType.label.View() == "Zz Editable" &&
          editableType.icon == ui::VectorImageKey::FromPath("AssetBrowser/DataAsset") &&
          editableType.tint == ui::ThemeSlot::AccentYellow &&
          editableType.categories == editor::AssetCategoryBit(editor::AssetCategory::Input) &&
          editableType.name.View() == editableName[0] && editableType.count == 2);
    const AssetBrowserType& valueType = model.Type(2);
    CHECK(valueType.id == GeneratedType<asset_fixture::ValueAsset>::Id() && valueType.hasKind &&
          valueType.count == 0 && valueType.label.View() == "Value" &&
          valueType.categories == editor::AssetCategoryBit(editor::AssetCategory::Misc) &&
          valueType.icon == editor::UnknownAssetTypeIcon);
    CHECK(!model.Type(1 - editable).hasKind);
    REQUIRE(model.Collect({.folder = folderA, .sort = AssetBrowserSortColumn::Type}, shown));
    REQUIRE(shown.Size() == 2);
    CHECK(shown[1] == first);

    // 종류를 놓으면 다음 Rebuild가 도구 이름과 일반 아이콘으로 되돌린다.
    editableKind.Value().Reset();
    REQUIRE(model.Rebuild(scene.session, &env.types, &kinds));
    CHECK(!model.Type(editable).hasKind && model.Type(editable).label.View() == editableName[0]);
    valueKind.Value().Reset();
}

// 풀지 못한 형식은 그 플러그인과 할 일을 안다(Docs/Design/BuildTargets 3.15절 BD64). 푼 형식과 어느
// 플러그인의 것도 아닌 형식에는 까닭이 없다.
TEST(AssetBrowserModel_UnknownTypeReason) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-unknown", "browser-unknown-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    REQUIRE(CreateTyped(scene, "/Game/Rock", GeneratedType<EditableAsset>::Id(), RockAId));
    REQUIRE(CreateTyped(scene, "/Game/Stone", GeneratedType<SimpleAsset>::Id(), StoneId));
    plugin_type_test::PluginTypeScene stones(env.allocator, "browser-unknown-plugin",
                                             GeneratedType<EditableAsset>::Id(),
                                             PluginTypeState::Disabled);
    REQUIRE(stones.ready);
    scene.session.SetPlugins(stones.plugins, *stones.loader);

    AssetBrowserModel unknown(env.allocator);
    REQUIRE(unknown.Rebuild(scene.session, nullptr));
    const uint32 owned = unknown.FindTypeIndex(GeneratedType<EditableAsset>::Id());
    const uint32 other = unknown.FindTypeIndex(GeneratedType<SimpleAsset>::Id());
    REQUIRE(owned != editor::AssetBrowserNoType && other != editor::AssetBrowserNoType);
    CHECK(unknown.Type(owned).name.View() == UnknownAssetTypeName &&
          unknown.Type(other).name.View() == UnknownAssetTypeName &&
          unknown.Type(other).unknownReason.IsEmpty());
    auto reason = ResolveText(unknown.Type(owned).unknownReason, TextContextSnapshot::Source());
    REQUIRE(reason);
    CHECK(reason.Value().value.View() ==
          "This asset needs the Stones and Moss plugin, which this project turns off. Turn it on "
          "in Quarry.rocksproject and restart the editor.");

    AssetBrowserModel known(env.allocator);
    REQUIRE(known.Rebuild(scene.session, &env.types));
    const uint32 resolved = known.FindTypeIndex(GeneratedType<EditableAsset>::Id());
    REQUIRE(resolved != editor::AssetBrowserNoType);
    CHECK(known.Type(resolved).unknownReason.IsEmpty());
}

TEST(AssetBrowserModel_RebuildKeepsKeys) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-rebuild", "browser-rebuild-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    REQUIRE(scene.CreateSaved("/Game/Props/A", PropAId));
    REQUIRE(scene.CreateSaved("/Game/Props/Sub/E", SubEId));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(session, nullptr));
    const uint32 sub = model.FindFolderByPath("/Game/Props/Sub");
    REQUIRE(sub != AssetBrowserNoFolder);
    const uint64 subKey = model.Folder(sub)->viewKey;
    const uint64 propsKey = model.Folder(model.FindFolderByPath("/Game/Props"))->viewKey;
    Array<uint64> shown(env.allocator);
    REQUIRE(model.Collect({.folder = sub}, shown));
    REQUIRE(shown.Size() == 1);
    const uint64 eKey = shown[0];

    // 새 에셋: revision이 오르고 다시 만들어도 폴더·에셋 키가 그대로다.
    const uint64 revision = session.Revision();
    REQUIRE(scene.CreateSaved("/Game/Props/Sub/F", SubFId));
    CHECK(session.Revision() > revision);
    REQUIRE(model.Rebuild(session, nullptr));
    CHECK(model.FindFolderByViewKey(subKey) == model.FindFolderByPath("/Game/Props/Sub"));
    CHECK(model.FindFolderByViewKey(propsKey) == model.FindFolderByPath("/Game/Props"));
    REQUIRE(model.Collect({.folder = model.FindFolderByViewKey(subKey)}, shown));
    CHECK(shown.Size() == 2 && shown[0] == eKey && NameOf(model, shown[1]) == "F");
    CHECK(model.TypeCount() == 1 && model.Type(0).count == 3);

    // 에셋을 모두 지워도 폴더는 빈 채 남는다(디스크 디렉터리 — 색인 폴더, UE와 같다).
    AssetOperationReport report(env.allocator);
    REQUIRE(session.Delete("/Game/Props/Sub/E", AssetDeleteMode::Normal, report));
    REQUIRE(session.Delete("/Game/Props/Sub/F", AssetDeleteMode::Normal, report));
    REQUIRE(model.Rebuild(session, nullptr));
    CHECK(model.FindFolderByViewKey(subKey) == model.FindFolderByPath("/Game/Props/Sub"));
    CHECK(!model.FindEntryByViewKey(eKey).IsValid());
    REQUIRE(model.Collect({.folder = model.FindFolderByViewKey(subKey)}, shown));
    CHECK(shown.IsEmpty());
    CHECK(model.Type(0).count == 1);

    // 폴더가 사라지면(이름 바꾸기) 그 키는 더 찾지 못한다(본체는 남은 가장 가까운 부모로 간다).
    REQUIRE(session.Rename("/Game/Props/Sub", "Other", report));
    REQUIRE(model.Rebuild(session, nullptr));
    CHECK(model.FindFolderByPath("/Game/Props/Sub") == AssetBrowserNoFolder);
    CHECK(model.FindFolderByViewKey(subKey) == AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/Game/Props/Other") != AssetBrowserNoFolder);
    CHECK(model.FindFolderByViewKey(propsKey) == model.FindFolderByPath("/Game/Props"));

    // 모두 지워도 빈 폴더는 남는다(Game·Engine·Props·Other).
    REQUIRE(session.Delete("/Game/Props/A", AssetDeleteMode::Normal, report));
    REQUIRE(model.Rebuild(session, nullptr));
    CHECK(model.FolderCount() == 4 && model.ItemCount() == 0);
}

// 빈 폴더(33.12절 4): 세션 AddFolder로 만든 폴더(조상 포함)가 패키지 없이 보이고, 패키지 경로
// 폴더와 같은 키는 하나이며, 자식 정렬·폴더 목록에 들어간다.
TEST(AssetBrowserModel_EmptyFolders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-empty-folders", "browser-empty-folders-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    REQUIRE(scene.CreateSaved("/Game/Props/A", PropAId));
    REQUIRE(session.AddFolder("/Game/Empty/Deep"));
    REQUIRE(session.AddFolder("/Game/Props/New"));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(session, nullptr));
    // Game·Engine·Empty·Deep·Props·New.
    CHECK(model.FolderCount() == 6 && model.ItemCount() == 1);
    const uint32 empty = model.FindFolderByPath("/Game/Empty");
    const uint32 deep = model.FindFolderByPath("/Game/Empty/Deep");
    const uint32 props = model.FindFolderByPath("/Game/Props");
    REQUIRE(empty != AssetBrowserNoFolder && deep != AssetBrowserNoFolder &&
            props != AssetBrowserNoFolder);
    CHECK(model.Folder(deep)->parent == empty && model.Folder(empty)->parent == model.RootAt(0));
    const AssetBrowserFolder* game = model.Folder(model.RootAt(0));
    REQUIRE(game->children.Size() == 2);
    CHECK(game->children[0] == empty && game->children[1] == props);

    // 폴더 목록: Empty는 Deep 카드 하나, Props는 New 카드 뒤 에셋 A다.
    Array<uint64> shown(env.allocator);
    REQUIRE(model.Collect({.folder = empty}, shown));
    CHECK(shown.Size() == 1 && NameOf(model, shown[0]) == "Deep");
    REQUIRE(model.Collect({.folder = props}, shown));
    CHECK(shown.Size() == 2 && NameOf(model, shown[0]) == "New" && NameOf(model, shown[1]) == "A");

    // 다시 만들어도 키가 그대로다.
    const uint64 deepKey = model.Folder(deep)->viewKey;
    REQUIRE(model.Rebuild(session, nullptr));
    CHECK(model.FindFolderByViewKey(deepKey) == model.FindFolderByPath("/Game/Empty/Deep"));
}

// 새 에셋 임시 항목(33.12절 5): 폴더에 이름 짓는 중 항목을 넣는다. 폴더 목록에 보이고 pending이며
// 형식 개수는 세지 않는다. 있는 에셋·폴더 이름은 AlreadyExists, 잘못된 번호는 InvalidArgument다.
// 다시 만들면 빠진다(보기가 다시 넣는다).
TEST(AssetBrowserModel_PendingItem) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "browser-pending-item", "browser-pending-item-engine");
    REQUIRE(scene.Prepare(env, nullptr));
    REQUIRE(scene.Open(env));
    EditorAssetSession& session = scene.session;
    REQUIRE(scene.CreateSaved("/Game/Props/A", PropAId));
    REQUIRE(session.AddFolder("/Game/Props/Sub"));

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(session, nullptr));
    const uint32 props = model.FindFolderByPath("/Game/Props");
    REQUIRE(props != AssetBrowserNoFolder && model.ItemCount() == 1);
    const uint32 cell = model.ItemAt(0).type;
    CHECK(model.FindTypeIndex(model.Type(cell).id) == cell);
    CHECK(model.FindTypeIndex(TypeId{0x7777, 0x7}) == editor::AssetBrowserNoType);
    const uint32 count = model.Type(cell).count;

    auto added = model.AddPendingItem(props, "NewProp", cell);
    REQUIRE(added);
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(added.Value());
    REQUIRE(entry.IsValid() && !entry.folder);
    CHECK(model.ItemAt(entry.index).pending && model.ItemAt(entry.index).Name() == "NewProp");
    CHECK(model.FindViewKeyByPath("/Game/Props/NewProp") == added.Value());
    CHECK(model.Type(cell).count == count);
    Array<uint64> shown(env.allocator);
    REQUIRE(model.Collect({.folder = props}, shown));
    CHECK(shown.Size() == 3);

    auto asset = model.AddPendingItem(props, "A", cell);
    CHECK(!asset && asset.Error() == ErrorCode::AlreadyExists);
    auto folder = model.AddPendingItem(props, "Sub", cell);
    CHECK(!folder && folder.Error() == ErrorCode::AlreadyExists);
    auto twice = model.AddPendingItem(props, "NewProp", cell);
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    auto badFolder = model.AddPendingItem(static_cast<uint32>(model.FolderCount()), "X", cell);
    CHECK(!badFolder && badFolder.Error() == ErrorCode::InvalidArgument);
    auto badType = model.AddPendingItem(props, "X", static_cast<uint32>(model.TypeCount()));
    CHECK(!badType && badType.Error() == ErrorCode::InvalidArgument);

    REQUIRE(model.Rebuild(session, nullptr));
    CHECK(model.ItemCount() == 1 && model.FindViewKeyByPath("/Game/Props/NewProp") == 0);
}

} // namespace asset_browser_model_tests_file

#endif
