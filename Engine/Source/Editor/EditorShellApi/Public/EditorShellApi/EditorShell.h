#pragma once

#include <Base/Types.h>
#include <EditorShellApi/ShellCommandletArgs.h>

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Module/ModuleImplementation.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/GraphicsBackend.h>

namespace rocks {

class HostSettings;
class LogSystem;
class ModuleLoader;
class TextService;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 인자를 잘못 준 종료 코드다(호스트와 셸이 같은 값을 쓴다).
inline constexpr int32 ShellInvalidArgumentsExitCode = 2;

// 프로젝트를 열지 못한 종료 코드다(Docs/Design/RocksStrata 22.2절 STD43 — 호스트가 위치 인자를 풀지
// 못할 때와 셸이 세션을 열지 못할 때 같은 값을 쓴다).
inline constexpr int32 ShellProjectOpenFailedExitCode = 12;

// 프로젝트 게임 모듈을 적재하지 못한 채 사람 없는 실행(self-test·snapshot)을 끝내는 종료 코드다
// (Docs/Design/RocksStrata 30장 STD124 — 사람이 보는 실행은 다시 빌드 창을 띄운다).
inline constexpr int32 ShellProjectModulesIncompatibleExitCode = 13;

// 게임 모듈을 붙이지 못한 프로젝트를 다시 빌드하는 재료다(Docs/Design/RocksStrata 30.4절 7 ST7d3 —
// 호스트가 Launch의 프로젝트 결과에서 채운다). failed가 참이면 셸이 첫 프레임 갱신에서 다시 빌드
// 창을 띄운다(사람 없는 실행은 호스트가 이미 13으로 끝냈다). 문자열·목록은 RunShell이 끝날 때까지
// 산다.
struct ShellProjectRebuild {
    bool failed = false;
    // 프로젝트 폴더와 이름(기술자 파일 이름 — Editor 타깃은 <이름>Editor)이다.
    StringView projectDirectory{};
    StringView projectName{};
    // 붙이지 못한 까닭(로더 report 문구)이다.
    StringView reason{};
    // 이 프로젝트 Editor 빌드가 만들 게임 모듈 이름이다(창 목록).
    Span<const StringView> expectedModules{};
    // 빌드 구성 이름(Debug·Development·Release — 지금 도는 Strata의 구성)이다.
    StringView configuration{};
};

// 셸이 Tryout 설정 문맥 부트에 넣는 Session 층 대입 하나다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.93절 f-D1 — 봉인 전에 들어가야 부팅 값도 보인다). target은 콘솔 설정 이름 또는
// `<Branch>.<Section>.<필드 경로>`이고 value는 명령행 값 표기다(ConfigContext::AddAssignment). 예:
// `{"script.program_file", "C:/Games/Cave/out/windows-caveeditor-debug/Sparks/..."}`.
struct ShellSettingAssignment {
    StringView target{};
    StringView value{};
};

// 시작 레벨 명령줄 옵션 머리다(`--level=<논리 경로>` — 38장 STD204). 호스트가 값을
// EditorShellArgs::startupLevel에 넣고, 다른 프로젝트로 다시 띄울 때는 뺀다(다른 프로젝트의
// 경로다).
inline constexpr StringView StartupLevelArgument = "--level=";

// "Load on Startup" 자동 로드 파일이다(사용자 데이터 폴더 아래 — Docs/Design/RocksStrata 43장
// STD262). 호스트가 ApplicationDescription::autoLoadProjectFile에 넣어 Launch가 읽고, 셸이 설정을
// 바꿀 때 고친다.
inline constexpr StringView ShellAutoLoadProjectFile = "RocksStrata/AutoLoadProject.txt";

// 에디터 UI 언어 설정의 콘솔 이름이다(Docs/Design/Localization 8.4절 LZ5e5a2 — EditorBackend
// RegionAndLanguageSettings::editorLanguage의 ConsoleName). 호스트가 에디터 UI 번역 서비스를 만들
// 때 읽고 따른다(HostTextServiceDesc::cultureSettingName). 빈 값이면 OS 언어 → 원문 언어다.
inline constexpr StringView EditorCultureSettingName = "internationalization.editor_culture";

// 에디터 UI 서식 언어 설정의 콘솔 이름이다(Docs/Design/Localization 8.8절 LZ10d —
// RegionAndLanguageSettings::editorFormatCulture의 ConsoleName). 호스트가 위 이름과 함께 넘긴다
// (HostTextServiceDesc::formatCultureSettingName). 빈 값이면 OS 지역 서식이다.
inline constexpr StringView EditorFormatCultureSettingName =
    "internationalization.editor_format_culture";

// 셸이 시작 화면에 알리는 시작 단계다(Docs/Design/RocksStrata 16.14절, SplashScreen 7.2a절).
enum class ShellStartupStage : uint8 {
    // 장치를 만들고 렌더 lane 시작 작업(장치 셰이더 집합 열기 — 셰이더 컴파일)을 기다린다.
    Shaders,
    // lane이 시작됐다. 주 창·기본 화면을 만들고 첫 그리기까지다.
    FirstFrame,
};

// 셸 실행 인자다(Docs/Design/RocksStrata 16.2·16.5절). 호스트가 채운다. splash 콜백은 시작 화면이
// 없으면 비어 있다(self-test·snapshot): canHideSplash가 참을 돌려줄 때(최소 표시 시간 — 16.3절)
// hideSplash로 닫는다.
struct EditorShellArgs {
    Allocator* allocator = nullptr;
    ModuleLoader* modules = nullptr;
    // 창을 띄우지 않고(WARP 장치) 셸을 조립·검사한 뒤 끝낸다(16.6절).
    bool selfTest = false;
    // 홈 창 self-test다(`--home-test` — Docs/Design/RocksStrata 43.4.1절 8). selfTest와 함께만
    // 쓴다(셸 RunShell이 장치를 만들기 전에 확인한다 — 아니면 InvalidArguments). 참이면 셸은 주 창
    // 대신 홈 창을 조립해 검사한다.
    bool homeTest = false;
    // 셸 화면을 오프스크린으로 캡처해 사람 확인 그림을 쓴다(16.6절 — 통과 기준이 아니다).
    bool snapshot = false;
    // self-test가 Inspector에 보일지 볼 게임 타입의 도구 이름이다(`--self-test-type=<이름>` — 30장
    // 30.4절 9 ST7e2, 프로젝트 인자와 함께 준다). 비면 그 검사를 하지 않는다. RunShell이 끝날
    // 때까지 산다.
    StringView selfTestType{};
    // self-test가 함께 실을 Sparks 프로젝트의 기술자 경로다(`--self-test-scripts=<.rocksproject>` —
    // Docs/Design/LevelScript 11.10절 "창 검사"). 그 프로젝트의 Editor 타깃 출력에서 컴파일된
    // 프로그램을 읽고 파일은 바꾸지 않는다. 프로젝트 인자 없는 self-test에서만 쓴다. RunShell이
    // 끝날 때까지 산다.
    StringView selfTestScripts{};
    // self-test 가운데 돌 검사다(Docs/Design/RocksStrata 16.15절). selfTest와 함께만 쓰고 홈 창
    // self-test와는 쓰지 않는다. 쉼표로 나눈 이름이며 끝의 *는 앞이 같은 것 모두다. only가 비면
    // 전부다. RunShell이 끝날 때까지 산다.
    //
    // 사용 예: `--self-test --self-test-only=Tryout,NewAsset.*
    // --self-test-skip=NewAsset.StaticMesh`
    StringView selfTestOnly{};
    StringView selfTestSkip{};
    // 고른 검사를 나눈 몫이다(`--self-test-part=2/3` — 셋으로 나눈 둘째). 몫을 모두 돌리면 빠지는
    // 검사가 없다. 비면 나누지 않는다.
    StringView selfTestPart{};
    // 참이면 고른 검사의 이름과 걸리는 시간만 로그로 알리고 끝낸다. 장치와 창을 만들지 않는다.
    bool selfTestList = false;
    // self-test 프로젝트와 캡처를 둘 폴더다(현재 폴더 기준). 비면 Saved/RocksStrata다. 여러
    // self-test를 함께 돌릴 때 저마다 다른 폴더를 준다. 앞 실행의 프로젝트를 지우고 새로 만든다.
    StringView selfTestFolder{};
    // 켜 둔 에디터의 창을 밖의 스크립트가 찍게 할 폴더다(`--capture-requests=<폴더>` — Docs/Design/
    // RocksStrata 16.16절). 비면 하지 않는다. self-test·snapshot과는 쓰지 않는다. RunShell이 끝날
    // 때까지 산다.
    StringView captureRequests{};
    // 시작 때 열 레벨의 논리 경로다(`--level=/Game/Maps/Arena` — Docs/Design/RocksStrata 38장
    // STD204, UE 명령줄 맵 토큰). Load Level at Startup 설정보다 먼저 본다. 비면 설정을 따른다.
    // 사람 없는 실행·엔진 전용·게임 모듈을 붙이지 못한 실행은 Warning과 함께 무시한다. RunShell이
    // 끝날 때까지 산다.
    StringView startupLevel{};
    // 창마다 단계별 프레임 시간을 로그로 남긴다(UI 툴킷 19.5절).
    bool frameStats = false;
    // 그래픽 API 검증 계층(D3D12 debug layer 등)을 켠다(`--graphics-validation` — Docs/Design/
    // RocksStrata 16.5절 1, UE -d3ddebug). 오류는 로그에 남고 끝날 때 개수를 Error로 남긴다.
    // self-test는 이 값과 관계없이 켜고 오류가 있으면 실패한다(16.6절).
    bool graphicsValidation = false;
    // GPU 기반 검증이다(`--gpu-validation` — UE -gpuvalidation). 검증 계층도 켜진다. D3D12만 쓰고
    // 아주 느리다. self-test와 함께 줄 수 있다.
    bool gpuValidation = false;
    // 그래픽 카드 대신 CPU로 그린다(`--warp` — UE -warp). D3D11과 D3D12만 쓴다. 카드를 다른 일이
    // 쓰고 있거나 드라이버의 문제인지 가릴 때 쓴다. 느리다. self-test와 snapshot은 늘 이렇다.
    bool softwareDevice = false;
    // 셸이 장치를 만들 그래픽 backend다. 호스트가 그 backend 모듈을 적재해 등록부
    // (graphics::GraphicsBackendRegistry — 모듈 로더 서비스)에 장치 생성 함수가 있다(16.12절).
    graphics::Backend graphicsBackend = graphics::Backend::D3D11;
    // 시작 화면 넘기기(16.14절)다. 셋은 함께 있거나 함께 없다(일부만 있으면 RunShell이
    // InvalidArguments). splash는 호스트가 소유하고 RunShell이 끝날 때까지 산다. 두 함수는 셸
    // 스레드(호스트 스레드)에서 부른다: canHideSplash는 최소 표시 시간이 지났는지, hideSplash는
    // 시작 화면을 닫는다(여러 번 불러도 된다).
    bool (*canHideSplash)(void* splash) noexcept = nullptr;
    void (*hideSplash)(void* splash) noexcept = nullptr;
    void* splash = nullptr;
    // 시작 단계 넘기기(선택 — 16.14절)다. splash가 있을 때만 셸 스레드에서 부른다: 장치를 만들기
    // 직전에 Shaders, 렌더 lane 시작 작업을 기다린 뒤(성공·실패 모두)에 FirstFrame이다. 각각 많아야
    // 한 번이고 Shaders까지 가지 못하고 끝나면 부르지 않는다.
    //
    // 사용 예(호스트):
    //   args.enterStartupStage = [](void* splash, editor::ShellStartupStage stage) noexcept {
    //       static_cast<HostSplash*>(splash)->Enter(stage);
    //   };
    void (*enterStartupStage)(void* splash, ShellStartupStage stage) noexcept = nullptr;
    // Output Log 패널이 읽는 최근 로그 고리와 그것을 단 로그 시스템이다(21장 STD38). 호스트가 Run
    // 맨 앞에 달고 RunShell이 끝난 뒤 뗀다. 둘은 함께 있거나 함께 없다(일부만이면 RunShell이
    // InvalidArguments). 없으면 셸은 Warning을 남기고 Output Log 패널을 안내 글자로 연다(STD40).
    LogSystem* logs = nullptr;
    SharedPtr<RingLogSink> logSink{};
    // 열 프로젝트 폴더(`*.rocksproject`가 있는 곳 — 호스트가 위치 인자를 푼다, Docs/Design/
    // RocksStrata 22.4절 1)다. 비면 엔진 전용(`/Engine`만). 사람 없는 실행(self-test·snapshot)은
    // 이 값을 쓰지 않고 엔진 전용으로 연다(사용자 프로젝트를 바꾸지 않는다). 문자열은 RunShell이
    // 끝날 때까지 산다.
    StringView projectDirectory{};
    // 연 프로젝트 이름(기술자 파일 이름 — 비면 엔진 전용)이다. 최근 목록과 "지금 프로젝트" 표지가
    // `<projectDirectory>/<projectName>.rocksproject`를 쓴다(30.4절 8 ST7c).
    StringView projectName{};
    // 이 Strata의 빌드 구성 이름(Debug·Development·Release)이다. 셸이 프로젝트 Editor 타깃 출력의
    // Sparks 프로그램 목록을 찾는 데 쓴다(ScriptRuntime 35장 32.93절 f-D1). 비면 Tryout은 Sparks
    // 스크립트 없이 돈다.
    StringView buildConfiguration{};
    // 다시 띄울 이 실행 파일의 절대 경로와 원래 인자(argv[1..] — Launch ProcessCommandLine)다. 다시
    // 빌드 뒤 다시 띄우기와 다른 프로젝트로 다시 띄우기가 쓰고, 경로로 SDK 빌드 도구도
    // 찾는다(30.4절 7·8). 비면 다시 띄우기가 꺼진다. 문자열·목록은 RunShell이 끝날 때까지 산다.
    StringView executablePath{};
    Span<const StringView> launchArguments{};
    // 게임 모듈을 붙이지 못한 프로젝트의 다시 빌드 재료다(ShellProjectRebuild).
    ShellProjectRebuild projectRebuild{};
    // 호스트가 세운 설정 문맥(엔진·프로젝트·사용자 층 — 30.4절 9 ST7e1)이다. 호스트가 소유하고
    // RunShell이 끝날 때까지 산다. 없으면(시험 호스트) 설정을 읽는 셸 기능은 기본값을 쓴다.
    config::ConfigContext* settings = nullptr;
    // Tryout 설정 문맥을 세우는 호스트 함수다(Docs/Design/RocksStrata 39장 STD218 — 셸이 Play마다
    // 부른다). 셸 부트와 같은 입력(엔진·프로젝트·플랫폼·사용자 층, 명령줄 `--set`)에
    // processDefault 거짓·hot reload 없음으로 settings를 세운다. 실패는 그 함수가 Error로 남기고
    // 거짓이다(셸은 Tryout을 시작하지 않고 알림을 띄운다). null이면(시험 호스트) Tryout은 자기 설정
    // 문맥 없이 돈다. state는 bootTryoutState이고 RunShell이 끝날 때까지 산다. assignments는 셸이
    // 주는 Session 층 대입이다(ShellSettingAssignment — 명령줄 `--set` 앞에, 봉인 전에 넣는다;
    // 부르는 동안만 산다). 넣지 못하면 Error 뒤 거짓이다.
    bool (*bootTryoutSettings)(HostSettings& settings,
                               Span<const ShellSettingAssignment> assignments,
                               void* state) noexcept = nullptr;
    void* bootTryoutState = nullptr;
    // 호스트가 세운 번역 서비스다(Docs/Design/Localization 8.3절 — StartHostTextService). 호스트가
    // 소유하고 RunShell이 끝날 때까지 산다. 셸은 번역 파일 거부를 알림으로 보인다(LZ3f2). 없으면
    // (시험 호스트) 거부는 로그로만 남는다.
    TextService* textService = nullptr;
    // 호스트가 세운 게임 미리보기 번역 서비스다(Localization 8.4절 LZ3f3 — StartHostTextService의
    // HostTextServiceRole::GamePreview, 엔진·프로젝트 루트). 호스트가 소유하고 RunShell이 끝날
    // 때까지 산다. 셸이 Tryout 시작 때 internationalization.preview_culture로 언어를 고르고 세션
    // 시작·프레임 동안 기본 공급자로 설치한다. 주면 settings도 있어야 한다(아니면
    // InvalidArguments). 없으면 Tryout 게임 글은 에디터 UI 언어다.
    TextService* previewTextService = nullptr;
};

class AssetKindRegistry;
class EditorCommands;
class EditorNotifications;
class EditorWorldServices;
class MenuRegistry;
class ShellExtensions;

// Rocks Strata 셸의 공개 interface다(Docs/Design/RocksStrata 16.2절 — UE IMainFrameModule 대응). 셸
// 모듈 EditorFramework의 수명 객체가 구현한다. 호스트는 그 모듈을 DynamicModules로 두어 헤더를 볼
// 수 없으므로 이 interface와 로더의 Find<EditorShell>(ModuleName)으로 셸을 부른다.
//
// 사용 예(호스트):
//   ModuleLoadReport loaded = modules.Load(EditorShell::ModuleName);
//   EditorShell* shell = modules.Find<EditorShell>(EditorShell::ModuleName);
//   const int32 code = shell ? shell->RunShell(args) : 1;
class EditorShell : public ModuleImplementation {
public:
    // 이 interface를 구현하는 모듈의 이름이다(빌드의 모듈 이름과 같다).
    static constexpr const char* ModuleName = "EditorFramework";

