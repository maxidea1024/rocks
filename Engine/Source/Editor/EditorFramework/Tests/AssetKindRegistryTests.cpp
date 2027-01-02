#include "../Private/Shell/ShellAssetKinds.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetKindMenuNames.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Meta/TypeSchema.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 에셋 종류 등록부 시험이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.5절 — STD146·STD147·
// STD148): 등록 검증(빈 타입·빈 표시 이름 InvalidArgument, 같은 타입 AlreadyExists), 열기는 찾은
// 종류의 함수에 id를 넘기고 결과를 그대로 돌려준다, 여는 함수 없는 종류·모르는 타입은 NotFound,
// 조회는 부모 사슬(Texture2D가 Texture 종류를 물려받고 자기 등록이 이긴다), 토큰을 놓으면(Reset·
// 소멸·옮긴 뒤) 등록이 빠지고 Revision이 오른다. 셸 기본 테이블은 도구 이름이 겹치지 않고 표시
// 이름이 있다. 등록은 타입이 없는 형식만 건너뛴다.
using namespace rocks;

namespace asset_kind_registry_tests_file {

using editor::AssetCategory;
using editor::AssetCategoryBit;
using editor::AssetKindDesc;
using editor::AssetKindRegistry;
using editor::AssetKindToken;
using editor::AssetOpener;

namespace {

constexpr TypeId LevelType{0x1111, 0x1};
constexpr TypeId PrefabType{0x2222, 0x2};
constexpr TypeId UnknownType{0x3333, 0x3};
constexpr AssetId FirstAsset{Guid{0xA, 0x1}};
constexpr AssetId SecondAsset{Guid{0xB, 0x2}};

// 받은 id와 횟수를 남기는 여는 쪽이다. result로 돌려줄 오류를 고른다(None이면 성공).
struct OpenLog {
    uint32 calls = 0;
    AssetId last{};
    ErrorCode result = ErrorCode::None;
};

AssetOpener MakeOpener(OpenLog& log) noexcept {
    OpenLog* target = &log;
    return AssetOpener::CreateLambda([target](AssetId id) noexcept {
        ++target->calls;
        target->last = id;
        return target->result == ErrorCode::None ? Result<void>::Success()
                                                 : Result<void>::Failure(target->result);
    });
}

AssetKindDesc MakeKind(TypeId type, StringView name, AssetOpener open = {}) noexcept {
    return {.type = type,
            .displayName = Text::FromValue(name),
            .icon = ui::VectorImageKey::FromPath("AssetBrowser/Level"),
            .tint = ui::ThemeSlot::AccentOrange,
            .categories = AssetCategoryBit(AssetCategory::Basic),
            .open = Move(open),
            .lease = {}};
}

// 텍스처 모듈 타입(Texture ← Texture2D·TextureCube)을 등록한 형식 등록부다.
struct TextureTypes {
    explicit TextureTypes(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(RegisterTextureTypes(registration));
    }

    ~TextureTypes() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

// 커브 에셋 모듈 타입 표다(셸 기본 표에 있는 형식 가운데 한 모듈 것만 있는 경우).
struct CurveTypes {
    explicit CurveTypes(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(RegisterCurveAssetsTypes(registration));
    }

