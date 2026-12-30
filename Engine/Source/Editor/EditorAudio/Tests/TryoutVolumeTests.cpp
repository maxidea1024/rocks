#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/TryoutAudio.h"
#include "../Private/TryoutVolumeControl.h"
#include "../Private/TryoutVolumeMenu.h"
#include "EditorControlMixesTestSupport.h"

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Slider.h>

// Tryout 음량 줄 시험이다(Docs/Design/AudioSystem 3.60c.3절): 도는 세션의 배수에 닿음, 음소거는
// 음량을 기억함, 슬라이더를 올리면 음소거가 풀림, 세션마다 처음부터, 바쁜 세션과 없는 세션,
// Settings 메뉴의 맨 위 묶음.
namespace tryout_volume_tests_file {

using namespace rocks;
using control_mix_test::TestTryout;
using editor::TryoutAudio;
using editor::TryoutVolumeControl;

constexpr float Half = 0.5f;

TEST(EditorAudio_TryoutVolumeReachesTheSession) {
    SystemAllocator allocator;
    editor::ShellExtensions extensions(allocator);
    TryoutAudio audio;
    REQUIRE(audio.Register(extensions, {}));
    TestTryout session(allocator);
    extensions.AttachTryout(&session);

    // 도는 세션이 없으면 꺼져 있고 값은 그대로다.
    CHECK(audio.SetVolume(Half, false).Error() == ErrorCode::NotReady);
    CHECK(audio.Volume() == 1.0f);
    {
        TryoutVolumeControl idle(allocator, audio);
        REQUIRE(idle.Initialize());
        CHECK(idle.Initialize().Error() == ErrorCode::AlreadyExists);
        CHECK(!idle.IsEnabled());
    }

    REQUIRE(session.Start(extensions));
    {
        TryoutVolumeControl control(allocator, audio);
        REQUIRE(control.Initialize());
        CHECK(control.IsEnabled());
        CHECK(control.VolumeSlider()->GetValue() == 1.0f);

        control.ChangeVolume(Half);
        CHECK(session.Audio()->TransientMasterVolume() == Half);
        control.ToggleMute();
        CHECK(audio.IsMuted());
        CHECK(audio.Volume() == Half);
        CHECK(control.VolumeSlider()->GetValue() == 0.0f);
        CHECK(session.Audio()->TransientMasterVolume() == 0.0f);
        control.ToggleMute();
        CHECK(session.Audio()->TransientMasterVolume() == Half);
        CHECK(control.VolumeSlider()->GetValue() == Half);

        // 음소거한 채 올리면 풀린다.
        control.ToggleMute();
        control.ChangeVolume(1.0f);
        CHECK(!audio.IsMuted());
        CHECK(session.Audio()->TransientMasterVolume() == 1.0f);

        // 바쁜 세션은 값을 받지 않고 슬라이더가 제자리로 돌아온다.
        session.busy = true;
        control.ChangeVolume(Half);
        CHECK(audio.Volume() == 1.0f);
        CHECK(control.VolumeSlider()->GetValue() == 1.0f);
        session.busy = false;
        CHECK(audio.SetVolume(2.0f, false).Error() == ErrorCode::InvalidArgument);
        CHECK(audio.Volume() == 1.0f);
        control.ChangeVolume(Half);
    }

    // 다음 세션은 처음 값이다(UE도 세션의 오디오 장치가 쥔다).
    REQUIRE(session.Stop(extensions));
    REQUIRE(session.Start(extensions));
    CHECK(audio.Volume() == 1.0f);
    CHECK(session.Audio()->TransientMasterVolume() == 1.0f);
    REQUIRE(session.Stop(extensions));
    extensions.AttachTryout(nullptr);
}

// 플레이어가 둘이면 음량은 둘 다에 걸리고, 하나만 보는 화면은 주 플레이어를 본다.
TEST(EditorAudio_TryoutVolumeReachesEveryPlayer) {
    SystemAllocator allocator;
    editor::ShellExtensions extensions(allocator);
    TryoutAudio audio;
    REQUIRE(audio.Register(extensions, {}));
    TestTryout session(allocator);
    extensions.AttachTryout(&session);

    REQUIRE(session.Start(extensions));
    const uint64 serial = audio.SessionSerial();
    REQUIRE(session.StartSecond(extensions));
    CHECK(audio.Audio() == session.Audio() && audio.SessionSerial() == serial);
    REQUIRE(session.SecondAudio() != nullptr);
    CHECK(session.SecondAudio()->TransientMasterVolume() == 1.0f);
    REQUIRE(audio.SetVolume(Half, false));
    CHECK(session.Audio()->TransientMasterVolume() == Half);
    CHECK(session.SecondAudio()->TransientMasterVolume() == Half);
    REQUIRE(audio.SetVolume(Half, true));
    CHECK(session.SecondAudio()->TransientMasterVolume() == 0.0f);

    REQUIRE(session.Stop(extensions));
    CHECK(audio.Audio() == nullptr && audio.RunningEngine() == nullptr);
    REQUIRE(session.Start(extensions));
    CHECK(audio.SessionSerial() == serial + 1 && audio.Volume() == 1.0f && !audio.IsMuted());
    CHECK(audio.Audio() == session.Audio());
    REQUIRE(session.Stop(extensions));
    extensions.AttachTryout(nullptr);
}

TEST(EditorAudio_TryoutVolumeIconFollowsTheLevel) {
    using ui::VectorImageKey;
    CHECK(editor::TryoutVolumeIcon(1.0f, true) == VectorImageKey::FromPath("AudioInspector/Mute"));
    CHECK(editor::TryoutVolumeIcon(1.0f, false) == VectorImageKey::FromPath("Audio/VolumeHigh"));
    CHECK(editor::TryoutVolumeIcon(0.5f, false) == VectorImageKey::FromPath("Audio/VolumeMid"));
    CHECK(editor::TryoutVolumeIcon(0.2f, false) == VectorImageKey::FromPath("Audio/VolumeLow"));
    CHECK(editor::TryoutVolumeIcon(0.0f, false) == VectorImageKey::FromPath("Audio/VolumeOff"));
}

TEST(EditorAudio_TryoutVolumeLeadsTheSettingsMenu) {
    SystemAllocator allocator;
    editor::MenuRegistry menus(allocator);
    TryoutAudio audio;
    auto other = menus.CreateOwner("Other", {});
    REQUIRE(other);
    REQUIRE(menus.RegisterMenu(other.Value(), editor::ShellTryoutViewportSettingsMenuName));
    REQUIRE(menus.AddSection(other.Value(), editor::ShellTryoutViewportSettingsMenuName,
                             {.name = "Later"}));
    auto owner = RegisterTryoutVolumeMenu(menus, audio, allocator, {});
    REQUIRE(owner);
    Array<editor::MenuOutlineItem> items(allocator);
    REQUIRE(menus.Outline(editor::ShellTryoutViewportSettingsMenuName, items));
    REQUIRE(!items.IsEmpty());
    CHECK(items[0].name == editor::ShellTryoutViewportSettingsSection);
}

} // namespace tryout_volume_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