    // 셸을 조립하고 주 창이 닫힐 때까지 주 루프를 돈다(self-test는 검사 뒤 끝난다). 종료 코드다(0
    // 정상). 호스트는 셰이더 등록을 닫은 뒤(16.5절 5) 부른다.
    virtual int32 RunShell(const EditorShellArgs& args) noexcept = 0;

    // 기능 모듈이 패널을 등록하는 셸 확장 등록부다(Docs/Design/RocksStrata 22.2절 STD46 — 정의는
    // EditorFramework/Shell/ShellExtensions.h, 그 모듈에 의존하는 기능 모듈만 쓴다). 셸 모듈이 살아
    // 있는 동안 유효하다.
    virtual ShellExtensions& Extensions() noexcept = 0;

    // 대표 에셋 타입마다 종류(표시 이름·아이콘·범주·여는 함수)를 두는 등록부다
    // (Docs/Design/RocksStrata/33-AssetKinds.ko.md STD146 — 정의는
    // EditorFramework/Shell/AssetKindRegistry.h). 에셋 편집기 모듈이 자기 형식을 등록하고 Asset
    // Browser 형식 칸·두 번 누르기가 쓴다. 셸 모듈이 살아 있는 동안 유효하다.
    virtual AssetKindRegistry& AssetKinds() noexcept = 0;

