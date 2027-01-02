#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/FontEditorRegistration.h"
#include "../Private/FontEditorSelfCheck.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Font/FontModule.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiCore/ThemeColors.h>

// 글꼴 편집기 등록이다(Docs/Design/Font 17.3절): 종류와 편집기 둘, 명령과 메뉴. 두 번이면
// AlreadyExists고, 하나라도 부딪히면 올린 것을 모두 되감는다. Font는 새로 만들 수 있고, 파일을
// 가져와야 생기는 FontFace는 만들 수 없다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_editor_registration_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontEditorRegistration;
using editor::FontFaceEditorCommandSetName;

namespace {

struct FontEditorTestShell {
    explicit FontEditorTestShell(Allocator& allocator, TypeRegistry* types = nullptr) noexcept
        : allocator(allocator), extensions(allocator), kinds(allocator, types), menus(allocator),
          commands(allocator) {
        // 메뉴는 host가 창을 열 때 등록한다.
        auto owner = menus.CreateOwner("TestHost");
        if (owner) {
            host = Move(owner.Value());
            ready = menus.RegisterMenu(host, editor::FontFaceEditorToolBarName) &&
                    menus.RegisterMenu(host, editor::FontFaceEditorAssetMenuName) &&
                    menus.RegisterMenu(host, editor::FontEditorToolBarName) &&
                    menus.RegisterMenu(host, editor::FontEditorAssetMenuName);
        }
    }

    FontEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions, .kinds = kinds, .menus = menus, .commands = commands};
    }

    // menu의 글꼴 묶음에 든 항목이 expected 차례인지다.
    bool MenuHas(StringView menu, Span<const StringView> expected) noexcept {
        Array<editor::MenuOutlineItem> items(allocator);
        if (!menus.Outline(menu, items)) {
            return false;
        }

        usize found = 0;
        for (const editor::MenuOutlineItem& item : items) {
            if (item.kind != editor::MenuOutlineKind::Entry) {
                continue;
            }

            if (found == expected.Size() || item.name != expected[found]) {
                return false;
            }

            ++found;
        }

        return found == expected.Size();
    }

    // 등록이 아무것도 남기지 않았는지다.
    bool HasNothing() noexcept {
        return kinds.FindExact(ObjectTypeIdOf<Font>()) == nullptr &&
               kinds.FindExact(ObjectTypeIdOf<FontFace>()) == nullptr &&
               extensions.AssetEditorName(ObjectTypeIdOf<FontFace>()).IsEmpty() &&
               extensions.AssetEditorName(ObjectTypeIdOf<Font>()).IsEmpty() &&
               extensions.FindAssetThumbnail(ObjectTypeIdOf<Font>()) == nullptr &&
               commands.FindSet(FontFaceEditorCommandSetName) == nullptr &&
               commands.FindSet(editor::FontEditorCommandSetName) == nullptr;
    }

    Allocator& allocator;
    editor::ShellExtensions extensions;
    editor::AssetKindRegistry kinds;
    editor::MenuRegistry menus;
    editor::EditorCommands commands;
    editor::MenuOwnerToken host;
    bool ready = false;
};

} // namespace