    ~CurveTypes() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

} // namespace

TEST(AssetKindRegistry_RegisterValidatesTheDescription) {
    SystemAllocator allocator;
    AssetKindRegistry registry(allocator);
    OpenLog log;

    auto noType = registry.Register(MakeKind(TypeId{}, "Level", MakeOpener(log)));
    REQUIRE(!noType);
    CHECK(noType.Error() == ErrorCode::InvalidArgument);

    AssetKindDesc unnamed = MakeKind(LevelType, "Level");
    unnamed.displayName = Text();
    auto noName = registry.Register(Move(unnamed));
    REQUIRE(!noName);
    CHECK(noName.Error() == ErrorCode::InvalidArgument);
    CHECK(registry.Revision() == 0);

    // 여는 함수 없는 종류도 등록된다(이름·아이콘만 — 편집기 없는 형식).
    auto first = registry.Register(MakeKind(LevelType, "Level"));
    REQUIRE(first);
    CHECK(first.Value().IsActive());
    CHECK(registry.Revision() == 1);

    auto again = registry.Register(MakeKind(LevelType, "Level Again", MakeOpener(log)));
    REQUIRE(!again);
    CHECK(again.Error() == ErrorCode::AlreadyExists);
    CHECK(registry.Count() == 1);
    CHECK(registry.Revision() == 1);
    CHECK(log.calls == 0);

    const AssetKindDesc* found = registry.Find(LevelType);
    REQUIRE(found != nullptr);
    CHECK(found->displayName.SourcePattern() == "Level");
    CHECK(found->tint == ui::ThemeSlot::AccentOrange);
    CHECK(&registry.At(0) == found);
}

TEST(AssetKindRegistry_OpenCallsTheOpenerOfTheKind) {
    SystemAllocator allocator;
    AssetKindRegistry registry(allocator);
    OpenLog levels;
    OpenLog prefabs;

    auto level = registry.Register(MakeKind(LevelType, "Level", MakeOpener(levels)));
    auto prefab = registry.Register(MakeKind(PrefabType, "Prefab", MakeOpener(prefabs)));
    REQUIRE(level);
    REQUIRE(prefab);
    CHECK(registry.CanOpen(LevelType));
    CHECK(registry.CanOpen(PrefabType));
    CHECK(!registry.CanOpen(UnknownType));

    CHECK(registry.Open(LevelType, FirstAsset));
    CHECK(levels.calls == 1);
    CHECK(levels.last == FirstAsset);
    CHECK(prefabs.calls == 0);

    CHECK(registry.Open(PrefabType, SecondAsset));
    CHECK(prefabs.calls == 1);
    CHECK(prefabs.last == SecondAsset);

    // 여는 쪽의 실패는 그대로 돌아온다(알림은 여는 쪽 몫).
    levels.result = ErrorCode::CorruptData;
    auto failed = registry.Open(LevelType, SecondAsset);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::CorruptData);
    CHECK(levels.calls == 2);

    auto unknown = registry.Open(UnknownType, FirstAsset);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    // 여는 함수 없는 종류는 열 수 없다(NotFound — 대체 여는 쪽은 ST8d2).
    auto plain = registry.Register(MakeKind(UnknownType, "Plain"));
    REQUIRE(plain);
    CHECK(registry.Find(UnknownType) != nullptr);
    CHECK(!registry.CanOpen(UnknownType));
    auto unopenable = registry.Open(UnknownType, FirstAsset);
    REQUIRE(!unopenable);
    CHECK(unopenable.Error() == ErrorCode::NotFound);
}

// 대체 여는 쪽(33.10절 9): 여는 함수 없는 종류만 그것으로 열고, 여는 함수가 있는 종류와 종류 없는
// 형식은 그대로다. 하나만 걸리고(빈 함수 InvalidArgument, 두 번째 AlreadyExists) 걸기·놓기마다
// Revision이 오른다. 토큰을 놓으면 다시 NotFound다.
TEST(AssetKindRegistry_FallbackOpensKindsWithoutOpener) {
    SystemAllocator allocator;
    AssetKindRegistry registry(allocator);
    OpenLog levels;
    OpenLog fallbacks;

    auto level = registry.Register(MakeKind(LevelType, "Level", MakeOpener(levels)));
    auto plain = registry.Register(MakeKind(PrefabType, "Plain"));
    REQUIRE(level);
    REQUIRE(plain);
    CHECK(!registry.HasFallbackOpener());
    CHECK(!registry.CanOpen(PrefabType));

    auto empty = registry.SetFallbackOpener(AssetOpener{});
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);

    const uint64 before = registry.Revision();
    auto fallback = registry.SetFallbackOpener(MakeOpener(fallbacks));
    REQUIRE(fallback);
    CHECK(fallback.Value().IsActive());
    CHECK(registry.HasFallbackOpener());
    CHECK(registry.Revision() == before + 1);
    auto second = registry.SetFallbackOpener(MakeOpener(fallbacks));
    REQUIRE(!second);
    CHECK(second.Error() == ErrorCode::AlreadyExists);

    // 여는 함수 없는 종류는 대체 여는 쪽으로 연다.
    CHECK(registry.CanOpen(PrefabType));
    CHECK(registry.Open(PrefabType, FirstAsset));
    CHECK(fallbacks.calls == 1);
    CHECK(fallbacks.last == FirstAsset);

    // 여는 함수가 있는 종류는 자기 함수다.
    CHECK(registry.Open(LevelType, SecondAsset));
    CHECK(levels.calls == 1);
    CHECK(fallbacks.calls == 1);

