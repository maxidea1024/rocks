#pragma once

#include <EditorAudio/SoundGraphEditorUserSettings.h>

namespace rocks::editor {

class ShellExtensions;

// SoundGraph 편집기의 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/AudioSystem 3.60b.5절). 셸에 설정
// 문맥이 있으면 그 값이고, 바꾸면 사용자 파일에 저장한다. 없으면(시험) 자기 값만 쓴다.
//
// 사용 예:
//   preferences.Attach(extensions);
//   if (preferences.AnimatesWires()) { ... }
//   preferences.SetAnimatesWires(false);   // 열린 창 모두에 닿는다
//   preferences.Detach();
//
// UI 스레드 전용이다.
class SoundGraphEditorPreferences final {
public:
    void Attach(ShellExtensions& extensions) noexcept {
        extensions_ = &extensions;
    }

    void Detach() noexcept {
        extensions_ = nullptr;
    }

    bool AnimatesWires() const noexcept {
        return Values().animateWires;
    }

    // 실패는 로그로 남긴다. 값을 받지 못했으면 앞 값 그대로고, 저장만 못 했으면 이번 실행 동안
    // 남는다.
    void SetAnimatesWires(bool animates) noexcept;

private:
    const SoundGraphEditorUserSettings& Values() const noexcept;

    ShellExtensions* extensions_ = nullptr;
    SoundGraphEditorUserSettings own_{};
    // 저장할 폴더가 없음을 이미 알렸다.
    bool unsavedNoted_ = false;
};

} // namespace rocks::editor
