#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/RenderTargetKinds.h"
#include "../Private/TextureEditorRegistration.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorTexture/TextureEditorIds.h>

#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiCore/ThemeColors.h>

// 텍스처 편집기 등록 시험이다(Docs/Design/TextureEditor.ko.md 7.3절): 텍스처 종류 다섯이 편집기
// 하나를 나눠 쓰고 명령 셋 하나를 올린다. 두 번이면 AlreadyExists, 종류·셋·편집기가 이미 있으면
// 올린 것을 모두 되감는다. 놓으면 모두 빠지고, 다시 올리면 같은 셋이다.
namespace texture_editor_registration_tests_file {

using namespace rocks;
using editor::AssetCategory;
using editor::AssetKindRegistry;
using editor::EditorCommands;
using editor::MenuRegistry;
using editor::ShellExtensions;
using editor::TextureEditorCommandSetName;
using editor::TextureEditorKindCount;
using editor::TextureEditorName;
using editor::TextureEditorRegistration;

namespace {

// 시험 셸 재료다.
struct TextureEditorTestShell {
    explicit TextureEditorTestShell(Allocator& allocator) noexcept
        : extensions(allocator), kinds(allocator, nullptr), menus(allocator), commands(allocator) {
    }

    TextureEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions, .kinds = kinds, .menus = menus, .commands = commands};
    }

    ShellExtensions extensions;
    AssetKindRegistry kinds;
    MenuRegistry menus;
    EditorCommands commands;
};

// 종류 하나의 기대 값이다(셸 테이블에 있던 값 그대로).
struct ExpectedTextureKind {
    TypeId type;
    StringView name;
    ui::VectorImageKey icon;
};

struct ExpectedTextureKinds {
    ExpectedTextureKind rows[TextureEditorKindCount] = {
        {ObjectTypeIdOf<Texture2D>(), "Texture",
         ui::VectorImageKey::FromPath("AssetBrowser/Texture")},
        {ObjectTypeIdOf<Texture2DArray>(), "Texture 2D Array",
         ui::VectorImageKey::FromPath("AssetBrowser/Texture")},
        {ObjectTypeIdOf<VolumeTexture>(), "Volume Texture",
         ui::VectorImageKey::FromPath("AssetBrowser/Texture")},
        {ObjectTypeIdOf<TextureCube>(), "Texture Cube",
         ui::VectorImageKey::FromPath("AssetBrowser/TextureCube")},
        {ObjectTypeIdOf<TextureCubeArray>(), "Texture Cube Array",
         ui::VectorImageKey::FromPath("AssetBrowser/TextureCube")}};
};

// 등록이 아무것도 남기지 않았는가다.
bool HasNothing(const TextureEditorTestShell& shell) noexcept {
    const ExpectedTextureKinds expected;
    for (const ExpectedTextureKind& row : expected.rows) {
        if (shell.kinds.FindExact(row.type) != nullptr ||
            !shell.extensions.AssetEditorName(row.type).IsEmpty() ||
            shell.extensions.FindAssetThumbnail(row.type) != nullptr) {
            return false;
        }
    }

    for (usize index = 0; index < editor::RenderTargetKindCount; ++index) {
        const TypeId type = editor::RenderTargetKindType(index);
        if (!shell.extensions.AssetEditorName(type).IsEmpty() ||
            shell.extensions.FindAssetThumbnail(type) != nullptr) {
            return false;
        }
    }

    return shell.commands.FindSet(TextureEditorCommandSetName) == nullptr;
}

} // namespace

