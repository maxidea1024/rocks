#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/AudioEditorRegistration.h"
#include "../Private/SoundPreviewMenu.h"
#include "EditorSoundTestSupport.h"

#include <AudioAssets/AttenuationSettings.generated.h>
#include <AudioAssets/AttenuationSettings.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <AudioAssets/DialogueVoice.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <TestSupport/Test.h>

// 오디오 에디터 등록 시험이다(Docs/Design/AudioSystem 3.60.5절): 종류 여섯과 프레임 확장을 올리고,
// 들을 수 있는 종류에만 미리듣기와 Playback 메뉴 묶음이 있다. 두 번이면 AlreadyExists, 종류가 이미
// 있으면 올린 것을 모두 되감는다.
namespace audio_editor_registration_tests_file {

using namespace rocks;
using namespace rocks::editor_sound_test;
using editor::AssetKindRegistry;
using editor::AudioEditorRegistration;
using editor::EditorNotifications;
using editor::ShellExtensions;

struct AudioEditorTestShell {
    AudioEditorTestShell() noexcept
        : sounds(env), extensions(env.allocator), commands(env.allocator), menus(env.allocator),
          kinds(env.allocator) {
    }

    ~AudioEditorTestShell() noexcept {
        kinds.AttachMenus(nullptr);
        kinds.SetTypes(nullptr);
    }

    // 셸이 창을 띄울 때 하는 일이다. 모듈은 그 전에 시작한다.
    void Run() noexcept {
        kinds.SetTypes(&env.types);
        kinds.AttachMenus(&menus);
    }

    // type의 종류 메뉴에 Playback 묶음이 있는지다.
    bool HasPlaybackMenu(TypeId type) noexcept {
        String name(env.allocator);
        Array<editor::MenuOutlineItem> items(env.allocator);
        if (!kinds.MenuName(type, name) || !menus.Outline(name.View(), items)) {
            return false;
        }

        for (const editor::MenuOutlineItem& item : items) {
            if (item.kind == editor::MenuOutlineKind::Section &&
                item.name == editor::SoundPreviewMenuSection) {
                return true;
            }
        }

        return false;
    }

    AudioEditorRegistration::Shell Shell() noexcept {
        return {.extensions = extensions,
                .kinds = kinds,
                .commands = commands,
                .menus = menus,
                .notifications = notifications,
                .modules = test::ProcessModules()};
    }

    AssetEnv env;
    editor_sound_test::SoundTypes sounds;
    ShellExtensions extensions;
    editor::EditorCommands commands;
    editor::MenuRegistry menus;
    AssetKindRegistry kinds;
    EditorNotifications notifications;
};

TEST(EditorAudio_RegistersKindsWithPreview) {
    AudioEditorTestShell shell;
    REQUIRE(shell.sounds.ready);
    Allocator& allocator = shell.env.allocator;
    struct Expected {
        TypeId type;
        StringView name;
        bool preview;
        bool create;
    };
    const Expected expected[] = {
        {ObjectTypeIdOf<SoundClip>(), "Sound Clip", true, false},
        {ObjectTypeIdOf<SoundGraph>(), "Sound Graph", true, true},
        {ObjectTypeIdOf<SoundGraphPatch>(), "Sound Graph Patch", false, true},
        {ObjectTypeIdOf<AttenuationSettings>(), "Sound Attenuation", false, false},
        {ObjectTypeIdOf<DialogueLine>(), "Dialogue Line", true, false},
        {ObjectTypeIdOf<DialogueVoice>(), "Dialogue Voice", false, false}};

    AudioEditorRegistration registration(allocator);
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(registration.IsRegistered());
    shell.Run();
    for (const Expected& each : expected) {
        const editor::AssetKindDesc* kind = shell.kinds.FindExact(each.type);
        REQUIRE(kind != nullptr);
        CHECK(kind->displayName.SourcePattern() == each.name);
        CHECK(kind->categories == editor::AssetCategoryBit(editor::AssetCategory::Audio));
        CHECK(!kind->open.IsBound() && kind->create.IsBound() == each.create);
        CHECK((shell.kinds.Preview(each.type) != nullptr) == each.preview);
        CHECK(shell.HasPlaybackMenu(each.type) == each.preview);
    }

    CHECK(shell.extensions.TryoutExtensionCount() == 1);
    CHECK(registration.Tryout().Audio() == nullptr);

    // 재생하기 전에는 엔진이 없고 재생 중인 것도 없다.
    const editor::AssetPreview* preview = shell.kinds.Preview(ObjectTypeIdOf<SoundClip>());
    REQUIRE(preview != nullptr);
    CHECK(!preview->isPlaying.Execute(AssetId{Guid{1, 1}}));
    CHECK(registration.Player().Audio() == nullptr);

    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    AudioEditorRegistration other(allocator);
    CHECK(other.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!other.IsRegistered());
    CHECK(shell.kinds.FindExact(ObjectTypeIdOf<SoundClip>()) != nullptr);

    registration.Release();
    CHECK(!registration.IsRegistered() && shell.kinds.Count() == 0);
    CHECK(shell.extensions.TryoutExtensionCount() == 0);
    REQUIRE(other.Register(shell.Shell(), {}));
    other.Release();
    CHECK(shell.kinds.Count() == 0);
}

TEST(EditorAudio_RegisterRollsBackOnKindClash) {
    AudioEditorTestShell shell;
    REQUIRE(shell.sounds.ready);
    Allocator& allocator = shell.env.allocator;
    auto clash = shell.kinds.Register({.type = ObjectTypeIdOf<DialogueVoice>(),
                                       .displayName = Text(Invariant("Dialogue Voice"))});
    REQUIRE(clash);
    AudioEditorRegistration registration(allocator);
    CHECK(registration.Register(shell.Shell(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(!registration.IsRegistered());
    CHECK(shell.kinds.Count() == 1);
    // 먼저 올린 편집기도 남지 않는다.
    CHECK(shell.extensions.AssetEditorName(ObjectTypeIdOf<SoundGraph>()).IsEmpty());

    clash.Value().Reset();
    REQUIRE(registration.Register(shell.Shell(), {}));
    CHECK(shell.kinds.Count() == 6);
    registration.Release();
}

} // namespace audio_editor_registration_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
