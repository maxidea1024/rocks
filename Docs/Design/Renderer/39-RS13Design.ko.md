# 렌더러(Renderer) 설계 — 39. RS13 설계(디버그·편집 표시)

[목차](README.ko.md)

## 39. RS13 설계(2026-12-13, 개정 332)

17절 RS13 행(디버그·편집 표시 — 4.2절 결정 CD12·CR23, PC9a·PC9b 11절)의 세부다. 단계마다 구현 전에 세부 절을 덧붙인다.

경로 약어: **UR/** = `Engine/Source/Runtime/Renderer/Private`, **UE/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

### 39.1 근거(UE 5.8)

- **수집.** view마다 단순 요소 수집 셋이 있다: 일반 `SimpleElementCollector`, 편집 `EditorSimpleElementCollector`, 디버그 `DebugSimpleElementCollector`(UR/SceneRendering.h:1398–1405). 수집은 선·두꺼운 선·점·sprite를 깊이 그룹별 `FBatchedElements` 둘(World → `BatchedElements`, Foreground → `TopBatchedElements`)에 쌓는다(UE/Public/SceneManagement.h:1300–1432).
- **수집 경로.** line batch proxy는 디버그 그리기 빌드(`UE_ENABLE_DEBUG_DRAWING` = Shipping·Test가 아니거나 에디터 — UE/Public/EngineDefines.h:15)면 디버그 수집, 아니면 일반 수집에 그린다(UE/Private/Components/LineBatchComponent.cpp:70–75). 에디터 합성 proxy(billboard·arrow·frustum)는 에디터의 게임 아닌 view에서만 편집 수집이다(UE/Private/PrimitiveSceneProxy.cpp:1001–1004). proxy는 모두 동적이라 매 프레임 다시 모은다.
- **일반 수집(모든 빌드).** base pass가 깊이 그룹마다 불투명 단순 요소로 그린다(UR/BasePassRendering.cpp:1211, 1279). Foreground는 깊이를 지우지 않고 먼저 `Always` + 깊이 쓰기, 다시 보통 깊이 시험으로 그린다(:1290–1306). depth prepass에도 두 그룹이 들어간다(UR/DepthRendering.cpp:454–455).
- **합성 자리.** `EPass` 순서는 Tonemap → FXAA → … → EditorPrimitive → DebugPrimitive → … → PrimaryUpscale이다(UR/PostProcess/PostProcessing.cpp:507–550). 합성은 tone map·FXAA 뒤라 표시 색이 그것들의 영향을 받지 않는다.
- **디버그 합성.** 장면 깊이를 출력 해상도로 올린 사본이 쓰인다(TAA·TSR면 시간 upscale). World는 입력 장면 색 위에 `DepthNearOrEqual`, Foreground는 지운 별도 색·깊이에 `Always`로 그린 뒤 합성한다(UR/PostProcess/PostProcessCompositeDebugPrimitives.cpp:49–167).
- **편집 합성.** 깊이 사본(`PopulateDepthPass`)에 World를 `DepthNearOrEqual`로, Foreground를 두 번(`Always`, 깊이 시험) 그린다. 전체 화면 합성이 장면 깊이에 가려진 부분을 dither·어둡게 섞는다(UR/PostProcess/PostProcessCompositeEditorPrimitives.cpp:39–181, 405–491; PostProcessCompositePrimitives.usf:305–310, 478–497). MSAA는 기본 4(`r.MSAA.CompositingSampleCount`)다.
- **sprite.** billboard는 메시 배치가 아니라 `DrawSprite`(masked 사각형)다(UE/Private/Components/BillboardComponent.cpp:185–196). 사각형은 CPU에서 카메라를 보게 만든다(UE/Private/BatchedElements.cpp:1302–1400). 두꺼운 선도 CPU 사각형이다(:974–1030).

### 39.2 Rocks 설계(결정 — 권장안)

- **4.2절 바로잡음 — 인스턴스 종류 대신 프레임 단순 요소.** 4.2절은 "디버그 선 묶음"·"아이콘 sprite" 장면 인스턴스 종류를 두기로 했다. 그러나 UE의 해당 proxy는 모두 동적이라 매 프레임 다시 모으고(39.1절), 장면 상주 표현은 갱신·제거 규칙만 늘린다. 그래서 단순 요소는 `RendererFramePacket`에 프레임마다 싣는 집합(`RenderSimpleElementSet`)이고 장면 상태가 아니다. 지속 선(UE `WorldPersistent`)은 보내는 쪽(World line batcher)이 매 프레임 다시 싣는다.
- **집합.** 집합 하나 = (수집 `Normal`·`Debug`·`Editor`, 깊이 그룹 `World`·`Foreground`, 대상 view — 모든 view 또는 view id 하나, 선·점·sprite 목록)다.
  - 선: 끝점 둘(world cm, double), 색(sRGB 8비트 RGBA — UE `FColor`), 두께(화면 픽셀, 0이면 1픽셀 선 primitive)다.
  - 점: 위치, 색, 크기(화면 픽셀 — 정사각형)다.
  - sprite(RS13c): 위치, 텍스처, UV 사각형, 크기(화면 픽셀), 색, masked 기준값이다.
  - 상한은 렌더러 설정(정점 수)이고, 넘으면 뒤 요소를 그리지 않고 Warning 한 번이다(조용히 자르지 않는다).
- **정점 만들기(CPU, view마다).** 렌더러가 view마다 카메라 상대(translated world) float 정점으로 바꾼다. 1픽셀 선은 `LineList`, 두꺼운 선·점·sprite는 화면 공간에서 펼친 사각형 삼각형이다(UE와 같다 — 깊이는 끝점 깊이를 쓴다). 결과는 그래프 업로드 버퍼다.
- **세 경로.**
  - **일반(모든 빌드, 두 렌더 경로).** 불투명 장면 다음(Forward+ base pass 끝·Deferred 조명 뒤), 투명 앞에 장면 색·장면 깊이로 그린다: World는 깊이 시험·쓰기, Foreground는 `Always` + 깊이 쓰기 다음 보통 깊이 시험(UE 순서). 색은 sRGB → 선형으로 바꿔 장면 색에 쓴다(tone map을 받는다 — UE 일반 경로와 같다).
    - UE와 다른 점(주의만): depth prepass·GBuffer에 넣지 않는다. 단순 요소는 unlit이라 화면 결과가 같다. HZB·velocity·SSAO 입력에서 빠진다.
  - **디버그(PC9b — 디버그 그리기 빌드만).** 디버그 그리기 빌드는 Shipping이 아닌 구성 또는 에디터다(렌더러 컴파일 정의 `ROCKS_RENDER_DEBUG_DRAWING`). FXAA 뒤 출력 해상도 pass다.
    - 깊이 사본 준비: 장면 깊이를 출력 해상도로 최근접 표본 복사한다(render size ≠ 출력 size면 올린다 — TAA 시간 upscale은 하지 않는다, 주의). GLES는 attachment를 표본으로 읽을 수 없어 사본이 필요하다(RS-T23과 같은 까닭).
    - 그리기: World는 사본에 깊이 시험(쓰기 없음), Foreground는 `Always`로 출력 대상에 바로 그린다.
    - 색은 그 대상의 부호화 그대로 쓴다(display sRGB 대상이면 선형 값, LDR 부호화 대상이면 sRGB 값 — 결과 표시 색이 입력 sRGB와 같다).
    - Shipping은 디버그 집합을 일반 경로로 그린다(UE처럼 처리기를 빼지 않는다).
  - **편집(PC9a — 에디터 view만).** `ViewDesc::editorView`가 참인 view만이다(아니면 PC9a가 frame graph에 없다 — 17절 (c)). 디버그와 같이 그리되 Foreground도 장면 깊이로 판정해 가려진 부분을 버리지 않고 어둡게(0.5) dither(2×2)로 그린다(UE 합성 셰이더의 가림 표시 — "foreground primitive that end up behind scene opaque primitives"). World의 가려진 부분은 디버그와 같이 버린다(렌더러 개정 485). PC9a가 PC9b 앞이다(UE 순서).
- **MSAA.** 합성은 표본 1이다(UE 기본 4는 후속 — 주의만). 선 가장자리는 계단이다.
- **빈 경우.** 집합이 없으면 pass를 더하지 않는다(PostChain 마지막 단계가 그대로 display를 쓴다).

### 39.3 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| RS13a | 단순 요소 API(`RenderSimpleElementSet` — 선·점, 수집·깊이 그룹·view), view별 정점 만들기, 일반 경로 pass(두 렌더 경로), 시험 장면 X(가림·Foreground·두께) | — |
| RS13b | PC9b·PC9a 합성(깊이 사본·upscale, 대상 부호화, editorView, `ROCKS_RENDER_DEBUG_DRAWING`), 같은 선 집합의 일반 경로·PC9b 가림 결과 대조, 표시 색 정확성 | RS13a |
| RS13c | sprite(텍스처·masked·UV — 일반·합성 경로) | RS13b |
| RS13d1 | World 디버그 그리기(line batcher 넷 — 일시·지속·Foreground, `DrawDebug*` 함수), 단순 요소 삼각형, WorldIntegration packet 연결 | RS13c |
| RS13d2 | 시각화 컴포넌트(Arrow·Billboard·DrawFrustum — 컴포넌트 카탈로그 CR23, 편집 수집) | RS13d1 |

### 39.4 완료 기준(17절 RS13 행)

- (a) World는 장면 깊이로 가려지고 Foreground는 늘 위다.
- (b) 디버그 그리기 빌드(PC9b)와 Shipping(일반 경로)이 같은 선 집합을 그린다(가림 결과 대조).
- (c) 에디터 view가 아니면 PC9a가 frame graph에 없다.
- (d) 합성 표시 색이 tone map·FXAA 영향을 받지 않는다(입력 sRGB와 출력 같음).
- (e) 형식 넷(D3D12·D3D11·OpenGL ES·Vulkan software)에서 CPU 참조 대조. 선 래스터는 장치마다 끝 픽셀이 다를 수 있어 기준은 선 중심 표본 픽셀과 가림 판정이다(기준 영상 대신 — 결정적 대조).

### 39.5 단계 세부

#### 39.5a RS13a 세부(개정 333)

- **API(RenderData `RenderSimpleElements.h`).**
  - `RenderSimpleElementCollection`(Normal·Debug·Editor), `RenderDepthGroup`(World·Foreground)이다.
  - `RenderSimpleLine{start, end(Vec3d cm), color(uint32 sRGB RGBA8 — r | g << 8 | b << 16 | a << 24), thickness(float 화면 픽셀, 0이면 1픽셀 선)}`, `RenderSimplePoint{position, color, size(화면 픽셀, 1 이상)}`다.
  - `RenderSimpleElementSet{collection, group, view(null이면 모든 view), lines, points}`이고 `RendererFramePacket::simpleElements`(packet arena — 렌더러가 그 프레임 안에 쓴다)다.
  - 검사(그 집합을 거부, Error 한 번): 유한하지 않은 좌표·두께·크기, 음수 두께, 크기 < 1, 모르는 view.
- **정점(Renderer `SimpleElementVertices.h` — CPU, view마다 `Renderer::ApplyFrame` 뒤).**
  - 정점은 clip 좌표 float4 + 색 UByte4Unorm(sRGB 값 그대로)이다. CPU가 view의 `translatedWorldToClip`(jitter 포함 — 장면과 같다)으로 투영한다. 카메라 상대로 먼저 빼서 double로 계산한다. RS13b 합성 수집은 jitter를 뺀 행렬로 투영한다(39.5b절 — 렌더러 개정 484, 인자 `SimpleElementProjection`).
  - 1픽셀 선은 `LineList` 정점 둘이다(clip 좌표 그대로 — 근평면 자르기는 장치가 한다).
  - 두꺼운 선은 먼저 근평면(w > `SimpleElementMinClipW`)으로 자르고, 화면 공간 수직 방향으로 반 두께씩 펼친 사각형(삼각형 둘)이다. 각 꼭짓점 깊이는 그 끝점 clip z/w를 유지한다(UE와 같다).
  - 점은 화면 정사각형(삼각형 둘)이다. w가 하한보다 작으면 그리지 않는다.
  - 결과는 view마다 (수집, 깊이 그룹)별 선 목록·삼각형 목록이다. 정점 수 상한(`RendererDesc::maxSimpleElementVertices`, 기본 1 << 20)을 넘으면 뒤 요소를 빼고 Warning 한 번이다.
  - RS13a는 Normal만 그린다. Debug·Editor 집합은 RS13b 전까지 Normal과 같이 일반 경로로 그린다(Shipping 규칙 — 조용히 버리지 않는다).
- **셰이더.** 엔진 타입 `SimpleElementVertex`·`SimpleElementPixel`(`/Engine/Private/Utility/SimpleElement.rsf` — 정점 입력 축 없음, 속성 구조체 직접: ATTRIBUTE0 float4 clip, ATTRIBUTE1 float4 색). PS는 sRGB → 선형으로 바꿔 장면 색에 쓴다(`SIMPLE_ELEMENT_LINEAR_OUTPUT` 퍼뮤테이션 — RS13b 합성 대상 부호화에도 쓴다). 상수·자원은 없다.
- **pass(일반 경로).** `Renderer.SimpleElements` 그래프 pass 하나를 불투명 장면 다음·투명 앞에 둔다(Forward+는 base pass 뒤, Deferred는 조명·반사 합성 뒤). 장면 색(load)·장면 깊이(load·쓰기)이고, MSAA view는 MSAA 대상(그 표본 수 파이프라인)이다.
  - World 그룹: GreaterEqual(reversed Z) 깊이 시험·쓰기.
  - Foreground 그룹: `Always` + 쓰기로 한 번, 다시 GreaterEqual로 한 번(UE 순서 — 자기 겹침 정렬).
  - 선과 삼각형은 파이프라인이 다르다(topology). 블렌드는 불투명(알파 무시 — UE 일반 경로 OpaqueAndMasked와 같다).
- **시험.**
  - 단위: 정점 만들기(투영 값, 두꺼운 선 폭·근평면 자르기, 점 크기, 상한 Warning, 검사 거부).
  - Sandbox 장면 X(형식 넷, 두 경로): 상자 하나와 선 다섯이다.
    - World 선 셋: 상자 뒤를 지나는 선, 상자 앞 선, 두께 5 선.
    - Foreground 선 하나: 상자를 관통한다.
    - World 점 하나.
  - CPU 참조: 각 선의 표본 매개변수(0.2·0.4·0.6·0.8)마다 투영한 픽셀 중심의 장면 색을 본다. 선이 보여야 하면(선 깊이 ≥ 상자 깊이 또는 Foreground) 선 색(sRGB → 선형, 허용 0.01)이고, 가려지면 선 색이 아니다.
  - 두께 5 선은 선 수직 ±2 픽셀이 선 색, ±4 픽셀은 아니다.
- **구현 기록(개정 334).**
  - `Renderer::BuildSimpleElements`가 `BuildViews` 뒤에 view마다(capture view 제외) 정점을 만든다. 거부할 집합·packet에 없는 view는 Error 한 번, 상한 넘침은 Warning 한 번이다.
  - pass(`UR/RendererSimpleElements.cpp`)는 하늘 뒤·안개 앞이다(UE base pass 단순 요소처럼 안개를 받는다). 정점은 한 버퍼에 그리기 순(World → Foreground Always → Foreground 시험)으로 잇고, Foreground 두 번 그리기는 같은 구간을 쓴다. 셰이더가 없으면(옛 쿠킹) Error 한 번이다.
  - 장면 X CPU 참조의 sRGB 해석은 Core `LinearColor::FromSRGB`(정확 decode)다. 1픽셀 선은 래스터 규칙 차를 덮으려 반경 1 이웃을 본다.
  - 결과: 형식 넷 × 두 경로에서 선 표본 20(보임 17·가림 3) 어긋남 0, 두께·점 크기 맞음.

#### 39.5b RS13b 세부(개정 335)

- **자리 — PostChain 뒤 표시 대상.**
  - Rocks PostChain은 FXAA까지 render 크기이고 마지막 단계(업스케일, 없으면 FXAA·tone map)만 표시 대상의 출력 사각형에 쓴다. 그래서 합성은 PostChain 마지막 pass 뒤에 표시 대상(스왑체인 또는 표시 텍스처, `RGBA8UnormSrgb`)의 출력 사각형에 바로 그린다. 11장 PC9a·PC9b의 "출력 해상도"와 같다.
  - UE는 primary upscale 앞(render 해상도)에서 합성한다. Rocks는 업스케일 뒤라 선이 출력 픽셀로 또렷하다 — 주의만.
  - 표시 대상은 sRGB 형식이라 PS가 선형 값(`SIMPLE_ELEMENT_LINEAR_OUTPUT` 1)을 쓰면 장치가 부호화해 입력 sRGB 색 그대로 표시된다. tone map·FXAA·업스케일을 거치지 않는다(39.4절 (d)).
  - 블렌드는 알파 블렌드다(src α, 1 − src α — RocksStrata 37.14절 4 STD224, 렌더러 개정 481). 합성 PS는 정점 알파(sprite는 1)를 내므로 알파 255 선·삼각형은 불투명일 때와 같고, 알파가 작은 선은 반투명이다(UE PDI `DrawTranslucentLine` — 편집 격자의 거리 흐려짐). 이전에는 불투명이었다(UE 디버그 합성의 직접 그리기와 같은 결과).
- **가림 판정 — PS가 장면 깊이를 읽는다(깊이 attachment 없음).** 표시 대상이 스왑체인이면 그래프가 백버퍼만 붙여 깊이 attachment를 둘 수 없다. 그래서 깊이 사본·깊이 시험 대신 합성 PS(`SimpleElementCompositePixel`)가 장면 깊이(1표본 `SceneDepth` — MSAA는 resolve된 것)를 읽어 조각 깊이와 비교한다.
  - **jitter(렌더러 개정 484 — 사용자 보고 "Lit에서 가만히 있어도 격자가 일렁인다, Unlit은 괜찮다").** 합성은 TAA 뒤라 jitter가 걸러지지 않는다. 그래서 합성 수집 정점은 `translatedWorldToClipNoJitter`로 만든다(`BuildSimpleElementVertices(…, SimpleElementProjection::NoJitter, …)` — UE `CreateCompositePrimitiveView`의 `HackRemoveTemporalAAProjectionJitter`). 장면 안 일반 경로(39.5a절)는 그대로 jitter 행렬이다(TAA가 함께 거른다). 장면 깊이는 jitter가 든 채이므로 PS가 jitter만큼 옮긴 자리에서 읽는다(아래). 이전(개정 335–481)에는 합성 선도 jitter 행렬이라 멈춘 카메라에서 선이 프레임마다 서브픽셀 흔들렸고, 최근접 깊이를 여유 없이 비교해 바닥과 같은 높이의 격자 선이 프레임마다 가림 dither와 보임을 오갔다. Unlit은 후처리가 꺼져 TAA가 없어 괜찮았다.
  - 출력 픽셀 → render 픽셀: 출력 픽셀 중심을 render 연속 좌표 `viewRectMin + (SV_Position.xy − outputRectMin) × renderSize / outputSize + jitter`로 옮겨 장면 깊이를 겹선형(texel 넷 `Load` — 표본기 없음, render 사각형 안으로 자름)으로 읽는다. jitter는 TAA일 때 `temporalJitter`(render 픽셀), 아니면 0이다. 부호는 Rocks TAA 투영(`ApplyTemporalJitter` — 장면이 +jitter 픽셀 옮겨짐)과 UE `MainTemporalUpsampleDepthPS`의 `PPCo`와 같다. 겹선형은 UE 합성의 "de-jitter 겹선형 표본"이다(평면 깊이가 흔들리지 않는다 — 실루엣은 그대로, UE 주석과 같다). TAA 시간 upscale(UE `TemporalUpsampleDepth`)은 하지 않는다 — 주의.
  - World: 보임 정도 `saturate(1 − (장면 깊이 − 조각 깊이) / 0.00005)`(reversed Z — UE `ComputeDepthMask`의 `DeviceDepthFade`)가 0.5 이상이면 보인다. 같은 깊이의 선(바닥 위 격자)은 보인다. 아니면 discard다(PC9a·PC9b 모두 — UE는 깊이 사본에 World를 `DepthNearOrEqual`로 그려 가려진 조각이 남지 않는다). Foreground는 PC9b에서 판정하지 않고, PC9a에서 같은 식으로 판정해 가려지면 가림 표시(아래)다(렌더러 개정 485 — 이전 개정 335–484는 PC9a가 가려진 World를 dither하고 Foreground를 판정하지 않아, 에디터에서 격자가 놓은 Cube를 뚫고 점무늬로 비쳤다. 2026-12-19 Rocks Strata 화면 확인). UE는 보임 정도로 밝기·dither를 섞는다 — Rocks는 0.5에서 나눈다(주의만).
  - 상수는 그리기마다 root constant(`SimpleElementCompositeConstants` 64 byte — 출력·render 사각형, 깊이 판정·가림 표시 여부, 장면 깊이 jitter)다.
  - UE와 다른 점(주의만): 선끼리 깊이 쓰기가 없어 겹친 선의 앞뒤는 그리기 순서다(UE 디버그 합성도 World 선은 깊이를 쓰지 않는다).
- **정점.** 합성 수집(Debug·Editor)은 출력 크기 기준으로 만든다(두께·점 크기가 출력 픽셀). Normal은 render 크기 그대로다. `BuildSimpleElementVertices`가 픽셀 크기와 수집 mask를 받는다.
- **PC9b(디버그 그리기 빌드).**
  - `ROCKS_RENDER_DEBUG_DRAWING` = `!ROCKS_BUILD_RELEASE || ROCKS_WITH_EDITOR`(Core `Base/Compiler.h` 구성 매크로 — UE `UE_ENABLE_DEBUG_DRAWING`과 같은 식)이다.
  - 1이면 Debug 수집을 PC9b로 그린다: World는 장면 깊이 판정, Foreground는 판정 없음.
  - 0이면 Debug 수집은 Normal과 같이 일반 경로다(UE Shipping과 같다 — 39.2절).
- **PC9a(에디터 view).** `ViewDesc::editorView`가 참이면 Editor 수집을 PC9b와 같이 그리되, Foreground도 장면 깊이로 판정한다(렌더러 개정 485).
  - 보이는 조각은 원래 색이다.
  - 가려진 World 조각은 버린다. 가려진 Foreground 조각은 색 × 0.5(선형)이고 2×2 체커의 한 칸 걸러 discard한다. UE 합성 셰이더의 가림 dither와 같은 뜻이다.
  - 상수 `flags.x`는 깊이 판정(World 늘, Foreground는 PC9a만), `flags.y`는 가려진 조각을 dither할지(PC9a Foreground만 — 아니면 discard)다.
  - `editorView`가 거짓이면 Editor 수집은 그리지 않고 PC9a pass가 frame graph에 없다(39.4절 (c)). UE도 게임 view에서 편집 primitive를 합성하지 않는다.
  - 순서: PC9a → PC9b(UE 순서).
- **셰이더.** 합성 PS `SimpleElementCompositePixel`(퍼뮤테이션 없음 — 깊이 판정·가림 표시는 상수, 출력은 선형)이고 VS는 RS13a `SimpleElementVertex`다.
- **진단.** `RendererGpu::LastFrameEditorCompositePasses()`·`LastFrameDebugCompositePasses()`(마지막 장면 기록의 PC9a·PC9b pass 수 — 시험용)다.
- **시험(장면 X 확장, 형식 넷).**
  - (b) 같은 선 집합을 Debug 수집으로 그린 run: 표시 대상 readback에서 선 표본의 보임·가림 판정이 Normal run의 장면 색 판정과 같다.
  - (d) Debug run의 보이는 선 픽셀이 입력 sRGB 바이트와 같다(채널 ±1). Normal run의 같은 선 픽셀은 tone map을 받아 절반 이상 다르다(tone map이 거의 항등인 색은 같을 수 있다 — D3D12 17개 중 15개).
  - (c) 에디터 아닌 view는 PC9a pass 0, `editorView` view는 1 이상이다.
  - PC9a 가림 dither: Editor run에서 상자 뒤 Foreground 선 표본 주변 2×2에 어두운 선 색(선형 × 0.5 → 다시 sRGB, ±2)과 상자 색이 섞이고, 가려진 World 선 표본은 그려지지 않는다(렌더러 개정 485).
- **구현 기록(개정 336).**
  - `ROCKS_RENDER_DEBUG_DRAWING`은 `Renderer/SimpleElementVertices.h` 매크로다. `Renderer::BuildSimpleElements`가 일반 수집(render 크기)과 합성 수집(출력 크기)을 따로 만들고, `BuildSimpleElementVertices`는 픽셀 크기·수집 mask를 받아 붙인다.
  - 합성은 `AddPostChainPasses` 바로 뒤 `AddSimpleElementComposite`(UR/RendererSimpleElements.cpp — pass 이름 `Renderer.CompositeEditorPrimitives`·`Renderer.CompositeDebugPrimitives`)다. World·Foreground 선·삼각형을 그리기마다 root constant로 그린다.
  - FXC는 부호 있는 정수 나눗셈 경고(X3556)를 -WX로 막아, 출력 → render 픽셀 대응을 uint로 나눈다(출력 사각형 안은 음수 없음).
  - 결과: 형식 넷 × 두 경로에서 디버그·편집 합성 보이는 표본 17 모두 입력 sRGB 그대로, 가림 판정 어긋남 0, 편집 가림 dither 3, PC9a·PC9b pass 2(view 둘), 게임 view 편집 pass 0. 일반 경로는 tone map으로 15–16개가 달랐다.

#### 39.5c RS13c 세부(개정 337)

- **API.** `RenderSimpleSprite`는 다음을 담는다(UE `FPrimitiveDrawInterface::DrawSprite` — `SE_BLEND_Masked`, `OpacityMaskRefVal`).
  - 위치(world cm)와 텍스처(`RenderTextureRef` — 렌더 lane handle)다.
  - UV 사각형(u0·v0·u1·v1)과 화면 크기(가로·세로 픽셀, 1 이상)다.
  - 색(sRGB RGBA8 — 텍스처에 곱함)과 masked 기준값([0, 1], 기본 0.5 — 텍스처 알파 × 색 알파가 그보다 작으면 버림)이다.
  - `RenderSimpleElementSet::sprites`에 담고, 깊이 그룹·수집 규칙은 선과 같다.
  - 검사(그 집합 거부, Error 한 번): null 텍스처, 유한하지 않은 값, 크기 < 1, 기준값이 [0, 1] 밖.
- **정점.** 모든 단순 요소 정점에 texcoord float4(u, v, masked 기준, 0)를 더한다(stride 36 — 선·점은 0). sprite는 화면 사각형(삼각형 둘, 점과 같은 펼침)이다.
  - 수집·깊이 그룹 묶음마다 sprite 정점 목록과 텍스처 run(같은 텍스처가 이어진 구간 — 넣은 순서 그대로, 정렬하지 않는다)을 둔다.
- **셰이더.** 일반 PS·합성 PS에 Bool 차원 `SIMPLE_ELEMENT_TEXTURED`를 더한다.
  - 참이면 `SimpleElementTexture`를 linear clamp 샘플러(`SimpleElementTextureSampler` — 그리기에서 `SetSampler`)로 읽는다.
  - 값은 텍스처 × 색(색은 sRGB → 선형, 텍스처는 그 형식대로 — sRGB 텍스처는 장치가 선형으로 읽는다)이다.
  - 알파가 기준보다 작으면 discard한다. 출력 알파는 1(불투명)이다.
- **그리기.** 선·삼각형 다음에 텍스처 run마다 그리기 하나(텍스처 import·묶기)다. 텍스처가 아직 Ready가 아니면 그 run을 이번 프레임 그리지 않는다(메시·머티리얼 대기와 같다). 실패한 텍스처는 Warning 한 번이다.
- **시험(장면 X 확장, 형식 넷).**
  - 4×4 시험 텍스처(왼쪽 반 알파 1 흰색, 오른쪽 반 알파 0)를 장면에 올리고, 상자 앞에 sprite 하나(32×32 픽셀, 색 파랑, 기준 0.5)를 일반·디버그 합성 둘로 그린다.
  - 왼쪽 반 안쪽 픽셀은 파랑(일반은 장면 색 선형, 합성은 표시 sRGB)이다. 오른쪽 반 안쪽 픽셀은 버려져 상자 색이다.
- **구현 기록(개정 338).**
  - 셰이더 묶음 규칙상 샘플러 이름은 텍스처 이름 + `Sampler`라 `SimpleElementTextureSampler`다. 정점 속성은 location 0 clip, 1 색, 2 texcoord(offset 32·16 — stride 36)다.
  - 퍼뮤테이션: 일반 PS는 bit 0 `SIMPLE_ELEMENT_LINEAR_OUTPUT`·bit 1 `SIMPLE_ELEMENT_TEXTURED`(넷), 합성 PS는 `SIMPLE_ELEMENT_TEXTURED`(둘)다. 엔진 조합은 단순 요소 4 → 7이다.
  - 텍스처 해석은 `SimpleElementTextureSource`(장치·handle 표·장면 pass의 import 목록·실패 보고 목록)다. Pending은 그 run을 건너뛰고, Failed·Retired·모르는 handle은 텍스처마다 Warning 한 번이다. 합성에서 모든 sprite run이 건너뛰어 그리기가 없으면 pass가 없다.
  - 장면 X sprite는 (300, 0, −48)이다(상자 앞면 아래쪽 — 선 표본과 겹치지 않는다). 표본은 sprite 가운데에서 가로 ±8·세로 12 픽셀 위, 버려진 쪽의 비교 기준은 같은 줄 sprite 밖 22 픽셀(상자 앞면)이다. EditorOnGameView는 sprite가 없어야 한다.
  - 결과(형식 넷): 두 경로 모두 불투명 반·masked 반 ok, Debug·Editor 합성 sprite ok, 게임 view sprite 없음.

#### 39.5c2 RS13c2 sprite 크기 바로잡음(개정 341)

- **근거.** UE `DrawSprite`의 SizeX·SizeY는 화면 픽셀이 아니라 world 반 크기다: 사각형은 위치 ± 카메라 오른쪽 × SizeX ± 카메라 위 × SizeY(카메라 축은 clip → world로 바꾼 (1, 0, 0)·(0, 1, 0)의 단위 벡터)이다(UE/Private/BatchedElements.cpp:916–917, 1364–1378). billboard는 그 크기를 `Scale × UL`(텍스처 픽셀)로 주고, 화면 크기 배율은 컴포넌트 몫이다(UE/Private/Components/BillboardComponent.cpp:128–150).
- **바로잡음.** 39.5c절의 "화면 크기(가로·세로 픽셀)"는 틀렸다. `RenderSimpleSprite`는 `sizeX`·`sizeY`(world 반 크기 cm, 0보다 큼 — UE와 같은 이름)를 갖고 `width`·`height`를 뺀다(하위호환 없음).
- **정점.** 카메라 축은 view의 `clipToTranslatedWorld`로 (1, 0, 0)·(0, 1, 0)을 방향 변환한 단위 벡터다. 네 꼭짓점은 실제 3D 점이라 clip 좌표를 그대로 쓴다(근평면은 장치 clip — 화면 펼침 사각형과 달리 CPU 자르기가 없다). 위(카메라 위)가 v0다.
- **시험.** 단위 시험은 항등 view에서 반 크기 0.1이 NDC ±0.1인지 본다. 장면 X sprite는 반 크기 25 cm(x 300 — 거리 200 cm, 90° 시야 256 픽셀에서 32 × 32 픽셀)로 같은 표본을 쓴다.

#### 39.5c3 sprite 색 배율(개정 721, Strata 요청)

- **근거.** UE `DrawSprite`는 색을 `FLinearColor`로 받아 1보다 큰 값도 그대로 텍스처에 곱한다. billboard의 선택 색이 그렇다: 흰색 + 선택 색 × 세기 × 10(UE/Private/Components/BillboardComponent.cpp의 `ColorToUse`). 8비트 sRGB 색만으로는 이 밝기를 낼 수 없다.
- **API.** `RenderSimpleSprite::colorScale`(기본 1, 0 이상)은 선형으로 바꾼 색에 곱하는 배율이다. 보내는 쪽은 선형 색을 가장 큰 성분으로 나눈 값을 `color`에, 그 성분을 `colorScale`에 준다. 음수나 유한하지 않은 값이 있는 집합은 거부한다.
- **범위.** 알파와 masked 판정에는 곱하지 않는다. hit proxy 그림도 쓰지 않는다. 값은 정점 texcoord의 네 번째 성분으로 가므로 정점 크기(36 byte)는 그대로다. 일반 PS와 합성 PS가 같은 식을 쓴다.
- **표시.** 합성은 표시 대상에 바로 그리므로 SDR에서는 1에서 잘린다(UE와 같다).

#### 39.5d RS13d 세부(개정 339)

RS13d는 둘로 나눈다: **RS13d1** World 디버그 그리기(line batcher·`DebugDraw` 함수·packet 연결), **RS13d2** 시각화 컴포넌트(`ArrowComponent`·`BillboardComponent`·`DrawFrustumComponent` — 편집 수집).

**근거(UE 5.8).**

- `UWorld`는 line batcher 넷을 갖는다: `World`·`WorldPersistent`·`Foreground`·`ForegroundPersistent`(UE/Classes/Engine/World.h:1011–1023, 1171). 각각 `ULineBatchComponent`(선·점·메시 목록, 항목마다 남은 수명·깊이 그룹·batch id — UE/Classes/Components/LineBatchComponent.h:15–216)다.
- `DrawDebug*`(UE/Public/DrawDebugHelpers.h)는 `ENABLE_DRAW_DEBUG`(= `UE_ENABLE_DEBUG_DRAWING`)가 아니면 빈 inline이다. 고르는 규칙(UE/Private/DrawDebugHelpers.cpp:125–145): 지속(`bPersistentLines`)이거나 수명 > 0이면 Persistent batcher, 아니면 일시 batcher이고, 깊이 그룹이 Foreground면 Foreground 쪽이다. 수명은 지속이면 −1(영구), 아니면 수명 > 0이면 그 값, 아니면 batcher 기본(1초)이다. 전용 서버는 그리지 않는다(클라이언트로 보낸다).
- 일시 batcher(`World`·`Foreground`)는 view를 그린 뒤 지운다(UE/Private/GameViewportClient.cpp:2105–2107). 지속 batcher는 tick마다 수명 > 0 항목의 수명을 줄여 0 이하면 뺀다(UE/Private/Components/LineBatchComponent.cpp:613–660). `FlushPersistentDebugLines`가 지속 batcher 둘을 비운다(UE/Private/World.cpp:5749–5750). `ClearBatch(id)`는 그 batch id 항목만 뺀다.
- proxy는 디버그 그리기 빌드면 디버그 수집, 아니면 일반 수집에 선(`DrawTranslucentLine`)·점을 그리고, 메시는 `DebugMeshMaterial` 색 프록시로 메시 배치를 만든다(UE/Private/Components/LineBatchComponent.cpp:60–110).

**RS13d1 결정.**

- **매크로.** `ROCKS_RENDER_DEBUG_DRAWING`을 Core `Base/Compiler.h`의 `ROCKS_DEBUG_DRAWING`(= `!ROCKS_BUILD_RELEASE || ROCKS_WITH_EDITOR` — UE `UE_ENABLE_DEBUG_DRAWING`)으로 옮긴다. Renderer·World·Sandbox가 같은 매크로를 쓴다(이름 바꿈, 하위호환 없음).
- **자리.** line batcher와 `DebugDraw` 함수는 World 모듈(`World/Debug/`)이다. 렌더 형식(RenderData)을 모른다. WorldIntegration의 `RenderSceneSubsystem`이 packet을 만들 때 단순 요소 집합으로 바꾼다(UE proxy 짝).
- **`LineBatcher`(UE `ULineBatchComponent` 대응 — 컴포넌트가 아니라 World 서브시스템이 갖는 객체).**
  - 항목: 선(시작·끝 world cm, 색 sRGB RGBA8, 두께 픽셀, 남은 수명, batch id), 점(위치, 색, 크기, 남은 수명, batch id), 메시(world 정점·삼각형 index, 색, 남은 수명, batch id).
  - 기본 수명 1초(`LineBatcherDefaultLifeTime`)다. 남은 수명 ≤ 0은 "시간으로 빼지 않음"(일시 batcher의 매 프레임 비움, 지속 −1 영구)이다.
  - `DrawLine`·`DrawLines`·`DrawPoint`·`DrawMesh`, 도형(`DrawBox`·`DrawSolidBox`·`DrawDirectionalArrow`·`DrawCircle`·`DrawSphere`·`DrawSolidSphere`(정이십면체)·`DrawCone`·`DrawCapsule`), `Flush`, `ClearBatch(id)`, `Tick(seconds)`(수명 줄임 — 0 이하가 된 항목 제거, 순서 유지).
  - 상한은 batcher마다 선·점·메시 정점 수(`LineBatcherMax*`)이고, 넘으면 그 항목을 넣지 않고 Warning 한 번이다(조용히 자르지 않는다).
- **`LineBatchSubsystem`(World 서브시스템).** batcher 넷(`LineBatcherType` World·WorldPersistent·Foreground·ForegroundPersistent)을 갖는다. `IsTickable`·`TickWhenPaused` 참이다. 미리보기 World에도 만든다(2027-01-01, UE `UWorld::UpdateWorldComponents`와 같다). 스켈레톤 섬네일이 뼈를 이것으로 그린다.
  - 일시 batcher 둘의 항목은 그린 World 프레임 번호(`GameClock::FrameIndex`)를 단다. `OnTick`(LateUpdate 시작)이 지금 프레임보다 앞 프레임 항목을 뺀다 — 한 프레임에 그린 선은 그 프레임 끝 packet에 한 번 실린다(UE는 view를 그린 뒤 비운다 — 결과가 같다). 렌더 장면·연결 준비와 무관하다(연결이 없어도 쌓이지 않는다).
  - 지속 batcher 둘은 pause가 아닐 때만 `OnTick`의 게임 delta로 수명을 줄인다(UE line batch 컴포넌트는 pause 중 tick하지 않는다). 편집 World에서도 `UpdateEditorFrame`마다 돈다(엔진 런타임 16장 `TickInEditor` — UE `ULineBatchComponent`는 `bTickInEditor`다).
  - `FlushPersistent`는 지속 둘을 비운다. `Batcher(type)`이 batcher를 준다(UE `GetLineBatcher`).
- **`DebugDraw` 함수(UE `DrawDebug*` 대응).** `World/Debug/DebugDraw.h` 자유 함수다: `DrawDebugLine`·`DrawDebugPoint`·`DrawDebugDirectionalArrow`·`DrawDebugBox`(축·회전)·`DrawDebugCoordinateSystem`·`DrawDebugCrosshairs`·`DrawDebugCircle`·`DrawDebugCircleArc`·`DrawDebugSphere`·`DrawDebugCylinder`·`DrawDebugCone`·`DrawDebugCapsule`·`DrawDebugFrustum`·`DrawDebugCamera`·`DrawDebugSolidBox`·`DrawDebugMesh`·`DrawDebugSolidPlane`·`FlushPersistentDebugLines`.
  - 인자 순서·기본값은 UE와 같다(`persistent = false`, `lifeTime = -1`, `depthGroup = World`, `thickness = 0`). batcher 고르기·수명은 UE 규칙 그대로다.
  - `ROCKS_DEBUG_DRAWING`이 0이면 빈 inline이다(UE와 같다). World에 `LineBatchSubsystem`이 없으면 무동작이다.
  - 문자열(`DrawDebugString`)은 [엔진 런타임 45장](../EngineRuntime/45-DebugText.ko.md)이다. canvas·float history·spline은 뒤다. 전용 서버의 클라이언트 전달은 네트워크 단계다(지금은 그리기만 — 전용 서버 World에는 렌더 장면이 없어 결과가 같다).
- **packet 연결.** `RenderSceneSubsystem::BuildChanges`가 batcher 넷을 단순 요소 집합(수집: `ROCKS_DEBUG_DRAWING`이면 Debug, 아니면 Normal — UE proxy 규칙, 깊이 그룹: batcher 쪽, view: 모든 view)으로 arena에 복사해 packet `simpleElements`에 싣는다. 비었으면 싣지 않는다. 메시는 새 단순 요소 `RenderSimpleTriangle`(world 꼭짓점 셋·색)로 싣는다.
  - UE와 다른 점(주의만): UE 메시는 `DebugMeshMaterial` 메시 배치라 디버그 빌드에서도 장면에 그린다. Rocks는 같은 수집의 unlit 삼각형이다(디버그 빌드면 PC9b 합성 — 결과는 tone map을 받지 않는다).
  - 단순 요소 삼각형은 일반·합성 경로에서 기존 삼각형 목록(두꺼운 선·점)과 같은 그리기에 든다(정점 = clip 좌표, 근평면 자르기는 삼각형 단위 — 꼭짓점 중 하나라도 근평면 뒤면 그 삼각형을 다각형으로 잘라 붙인다).
- **시험.**
  - World 단위: batcher 고르기(지속·수명·Foreground 네 조합), 수명 감소·제거, `Flush`·`ClearBatch`, 상한 Warning, `ROCKS_DEBUG_DRAWING` 0 빌드의 빈 함수(컴파일만), 도형 선 수(상자 12, 원 n, 구 …)와 꼭짓점 위치.
  - Renderer 단위: 삼각형 정점(근평면 자르기 — 꼭짓점 하나·둘 뒤).
  - WorldIntegration: World에 그린 선·점·메시가 그 프레임 packet의 집합(수집·깊이 그룹)이 되고, 일시 batcher는 다음 packet에 없으며 지속은 수명 동안 있다.
  - Sandbox 장면 X: 삼각형 하나(World 집합 — 상자 앞 일부·뒤 일부)의 가림을 CPU 참조와 대조(형식 넷).

**RS13d1 구현 기록(개정 340).**

- **일시 batcher 비우기(바로잡음).** 렌더 장면이 packet에 복사한 직후 비운다(`LineBatchSubsystem::FlushTransient` — UE가 view를 그린 뒤 비우는 것과 같다). 그래서 World tick 밖(호스트가 tick 뒤)에 그린 선도 다음 packet에 한 번 실린다. 렌더 장면이 가져가지 않으면(연결 없음·준비 전) `OnTick`이 그린 프레임 + `LineBatcherTransientKeepFrames`(1)보다 앞 항목을 뺀다. 39.5d절의 "OnTick이 지난 프레임 항목을 뺀다"는 tick 뒤에 그린 선을 잃어 이렇게 바꿨다.
- **공급자(2026-12-24, Navigation 9.3절 NV8a).** `DebugDrawSource`를 `LineBatchSubsystem`에 등록하면, 렌더 장면이 batcher를 읽기 직전에 첫 view의 카메라 위치로 부른다. 그린 항목은 별도 batcher에 담겨 그 packet에만 실린다. 카메라 거리로 거르는 표시가 쓴다. World가 멈춰 있어도 불린다.
- **`ROCKS_DEBUG_DRAWING` 0.** `DrawDebug*`는 함수로 남고 batcher를 고르지 않아 아무것도 넣지 않는다(UE의 빈 inline과 달리 호출 비용은 남는다 — 주의).
- **상한 Warning.** batcher마다 한 번이다(`Flush`가 표지를 풀지 않는다 — 일시 batcher는 프레임마다 비워 반복 경고가 된다).
- **공용 수학.** UE `FVector::FindBestAxisVectors`를 Core `math::FindBestAxisVectors`(VectorUtility.h)로 더했다. UE `RotateAngleAxis`는 축-각 quaternion 회전(같은 회전, 반올림 차이)이다.
- **메시.** `DrawMesh`는 셋으로 나누어지지 않는 index 수·범위 밖 index를 Error 뒤 넣지 않는다(UE는 검사하지 않는다). 메시는 삼각형으로 펼쳐 저장한다.
- **삼각형 정점.** 근평면(w 하한)으로 자른 다각형(꼭짓점 3·4)을 부채꼴 삼각형으로 붙인다(뒤 꼭짓점 하나면 삼각형 둘, 둘이면 하나, 셋이면 없음).
- **호스트.** Sandbox `SandboxGame`이 World Subsystem 목록에 `LineBatchSubsystem`을 넣는다. WorldIntegration 시험 rig도 넣는다.
- **시험.** World `LineBatcher_BoxAndShapesMatchUe`·`LineBatcher_LifetimeBatchesAndFrames`·`DebugDraw_ChoosesBatchersAndExpires`, WorldIntegration `WorldIntegration_RenderSceneSendsDebugDraw`, Renderer `Renderer_SimpleElementTrianglesClipNearPlane`. 장면 X 삼각형(꼭짓점 (320, 0, 15)·(440, ∓70, 40) — 편집 합성의 가려진 빨간 선 표본을 덮지 않게 세로 +9..+15 픽셀)은 상자 앞 표본(무게 0.85)이 삼각형 색, 상자 안 표본(무게 0.2)은 아니다(일반·Debug·Editor, 게임 view는 없음).
- **결과.** D3D12에서 두 경로 삼각형 앞·가림 ok, Debug·Editor 합성 triangle ok(편집 dither 3 유지), 게임 view 없음. 셰이더·backend 변경이 없어 다른 형식은 RS13c 결과(같은 파이프라인)로 갈음한다.

#### 39.5e RS13d2 세부(개정 342)

RS13d2는 둘이다: **RS13d2a** 틀(렌더 장면의 시각화 컴포넌트 목록·수집 고르기·화면 크기 배율)과 `ArrowComponent`·`DrawFrustumComponent`, **RS13d2b** `BillboardComponent`(텍스처 sprite).

**근거(UE 5.8).**

- 세 컴포넌트는 `UPrimitiveComponent`이고 proxy가 동적(매 프레임 다시 모음)이다. 기본 `bHiddenInGame = true`, `bUseEditorCompositing = true`, 충돌 없음이다(UE/Private/Components/ArrowComponent.cpp:231–240, DrawFrustumComponent.cpp:145–158, BillboardComponent.cpp:279–292).
- 편집 합성은 `UseEditorCompositing(View)` = 에디터 && `bUseEditorCompositing` && 게임 view가 아님이다. 그때 편집 수집(PC9a)이고, 아니면 장면 pass다.
- **Arrow.** 기본 색 (255, 0, 0), `ArrowSize` 1, `ArrowLength` 80, `bIsScreenSizeScaled` 거짓, `ScreenSize` 0.0025다. 메시(색 프록시 `ArrowMaterial`): 머리 원뿔 `BuildConeVerts(20°, 20°, −HeadLength, TotalLength, 32)`, 몸통 원기둥 `BuildCylinderVerts(ShaftCenter, (0,0,1), (0,1,0), (1,0,0), ShaftRadius, ShaftLength / 2, 16)`이다. 길이는 DefaultLength = ArrowSize × 80, TotalLength = ArrowSize × ArrowLength, HeadLength = DefaultLength × 0.2, ShaftRadius = DefaultLength × 0.03, ShaftLength = TotalLength − HeadLength / 2다(ArrowComponent.cpp:20–23, 62–74; PrimitiveDrawingUtils.cpp:385–470, 576–660).
- **화면 크기 배율**(Arrow·Billboard, 원근 view만): ZoomFactor = min(투영 [0][0], [1][1]), Radius = |W(원점의 clip w)| × ScreenSize / ZoomFactor, Radius < 1이면 크기 × Radius다(ArrowComponent.cpp:122–136, BillboardComponent.cpp:131–145).
- **DrawFrustum.** 기본 색 (255, 0, 255), 각 90°, 종횡비 1.333333, 시작 100, 끝 1000이다. 각 > 0이면 근·원 사각형 반폭 = 거리 × tan(각/2), 반높이 = 반폭/종횡비, 각 ≤ 0이면 직교(폭 = 각이 0이면 1000, 아니면 −각)이다. 모서리 12개 선(컴포넌트 변환)이다(DrawFrustumComponent.cpp:50–118). `bFrustumEnabled`가 거짓이면 그리지 않는다.
- **Billboard.** `Sprite` 텍스처(UE 기본은 에디터 자원 S_Actor), `U`·`UL`·`V`·`VL`(텍셀, UL·VL 0이면 텍스처 크기), `OpacityMaskRefVal` 0.5, `bIsScreenSizeScaled` 거짓, `ScreenSize` 0.0025, 절대 scale이다. world 반 크기 = 최대 축 scale × 0.25 × UL(VL)이다(Actor SpriteScale 1). 색은 흰색(선택·hover 색은 에디터 몫)이다(BillboardComponent.cpp:60–110, 111–195).

**결정.**

- **자리.** 세 컴포넌트는 WorldIntegration `Components/`다(Billboard는 텍스처 에셋, 렌더 연결이 필요하다). 생성자 기본값은 UE와 같다(`InitializeHiddenInGame(true)` — SceneComponent 생성자 기본값 함수).
- **렌더 장면 목록.** 컴포넌트는 Render 상태(Create/DestroySystemState(Render))에서 `RenderSceneSubsystem::AddVisualizer(handle, kind)`·`RemoveVisualizer(id)`를 부른다. kind는 Arrow·DrawFrustum·Billboard다. 렌더 장면은 `BuildSimpleElements`에서 그 목록의 보이는(`IsVisible` — 게임·Tryout World면 hiddenInGame 제외) 컴포넌트마다 단순 요소를 만든다(매 프레임 — UE 동적 proxy).
- **수집.** World 종류가 Game·Tryout이면 Normal(장면 pass), 그 밖(Editor·Preview)이면 Editor(PC9a — 호스트가 그 view를 `editorView`로 둔다)다. 컴포넌트마다 깊이 그룹 World다. (UE `bUseEditorCompositing` 거짓인 컴포넌트는 없다 — 세 컴포넌트 기본값만 지원, 주의.)
- **view.** 화면 크기 배율은 그 World view(연결의 view 공급 — `ViewDesc` 카메라 위치·회전·수평 시야·render 크기)로 계산한다. 그래서 `BuildSimpleElements`는 view를 받는다(view 없으면 배율 1). 직교 view는 배율이 없다.
- **Arrow 메시.** UE 식으로 원뿔(삼각형 32)과 원기둥(뚜껑 15 × 2 + 옆 32)을 local에 만들고 컴포넌트 변환(화면 크기 배율이면 원점 기준 scale 뒤)으로 옮긴 `RenderSimpleTriangle`이다(unlit 불투명 — UE ArrowMaterial 색 프록시). `bLightAttachment`·`EditorScale`·`bTreatAsASprite`는 에디터(Strata) 몫이다(주의).
- **DrawFrustum.** 선 12개(`RenderSimpleLine`, 두께 0)다. `Texture`는 데이터만 둔다(UE proxy도 그리지 않는다).
- **Billboard(RS13d2b).** `Sprite`가 바뀌거나 Render 상태가 생기면 연결 `UseTexture`, 없어지면 `UnuseTexture`(옛 handle을 실은 packet이 받아들여진 뒤 — 지정 cube와 같은 규칙)다. 텍스처가 Ready일 때만 sprite를 싣는다(Failed는 Warning 한 번). UV는 U/폭·(U+UL)/폭이다. 기본 Sprite는 없음(null — Rocks 엔진 콘텐츠에 S_Actor 대응이 아직 없다, 주의)이다.
- **시험.** WorldIntegration: 게임 World에서 기본(hiddenInGame)은 아무것도 없고, SetHiddenInGame(false)면 Normal 집합에 Arrow 삼각형 94(원뿔 꼭짓점 (TotalLength, 0, 0) — 변환 적용)·DrawFrustum 선 12(원평면 모서리 (1000, ±1000·tan45°, ±…/1.333333))이다. Editor World(BeginPlay 없음)는 hiddenInGame이어도 Editor 집합이다. 화면 크기 배율은 먼 원점에서 Radius < 1 배율, 가까우면 1이다. 제거 뒤 없다. Billboard: Fake 텍스처 Ready 뒤 sprite 하나(반 크기 0.25 × 64, UV), Ready 전·Failed는 없음. Sandbox 화면은 마지막 화면 단계(RS12 컴포넌트 데모와 함께)에서 본다.
- **RS13d2a 구현 기록(개정 343).**
  - 렌더 장면 항목은 `RenderVisualizerSlot`(Render 상태 — Create·Destroy)이 맡는다(세 컴포넌트가 같은 코드를 반복하지 않는다). 목록은 연결이 없으면 null id다(프리미티브와 같다). 보임(`IsVisible`)은 매 프레임 본다(가시성 바뀜에 다시 등록하지 않는다).
  - 단순 요소 만들기는 `RenderSceneSimpleElements.cpp`로 옮겼다(line batcher + 시각화). 연결은 view를 정한 뒤 `BuildSimpleElements(arena, view, out)`을 부른다.
  - UE `CalcConeVert`는 Core `math::ConeVertex`(VectorUtility.h)로 두고 line batcher `DrawCone`도 쓴다(같은 식 — 각 자르기는 호출자 몫).
  - 시험: `WorldIntegration_RenderSceneSendsVisualizers`(숨김 기본 없음, 보이면 삼각형 94·선 12, 화살표 끝 x 80, 원평면 모서리, 가까운 view 배율 0.25 → 끝 x 20, 지우기·끄기), `WorldIntegration_RenderSceneEditorVisualizers`(편집 World Editor 수집).
  - 같이 바로잡음: RS10e1이 `LightComponent`에 contact shadow 세기 필드 둘을 더하면서 `Light_ReflectionAndSaveRoundTrip`의 필드 수를 고치지 않았다(LightComponent 계열 여섯 +2).
- **RS13d2b 구현 기록(개정 344).**
  - 텍스처 놓기(바로잡음): sprite는 프레임마다 싣는 값이라 렌더러가 handle을 붙잡지 않는다. 그래서 sprite가 바뀌거나 컴포넌트가 빠지면 바로 `UnuseTexture`한다 — 연결이 사용자 0인 텍스처를 다음 받아들여진 packet의 lane 표지 뒤에 놓으므로 이미 만든 packet은 안전하다(지정 cube는 렌더러 장면 상태라 sent 사용자를 따로 둔다 — 규칙이 다르다).
  - 숨어 있어도 텍스처는 미리 잡는다(보이면 바로 그린다). Failed·CpuPlaceholder는 Warning 한 번(그 sprite asset마다 — 바뀌면 다시)이다. 연결을 떼면 모든 시각화 항목과 텍스처 사용을 놓는다.
  - 생성자 절대 scale은 SceneComponent `InitializeAbsoluteScale`(생성자 기본값 — `InitializeHiddenInGame`과 같은 형태)이다.
  - 주의: 단순 요소 셰이더는 쿠킹 swizzle을 적용하지 않는다(아이콘 RGBA 텍스처 전제 — 단일 채널 형식 sprite는 색이 다르다).
  - 시험: `WorldIntegration_RenderSceneSendsBillboard`(Uploading 동안 없음·사용자 1, Ready면 sprite 하나 — 반 크기 8, UV 0.25–0.75·0–1, 흰색, 기준 0.5, Failed 없음, 지운 뒤 lane 표지 지나 사용자 0).
- **RS13d2c 세부(개정 345) — World 모양 컴포넌트 선.**
  - 근거(UE 5.8): `UShapeComponent`는 기본 hiddenInGame·색 (223, 149, 157)이고, proxy가 선을 그린다(PDI 깊이 그룹 World, 두께 `LineThickness`).
    - Box: `DrawOrientedWireBox(원점, 크기 포함 축 X·Y·Z, BoxExtent)` — 모서리 12(UE/Private/Components/BoxComponent.cpp:200–207, PrimitiveDrawingUtils.cpp:1376–1410).
    - Sphere: 변 수 clamp(반경/4, 16, 64), 축은 단위 축 × 가장 작은 축 scale, 원 셋(XY·XZ·YZ, 반경 = 크기 없는 SphereRadius)(SphereComponent.cpp:154–166).
    - Capsule: `DrawWireCapsule(원점, 단위 축, 크기 반영 반경·반 높이, 변 clamp(반경/4, 16, 64))` — 반경은 반 높이로 자르고 원기둥 반 높이 = 반 높이 − 반경, 원 둘·반원 넷(변 수/2)·세로 선 넷(PrimitiveDrawingUtils.cpp:1223–1284, CapsuleComponent.cpp:59–71).
    - `bDrawOnlyIfSelected`·선택·hover 색·show flag(Collision)는 에디터 몫이다(주의 — Strata). 선택색은 들어갔다: 모양 선은 `SetEditorSelection` 표시를 따르고, 고르지 않은 선은 UE처럼 선형 0.5^2.2 배다(RocksStrata 42.9절 5 — 2026-12-22).
  - 결정:
    - **접점.** World 모듈이 렌더 장면을 모르므로 광원과 같이 접점 `RenderVisualizerScene`(World/Primitives — `AddVisualizer(component, kind)`·`RemoveVisualizer(slot)`)을 두고 `World::SetRenderVisualizerScene`으로 꽂는다(RenderSceneSubsystem이 구현 — Initialize에서 꽂고 Deinitialize에서 뗀다).
    - `RenderVisualizerKind`·`RenderVisualizerSlot`을 World/Primitives로 옮긴다(슬롯은 접점을 쓴다 — WorldIntegration 컴포넌트도 같은 슬롯). 종류에 Box·Sphere·Capsule을 더한다.
    - `ShapeComponent`가 Render 상태를 원하고(`WantsSystemState(Render)`) 종류는 파생이 정한다(가상 `VisualizerKind`).
    - 선은 렌더 장면이 UE 식으로 만든다(시각화 집합 — 수집은 다른 시각화와 같다: 게임·Tryout World면 Normal, 아니면 Editor). 두께는 `LineThickness`다.
  - 시험: 게임 World 기본 숨김은 없고, 보이면 Box 선 12(원점 ± extent × scale 축), Sphere 원 셋 × 변(반경 32 → 16), Capsule 원 2 × 변 + 반원 4 × 변/2 + 세로 4(반경 34·반 높이 88 → 변 16: 32 + 32 + 4 = 68), 색 기본값·두께. ShapeComponent 주석("디버그 표시 연결 전에는 그리지 않는다")을 바로잡는다.
- **RS13d2c 구현 기록(개정 346).**
  - `RenderVisualizerScene`·`RenderVisualizerSlot`·`RenderVisualizerKind`는 World/Primitives다(슬롯이 `World::GetRenderVisualizerScene`을 쓴다 — WorldIntegration 컴포넌트도 같은 슬롯). RenderSceneSubsystem이 접점을 구현해 Initialize에서 꽂는다(광원 접점 뒤, 실패하면 광원 접점도 뗀다).
  - 모양 선은 `RenderSceneSimpleElements.cpp`의 UE 식(DrawOrientedWireBox·원 셋·DrawWireCapsule)이다. 변 수는 UE처럼 반경/4를 정수로 자른 뒤 [16, 64]다.
  - 시험: `WorldIntegration_RenderSceneSendsShapes`(기본 숨김 없음, Box 선 12·원점 ± 32·두께 2·모양 색, Sphere 48, Capsule 68). RS13 단계(RS13a–RS13d2c)가 끝났다 — Sandbox 컴포넌트 화면은 마지막 화면 단계에서 본다.
- **RS13d2d 세부(개정 657) — 컴포넌트가 담는 선과 점.** 지형 spline(지형 8.12.2절)이 첫 사용자다.
  - 종류 `RenderVisualizerKind::Lines`. 렌더 장면은 보이는 컴포넌트마다 `PrimitiveComponent::CollectVisualizerLines(RenderVisualizerLines& out)`를 부르고, 담은 선(두께, 깊이 당김)과 점을 그 컴포넌트의 시각화 요소로 보낸다. 수집, 깊이 그룹, 편집 hit proxy는 다른 시각화와 같다. 색은 받은 그대로다(모양 선의 0.5^2.2 배와 선택색은 컴포넌트가 정할 일이다).
  - 단순 선에 `RenderSimpleLine::depthBias`를 더한다(UE PDI `DrawLine`의 `DepthBias`). UE는 래스터 상태의 깊이 치우침을 쓰고, Rocks는 정점을 만들 때 clip z에 값 · w를 더한다. 장치 깊이에 같은 값이 더해지고 backend마다 다르지 않다. 유한하지 않은 값이 있는 집합은 다른 잘못된 값처럼 그리지 않는다.
  - 시험: `Renderer_SimpleElementDepthBias`(1픽셀과 두꺼운 선, 원근, 비유한 값), `WorldIntegration_RenderSceneSendsComponentLines`(선, 점, 숨김, hit proxy).
- **RS13d2e 세부(개정 658) — 컴포넌트가 담는 삼각형과 sprite.** 지형 spline의 옅은 면과 점의 그림(지형 8.12.5절)이 첫 사용자다. UE는 이것을 프리미티브의 `DrawDynamicElements`에서 반투명 메시와 `DrawSprite`로 그린다.
  - `RenderVisualizerLines`에 `AddTriangle(a, b, c, 색)`, `AddSprite(자리, 반 크기, 색, 마스크 기준)`, `SelectionColor()`를 더한다. 선택색은 렌더 장면이 아는 편집 선택색이다. 컴포넌트가 자기 일부(고른 segment)만 물들일 때 쓴다.
  - 삼각형은 양면이고 빛을 받지 않는다. 에디터와 미리보기 World의 요소는 Editor 수집이라 합칠 때 정점 알파로 섞인다. 게임 World의 요소는 장면 pass에 불투명하게 그려진다. 렌더러는 바뀌지 않는다.
  - sprite의 텍스처는 컴포넌트마다 하나다: `PrimitiveComponent::VisualizerSprite()`가 AssetId를 준다(기본은 없음). 텍스처를 푸는 길은 `EditorSprite` 종류와 같다. 아직 올라오지 않았으면 그 프레임의 sprite만 빠지고 선과 면은 그린다.
  - 시험: `WorldIntegration_RenderSceneSendsComponentLines`에 더한다(텍스처를 올리는 동안 sprite 없음, 준비된 뒤 하나, 삼각형).

#### 39.5f 정점 색 삼각형과 앞 그룹의 자기 가림(MXR2 — 물리 세션 구현, 개정 689)

천 칠하기의 값 색 메시(MeshEditor 14.7절)를 편집 합성(PC9a)으로 그리는 데 필요한 둘이다.

- **정점 색.** `RenderSimpleTriangle::color`를 `colors[3]`(꼭짓점 a·b·c의 sRGB)로 바꾼다(하위호환 없음). 한 색이면 `RenderSimpleTriangle::Solid(a, b, c, color)`로 만든다. 정점 형식은 이미 정점마다 색이라 셰이더는 그대로다. 근평면으로 자른 새 꼭짓점의 색은 두 끝 색을 같은 비율로 섞는다. hit proxy 그림은 지금처럼 id를 쓴다.
- **앞 그룹의 자기 가림.** 합성은 깊이 attachment가 없어(39.5b절) Foreground 요소끼리는 그린 순서대로 덮는다. 메시를 그리면 뒷면이 앞면을 덮는다. 집합이 원하면 자기 깊이를 쓴다.
  - `RenderSimpleElementSet::occludesGroup`(기본 거짓): 이 집합의 삼각형이 같은 view·수집·깊이 그룹의 요소를 가린다. Editor·Debug 합성의 Foreground만 받는다. 다른 자리에 켜면 무시하지 않고 `IsValidSimpleElementSet`이 거짓이다(다른 잘못된 집합과 같은 Error 한 번, 그 집합을 건너뜀).
  - 켠 집합이 하나라도 있으면 합성 앞에 pass 하나(`Renderer.SimpleElementGroupDepth`)를 더한다. 표시 사각형 크기의 D32 임시 텍스처를 0으로 지우고, 켠 집합의 삼각형을 깊이만 그린다(GreaterEqual, 양면). 파이프라인에는 픽셀 셰이더가 꼭 있어야 해서(`PipelineCache`) 빈 `SimpleElementDepthPixel`을 쓴다. 정점은 합성과 같은 버퍼의 같은 구간이라 깊이가 정확히 같다.
  - 합성 PS가 그 깊이를 `SV_Position.xy − outputRectMin` 자리에서 한 번 읽고, 조각이 여유보다 뒤면 버린다. 여유는 그리기마다 상수(`depthOffsets.zw` — 조각 깊이 × z + w)로 준다. 가리는 삼각형 자신은 정점이 같아 깊이도 같으므로 반올림 몫(깊이의 2^-22)만 둔다. 더 크면 얇은 메시의 뒷면이 비친다. 그 위에 얹는 선·점·sprite·다른 삼각형은 그 자리에서 보이는 폭의 1/500(화면 두 픽셀쯤 — `SimpleElementGroupMargin`)이다. 장치 깊이의 고정값은 원근에서 거리의 제곱으로 커지고 직교에서는 깊이 범위에 비례해 쓰지 않는다. 필터 없이 정수 좌표로만 읽는다(GLES에서는 한 텍스처에 Load와 sampler 읽기를 섞지 않는다). 켠 집합이 없는 경로는 별도 permutation이라 지금 셰이더와 바인딩이 그대로 남는다. 깊이 pass와 합성은 같은 정점·같은 clip 변환 함수를 쓴다. 가리는 삼각형을 그 그룹에서 가장 먼저 그려, 표면에 얹은 선·점(깊이가 여유 안)이 표면 위에 남게 한다.
  - 켠 집합이 없으면 pass도 비교도 없다. gizmo·격자는 지금과 같다.
- **편집기 쪽.** `SceneViewElements`에 `AddPoint`와 `AddOccluderTriangle`(Foreground를 가리는 삼각형 목록)을 더한다. 셸 장면 서비스가 점을 싣고, 가리는 삼각형이 있으면 `occludesGroup`을 켠 Foreground 집합 하나로 따로 싣는다(보통 gizmo 삼각형은 가리지 않는다). RocksStrata 37.14절 2를 함께 고친다.
- **시험.** 정점: 세 색이 그대로, 근평면으로 잘린 꼭짓점의 섞인 색. 검증: Normal 수집·World 그룹의 깃발 거절. 화면(형식마다): 앞뒤로 겹친 두 삼각형(40 cm와 1 mm 간격)을 뒤엣것을 나중에 넣어 앞 색이 남음, 깃발이 없으면 나중 색, 깃발이 없으면 pass 0. 장면 X의 편집 run이 켠 쪽, 디버그 run이 끈 대조다. 가리는 구간 기록(집합마다 하나, 정점 상한으로 빠지면 그만큼 짧음, hit proxy 그림에는 없음), 투영마다의 여유, 편집기 목록이 가리는 집합을 따로 만드는 일은 단위 시험이 본다.
