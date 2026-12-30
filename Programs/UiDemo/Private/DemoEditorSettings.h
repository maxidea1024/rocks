#pragma once

#include "DemoSettingsFile.h"

#include <Core/Delegate.h>

namespace rocks::ui {

class BindingManager;
class TransformRowValue;

// UiDemo 편집기 설정 파일이다(Docs/Design/UiToolkit 34.8절 — Saved/UiDemo/): 단축키는
// KeyBindings.json5(BindingManager JSON5), 배율 잠금은 EditorSettings.json5의
// "TransformInput.PreserveScaleRatio"(UE SelectionDetails.PreserveScaleRatio). 파일 규칙은
// DemoSettingsFile이다(읽지 못한 파일은 덮어쓰지 않고, 손상 원본은 첫 저장 전에 남긴다). 시작 때
// 읽고, EnableSaving 뒤로는 바뀔 때마다 쓴다. 자체 시험·캡처는 읽지도 쓰지도 않는다.
//
// bindings·scale은 이 객체보다 오래 살아야 한다.
class DemoEditorSettings {
public:
    DemoEditorSettings(Allocator& allocator, BindingManager& bindings,
                       TransformRowValue* scale) noexcept;
    ~DemoEditorSettings() noexcept;
    DemoEditorSettings(const DemoEditorSettings&) = delete;
    DemoEditorSettings& operator=(const DemoEditorSettings&) = delete;

    // 두 파일을 읽어 적용한다. 없으면 기본 상태, 읽기 실패·손상은 로그와 기본 상태다.
    void Load() noexcept;
    // 바뀔 때마다 저장한다. 구독 실패(할당)는 그 오류다.
    Result<void> EnableSaving() noexcept;

private:
    void LoadSettings() noexcept;
    void SaveBindings() noexcept;
    void SaveSettings() noexcept;

    Allocator& allocator_;
    BindingManager& bindings_;
    TransformRowValue* scale_;
    DemoSettingsFile bindingsFile_;
    DemoSettingsFile settingsFile_;
    DelegateHandle subscription_{};
    bool saving_ = false;
};

} // namespace rocks::ui