TEST(FontEditor_RegistersKindsAndEditors) {
    SystemAllocator allocator;
    FontEditorTestShell shell(allocator);
    REQUIRE(shell.ready);
    FontEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(registration.IsRegistered());

    struct Expected {
        TypeId type;
        StringView name;
        bool create;
    };
    const Expected expected[] = {{ObjectTypeIdOf<Font>(), "Font", true},
                                 {ObjectTypeIdOf<FontFace>(), "Font Face", false}};
    for (const Expected& at : expected) {
        const editor::AssetKindDesc* const kind = shell.kinds.FindExact(at.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == at.name &&
              kind->icon == ui::VectorImageKey::FromPath("AssetBrowser/Font") &&
              kind->tint == ui::ThemeSlot::AccentYellow &&
              kind->categories == editor::AssetCategoryBit(editor::AssetCategory::UI));
        CHECK(kind->create.IsBound() == at.create && !kind->open.IsBound());
    }

    const TypeId face = ObjectTypeIdOf<FontFace>();
    CHECK(shell.extensions.AssetEditorName(face) == editor::FontFaceEditorName);
    REQUIRE(shell.extensions.AssetEditorDisplayName(face) != nullptr);
    CHECK(shell.extensions.AssetEditorDisplayName(face)->SourcePattern() == "Font Face Editor");
    CHECK(shell.extensions.AssetEditorLayoutVersion(face) == 1);

    const ui::CommandSet* const set = shell.commands.FindSet(FontFaceEditorCommandSetName);
    REQUIRE(set != nullptr);
    CHECK(set == registration.CommandSet() &&
          set->Commands().Size() == editor::FontFaceEditorCommandCount);
    const StringView toolBar[] = {"Reimport", "Export"};
    const StringView asset[] = {"Reimport", "ReimportWithNewFile", "Export"};
    CHECK(shell.MenuHas(editor::FontFaceEditorToolBarName, toolBar));
    CHECK(shell.MenuHas(editor::FontFaceEditorAssetMenuName, asset));

    const TypeId font = ObjectTypeIdOf<Font>();
    CHECK(shell.extensions.AssetEditorName(font) == editor::FontEditorName);
    REQUIRE(shell.extensions.AssetEditorDisplayName(font) != nullptr);
    CHECK(shell.extensions.AssetEditorDisplayName(font)->SourcePattern() == "Font Editor");
    const editor::AssetThumbnailExtension* const thumbnail =
        shell.extensions.FindAssetThumbnail(font);
    REQUIRE(thumbnail != nullptr);
    CHECK(thumbnail->showsName && shell.extensions.FindAssetThumbnail(face) == nullptr);
    const ui::CommandSet* const fontSet = shell.commands.FindSet(editor::FontEditorCommandSetName);
    REQUIRE(fontSet != nullptr);
    CHECK(fontSet == registration.FontCommandSet() &&
          fontSet->Commands().Size() == editor::FontEditorCommandCount);
    const StringView fontMenu[] = {"Reimport", "BakeSettings", "Update",     "UpdateAll",
                                   "Export",   "ExportAll",    "Background", "Foreground"};
    CHECK(shell.MenuHas(editor::FontEditorToolBarName, fontMenu) &&
          shell.MenuHas(editor::FontEditorAssetMenuName, fontMenu));

    // 두 번이면 AlreadyExists고, 다른 등록의 실패가 앞 등록을 건드리지 않는다.
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    FontEditorRegistration other(allocator);
    CHECK(other.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered() && shell.commands.FindSet(FontFaceEditorCommandSetName) == set &&
          shell.extensions.AssetEditorName(face) == editor::FontFaceEditorName);
    CHECK(shell.MenuHas(editor::FontFaceEditorToolBarName, toolBar));

    registration.Release();
    CHECK(!registration.IsRegistered() && shell.HasNothing());
    CHECK(shell.MenuHas(editor::FontFaceEditorToolBarName, {}) &&
          shell.MenuHas(editor::FontFaceEditorAssetMenuName, {}) &&
          shell.MenuHas(editor::FontEditorToolBarName, {}));

    // 다시 올리면 같은 셋이다(모듈 재시작).
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.commands.FindSet(FontFaceEditorCommandSetName) == set &&
          set->Commands().Size() == editor::FontFaceEditorCommandCount);
    registration.Release();
}

