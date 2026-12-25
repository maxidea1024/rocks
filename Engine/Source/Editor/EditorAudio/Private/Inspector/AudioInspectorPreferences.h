#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorAudio/AudioInspectorUserSettings.h>
#include <EditorAudio/SoundGraphEditorUserSettings.h>

namespace rocks::editor {

class ShellExtensions;

// Audio Inspector의 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/AudioSystem 3.61.5절). 셸에 설정
// 문맥이 있으면 그 값이고, 바꾸면 사용자 파일에 저장한다. 없으면(시험) 자기 값만 쓴다. UI 스레드
// 전용이다.
//
// 사용 예:
//   preferences.Attach(extensions);
//   const bool decibels = preferences.Values().showDecibels;
//   preferences.SetShowsDecibels(!decibels);
//   preferences.Detach();
class AudioInspectorPreferences final {
public:
    explicit AudioInspectorPreferences(Allocator& allocator) noexcept
        : allocator_(allocator), own_(allocator) {
    }

    void Attach(ShellExtensions& extensions) noexcept {
        extensions_ = &extensions;
    }

    void Detach() noexcept {
        extensions_ = nullptr;
    }

    // 지금 값이다. 설정이 바뀌면 가리키는 값도 바뀐다.
    const AudioInspectorUserSettings& Values() const noexcept;

    // Output에 보일 분석기다. 목표 Loudness와 True Peak 한도는 SoundGraph 편집기와 함께 쓴다.
    SoundGraphEditorUserSettings OutputAnalyzers() const noexcept;

    // 실패는 로그로 남긴다(값을 받지 못했으면 앞 값 그대로다).
    void SetShowsDecibels(bool shows) noexcept;

    // 사용자가 table의 column을 보이거나 숨겼으면 그 값이다. 바꾼 적이 없으면 비었다.
    Optional<bool> StoredColumnVisibility(StringView table, StringView column) const noexcept;

    // 사용자가 column을 보이거나 숨긴 것을 남긴다. 처음(visibleAtFirst)과 같아졌으면 남긴 것을
    // 지운다. 다른 열과 다른 테이블의 것은 그대로다. 실패는 로그로 남긴다.
    //
    // 사용 예:
    //   preferences.SetColumnVisible("Playbacks", "LowPass", true, false);
    void SetColumnVisible(StringView table, StringView column, bool visible,
                          bool visibleAtFirst) noexcept;

private:
    using ColumnList = Array<String> AudioInspectorUserSettings::*;

    const AudioInspectorUserSettings* Shared() const noexcept;
    // list에 entry가 있거나 없게 하고, 바뀌었으면 target에 저장한다.
    Result<void> KeepColumn(ColumnList list, StringView target, StringView entry,
                            bool kept) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    AudioInspectorUserSettings own_;
};

} // namespace rocks::editor
