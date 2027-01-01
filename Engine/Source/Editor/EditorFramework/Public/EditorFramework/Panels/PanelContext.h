#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class UiRenderer;

} // namespace rocks::ui

namespace rocks {

class ModuleLoader;
class TypeRegistry;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorCommands;
class EditorNotifications;
class EditorLevelSession;
class EditorWorldView;
class AssetThumbnailService;
class LevelViewportKeys;
class MenuRegistry;
class PanelHost;
class ShellAssetBrowsing;
class ShellAssetEvents;
class ShellContentSaving;
class ShellLightingState;
class ShellLightingViews;
class ShellNavigationState;
class ShellTryoutState;
class SourceCodeAccess;
class SparksProject;
class StartupProject;
class TryoutViewports;
class MessageLogRegistry;
class ShellSceneRendering;

// 패널 내용 함수가 받는 셸 재료다(Docs/Design/RocksStrata 22.2절 STD46). 탭을 열 때마다 셸이
// 만들어 넘긴다 — 참조·포인터는 그 호출 동안 유효하고, 패널이 쥐려면 아래 수명을 따른다.
struct PanelContext {
    // 패널 부품을 만들 allocator다(독 영역이 준다).
    Allocator& allocator;
    // 셸 글꼴 셰이퍼다(글자 레이블·목록 행 — 셸 수명 동안 산다, 쥐어도 된다).
    SharedPtr<ui::TextShaper> shaper;
    // 셸 에셋 세션이다(없을 수 있다 — 에셋 세션 없이 도는 셸). 패널보다 오래 산다(셸이 독
    // 영역·등록부·창 집합보다 먼저 만든다 — 22.4절 2).
    EditorAssetSession* assets = nullptr;
    // 에셋 세션 revision이 바뀌면 알리는 곳이다(assets가 있으면 있다 — 패널보다 오래 산다).
    ShellAssetEvents* assetEvents = nullptr;
    // 셸 타입 세션의 형식 등록부다(에셋 형식 이름 — 22.5절 ST8a4 4, assets가 있으면 있다). 패널보다
    // 오래 산다.
    TypeRegistry* types = nullptr;
    // 에셋 종류 등록부다(형식 이름·아이콘·범주·열기 — 33장 STD146, 셸 모듈 수명). 패널보다 오래
    // 산다. 없을 수 있다.
    AssetKindRegistry* kinds = nullptr;
    // 셸 편집 레벨 세션이다(Outliner 등 — 24.5절 세부 9, assets가 있으면 있다). 패널보다 오래 산다.
    EditorLevelSession* levels = nullptr;
    // Outliner와 Inspector가 보는 World다(54장 STD371 — Tryout이 돌면 게임 World). 패널보다 오래
    // 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 levels를 본다).
    EditorWorldView* worldView = nullptr;
    // 셸 메뉴 등록부다(문맥 메뉴 채우기 — 25장 STD82, 셸 모듈 수명). 패널보다 오래 산다. 없을 수
    // 있다.
    MenuRegistry* menus = nullptr;
    // 셸 명령 등록부다(패널 범위 명령 목록의 Generic 정의·바인딩 — 26장 STD88, 셸 모듈 수명).
    // 패널보다 오래 산다. 없을 수 있다(그때 패널은 Warning 뒤 명령 키·명령 항목 없이 돈다).
    EditorCommands* commands = nullptr;
    // 셸 창 단위 명령 목록이다(File New Level·Open Level 등 — Docs/Design/RocksStrata 38장
    // STD207·세부 6, 셸 수명). 패널이 쥐어도 되지만 셸보다 오래 쥐지 않는다(매핑 동작이 셸 재료를
    // 가리킨다). 패널은 Execute·IsEnabled·정의 문구만 쓴다(매핑을 바꾸지 않는다). 없을 수 있다(셸
    // 밖 시험 패널 — 그때 이 명령을 부르는 단추가 없다).
    SharedPtr<const ui::CommandList> mainFrameCommands{};
    // 셸 Tryout 상태다(36장 36.3절 16 — Tryout 중 배치 꺼짐, 셸 수명). 패널보다 오래 산다. 없을 수
    // 있다(셸 밖 시험 패널 — 그때 Tryout이 없는 것으로 본다).
    const ShellTryoutState* tryout = nullptr;
    // 열린 레벨의 구운 조명 상태다(Docs/Design/Ignis 14.16.7절 — viewport의 다시 구우라는 알림, 셸
    // 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 알림이 없다).
    ShellLightingState* lighting = nullptr;
    // 구운 조명을 보는 보기 모드의 자료를 만드는 셸이다(Docs/Design/Ignis 14.19.7절, 셸 수명).
    // 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 그 모드에 자료가 오지 않는다).
    ShellLightingViews* lightingViews = nullptr;
    // 열린 레벨의 navmesh 상태다(Docs/Design/Navigation 15.7절 — viewport의 다시 지으라는 알림, 셸
    // 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 알림이 없다).
    ShellNavigationState* navigation = nullptr;
    // 셸 알림 서비스다(27장 STD93 — 셸 모듈 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험
    // 패널).
    EditorNotifications* notifications = nullptr;
    // 셸 에셋 브라우저 연결이다(29장 ST6b3d 세부 5 — Asset Browser가 걸고 Inspector가 선택을
    // 읽는다, 셸 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널).
    ShellAssetBrowsing* assetBrowsing = nullptr;
    // 셸 폴더 저장 서비스다(36장 36.3절 13 — Asset Browser 폴더 Save All, 셸 수명). 패널보다 오래
    // 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 Save All 항목이 없다).
    ShellContentSaving* saving = nullptr;
    // 호스트 설정 문맥이다(엔진·프로젝트·사용자 층 — Docs/Design/RocksStrata 31장 STD139·세부 11,
    // EditorShellArgs::settings 그대로). 셸 프레임이 Sync한다. 패널보다 오래 산다. 없을 수
    // 있다(시험 셸·부품 갤러리).
    config::ConfigContext* settings = nullptr;
    // 프로세스 모듈 로더다(EditorShellArgs::modules 그대로 — 설정 화면이 형식 등록기를 붙인다,
    // STD138). 로더 스레드(셸 스레드)에서만 쓰고 Load 중이 아닐 때만 등록기를 붙인다. 패널보다 오래
    // 산다. 없을 수 있다.
    ModuleLoader* modules = nullptr;
    // 셸 소스 열기 서비스다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2 — Message Log
    // 행이 소스를 연다, 셸 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널).
    SourceCodeAccess* sourceCode = nullptr;
    // 연 프로젝트의 Sparks 원문과 저장 컴파일이다(Docs/Design/LevelScript 11.10절 LS4c5 — 셸 수명).
    // 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널).
    SparksProject* sparks = nullptr;
    // 셸 Message Log 등록부다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D2 — Message
    // Log 패널이 listing을 보인다, 셸 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널).
    MessageLogRegistry* messageLogs = nullptr;
    // 셸 장면 렌더 서비스다(Docs/Design/RocksStrata 37장 STD191 — viewport 렌더 타깃·장면 프레임,
    // 셸 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 viewport는 장면을 그리지
    // 않는다).
    ShellSceneRendering* scenes = nullptr;
    // "Load on Startup" 설정이다(43장 STD262 — 설정 화면 Startup 행이 보이고 바꾼다, 셸 수명).
    // 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 그 행이 없다).
    StartupProject* startupProject = nullptr;
    // 받지 않은 키를 지금 레벨 viewport에 보내는 길이다(37.17절 STD276, 셸 수명). 패널보다 오래
    // 산다. 없을 수 있다(셸 밖 시험 패널 — 그때 키는 위로 올라간다).
    LevelViewportKeys* levelKeys = nullptr;
    // Tryout 게임 화면을 끼울 자리의 등록부다(53.2절 STD380 — 레벨 viewport가 자기를 등록한다, 셸
    // 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널).
    TryoutViewports* tryoutViewports = nullptr;
    // 에셋 썸네일 서비스다(52장 — 셸 밖이면 null이고, 그때 타일은 종류 그림을 보인다).
    AssetThumbnailService* thumbnails = nullptr;
    // 셸 UI 렌더러다(패널이 자기 그림의 텍스처를 만든다 — 만든 텍스처는 패널이 사라지기 전에
    // 놓는다, 셸 수명). 패널보다 오래 산다. 없을 수 있다(셸 밖 시험 패널).
    ui::UiRenderer* renderer = nullptr;
    // 이 내용이 든 자리와 그 자리의 패널 id다(Docs/Design/RocksStrata 20.10절 STD162 — 독 탭이면
    // 패널 등록부, 서랍이면 셸 서랍). 셸 수명 동안 산다(id 문자열도). 없을 수 있다(셸 밖 시험
    // 패널).
    PanelHost* host = nullptr;
    StringView panel{};
    // 자리가 도구 줄 오른쪽 끝에 두기를 바라는 요소다(서랍의 Dock in Layout 단추 — Docs/Design/
    // RocksStrata 44.4.5절). 도구 줄이 있는 내용은 이것을 줄 끝에 붙인다. 붙이지 않으면(Parent가
    // null) 자리가 내용 위에 줄을 하나 두고 거기에 놓는다. 독 탭이면 null이다.
    SharedPtr<ui::Element> barEnd{};
};

} // namespace rocks::editor