    // 종류 없는 형식은 대체 여는 쪽도 쓰지 않는다.
    CHECK(!registry.CanOpen(UnknownType));
    auto unknown = registry.Open(UnknownType, FirstAsset);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(fallbacks.calls == 1);

    // 대체 여는 쪽의 실패는 그대로 돌아온다.
    fallbacks.result = ErrorCode::NotFound;
    auto failed = registry.Open(PrefabType, SecondAsset);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
    CHECK(fallbacks.calls == 2);

    // 놓으면 떨어지고 다시 걸 수 있다.
    fallback.Value().Reset();
    CHECK(!registry.HasFallbackOpener());
    CHECK(registry.Revision() == before + 2);
    CHECK(!registry.CanOpen(PrefabType));
    CHECK(registry.Count() == 2);
    auto again = registry.SetFallbackOpener(MakeOpener(fallbacks));
    REQUIRE(again);
    again.Value().Reset();
}

// 만들기(33.12절 5): 만드는 함수가 있는 종류만 CanCreate이고, Create는 인자를 넘기고 결과를
// 그대로 돌려준다. 만드는 함수 없는 종류·모르는 타입은 NotFound다.
TEST(AssetKindRegistry_CreateCallsTheCreatorOfTheKind) {
    SystemAllocator allocator;
    AssetKindRegistry registry(allocator);
    struct CreateLog {
        uint32 calls = 0;
        TypeId type{};
        bool path = false;
    } log;
    CreateLog* target = &log;
    AssetKindDesc level = MakeKind(LevelType, "Level");
    level.create =
        editor::AssetCreator::CreateLambda([target](const editor::AssetCreateArgs& args) noexcept {
            ++target->calls;
            target->type = args.type;
            target->path = args.path == "/Game/NewLevel";
            return args.path.IsEmpty() ? Result<AssetId>::Failure(ErrorCode::InvalidArgument)
                                       : Result<AssetId>::Success(FirstAsset);
        });
    auto made = registry.Register(Move(level));
    auto plain = registry.Register(MakeKind(PrefabType, "Prefab"));
    REQUIRE(made && plain);

    CHECK(registry.CanCreate(LevelType));
    CHECK(!registry.CanCreate(PrefabType));
    CHECK(!registry.CanCreate(UnknownType));

    auto created = registry.Create({.path = "/Game/NewLevel", .type = LevelType});
    CHECK(created && created.Value() == FirstAsset);
    CHECK(log.calls == 1 && log.type == LevelType && log.path);
    auto failed = registry.Create({.path = "", .type = LevelType});
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument && log.calls == 2);

    auto none = registry.Create({.path = "/Game/NewPrefab", .type = PrefabType});
    CHECK(!none && none.Error() == ErrorCode::NotFound);
    auto unknown = registry.Create({.path = "/Game/X", .type = UnknownType});
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound && log.calls == 2);
}

