#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Meta/TypeSchema.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class StartupProject;

// Editor Preferences › Loading & Saving › Startup의 "Load on Startup"
// 행이다(Docs/Design/RocksStrata 43장 STD262 — UE FEditorLoadingSavingSettingsCustomization이 홈
// 화면 설정을 이 범주에 끼우는 것). 값은 설정 층이 아니라 StartupProject(자동 로드 파일)에 있어
// 사용자 정의 행이다. 설정 보기는 절마다 같은 대리 형식(SettingsSectionObject)을 쓰므로, 보기가
// SetSection으로 알린 절이 LoadingSavingSettings일 때만 행을 더한다.
//
// 수명: startup·notifications는 이 객체보다, 이 객체는 Inspector 보기보다 오래 산다. UI 스레드
// 전용이다.
class StartupProjectLayout {
public:
    // startup이 null이면 행이 없다(셸 밖 시험 보기). allocator는 실패 알림을 만들 때 쓴다(이
    // 객체보다 오래 산다).
    void Initialize(Allocator& allocator, StartupProject* startup,
                    EditorNotifications* notifications) noexcept {
        allocator_ = &allocator;
        startup_ = startup;
        notifications_ = notifications;
    }

    // 보기가 이제 보일 절의 형식이다(대상을 바꾸기 전에 부른다).
    void SetSection(TypeId section) noexcept {
        section_ = section;
    }

    // Inspector 보기에 걸 배치다(이 객체를 가리킨다).
    InspectorInstanceLayout MakeLayout() noexcept;

private:
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<SharedPtr<ui::Element>> MakeCombo(Allocator& allocator) noexcept;
    void Reset() noexcept;
    bool IsResetVisible() const noexcept;

    Allocator* allocator_ = nullptr;
    StartupProject* startup_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    TypeId section_{};
    // 마지막 짓기의 위젯 재료와 다시 짓기 요청이다(짓기마다 새로 읽는다).
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
};

} // namespace rocks::editor