TEST(FontEditor_RegisterRollsBackOnClash) {
    SystemAllocator allocator;
    FontEditorTestShell shell(allocator);
    FontEditorRegistration registration(allocator);

    auto kindClash = shell.kinds.Register(
        {.type = ObjectTypeIdOf<FontFace>(), .displayName = Text(Invariant("Other"))});
    REQUIRE(kindClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered() && shell.kinds.FindExact(ObjectTypeIdOf<Font>()) == nullptr);
    kindClash.Value().Reset();
    CHECK(shell.HasNothing());

    auto editorClash = shell.extensions.RegisterAssetEditor(
        ObjectTypeIdOf<FontFace>(),
        {.name = "OtherFontEditor",
         .displayName = Text(Invariant("Other")),
         .make =
             editor::AssetEditorFactory::CreateLambda([](const editor::AssetEditorArgs&) noexcept {
                 return Result<editor::AssetEditorContent>::Failure(ErrorCode::NotReady);
             })});
    REQUIRE(editorClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<FontFace>()) == "OtherFontEditor");
    editorClash.Value().Reset();
    CHECK(shell.HasNothing());

    // 앞의 것이 모두 올라간 뒤 Font 편집기만 부딪혀도 같다.
    auto fontClash = shell.extensions.RegisterAssetEditor(
        ObjectTypeIdOf<Font>(),
        {.name = "OtherFontEditor",
         .displayName = Text(Invariant("Other")),
         .make =
             editor::AssetEditorFactory::CreateLambda([](const editor::AssetEditorArgs&) noexcept {
                 return Result<editor::AssetEditorContent>::Failure(ErrorCode::NotReady);
             })});
    REQUIRE(fontClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    fontClash.Value().Reset();
    CHECK(shell.HasNothing());

    REQUIRE(registration.Register(shell.Shell(), {}));
    registration.Release();
    CHECK(shell.HasNothing());
}

// 새 Font는 기본값으로 저장된다. 있는 에셋은 덮지 않고, 세션이 없으면 만들지 않는다.
TEST(FontEditor_CreatesFonts) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterFontTypes(env.modules));
    editor_session_test::SessionScene scene(env, "font-create", "font-create-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    FontEditorTestShell shell(env.allocator, &env.types);
    FontEditorRegistration registration(env.allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    const TypeId type = ObjectTypeIdOf<Font>();
    CHECK(shell.kinds.CanCreate(type) && !shell.kinds.CanCreate(ObjectTypeIdOf<FontFace>()));
    CHECK(shell.kinds.Create({.path = "/Game/Early", .type = type}).Error() == ErrorCode::NotReady);

    shell.extensions.AttachAssetSession(&scene.session);
    auto made = shell.kinds.Create({.path = "/Game/Text", .type = type});
    REQUIRE(made);
    const AssetIndexEntry* entry = scene.Entry("/Game/Text");
    REQUIRE(entry != nullptr);
    CHECK(entry->id == made.Value() && entry->type == type && entry->importRecord.IsAbsent());
    auto again = shell.kinds.Create({.path = "/Game/Text", .type = type});
    CHECK(again && !(again.Value() == made.Value()));
    entry = scene.Entry("/Game/Text");
    CHECK(entry != nullptr && entry->id == made.Value());
    shell.extensions.AttachAssetSession(nullptr);
    registration.Release();
}

// 셸 self-test가 여는 에셋은 원본의 사본이다. 원본과 세션이 없으면 만들지 않는다.
TEST(FontEditor_MakesSelfCheckSamples) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterFontTypes(env.modules));
    editor_session_test::SessionScene scene(env, "font-sample", "font-sample-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    editor::ShellExtensions extensions(env.allocator);
    const editor::AssetEditorSampleArgs args{.path = "/Game/SelfTest/F_Sample"};
    CHECK(editor::MakeFontEditorSample(env.allocator, extensions, "/Game/Text", args).Error() ==
          ErrorCode::NotReady);

    extensions.AttachAssetSession(&scene.session);
    CHECK(editor::MakeFontEditorSample(env.allocator, extensions, "/Game/Text", args).Error() ==
          ErrorCode::NotFound);
    editor::AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.CreateAsset("/Game/Text", ObjectTypeIdOf<Font>(), {}, report));
    const auto made = editor::MakeFontEditorSample(env.allocator, extensions, "/Game/Text", args);
    REQUIRE(made);
    const AssetIndexEntry* const entry = scene.Entry("/Game/SelfTest/F_Sample");
    REQUIRE(entry != nullptr);
    CHECK(entry->id == made.Value() && !(entry->id == report.id) &&
          entry->type == ObjectTypeIdOf<Font>());
    extensions.AttachAssetSession(nullptr);
}

} // namespace font_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