TEST(AssetKindRegistry_KeepsMoreCreationsOfOneType) {
    SystemAllocator allocator;
    AssetKindRegistry registry(allocator);
    uint32 calls = 0;
    const auto make = [&calls](TypeId type, StringView name, StringView file) noexcept {
        return editor::AssetCreationDesc{.type = type,
                                         .displayName = Text::FromValue(name),
                                         .defaultName = file,
                                         .create = editor::AssetCreator::CreateLambda(
                                             [&calls](const editor::AssetCreateArgs&) noexcept {
                                                 ++calls;
                                                 return Result<AssetId>::Success(SecondAsset);
                                             })};
    };
    // 빠진 것이 있으면 거절한다.
    editor::AssetCreationDesc unbound = make(LevelType, "Layer", "NewLayer");
    unbound.create = {};
    auto noCreate = registry.RegisterCreation(Move(unbound));
    auto noType = registry.RegisterCreation(make(TypeId{}, "Layer", "NewLayer"));
    auto noFile = registry.RegisterCreation(make(LevelType, "Layer", ""));
    CHECK(!noCreate && noCreate.Error() == ErrorCode::InvalidArgument);
    CHECK(!noType && noType.Error() == ErrorCode::InvalidArgument);
    CHECK(!noFile && noFile.Error() == ErrorCode::InvalidArgument);
    // 만드는 함수와 먼저 묻는 함수를 함께 줄 수 없다.
    editor::AssetCreationDesc both = make(LevelType, "Layer", "NewLayer");
    both.begin = editor::AssetCreationStarter::CreateLambda(
        [](const editor::AssetCreationStart&) noexcept {});
    auto twoWays = registry.RegisterCreation(Move(both));
    CHECK(!twoWays && twoWays.Error() == ErrorCode::InvalidArgument);
    CHECK(registry.Creations().Size() == 0 && registry.Revision() == 0);

    // 먼저 묻는 함수만 있어도 된다.
    {
        editor::AssetCreationDesc asks = make(LevelType, "Blend", "NewBlend");
        asks.create = {};
        asks.begin = editor::AssetCreationStarter::CreateLambda(
            [](const editor::AssetCreationStart&) noexcept {});
        auto asking = registry.RegisterCreation(Move(asks));
        CHECK(asking && registry.Creations().Size() == 1);
    }

    CHECK(registry.Creations().Size() == 0 && registry.Revision() == 2);

    // 같은 타입에 둘을 더하고, 하나를 놓아도 다른 것의 id는 그대로다.
    auto layer = registry.RegisterCreation(make(LevelType, "Layer", "NewLayer"));
    auto blend = registry.RegisterCreation(make(LevelType, "Blend", "NewBlend"));
    REQUIRE(layer && blend);
    REQUIRE(registry.Creations().Size() == 2);
    const uint64 first = registry.Creations()[0].id;
    const uint64 second = registry.Creations()[1].id;
    CHECK(first != 0 && second != 0 && first != second);
    CHECK(registry.Revision() == 4);
    // 종류 자신의 만들기와는 따로다.
    CHECK(!registry.CanCreate(LevelType) && registry.Count() == 0);

    layer.Value().Reset();
    CHECK(registry.FindCreation(first) == nullptr && registry.Revision() == 5);
    const AssetKindRegistry::Creation* kept = registry.FindCreation(second);
    REQUIRE(kept != nullptr);
    CHECK(kept->desc.defaultName == "NewBlend");
    auto made = kept->desc.create.Execute({.path = "/Game/B", .type = LevelType});
    CHECK(made && made.Value() == SecondAsset && calls == 1);
}

TEST(AssetKindRegistry_FindWalksTheBaseTypes) {
    SystemAllocator allocator;
    TextureTypes textures(allocator);
    const TypeId texture = GeneratedType<Texture>::Id();
    const TypeId texture2D = GeneratedType<Texture2D>::Id();
    const TypeId textureCube = GeneratedType<TextureCube>::Id();

    // 형식 등록부가 없으면 정확히 같은 타입만 찾는다.
    AssetKindRegistry registry(allocator);
    auto parent = registry.Register(MakeKind(texture, "Any Texture"));
    REQUIRE(parent);
    CHECK(registry.Find(texture2D) == nullptr);

    // 형식 등록부가 있으면 base로 올라간다(UE GetAssetDefinitionForClass).
    registry.SetTypes(&textures.types);
    const AssetKindDesc* inherited = registry.Find(texture2D);
    REQUIRE(inherited != nullptr);
    CHECK(inherited->type == texture);
    CHECK(registry.Find(textureCube) == inherited);
    CHECK(registry.FindExact(texture2D) == nullptr);
    CHECK(registry.Find(UnknownType) == nullptr);

    // 자기 등록이 부모보다 먼저다.
    OpenLog log;
    auto own = registry.Register(MakeKind(texture2D, "Texture", MakeOpener(log)));
    REQUIRE(own);
    const AssetKindDesc* exact = registry.Find(texture2D);
    REQUIRE(exact != nullptr);
    CHECK(exact->type == texture2D);
    CHECK(registry.CanOpen(texture2D));
    CHECK(!registry.CanOpen(textureCube));
    CHECK(registry.Open(texture2D, FirstAsset));
    CHECK(log.calls == 1);

    own.Value().Reset();
    CHECK(registry.Find(texture2D)->type == texture);
    registry.SetTypes(nullptr);
}