    // 이름 붙은 메뉴 등록부다(Docs/Design/RocksStrata/25-MenuRegistry.ko.md — 정의는
    // EditorFramework/Menus/MenuRegistry.h). 기능 모듈이 Startup에서 소유자 토큰으로 셸 주 메뉴
    // (`Shell.MainMenu.*`)·문맥 메뉴에 항목을 더하고 Shutdown에서 토큰을 놓는다. 셸 모듈이 살아
    // 있는 동안 유효하다.
    virtual MenuRegistry& Menus() noexcept = 0;

    // 에디터 명령 등록부다(Docs/Design/RocksStrata/26-EditorCommands.ko.md — 정의는
    // EditorFramework/Commands/EditorCommands.h). 기능 모듈이 Startup에서 명령 셋을 올리고(셸 셋
    // `Strata.Generic`·`Strata.MainFrame`은 이미 있다) 그 바인딩 관리자로 명령 목록을 만든다. 셸
    // 모듈이 살아 있는 동안 유효하다.
    virtual EditorCommands& Commands() noexcept = 0;

    // 셸 알림 서비스다(Docs/Design/RocksStrata/27-NotificationsDialogs.ko.md STD93 — 정의는
    // EditorFramework/Notifications/EditorNotifications.h). 셸 주 창 오른쪽 아래에 알림을 띄운다
    // (셸 창이 없으면 NotReady). 셸 모듈이 살아 있는 동안 유효하다.
    virtual EditorNotifications& Notifications() noexcept = 0;

