# 렌더러(Renderer) 설계 — 41. RS14 설계(viewport 대상)

[목차](README.ko.md)

## 41. RS14 설계(2026-12-13, 개정 352)

에디터 레벨 viewport(Rocks Strata ST9b — Strata 8장 SP-RN1·SP-RN3)의 렌더 쪽 경로다. 편집 World를 화면 밖 렌더 타깃(viewport 크기, 리사이즈 가능)에 그리고, UI는 그 텍스처를 이미지로 그린다. 한 프레임에 viewport 여러 개(같은 World의 여러 viewport, 머티리얼 미리보기 같은 다른 World)를 그린다. 단계마다 구현 전에 세부 절을 덧붙인다.

경로 약어: **UE/** = `Engine/Source`(UE 5.8 로컬 클론).

### 41.1 근거(UE 5.8)

- **viewport는 자기 렌더 타깃을 갖는다.** `FSceneViewport`는 위젯이 직접 그리지 않으면(`ShouldRenderDirectly` 거짓 — 에디터 viewport) 별도 렌더 타깃을 쓴다(`bUseSeparateRenderTarget`, UE/Runtime/Engine/Private/Slate/SceneViewport.cpp:76). 크기가 바뀌면 `ResizeViewport`(같은 파일 :1946)가 타깃을 다시 만든다. 렌더 스레드 쪽 타깃은 `RenderTargetTextureRHI = BufferedFrames[...].RenderTarget`(:2267)이다.
- **Slate는 그 텍스처를 그린다.** `GetViewportRenderTargetTexture`(:1595)가 Slate 텍스처 handle을 주고, viewport 위젯은 이것을 그리기 요소로 합성한다. 장면 렌더러와 UI 렌더러는 텍스처 하나로만 만난다.
- **viewport마다 view family 하나.** `FEditorViewportClient::Draw`가 viewport와 장면(`GetScene()`)으로 `FSceneViewFamilyContext`를 만들고(UE/Editor/UnrealEd/Private/EditorViewportClient.cpp:3714), `BeginRenderingViewFamily`(:4979)로 그 viewport 타깃에 그린다. 미리보기 장면(`FPreviewScene`)은 자기 World·장면을 가진다. 그래서 한 프레임에 viewport 수만큼 view family가 각자 타깃에 그려진다.

### 41.2 Rocks 지금 상태

- **게임 lane.** `RenderSceneConnection::BuildFrame`이 World마다 장면 packet을 만든다. `WorldKind::Editor`도 같다. view는 `RenderSceneViewSource`(`bool (*)(void*, World&, ViewDesc&)`)가 World당 하나만 채운다.
- **렌더 lane.** `RendererLaneScenes::Record`가 packet마다 장면을 그린다. 장면마다 view 여럿을 그릴 수 있다. 표시 대상은 스왑체인(`RendererDisplayTarget`) 하나다. 없으면 view마다 그래프 안 일시 텍스처 `displayColor`에 쓴다.
- **처리기.** 장면과 UI를 한 lane 프레임에 그리는 처리기는 Sandbox `ScreenRenderer`(프로그램 코드)뿐이다. 엔진에는 장면 프레임을 lane에 보내는 공개 경로가 없다. 에디터(`EditorFramework`)는 UI 전용 처리기 `StandaloneUiLaneProcessor`를 쓴다.
- **UI.** UI 렌더 타깃(`UiRenderer::CreateRenderTarget` — `Rgba8Srgb`, `ResizeRenderTarget`은 id를 유지하고 handle만 바꾼다)과 `LaneUiRenderer::HandleOf(id)`가 있다. 형식은 렌더러 표시 형식 `RendererDisplayFormat`(RGBA8 sRGB)과 같다.

### 41.3 Rocks 설계(결정 — 권장안)

- **VT1 view 출력 대상.** `ViewDesc`에 `outputTarget`(`RenderTextureRef` — lane handle slot)을 둔다. 비어 있지 않으면 그 view의 후처리 사슬과 단순 요소 합성(PC9a·PC9b)은 이 텍스처의 출력 사각형(`outputRectMin`·`outputSize`)에 쓴다. 스왑체인과 일시 `displayColor`는 쓰지 않는다.
  - 한 `Record` 안에서 같은 대상에 처음 쓰는 view가 지운다(`outputClear` 색, 기본 검정 불투명). 뒤 view는 이어 쓴다. 같은 대상의 사각형 나누기(분할 viewport)가 된다.
  - 텍스처는 `RendererDisplayFormat`·렌더 타깃 사용이고, 출력 사각형을 덮는 크기여야 한다. 아니면 Log Error와 `InvalidArgument`다(계약 위반 — 조용한 대체 없음).
  - 그래프는 대상을 import해 쓰고, 끝 상태는 셰이더 읽기다(UI가 같은 lane에서 이어 읽는다).
- **VT2 World당 view 목록.** `RenderSceneViewSource`를 `uint32 (*)(void* user, World& world, Span<render::ViewDesc> out)`로 바꾼다. 반환값은 채운 수(≤ `out.Size()`)다. 용량은 `RenderSceneMaxViewsPerWorld`(8 — UE 4분할 + 여유)다. 넘치면 Error다. `ViewId`는 장면 안에서 유일해야 한다(렌더러 기존 규칙).
- **VT3 장면 lane 렌더러.** UI의 `LaneUiRenderer`(게임 lane)·`UiLaneRenderer`(렌더 lane) 짝과 같은 모양으로 Renderer 모듈에 둔다.
  - `render::SceneLaneRenderer`(렌더 lane 객체): `RendererLaneScenes`·`PipelineCache`·`GraphResourcePool`을 갖는다. 처리기가 `OnLaneStart`에서 `Open`, `OnLaneStop`에서 `Close`한다. 장면 프레임 하나를 자기 그래프에 기록·실행하고, 회수 handle을 lane Retire한다.
  - `render::LaneSceneRenderer`(게임 lane 객체): `BeginFrame()`이 lane 프레임 ticket과 arena를 준다. 호출자는 그 arena로 `RenderSceneConnection::BuildFrame`을 부른다. `Submit(frame, packets, removedScenes, settings)`가 장면 프레임 packet(lane 객체 주소 + packet 목록 + 프레임 설정 — subsurface 표본 채널·이방성)을 lane에 보낸다. 실패면 ticket을 버린다. 호출자는 결과로 `Commit(accepted)`한다.
  - 같은 게임 프레임에서 장면 프레임을 UI 프레임보다 먼저 보낸다. lane은 FIFO라 UI가 이번 프레임 장면 결과를 읽는다(지연 0).
- **VT4 UI 쪽.** 새 UI API는 없다. viewport는 UI 렌더 타깃 id를 이미지 brush로 그린다. 렌더 타깃 handle(`HandleOf`)을 view `outputTarget`에 넣는다. 리사이즈는 `ResizeRenderTarget`(id 유지·새 handle)과 view `renderSize`·`bufferSize`를 같은 게임 프레임에 바꾼다. `ViewportSource` 장면 pass 경로는 렌더러를 거치지 않는 장면용으로 그대로 둔다.
- **VT5 미리보기 World.** 다른 World(머티리얼 미리보기 등)는 자기 `RenderSceneSubsystem`으로 같은 연결에 붙어 장면 packet 하나가 된다. 그 view의 `outputTarget`이 자기 UI 렌더 타깃이다. 렌더러는 이미 한 프레임에 장면 여럿을 그린다.

### 41.4 나눔

| 단계 | 내용 | 시험 |
|---|---|---|
| RS14a | VT1: `ViewDesc::outputTarget`·`outputClear`, `RendererGpu`가 대상 import·첫 writer clear·검사 | Sandbox 장면 Z: 한 장면 view 둘이 각자 대상에 쓰고 일반 run `displayColor`와 byte가 같다. 분할: 한 대상의 왼쪽·오른쪽 사각형에 view 둘. 음성: 형식·크기 위반은 Error |
| RS14b | VT2: World당 view 목록 | WorldIntegration 시험: view 둘이 packet에 순서대로 실린다, 0개면 view 없음, 용량 초과 Error |
| RS14c | VT3: `SceneLaneRenderer`·`LaneSceneRenderer` | Sandbox: 렌더 lane(인라인·스레드)으로 장면 프레임을 보내 UI 렌더 타깃에 그린 결과가 RS14a 직접 기록과 같다. 장면 프레임 → UI 프레임 순서에서 UI가 같은 프레임 결과를 읽는다 |

### 41.5 완료 기준

- (a) 형식 넷에서 장면 Z 대조 PASS.
- (b) lane 경로와 직접 경로가 같은 byte.
- (c) Strata가 API(`ViewDesc::outputTarget`, `RenderSceneViewSource` 목록, `LaneSceneRenderer`·`SceneLaneRenderer`)만으로 편집 World viewport를 그린다. EditorViewport 모듈 구현은 Strata ST9b 몫이다.

### 41.6 단계 세부

#### 41.6a RS14a 세부(개정 353)

- **ViewDesc 칸.** `outputTarget`(`RenderTextureRef`), `outputTargetSize`(`IntVec2` — 대상 텍스처 크기), `outputClear`(`LinearColor`, 기본 (0, 0, 0, 1))를 둔다. `RenderView`가 그대로 옮긴다.
  - 장치에는 텍스처 desc 조회가 없다. 그래서 크기는 호출자가 알린다. UI 렌더 타깃이면 `CreateRenderTarget`·`ResizeRenderTarget`에 준 크기다.
  - 형식은 계약이다(`RendererDisplayFormat`). 다르면 장치 검증 계층이 잡는다.
- **검사(`ValidateViewDesc`에 더한다 — CPU 단위 시험).** 대상이 있으면 다음을 모두 만족해야 한다. 아니면 렌더러가 그 view를 버리고 Error를 남긴다(기존 view 계약 위반 경로 — 조용한 대체 없음).
  - 크기 > 0.
  - 출력 사각형(`outputSize`가 (0, 0)이면 `viewRectMin`·`renderSize`)이 [0, 크기] 안.
- **RendererGpu.** 표시 단계에서 대상이 있으면 다음 순서로 그린다.
  - `graph.ImportTexture(handle, "ViewOutputTarget", {finalAccess = SrvGraphics})`로 들인다(그래프 끝에 UI가 읽을 상태). import 쓰기는 culling root라 export가 필요 없다.
  - `post.outputTexture`·단순 요소 합성 대상·`RendererSceneOutput::displayColor`를 그 import로 둔다. `displayed`는 거짓이다(스왑체인 아님).
  - 대상마다 import 한 번: 그래프는 같은 handle의 import를 합치지 않는다. 두 번 들이면 두 import의 끝 상태 전이가 겹쳐 장치 검증 오류가 난다. 그래서 `RendererGpu`가 (렌더러 프레임 번호, 그래프 주소) 쌍마다 (대상 slot, import) 목록을 갖고 재사용한다.
  - 첫 writer 지우기: 목록에 없던 대상을 처음 들인 view가 `clearOutput` + `outputClear` 색으로 지운다. 뒤 view는 Load로 이어 쓴다. 같은 `Record` 안 여러 장면의 view가 같은 대상을 나눠도 한 번만 지운다.
  - 대상과 스왑체인 display를 함께 주면 대상이 우선이다. 그 view는 스왑체인에 쓰지 않는다.
- **시험.**
  - 단위: `ValidateViewOutputTarget` 양성(대상 없음·전체·분할 사각형)과 음성(크기 0·사각형 넘침 — 오른쪽·아래·음수 시작).
  - Sandbox 장면 Z(형식 넷): 장면 X의 상자 장면을 view 아홉으로 그린다.
    - 기준 view 셋(대상 없음): 전체 256², 왼쪽 반, 오른쪽 반(출력 사각형 (128, 0) 128×256).
    - 대상 A에 전체 view 하나: A는 기준 전체 `displayColor`와 byte가 같다.
    - 대상 B에 왼쪽·오른쪽 view: 각 반은 기준 반 view의 같은 사각형과 byte가 같다(한 번만 지움 — 왼쪽 view가 오른쪽을 덮지 않음).
    - 대상 C에 가운데 128² view 하나(`outputClear` 빨강): 사각형 밖은 빨강이고 안은 빨강이 아니다(장면이 그려졌다).
    - 대상 D에 전체 view 하나, D 자신을 읽는 디버그 sprite 하나: sprite는 그리지 않고 D는 기준 전체와 byte가 같다(RenderTargetTexture 5.3절).
    - 대상 E에 전체 view 하나, A를 읽는 디버그 sprite 하나: sprite를 그리므로 기준 전체와 다르다.
- **RS14a 구현 기록(개정 354).**
  - 첫 구현은 view마다 대상을 import했다. 분할 대상 B(view 둘)에서 D3D12 검증 오류가 났다(대조 값은 맞았다). 그래서 대상마다 import 한 번으로 바꿨다(위 항목).
  - 장면 Z는 형식 넷(D3D12·D3D11·GL ES·Vulkan)에서 PASS다: 전체·분할 불일치 0, 지우기 밖 누락 0, 안 빨강 0.

#### 41.6b RS14b 세부(개정 355)

- **공급 함수.** `RenderSceneViewSource = uint32 (*)(void* user, World& world, Span<render::ViewDesc> out) noexcept`다. 반환은 채운 view 수다.
  - 연결은 `RenderSceneMaxViewsPerWorld`(8)칸을 arena에 잡는다. 칸마다 월드 시계 시간(time·realTime·deltaTime — 지금 규칙)을 먼저 채운 뒤 부른다. 공급 함수는 카메라·크기·대상 칸만 채우면 된다.
  - 반환이 칸 수를 넘으면 계약 위반이다. Log Error를 내고 `BuildFrame`이 `InvalidArgument`로 실패한다. 0이면 그 World packet에 view가 없다.
  - packet `views`는 앞에서 반환 수만큼이다(순서 유지).
- **단순 요소 화면 크기 배율.** World 디버그 그리기·시각화의 화면 크기 배율은 첫 view로 정한다(지금 규칙). view마다 다른 배율은 view별 수집이 필요하다. UE 에디터는 viewport마다 요소를 다시 모은다(주의 — 에디터 viewport 여러 개에서 아이콘 크기가 첫 view 기준이다. ST9c와 함께 다시 본다).
- **시험(WorldIntegration).** view 둘이 순서대로 실리고 둘 다 월드 시간을 받는다. 0개면 view 없음. 칸 수 초과면 실패하고 Error. 기존 시간 시험은 새 서명으로 옮긴다.

#### 41.6c RS14c 세부(개정 356)

- **`render::SceneLaneRenderer`(렌더 lane 객체 — Renderer/SceneLaneRenderer.h).**
  - 생성은 `(allocator, RendererDesc, RendererGpuDesc)`다. `RendererLaneScenes`를 갖는다.
  - `Open(context, shaders, projectShaders, slots, hooks)`: 처리기의 `OnLaneStart`에서 부른다. `PipelineCache`·`GraphResourcePool`을 만들고 `RendererLaneScenes::Open`을 한다. 실패하면 그 오류이고 열린 것은 되돌린다.
  - `Close(context)`: `OnLaneStop`에서 부른다. 캐시 → 장면(회수 handle은 lane Retire) → 풀 순서다(Sandbox `ScreenRenderer`와 같다).
  - `Render(context, packet)`: 장면 프레임 함수 본문이다. 자기 그래프(`MakeRenderGraphDesc(context, pool)`)에 `Record`(display 없음 — view 출력 대상만)를 하고 실행한 뒤, 회수 handle을 lane Retire한다. 그래프 실패는 Log Error와 `context.ReportFailure`다. 장면 하나의 Record 실패는 `RendererLaneScenes`처럼 Error를 남기고 나머지를 그린다.
  - 프레임 설정(subsurface 표본 채널·이방성)은 packet에서 받아 `Record` 전에 적용한다.
  - **후처리 사슬 설정(개정 606).** 51장의 렌더러 전역 CVar 아홉(bloom 지역 노출 적용, 처리 해상도, 축소 품질 둘, exposure fusion 둘, 지역 노출 가시화 방식, HDR 가시화 debug type·휘도 배율)도 이 길로 온다. 게임 lane이 `PostChainSettingsFromCVars()`로 `PostChainSettings`를 만들어 `SceneFrameSettings::postChain`(Sandbox는 `ScreenPacket::postChain`)에 싣고, `RendererGpu`는 `Renderer::GetPostChainSettings()`만 본다. 처음 구현은 `RendererGpu::AddScenePasses`가 CVar를 직접 읽어 threaded lane 호스트(에디터)가 첫 프레임에서 Fatal이었다. `SceneLaneSelfTest`는 Inline lane이라 호출 스레드의 snapshot으로 읽혀 드러나지 않았다. 렌더 lane 코드(`RendererGpu`·`RendererLaneScenes`·pass)는 `*Setting()`·`*FromCVars()`를 부르지 않는다.
  - 통계: 그린 프레임 수, 실패 수, 마지막 프레임 출력 view 수.
- **`render::SceneFramePacket`(lane 전송).** 렌더 lane 객체 주소, `Span<const RendererFramePacket>` 장면, `Span<const RenderSceneId>` 제거 장면, `SceneFrameSettings`(표본 채널·이방성)를 담는다. span은 그 lane 프레임 arena 안이다(UI `UiFramePacket`과 같은 규칙).
- **`render::LaneSceneRenderer`(게임 lane 객체).**
  - 생성은 `(RenderLane&, SceneLaneRenderer&)`다. lane 객체는 lane 쪽 짝이고 주소만 packet에 싣는다.
  - `BeginFrame()`은 `Result<SceneFrame>`이다. `SceneFrame`은 lane `FrameTicket`을 갖고(이동 전용), `Arena()`가 그 프레임 arena다. 호출자는 이 arena로 `RenderSceneConnection::BuildFrame`을 부른다.
  - `Submit(SceneFrame&&, scenes, removedScenes, settings)`는 `SubmitFrame`이다. 실패하면 ticket을 버리고 그 오류를 돌려준다. 호출자는 결과로 연결 `Commit(accepted)`를 한다.
  - `Abandon(SceneFrame&&)`도 둔다.
- **시험(Sandbox `SceneLaneSelfTest`, 형식 넷).** Inline 모드 lane에 시험 처리기(엔진 렌더 자원 + `SceneLaneRenderer` — Sandbox `ScreenRenderer` 순서)를 건다.
  - lane은 자기 handle 표를 가진다. 그래서 재료 장면 콘텐츠(다른 표의 메시·머티리얼)를 쓰지 않는다. 대신 기하 없는 안개 장면(하늘 = 안개 색)을 그린다.
  - view 둘(같은 카메라, 각자 대상)을 담은 장면 프레임을 `LaneSceneRenderer`로 두 프레임 보낸다.
  - 직접 경로: lane을 비운 뒤(`Drain`) 같은 장치·lane handle 표로 `RendererGpu`를 직접 돌려 다른 대상 둘에 같은 두 프레임을 그린다. Inline 모드라 장치는 호출 스레드 것이다.
  - 단언: 처리기 통계(그린 프레임 2·실패 0·view 결과 2), 대상이 지우기 색이 아님, lane view 둘이 같음, lane 대상 = 직접 경로 대상(byte), 종료 뒤 남은 handle 0.
- **RS14c 구현 기록(개정 357).**
  - 첫 시험은 직접 경로 루프에서 그래프가 살아 있는 동안 arena를 Reset해 그래프 소멸에서 접근 위반이 났다. 그래프를 블록으로 묶어 Reset 전에 소멸하게 고쳤다(시험 코드 — 렌더러 수정 없음).
  - 형식 넷 PASS: view 둘 같음, lane = 직접. 가운데 픽셀은 D3D12·D3D11·GL ES (160, 174, 185), Vulkan software (160, 174, 184)다(형식 사이 1 차이는 장치 수치 — 같은 형식 안 lane·직접은 byte 동일).
- **RS14 끝.** Strata는 `ViewDesc::outputTarget`·`outputTargetSize`, `RenderSceneViewSource` 목록, `LaneSceneRenderer`·`SceneLaneRenderer`로 편집 World viewport를 그린다(41.5절 (c)는 Strata ST9b 구현으로 확인).
