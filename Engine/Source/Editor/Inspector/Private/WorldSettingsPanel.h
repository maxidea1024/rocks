#pragma once

#include "InspectorPreferencesUse.h"

#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorViewState.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::ui {
class TextShaper;
class UiTimer;
} // namespace rocks::ui

namespace rocks::editor {

class EditorLevelSession;
class EditorNotifications;
class InspectorClassLayouts;
class InspectorValueEditors;
class InspectorView;
class MenuRegistry;
struct PanelSelfCheckContext;

// World Settings 패널 보기 식별자다(펼침 기억 키 앞말 — Docs/Design/RocksStrata 41.3절 1).
inline constexpr StringView WorldSettingsViewId = "WorldSettings";
// World Settings 패널 값 열 비율이다(UE SLevelEditor World Settings 탭 ColumnWidth 0.5).
inline constexpr float WorldSettingsValueColumnRatio = 0.5f;

// 셸 World Settings 패널 내용이다(Docs/Design/RocksStrata 41.3절 1 — UE SLevelEditor
// WorldSettings 탭). 선택과 무관하게 열린 레벨 편집 World의 유효 WorldSettings(World::
// WorldSettingsActor) 하나를 InspectorView에 보인다(이름 줄 없음 — UE HideNameArea, 값 열 0.5).
// 레벨이 없으면 "No level is open"이다. 레벨이 바뀌면(세션 통지) 그리고 유효 WorldSettings가
// 바뀌면(World::AddWorldSettingsListener — 다음 프레임에 한 번) 다시 건다. 읽기 전용 레벨이면 편집
// 명령을 넘기지 않는다(모든 행 읽기 전용 — 29장 STD110). 쓰기는 레벨 세션의 편집 명령이라
// Transaction·undo·dirty가 Details와 같다.
class WorldSettingsPanel final : public ui::Element, private EditorLevelSessionListener {
    ROCKS_UI_ELEMENT(WorldSettingsPanel, ui::Element)

public:
    WorldSettingsPanel(Allocator& allocator, EditorLevelSession& session,
                       SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                       const InspectorValueEditors& editors, const InspectorClassLayouts& layouts,
                       InspectorAssetContext assets, InspectorViewState& state,
                       InspectorPreferences& preferences) noexcept;
    ~WorldSettingsPanel() noexcept override;

    // 보기를 만들고 세션을 구독한 뒤 지금 상태를 보인다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize() noexcept;

    // 사용자 설정을 셸 설정 문맥에 붙인다(Inspector 패널과 같다 — Initialize 앞에 부른다).
    void AttachSettings(config::ConfigContext* settings) noexcept {
        preferencesUse_.Attach(preferences_, settings);
    }

    InspectorView* View() const noexcept {
        return view_.Get();
    }

    // 버튼 함수의 실패를 보일 셸 알림이다(null이면 로그만 — Initialize 앞에 부른다, 패널보다 오래
    // 산다).
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // self-test가 Settings 메뉴 항목을 볼 메뉴 등록부다(null이면 그 검사가 실패한다 — 셸 패널
    // 문맥의 menus, 패널보다 오래 산다).
    void SetMenus(MenuRegistry* menus) noexcept {
        menus_ = menus;
    }

    // 보이는 WorldSettings Actor다(레벨이 없거나 유효 것이 null이면 null).
    ObjectHandle Target() const noexcept {
        return target_;
    }

    // 밀린 다시 걸기를 지금 한다(시험·self-test가 프레임 없이 확인할 때).
    void FlushPending() noexcept;

    // 셸 self-test 검사다(41.3절 5): Settings 메뉴 첫 항목이 World Settings이고, 패널이 Inspector와
    // 같은 탭 묶음이며(이름 줄 없음·값 열 0.5), 레벨이 없으면 빈 안내, self-test 프로젝트면 레벨을
    // 열어 대상이 유효 WorldSettings인지·행 하나를 바꾸고 undo가 되돌리는지 보고 캡처
    // (WorldSettings.ppm)한다. 메뉴 항목 실행으로 열리는지는 셸 Settings 메뉴 검사가 본다. 실패마다
    // Error 로그다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnLevelChanged(EditorLevelSession& session) noexcept override;
    void OnLevelReadOnlyChanged(EditorLevelSession& session) noexcept override;
    static void OnWorldSettingsChanged(void* owner, World& world, ObjectHandle previous,
                                       ObjectHandle current) noexcept;

    // 지금 레벨 World의 listener를 단다(레벨이 없으면 아무것도 안 한다).
    void WatchWorld() noexcept;
    // 단 World가 아직 살아 있으면 뗀다(같은 세대 — 레벨이 바뀌었으면 옛 World는 이미 없다).
    void UnwatchWorld() noexcept;
    void Follow() noexcept;
    Result<void> StartFrameWork() noexcept;
    void RunFrameWork() noexcept;
    bool CheckEdit(const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    const InspectorValueEditors& editors_;
    const InspectorClassLayouts& layouts_;
    InspectorAssetContext assets_{};
    InspectorViewState& state_;
    InspectorPreferences& preferences_;
    InspectorPreferencesUse preferencesUse_;
    SharedPtr<InspectorView> view_;
    SharedPtr<ui::UiTimer> frameTimer_;
    MenuRegistry* menus_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    uint64 requestId_ = 0;
    // listener를 단 World와 그때의 세션 세대다.
    World* watched_ = nullptr;
    uint64 watchedGeneration_ = 0;
    ObjectHandle target_{};
    bool pending_ = false;
    bool listening_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