TEST(TextureEditor_RegistersKindsAndOneEditor) {
    SystemAllocator allocator;
    TextureEditorTestShell shell(allocator);
    TextureEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(registration.IsRegistered());

    const ExpectedTextureKinds expected;
    for (const ExpectedTextureKind& row : expected.rows) {
        const editor::AssetKindDesc* kind = shell.kinds.FindExact(row.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == row.name);
        CHECK(kind->icon == row.icon);
        CHECK(kind->tint == ui::ThemeSlot::AccentRed);
        CHECK(kind->categories == editor::AssetCategoryBit(AssetCategory::Texture));
        CHECK(!kind->open.IsBound());
        CHECK(!kind->create.IsBound());

        // 편집기는 하나고 창 크기는 정하지 않는다(작업 영역의 65%로 연다).
        CHECK(shell.extensions.AssetEditorName(row.type) == TextureEditorName);
        REQUIRE(shell.extensions.AssetEditorDisplayName(row.type) != nullptr);
        CHECK(shell.extensions.AssetEditorDisplayName(row.type)->SourcePattern() ==
              "Texture Editor");
        uint32 width = 1;
        uint32 height = 1;
        CHECK(shell.extensions.AssetEditorWindowSize(row.type, width, height));
        CHECK(width == 0);
        CHECK(height == 0);
        CHECK(shell.extensions.AssetEditorLayoutVersion(row.type) == 1);
        CHECK(shell.extensions.FindAssetThumbnail(row.type) != nullptr);
    }

    // render target 넷도 같은 편집기와 썸네일을 쓴다(종류는 RenderTargetKinds가 올린다).
    for (usize index = 0; index < editor::RenderTargetKindCount; ++index) {
        const TypeId type = editor::RenderTargetKindType(index);
        CHECK(shell.kinds.FindExact(type) == nullptr);
        CHECK(shell.extensions.AssetEditorName(type) == TextureEditorName);
        CHECK(shell.extensions.FindAssetThumbnail(type) != nullptr);
    }

    const ui::CommandSet* set = shell.commands.FindSet(TextureEditorCommandSetName);
    REQUIRE(set != nullptr);
    CHECK(set == registration.CommandSet());
    CHECK(set->Commands().Size() == editor::TextureEditorCommandCount);

    // 두 번이면 AlreadyExists고 다른 등록의 실패가 앞 등록을 건드리지 않는다.
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    TextureEditorRegistration other(allocator);
    CHECK(other.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered());
    CHECK(shell.commands.FindSet(TextureEditorCommandSetName) == set);
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<TextureCube>()) == TextureEditorName);

    registration.Release();
    CHECK(!registration.IsRegistered());
    CHECK(HasNothing(shell));

    // 놓은 뒤 다른 등록이 올릴 수 있고, 다시 올리면 같은 셋 객체다(모듈 재시작).
    REQUIRE(other.Register(shell.Shell(), {}));
    other.Release();
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.commands.FindSet(TextureEditorCommandSetName) == set);
    CHECK(set->Commands().Size() == editor::TextureEditorCommandCount);
    registration.Release();
}

// 실패 되감기: 마지막 종류나 편집기 하나가 이미 있으면 앞서 올린 것도 모두 빠지고, 막던 것이 빠지면
// 올릴 수 있다.
TEST(TextureEditor_RegisterRollsBackOnClash) {
    SystemAllocator allocator;
    TextureEditorTestShell shell(allocator);
    TextureEditorRegistration registration(allocator);

    auto kindClash = shell.kinds.Register({.type = ObjectTypeIdOf<TextureCubeArray>(),
                                           .displayName = Text(Invariant("Texture Cube Array"))});
    REQUIRE(kindClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.kinds.FindExact(ObjectTypeIdOf<Texture2D>()) == nullptr);
    CHECK(shell.commands.FindSet(TextureEditorCommandSetName) == nullptr);
    kindClash.Value().Reset();
    CHECK(HasNothing(shell));

    auto editorClash = shell.extensions.RegisterAssetEditor(
        ObjectTypeIdOf<VolumeTexture>(),
        {.name = "OtherVolumeEditor",
         .displayName = Text(Invariant("Other")),
         .make =
             editor::AssetEditorFactory::CreateLambda([](const editor::AssetEditorArgs&) noexcept {
                 return Result<editor::AssetEditorContent>::Failure(ErrorCode::NotReady);
             })});
    REQUIRE(editorClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<Texture2D>()).IsEmpty());
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<VolumeTexture>()) == "OtherVolumeEditor");
    editorClash.Value().Reset();
    CHECK(HasNothing(shell));

    ui::CommandSet taken(allocator);
    auto setClash = shell.commands.RegisterSet(TextureEditorCommandSetName, taken);
    REQUIRE(setClash);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(shell.commands.FindSet(TextureEditorCommandSetName) == &taken);
    setClash.Value().Reset();
    CHECK(HasNothing(shell));

    REQUIRE(registration.Register(shell.Shell(), {}));
    registration.Release();
}

} // namespace texture_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