TEST(AssetKindRegistry_ReleasingTheTokenRemovesTheKind) {
    SystemAllocator allocator;
    AssetKindRegistry registry(allocator);
    OpenLog log;

    {
        auto scoped = registry.Register(MakeKind(LevelType, "Level", MakeOpener(log)));
        REQUIRE(scoped);
        CHECK(registry.Count() == 1);
    }

    // 소멸한 토큰은 등록을 뺀다(Revision이 오른다 — 형식 칸 캐시가 다시 푼다).
    CHECK(registry.Count() == 0);
    CHECK(registry.Revision() == 2);
    auto gone = registry.Open(LevelType, FirstAsset);
    REQUIRE(!gone);
    CHECK(gone.Error() == ErrorCode::NotFound);
    CHECK(log.calls == 0);

    auto made = registry.Register(MakeKind(LevelType, "Level", MakeOpener(log)));
    REQUIRE(made);
    // 옮긴 토큰이 등록을 쥔다(옮겨 간 쪽은 비활성 — 놓아도 등록이 남는다).
    AssetKindToken held = Move(made.Value());
    CHECK(!made.Value().IsActive());
    made.Value().Reset();
    CHECK(registry.CanOpen(LevelType));

    held.Reset();
    CHECK(!held.IsActive());
    CHECK(!registry.CanOpen(LevelType));

    // 빠진 타입은 다시 등록할 수 있다.
    auto again = registry.Register(MakeKind(LevelType, "Level", MakeOpener(log)));
    REQUIRE(again);
    CHECK(registry.Open(LevelType, SecondAsset));
    CHECK(log.calls == 1);
    CHECK(log.last == SecondAsset);
}

// 종류 메뉴 사슬이다(33.11절 2·6 — UE FAssetContextMenu::RegisterMenuHierarchy): 종류마다
// "<접두><도구 이름>" 메뉴가 생기고 부모는 가장 가까운 조상 종류 메뉴, 끝은 기본 메뉴다(기본·조상
// 항목이 Outline에 보인다). 공통 종류는 모두가 파생인 가장 가까운 종류 타입이다. 종류를 놓으면
// 메뉴가 빠지고 자식은 다음 조상으로 붙는다. 형식 등록부가 없으면 NotReady, 떼면 메뉴가 모두
// 빠진다.
TEST(AssetKindRegistry_MenusFollowKindChain) {
    SystemAllocator allocator;
    TextureTypes textures(allocator);
    editor::MenuRegistry menus(allocator);
    const TypeId texture = GeneratedType<Texture>::Id();
    const TypeId texture2D = GeneratedType<Texture2D>::Id();
    const TypeId textureCube = GeneratedType<TextureCube>::Id();
    constexpr StringView TextureMenu = "AssetBrowser.AssetContextMenu.Texture";
    constexpr StringView Texture2DMenu = "AssetBrowser.AssetContextMenu.Texture2D";

    // 기본 메뉴(Asset Browser 몫)와 Texture 종류 메뉴에 다른 소유자가 더한 항목이다.
    auto browser = menus.CreateOwner("Browser");
    REQUIRE(browser);
    REQUIRE(menus.RegisterMenu(browser.Value(), editor::AssetContextMenuBase));
    REQUIRE(menus.AddEntry(browser.Value(), editor::AssetContextMenuBase, "Explore",
                           {.kind = editor::MenuEntryKind::Action,
                            .name = "CopyPath",
                            .label = Text::FromValue("Copy Path")}));
    REQUIRE(menus.AddEntry(browser.Value(), TextureMenu, "TextureActions",
                           {.kind = editor::MenuEntryKind::Action,
                            .name = "Resize",
                            .label = Text::FromValue("Resize")}));

    AssetKindRegistry registry(allocator);
    auto parent = registry.Register(MakeKind(texture, "Any Texture"));
    auto child = registry.Register(MakeKind(texture2D, "Texture"));
    REQUIRE(parent);
    REQUIRE(child);

    // 형식 등록부가 없으면 도구 이름을 몰라 메뉴 이름이 NotReady이고 메뉴도 없다.
    registry.AttachMenus(&menus);
    String name(allocator);
    auto notReady = registry.MenuName(texture2D, name);
    REQUIRE(!notReady);
    CHECK(notReady.Error() == ErrorCode::NotReady);
    CHECK(!menus.IsRegistered(Texture2DMenu));

    registry.SetTypes(&textures.types);
    CHECK(menus.IsRegistered(TextureMenu));
    CHECK(menus.IsRegistered(Texture2DMenu));
    REQUIRE(registry.MenuName(texture2D, name));
    CHECK(name.View() == Texture2DMenu);
    // TextureCube는 Texture 종류를 물려받는다.
    REQUIRE(registry.MenuName(textureCube, name));
    CHECK(name.View() == TextureMenu);
    auto unknown = registry.MenuName(UnknownType, name);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    // Texture2D 메뉴는 Texture 메뉴와 기본 메뉴의 항목을 물려받는다.
    const auto entryNames = [&menus, &allocator](StringView menu, Array<String>& out) noexcept {
        Array<editor::MenuOutlineItem> items(allocator);
        if (!menus.Outline(menu, items)) {
            return false;
        }

        for (const editor::MenuOutlineItem& item : items) {
            if (item.kind != editor::MenuOutlineKind::Entry) {
                continue;
            }

            String copy(allocator);
            if (!copy.TryAssign(item.name) || !out.TryPushBack(Move(copy))) {
                return false;
            }
        }

        return true;
    };
    const auto hasEntry = [](const Array<String>& names, StringView wanted) noexcept {
        for (const String& each : names) {
            if (each.View() == wanted) {
                return true;
            }
        }

        return false;
    };
    {
        Array<String> names(allocator);
        REQUIRE(entryNames(Texture2DMenu, names));
        CHECK(hasEntry(names, "CopyPath"));
        CHECK(hasEntry(names, "Resize"));
    }

    // 공통 종류: 같은 타입이면 그 종류, 형제(Texture2D·TextureCube)면 공통 조상 종류, 비면 없다.
    const TypeId sameTypes[] = {texture2D, texture2D};
    CHECK(registry.CommonKindType(Span<const TypeId>(sameTypes, 2)) == texture2D);
    const TypeId siblings[] = {texture2D, textureCube};
    CHECK(registry.CommonKindType(Span<const TypeId>(siblings, 2)) == texture);
    const TypeId cubeFirst[] = {textureCube, texture2D};
    CHECK(registry.CommonKindType(Span<const TypeId>(cubeFirst, 2)) == texture);
    const TypeId unrelated[] = {texture2D, UnknownType};
    CHECK(registry.CommonKindType(Span<const TypeId>(unrelated, 2)) == TypeId{});
    CHECK(registry.CommonKindType(Span<const TypeId>()) == TypeId{});

    // 조상 종류를 놓으면 그 메뉴가 빠지고 자식은 기본 메뉴에 붙는다(Texture 메뉴의 항목은 다른
    // 소유자 것이라 이름으로 남지만 사슬에서 빠진다).
    parent.Value().Reset();
    CHECK(!menus.IsRegistered(TextureMenu));
    CHECK(menus.IsRegistered(Texture2DMenu));
    {
        Array<String> names(allocator);
        REQUIRE(entryNames(Texture2DMenu, names));
        CHECK(hasEntry(names, "CopyPath"));
        CHECK(!hasEntry(names, "Resize"));
    }

    // 떼면 종류 메뉴가 모두 빠진다(기본 메뉴는 남는다).
    registry.AttachMenus(nullptr);
    CHECK(!menus.IsRegistered(Texture2DMenu));
    CHECK(menus.IsRegistered(editor::AssetContextMenuBase));
    child.Value().Reset();
    registry.SetTypes(nullptr);
}

