#include "AudioTone.h"
#include "CookedSelfTestShaders.h"
#include "MaterialSceneSelection.h"
#include "MicrophoneLoopback.h"
#include "SplashSelfTest.h"
#include "EngineHost.h"
#include "SkyCarrierContentTrust.h"
#include "SkyCarrierGraphicsOptions.h"
#include "SandboxGameHud.h"
#include "GraphicsSelfTest.h"
#if SANDBOX_EDITOR_SOURCE
#include "SourceLevelSave.h"
#endif
#include "SourceLevelSaveRequest.h"

#include <Core/Guid.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Core/Text/NumberText.h>
#include <Launch/EntryPoint.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Window.h>
#include <Platform/Memory.h>
#include <RenderData/ViewDesc.h>
#include <TextCatalog/StartupCulture.h>
#include <stdio.h>

// Sandbox 진입점이다.
//   Sandbox [--self-test] [--gpu-validation]
//                                  창 없이 그래픽 backend·엔진 호스트 검사(종료 코드 0 = 통과).
//   Sandbox --engine-shader-self-test
//                                  장치마다 엔진 셰이더 SL0 GPU probe만
//                                  돈다(Docs/Design/EngineShaders 7.6절 — 반복 검증용,
//                                  --self-test에도 들어 있다)
//                                  --gpu-validation은 D3D12 장치를 GPU 기반 검증으로 만든다(UE
//                                  -gpuvalidation, 아주 느리다)
//   Sandbox --engine [--window] [--frames N] [--config <Engine.json5>] [--set=<target>=<value>]...
//                  [--trace=<목록>]... [--trace-file <path>]
//                                  엔진을 N 프레임(헤드리스 기본 60) 돌린다. --window는 창을 열고
//                                  키보드·마우스·게임패드 입력을 Pawn에 넘긴다(실제 시간,
//                                  --frames가 없으면 창을 닫을 때까지). 엔진 층 설정
//                                  파일(Engine/Config) 다음 설정 파일(Project 층 — "Settings"
//                                  섹션의 log.* 등), 그다음 --set(Session 층) 순으로 합친다.
//                                  --trace는 trace 채널·묶음을 켠다(TraceControl)
//                                  첫 Ctrl-C는 다음 프레임 경계에서 정상 종료한다(두 번째는 즉시
//                                  종료).
//                                  --request-termination-at-frame N은 시험용으로 N번째 프레임에서
//                                  같은 종료 요청 표시를 남긴다
//                                  --inject-key-at-frame N은 시험용으로 N번째 프레임에 입력 큐에
//                                  W 키 눌림을, 다음 프레임에 놓음을 넣는다(두 번까지)
//                                  --inject-pad-after-hud-ready N:<단추>는 시험용으로 HUD 표시줄
//                                  준비 프레임 R 뒤 R+N번째 프레임에 패드 0 단추 누름을, 다음
//                                  프레임에 놓음을 넣는다(열여섯 번까지, N은 앞보다 2 이상 크다,
//                                  --capture-after-hud-ready 필요 — UiToolkit 51.10절 UG6a)
//                                  --inventory는 HUD에 더해 inventory 견본(W_Inventory, 항목
//                                  1만)을 바로 연다(--hud 포함 — UiToolkit 53.7.5절 UH3e4)
//                                  --conversation=<dialogue|chat|subtitles>는 HUD에 더해 대화
//                                  화면·채팅 화면·이어지는 자막 견본 하나를 연다(--hud 포함,
//                                  --capture-after-hud-ready가 있으면 표시줄 준비 프레임에 연다 —
//                                  UiToolkit 53.9.5절 UH4d)
//                                  --hud-only는 시험용으로 월드를 그리지 않고 HUD만 검정
//                                  바탕에 그린다(--hud가 없으면 검정만 — UiToolkit 51.10절
//                                  UG6b)
//                                  --world-panel은 HUD에 더해 기본 맵에 누를 수 있는 월드 패널을
//                                  놓고 커서를 보인다(--press-world-panel은 시험용으로 준비 뒤 그
//                                  단추를 마우스로 누른다 — UiToolkit 53.11절 UH6e4)
//                                  --hud-ui-only-until-frame N은 시험용으로 HUD 첫 플레이어를
//                                  UiOnly로 두고 N번째 프레임에 GameOnly로 돌린다(--hud 필요)
//                                  --debug-text는 시험용으로 기본 맵의 정육면체 꼭짓점에 디버그
//                                  글자를 띄운다(HUD가 있어야 보인다 — EngineRuntime 45.10절)
//                                  --screen-canvas는 시험용으로 기본 맵의 화면에 글자와 도형을 바로
//                                  그린다(HUD가 있어야 보인다 — ScreenCanvas 9장). 그림은
//                                  TestContent 쿠킹이 있어야 보인다(--sky hdri)
//                                  --ignore-input은 시험용으로 창·게임패드 입력을 pawn에 넘기지
//                                  않는다(capture가 사람 입력에 흔들리지 않게)
//                                  --log-input은 시험용으로 게임 스레드에 온 입력 이벤트를 하나씩
//                                  로그로 남긴다(누른 문자도 남는다 — TouchInput 4.2절 검증)
//                                  --fixed-frame-delta는 시험용으로 창 모드도 고정 프레임
//                                  시간(1/60초)으로 돈다(자동 노출·Time 머티리얼·게임 HUD의
//                                  UI 시계가 프레임 수로만 정해진다). --fixed-frame-rate N은 초당
//                                  N장으로 돈다
//                                  --resize-at-frame N은 시험용으로 N번째 프레임에 창 client
//                                  크기를 1000×600으로 바꾼다. --resize-after-scene-ready N은
//                                  장면이 준비된 프레임 R의 N 프레임 뒤에 바꾼다
//                                  --set-after-scene-ready N:<이름>=<값>은 시험용으로 R의 N 프레임
//                                  뒤에 설정을 바꾼다(여덟 번까지). 둘 다 N은 2 이상이고
//                                  --capture-after-scene-ready가 있어야 한다
//                                  --capture-audio <wav> --capture-audio-seconds N은 엔진의 최종
//                                  소리를 N초 녹음해 쓰고 끝낸다(--window 필요, 실제 시간).
//                                  --fixed-frame-delta를 함께 주면 장치 없이 프레임마다 한 프레임
//                                  길이만큼 렌더한다(영상과 어긋나지 않는다)
//                                  --capture-video <path>는 --capture-frame N(기본 1)부터
//                                  --frames까지 화면을 RGBA8로 이어 쓴다(--fixed-frame-delta 필요 —
//                                  초당 60장). --capture-after-scene-ready K와 함께 주면 첫
//                                  프레임부터 찍고 그 캡처가 끝날 때 멈춘다
//                                  --capture-generated <path>는 --capture와 함께 써서 같은 때의
//                                  생성 프레임도 PNG로 쓴다(render.frame_generation=1)
//                                  --fullscreen은 테두리 없이 화면 전체를 쓴다
//                                  --camera-path <rotate|fast|cut|cut-reference>는 시험용으로 장면
//                                  카메라를 제출 프레임 번호로 움직인다(Docs/Design/Renderer 29.9절
//                                  RS6d3 — TAA 시퀀스)
//                                  --graphics=<auto|d3d12|d3d12-warp|d3d11|vulkan|opengl>는 창 렌더
//                                  경로의 장치다(기본 auto — D3D12 → Vulkan → OpenGL ES,
//                                  d3d12-warp는 소프트웨어 장치라 아주 느리다),
//                                  --graphics-validation은 API 검증 계층을, --gpu-validation은
//                                  D3D12의 GPU 기반 검증까지 켜고(아주 느리다), --no-render는
//                                  렌더 없이 창만 연다(Docs/Design/RenderBase 18.5절). 창 모드는
//                                  엔진이 설 때까지 시작 화면(스플래시)을 띄우고 --no-splash는 끈다
//                                  (Docs/Design/SplashScreen 4절). --hidden-window는 창과 시작
//                                  화면을 화면에 띄우지 않고 같은 일을 한다(자동 시험·캡처)
//                                  --showcase materials는 기본 맵 대신 머티리얼 쇼케이스 맵을
//                                  채운다(Docs/Design/MaterialSystem 20장). asset.cooked_root를
//                                  주지 않으면 TestContent 쿠킹을 쓰고, 그 쿠킹이 없으면 실패다.
//                                  --showcase sky-carrier는 공중 항모 데모 맵이다(Docs/Design/
//                                  SkyCarrierDemo.ko.md): 쿠킹은 Programs/Sandbox/
//                                  SkyCarrierContent, --sky는 같이 줄 수 없고, --showcase-focus는
//                                  시점 이름(wide·front·side·stern·belly·fan·deck·lifter·sun·
//                                  shooter·director·checker)이다.
//                                  --showcase terrain-holes는 지형 구멍 장면이다(Docs/Design/
//                                  Terrain 14.7.4절 — --editor-source·--window가 있어야 한다).
//                                  --capture를 주면 구멍과 충돌, 캐시한 그림자를 판정하고 스스로
//                                  끝낸다(--frames는 상한이라 꼭 준다, 어긋나면 종료 1). 사용자가
//                                  주지 않았으면 --set=render.shadow.csm_caching=1을 넣는다.
//                                  --showcase terrain-mountain은 산맥 장면이다(Docs/Design/Terrain
//                                  14.7.5절 — 받는 인자는 terrain-holes와 같다). --capture를 주면
//                                  세 화면과 그 layer weight 그림을 그 이름 뒤에 말을 붙여 남기고
//                                  판정한 뒤 스스로 끝낸다.
//                                  --showcase terrain-display는 지형 편집 표시 장면이다(Docs/
//                                  Design/Terrain 7.8.6절 — 받는 인자는 terrain-holes와 같다).
//                                  --capture를 주면 보기 모드, 선택, mask, 붓의 화면을 그 이름 뒤에
//                                  말을 붙여 남기고 색을 판정한 뒤 스스로 끝낸다. 주지 않으면 콘솔
//                                  변수 terrain.debug_view_mode의 보기 모드로 창을 열어 둔다.
//                                  사용자가 주지 않았으면 --set=render.screen_percentage=100을
//                                  넣는다(픽셀의 색을 계산과 견준다).
//                                  --showcase world-text는 월드 글자 장면이다(Docs/Design/Font
//                                  18.11절). --sky는 같이 줄 수 없다.
//                                  --showcase plume-sprites는 Plume 스프라이트 장면이다(Docs/
//                                  Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.3절
//                                  — 받는 인자는 terrain-holes와 같다). --save-level이 시스템
//                                  패키지 넷을 레벨보다 먼저 저장하고, 실행은 저장된 패키지를
//                                  읽는다(없으면 종료 1). 실행은 --fixed-frame-delta가 있어야 하고,
//                                  쿠킹 Sandbox --level-check=plume-sprites와 같은 레벨 검사를
//                                  돌려 판정한 뒤 스스로 끝낸다.
//                                  --showcase plume-fire는 Plume 모닥불 장면이다(Docs/Design/
//                                  Plume/10-Renderers/10.22-FireShowcase.ko.md — 받는 인자는
//                                  plume-sprites와 같고 판정은 없다). --capture가 있으면 불이
//                                  준비된 뒤 화면 셋(경로, 경로-1.png, 경로-2.png)을 남기고 끝낸다.
//                                  --window-size <W>x<H>는 창의 client 영역 크기(픽셀)다(기본
//                                  1280x720, 변마다 16–16384, --window가 있어야 한다)
//                                  --sky hdri는 대기 하늘 대신 HDRI 돔·지정 cube sky light·HDRI 해
//                                  directional을 둔다(Docs/Design/Renderer 28.10.2절 — 기본
//                                  atmosphere, 쇼케이스는 기본 hdri — MaterialSystem 20.20절,
//                                  쿠킹 규칙은 --showcase와 같다).
//                                  --showcase-tour는 자동 투어(카메라 루프 — 20.12절)로 시작한다
//                                  (T 키가 투어와 자유 이동을 바꾼다). --showcase-tour-start
//                                  <seconds>는 그 시각의 장면부터 시작한다
//                                  --showcase-focus <name>은 그 전시물(머티리얼 이름 — 예
//                                  MI_WaterClear) 앞에서 자유 이동으로 시작한다(20.23절 — 투어와
//                                  같이 줄 수 없다)
//                                  --graphics-menu <1-10>은 공중 항모 데모의 그래픽스 옵션창을
//                                  그 탭으로 연 채 시작한다(capture에도 보인다)
//                                  --graphics-choice "<option>=<value>"는 옵션창에 보이는 이름의
//                                  값을 고른 채 시작한다(예 "Global Illumination=SVOTI Diffuse")
//                                  --radia-view <1-13>은 장면 대신 Radia가 보는 것을 그린다
//                                  (RenderData ViewDesc.h RadiaVisualization의 값 — 예 3은
//                                  surface cache의 빛이고, 카드가 없는 곳은 노랑이다)
//                                  --showcase-wait-start는 공중 항모 데모의 투어가 시작 단추를
//                                  기다린다
//                                  --graphics-options-check는 옵션의 값을 하나씩 적용해 보고
//                                  끝낸다(적용되지 않은 값이 있으면 종료 코드 1)
//                                  --showcase-focus-recolor는 그 전시물의 구체를 런타임
//                                  머티리얼로 바꿔 초록으로 칠한다(시험용 —
//                                  Docs/Design/Terrain 14.4.2절, --showcase-focus와 같이)
//                                  --export-sparks-dictionary <path>는 창 없이 엔진을 시작해 첫
//                                  프레임 전에 Sparks 리터럴 사전(태그·액션·CVar 이름)을 path에
//                                  쓰고 끝낸다(Docs/Design/ScriptRuntime/24-EI5h.ko.md 28.6절
//                                  h2-D4 — 종료 코드 0, 실패 1, Release는 실패)
//                                  --editor-source=<project>는 그 프로젝트의 에디터 에셋 소스에서
//                                  에셋을 읽는다(
//                                  Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md
//                                  39.3절 3 — 쿠킹 루트·TestContent
//                                  쿠킹을 찾지 않는다, --graphics=auto면 플랫폼 기본 장치, 시작
//                                  실패는 종료 1, SandboxSource 타깃 비출시 빌드만 — 그 밖은 종료
//                                  2)
//                                  --capture-after-supply K는 소스 모드 쇼케이스 캡처를 머티리얼
//                                  셰이더 공급이 가라앉은 프레임 S의 K 프레임 뒤(S + K)에 찍고
//                                  S + K + 1에서 끝낸다(Docs/Design/MaterialSystem 11.6절 MDS-4 —
//                                  --editor-source·--showcase materials·--capture·--window·
//                                  --frames가 있어야 하고 --capture-frame과 같이 줄 수 없다.
//                                  --frames는 상한이고 그 전에 끝나거나 실패한 머티리얼이
//                                  있으면 종료 1)
//                                  --capture-after-hud-ready K는 HUD 동작 표시줄이 준비된 프레임
//                                  R의 K 프레임 뒤(R + K)에 찍고 R + K + 1에서 끝낸다
//                                  (Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md
//                                  UG3c4c — --hud·--capture·--frames가 있어야 하고 다른 캡처
//                                  프레임 인자와 같이 줄 수 없다. --frames는 상한이고 그 전에
//                                  준비되지 않으면 종료 1).
//                                  --capture-after-scene-ready K는 장면 내용이 처음 다 준비된
//                                  프레임 R의 K 프레임 뒤에 찍고 R + K + 1에서 끝낸다. World
//                                  시간·카메라 경로·view의 프레임 번호를 R부터 센다
//                                  (Docs/Design/Renderer 29.9절 — --window·--capture·--frames가
//                                  있어야 하고 --frames는 상한이다).
//                                  --streaming-cells는 그 프레임 R 뒤에 스트리밍 셀을 모두 내리거나
//                                  (unloaded) 내렸다가 다시 올리고(reloaded) 그때부터 K를 센다
//                                  (Docs/Design/Ignis 14.17.9절). --texture-streaming-lower N은
//                                  그 프레임 R 뒤에 텍스처의 mip을 N개 내렸다가 다시 올리고
//                                  그때부터 K를 센다. --texture-streaming-sweep은 R부터 카메라를
//                                  왕복시키며 메모리를 재고, --texture-streaming-pin은 텍스처에
//                                  pin을 걸었다가 풀을 줄여 철회시킨 뒤 되돌린다(셋은 많아야 하나,
//                                  Docs/Design/TextureStreaming 5.10.7절).
//                                  --texture-streaming-report는 찍은 프레임의
//                                  텍스처마다 mip 수를 파일로 쓴다(Docs/Design/TextureStreaming
//                                  5.9.2절).
//                                  --volume-lightmap-samples는
//                                  볼륨 라이트맵의 표본을 구로 보인다(--window가 있어야 한다).
//                                  --hud는 사용자가 주지 않았으면
//                                  --set=Game.InputIcons.iconSets=에 견본 아이콘 자료 둘을 넣는다
//                                  --level=<경로>[?옵션]은 기본 맵 대신 레벨 패키지를 연다
//                                  (Docs/Design/Terrain 9.7.7절). 콘텐츠는 --set=
//                                  asset.cooked_root=<쿠킹>이나 --editor-source에서 읽고, 둘 다
//                                  없으면 TestContent 쿠킹이다.
//                                  --view-tag=<태그>는 그 레벨에서 태그를 가진 Actor를 시점으로
//                                  삼는다
//                                  --level-check=plume-sprites는 그 레벨(/Game/Maps/PlumeSprites)
//                                  을 단계로 구동해 화면 다섯 장을 남기고 판정한다(Docs/Design/
//                                  Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.4절 —
//                                  --level·--window·--capture·--frames·--fixed-frame-delta가
//                                  있어야 하고 다른 캡처 프레임 인자·--view-tag와 같이 줄 수 없다.
//                                  --frames는 상한이고 그 전에 단계를 다 돌지 못하면 종료 1)
//                                  --capture-after-terrain-ready K는 그 레벨의 지형이 다 그려진
//                                  프레임 R의 K 프레임 뒤(R + K)에 찍고 R + K + 1에서 끝낸다
//                                  (Docs/Design/Terrain 9.7.7절 — --level·--window·--capture·
//                                  --frames가 있어야 하고 다른 캡처 프레임 인자와 같이 줄 수 없다.
//                                  --frames는 상한이고 그 전에 다 그려지지 않으면 종료 1)
//   SandboxSource --showcase <지형 장면> --editor-source=<프로젝트> --save-level=<경로>
//                                  엔진과 창 없이 장면을 레벨 패키지로 저장하고 끝낸다(지형
//                                  9.7.7절 — 종료 코드 0 = 저장함, 1 = 실패). --save-level-polyte를
//                                  더하면 그 레벨의 모든 지형에 Polyte 메시를 켜고,
//                                  --save-level-terrain-material=<경로>를 더하면 모든 지형의
//                                  머티리얼을 바꾼다(지형 16.11절)
//   Sandbox --hud-self-test
//                                  게임 HUD 화면 시험만 돈다(UiToolkit 51.5·51.6절, 51.7절 UG3c4c
//                                  동작 표시줄 — --self-test에도 들어 있다, 종료 코드 0 = 통과, 1 =
//                                  실패, 2 = TestContent 쿠킹 없음)
//   Sandbox --shader-reload-self-test
//                                  장치마다 감시 재컴파일만 돈다(ShaderSystem 16.3절 SSD78 — 시험
//                                  루트 원문을 고쳐 쓰고 교체·픽셀·실패 유지·저장 → 교체 시간,
//                                  --self-test에도 들어 있다)
//   Sandbox --splash-self-test
//                                  실제 스플래시 창을 세 번 띄웠다 닫는다(Docs/Design/SplashScreen
//                                  14절 시험 10, 종료 코드 0 = 통과, 1 = 실패, 2 = 데스크톱·창
//                                  없음)
//   Sandbox --showcase-self-test
//                                  머티리얼 쇼케이스 화면 시험만 돈다(Docs/Design/MaterialSystem
//                                  20.6절 — --self-test에도 들어 있다, 종료 코드 0 = 통과,
//                                  1 = 실패, 2 = TestContent 쿠킹 없음)
//   Sandbox --audio-tone [--seconds N]
//                                  기본 출력 장치로 440 Hz 시험음을 N초(기본 3, 최대 60) 재생하고
//                                  협상값·underrun을 남긴다(Docs/Design/AudioSystem 3.34.5절, 종료
//                                  코드 0 = 통과, 2 = 장치 없음)
//   Sandbox --microphone [--seconds N]
//                                  권한을 요청한 뒤 기본 마이크를 기본 출력으로 N초(기본 10, 최대
//                                  60) 재생하고 계수를 남긴다(헤드폰으로 — Docs/Design/AudioSystem
//                                  3.57.45.7절, 종료 코드 0 = PCM 받음, 1 = 실패, 2 = 마이크 없음)
//
// 진입점은 Launch 공통 실행 계층이다(Docs/Design/CrashHandlingAndLaunch.ko.md 16절). Launch가
// 명령줄을 UTF-8로 캡처하고 크래시 수집(덤프 도우미 포함)을 설치한다. 로그(Docs/Design/
// LoggingSystem.ko.md 5.1절): 자체 검사는 Launch 도구 로그(Sync LogSystem·stderr sink)이고, 엔진
// 실행은 LogHost가 설정으로 만든 LogSystem(기본 Async)을 stderr sink와 함께 설치한다(configure가
// --engine을 보고 도구 로그를 끈다). 자체 검사의 PASS/FAIL 줄은 시험 결과 출력이라 표준 출력
// printf로 남긴다.
namespace {

using rocks::Span;
using rocks::StringView;

int Usage() noexcept {
    fprintf(stderr,
            "usage: Sandbox [--self-test] [--gpu-validation] | --engine-shader-self-test | "
            "--cooked-shader-self-test | --texture-self-test | --shader-reload-self-test | "
            "--renderer-self-test | --splash-self-test | --showcase-self-test | --hud-self-test | "
            "[--self-test-device=<d3d12|d3d12-warp|d3d11|d3d11-warp|opengl-es|"
            "opengl-es-on-gl-core|vulkan|vulkan-software|metal>] "
            "[--self-test-scenes=<SCENE|CHECKS|POLYTE,...>] | "
            "--audio-tone [--seconds N] | --microphone [--seconds N] | "
            "--engine [--window] [--frames N] "
            "[--graphics=auto|d3d12|d3d12-warp|d3d11|vulkan|opengl] [--graphics-validation] "
            "[--gpu-validation] "
            "[--no-render] [--no-splash] [--hidden-window] [--ignore-input] [--log-input] "
            "[--fixed-frame-delta] [--fixed-frame-rate N] [--hud] [--inventory] "
            "[--conversation=dialogue|chat|subtitles] [--hud-only] "
            "[--world-panel] [--press-world-panel] "
            "[--hud-ui-only-until-frame N] [--inject-key-at-frame N]... [--debug-text] "
            "[--screen-canvas] "
            "[--inject-pad-after-hud-ready N:<South|East|DPadDown|Start|...>]... "
            "[--preview-mesh <asset-id>] "
            "[--preview-placement x y z pitch yaw roll scale] "
            "[--capture <png> [--capture-frame N | --capture-after-supply K | "
            "--capture-after-hud-ready K | --capture-after-scene-ready K "
            "[--streaming-cells unloaded|reloaded] [--texture-streaming-lower <1-16> | "
            "--texture-streaming-sweep | --texture-streaming-pin <asset id>] "
            "[--texture-streaming-report <path>] | --capture-after-terrain-ready K]] "
            "[--volume-lightmap-samples] "
            "[--capture-audio <wav> --capture-audio-seconds N] "
            "[--capture-generated <path>] "
            "[--resize-after-scene-ready N] "
            "[--set-after-scene-ready N:<target>=<value>]... "
            "[--capture-video <path> [--capture-frame N]] [--fullscreen] [--window-size <W>x<H>] "
            "[--export-sparks-dictionary <path>] "
            "[--camera-path rotate|fast|cut|cut-reference] "
            "[--showcase materials [--showcase-tour [--showcase-tour-start <seconds>] | "
            "--showcase-focus <name> [--showcase-focus-recolor]] | "
            "--showcase sky-carrier|lighting-room [--showcase-tour "
            "[--showcase-tour-start <seconds>] [--showcase-wait-start] | --showcase-focus <name>] "
            "[--graphics-menu <1-10>] [--graphics-options-check] "
            "[--graphics-choice <option>=<value>]... | --showcase terrain-holes | "
            "--showcase terrain-mountain | --showcase terrain-display | --showcase plume-sprites | "
            "--showcase plume-fire | "
            "--showcase texture-streaming|texture-streaming-whole | "
            "--showcase world-text] [--radia-view <1-13>] "
            "[--sky hdri|atmosphere] [--editor-source=<project>] "
            "[--level=<path>[?<options>]] [--view-tag=<tag>] [--level-check=plume-sprites] "
            "[--config <file>] [--culture=<tag>] "
            "[--format-culture=<tag>] "
            "[--set=<target>=<value>]... [--trace=<channels>]... [--trace-file <path>] | "
            "--showcase <terrain showcase> --editor-source=<project> --save-level=<path> "
            "[--save-level-polyte] [--save-level-terrain-material=<path>] [--config <file>] "
            " [--set=<target>=<value>]...\n");
    return 2;
}

// 쿠킹 루트 설정 인자의 앞부분이다(EngineAssets asset.cooked_root).
constexpr StringView CookedRootSetting = "--set=asset.cooked_root=";
// 공중 항모 데모가 직접 주지 않은 설정에 넣는 값이다(Docs/Design/SkyCarrierDemo.ko.md). prefix는
// 등호까지의 앞부분(같은 설정을 직접 줬는지 본다), setting은 넣을 인자다.
struct DefaultSetting {
    StringView prefix;
    StringView setting;
};

constexpr DefaultSetting DemoSettings[] = {
    // 이 데모의 쿠킹은 Deferred 셰이더만 담는다(SkyCarrierContent/Config/CookSettings.json5).
    {"--set=render.path=", "--set=render.path=1"},
    // 반투명 위 구름 거리(km)다. 기체가 카메라에서 수백 m 안이라 기본 0.5 km로는 하늘을 등진 불꽃과
    // 유리 가장자리가 구름에 거의 덮이지 않는다.
    {"--set=render.volumetric_cloud.soft_blending_distance_on_translucent=",
     "--set=render.volumetric_cloud.soft_blending_distance_on_translucent=0.06"},
    // 구름 광선의 최소 표본 수다. 항모가 구름을 뚫는 동안 카메라와 갑판 사이가 수백 m라 기본값
    // 2로는 표본이 몇 개뿐이고 갑판에 얼룩이 진다.
    {"--set=render.volumetric_cloud.sample_min_count=",
     "--set=render.volumetric_cloud.sample_min_count=64"},
    // 앞의 구름에 가려진 표본은 햇빛 그림자를 덜 걷는다. 구름 바다를 가까이서 내려다보는 장면이
    // 가장 비싸고, 그 비용의 대부분이 이 그림자다.
    {"--set=render.volumetric_cloud.shadow.occluded_sample_reduction=",
     "--set=render.volumetric_cloud.shadow.occluded_sample_reduction=0.8"},
    // 기본값(자동)은 1080p 화면을 73% 크기로 그려 늘린다. 이 데모는 가는 구조물이 많아 그대로
    // 그린다.
    {"--set=render.screen_percentage=", "--set=render.screen_percentage=100"},
    // 터널에서는 한 프레임에 수 m를 지난다. 한 번만 거르면 모션 블러의 표본이 줄무늬로 보인다.
    {"--set=render.motion_blur.separable=", "--set=render.motion_blur.separable=1"},
    // 화면 공간 반사는 픽셀마다 광선 하나라, 밝은 조명이 비친 바닥에 TSR이 지우지 못하는 점무늬가
    // 남는다. 반사만 따로 거르는 시간 필터를 함께 쓴다.
    {"--set=render.ssr.temporal=", "--set=render.ssr.temporal=1"},
    // DLSS는 프로젝트 id가 있어야 켜진다. NVIDIA가 준 id가 없는 프로젝트는 GUID를 쓴다.
    {"--set=render.dlss.project_id=",
     "--set=render.dlss.project_id=5dc6edb9-d597-427b-93af-bfaeec28f3f2"},
};
// 에디터 에셋 소스 모드 인자의 앞부분이다(뒤가 프로젝트 디렉터리).
constexpr StringView EditorSourcePrefix = "--editor-source=";
// 레벨 열기, 시점 태그, 레벨 저장 인자의 앞부분이다.
constexpr StringView LevelPrefix = "--level=";
constexpr StringView ViewTagPrefix = "--view-tag=";
constexpr StringView LevelCheckPrefix = "--level-check=";
constexpr StringView SaveLevelPrefix = "--save-level=";
constexpr const char* SaveLevelPolyte = "--save-level-polyte";
constexpr StringView SaveLevelTerrainMaterialPrefix = "--save-level-terrain-material=";
// 받는 창 크기(변마다 픽셀)의 범위다.
constexpr rocks::uint64 MinWindowExtent = 16;
constexpr rocks::uint64 MaxWindowExtent = 16384;
// 지형 구멍 장면이 켜는 해 그림자 캐시 설정 인자와 그 앞부분이다.
constexpr StringView CsmCachingSetting = "--set=render.shadow.csm_caching=";
constexpr StringView CsmCachingOnSetting = "--set=render.shadow.csm_caching=1";
// 지형 편집 표시 장면이 정하는 화면 비율 인자와 그 앞부분이다.
constexpr StringView ScreenPercentageSetting = "--set=render.screen_percentage=";
constexpr StringView ScreenPercentageFullSetting = "--set=render.screen_percentage=100";
// 대화 견본 인자의 앞부분이다(뒤가 dialogue·chat·subtitles).
constexpr StringView ConversationPrefix = "--conversation=";
// --inject-key-at-frame을 받는 횟수다(EngineHostOptions::injectKeyAtFrames).
constexpr rocks::usize InjectKeyFrameCount = 2;

// 패드 주입 단추 이름이다(input::GamepadButton 열거자 순서).
constexpr StringView PadInjectionButtonNames[] = {
    "South", "East",      "West",       "North",  "LeftShoulder", "RightShoulder", "Back",
    "Start", "LeftThumb", "RightThumb", "DPadUp", "DPadDown",     "DPadLeft",      "DPadRight"};
static_assert(sizeof(PadInjectionButtonNames) / sizeof(PadInjectionButtonNames[0]) ==
                  static_cast<rocks::usize>(rocks::input::GamepadButton::Count),
              "pad injection button names must match input::GamepadButton");

bool Is(StringView argument, const char* text) noexcept {
    return argument == StringView(text);
}

// argument가 `prefix`+값이면 값을 value에 준다. 값이 비면 받지 않는다.
bool ParsePrefixed(StringView argument, StringView prefix, StringView& value) noexcept {
    if (!argument.StartsWith(prefix, rocks::StringComparison::CaseSensitive) ||
        argument.ByteCount() == prefix.ByteCount()) {
        return false;
    }

    value = argument.SliceBytes(prefix.ByteCount(), argument.ByteCount() - prefix.ByteCount());
    return true;
}

// `<경로>[?옵션]`을 나눈다. 옵션은 '?'부터다. 경로가 비면 받지 않는다.
bool ParseLevel(StringView text, StringView& path, StringView& options) noexcept {
    const rocks::usize question = text.Find("?", rocks::StringComparison::CaseSensitive);
    path = question == StringView::NotFound ? text : text.SliceBytes(0, question);
    options = question == StringView::NotFound
                  ? StringView()
                  : text.SliceBytes(question, text.ByteCount() - question);
    return !path.IsEmpty();
}

// --fixed-frame-rate의 상한이다.
constexpr rocks::uint64 MaxFixedFrameRate = 1000;

// 36자 소문자 AssetId다. null은 받지 않는다.
bool ParseAssetId(StringView text, rocks::AssetId& asset) noexcept {
    auto parsed = rocks::AssetId::TryParse(text);
    if (!parsed || parsed.Value().IsNull()) {
        return false;
    }

    asset = parsed.Value();
    return true;
}

// 1 이상 10진 정수만 받는다.
bool ParseFrames(StringView text, rocks::uint64& frames) noexcept {
    rocks::uint64 value = 0;
    if (text.ByteCount() == 0) {
        return false;
    }

    for (rocks::usize index = 0; index < text.ByteCount(); ++index) {
        const char digit = text.Data()[index];
        if (digit < '0' || digit > '9' || value > 1000000000u) {
            return false;
        }

        value = value * 10 + static_cast<rocks::uint64>(digit - '0');
    }

    frames = value;
    return value != 0;
}

// --texture-streaming-lower의 상한이다(render.texture_streaming.mip_bias의 상한과 같다).
constexpr rocks::uint64 MaxTextureStreamingLower = 16;

// `unloaded`나 `reloaded`를 읽는다.
bool ParseStreamingCells(StringView text, sandbox::StreamingCellsView& view) noexcept {
    if (Is(text, "unloaded")) {
        view = sandbox::StreamingCellsView::Unloaded;
        return true;
    }

    if (Is(text, "reloaded")) {
        view = sandbox::StreamingCellsView::Reloaded;
        return true;
    }

    return false;
}

// `<W>x<H>`를 읽는다(변마다 MinWindowExtent–MaxWindowExtent).
bool ParseWindowSize(StringView text, rocks::uint32& width, rocks::uint32& height) noexcept {
    const rocks::usize cross = text.Find("x", rocks::StringComparison::CaseSensitive);
    if (cross == StringView::NotFound) {
        return false;
    }

    rocks::uint64 parsedWidth = 0;
    rocks::uint64 parsedHeight = 0;
    if (!ParseFrames(text.SliceBytes(0, cross), parsedWidth) ||
        !ParseFrames(text.SliceBytes(cross + 1, text.ByteCount() - cross - 1), parsedHeight) ||
        parsedWidth < MinWindowExtent || parsedWidth > MaxWindowExtent ||
        parsedHeight < MinWindowExtent || parsedHeight > MaxWindowExtent) {
        return false;
    }

    width = static_cast<rocks::uint32>(parsedWidth);
    height = static_cast<rocks::uint32>(parsedHeight);
    return true;
}

// `N:<단추>`를 읽는다(N은 ParseFrames 규칙, 단추는 PadInjectionButtonNames 중 하나).
bool ParsePadInjection(StringView text, sandbox::EnginePadInjection& out) noexcept {
    const rocks::usize colon = text.Find(":", rocks::StringComparison::CaseSensitive);
    if (colon == StringView::NotFound) {
        return false;
    }

    if (!ParseFrames(text.SliceBytes(0, colon), out.frame)) {
        return false;
    }

    const StringView name = text.SliceBytes(colon + 1, text.ByteCount() - colon - 1);
    for (rocks::usize index = 0;
         index < sizeof(PadInjectionButtonNames) / sizeof(PadInjectionButtonNames[0]); ++index) {
        if (name == PadInjectionButtonNames[index]) {
            out.button = static_cast<rocks::input::GamepadButton>(index);
            return true;
        }
    }

    return false;
}

// `N:<이름>=<값>`을 읽는다(N은 ParseFrames 규칙이고 2 이상이다. 준비를 한 프레임 뒤에 안다).
bool ParseSettingStep(StringView text, sandbox::EngineSettingStep& out) noexcept {
    const rocks::usize colon = text.Find(":", rocks::StringComparison::CaseSensitive);
    if (colon == StringView::NotFound || !ParseFrames(text.SliceBytes(0, colon), out.frame) ||
        out.frame < 2) {
        return false;
    }

    const StringView assignment = text.SliceBytes(colon + 1, text.ByteCount() - colon - 1);
    const rocks::usize equals = assignment.Find("=", rocks::StringComparison::CaseSensitive);
    if (equals == StringView::NotFound || equals == 0) {
        return false;
    }

    out.name = assignment.SliceBytes(0, equals);
    out.value = assignment.SliceBytes(equals + 1, assignment.ByteCount() - equals - 1);
    return true;
}

// 자체 검사(Launch 도구 로그가 설치된 상태)다. 도구 로그를 시작하지 못했어도 검사는 돈다(Warning
// 이상은 비상 경로로 stderr에 간다).
int RunSelfTest(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                bool gpuValidation) noexcept {
    const int graphics = sandbox::RunGraphicsSelfTest(allocator, modules, gpuValidation);
    const rocks::uint32 engine = sandbox::RunEngineHostSelfTest();
    return graphics == 0 && engine == 0 ? 0 : 1;
}

// 엔진 실행(--engine)이면 Launch 도구 로그를 쓰지 않고(LogHost가 설정으로 로그를 만든다), 첫
// Ctrl-C·Ctrl-Break·SIGINT·SIGTERM을 종료 요청 표시로 받는다(엔진 PumpEvents의 다리가 정상 종료로
// 잇는다. 두 번째 요청은 OS 기본 동작으로 바로 끝난다).
// 창을 쓰는 실행(--window, 창을 띄우는 자체 검사)은 창 시스템 메인 스레드 호스트를 건다(macOS는
// Cocoa run loop가 메인 스레드를 쓰고 본문은 게임 스레드에서 돈다 — Docs/Design/MacPlatform.ko.md
// 3절. 다른 플랫폼은 본문을 바로 부른다).
void Configure(Span<const StringView> arguments,
               rocks::launch::ApplicationSettings& settings) noexcept {
    bool engine = false;
    bool window = false;
    for (const StringView argument : arguments) {
        if (Is(argument, "--engine")) {
            engine = true;
            settings.toolLogging = rocks::launch::ToolLogging::None;
            settings.handleTerminationRequests = true;
        } else if (Is(argument, "--window")) {
            window = true;
        }
    }

    if (!engine || window) {
        settings.mainThreadHost = &rocks::platform::RunMainThreadHost;
    }
}

int Run(rocks::launch::ApplicationContext& context) noexcept {
    // 공급자를 걸지 않은 UI 호스트가 쓰는 프로세스 기본 해석 문맥 공급자다(Docs/Design/Localization
    // 9.2b절). 도구 실행(자체 검사)은 원문이고, 엔진 실행(--engine)은 RunEngineHost가 설정 뒤 만든
    // TextService를 안쪽 범위로 설치해 덮는다(8.3절 "호스트 연결").
    rocks::SourceTextContextProvider textSource;
    const rocks::TextContextProviderScope textInstalled(&textSource);
    const Span<const StringView> arguments = context.Arguments();
    bool engine = false;
    sandbox::EngineHostOptions options;
    // --set·--trace 인자다(나온 순서). Launch 명령줄 저장소를 빌린다(프로세스 수명). 쇼케이스가
    // 더하는 쿠킹 루트 인자만 이 함수의 지역 문자열이다(RunEngineHost가 끝날 때까지만 쓴다).
    constexpr rocks::usize MaxSettingArguments = 64;
    StringView settingArguments[MaxSettingArguments];
    rocks::usize settingCount = 0;
    rocks::uint64 textureStreamingLower = 0;
    bool gpuValidation = false;
    bool engineShaders = false;
    bool cookedShaders = false;
    bool textures = false;
    bool shaderReload = false;
    bool rendererPasses = false;
    bool framesGiven = false;
    bool windowSizeGiven = false;
    rocks::usize injectKeyCount = 0;
    bool audioTone = false;
    bool microphone = false;
    bool secondsGiven = false;
    bool splashSelfTest = false;
    bool showcaseSelfTest = false;
    bool hudSelfTest = false;
    bool previewGiven = false;
    bool skyGiven = false;
    StringView levelArgument;
    sandbox::SourceLevelSaveRequest saveLevel;
    rocks::uint64 frameRate = 0;
    rocks::uint64 graphicsMenu = 0;
    rocks::uint64 radiaView = 0;
    rocks::uint64 toneSeconds = sandbox::DefaultAudioToneSeconds;
    for (rocks::usize index = 0; index < arguments.Size(); ++index) {
        const StringView argument = arguments[index];
        const bool hasValue = index + 1 < arguments.Size();
        if (Is(argument, "--self-test")) {
            continue;
        }

        if (Is(argument, "--engine")) {
            engine = true;
        } else if (Is(argument, "--splash-self-test")) {
            splashSelfTest = true;
        } else if (Is(argument, "--audio-tone")) {
            audioTone = true;
        } else if (Is(argument, "--microphone")) {
            microphone = true;
        } else if (Is(argument, "--seconds") && hasValue &&
                   ParseFrames(arguments[index + 1], toneSeconds) &&
                   toneSeconds <= sandbox::MaxAudioToneSeconds) {
            secondsGiven = true;
            ++index;
        } else if (Is(argument, "--engine-shader-self-test")) {
            engineShaders = true;
        } else if (Is(argument, "--cooked-shader-self-test")) {
            cookedShaders = true;
        } else if (Is(argument, "--texture-self-test")) {
            textures = true;
        } else if (Is(argument, "--shader-reload-self-test")) {
            shaderReload = true;
        } else if (Is(argument, "--renderer-self-test")) {
            rendererPasses = true;
        } else if (Is(argument, "--showcase-self-test")) {
            showcaseSelfTest = true;
        } else if (Is(argument, "--hud-self-test")) {
            hudSelfTest = true;
        } else if (Is(argument, "--gpu-validation")) {
            gpuValidation = true;
            options.graphicsValidation = sandbox::screen::ScreenValidation::Gpu;
        } else if (Is(argument, "--window")) {
            options.window = true;
        } else if (Is(argument, "--no-splash")) {
            options.noSplash = true;
        } else if (Is(argument, "--hidden-window")) {
            options.hiddenWindow = true;
            options.noSplash = true;
        } else if (Is(argument, "--log-input")) {
            options.logInput = true;
        } else if (Is(argument, "--ignore-input")) {
            options.ignoreInput = true;
        } else if (Is(argument, "--debug-text")) {
            options.debugText = true;
        } else if (Is(argument, "--screen-canvas")) {
            options.screenCanvas = true;
        } else if (Is(argument, "--hud")) {
            options.hud = true;
        } else if (Is(argument, "--world-panel")) {
            options.hud = true;
            options.worldPanel = true;
        } else if (Is(argument, "--press-world-panel")) {
            options.pressWorldPanel = true;
        } else if (Is(argument, "--inventory")) {
            options.hud = true;
            options.inventory = true;
        } else if (argument.StartsWith(ConversationPrefix,
                                       rocks::StringComparison::CaseSensitive)) {
            options.conversation = sandbox::ParseSandboxConversation(
                StringView(argument.Data() + ConversationPrefix.ByteCount(),
                           argument.ByteCount() - ConversationPrefix.ByteCount()));
            if (options.conversation == sandbox::SandboxConversationKind::None) {
                return Usage();
            }

            options.hud = true;
        } else if (Is(argument, "--fixed-frame-delta")) {
            options.fixedFrameDelta = true;
        } else if (Is(argument, "--fixed-frame-rate") && hasValue &&
                   ParseFrames(arguments[index + 1], frameRate) && frameRate > 0 &&
                   frameRate <= MaxFixedFrameRate) {
            options.fixedFrameDelta = true;
            options.fixedFrameRate = static_cast<rocks::uint32>(frameRate);
            ++index;
        } else if (Is(argument, "--showcase-tour")) {
            options.showcaseTour = true;
        } else if (Is(argument, "--showcase-tour-start") && hasValue &&
                   (Is(arguments[index + 1], "0") ||
                    ParseFrames(arguments[index + 1], options.showcaseTourStart))) {
            ++index;
        } else if (Is(argument, "--graphics-menu") && hasValue &&
                   ParseFrames(arguments[index + 1], graphicsMenu) && graphicsMenu > 0 &&
                   graphicsMenu <= sandbox::SkyCarrierGraphicsTabCount) {
            options.graphicsMenu = static_cast<rocks::uint32>(graphicsMenu);
            ++index;
        } else if (Is(argument, "--showcase-wait-start")) {
            options.showcaseWaitStart = true;
        } else if (Is(argument, "--graphics-choice") && hasValue &&
                   options.graphicsChoiceCount < sandbox::EngineHostOptions::MaxGraphicsChoices) {
            options.graphicsChoices[options.graphicsChoiceCount++] = arguments[++index].Data();
        } else if (Is(argument, "--radia-view") && hasValue &&
                   ParseFrames(arguments[index + 1], radiaView) && radiaView > 0 &&
                   radiaView <= rocks::render::LastRadiaVisualization) {
            options.radiaView = static_cast<rocks::uint32>(radiaView);
            ++index;
        } else if (Is(argument, "--graphics-options-check")) {
            options.graphicsOptionsCheck = true;
        } else if (Is(argument, "--showcase-focus") && hasValue) {
            options.showcaseFocus = arguments[++index].Data();
        } else if (Is(argument, "--showcase-focus-recolor")) {
            options.showcaseRecolor = true;
        } else if (Is(argument, "--no-render")) {
            options.render = false;
        } else if (Is(argument, "--graphics-validation")) {
            // --gpu-validation은 이것을 품으므로 되돌리지 않는다.
            if (options.graphicsValidation == sandbox::screen::ScreenValidation::Off) {
                options.graphicsValidation = sandbox::screen::ScreenValidation::Api;
            }
        } else if (argument.StartsWith("--self-test-device=",
                                       rocks::StringComparison::CaseSensitive)) {
            constexpr rocks::usize PrefixBytes = sizeof("--self-test-device=") - 1;
            const StringView name(argument.Data() + PrefixBytes,
                                  argument.ByteCount() - PrefixBytes);
            if (!sandbox::SelectGraphicsSelfTestDevice(name)) {
                return Usage();
            }
        } else if (argument.StartsWith("--self-test-scenes=",
                                       rocks::StringComparison::CaseSensitive)) {
            constexpr rocks::usize PrefixBytes = sizeof("--self-test-scenes=") - 1;
            if (!sandbox::SelectMaterialScenes(StringView(argument.Data() + PrefixBytes,
                                                          argument.ByteCount() - PrefixBytes))) {
                return Usage();
            }
        } else if (argument.StartsWith("--graphics=", rocks::StringComparison::CaseSensitive)) {
            constexpr rocks::usize PrefixBytes = sizeof("--graphics=") - 1;
            const StringView name(argument.Data() + PrefixBytes,
                                  argument.ByteCount() - PrefixBytes);
            if (!sandbox::screen::ParseScreenBackend(name, options.graphics)) {
                return Usage();
            }
        } else if (argument.StartsWith(EditorSourcePrefix,
                                       rocks::StringComparison::CaseSensitive)) {
#if SANDBOX_EDITOR_SOURCE
            // 명령줄 인자는 NUL로 끝나므로 앞부분 뒤를 그대로 C 문자열로 빌린다.
            if (argument.ByteCount() == EditorSourcePrefix.ByteCount()) {
                return Usage();
            }

            options.editorSourceProject = argument.Data() + EditorSourcePrefix.ByteCount();
#else
            fprintf(
                stderr,
                "error: --editor-source needs the SandboxSource target outside Release builds\n");
            return 2;
#endif
        } else if (ParsePrefixed(argument, LevelPrefix, levelArgument)) {
            if (!ParseLevel(levelArgument, options.levelPath, options.levelOptions)) {
                return Usage();
            }
        } else if (ParsePrefixed(argument, ViewTagPrefix, options.viewTag)) {
            continue;
        } else if (StringView levelCheck; ParsePrefixed(argument, LevelCheckPrefix, levelCheck)) {
            if (!Is(levelCheck, "plume-sprites")) {
                return Usage();
            }

            options.levelCheck = sandbox::SandboxLevelCheck::PlumeSprites;
        } else if (Is(argument, SaveLevelPolyte)) {
            saveLevel.usesPolyte = true;
        } else if (ParsePrefixed(argument, SaveLevelTerrainMaterialPrefix,
                                 saveLevel.terrainMaterial)) {
            continue;
        } else if (ParsePrefixed(argument, SaveLevelPrefix, saveLevel.level)) {
#if SANDBOX_EDITOR_SOURCE
            continue;
#else
            fprintf(stderr,
                    "error: --save-level needs the SandboxSource target outside Release builds\n");
            return 2;
#endif
        } else if (Is(argument, "--frames") && hasValue &&
                   ParseFrames(arguments[index + 1], options.frames)) {
            framesGiven = true;
            ++index;
        } else if (Is(argument, "--preview-mesh") && hasValue) {
            auto id = rocks::TryParseGuid(arguments[++index]);
            if (!id || id.Value() == rocks::Guid{}) {
                return Usage();
            }

            options.previewMesh = id.Value();
            previewGiven = true;
        } else if (Is(argument, "--preview-placement")) {
            double values[7]{};
            for (double& value : values) {
                if (++index >= arguments.Size()) {
                    return Usage();
                }

                auto parsed = rocks::TryParseDouble(arguments[index]);
                if (!parsed || !rocks::math::IsFinite(parsed.Value())) {
                    return Usage();
                }

                value = parsed.Value();
            }

            if (values[6] <= 0) {
                return Usage();
            }

            options.previewPlacement.translation = {values[0], values[1], values[2]};
            options.previewPlacement.rotation =
                rocks::Rotator<double>(values[3], values[4], values[5]).ToQuaternion();
            options.previewPlacement.scale = rocks::Vec3d(values[6], values[6], values[6]);
            previewGiven = true;
        } else if (Is(argument, "--showcase") && hasValue) {
            const StringView showcase = arguments[++index];
            if (Is(showcase, "materials")) {
                options.showcase = sandbox::SandboxShowcase::Materials;
            } else if (Is(showcase, "sky-carrier")) {
                options.showcase = sandbox::SandboxShowcase::SkyCarrier;
            } else if (Is(showcase, "lighting-room")) {
                options.showcase = sandbox::SandboxShowcase::LightingRoom;
            } else if (Is(showcase, "texture-streaming")) {
                options.showcase = sandbox::SandboxShowcase::TextureStreaming;
            } else if (Is(showcase, "texture-streaming-whole")) {
                options.showcase = sandbox::SandboxShowcase::TextureStreamingWhole;
            } else if (Is(showcase, "world-text")) {
                options.showcase = sandbox::SandboxShowcase::WorldText;
            } else if (Is(showcase, "terrain-holes") || Is(showcase, "terrain-mountain") ||
                       Is(showcase, "terrain-display") || Is(showcase, "plume-sprites") ||
                       Is(showcase, "plume-fire")) {
#if SANDBOX_EDITOR_SOURCE
                options.showcase =
                    Is(showcase, "terrain-holes")      ? sandbox::SandboxShowcase::TerrainHoles
                    : Is(showcase, "terrain-mountain") ? sandbox::SandboxShowcase::TerrainMountain
                    : Is(showcase, "terrain-display")  ? sandbox::SandboxShowcase::TerrainDisplay
                    : Is(showcase, "plume-sprites")    ? sandbox::SandboxShowcase::PlumeSprites
                                                       : sandbox::SandboxShowcase::PlumeFire;
#else
                fprintf(stderr,
                        "error: --showcase %.*s needs the SandboxSource target outside Release "
                        "builds\n",
                        static_cast<int>(showcase.ByteCount()), showcase.Data());
                return 2;
#endif
            } else {
                return Usage();
            }
        } else if (Is(argument, "--window-size") && hasValue &&
                   ParseWindowSize(arguments[index + 1], options.windowWidth,
                                   options.windowHeight)) {
            windowSizeGiven = true;
            ++index;
        } else if (Is(argument, "--sky") && hasValue) {
            skyGiven = true;
            const StringView sky = arguments[++index];
            if (Is(sky, "hdri")) {
                options.sky = sandbox::SandboxSky::Hdri;
            } else if (Is(sky, "atmosphere")) {
                options.sky = sandbox::SandboxSky::Atmosphere;
            } else {
                return Usage();
            }
        } else if (Is(argument, "--capture") && hasValue) {
            options.capturePath = arguments[++index].Data();
        } else if (Is(argument, "--capture-generated") && hasValue) {
            options.captureGeneratedPath = arguments[++index].Data();
        } else if (Is(argument, "--capture-audio") && hasValue) {
            options.captureAudioPath = arguments[++index].Data();
        } else if (Is(argument, "--capture-video") && hasValue) {
            options.captureVideoPath = arguments[++index].Data();
        } else if (Is(argument, "--fullscreen")) {
            options.fullscreen = true;
        } else if (Is(argument, "--capture-audio-seconds") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureAudioSeconds)) {
            ++index;
        } else if (Is(argument, "--export-sparks-dictionary") && hasValue) {
            options.exportSparksDictionaryPath = arguments[++index].Data();
        } else if (Is(argument, "--capture-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureFrame)) {
            ++index;
        } else if (Is(argument, "--capture-after-supply") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureAfterSupply)) {
            ++index;
        } else if (Is(argument, "--capture-after-hud-ready") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureAfterHudReady)) {
            ++index;
        } else if (Is(argument, "--capture-after-terrain-ready") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureAfterTerrainReady)) {
            ++index;
        } else if (Is(argument, "--capture-after-scene-ready") && hasValue &&
                   ParseFrames(arguments[index + 1], options.captureAfterSceneReady)) {
            ++index;
        } else if (Is(argument, "--streaming-cells") && hasValue &&
                   ParseStreamingCells(arguments[index + 1], options.streamingCells)) {
            ++index;
        } else if (Is(argument, "--texture-streaming-report") && hasValue) {
            options.textureStreaming.reportPath = arguments[++index].Data();
        } else if (Is(argument, "--texture-streaming-lower") && hasValue &&
                   ParseFrames(arguments[index + 1], textureStreamingLower) &&
                   textureStreamingLower <= MaxTextureStreamingLower) {
            options.textureStreaming.lowerMips = static_cast<rocks::uint32>(textureStreamingLower);
            ++index;
        } else if (Is(argument, "--texture-streaming-sweep")) {
            options.textureStreaming.sweeps = true;
        } else if (Is(argument, "--texture-streaming-pin") && hasValue &&
                   ParseAssetId(arguments[index + 1], options.textureStreaming.pin)) {
            ++index;
        } else if (Is(argument, "--volume-lightmap-samples")) {
            options.volumeLightmapSamples = true;
        } else if (Is(argument, "--config") && hasValue) {
            options.configPath = arguments[++index].Data();
        } else if (Is(argument, "--trace-file") && hasValue) {
            options.traceFile = arguments[++index].Data();
        } else if (Is(argument, "--request-termination-at-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.requestTerminationAtFrame)) {
            ++index;
        } else if (Is(argument, "--inject-key-at-frame") && hasValue &&
                   injectKeyCount < InjectKeyFrameCount &&
                   ParseFrames(arguments[index + 1], options.injectKeyAtFrames[injectKeyCount])) {
            ++injectKeyCount;
            ++index;
        } else if (Is(argument, "--hud-only")) {
            options.hudOnly = true;
        } else if (Is(argument, "--inject-pad-after-hud-ready") && hasValue &&
                   options.padInjectionCount < sandbox::MaxEnginePadInjections &&
                   ParsePadInjection(arguments[index + 1],
                                     options.padInjections[options.padInjectionCount]) &&
                   (options.padInjectionCount == 0 ||
                    options.padInjections[options.padInjectionCount].frame >=
                        options.padInjections[options.padInjectionCount - 1].frame + 2)) {
            ++options.padInjectionCount;
            ++index;
        } else if (Is(argument, "--hud-ui-only-until-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.hudUiOnlyUntilFrame)) {
            ++index;
        } else if (Is(argument, "--camera-path") && hasValue &&
                   sandbox::screen::ParseScreenCameraPath(arguments[index + 1],
                                                          options.cameraPath)) {
            ++index;
        } else if (Is(argument, "--resize-at-frame") && hasValue &&
                   ParseFrames(arguments[index + 1], options.resizeAtFrame)) {
            ++index;
        } else if (Is(argument, "--resize-after-scene-ready") && hasValue &&
                   ParseFrames(arguments[index + 1], options.resizeAfterSceneReady) &&
                   options.resizeAfterSceneReady >= 2) {
            ++index;
        } else if (Is(argument, "--set-after-scene-ready") && hasValue &&
                   options.settingStepCount < sandbox::MaxEngineSettingSteps &&
                   ParseSettingStep(arguments[index + 1],
                                    options.settingSteps[options.settingStepCount])) {
            ++options.settingStepCount;
            ++index;
        } else if ((argument.StartsWith("--set=", rocks::StringComparison::CaseSensitive) ||
                    argument.StartsWith("--trace=", rocks::StringComparison::CaseSensitive) ||
                    argument.StartsWith(rocks::CultureArgumentPrefix,
                                        rocks::StringComparison::CaseSensitive) ||
                    argument.StartsWith(rocks::FormatCultureArgumentPrefix,
                                        rocks::StringComparison::CaseSensitive)) &&
                   settingCount < MaxSettingArguments) {
            // --culture=·--format-culture=는 엔진 부트의 처음 언어 고르기가
            // 읽는다(Docs/Design/Localization 8.2절).
            settingArguments[settingCount++] = argument;
        } else {
            return Usage();
        }
    }

    // 창 모드는 --frames가 없으면 창을 닫을 때까지 돈다.
    if (options.window && !framesGiven) {
        options.frames = 0;
    }

    if (windowSizeGiven && (!engine || !options.window)) {
        return Usage();
    }

#if SANDBOX_EDITOR_SOURCE
    // 레벨 저장은 엔진과 창 없이 소스 쇼케이스를 저장하고 끝낸다(지형 9.7.7절). 다른 실행의 인자를
    // 조용히 버리지 않도록 세 인자와 설정 인자만 받는다.
    if (!saveLevel.level.IsEmpty()) {
        const rocks::usize saveLevelArguments =
            4 + settingCount + (options.configPath != nullptr ? 2 : 0) +
            (saveLevel.usesPolyte ? 1 : 0) + (saveLevel.terrainMaterial.IsEmpty() ? 0 : 1);
        if (options.editorSourceProject == nullptr ||
            !sandbox::IsSourceShowcase(options.showcase) ||
            arguments.Size() != saveLevelArguments) {
            return Usage();
        }

        options.arguments = Span<const StringView>(settingArguments, settingCount);
        return sandbox::RunSourceLevelSave(context, options, saveLevel);
    }

#endif
    if (saveLevel.usesPolyte || !saveLevel.terrainMaterial.IsEmpty()) {
        return Usage();
    }

    // 첫 프레임을 돌리는 엔진 실행인지다. 엔진을 돌리지 않는 실행과 첫 프레임 전에 끝나는 사전
    // 내보내기는 아니다. 그런 실행에서 레벨이나 소스 옵션을 조용히 버리거나 헛되이 시작하지 않는다.
    const bool engineRun = engine && !splashSelfTest && !showcaseSelfTest && !hudSelfTest &&
                           !audioTone && !microphone && !engineShaders && !cookedShaders &&
                           !textures && !shaderReload && !rendererPasses &&
                           options.exportSparksDictionaryPath == nullptr;
    // 레벨은 기본 맵 자리에 열리므로 그 자리를 채우는 다른 인자와 같이 줄 수 없다. 레벨이 자기
    // 하늘을 갖는다.
    if (!options.levelPath.IsEmpty() &&
        (!engineRun || options.showcase != sandbox::SandboxShowcase::None || previewGiven ||
         skyGiven)) {
        return Usage();
    }

    // 시점 태그는 레벨의 Actor를 고르고, 카메라 경로는 카메라를 스스로 움직인다.
    if (!options.viewTag.IsEmpty() &&
        (options.levelPath.IsEmpty() ||
         options.cameraPath != sandbox::screen::ScreenCameraPath::None)) {
        return Usage();
    }

    // 지형 준비 캡처는 레벨의 창 캡처에서만 쓰고 프레임 상한이 있어야 하며 다른 캡처 프레임
    // 인자와 같이 줄 수 없다(지형 9.7.7절).
    if (options.captureAfterTerrainReady != 0 &&
        (options.levelPath.IsEmpty() || options.capturePath == nullptr || !options.window ||
         !options.render || !framesGiven || options.captureFrame != 0 ||
         options.captureAfterSupply != 0 || options.captureAfterHudReady != 0 ||
         options.captureAfterSceneReady != 0)) {
        return Usage();
    }

    // 레벨 검사는 레벨의 창 캡처에서만 쓰고, 프레임 상한과 초당 60 고정 프레임 간격이 있어야
    // 하며(단계 프레임 수가 1/60초 기준), 다른 캡처 프레임 인자·생성 캡처·시점 태그·카메라 경로·
    // HUD·쇼케이스와 같이 줄 수 없다(검사가 카메라와 캡처를 스스로 정하고 화면을 덮는 것이 없어야
    // 한다 — Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.4절).
    if (options.levelCheck != sandbox::SandboxLevelCheck::None &&
        (options.levelPath.IsEmpty() || options.capturePath == nullptr || !options.window ||
         !options.render || !framesGiven || !options.fixedFrameDelta ||
         options.fixedFrameRate != 60 || options.captureFrame != 0 ||
         options.captureAfterSupply != 0 || options.captureAfterHudReady != 0 ||
         options.captureAfterSceneReady != 0 || options.captureAfterTerrainReady != 0 ||
         options.captureVideoPath != nullptr || options.captureGeneratedPath != nullptr ||
         !options.viewTag.IsEmpty() ||
         options.cameraPath != sandbox::screen::ScreenCameraPath::None || options.hud ||
         options.showcase != sandbox::SandboxShowcase::None)) {
        return Usage();
    }

    // 소스 모드는 첫 프레임을 돌리는 엔진 실행에서만 쓴다(39.3절 3).
    if (options.editorSourceProject != nullptr && !engineRun) {
        return Usage();
    }

    // 공급 판정 캡처는 소스 모드 쇼케이스의 창 캡처에서만 쓰고 프레임 상한이 있어야 하며(창
    // 모드는 --frames가 없으면 끝이 없다) 캡처 프레임을 따로 줄 수 없다(MaterialSystem 11.6절
    // MDS-4).
    if (options.captureAfterSupply != 0 &&
        (options.editorSourceProject == nullptr ||
         options.showcase != sandbox::SandboxShowcase::Materials ||
         options.capturePath == nullptr || options.captureFrame != 0 || !options.window ||
         !framesGiven)) {
        return Usage();
    }

    // 소리 녹음은 창 모드에서만 쓰고 경로와 길이를 함께 준다. 길이의 상한은 엔진이 판정한다.
    if ((options.captureAudioPath != nullptr) != (options.captureAudioSeconds != 0) ||
        (options.captureAudioPath != nullptr && (!engine || !options.window))) {
        return Usage();
    }

    // 생성 프레임은 그린 프레임과 함께만 담는다.
    if (options.captureGeneratedPath != nullptr && options.capturePath == nullptr) {
        return Usage();
    }

    // 영상은 고정 프레임 시간으로 끝이 있는 창 실행에서만 쓰고, 한 장 캡처와 같이 줄 수 없다.
    if (options.captureVideoPath != nullptr &&
        (!engine || !options.window || !options.render || !options.fixedFrameDelta ||
         !framesGiven || options.capturePath != nullptr)) {
        return Usage();
    }

    // 영상과 소리를 함께 찍으면 프레임 수로 끝나므로, 소리를 다 채우고 파일을 쓸 프레임까지 있어야
    // 한다.
    constexpr rocks::uint64 AudioFileFrames = 4;
    if (options.captureVideoPath != nullptr && options.captureAudioPath != nullptr &&
        options.frames < options.captureAudioSeconds * options.fixedFrameRate + AudioFileFrames) {
        return Usage();
    }

    if (options.fullscreen && (!engine || !options.window)) {
        return Usage();
    }

    // 지형 장면들은 소스 모드의 창 렌더 경로에서만 돌고 하늘·미리보기 메시·캡처 프레임을 받지
    // 않는다(지형 14.7.4절과 14.7.5절 — 장면이 스스로 정한다). 화면을 남기는 실행은 프레임 상한이
    // 있어야 한다.
    if (sandbox::IsSourceShowcase(options.showcase) &&
        (options.editorSourceProject == nullptr || !options.window || !options.render ||
         options.captureFrame != 0 || options.captureAfterHudReady != 0 || options.hud ||
         skyGiven || previewGiven || (options.capturePath != nullptr && !framesGiven))) {
        return Usage();
    }

    // Plume 스프라이트 장면은 레벨 검사를 돌린다. 프레임을 초당 60 고정 간격으로 세고 카메라
    // 경로를 쓰지 않는다(10.20.4절 PUD456 — 쿠킹 Sandbox `--level-check`와 같은 진행).
    if (options.showcase == sandbox::SandboxShowcase::PlumeSprites &&
        (!options.fixedFrameDelta || options.fixedFrameRate != 60 ||
         options.cameraPath != sandbox::screen::ScreenCameraPath::None)) {
        return Usage();
    }

    // 구멍 장면은 해 그림자 캐시까지 보고, 편집 표시 장면은 픽셀의 색을 계산과 견준다. 사용자가
    // 정했으면 그 값을 쓴다.
    if (options.showcase == sandbox::SandboxShowcase::TerrainHoles ||
        options.showcase == sandbox::SandboxShowcase::TerrainDisplay) {
        const bool holes = options.showcase == sandbox::SandboxShowcase::TerrainHoles;
        const StringView setting = holes ? CsmCachingSetting : ScreenPercentageSetting;
        bool given = false;
        for (rocks::usize index = 0; index < settingCount; ++index) {
            given |=
                settingArguments[index].StartsWith(setting, rocks::StringComparison::CaseSensitive);
        }

        if (!given) {
            if (settingCount == MaxSettingArguments) {
                fprintf(stderr, "error: there is no room for the setting that the terrain "
                                "showcase needs\n");
                return 1;
            }

            settingArguments[settingCount++] =
                holes ? CsmCachingOnSetting : ScreenPercentageFullSetting;
        }
    }

    // 게임 HUD는 창 렌더 경로가 있는 엔진 실행에서만 쓴다(UiToolkit 51.5절). HUD 입력 모드 시험은
    // --hud가 있어야 한다(51.6절 "UG2b 세부").
    if ((options.hud || options.hudOnly) && (!engine || !options.window || !options.render)) {
        return Usage();
    }

    if (options.hudUiOnlyUntilFrame != 0 && !options.hud) {
        return Usage();
    }

    // 패드 주입은 HUD 표시줄 준비 프레임 기준이다(UiToolkit 51.10절 UG6a 3항).
    if (options.padInjectionCount != 0 && options.captureAfterHudReady == 0) {
        return Usage();
    }

    // 마지막 주입의 놓음(R+N+1)이 capture 프레임(R+K) 뒤면 보내지 못하고 끝난다 — 조용히 버리지
    // 않고 사용법 오류다(개정 54).
    if (options.padInjectionCount != 0 &&
        options.padInjections[options.padInjectionCount - 1].frame + 1 >
            options.captureAfterHudReady) {
        return Usage();
    }

    // HUD 표시줄 준비 캡처는 --hud 창 캡처에서만 쓰고 프레임 상한이 있어야 하며 캡처 프레임이나
    // 공급 판정 캡처와 같이 줄 수 없다(UiToolkit 51.7절 UG3c4c).
    if (options.captureAfterHudReady != 0 &&
        (!options.hud || options.capturePath == nullptr || options.captureFrame != 0 ||
         options.captureAfterSupply != 0 || !framesGiven)) {
        return Usage();
    }

    // 월드 패널은 기본 맵의 장면에 놓인다. 누름은 준비 프레임 기준이고 R+3에 끝난다(UiToolkit
    // 53.11.7절 UH6e4).
    constexpr rocks::uint64 WorldPanelPressFrames = 3;
    if ((options.worldPanel &&
         (options.hudOnly || options.showcase != sandbox::SandboxShowcase::None)) ||
        (options.pressWorldPanel &&
         (!options.worldPanel || options.captureAfterHudReady <= WorldPanelPressFrames))) {
        return Usage();
    }

    // 장면 준비 캡처는 장면이 있는 창 캡처에서만 쓰고 프레임 상한이 있어야 하며 다른 캡처 프레임과
    // 같이 줄 수 없다(Docs/Design/Renderer 29.9절).
    if (options.captureAfterSceneReady != 0 &&
        (!options.window || !options.render || options.hudOnly ||
         (options.capturePath == nullptr && options.captureVideoPath == nullptr) ||
         options.captureFrame != 0 || options.captureAfterSupply != 0 ||
         options.captureAfterHudReady != 0 || !framesGiven)) {
        return Usage();
    }

    // 장면이 준비된 프레임은 장면 준비 캡처만 센다.
    if ((options.resizeAfterSceneReady != 0 || options.settingStepCount != 0) &&
        options.captureAfterSceneReady == 0) {
        return Usage();
    }

    // 셀을 내리고 올리는 화면은 장면 준비 캡처가 찍는다(Docs/Design/Ignis 14.17.9절).
    if (options.streamingCells != sandbox::StreamingCellsView::None &&
        options.captureAfterSceneReady == 0) {
        return Usage();
    }

    // 텍스처 스트리밍의 보고와, 스트리밍을 움직이는 일도 장면 준비 캡처에만 있다
    // (Docs/Design/TextureStreaming 5.9.2·5.10.7절). 셀을 움직이는 화면과는 같이 쓰지 않는다.
    // 움직이는 일은 한 실행에 하나이고, 왕복은 카메라를 스스로 움직인다.
    const sandbox::TextureStreamingCaptureOptions& streaming = options.textureStreaming;
    const rocks::uint32 streamingRuns = (streaming.lowerMips != 0 ? 1u : 0u) +
                                        (streaming.sweeps ? 1u : 0u) +
                                        (streaming.pin.IsNull() ? 0u : 1u);
    if ((streaming.reportPath != nullptr || streamingRuns != 0) &&
        (options.captureAfterSceneReady == 0 ||
         options.streamingCells != sandbox::StreamingCellsView::None || streamingRuns > 1 ||
         (streaming.sweeps && options.cameraPath != sandbox::screen::ScreenCameraPath::None))) {
        return Usage();
    }

    // 표본 구는 장면을 그리는 창에서만 보인다(Docs/Design/Ignis 14.17.7절).
    if (options.volumeLightmapSamples && (!options.window || !options.render || options.hudOnly)) {
        return Usage();
    }

    // --hud는 견본 아이콘 자료를 설정으로 넣는다(UG3c4c — Sandbox는 프로젝트 설정 층이 없어
    // TestContent Config/Game.json5를 읽지 않는다). 사용자가 주었으면 그 값을 쓴다.
    if (options.hud) {
        bool iconsGiven = false;
        for (rocks::usize index = 0; index < settingCount; ++index) {
            iconsGiven |= settingArguments[index].StartsWith(
                sandbox::SandboxGameHudIconSetsTarget, rocks::StringComparison::CaseSensitive);
        }

        if (!iconsGiven) {
            if (settingCount == MaxSettingArguments) {
                fprintf(stderr, "error: --hud could not add the input icon set setting\n");
                return 1;
            }

            settingArguments[settingCount++] = sandbox::SandboxGameHudIconSetsSetting;
            fprintf(stderr,
                    "note: --hud uses the sample input icon sets (%.*s; pass "
                    "--set=Game.InputIcons.iconSets=<paths> to choose others)\n",
                    static_cast<int>(sandbox::SandboxGameHudIconSetsSetting.ByteCount()),
                    sandbox::SandboxGameHudIconSetsSetting.Data());
        }
    }

    // 사전 내보내기는 창 없는 엔진 실행에서만 쓴다(첫 프레임 전에 끝낸다).
    if (options.exportSparksDictionaryPath != nullptr && (!engine || options.window)) {
        return Usage();
    }

    // 쇼케이스는 엔진 실행에서만 쓴다. 쿠킹 루트를 주지 않았으면 TestContent 쿠킹을 Session 층
    // 설정으로 더한다(쇼케이스 에셋이 그 쿠킹에 있다 — MaterialSystem 20.2절).
    rocks::SystemAllocator showcaseAllocator;
    rocks::String showcaseCookedRoot(showcaseAllocator);
    // 자동 투어는 쇼케이스 맵에만 있다(20.12절).
    const bool demo = sandbox::IsDemoShowcase(options.showcase);
    if ((options.showcaseTour && options.showcase != sandbox::SandboxShowcase::Materials &&
         !demo) ||
        ((options.showcaseTourStart != 0 || options.showcaseWaitStart) && !options.showcaseTour)) {
        return Usage();
    }

    // 전시물 바로 보기는 쇼케이스 맵(20.23절)과 데모 장면의 정해 둔 시점에만 있고, 투어와 같이 줄
    // 수 없다.
    if (options.showcaseFocus &&
        ((options.showcase != sandbox::SandboxShowcase::Materials && !demo) ||
         options.showcaseTour)) {
        return Usage();
    }

    // 다시 칠할 전시물이 있어야 한다.
    if (options.showcaseRecolor && !options.showcaseFocus) {
        return Usage();
    }

    // 공중 항모 데모는 자기 하늘(대기·볼륨 구름)을 둔다(Docs/Design/SkyCarrierDemo.ko.md).
    const bool skyCarrier = options.showcase == sandbox::SandboxShowcase::SkyCarrier;
    // 조명 확인용 방도 그 쿠킹과 옵션창을 쓴다(Docs/Design/LightingRoom.ko.md). 하늘은 없다.
    if (!demo && (options.graphicsMenu != 0 || options.graphicsOptionsCheck ||
                  options.graphicsChoiceCount != 0)) {
        return Usage();
    }

    if ((!skyCarrier && options.showcaseWaitStart) || (demo && skyGiven)) {
        return Usage();
    }

    // 머티리얼 쇼케이스는 --sky를 주지 않으면 HDRI 하늘이다(MaterialSystem 20.20절 — 사용자 요청).
    // 텍스처 스트리밍 시험 장면과 월드 글자 장면에는 하늘이 없다.
    const bool textureStreaming = sandbox::IsTextureStreamingShowcase(options.showcase);
    const bool worldText = options.showcase == sandbox::SandboxShowcase::WorldText;
    const bool skyless = textureStreaming || worldText;
    if (skyless && skyGiven) {
        return Usage();
    }

    const bool showcaseMap =
        demo || skyless || options.showcase == sandbox::SandboxShowcase::Materials;
    if (showcaseMap && !demo && !skyless && !skyGiven) {
        options.sky = sandbox::SandboxSky::Hdri;
    }

    // HDRI 하늘과 레벨도 TestContent 쿠킹 에셋을 쓴다(Renderer 28.10.2절, EngineRuntime 21.5절 —
    // 쇼케이스와 같은 규칙).
    const bool levelMap = !options.levelPath.IsEmpty();
    const bool hdriSky = options.sky == sandbox::SandboxSky::Hdri;
    const char* const contentUser = skyCarrier         ? "--showcase sky-carrier"
                                    : demo             ? "--showcase lighting-room"
                                    : textureStreaming ? "--showcase texture-streaming"
                                    : worldText        ? "--showcase world-text"
                                    : showcaseMap      ? "--showcase materials"
                                    : levelMap         ? "--level"
                                                       : "--sky hdri";
    const char* const contentProject = demo ? "SkyCarrierContent" : "TestContent";
    if (demo) {
        for (const DefaultSetting& added : DemoSettings) {
            bool given = false;
            for (rocks::usize index = 0; index < settingCount; ++index) {
                given |= settingArguments[index].StartsWith(added.prefix,
                                                            rocks::StringComparison::CaseSensitive);
            }

            if (given) {
                continue;
            }

            if (settingCount == MaxSettingArguments) {
                fprintf(stderr, "error: %s could not add %.*s\n", contentUser,
                        static_cast<int>(added.setting.ByteCount()), added.setting.Data());
                return 1;
            }

            // 설정 파일(--config)의 값도 이 Session 층 값이 덮으므로 알린다.
            settingArguments[settingCount++] = added.setting;
            fprintf(stderr,
                    "note: %s uses %.*s (this overrides --config; pass it yourself to choose "
                    "another value)\n",
                    contentUser, static_cast<int>(added.setting.ByteCount()), added.setting.Data());
        }
    }

    if (showcaseMap || hdriSky || levelMap) {
        // 쇼케이스 맵은 미리보기 메시를 두지 않는다(기본 맵 전용 인자).
        if (!engine || (showcaseMap && previewGiven)) {
            return Usage();
        }

        if (demo && !sandbox::TrustSkyCarrierContent()) {
            fprintf(stderr, "error: the content signing trust could not be set up\n");
            return 1;
        }

        bool rootGiven = false;
        for (rocks::usize index = 0; index < settingCount; ++index) {
            rootGiven |= settingArguments[index].StartsWith(CookedRootSetting,
                                                            rocks::StringComparison::CaseSensitive);
        }

        // 소스 모드는 TestContent 쿠킹을 찾지 않는다(소스가 프로젝트에서 쿠킹한다 — 39.3절 3).
        if (!rootGiven && options.editorSourceProject == nullptr) {
            rocks::String root(showcaseAllocator);
            if (!(demo ? sandbox::FindSkyCarrierCook(root) : sandbox::FindTestContentCook(root))) {
                fprintf(stderr,
                        "error: %s needs the %s cook (run "
                        "asset-cook --profile=Windows --project=Programs/Sandbox/%s) "
                        "or --set=asset.cooked_root=<cook>\n",
                        contentUser, contentProject, contentProject);
                return 1;
            }

            if (settingCount == MaxSettingArguments ||
                !showcaseCookedRoot.TryAppend(CookedRootSetting) ||
                !showcaseCookedRoot.TryAppend(root.View())) {
                fprintf(stderr, "error: %s could not add the cooked root setting\n", contentUser);
                return 1;
            }

            settingArguments[settingCount++] = showcaseCookedRoot.View();
            // 설정 파일(--config)의 쿠킹 루트도 이 Session 층 값이 덮으므로 알린다.
            fprintf(stderr,
                    "note: %s uses the %s cook %.*s (it overrides a cooked root from "
                    "--config; pass --set=asset.cooked_root=<cook> to choose another)\n",
                    contentUser, contentProject, static_cast<int>(root.View().ByteCount()),
                    root.View().Data());
        }
    }

    options.arguments = Span<const StringView>(settingArguments, settingCount);
    // 이 데모는 모니터의 해상도를 고른다. 화면 배율이 100 %가 아닌 모니터에서도 OS가 늘린 그림이
    // 아니라 픽셀 그대로 그린다.
    if (demo && options.window) {
        (void)rocks::platform::EnableHighDpiAwareness();
    }

    if (splashSelfTest) {
        return sandbox::RunSplashSelfTest(context.DefaultAllocator());
    }

    if (showcaseSelfTest) {
        return static_cast<int>(sandbox::RunMaterialShowcaseSelfTest());
    }

    if (hudSelfTest) {
        return static_cast<int>(sandbox::RunGameHudSelfTest());
    }

    if (microphone) {
        // 0초는 PCM을 받을 틈이 없으므로 1초로 올린다.
        const rocks::uint64 seconds = !secondsGiven      ? sandbox::DefaultMicrophoneSeconds
                                      : toneSeconds == 0 ? 1
                                                         : toneSeconds;
        return sandbox::RunMicrophoneLoopback(context.DefaultAllocator(), context.Modules(),
                                              static_cast<rocks::uint32>(seconds));
    }

    if (audioTone) {
        return sandbox::RunAudioTone(context.DefaultAllocator(), context.Modules(),
                                     static_cast<rocks::uint32>(toneSeconds));
    }

    if (engineShaders || cookedShaders || textures || shaderReload || rendererPasses) {
        const sandbox::GraphicsSelfTestScope scope =
            engineShaders    ? sandbox::GraphicsSelfTestScope::EngineShaders
            : cookedShaders  ? sandbox::GraphicsSelfTestScope::CookedShaders
            : shaderReload   ? sandbox::GraphicsSelfTestScope::ShaderReload
            : rendererPasses ? sandbox::GraphicsSelfTestScope::Renderer
                             : sandbox::GraphicsSelfTestScope::Textures;
        return sandbox::RunGraphicsSelfTest(context.DefaultAllocator(), context.Modules(), false,
                                            scope);
    }

    return engine ? sandbox::RunEngineHost(context, options)
                  : RunSelfTest(context.DefaultAllocator(), context.Modules(), gpuValidation);
}

// Android APK를 런처에서 띄우면(Intent extra 없음) 창 모드 엔진을
// 돌린다(Docs/Design/AndroidPlatform.ko.md 6절). 액티비티가 끝날 때(onDestroy) 종료 요청 다리로
// 정상 종료한다.
constexpr StringView AndroidDefaultArguments[] = {"--engine", "--window"};

const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription Description{
        .name = sandbox::SandboxProgramName,
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .settings = {.toolLogging = rocks::launch::ToolLogging::Stderr},
        .configure = &Configure,
        .run = &Run,
        .androidDefaultArguments = Span<const StringView>(AndroidDefaultArguments)};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
