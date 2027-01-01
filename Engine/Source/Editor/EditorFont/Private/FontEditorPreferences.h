#pragma once

#include "EditorFontLog.h"

#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <EditorFont/FontEditorSettings.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 미리보기의 두 색이다.
enum class FontPreviewColor : uint8 {
    Background,
    Foreground,
};

// 글꼴 편집기 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/Font 17.3절). 모듈이 하나를 쥐고 열린
// 창이 모두 나눠 쓴다. 설정 문맥이 붙으면 값은 문맥의 FontEditorSettings이고, 바꾸면 사용자 층에
// 쓰고 저장한다. 붙지 않았으면 자기 값만 바꾼다(시험). UI 스레드 전용이다.
//
// 사용 예:
//   preferences.Attach(*context, platform::PhysicalFileSystem());   // 첫 창을 만들 때
//   (void)preferences.SetColor(FontPreviewColor::Background, chosen);
//   preferences.Detach();                                           // 모듈을 내릴 때
class FontEditorPreferences final {
public:
    FontEditorPreferences() noexcept = default;

    FontEditorPreferences(const FontEditorPreferences&) = delete;
    FontEditorPreferences& operator=(const FontEditorPreferences&) = delete;

    // 지금 값이다. 참조의 내용은 다음 바꾸기와 설정 Sync가 바꾼다.
    const FontEditorSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    LinearColor ColorOf(FontPreviewColor which) const noexcept;
    // 색을 바꾼다(저장하는 8비트 값이 같으면 무동작). 사용자 층 폴더가 없으면 메모리 값만 둔다.
    // 오류(Error를 남긴다): 층 입력·Sync·저장의 오류.
    Result<void> SetColor(FontPreviewColor which, const LinearColor& color) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 문맥은 Detach까지 산다. 오류: 다른 문맥이 붙어 있음
    // InvalidArgument, 문맥에 FontEditorSettings가 없음 NotFound(Warning).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    FontEditorSettings own_{};
    UserSettingsWriter writer_{LogEditorFont, "font editor"};
    const FontEditorSettings* attached_ = nullptr;
};

} // namespace rocks::editor