TEST(ShellAssetKinds_TableRowsAreDistinctAndNamed) {
    const Span<const editor::ShellAssetKindRow> rows = editor::ShellAssetKindRows();
    REQUIRE(rows.Size() != 0);
    for (usize at = 0; at < rows.Size(); ++at) {
        CHECK(IsTypeToolName(
            Span<const char>(rows[at].toolName.Data(), rows[at].toolName.ByteCount())));
        CHECK(!Text(rows[at].displayName).IsEmpty());
        CHECK(!rows[at].icon.IsNull());
        // LevelAsset은 ShellLevels 몫, Material 넷은 EditorMaterial 몫, StaticMesh·SkeletalMesh는
        // EditorMesh 몫, 텍스처 다섯은 EditorTexture 몫, 글꼴 둘은 EditorFont 몫, 입력 셋은
        // EditorInputActions 몫이다(겹치면 그 등록이 AlreadyExists —
        // MaterialEditor 5.8절·MeshEditor 6.4절·TextureEditor 7.3절).
        CHECK(rows[at].toolName != "LevelAsset");
        CHECK(rows[at].toolName != "Material");
        CHECK(rows[at].toolName != "MaterialInstance");
        CHECK(rows[at].toolName != "MaterialFunction");
        CHECK(rows[at].toolName != "MaterialFunctionInstance");
        CHECK(rows[at].toolName != "StaticMesh");
        CHECK(rows[at].toolName != "SkeletalMesh");
        CHECK(rows[at].toolName != "Texture2D");
        CHECK(rows[at].toolName != "Texture2DArray");
        CHECK(rows[at].toolName != "VolumeTexture");
        CHECK(rows[at].toolName != "TextureCube");
        CHECK(rows[at].toolName != "TextureCubeArray");
        CHECK(rows[at].toolName != "TextureGraph");
        CHECK(rows[at].toolName != "Font");
        CHECK(rows[at].toolName != "FontFace");
        CHECK(rows[at].toolName != "InputAction");
        CHECK(rows[at].toolName != "InputContext");
        CHECK(rows[at].toolName != "HapticEffectAsset");
        for (usize other = at + 1; other < rows.Size(); ++other) {
            CHECK(rows[at].toolName != rows[other].toolName);
        }
    }
}

