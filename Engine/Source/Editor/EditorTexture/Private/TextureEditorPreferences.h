#pragma once

#include "EditorTextureLog.h"

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <EditorTexture/TextureEditorSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 텍스처 편집기 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/TextureEditor.ko.md 3장 5). 모듈이
// 하나를 쥐고 열린 창이 모두 나눠 쓴다. 설정 문맥이 붙으면(Attach) 값은 문맥의
// TextureEditorSettings이고 바꾸면 사용자 층에 쓰고 저장한다. 붙지 않았으면 자기 값만 바꾼다(시험).
// UI 스레드 전용이다.
//
// 사용 예:
//   preferences.Attach(*context, platform::PhysicalFileSystem());   // 첫 창을 만들 때
//   (void)preferences.SetDrawBorder(false);
//   preferences.Detach();                                           // 모듈을 내릴 때
class TextureEditorPreferences final {
public:
    TextureEditorPreferences() noexcept = default;

    TextureEditorPreferences(const TextureEditorPreferences&) = delete;
    TextureEditorPreferences& operator=(const TextureEditorPreferences&) = delete;

    // 지금 값이다. 참조의 내용은 다음 바꾸기·설정 Sync가 바꾼다.
    const TextureEditorSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    // 값 하나를 바꾼다(같으면 무동작). 붙었으면 그 필드만 사용자 층에 쓰고 Sync한 뒤 저장한다.
    // 사용자 층 폴더가 없으면 메모리 값만 두고 Info 한 번이다. 오류(Error를 남긴다): 층 입력·Sync·
    // 저장의 오류.
    Result<void> SetFit(TextureViewFit fit) noexcept;
    Result<void> SetSampling(TextureViewSampling sampling) noexcept;
    Result<void> SetBackground(TextureViewBackground background) noexcept;
    Result<void> SetDrawBorder(bool isDrawn) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 문맥은 Detach까지 산다. 오류: 다른 문맥이 붙어 있음
    // InvalidArgument, 문맥에 TextureEditorSettings가 없음 NotFound(Warning).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    TextureEditorSettings own_{};
    UserSettingsWriter writer_{LogEditorTexture, "texture editor"};
    const TextureEditorSettings* attached_ = nullptr;
};

// 두 설정이 같은가다(화면이 다시 그릴지 본다).
bool SameTextureEditorSettings(const TextureEditorSettings& left,
                               const TextureEditorSettings& right) noexcept;

} // namespace rocks::editor
