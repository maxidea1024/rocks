#pragma once

#include "../../../Runtime/EngineAudio/Tests/AudioEngineTestSupport.h"
#include "../Private/SoundPreviewPlayer.h"
#include "EditorSoundTestSupport.h"

#include <Base/Compiler.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <TestSupport/Test.h>

// 사운드 미리듣기 재생기 시험이 나누는 장면이다. 장치는 Null Manual이라 시간을 기다리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::sound_preview_test {

// 에셋 세션을 건 셸 재료와 재생기다.
struct PreviewScene {
    PreviewScene(const char* projectTag, const char* engineTag, bool output = true) noexcept
        : host(engine_audio_test::DeterministicOptions(output)), sounds(projectTag, engineTag),
          extensions(sounds.env.allocator), player(sounds.env.allocator) {
        extensions.AttachAssetSession(&sounds.scene.session);
        player.Attach({.extensions = extensions,
                       .notifications = notifications,
                       .modules = test::ProcessModules()});
        ready = host.Registered() && sounds.ready;
    }

    // 셸 프레임 하나와 장치 콜백이다.
    void Frame() noexcept {
        player.Tick();
        if (AudioEngineSubsystem* audio = player.Audio(); audio != nullptr) {
            engine_audio_test::PumpDevice(audio, engine_audio_test::PumpFrames);
        }
    }

    // 엔진이 쉴 때까지 돈다. 상한 안에 쉬지 않으면 거짓이다.
    bool RunUntilIdle() noexcept {
        for (uint32 frame = 0; frame < engine_audio_test::MaxTestFrames; ++frame) {
            if (!player.NeedsFrames()) {
                return true;
            }

            Frame();
        }

        return false;
    }

    engine_audio_test::HostOptionsScope host;
    editor_sound_test::SoundScene sounds;
    editor::ShellExtensions extensions;
    editor::EditorNotifications notifications;
    editor::SoundPreviewPlayer player;
    bool ready = false;
};

} // namespace rocks::sound_preview_test

#endif // ROCKS_WITH_EDITOR_DATA
