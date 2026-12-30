#pragma once

#include "AudioInspectorPreferences.h"
#include "AudioInspectorSession.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AudioInspectorPanel;
struct PanelContext;
struct PanelSelfCheckContext;

inline constexpr StringView AudioInspectorPanelId = "AudioInspector";

// Audio Inspector 패널의 셸 등록이다(Docs/Design/AudioSystem 3.61.5절). 처음에는 닫혀 있고 Window
// 메뉴로 연다. 볼 엔진과 설정을 쥐고 프레임마다 화면을 고친다. 소유 스레드 전용이다.
//
// 사용 예:
//   AudioInspectorRegistration inspector(allocator);
//   (void)inspector.Register({.extensions = extensions, .player = player, .tryout = tryout},
//   lease); inspector.Tick();      // 셸 프레임마다, 미리듣기 엔진 프레임 뒤 inspector.Release();
//   // player와 tryout을 놓기 전에
class AudioInspectorRegistration final {
public:
    explicit AudioInspectorRegistration(Allocator& allocator) noexcept;
    ~AudioInspectorRegistration() noexcept;

    AudioInspectorRegistration(const AudioInspectorRegistration&) = delete;
    AudioInspectorRegistration& operator=(const AudioInspectorRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 패널 등록의 오류.
    Result<void> Register(const AudioInspectorSession::Engines& engines,
                          const ModuleLease& lease) noexcept;
    // 패널을 닫고 보던 엔진을 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    void Tick() noexcept;

    bool NeedsFrames() const noexcept {
        return session_.NeedsFrames();
    }

    // 시험이 쓴다.
    AudioInspectorSession& Session() noexcept {
        return session_;
    }

    // 열린 패널의 내용이다(없으면 null).
    SharedPtr<AudioInspectorPanel> Panel() const noexcept {
        return panel_.Lock();
    }

private:
    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept;
    // 지어낸 재생으로 테이블을 채워 보고 되돌린다.
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    // 지어낸 값으로 나머지 탭을 채운다. 오류: 할당 실패.
    Result<void> ShowSampleValues(AudioInspectorPanel& panel) noexcept;

    Allocator& allocator_;
    AudioInspectorPreferences preferences_;
    AudioInspectorSession session_;
    WeakPtr<AudioInspectorPanel> panel_;
    ShellExtensionToken token_;
};

} // namespace rocks::editor