    // 편집 World 서비스 목록이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4 — 정의는
    // EditorBackend/WorldEditing/EditorWorldServices.h). 기능 모듈이 Startup에서 편집 World마다
    // 붙일 일을 started·ended 짝으로 등록하고(토큰) Shutdown에서 토큰을 놓는다. 셸 레벨 세션이 편집
    // World를 열고 놓을 때 부른다. 셸 모듈이 살아 있는 동안 유효하다.
    virtual EditorWorldServices& WorldServices() noexcept = 0;

    // 기능 모듈이 등록한 명령의 이름을 등록 순서로 out 끝에 더한다(Docs/Design/RocksStrata 55장).
    // 이름은 그 모듈이 등록을 놓을 때까지 산다. 오류: 할당 실패.
    virtual Result<void> CollectCommandlets(Array<StringView>& out) const noexcept = 0;

    // name 명령이 장면을 그리는가다(53.3.1절 — 없는 이름은 거짓). 참이면 호스트가 그래픽 backend
    // 모듈을 싣고 셰이더 타입 등록을 닫은 뒤 ShellCommandletArgs::graphicsBackend를 채워 부른다.
    virtual bool CommandletNeedsScene(StringView name) const noexcept = 0;

    // name 명령이 멈추라는 요청(Ctrl-C)을 스스로 묻는가다(55.3절 — 없는 이름은 거짓). 참이면
    // 호스트가 종료 요청을 받게 하고 ShellCommandletArgs::isStopRequested를 채워 부른다.
    virtual bool CommandletStopsOnRequest(StringView name) const noexcept = 0;

    // 명령 하나를 창과 주 루프 없이 돌린다(53.3절 — 호스트의 `--run=<명령>`). 프로젝트의 에셋
    // 세션과 레벨 세션을 열어 명령에 주고, 끝나면 열린 레벨을 버리고 닫는다. 결과는 명령의 종료
    // 코드다. 프로젝트를 열지 못하거나 장면이 필요한데 장치를 열지 못하면 Error 로그와 1이다. 오류:
    // 할당자나 모듈 로더가 없으면 InvalidArgument, 등록되지 않은 이름 NotFound, 그 밖은 명령의
    // 오류.
    //
    // 사용 예(호스트):
    //   auto code = shell->RunCommandlet({.allocator = &allocator, .modules = &modules,
    //                                     .settings = &settings, .name = "terrain-export",
    //                                     .arguments = arguments, .projectDirectory = directory,
    //                                     .projectName = name}, output);
    virtual Result<int32> RunCommandlet(const ShellCommandletArgs& args,
                                        CommandletOutput& output) noexcept = 0;
};

} // namespace rocks::editor
