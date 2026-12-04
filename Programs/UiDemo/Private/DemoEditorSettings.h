#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>

namespace rocks::ui {

class BindingManager;
class TransformRowValue;

// UiDemo 편집기 설정 파일이다(Docs/Design/UiToolkit 34.8절 — Saved/UiDemo/): 단축키는
// KeyBindings.json5(BindingManager JSON5), 배율 잠금은 EditorSettings.json5의
// "TransformInput.PreserveScaleRatio"(UE SelectionDetails.PreserveScaleRatio). DemoColorThemes와
// 같은 규칙이다: 시작 때 읽고, EnableSaving 뒤로는 바뀔 때마다 원자적으로 쓴다. 손상 파일은 첫 저장
// 전에 원본을 *.corrupt.json5로 남기고(남기지 못하면 저장하지 않는다), 있던 파일을 읽지 못했으면 그
// 파일은 저장하지 않는다. 자체 시험·캡처는 저장을 켜지 않는다(사용자 파일을 바꾸지 않는다).
//
// bindings·scale은 이 객체보다 오래 살아야 한다.
class DemoEditorSettings {
public:
    DemoEditorSettings(Allocator& allocator, BindingManager& bindings,
                       TransformRowValue* scale) noexcept;
    ~DemoEditorSettings() noexcept;
    DemoEditorSettings(const DemoEditorSettings&) = delete;
    DemoEditorSettings& operator=(const DemoEditorSettings&) = delete;

    // 두 파일을 읽어 적용한다. 없으면 기본 상태, 읽기 실패·손상은 경고 로그와 기본 상태다.
    void Load() noexcept;
    // 바뀔 때마다 저장한다. 구독 실패(할당)는 그 오류다.
    Result<void> EnableSaving() noexcept;

private:
    // 설정 파일 하나의 읽기 상태다.
    struct SettingsFile {
        StringView name;
        StringView corruptName;
        // 손상 파일의 원본 바이트다(첫 저장 전에 남긴다 — 비면 손상 아님).
        Array<uint8> original;
        bool corrupt = false;
        // 시작 때 있던 파일을 읽지 못했다(덮어쓰지 않게 저장을 막는다)·그 까닭을 한 번 남겼다.
        bool unreadable = false;
        bool unreadableReported = false;
    };

    // 파일을 읽는다(없으면 exists 거짓). 실패는 그 파일 저장을 막고 로그를 남긴다.
    bool Read(SettingsFile& file, bool& exists) noexcept;
    void LoadSettings() noexcept;
    void Write(SettingsFile& file, StringView text) noexcept;
    void SaveBindings() noexcept;
    void SaveSettings() noexcept;

    Allocator& allocator_;
    BindingManager& bindings_;
    TransformRowValue* scale_;
    SettingsFile bindingsFile_;
    SettingsFile settingsFile_;
    DelegateHandle subscription_{};
    bool saving_ = false;
};

} // namespace rocks::ui
