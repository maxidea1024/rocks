#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class LevelViewportPanel;
class MenuFillContext;
class MenuOwnerToken;
class MenuRegistry;

// 레벨 viewport 툴바 메뉴 이름과 묶음이다(Docs/Design/RocksStrata 37.12절 6 — UE
// "LevelEditor.ViewportToolbar"·"Left"·"Right").
inline constexpr StringView LevelViewportToolbarMenuName = "LevelEditor.ViewportToolbar";
inline constexpr StringView LevelViewportToolbarLeftSection = "Left";
inline constexpr StringView LevelViewportToolbarRightSection = "Right";

// Camera 메뉴 숫자 칸 범위다(UE CreateCameraSpeedMenu — 값 [AbsoluteMinSpeed, AbsoluteMaxSpeed],
// 끌기 [MinUISpeed, MaxUISpeed], 지수 3. Field of View 범위는 EditorViewportMinFov·MaxFov).
inline constexpr double LevelViewportCameraSpeedSliderMin = 0.33;
inline constexpr double LevelViewportCameraSpeedSliderMax = 32.0;
inline constexpr float LevelViewportCameraSpeedExponent = 3.0f;

// 레벨 viewport 툴바 등록이다(37.12절 6 — UE UnrealEdViewportToolbar). 툴바 메뉴를 등록하고
// 동적 묶음 `Left`(Transform — 모드 버튼 넷·좌표계 버튼과 고르기 메뉴, 42.8절 5·9. Snapping은
// ST9c5)와
// `Right`(Camera·View Modes· Performance and Scalability·Settings 콤보)를 더한다. 동적 묶음은
// 채우기 문맥의 LevelViewportToolbarContext로 패널을 찾는다(없으면 Warning 뒤 빈 묶음).
//
// 사용 예(모듈 Startup):
//   (void)toolbar.Register(shell->Menus(), menus);
//
// 수명: LevelEditor 모듈이 하나를 쥔다(메뉴 소유자 토큰보다 먼저 선언 — 콤보 delegate가 이 객체의
// allocator를 쓴다). UI 스레드 전용이다.
class LevelViewportToolbar final {
public:
    explicit LevelViewportToolbar(Allocator& allocator) noexcept;

    LevelViewportToolbar(const LevelViewportToolbar&) = delete;
    LevelViewportToolbar& operator=(const LevelViewportToolbar&) = delete;

    // 툴바 메뉴와 두 묶음을 owner로 등록한다. 오류는 등록부의 것이다(실패하면 owner를 놓아 뺀다 —
    // 부르는 쪽 몫).
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner) noexcept;

private:
    Result<void> FillLeft(ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept;
    Result<void> FillRight(ui::ToolBarBuilder& bar, const MenuFillContext& fill) noexcept;
    Result<void> FillGizmoSpaces(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    Result<void> FillCamera(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    // Camera 메뉴의 Exposure 묶음이다(렌더러 51.4.6절 PP1f5 — UE PopulateCameraMenu Auto Exposure).
    Result<void> FillExposure(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    Result<void> FillViewModes(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    Result<void> FillShow(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    Result<void> FillPerformance(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    Result<void> FillSettings(ui::MenuBuilder& menu, LevelViewportPanel& panel) noexcept;
    // panel을 쥐고 fill을 부르는 콤보 메뉴 채우기를 만든다.
    Result<ui::MenuFill>
    MakeFill(LevelViewportPanel& panel,
             Result<void> (LevelViewportToolbar::*fill)(ui::MenuBuilder&,
                                                        LevelViewportPanel&) noexcept) noexcept;

    Allocator& allocator_;
};

} // namespace rocks::editor