// 종류 미리듣기(Docs/Design/AudioSystem 3.60.5절): 파생 타입은 가장 가까운 종류의 것을 쓰고, 함수
// 하나가 빠졌거나 등록을 놓으면 없다.
TEST(AssetKindRegistry_Preview) {
    SystemAllocator allocator;
    TextureTypes textures(allocator);
    AssetKindRegistry registry(allocator, &textures.types);
    const TypeId type = GeneratedType<Texture2D>::Id();
    CHECK(registry.Preview(type) == nullptr);

    AssetId toggled{};
    AssetId* out = &toggled;
    AssetKindDesc desc = MakeKind(type, "Texture");
    desc.preview.toggle =
        Delegate<void(AssetId)>::CreateLambda([out](AssetId id) noexcept { *out = id; });
    auto half = registry.Register(Move(desc));
    REQUIRE(half);
    CHECK(registry.Preview(type) == nullptr);
    half.Value().Reset();

    AssetKindDesc whole = MakeKind(type, "Texture");
    whole.preview.toggle =
        Delegate<void(AssetId)>::CreateLambda([out](AssetId id) noexcept { *out = id; });
    whole.preview.isPlaying =
        Delegate<bool(AssetId)>::CreateLambda([out](AssetId id) noexcept { return *out == id; });
    auto token = registry.Register(Move(whole));
    REQUIRE(token);
    const editor::AssetPreview* preview = registry.Preview(type);
    REQUIRE(preview != nullptr);
    const AssetId asset{Guid{3, 4}};
    CHECK(!preview->isPlaying.Execute(asset));
    preview->toggle.Execute(asset);
    CHECK(toggled == asset && preview->isPlaying.Execute(asset));
    token.Value().Reset();
    CHECK(registry.Preview(type) == nullptr);
}

// 레벨에 놓는 방법(Docs/Design/RocksStrata 42.10절 2): 파생 타입은 가장 가까운 종류의 것을 쓰고,
// 한쪽만 정하면 등록을 거절하고, 정하지 않으면 없다.
TEST(AssetKindRegistry_Placement) {
    SystemAllocator allocator;
    TextureTypes textures(allocator);
    AssetKindRegistry registry(allocator, &textures.types);
    const TypeId base = GeneratedType<Texture>::Id();
    const TypeId derived = GeneratedType<Texture2D>::Id();
    const TypeId actor = GeneratedType<TextureCube>::Id();

    AssetKindDesc noField = MakeKind(base, "Texture");
    noField.placement.actor = actor;
    CHECK(registry.Register(Move(noField)).Error() == ErrorCode::InvalidArgument);
    AssetKindDesc noActor = MakeKind(base, "Texture");
    noActor.placement.rootField = "texture";
    CHECK(registry.Register(Move(noActor)).Error() == ErrorCode::InvalidArgument);
    CHECK(registry.Count() == 0);

    AssetKindDesc desc = MakeKind(base, "Texture");
    desc.placement = {.actor = actor, .rootField = "texture"};
    auto token = registry.Register(Move(desc));
    REQUIRE(token);
    const editor::AssetPlacement* placement = registry.Placement(derived);
    REQUIRE(placement != nullptr);
    CHECK(placement->actor == actor && placement->rootField == "texture");

    // 더 가까운 종류가 놓는 방법을 정하지 않았으면 놓을 수 없다(부모 것으로 넘어가지 않는다).
    auto near = registry.Register(MakeKind(derived, "Texture 2D"));
    REQUIRE(near);
    CHECK(registry.Placement(derived) == nullptr);
    CHECK(registry.Placement(base) != nullptr);
    CHECK(registry.Placement(TypeId{}) == nullptr);
}

