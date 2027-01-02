#pragma once

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 사용자 설정에 쓸 값 하나다.
struct UserSettingValue {
    // `<Branch>.<Section>.<필드>`다.
    StringView target;
    // 명령행 값 표기다.
    StringView value;
};

// 에디터 도구가 자기 사용자 설정을 바꾸는 공용 길이다. 필드 하나를 사용자 층에 쓰고 Sync한 뒤
// 저장하며, 거부 이유와 실패를 부르는 쪽의 로그 분류로 남긴다. 설정 문맥이 없는 실행(시험)은 붙이지
// 않고 자기 값을 쓴다. 텍스처 편집기·머티리얼 편집기의 설정이 쓴다.
//
// 사용 예:
//   UserSettingsWriter writer(LogEditorTexture, "texture editor");
//   auto value = writer.Attach(config, files, GeneratedType<TextureEditorSettings>::Id());
//   if (value) { settings = static_cast<const TextureEditorSettings*>(value.Value()); }
//   (void)writer.Write("Editor.TextureEditor.drawBorder", "false");
//   writer.Detach();
//
// 수명: 문맥과 파일 시스템은 Detach까지 산다. subject는 이 객체보다 오래 산다(문자열 리터럴).
// 스레드: 설정 문맥의 소유 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API UserSettingsWriter final {
public:
    // subject는 로그에 넣는 도구 이름이다("texture editor").
    UserSettingsWriter(const LogCategory& category, StringView subject) noexcept
        : category_(category), subject_(subject) {
    }

    UserSettingsWriter(const UserSettingsWriter&) = delete;
    UserSettingsWriter& operator=(const UserSettingsWriter&) = delete;

    bool IsAttached() const noexcept {
        return config_ != nullptr;
    }

    // 문맥을 붙이고 설정 값(type — Sync가 그 자리의 내용을 바꾼다)의 주소를 돌려준다. 같은 문맥을
    // 다시 붙이면 같은 주소다. 오류: 다른 문맥이 붙어 있음 InvalidArgument(Error), 문맥에 그 설정이
    // 등록되지 않음 NotFound(Warning — 바꾼 값은 메모리에만 남는다).
    Result<const void*> Attach(config::ConfigContext& config, platform::FileSystem& files,
                               TypeId type) noexcept;
    void Detach() noexcept;

    // target 필드(`<Branch>.<Section>.<필드>`)에 value(명령행 값 표기)를 쓰고 저장한다. 사용자 층
    // 폴더가 없으면 메모리 값만 두고 성공이다(Info 한 번). 오류(Error를 남긴다): 붙지 않음
    // NotReady, 층 입력·Sync·저장의 오류.
    Result<void> Write(StringView target, StringView value) noexcept;

    // 여러 값을 쓰고 Sync와 저장을 한 번만 한다(예: 창의 크기와 자리). 오류는 위와 같다. 층 입력이
    // 거부되면 거기서 멈추고, 앞에 쓴 값은 메모리에 남는다.
    //
    // 사용 예:
    //   const UserSettingValue values[] = {{"Editor.Tryout.newWindowWidth", width},
    //                                      {"Editor.Tryout.newWindowHeight", height}};
    //   (void)writer.Write(values);
    Result<void> Write(Span<const UserSettingValue> values) noexcept;

    // 값을 쓰되 파일에는 저장하지 않는다. 키를 누르는 동안이나 값을 끄는 동안처럼 되돌리거나 더
    // 바꿀 값에 쓰고, 끝나면 Save를 부른다. 오류는 Write의 저장 밖 오류와 같다.
    //
    // 사용 예(숫자 칸을 끄는 동안과 놓을 때):
    //   (void)writer.Apply("Editor.LevelViewportControls.surfaceOffset", "12.5");
    //   (void)writer.Save();
    Result<void> Apply(StringView target, StringView value) noexcept;
    Result<void> Apply(Span<const UserSettingValue> values) noexcept;

    // 지금 사용자 층을 파일에 저장한다. 사용자 층 폴더가 없으면 성공이다(Info 한 번). 오류(Error를
    // 남긴다): 붙지 않음 NotReady, 저장의 오류.
    Result<void> Save() noexcept;

private:
    const LogCategory& category_;
    StringView subject_;
    config::ConfigContext* config_ = nullptr;
    platform::FileSystem* files_ = nullptr;
    bool unsavedNoted_ = false;
};

} // namespace rocks::editor
