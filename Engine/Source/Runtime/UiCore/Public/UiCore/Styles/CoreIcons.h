#pragma once

#include <Core/Math/Vector2.h>
#include <UiCore/VectorImageKey.h>

// 엔진 아이콘 키다(Docs/Design/UiToolkit 17.3절 — Engine/Content/Ui/Icons 아래 경로). 스타일
// 기본값과 위젯이 이 이름으로 아이콘을 가리킨다. UE 대응 이름은 17.3절 표에 있다.
namespace rocks::ui::icons {

// 크기 격자다(UE CoreStyle Icon16x16·Icon20x20 — 14장 Icon sizes).
inline constexpr Vec2 Icon16{16.0f, 16.0f};
inline constexpr Vec2 Icon20{20.0f, 20.0f};
// 콤보 보조 버튼(12)과 알림 상자(24) 크기다(UE Icon12x12·Icon24x24 — 31장).
inline constexpr Vec2 Icon12{12.0f, 12.0f};
inline constexpr Vec2 Icon24{24.0f, 24.0f};

inline constexpr VectorImageKey Check = VectorImageKey::FromPath("CoreWidgets/CheckBox/Check");
inline constexpr VectorImageKey Indeterminate =
    VectorImageKey::FromPath("CoreWidgets/CheckBox/Indeterminate");
inline constexpr VectorImageKey RadioOn = VectorImageKey::FromPath("CoreWidgets/CheckBox/RadioOn");
inline constexpr VectorImageKey RadioOff =
    VectorImageKey::FromPath("CoreWidgets/CheckBox/RadioOff");
inline constexpr VectorImageKey WideChevronDown =
    VectorImageKey::FromPath("CoreWidgets/ComboBox/WideChevronDown");
// 편집 텍스트 오른쪽 끌기 스크롤의 소프트웨어 커서다(UE "SoftwareCursor_Grab" — 23.5절, Rocks가
// 그린 SVG).
inline constexpr VectorImageKey CursorGrab = VectorImageKey::FromPath("CoreWidgets/Cursor/Grab");
inline constexpr VectorImageKey SortUp = VectorImageKey::FromPath("CoreWidgets/TableView/SortUp");
inline constexpr VectorImageKey SortDown =
    VectorImageKey::FromPath("CoreWidgets/TableView/SortDown");
// 보조 정렬 열의 겹 화살표다(UE "sort-up-arrows"·"sort-down-arrows").
inline constexpr VectorImageKey SortUpTwice =
    VectorImageKey::FromPath("CoreWidgets/TableView/SortUpTwice");
inline constexpr VectorImageKey SortDownTwice =
    VectorImageKey::FromPath("CoreWidgets/TableView/SortDownTwice");
inline constexpr VectorImageKey CaretRight = VectorImageKey::FromPath("Common/CaretRight");
inline constexpr VectorImageKey CaretDown = VectorImageKey::FromPath("Common/CaretDown");
inline constexpr VectorImageKey ChevronRight = VectorImageKey::FromPath("Common/ChevronRight");
inline constexpr VectorImageKey ChevronLeft = VectorImageKey::FromPath("Common/ChevronLeft");
inline constexpr VectorImageKey ChevronUp = VectorImageKey::FromPath("Common/ChevronUp");
inline constexpr VectorImageKey ChevronDown = VectorImageKey::FromPath("Common/ChevronDown");
// 뷰포트 툴바 콤보의 작은 아래 화살표다(UE EditorViewport/small-chevron-down 6×6).
inline constexpr VectorImageKey SmallChevronDown =
    VectorImageKey::FromPath("Common/SmallChevronDown");
inline constexpr Vec2 SmallChevronDownSize{6.0f, 6.0f};
inline constexpr VectorImageKey Ellipsis = VectorImageKey::FromPath("Common/Ellipsis");
// 좁은 세로 말줄임이다(UE "Starship/Common/ellipsis-vertical-narrow" 6x24 — 플레이 묶음 Play
// Options 콤보 화살표, Docs/Design/RocksStrata 44.4.1 3, Rocks가 그린 세로 점 셋 SVG).
inline constexpr VectorImageKey EllipsisVerticalNarrow =
    VectorImageKey::FromPath("Common/EllipsisVerticalNarrow");
inline constexpr Vec2 EllipsisVerticalNarrowSize{6.0f, 24.0f};
// 저장하지 않은 것에 겹쳐 그리는 별표다(UE "Icons.DirtyBadge" 12x12 — 에셋 아이콘의 오른쪽 아래,
// 우리가 그린 SVG).
inline constexpr VectorImageKey UnsavedBadge = VectorImageKey::FromPath("Common/UnsavedBadge");
inline constexpr VectorImageKey CloseSmall = VectorImageKey::FromPath("Common/CloseSmall");
inline constexpr VectorImageKey Search = VectorImageKey::FromPath("Common/Search");
// 메뉴 체크 표시다(UE "Menu.Check" — Starship/Common/check).
inline constexpr VectorImageKey MenuCheck = VectorImageKey::FromPath("Common/Check");
// 창 버튼(42x23 판)과 앱 아이콘(24x24)이다(UE "Starship/CoreWidgets/Window/*"·"AppIcon.Small").
inline constexpr VectorImageKey WindowMinimize =
    VectorImageKey::FromPath("CoreWidgets/Window/Minimize");
inline constexpr VectorImageKey WindowMaximize =
    VectorImageKey::FromPath("CoreWidgets/Window/Maximize");
inline constexpr VectorImageKey WindowRestore =
    VectorImageKey::FromPath("CoreWidgets/Window/Restore");
inline constexpr VectorImageKey WindowClose = VectorImageKey::FromPath("CoreWidgets/Window/Close");
inline constexpr VectorImageKey WindowExitFullscreen =
    VectorImageKey::FromPath("CoreWidgets/Window/ExitFullscreen");
inline constexpr VectorImageKey RocksLogo = VectorImageKey::FromPath("Common/RocksLogo");
inline constexpr VectorImageKey Plus = VectorImageKey::FromPath("Common/Plus");
// 원 안 더하기다(UE "Icons.PlusCircle" — 디테일 격자 배열 더하기, Docs/Design/UiToolkit 35.3절,
// Rocks가 그린 SVG).
inline constexpr VectorImageKey PlusCircle = VectorImageKey::FromPath("Common/PlusCircle");
// 거르기 깔때기다(UE "Icons.Filter" — Output Log·Content Browser Filters 단추, 37.3절).
inline constexpr VectorImageKey Filter = VectorImageKey::FromPath("Common/Filter");
// 끌어 옮기는 손잡이다(점 여섯 — Docs/Design/MaterialEditor 15.8절).
inline constexpr VectorImageKey DragHandle = VectorImageKey::FromPath("Common/DragHandle");
inline constexpr VectorImageKey Delete = VectorImageKey::FromPath("Common/Delete");
inline constexpr VectorImageKey Recent = VectorImageKey::FromPath("Common/Recent");
// 잠금·풀림 아이콘이다(UE "Icons.Lock"·"Icons.Unlock" — 변환 입력 배율 잠금, 34.3절).
inline constexpr VectorImageKey Lock = VectorImageKey::FromPath("Common/Lock");
inline constexpr VectorImageKey Unlock = VectorImageKey::FromPath("Common/Unlock");
// 기본값 되돌리기 화살표다(UE "PropertyWindow.DiffersFromDefault" = Starship/Common/ResetToDefault
// 16 — Docs/Design/UiToolkit 34.4절, Rocks가 그린 SVG).
inline constexpr VectorImageKey ResetToDefault = VectorImageKey::FromPath("Common/ResetToDefault");
// 툴바 넘침 버튼의 펼침 아이콘이다(UE WrapButtonStyle ExpandBrush "Common/menu" — Docs/Design/
// UiToolkit 32.2절 ToolBarWrapButtonStyle).
inline constexpr VectorImageKey Menu = VectorImageKey::FromPath("Common/Menu");
// 알림 아이콘이다(UE "Icons.Warning"·"Icons.Error"·"Icons.Info" — 흰 판, 색은 brush tint로 입힌다:
// UE *WithColor 판 대응, Docs/Design/UiToolkit 31.2절).
inline constexpr VectorImageKey Warning = VectorImageKey::FromPath("Common/Warning");
inline constexpr VectorImageKey Error = VectorImageKey::FromPath("Common/Error");
inline constexpr VectorImageKey Info = VectorImageKey::FromPath("Common/Info");
// 성공 원 체크다(UE "Icons.SuccessWithColor" — 흰 판, 색은 tint, 알림 완료 상태 41.2절).
inline constexpr VectorImageKey Success = VectorImageKey::FromPath("Common/Success");
// 도는 진행 고리다(UE "NotificationList.Throbber" — Rocks가 그린 열린 고리, 41.2절).
inline constexpr VectorImageKey Throbber = VectorImageKey::FromPath("Common/Throbber");
// 복사다(UE "Icons.Clipboard"·GenericCommands Copy — 알림 복사 단추 41.2절).
inline constexpr VectorImageKey Copy = VectorImageKey::FromPath("Common/Copy");
// 선택한 것 쓰기·장면에서 고르기다(UE "Icons.Use" use-circle·"Icons.SelectInViewport" — 참조 칸
// 단추, Docs/Design/RocksStrata 29장 ST6b3d 세부 4, Rocks가 그린 SVG).
inline constexpr VectorImageKey Use = VectorImageKey::FromPath("Common/Use");
inline constexpr VectorImageKey SelectInViewport =
    VectorImageKey::FromPath("Common/SelectInViewport");
// 에셋 브라우저에서 찾아가기다(UE "Icons.BrowseContent" — 에셋 참조 칸 단추, Docs/Design/
// RocksStrata 29장 ST6b3d 세부 5, Rocks가 그린 폴더와 돋보기 SVG).
inline constexpr VectorImageKey BrowseContent = VectorImageKey::FromPath("Common/BrowseContent");
// Output Log다(UE "Log.TabIcon" — 상태 표시줄 Output Log 서랍 단추, Docs/Design/RocksStrata
// 20.10절 STD163, Rocks가 그린 글 줄 판 SVG).
inline constexpr VectorImageKey OutputLog = VectorImageKey::FromPath("Common/OutputLog");
// 콘솔이다(UE "Starship/Common/Console" — 상태 표시줄 콘솔 입력, Docs/Design/RocksStrata 44.4.3 2,
// Rocks가 그린 프롬프트 판 SVG).
inline constexpr VectorImageKey Console = VectorImageKey::FromPath("Common/Console");
// 저장·재생·설정이다(UE
// "AssetEditor.SaveAsset"·"PlayWorld.PlayInViewport"·"LevelEditor.GameSettings" — 주 툴바
// Save·Play·Settings, Docs/Design/RocksStrata 20.11절 STD166).
inline constexpr VectorImageKey Save = VectorImageKey::FromPath("Common/Save");
// 모두 저장과 지나온 자리로 가기다(UE "MainFrame.SaveAll"·"Icons.CircleArrowLeft"·
// "Icons.CircleArrowRight" — Asset Browser 도구 막대, Rocks가 그린 SVG).
inline constexpr VectorImageKey SaveAll = VectorImageKey::FromPath("Common/SaveAll");
inline constexpr VectorImageKey CircleArrowLeft =
    VectorImageKey::FromPath("Common/CircleArrowLeft");
inline constexpr VectorImageKey CircleArrowRight =
    VectorImageKey::FromPath("Common/CircleArrowRight");
// 즐겨찾기에 더하기와 빼기다(UE "Icons.Star"·"PropertyWindow.Favorites_Disabled", Rocks가 그린
// SVG).
inline constexpr VectorImageKey Star = VectorImageKey::FromPath("Common/Star");
inline constexpr VectorImageKey StarOutline = VectorImageKey::FromPath("Common/StarOutline");
// 고치기와 다시 읽기다(UE "Icons.Edit"·"Icons.Refresh").
inline constexpr VectorImageKey Edit = VectorImageKey::FromPath("Common/Edit");
inline constexpr VectorImageKey Refresh = VectorImageKey::FromPath("Common/Refresh");
inline constexpr VectorImageKey Play = VectorImageKey::FromPath("Common/Play");
// Tryout 끝내기다(UE "PlayWorld.StopPlaySession" — 주 툴바 Stop, Docs/Design/RocksStrata
// 35.13절 5, Rocks가 그린 둥근 사각형 SVG).
inline constexpr VectorImageKey Stop = VectorImageKey::FromPath("Common/Stop");
// Tryout pause·한 프레임 진행이다(UE "PlayWorld.PausePlaySession"·"PlayWorld.SingleFrameAdvance" —
// 주 툴바 Pause·Skip, 35.14절 4, Rocks가 그린 두 막대·삼각형과 막대 SVG). Resume은 Play 아이콘이다
// (UE "PlayWorld.ResumePlaySession"도 재생 삼각형이다).
inline constexpr VectorImageKey Pause = VectorImageKey::FromPath("Common/Pause");
inline constexpr VectorImageKey Skip = VectorImageKey::FromPath("Common/Skip");
inline constexpr VectorImageKey Settings = VectorImageKey::FromPath("Common/Settings");
// 색 선택 아이콘이다(Docs/Design/UiToolkit 25.2절 — UE ColorPicker.EyeDropperLarge·ModeWheel·
// ModeSpectrum·ColorThemes·ColorThemesSmall·ColorThemesOff, 사각형 모드는 Rocks 추가).
inline constexpr VectorImageKey ColorPickerEyeDropper =
    VectorImageKey::FromPath("ColorPicker/EyeDropper");
inline constexpr VectorImageKey ColorPickerModeWheel =
    VectorImageKey::FromPath("ColorPicker/ModeWheel");
inline constexpr VectorImageKey ColorPickerModeSpectrum =
    VectorImageKey::FromPath("ColorPicker/ModeSpectrum");
inline constexpr VectorImageKey ColorPickerModeSquare =
    VectorImageKey::FromPath("ColorPicker/ModeSquare");
inline constexpr VectorImageKey ColorThemes = VectorImageKey::FromPath("ColorPicker/ColorThemes");
inline constexpr VectorImageKey ColorThemesSmall =
    VectorImageKey::FromPath("ColorPicker/ColorThemesSmall");
inline constexpr VectorImageKey ColorThemesOff =
    VectorImageKey::FromPath("ColorPicker/ColorThemesOff");

} // namespace rocks::ui::icons