// 기본값으로 만들 수 있는 셸 종류는 정한 것뿐이다(33장 33.12절 13).
// 글꼴 에셋은 셸이 아니라 EditorFont가 만드는 규칙과 함께 등록한다.
TEST(ShellAssetKinds_CreatableRows) {
    const StringView expected[] = {
        "MaterialAggregate",    "ParameterCollection",   "SubsurfaceProfile",  "SpecularProfile",
        "ToonProfile",          "RuntimeVirtualTexture", "TouchControlsAsset", "PhysicalMaterial",
        "PhysicalMaterialMask", "TerrainGrassType",      "WorldLayerAsset",    "HlodLayerAsset",
        "InputIconSet",         "RichTextStyleSheet",    "AbilityInputMap",    "AbilityKit",
        "ColorCurveAtlas",      "BlackboardData",        "PoseRetarget"};
    usize creatable = 0;
    for (const editor::ShellAssetKindRow& row : editor::ShellAssetKindRows()) {
        bool listed = false;
        for (const StringView name : expected) {
            listed = listed || row.toolName == name;
        }

        creatable += row.create ? 1 : 0;
        CHECK(row.create == listed);
        // 클래스를 먼저 고르는 것은 능력 정의뿐이다.
        CHECK((row.classPick != nullptr) == (row.toolName == "AbilityDefinition"));
    }

    CHECK(creatable == sizeof(expected) / sizeof(expected[0]));
}

// 범주 메뉴는 Basic 다음에 이름 차례이고, 모든 범주가 한 번씩 나온다.
TEST(AssetCategory_MenuOrderIsAlphabetical) {
    uint32 seen = 0;
    for (uint32 at = 0; at < editor::AssetCategoryCount; ++at) {
        const editor::AssetCategory category = editor::AssetCategoryAt(at);
        CHECK((seen & AssetCategoryBit(category)) == 0);
        seen |= AssetCategoryBit(category);
    }

    CHECK(seen == (1u << editor::AssetCategoryCount) - 1);
    CHECK(editor::AssetCategoryAt(0) == editor::AssetCategory::Basic);
    CHECK(editor::AssetCategoryAt(2) == editor::AssetCategory::AI);
    CHECK(editor::AssetCategoryAt(6) == editor::AssetCategory::FX);
    CHECK(editor::AssetCategoryAt(editor::AssetCategoryCount) == editor::AssetCategory::Misc);
}

TEST(ShellAssetKinds_RegisterSkipsMissingTypes) {
    SystemAllocator allocator;
    CurveTypes curves(allocator);
    AssetKindRegistry registry(allocator, &curves.types);

    // 커브 에셋 모듈만 있으면 그 형식만 등록되고 나머지는 Warning 뒤 빠진다.
    usize curveRows = 0;
    for (const editor::ShellAssetKindRow& row : editor::ShellAssetKindRows()) {
        auto lease = curves.types.AcquireByToolName(
            Span<const char>(row.toolName.Data(), row.toolName.ByteCount()));
        curveRows += lease ? 1 : 0;
    }

    REQUIRE(curveRows != 0);
    editor::ShellAssetKinds kinds(allocator);
    REQUIRE(kinds.Register(registry, curves.types, nullptr));
    CHECK(kinds.Count() == curveRows);
    CHECK(registry.Count() == curveRows);

    const AssetKindDesc* curve = registry.Find(GeneratedType<FloatCurveAsset>::Id());
    REQUIRE(curve != nullptr);
    CHECK(curve->displayName.SourcePattern() == "Float Curve");
    CHECK((curve->categories & AssetCategoryBit(AssetCategory::Data)) != 0);
    CHECK(!curve->open.IsBound());

    auto twice = kinds.Register(registry, curves.types, nullptr);
    REQUIRE(!twice);
    CHECK(twice.Error() == ErrorCode::AlreadyExists);

    // 같은 타입을 다른 쪽이 먼저 등록했으면 그 형식만 Error 뒤 빠지고 나머지는 등록한다(33.4절 2).
    const usize all = kinds.Count();
    kinds.Reset();
    CHECK(registry.Count() == 0);
    auto taken = registry.Register(MakeKind(GeneratedType<FloatCurveAsset>::Id(), "Taken"));
    REQUIRE(taken);
    auto clash = kinds.Register(registry, curves.types, nullptr);
    REQUIRE(clash);
    CHECK(kinds.Count() == all - 1);
    CHECK(registry.Count() == all);
    const AssetKindDesc* kept = registry.Find(GeneratedType<FloatCurveAsset>::Id());
    REQUIRE(kept != nullptr);
    CHECK(kept->displayName.SourcePattern() == "Taken");
}

} // namespace asset_kind_registry_tests_file
