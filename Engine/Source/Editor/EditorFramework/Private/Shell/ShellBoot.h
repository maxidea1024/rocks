#pragma once

#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class ConsoleSession;
class StyleRegistry;
class StyleSet;
class TextShaper;
class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

struct EditorShellArgs;
class CreatedProjectPaths;
class RecentProjects;

// 셸 시작의 공용 함수다(Docs/Design/RocksStrata 43.4.1절 1 — 주 창 경로 RunWindows와 홈 창 경로
// RunHome이 함께 쓴다). UI 스레드 전용이다.

// 엔진 폴더 기준 에디터 그림 폴더다(UE Engine/Content/Editor/Slate — 엔진 UI 그림
// Content/Ui/Icons와 나눈다, 22.5절 ST8a4 6).
inline constexpr StringView EditorIconDirectory = "Content/Editor/Icons";
// 최근 프로젝트 파일 폴더다(UserDataDirectory 아래 — 30장 STD125).
inline constexpr StringView RecentProjectsDirectory = "/RocksStrata";
// 시작 화면을 넘기기 전 그리지 않은 Step 뒤에 기다리는 시간(밀리초)이다(16.14절).
inline constexpr uint32 SplashPollMilliseconds = 16;

// 셸 스타일 등록부와 그 안의 StrataStyle 집합이다(집합은 셸 수명 동안 SharedPtr로 쥔다 — 등록부의
// FindSetRaw 주소는 다음 등록까지만 유효하다).
struct ShellStyles {
    SharedPtr<ui::StyleRegistry> registry;
    SharedPtr<ui::StyleSet> strata;
};

// 셸 스타일 등록부를 만든다: 표준 집합 위에 StrataStyle(부모 EditorStyle)을 등록한다(16.13절).
// 오류: 할당 실패, 스타일 등록 오류.
Result<ShellStyles> MakeShellStyles(Allocator& allocator) noexcept;

// 글자 레이블을 패널 셰이퍼로 묶어 만드는 함수다(창 제목·메뉴·탭·상태 표시줄·패널 — 그 창의
// 언어로 풀린다, Docs/Design/Localization 9.2c절 LZ2c2). 실패는 원인을 남긴다. Delegate는 복사되지
// 않으므로 쓰는 곳마다 새로 만든다.
PanelLabelFactory MakeLabelFactory(Allocator& allocator,
                                   const SharedPtr<ui::TextShaper>& shaper) noexcept;

// 시작 화면을 넘긴다(16.14절, Docs/Design/SplashScreen 9.4절 2): 숨긴 primary를 한 번 그리고 시작
// 화면의 최소 표시 시간이 지나면 primary를 보인다. 보인 뒤 한 프레임을 더 그린 다음 시작 화면을
// 닫는다(숨긴 창에 낸 present가 보이는 순간 남는다는 보장이 없다 — 빈 창 틈을 없앤다). primary가
// 그 사이 닫히면 시작 화면만 닫는다. 어느 길이든 시작 화면은 닫힌다. 오류: 프레임 실패(Error 로그).
Result<void> ShowAfterSplash(const EditorShellArgs& args, ui::UiWindowSet& windows,
                             ui::UiWindow& primary) noexcept;

// 첫 화면을 그릴 때까지 돈다: 시작 화면이 있으면 ShowAfterSplash, 없으면 primary를 그린 첫
// Step까지다. 이 뒤는 "시작에 성공했다"로 본다(자동 로드 진행 표지를 지우는 자리 — 43장 STD263).
// primary가 그 전에 닫혀도 성공이다. 오류: 프레임 실패(Error 로그).
Result<void> ShowFirstFrame(const EditorShellArgs& args, ui::UiWindowSet& windows,
                            ui::UiWindow& primary) noexcept;

// 최근 프로젝트 파일을 읽는다(30장 STD125 — UserDataDirectory/RocksStrata). 참이면 읽었다(형식
// 오류·읽기 실패는 저장소가 원인을 남기고 빈 목록이다). 뿌리를 얻지 못하면 Warning 뒤 거짓이다(최근
// 목록 없이 간다).
bool LoadRecentProjects(Allocator& allocator, RecentProjects& recent) noexcept;

// 새 프로젝트를 만든 위치를 읽는다(43.4.3절 STD389 — 최근 프로젝트와 같은 폴더). 읽지 못하면
// Warning을 남기고 이번 실행에서만 기억한다.
void LoadCreatedProjectPaths(Allocator& allocator, CreatedProjectPaths& created) noexcept;

// 사용자 콘솔 이력 파일을 붙인다(RocksStrata 44.4.3 2 — 최근 프로젝트와 같은 폴더). 폴더를 찾지
// 못하면 Warning 뒤 이번 실행에서만 기억한다.
void LoadConsoleHistory(Allocator& allocator, ui::ConsoleSession& console) noexcept;

} // namespace rocks::editor
