# 렌더러(Renderer) 설계 — 49. 편집 picking·선택 외곽선 설계(SP-RN2)

[목차](README.ko.md)

## 49. 편집 picking·선택 외곽선 설계(2026-12-19, 개정 494, 개정 512 — SP-RN2c 편집 요소 hit proxy, 개정 513 — 모든 길 결과·결과 텍스처 상한, 개정 519 — SP-RN2c4 GPU self-test, 개정 688 — SP-RN2d 섹션, 개정 740 — 인스턴스 묶음의 자리, 개정 749 — 고르지 못하는 인스턴스, 개정 767 — 결과 형식 5)

Strata 레벨 viewport의 클릭 선택·사각형 선택·선택 외곽선(Strata 42장 42.4절 계약 — SP-RN2a·SP-RN2b)을 렌더러에 들인다. UE 5.8의 hit proxy pass와 `PostProcessSelectionOutline`을 따른다. 클릭 결과가 다음 프레임에 오는 것(UE는 동기 렌더)만 다르다.

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **UEd/** = `Engine/Source/Editor/UnrealEd/Private`(UE 5.8 로컬 클론).
- Rocks 이름과 UE 이름의 대응은 49.2절 테이블에만 둔다.

### 49.1 UE 구조

1. **hit proxy pass**(R/SceneHitProxyRendering.cpp).
   - 대상: B8G8R8A8 색(proxy id를 색으로 — `FHitProxyId::GetColor`)과 별도 깊이다. 둘 다 view마다 지우고(:356–374), 깊이 시험 NearOrEqual·쓰기, 블렌드 없음(:441)이다. 크기는 viewport 크기다(화면 비율을 쓰지 않는다).
   - 머티리얼(`TryAddMeshBatch` :840–884): 모든 픽셀을 쓰고(마스크 아님) 양면이 아니고 정점 위치를 바꾸지 않는 머티리얼은 기본 머티리얼로 바꿔 그린다. 마스크·양면·WPO 머티리얼만 자기 셰이더로 그린다(버림·양면 cull). 반투명은 view `bAllowTranslucentPrimitivesInHitProxy`일 때만 넣는다.
   - 반투명 허용(R/SceneRendering.cpp:2921–2924) = 사용자 설정 `bAllowSelectTranslucent`(BaseEditorPerProjectUserSettings.ini:33 기본 True — 에디터 T 키) ∨ 직교 view다.
   - 클릭은 클릭 자리 ±`HitProxySize`(5) 영역을 읽고, 사각형 선택(`GetElementHandlesInRect`)은 사각형 전체를 읽는다(Strata 42.1절 2·6).
2. **선택 외곽선**(R/PostProcess/PostProcessSelectionOutline.cpp, S/PostProcessSelectionOutline.usf).
   - `EditorSelectionDepth`: 선택된 primitive를 hit proxy 셰이더(같은 머티리얼 규칙, cull 없음 `CM_None`)로 깊이·stencil에 그린다. stencil 8 bit = 색 index 3 bit(위) + 고유 id 5 bit(SceneHitProxyRendering.cpp:1112–1186 — 선택은 색 0·id는 예약값 `COUNT`(4) 위로, 하위 선택은 색 1). 고유 id는 actor마다 하나다(같은 actor의 컴포넌트 사이에는 외곽선이 없다).
   - 테두리 지우기: viewport 가장자리 1 px의 깊이·stencil을 0으로 지운다(화면 밖으로 걸친 물체에도 외곽선 — :269–306).
   - 합성 PS: 이웃 stencil ±2 정찰(모두 0이면 건너뜀) → 대각 4 이웃의 (선택 깊이, stencil, 보임) → 경계(이웃 id 최소 ≠ 최대)면 보이는 경계는 선택색 불투명, 가려진 경계는 `lerp(0, 색, lerp(0.2, 1, 무늬))`(무늬 = 반해상도 격자 홀짝 × 0.6). 안쪽 강조는 `SelectionHighlightIntensity`(기본 0 — ini:469). 보임 판정은 장면 깊이 평면 복원과 선택 깊이 차의 부드러운 bias(`DeviceDepthFade` 0.01)다. 장면 색은 sRGB를 풀어 선형으로 섞고 다시 sRGB로 감는다.
   - 색: `OutlineColors[0]` = 선택색 (0.828, 0.364, 0.003)(UEd/Settings/EditorStyleClasses.cpp:39), `[1]` = 하위 선택색 = 선택색 HSV의 채도 × 0.55·명도 × 0.8(`GetSubduedSelectionColor` :83–90), 나머지 = 선택색(`r.Viewport.EnableSelectionOutlineColors` 0).
   - 자리: 후처리 사슬 뒤 `EPass::SelectionOutline`, 편집 요소 합성(EditorPrimitive) 앞이다.

### 49.2 대응

| Rocks | UE |
|---|---|
| `EditorPickRequest`(점·사각형) | 클릭 `FViewport::GetHitProxy`·사각형 `GetElementHandlesInRect` |
| hit proxy pass(`MeshPass::HitProxy`) | `EMeshPass::HitProxy`·`HitProxyOpaqueOnly` |
| `HitProxyVertex`·`HitProxyPixel`(엔진)·`HitProxyMaterialVertex`·`HitProxyMaterialPixel` | `FHitProxyVS`·`FHitProxyPS`(기본 머티리얼·자기 머티리얼) |
| `EditorPickRadius`(5) | `HitProxySize` |
| `ViewDesc::editorAllowSelectTranslucent` | `bAllowSelectTranslucent`(T 키) |
| `RenderInstanceEditorSelected`·`RenderInstanceEditorSubdued` | `IsIndividuallySelected`·`IsParentSelected`(하위 선택색) |
| 선택 깊이 pass(`MeshPass::EditorSelection`) | `EMeshPass::EditorSelection`(`EditorSelectionDepth`) |
| `SelectionOutlinePixel` | `FSelectionOutlinePS` |
| `ViewDesc::editorSelectionColor`·`editorSubduedSelectionColor`·`editorSelectionHighlightIntensity` | `SelectionOutlineColor`·`SubduedSelectionOutlineColor`·`SelectionHighlightIntensity` |

### 49.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| SP-RN2a | picking: 요청·결과 형식, RenderBase readback tag, hit proxy pass, 점·사각형 모음 CS, 결과 해석 | — |
| SP-RN2b | 선택 외곽선: 인스턴스 flag, 선택 깊이 pass, 외곽선 합성 | SP-RN2a(hit proxy 셰이더) |
| SP-RN2c | 편집 요소 hit proxy: 단순 요소 id, hit proxy 요소 pass, 결과 형식 2, WorldIntegration visualizer id·찾기(49.8절) | SP-RN2a, RS13d2 |

두 단계를 한 묶음으로 구현한다(Strata ST9c1이 둘을 같이 쓴다).

### 49.4 SP-RN2a picking 세부(개정 494)

**요청**(RenderData `RenderData/EditorPicking.h`).

```cpp
enum class EditorPickKind : uint8 { Point = 0, Rect = 1 };

struct EditorPickRequest {
    ViewId view;            // 같은 packet의 에디터 view(ViewDesc::editorView)
    uint64 request = 0;     // 호스트 번호(결과에 그대로 — 짝짓기)
    EditorPickKind kind = EditorPickKind::Point;
    IntVec2 point;          // Point: 출력 사각형 기준 픽셀(왼쪽 위 0)
    IntVec2 rectMin;        // Rect: 출력 사각형 기준, 끝 픽셀 포함
    IntVec2 rectMax;
};
inline constexpr int32 EditorPickRadius = 5;             // UE HitProxySize
inline constexpr uint64 EditorPickReadbackTag = 0x4B434950u; // "PICK"
```

- `RendererFramePacket::editorPicks`(`Span<const EditorPickRequest>`)에 싣는다. 한 프레임에 여러 개(점·사각형 섞임, view 여럿)를 받는다. 그 프레임 view의 카메라로 판정한다.
- 좌표는 view **출력 사각형** 기준이다(`outputSize`가 0이면 render 사각형). UE처럼 hit proxy는 화면 비율 없이 출력 크기로 그린다 — 업스케일 view도 사용자가 보는 픽셀이 곧 좌표다.
- 점: 영역은 `point ± EditorPickRadius`를 출력 사각형 안으로 자른 것이다. 사각형: `rectMin`·`rectMax`(min > max인 축은 바꿔 쓴다)를 출력 사각형 안으로 자른다. 크기 제한은 없다.
- **거부**(결과는 보내되 `status = Rejected` — 호스트가 결과를 영영 기다리지 않게): view가 packet에 없음, 에디터 view 아님, 그 view를 그리지 않음(PathTracing Unsupported 등), 점이 출력 사각형 밖, 자른 사각형이 빔. 거부마다 Warning 한 번(요청 번호·이유)과 계수 `EditorPickRejections`를 남긴다.
- **모든 길에서 결과 하나(개정 513).** 결과 텍스처를 게시하지 못한 요청도 거부 결과를 받는다: 장면 기록 실패·그래프 실행 실패·readback 게시 실패·lane이 열리지 않음·그래프 없는 프레임(창 없음·셰이더 교체 실패·크기 변경 실패). 처리기는 프레임마다 그래프 실행 뒤 `RendererLaneScenes::FinishFrame(lane, executed, packet.scenes, retired)`를 부르고(기록하지 않은 프레임도 executed 거짓으로), `RendererGpu::PostEditorPickReadbacks`가 GPU 결과를 게시한 요청을 뺀 packet 요청마다 `PostRejectedEditorPick`(머리만 — request·view·kind, `Rejected`)을 RenderBase `RenderLane::PostReadbackResult`(RenderBase 개정 92 — GPU 복사 없는 결과 게시, 같은 `ReadbackReady` 통지·tag)로 보낸다.
- **결과 텍스처 상한(개정 513).** 결과 높이 `EditorPickResultHeight(용량)`이 장치 `textureSize2D`를 넘는 요청(GPU Scene 행이 아주 많은 장면의 넓은 사각형)은 머리만 쓴 거부 결과다(Warning 한 번 — 장면 실패가 아니라 요청 하나의 거부).
- 유효한 요청이 없는 view에는 hit proxy pass가 frame graph에 없다(비용 0). 에디터 view가 아니면 요청이 있어도 없다(거부).

**hit proxy pass**(view마다, 그 view에 유효 요청이 있을 때 한 번).

- 대상: `EditorHitProxy` RGBA8Unorm(출력 크기, 0으로 지움 — 0 = 없음)과 `EditorHitProxyDepth`(장면 깊이 형식, 0으로 지움 — reversed-Z), 시험 GreaterEqual·쓰기, 블렌드 없음, 1표본(MSAA view도)이다.
- view 상수: 출력 크기·jitter 없는 같은 카메라(편집 view 상수 `MakeEditorViewConstants` — 장면 view 상수와 따로 만든 블록 `SceneBuffers::editorViewConstants`, view 사각형 원점 0, 1표본)다.
- 그리는 것: `MeshPass::HitProxy`(불투명·마스크·물 section)·`MeshPass::HitProxyTranslucent`(반투명 section) 항목 = 보이는(`RenderInstanceVisible`, 거리 cull 통과) 인스턴스의 모든 Draw section(정적·skinned). `HitProxyTranslucent`는 `ViewDesc::editorAllowSelectTranslucent`(기본 참 — UE 기본) ∨ 직교일 때만 묶는다. 숨긴 인스턴스는 그리지 않는다. `RenderInstanceEditorUnpickable`(UE `bSelectable` 거짓 — `PrimitiveComponent::SetSelectable`)인 행도 그리지 않는다. 깊이도 남기지 않으므로 뒤에 있는 것이 골라진다. 선택 외곽선에는 남는다(개정 749). 묶음은 간추리지 않은 후보 목록(`InstanceCandidateUnculledGroup`)이다.
- 셰이더(UE `TryAddMeshBatch` 규칙 — `HitProxyMaterialNeeded`): 마스크·양면·WPO(PDO 포함) section은 항목에 머티리얼을 두고 머티리얼 셰이더 `HitProxyMaterialVertex`·`HitProxyMaterialPixel`(마스크 버림, 양면이면 cull 없음 — 그 머티리얼 묶음의 필수 pass), 나머지는 머티리얼 없는 항목으로 엔진 셰이더 `HitProxyVertex`·`HitProxyPixel`(위치만, 정점 입력 넷마다)이다. 엔진 셰이더가 없으면(옛 쿠킹) Error 한 번과 함께 엔진 셰이더 section을 빼고 그린다.
- 값: 픽셀 색 = GPU Scene 행 + 1을 byte 넷(R = 하위 byte)으로 쓴다(`PackUintUnorm4`).
- 지형: component마다 묶음 하나다(45.2.13절 TNR1e).

**모음 CS**(요청마다, hit proxy pass 뒤).

- 행 → 인스턴스 id 버퍼: Ok 요청이 있는 프레임에만 장면의 GPU Scene 행마다 (장면 행, generation, 자리, 자리 세대)를 올린다. 자리는 인스턴스 묶음의 것이고 다른 행은 뒤의 둘이 0이다(55.5절 RSI3a). 지형 행은 지형 행 번호에 `EditorPickTerrainMarker`(bit 31)를 더한다(45.2.13절 TNR1e) (`Renderer::EditorPickInstanceIds` → `EditorPickInstanceIds` R32Uint 넷씩, 행 high water까지 — 렌더 장면 행 index가 곧 인스턴스 id index다).
- 결과 텍스처: RGBA8Unorm `RenderTarget | Storage`, 폭 1024, 높이 `ceil((16 + 5 × 용량) / 1024)`이다. uint32 하나 = texel 하나(byte 순 R·G·B·A = little endian)다. 렌더러가 export해 PostEditorPickReadbacks까지 들고 있는다.
- 헤더(texel 0–15): magic `0x4B434950`, 형식 5(`EditorPickFormatVersion`), 요청 번호 하위·상위, view index·generation, `kind | status << 8`, 원점 x·y, 크기 x·y, 항목 수, 깊이 유효, 장면 깊이(float bit), 0, 0.
- 항목(texel 16부터, 항목마다 다섯 — index, generation, 자리, 자리 세대, 섹션 + 1(49.10절)): 빈 칸은 모두 0이다(generation 0 = null id). 자리 세대 0은 묶음의 인스턴스가 아니라는 뜻이다. 요소와 지형 항목은 뒤의 셋이 0이다.
- CS는 `EditorPickCompute` 하나이고 단계가 permutation `EDITOR_PICK_STEP`(0–6 — Point, RectClear, RectMark, RectCount, RectScan, RectWrite, Reject)이다. 모두 1차원 64 스레드(감싼 dispatch — `ComputeDispatch.rsh`)다.
- **점**(`Point`): 영역 픽셀마다 행 순서로 항목을 쓴다(항목 수 = 폭 × 높이, 최대 121). 클릭 픽셀에 인스턴스가 있으면 깊이 유효·장면 깊이 = 그 픽셀 hit proxy 깊이의 view 거리(cm — UE `ConvertFromDeviceZ`, 직교 포함)다. 영역에서 고르는 규칙은 Strata 몫이다(Strata 42.4절).
- **사각형**(UE는 사각형 지도를 다 읽고 CPU가 모은다 — Rocks는 GPU에서 모아 readback을 줄인다):
  1. `RectClear`(행마다): `seen[행] = 0`.
  2. `RectMark`(사각형 픽셀마다): 그 픽셀의 행에 `seen[행] = 1`(같은 값 쓰기라 원자 연산이 필요 없다).
  3. `RectCount`(행마다): seen 행을 0/1로 바꾸고(`seen[행]` = 묶음 안 배타 prefix) 64행 묶음마다 수를 `groupCounts`에 쓴다(`WaveOperations.rsh` GroupPrefixSumUint·GroupSumUint).
  4. `RectScan`(묶음 하나): `groupCounts`를 배타 prefix로 바꾸고 합을 항목 수로 머리에 쓴다.
  5. `RectWrite`(행마다): seen 행이 `groupCounts[묶음] + seen[행]` 자리에 항목을 쓴다. 용량 = min(사각형 픽셀 수, 행 high water)라 넘치지 않는다. 원자 연산 없이 결정적이다(행 순 — 계약은 집합).
- 거부 요청(`Reject`)은 머리만 쓴 결과 텍스처(높이 1)다. 렌더러 판정 거부와, Ok였지만 그 view가 hit proxy pass를 그리지 못한 요청(Warning)이 여기 온다 — 요청마다 결과가 꼭 하나 온다. 모음 CS가 없으면(옛 쿠킹) Error 한 번이고 결과가 없다.

**readback·전달**.

- RenderBase: `RenderLane::RequestReadback(RenderHandle texture, uint64 tag)`를 더한다(기존 함수는 tag 0). `ReadbackReady` 통지의 `value`가 그 tag다.
- `RendererLaneScenes::PostEditorPickReadbacks(RenderLane& lane, bool executed, Array<RenderHandle>& retired)`(→ `RendererGpu::PostEditorPickReadbacks`): 처리기가 그래프 실행 뒤, retired 회수 전에 부른다. 이번 Record가 export한 결과 텍스처마다 `RequestReadback(texture, EditorPickReadbackTag)`을 게시하고 그 texture를 retired에 붙인다. lane 작업 FIFO라 복사는 이 프레임 제출 뒤, Retire는 복사 뒤다. 그래프가 실패했으면(executed 거짓) 게시하지 않고 Error 한 번이다. 다음 프레임 AddScenePasses 때 게시하지 않은 결과가 남아 있으면 Error(처리기 계약 위반 — 그 결과는 버린다)다. 렌더러 처리기 `SceneLaneRenderer::Render`(Strata 셸)와 Sandbox `ScreenRenderer`가 부른다.
- 게임 lane(호스트): 통지를 비울 때 `kind == ReadbackReady ∧ value == EditorPickReadbackTag`면 `lane.TakeReadback(notice.frame)` → `DecodeEditorPickResult(blob.View(), result)`다.

```cpp
enum class EditorPickStatus : uint8 { Ok = 0, Rejected = 1 };

struct EditorPickResult {
    uint64 request = 0;
    ViewId view;
    EditorPickKind kind = EditorPickKind::Point;
    EditorPickStatus status = EditorPickStatus::Ok;
    IntVec2 origin;            // 자른 영역의 왼쪽 위(출력 사각형 기준)
    IntVec2 size;              // 자른 영역 크기(사각형도 기록)
    Array<RenderInstanceId> instances; // 점: 폭×높이 행 순(null = 빈 칸), 사각형: (인스턴스, 자리)의 집합
    Array<EditorPickInstanceSlot> instanceSlots; // instances와 같은 칸 수(세대 0 = 묶음이 아님)
    bool depthValid = false;   // 점: 클릭 픽셀에 인스턴스가 있었다
    float sceneDepth = 0.0f;   // view 거리(cm)
};
// 실패: magic·형식·크기가 맞지 않으면 CorruptData, 할당 실패.
Result<void> DecodeEditorPickResult(Span<const uint8> bytes, EditorPickResult& out) noexcept;
// 역(시험·도구가 렌더러 없이 결과 blob을 만든다). 실패: 항목 수 상한 InvalidArgument, 할당 실패.
Result<void> EncodeEditorPickResult(const EditorPickResult& result, Array<uint8>& out) noexcept;
```

- id는 판정 프레임의 인스턴스다. 결과가 오기 전에 그 인스턴스가 지워졌으면 호스트의 id 표에서 generation이 맞지 않는다 — 호스트가 버린다.

**게임 쪽 API**(WorldIntegration `RenderSceneSubsystem` — Strata가 부른다).

```cpp
enum class EditorSelectionMark : uint8 { None, Selected, Subdued };
// 컴포넌트 handle 표(None은 뺀다)에 남아 프리미티브 재시작·빼고 넣기에도 이어진다. 추가 때 인스턴스
// 플래그에, 보낸 인스턴스는 다음 packet flagUpdates(전체 플래그)로 간다. 받아들여지지 않은 packet이면
// 다시 싣는다. 사라진 컴포넌트 항목은 Prepare가 지운다.
void SetEditorSelection(ObjectHandle component, EditorSelectionMark mark) noexcept;
EditorSelectionMark GetEditorSelection(ObjectHandle component) const noexcept;
// picking 결과 id → 컴포넌트. index·generation이 맞고 추가가 받아들여진 살아 있는 인스턴스만이다.
Optional<ObjectHandle> FindComponent(render::RenderInstanceId instance) const noexcept;
```

### 49.5 SP-RN2b 선택 외곽선 세부(개정 494)

**값.**

- 인스턴스 flag(장면 상태 — 추가·`flagUpdates`로 켜고 끈다): `RenderInstanceEditorSelected = 1u << 6`, `RenderInstanceEditorSubdued = 1u << 7`(하위 선택색 — 둘 다면 Subdued). GPU Scene flag 비트로도 싣는다(선택 깊이 셰이더가 코드를 만든다).
- `RenderInstanceEditorUnpickable = 1u << 26`: hit proxy 묶음에서 뺀다(UE `bSelectable` 거짓). Polyte의 집기 목록에서도 뺀다(`AppendPolyteListRows` — Polyte 5.8.3절). 다른 pass와 선택 외곽선은 그대로다. 끌어 놓기의 미리보기 Actor가 쓴다(Strata 42.10절 6).
- `ViewDesc`: `editorSelectionColor`(선형, 기본 (0.828, 0.364, 0.003)), `editorSubduedSelectionColor`(기본 (0.6624, 0.4582, 0.2994) — 위 색의 UE 하위 선택 식), `editorSelectionHighlightIntensity`(기본 0, [0, 1]로 자른다), `editorAllowSelectTranslucent`(기본 참 — hit proxy 49.4절). 색은 유한·음수 아님(ValidateViewDesc).

**선택 깊이 pass**(에디터 view에 선택·하위 선택 인스턴스가 하나라도 보일 때만).

- 대상: `EditorSelectionDepth`(장면 깊이 형식)·`EditorSelectionCode` R8Unorm(출력 크기, 둘 다 0으로 지움), 시험 GreaterEqual·쓰기, cull 없음(UE `CM_None`), 1표본이다. view 상수는 hit proxy와 같은 편집 view 상수다.
- 그리는 것: `MeshPass::EditorSelection` = flag가 켜진 보이는 인스턴스의 `HitProxy`·`HitProxyTranslucent` 항목 전부(반투명 포함 — UE `bUseSelectionOutline` 기본 참)를 pass만 바꿔 묶은 것이다(장면 항목을 따로 두지 않는다). 셰이더는 hit proxy와 같은 머티리얼 규칙의 따로 된 타입 `EditorSelectionPixel`(엔진)·`EditorSelectionMaterialPixel`(머티리얼 — 묶음 필수 pass)이고 VS는 hit proxy VS다.
- 코드(8 bit, UE stencil 식): Selected면 색 0·고유 id = `번호 mod (32 − 4) + 4`, Subdued면 색 1·고유 id = `번호 mod 32`, 코드 = 색 << 5 | id. 번호는 표시 비트에 실린 외곽선 묶음 번호다(49.7절 2, 개정 652 — 전에는 GPU Scene 행).
- 테두리 지우기: 출력 사각형 가장자리 1 px의 깊이·코드를 0으로 본다(UE :269–306 — Rocks는 외곽선 PS가 읽을 때 가장자리를 0으로 읽는다, pass 하나 줄임).

**외곽선 합성**(`SelectionOutlinePixel` — 전체 화면).

- 자리: 선택 깊이 pass가 있는 view는 후처리 사슬이 표시 대상 대신 중간 텍스처(표시 형식·출력 크기)에 쓰고, 외곽선 합성이 그것을 읽어 표시 대상에 쓴다. 그 뒤 PC9a·PC9b(UE EditorPrimitive 앞).
- 셰이더는 UE `MainPS`·`PerSample` 그대로다(MSAA 1, lens distortion 없음, HDR 출력 없음 — 표시 형식 sRGB 감기): 정찰 ±2, 대각 4 이웃, 장면 깊이 평면 복원(render 크기 장면 깊이를 출력 → render UV 변환으로 읽음), `DeviceDepthFade` 0.01, 가려진 경계 무늬, 안쪽 강조. 복원 offset은 0.5다(편집 view 상수에 jitter가 없다 — 49.7절 3).
- 선택이 없는 에디터 view·에디터 view 아님은 pass가 없고 후처리 사슬이 표시 대상에 바로 쓴다(비용 0).

### 49.6 시험

- RendererTests(`EditorPickingTests`·`GpuSceneTests`): 요청 자르기(점 가장자리·사각형 뒤집힘·빈 사각형·출력 0), 거부 판정(에디터 아님·밖·없는 view), 결과 텍스처 높이·용량, `EncodeEditorPickResult` → `DecodeEditorPickResult` 왕복(64 bit 요청·점·거부), 망가진 blob CorruptData, 선택 코드 식(선택·하위 선택·예약값), 하위 선택 기본색, ValidateViewDesc 새 칸·강조 자르기·직교 반투명, 편집 묶음(마스크는 머티리얼·불투명은 엔진, 반투명 허용, 선택 묶음 pass·cull), 편집 view 상수, 선택 flag가 GPU Scene 비트로.
- RenderBase 시험: tag readback 통지 `value`, 요청 직후 Retire해도 결과가 온다.
- WorldIntegration 시험(`RenderSceneEditorSelectionTests`): 추가 플래그, 플래그 갱신·재전송·변화 없음, 숨김·다시 보임에 이어짐, FindComponent(받아들임 전·뒤, 다른 generation, 지운 뒤), 지운 컴포넌트 항목 정리.
- Sandbox GPU self-test(형식 넷 — 장면 PK, 49.8절 9): 두 Cube가 겹친 장면 — 점 picking(가운데 id·영역 지도·깊이 cm), 사각형 picking(둘 다·하나만·빈 곳), 마스크 머티리얼 구멍 픽셀은 뒤 물체, 반투명 허용 끔, 거부 요청, 에디터 view 아님 → hit proxy·선택 pass 없음, 외곽선 테두리 픽셀 = 선택색, 가려진 테두리 무늬, 하위 선택색, 선택 없음 → pass 없음.

### 49.7 UE와 다른 점·후속

1. 지형의 hit proxy·선택 외곽선은 45.2.13절(TNR1e)이다.
2. 선택 코드의 고유 id는 UE와 같다(개정 652): 소유 Actor마다 하나, 직접 고른 컴포넌트는 컴포넌트마다 하나다. 번호는 게임 쪽이 정해 표시 비트로 싣는다(45.2.13절).
3. 선택 깊이·hit proxy를 jitter 없이 그리고 외곽선 복원 offset을 0.5로 둔다(UE는 `TemporalAAParams.zw` 보정). 장면 깊이와의 차는 `DeviceDepthFade`가 흡수한다.
4. 클릭 결과는 다음 프레임 이후 readback이다(UE 동기 렌더 — Strata 42.7절 2).
5. 사각형은 GPU에서 집합으로 모은다(UE는 지도 전체를 CPU로 읽는다 — 결과는 같다).

### 49.8 SP-RN2c 편집 요소 hit proxy 세부(개정 512)

근거: UE는 컴포넌트 proxy가 편집 선·sprite를 PDI로 그릴 때 `PDI->SetHitProxy(new HActor(owner, component))`를 걸고(예: `Components/BoxComponent.cpp` `FDrawBoxSceneProxy::GetDynamicMeshElements` → `DrawOrientedWireBox`, `ShapeComponent`·`DrawFrustumComponent`·`ArrowComponent`·`BillboardComponent`), hit proxy pass가 `View.SimpleElementCollector`·`BatchedViewElements`를 그 hit proxy id 색으로 다시 그린다(`SceneHitProxyRendering.cpp` `DrawHitProxies` — `FBatchedElements::Draw(bHitTesting = true)`가 요소마다 `HitProxyId.GetColor()`를 쓴다). 그래서 TriggerBox·Volume의 wire 상자, 화살표, billboard를 viewport에서 고를 수 있다. 줄 판정은 hit proxy 지도의 같은 영역 규칙(±`HitProxySize`)이다. Rocks SP-RN2a는 렌더 인스턴스만 그리므로 WorldIntegration 시각화 요소(39.5e절 RS13d2 — `RenderSceneSubsystem::BuildVisualizerElements`의 선·삼각형·sprite)는 고를 수 없다(Strata ST9c1 보고).

1. **요소 id**(RenderData `RenderSimpleElements.h`). `RenderSimpleLine`·`RenderSimplePoint`·`RenderSimpleTriangle`·`RenderSimpleSprite`에 `uint32 hitProxy = 0`을 더한다. 0은 없음(hit proxy pass에 그리지 않는다 — UE 기본 hit proxy 없음과 같다, line batcher 디버그 선). 0이 아니면 그 packet 안의 id이고 `[1, EditorPickMaxElementProxies]`(2^20)다. 범위 밖이면 그 요소를 hit proxy에서 빼고 packet마다 Warning 한 번이다. **id 공간은 그 World의 `RenderSceneSubsystem` 것이다**(6 — 시각화 칸 + 1): 호스트(Strata gizmo 등)가 자기 단순 요소를 고르게 하려면 시각화로 등록하고(`AddVisualizer`), packet에 직접 id를 싣지 않는다(충돌 — 리뷰 반영 개정 519).
2. **hit proxy 색.** 인스턴스는 지금처럼 GPU Scene 행 + 1(행 < 2^31)이고, 요소는 `id | 0x8000'0000`(bit 31 = 요소 표지)이다. 같은 `EditorHitProxy`·`EditorHitProxyDepth` 대상에 인스턴스 다음으로 그린다: World 그룹 다음 Foreground 그룹이고 둘 다 깊이 시험·쓰기다(인스턴스와 서로 가린다 — UE 수집기 단순 요소 `SimpleElementCollector`·`EditorSimpleElementCollector`의 hit proxy 그림, `SceneHitProxyRendering.cpp:441, 478–482`; 덮어 그리기는 view의 Top 요소 `TopBatchedViewElements`만이다 `:529–573`). view가 직접 그린 요소는 집합이 `RenderSimpleElementSet::hitProxyOnTop`으로 알린다(개정 688 — Foreground만, World에 켜면 잘못된 집합이다). 그 집합은 마지막에 두 번 그린다: 깊이 시험 없이 인스턴스를 덮은 뒤, 깊이 시험으로 그 안의 앞뒤를 맞춘다. 그래서 메시 안에 있는 본도 화면에 보이는 대로 골라진다. 편집기 viewport의 `SceneViewElements`가 Foreground 집합에 켜고, 컴포넌트 시각화는 끈 채다. 화면 합성(PC9a)의 Foreground는 그대로 위다(39장 깊이 그룹 규칙 — 리뷰 반영 개정 519, 처음에는 hit proxy도 위로 그렸다). 수집은 셋 다(Normal·Debug·Editor — view가 그리는 집합만)이고 `hitProxy != 0`인 요소만 그린다.
3. **그리기.** 단순 요소 정점 생성(`SimpleElementVertices` — view마다 clip 좌표)을 그대로 쓰고 색 칸에 id byte(R = 하위)를 넣는다. 셰이더는 `SimpleElement.rsf`의 새 permutation `SIMPLE_ELEMENT_HIT_PROXY`다: 색을 바꾸지 않고 그대로 쓴다(RGBA8Unorm 대상 → byte 그대로), sprite는 혼합 방식과 상관없이 텍스처 알파 < 1/255면 버리고(UE `SimpleElementHitProxyPixelShader.usf:19–24` `clip(alpha − 1/255)` — 상수 `SimpleElementHitProxyAlphaClip`, id 바이트의 알파는 쓰지 않는다, 리뷰 반영 개정 519 — 처음에는 masked 기준 0.5였다) id를 쓴다. 선 두께·점 크기는 화면 그림과 같다(UE도 같은 굵기 — 클릭 영역 ±5가 가는 선을 잡는다). jitter 없는 편집 view 상수(49.4절)다.
4. **모음 CS.** 점: 픽셀 값의 bit 31이 서면 항목 (index = 값 & 0x7FFF'FFFF, generation = `EditorPickElementGeneration` 0xFFFF'FFFF), 아니면 지금 규칙(행 + 1 → 인스턴스 id). 깊이 유효·장면 깊이는 요소 픽셀에도 같다. 사각형: 단계 다섯을 가상 행 범위 `[0, 행 high water + 요소 id 최대)`로 넓힌다 — 요소 id k는 가상 행 `행 high water + k − 1`이고, `RectWrite`가 그 행에 (k, `EditorPickElementGeneration`)을 쓴다. 용량 = min(사각형 픽셀 수, 행 high water + 요소 id 최대). 요소 id 최대는 그 view에 그린 요소의 최대 id다(렌더러가 센다).
5. **결과 형식 2.** `EditorPickFormatVersion` 2. 머리 texel 14·15 = 판정 packet 프레임 번호 하위·상위(요소 id는 그 packet 기준이라 호스트가 표를 찾는다). `EditorPickResult`에 `uint64 frame`과 `Array<uint32> elements`(점: 폭 × 높이 행 순 — 0 = 빈 칸이거나 인스턴스 칸, 사각형: 중복 없는 집합)를 더한다. `instances`는 지금과 같다(점: 요소 칸은 null id). 해석은 generation `EditorPickElementGeneration` 항목을 `elements`로 보낸다. `EncodeEditorPickResult`도 같이 바꾼다. 형식 1 blob은 CorruptData(호환 없음 — 렌더러와 호스트는 같은 빌드다).
6. **WorldIntegration.** `BuildVisualizerElements`가 visualizer 칸 index + 1을 그 칸 요소들의 `hitProxy`로 단다(화살표 삼각형·frustum·shape 선·billboard sprite 모두 — 그 칸의 컴포넌트). 칸 수가 상한을 넘으면 넘는 칸은 0(Warning 한 번). packet마다 (프레임 번호, 칸 → 컴포넌트 handle 표)를 고리 8칸에 남긴다(editor pick 요청이 실린 packet만). 표는 마지막 `BuildVisualizerElements`가 id를 매긴 때의 것이다(요소를 낸 칸만 — 빌드와 `NoteEditorPickFrame` 사이에 World가 바뀌어 칸이 다시 쓰여도 id는 빌드 때 컴포넌트를 가리킨다, 리뷰 반영 개정 519). 찾기 API: `Optional<ObjectHandle> FindVisualizerComponent(uint64 frame, uint32 element) const` — 고리에 그 프레임이 없거나(늦은 결과) 칸이 비었으면 없음. handle이 지워진 컴포넌트면 호출자의 `World` 조회가 거른다(handle generation). 선택 외곽선(49.5절)은 인스턴스만이다 — 요소 선택 강조는 UE처럼 그 컴포넌트가 선택 색으로 다시 그린다(Strata가 `ShapeColor` 대신 선택색을 싣는 일 — 후속).
7. **시험.** RenderData: 형식 2 왕복(점 — 인스턴스·요소 섞임, 사각형 — 요소 집합, frame 64 bit), 형식 1 blob CorruptData, 요소 generation 항목 해석. Renderer: 요소 id 범위 밖 Warning·제외, 요소 id 최대 계산, hit proxy 요소 묶음(0 제외, 그룹별). WorldIntegration: visualizer id 부여(칸 + 1·상한), 고리(8칸 넘으면 가장 오래된 것 버림·없는 프레임 없음·빈 칸 없음). Sandbox GPU self-test(형식 넷): 두 Cube 장면에 wire 상자(선)·sprite 하나 — 점 picking이 선 위 픽셀에서 요소 id, Cube 뒤 World·Foreground 선은 가려짐(2), 사각형이 인스턴스 둘과 요소 둘을 모음, sprite masked 구멍은 뒤 물체.
8. **나눔.** SP-RN2c1 RenderData·결과 형식 2·해석(시험), SP-RN2c2 렌더러 hit proxy 요소 pass·셰이더 permutation·모음 CS 넓히기, SP-RN2c3 WorldIntegration id·고리·찾기 API, SP-RN2c4 GPU self-test. Strata는 c3 API로 ST9c1에 shape·billboard 선택을 잇는다.
9. **SP-RN2c4 GPU self-test(개정 519 — 49.6절 Sandbox 항목도 여기서 채운다).** Sandbox 머티리얼 장면 시험의 장면 PK다.
   - **결과 경로.** 렌더 자원 handle 표를 Inline 렌더 lane의 것으로 바꿨다(머티리얼 장면 시험 전체 — Inline이라 시험 스레드가 lane이다). 장면 PK는 그래프 실행 뒤 `RendererGpu::PostEditorPickReadbacks`를 부르고 lane `Drain`·`ReadbackReady` 통지(tag `EditorPickReadbackTag`)·`TakeReadback`·`DecodeEditorPickResult`로 결과를 받는다(호스트와 같은 길). 시험 끝에 lane `Shutdown`이 남은 handle 0을 확인한다.
   - **장면.** 카메라 +X, 256 × 256, 에디터 view 하나와 같은 카메라의 게임 view 하나. 인스턴스 여섯: 가까운 앞 상자(선택 없음, 거리 150 cm — 뒤 상자의 가린 경계가 `DeviceDepthFade` 0.01을 넘게 가려진다), 뒤 상자(선택), 마스크 판(M_Masked — 사분면 0이 구멍), 벽(엔진 기본 머티리얼 — 마스크 판·sprite 뒤), 반투명 판(M_Translucent), 그 뒤 상자(선택 + 하위 선택). 편집 수집 요소: World 선 둘(hit proxy 1 — 하나는 앞 상자 뒤), Foreground 선(hit proxy 2 — 일부가 앞 상자 뒤), World sprite(hit proxy 3 — 오른쪽 반 masked, 벽 앞), 벽 앞 World 선 하나(hit proxy 0 — 잘못 그리면 벽 대신 값이 보인다). 앞 상자 뒤 선 둘은 화면 행 가운데(± 0.5 px 여유)에 둔다.
   - **요청(둘째 프레임, 열여섯).** 점 열하나: 앞 상자 가운데(깊이), 마스크 구멍·불투명 사분면, 반투명 판이 상자를 덮는 곳, 선 A, 가려진 선 B, Foreground 선 C의 열린 곳·앞 상자가 가린 곳(인스턴스), sprite 불투명 반·masked 반, hit proxy 0 선(벽). 사각형 셋: view 전체, 앞 상자 안(뒤집힌 모서리), 빈 곳. 거부 둘: 게임 view, 출력 밖 점. 점 위치는 첫 프레임 view와 CPU 광선 교차로 고른다(5 × 5가 같은 사분면·같은 덮임).
   - **대조.** 머리(요청 번호·종류·프레임 = 판정 packet 프레임·상태), 점 지도(요소 둘레 ± 3 px 밖, CPU 참조 3 × 3이 고른 칸은 참조 인스턴스·요소 0), 가운데 칸(위 요청마다 기대 인스턴스·요소, 앞 상자 장면 깊이 = CPU view z ± 1%), 전체 사각형(CPU 참조의 확실한 인스턴스를 모두·참조에 없는 것은 없이·중복 없이, 요소 {1, 2, 3}), 앞 상자 사각형 {앞 상자}·7 × 7, 빈 사각형 없음. run 셋: 선택(반투명 허용), 반투명 허용 끔(반투명 판 칸이 뒤 상자), 선택 없음(결과가 선택 run과 같다).
   - **외곽선.** 선택 run과 선택 없음 run의 표시(RGBA8 sRGB)를 견준다: 선택 실루엣 경계(가림 없는 CPU 실루엣)에서 3 px 넘게 떨어진 픽셀은 같다, 배경에 닿은 보이는 경계는 선택색·하위 선택색(sRGB ± 2 — 3 × 3 안), 앞 상자에 가린 뒤 상자 경계는 바뀌되 선택색이 아니다(무늬). 외곽선 pass 수 `RendererGpu::LastFrameSelectionOutlinePasses`(시험·진단 — 선택이 있는 에디터 view마다 하나)가 선택 run 1, 선택 없음 run 0이다.

### 49.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 927 | 2027-01-01 | 인스턴스 묶음에서 고른 자리의 외곽선(49.11절 — 식생 FL3a1). 아직 구현하지 않았다. |
| 767 | 2026-12-27 | 섹션 결과(766)와 인스턴스 묶음의 자리(740)를 한 형식으로: 결과 형식 5(항목 texel 다섯). 두 브랜치가 형식 4를 다르게 썼으므로 번호를 올렸다. "GPU 행 → id" 버퍼는 행마다 넷(`EditorPickInstanceIdWords`)이다. |
| 766 | 2026-12-26 | 섹션 결과(688)와 지형 결과(652)를 한 형식으로: 결과 형식 4(항목 texel 셋, `terrains`와 `sections`). 지형 칸에는 섹션이 없다. 섹션을 강조한 컴포넌트는 선택 표시가 없으면 자기 외곽선 묶음 번호를 쓴다(49.10절 12). |
| 688 | 2026-12-24 | SP-RN2d 섹션(49.10절 — MeshEditor MXR15·MXR16·MXR6): hit proxy 섹션 대상과 결과 형식 3(항목 texel 셋), 인스턴스 섹션 상태(숨김·외곽선에서 빼기)와 쿠킹 `disabled` 건너뛰기, `RenderSceneSubsystem::SetEditorSections`, 장면 PK 섹션 확인·섹션 run. view가 직접 그린 Foreground 요소의 hit proxy는 메시 위에 덮는다(49.8절 2 `hitProxyOnTop`) |
| 652 | 2026-12-23 | 지형 picking·선택 외곽선(45.2.13절 TNR1e): 결과 형식 3(`terrains`), 외곽선 고유 id를 소유 Actor·직접 고른 컴포넌트마다로(표시 비트 5개), `EditorSelectionMark::SelectedComponent`. |
| 519 | 2026-12-21 | SP-RN2c4 GPU self-test(49.8절 9 — 49.6절 Sandbox 항목 포함): 장면 PK(인스턴스 여섯·편집 요소 넷·요청 열여섯·run 셋), 머티리얼 장면 시험의 handle 표를 Inline 렌더 lane 것으로(결과는 lane readback), `LastFrameSelectionOutlinePasses`. SP-RN2c 리뷰 반영: hit proxy의 Foreground도 깊이 시험(UE 수집기), sprite hit proxy 버림 1/255, 시각화 표는 빌드 때 것, id 공간은 `RenderSceneSubsystem` 것, CPU 거부 결과에도 frame, 기본 id generation 상한 2^32 − 2(요소 표지와 겹치지 않게), 용량 함수 기본 인자 없앰. 개정 518은 지형 TNR1b3b2(45장)다. |
| 514 | 2026-12-20 | 묶음 끝 쿠킹: 셰이더 상수 `point`(HLSL 예약어)를 `clickPoint`로. 같은 개정에 47.5f절 voxel 격자 원문 나누기·48.8절 include 가르기·sampler 둘, 50.6절 D3D11 FSR 거르기, 34.2절 D3D11 지형 PS forward SSR 제외·7.4절 표 밖 자원, sky light capture CS 안개 holdout 제외(GLES uniform 상한). |
| 513 | 2026-12-20 | 묶음 리뷰 반영: 모든 실패 길에서 요청마다 거부 결과(`FinishFrame`·`PostRejectedEditorPick`·RenderBase `PostReadbackResult`), 결과 텍스처가 장치 2D 상한을 넘으면 거부(49.4절). |
| 512 | 2026-12-20 | SP-RN2c 편집 요소 hit proxy(49.8절 — Strata ST9c1 요청: TriggerBox·Volume wire·화살표·billboard 고르기): 단순 요소 `hitProxy` id, 요소 색 bit 31, `SIMPLE_ELEMENT_HIT_PROXY` permutation, 모음 CS 가상 행, 결과 형식 2(packet 프레임·elements), WorldIntegration visualizer id·고리·`FindVisualizerComponent` |
| 494 | 2026-12-19 | 장 신설: UE hit proxy·선택 외곽선 확인, SP-RN2a(요청·결과·hit proxy pass·모음 CS·readback tag)·SP-RN2b(flag·선택 깊이·외곽선 합성) 세부. 구현에서 정정: 깊이는 장면 깊이 형식·1표본, 사각형 모음은 원자 연산 없는 단계 다섯(`EditorPickCompute` permutation), 선택 깊이는 따로 된 셰이더 타입·hit proxy 항목 재묶음, 반투명은 `HitProxyTranslucent` pass, 게시 API에 executed, 결과 쓰기(`EncodeEditorPickResult`), 게임 쪽 선택·찾기 API |

### 49.10 SP-RN2d 섹션 고르기·섹션 숨김·섹션 외곽선 세부(개정 688, 766, 767)

요청: MeshEditor MXR15(picking 섹션 번호)·MXR16(인스턴스별 섹션 숨김·외곽선)·MXR6(쿠킹 섹션 `disabled`). 근거 코드는 묶음 575까지의 렌더러다. 구현은 MeshEditor 단계 MX5r이다.

근거(UE 5.8). 섹션마다 hit proxy를 따로 두고 그 안에 섹션·머티리얼 번호를 넣는다(`HActor(owner, component, priority, SectionIndex, MaterialIndex)` — `StaticMeshSceneProxy.cpp:1338`, `SkeletalMeshSceneProxy.cpp:550–560`). 메시 편집기는 미리보기 컴포넌트의 네 값 `SectionIndexPreview`·`MaterialIndexPreview`(그 섹션·슬롯만 그린다 — `StaticMeshSceneProxy.cpp:784–792`, `SkeletalMeshSceneProxy.cpp:490–503`)와 `SelectedEditorSection`·`SelectedEditorMaterial`(그 섹션·슬롯만 선택 외곽선 — `StaticMeshSceneProxy.cpp:2758–2764`, `SkeletalMeshSceneProxy.cpp:689–697`)로 그린다. 스킨 메시의 쿠킹 섹션 `bDisabled`는 그리지 않는다.

1. **섹션 대상.** hit proxy pass(인스턴스)에 색 대상 `EditorHitProxySection`(RGBA8Unorm, 출력 크기, 0으로 지움)을 하나 더 둔다. 값은 R = 하위 byte, G = 상위 byte인 `섹션 + 1`(0 = 섹션 없음), B = `LOD + 1`(0 = LOD 없음 — 55.6절의 목록이 있는 인스턴스 묶음만 LOD가 있다), A = 0이다. id 대상과 같은 형식이라 네 백엔드의 렌더 대상·compute 쓰기 지원을 새로 따지지 않는다(R16Uint의 image store는 GLES 3.1 필수 형식이 아니다). 섹션 상한 65535(`MeshMaxPolygonGroups`)면 `섹션 + 1`이 16 bit에 든다.
2. **섹션 번호 넘기기.** `MeshDrawConstants.drawFlags`의 상위 16 bit에 `섹션 + 1`을 싣는다(`EditorPickDrawSectionShift` 16). 플래그는 하위 bit만 쓴다(모든 플래그가 하위 12 bit 안인지 `static_assert`로 지킨다). 하위 16 bit의 위 넷(`EditorPickDrawLodShift` 12)은 `LOD + 1`이다. LOD 번호는 8보다 작다(`RenderMaxInstanceLods`). 플래그는 하위 12 bit 안이어야 한다. 두 값의 bit는 hit proxy pass(`MeshPass::HitProxy`·`HitProxyTranslucent`) 드로우만 채우고 다른 pass는 0이다. 상수 크기는 그대로다. 묶음 key에 이미 메시와 섹션이 있어 한 드로우는 한 섹션이다. LOD 번호는 그 묶음의 첫 항목의 것이다. 서로 다른 묶음이 메시 하나를 다른 LOD 번호로 쓰면 드로우를 나눈다(hit proxy pass의 `passKey`가 `LOD + 1`이다).
3. **셰이더.** `HitProxyPixel`·`HitProxyMaterialPixel`이 `SV_Target1`에 섹션 색을 쓴다. 선택 깊이 PS(`EditorSelectionPixel`·`EditorSelectionMaterialPixel`)는 바뀌지 않는다. 단순 요소의 `SIMPLE_ELEMENT_HIT_PROXY`는 `SV_Target1`에 0을 쓴다. 그래야 섹션 위에 그린 선이 뒤 섹션 번호를 남기지 않는다. 혼합은 두 대상 모두 끈다.
4. **렌즈 왜곡.** `HitProxyDistortCompute`가 섹션 대상도 id와 같은 texel에서 `Load`하고 화면 밖은 0으로 쓴다. 섞지 않는다. 출력 `DistortedHitProxySection`(RGBA8Unorm)을 더하고 `DistortedHitProxies`에 `sections`를 둔다. `HitProxyDistortParameters`에 텍스처와 UAV를 하나씩 더하고 compute 바인딩 이름(`PipelineBindingNames`)에 새 UAV 이름을 더한다. id와 섹션이 늘 같은 자리에서 온다.
5. **결과 형식 6.** `EditorPickFormatVersion` 6, `EditorPickEntryTexels` 5다(형식 3은 지형 항목만 더한 것이고, 형식 5는 인스턴스 묶음의 자리 둘과 합친 것이다 — 45.2.13절, 55.5절). 다섯째 texel의 하위 16 bit가 `섹션 + 1`, 그 위 넷이 `LOD + 1`이다(형식 6 — 55.6절. 0 = 빈 칸·편집 요소·지형·사각형 결과). 점 결과만 섹션을 준다. 사각형은 지금처럼 인스턴스 집합이다. 결과 텍스처 높이·용량 식은 `EditorPickEntryTexels`로 센다. `EditorPickResult`에 `Array<uint32> sections`와, 칸 수가 같은 `Array<uint8> lods`(LOD가 없으면 `EditorPickNoLod` = 0xFF)를 더한다(점: 폭 × 높이, 없으면 `EditorPickNoSection` = 0xFFFF'FFFF, 사각형: 비움). 앞 형식 blob은 CorruptData다(49.8절 5와 같다).
6. **섹션 번호의 뜻.** 렌더 메시의 섹션 순서다. 보통 렌더 메시는 LOD 하나라서 결과의 LOD가 `EditorPickNoLod`이고, 호스트는 `FindInstanceLod`로 LOD를 안다. LOD를 인스턴스마다 고르는 묶음은 `lods`가 그 인스턴스를 그린 LOD다. 결과가 늦게 오는 사이 LOD가 바뀌면 인스턴스가 다시 추가돼 id generation이 다르므로 호스트가 옛 결과를 가려낸다.
7. **섹션 상태.** 인스턴스마다 섹션 순 byte 배열이다: `RenderSectionHidden = 1`(그리지 않음), `RenderSectionNotOutlined = 2`(선택 외곽선에서 뺌).
   - `RenderInstanceDesc::sectionStates`(`Span<const uint8>`)와 `SceneChangeList::sectionStateUpdates`(`RenderInstanceSectionStates{id, states}`)로 준다. 추가와 함께 줄 수 있어 LOD가 바뀐 첫 프레임에 숨긴 섹션이 비치지 않는다. 적용 순서는 `flagUpdates` 다음, 머티리얼 배정 앞이다.
   - 비었으면 상태 없음이다. 아니면 수가 메시 섹션 수와 같아야 한다. 다르면 계약 위반(Error)이고 그 갱신을 버린다(추가면 추가를 거부한다 — `sectionMaterials`와 같다). 모르는 bit(메시가 끈 bit 7 포함)도 위반이다.
   - `HasSceneChanges`에 새 목록을 더한다.
8. **저장.** 인스턴스 플래그와 행 배열은 늘리지 않는다. 행마다 있는 섹션 판정 `RenderScene::SectionState`(byte 셋)의 빈 넷째 byte `flags`에 둔다. 크기가 그대로라 게임에서도 비용이 없고, 행을 지우거나 다시 쓰면 함께 사라진다. 쿠킹 `disabled`는 같은 byte의 bit 7(`SectionDisabledByMesh`)이고 인스턴스를 추가할 때 메시에서 옮긴다. 갱신은 이 bit를 지우지 않는다.
9. **숨김이 빠지는 자리.** `RebuildDrawItems`가 숨긴 섹션을 반복 맨 앞에서 건너뛴다. 항목이 하나도 생기지 않으므로 깊이·velocity·base·그림자·custom depth·wireframe·hit proxy·선택·반투명 그림자·voxel cone tracing에서 함께 빠진다(모두 `DrawItems(row)`만 읽는다). 셰이더는 바뀌지 않는다. 메시 섹션을 직접 읽는 새 경로는 `SectionState::IsDrawn`을 본다. 숨김은 GPU 행을 바꾸지 않아 `DirtyFrame`이 그대로이므로, voxel cone tracing은 숨김이 올리는 `ShapeFrame`도 보고 그 행의 값(변환·메시·section 해시)을 다시 견준다(`MakeVoxelRowPose`·`VoxelRowTracker` — 36.7.3절, 인스턴스 묶음은 `VoxelGroupTracker` — 55.5절). 머티리얼 배정이 만든 depth 항목의 바뀜도 여기서 잡힌다. 배정은 그대로인데 머티리얼 자신의 상태가 바뀐 것(셰이더 컴파일이 끝남, 블렌드 바뀜)은 `RenderMaterialTable::Revision`으로 안다.
   - 숨긴 섹션은 WPO 최대 변위·하늘 섹션 수·빠진 기본 머티리얼 수·대기 수에 세지 않는다. 머티리얼 사용 수는 그대로다(다시 보이면 바로 쓴다). `SectionState`는 직전 값을 지켜 다시 보일 때 같은 로그를 되풀이하지 않는다.
   - 숨김이 바뀐 행은 `RebuildDrawItems` 뒤 `shapeFrame_[row] = frame`으로 그림자 캐시를 무효화한다. 최대 WPO 변위가 바뀌면 머티리얼 배정처럼 `MarkDirty`도 한다(그 값이 GPU Scene 항목에 있다 — 53.5절). 외곽선 bit만 바뀌면 둘 다 하지 않는다. 값이 같은 갱신은 아무것도 하지 않는다.
   - bounds는 줄이지 않는다(UE도 컴포넌트 bounds 그대로다).
10. **외곽선.** 선택 묶음(`AppendEditorBatches`의 `selectionBatches`)을 만들 때 `RenderSectionNotOutlined` 섹션의 항목을 뺀다. `AppendInstanceBatches`에 건너뛸 섹션 bit 인자를 더하고 선택 묶음만 그 값을 준다(기본 0 — 다른 호출은 그대로다). hit proxy 묶음은 빼지 않는다(외곽선이 없는 섹션도 고를 수 있다). 외곽선은 지금처럼 `RenderInstanceEditorSelected`·`Subdued`가 켜진 인스턴스만 그린다.
11. **쿠킹 `disabled`(MXR6).** `RenderMeshSection`에 `bool disabled = false`를 더하고 `FillCommon`(`MeshRenderDescCommon.h` — 메시 → `RenderMeshDesc`)가 `MeshRenderSection::disabled`를 옮긴다. `RebuildDrawItems`가 숨긴 섹션과 같은 자리에서 건너뛴다. 런타임에도 뜻이 있다(에디터 전용이 아니다). 섹션 번호와 머티리얼 수는 바뀌지 않는다.
12. **WorldIntegration.** `RenderSceneSubsystem::SetEditorSections(ObjectHandle component, const EditorSectionView& view)`이다. 값은 UE 네 값과 숨길 섹션 목록이다.

    ```cpp
    struct EditorSectionView {
        int32 lod = -1;              // 아래 섹션 번호가 속한 LOD(-1 = 가리지 않음)
        int32 isolatedSection = -1;  // 이 섹션만 그린다(-1 = 모두)
        int32 isolatedMaterial = -1; // 이 머티리얼 슬롯을 쓰는 섹션만 그린다
        int32 selectedSection = -1;  // 이 섹션만 외곽선
        int32 selectedMaterial = -1; // 이 슬롯을 쓰는 섹션만 외곽선(있으면 selectedSection보다 먼저 — UE)
        Span<const uint32> hiddenSections; // 더 숨길 섹션(칠하기의 "묶인 섹션 숨기기")
    };
    ```

    - 서브시스템이 지금 LOD의 섹션 → 슬롯 표로 섹션 상태를 만든다. 인스턴스가 다시 추가될 때마다(LOD·메시 바뀜) 다시 만들어 `RenderInstanceDesc::sectionStates`에 싣는다. 그래서 슬롯 강조·격리는 LOD가 바뀌어도 이어진다.
    - `selectedSection`·`selectedMaterial`이 있으면 `RenderInstanceEditorSelected`를 함께 켠다. `SetEditorSelection` 값과 따로 두고 합쳐 보낸다. 선택 표시가 있으면 그 표시의 외곽선 묶음을 쓰고, 없으면 강조한 컴포넌트가 묶음 하나를 쓴다(45.2.13절 — 맞닿은 다른 선택과 번호가 다르다). 범위 밖 섹션은 고른 섹션이 없는 것이다(외곽선 없음). 범위 밖 격리는 아무 섹션도 그리지 않는다(UE와 같다 — 다른 번호는 모두 거른다).
    - `lod`가 있으면 섹션 번호 셋(`isolatedSection`·`selectedSection`·`hiddenSections`)은 그 LOD를 그릴 때만 쓴다. 새 LOD를 기다리며 앞 LOD를 그리는 동안에는 격리·숨김이 없고, 강조한 섹션의 외곽선도 없다. 슬롯 값은 그대로 쓴다.
    - `FindInstanceLod(instance)`는 그 인스턴스가 지금 그리는 LOD다. 호스트가 picking 섹션 번호의 LOD를 가릴 때는 `FindPickedInstanceLod(frame, instance)`를 쓴다. LOD가 바뀌어도 id가 그대로일 수 있어(EngineRuntime 30.9.7절), 그 프레임 뒤에 메시가 바뀌었으면 비어 있다.
    - 기본값을 주면 지운다. 지운 컴포넌트의 항목은 선택 표처럼 정리한다.
13. **비용.** 섹션 대상과 왜곡 복사는 picking 요청이 있는 프레임의 에디터 view에만 있다. 요청이 없으면 0이다.
14. **Polyte(개정 724).** Polyte로 그린 인스턴스도 같은 결과를 낸다. 표 `PolyteSections`의 줄에 숨김과 외곽선 bit를 함께 올리고(Polyte 6.3절), 집기 PS가 삼각형의 섹션 번호로 섹션 대상을 쓴다(Polyte 5.8.3절). 외곽선 bit만 바뀐 갱신도 그 행을 `ChangedSectionRows()`에 넣는다. 입자 인스턴스는 섹션이 없으므로 섹션 상태를 주면 계약 위반이다. 섹션 상태로 거르는 편집 pass도 입자는 모두 그리고, 집기는 섹션 없음(0)을 쓴다.

**시험.**

- RenderData: 형식 5 왕복(점 — 섹션·빈 칸·요소·지형 섞임, 섹션 65534), 사각형의 `sections` 비움, 앞 형식 blob CorruptData, 지형 항목의 섹션 거부, `HasSceneChanges`.
- Renderer(`RenderScene`): 숨긴 섹션의 항목 없음과 나머지 섹션 번호 유지, 추가와 함께 준 상태, 수가 다르거나 모르는 bit면 거부, 같은 값은 재작성 없음, 숨김은 `ShapeFrame`을 올리고 외곽선 bit는 올리지 않음, 숨긴 WPO 섹션이 최대 변위에서 빠짐, 행 제거·재사용 뒤 상태 없음, `disabled` 섹션, 모든 섹션 숨김(항목 0). 묶음: 선택 묶음만 `NotOutlined`를 뺀다. `drawFlags` 상위 bit는 hit proxy pass에만 있다.
- WorldIntegration: 네 값의 조합, 슬롯 격리·강조가 LOD 바뀜에 이어짐, 범위 밖 값, `SetEditorSelection`과 합침, 강조한 컴포넌트의 외곽선 번호, 지우기, 지운 컴포넌트, 다른 LOD의 섹션 번호, `FindInstanceLod`(기다리는 동안 앞 LOD, 빠진 인스턴스).
- Polyte: 섹션 상태 표의 숨김과 외곽선 bit, 올릴 구간(`PolyteSectionTable_SectionStates`). Sandbox 장면 PY의 "hidden and not outlined sections" 그림이 보통 메시의 집기, 섹션, 선택과 대조한다.
- Sandbox GPU self-test(장면 PK, 형식 넷): 섹션 둘인 메시에서 점 picking의 섹션 번호, 섹션 위 편집 선은 섹션 없음, 숨긴 섹션 자리는 뒤 물체와 그 섹션, 고른 섹션만 외곽선, 렌즈 왜곡을 켠 view에서 id와 섹션이 같은 칸.

**UE와 다른 점.** UE는 섹션마다 hit proxy 객체를 새로 만들어 proxy를 다시 만든다. Rocks는 인스턴스 id와 섹션 번호를 따로 쓰고 인스턴스를 다시 만들지 않는다. 결과는 같다.

### 49.11 인스턴스 묶음에서 고른 자리의 외곽선 세부(개정 927)

`SetEditorSelection`은 컴포넌트를 통째로 표시한다. 식생이나 인스턴스 메시는 컴포넌트 하나가 수만 개라, 하나를 고르면 그 하나만 표시할 길이 필요하다. 집기는 이미 자리와 세대까지 준다(55장, 개정 740). 이 절은 그 반대쪽이다. UE는 ISM의 선택 비트(`SelectedInstances`)를 인스턴스마다 GPU Scene에 올린다.

**켜기.** `RenderSceneSubsystem::SetEditorSelectedInstances(component, ids)`(편집기 전용)다. `ids`는 `PrimitiveInstanceId`(자리와 세대)의 목록이고, 부를 때마다 그 컴포넌트의 목록 전체를 바꾼다. 비면 모두 끈다. 저장하지 않고 되돌리기에도 없다.

- 세대가 맞지 않는 자리는 표시하지 않는다. 인스턴스를 지우고 그 자리에 다른 것이 와도 표시가 옮겨 붙지 않는다. 인스턴스 전체를 다시 넣으면 세대가 모두 바뀌므로 부른 쪽이 새 목록을 준다.
- **전체 선택이 먼저다.** `SetEditorSelection`이 켜져 있으면 모든 인스턴스를 표시하고, 아니면 이 목록만 표시한다. 하위 선택색(`Subdued`)은 전체에만 있다.
- 외곽선 묶음 번호는 컴포넌트마다 하나다. 고른 인스턴스 둘이 화면에서 겹치면 사이에 선이 없다. 번호가 28개뿐이라 인스턴스마다 주지 않는다.

**보내기.** `SceneChangeList::instanceSelections`(`RenderInstanceSelectionUpdate{id, slots, generations}`)를 새로 둔다. 묶음 하나의 고른 자리 전체다. `RenderInstanceGroupUpdate`에 싣지 않는다. 그 갱신은 가상 텍스처를 다시 그리게 하고 모양이 바뀐 것으로 다뤄지기 때문이다.

- 적용 차례는 묶음 갱신 뒤다. 한 packet에 묶음 하나의 것은 하나다. 자리 번호가 `slotCount` 이상이면 계약 위반으로 세고 버린다. 빈 자리나 세대가 다른 자리는 조용히 건너뛴다.
- 다음 때에는 목록이 바뀌지 않았어도 다시 보낸다: 렌더 인스턴스를 새로 만들었을 때, 그 묶음의 갱신에 `all`이 있을 때. 받아들여지지 않은 packet의 것도 다시 보낸다.
- `HasDrawnSceneChanges`에는 넣지 않고 `HasSceneChanges`에만 넣는다. 화면은 다시 그려야 하지만 path tracing의 누적은 이어져야 한다.

**장면.** `RenderInstanceGroup`이 chunk마다 고른 자리의 bit 64개와 고른 수를 갖는다. 고른 것이 없으면 배열을 두지 않는다.

- 자리를 비우거나(`emptied`), `Reset`으로 새 인스턴스가 오거나, `all`로 모두 바꾸면 그 자리의 bit를 지운다.
- 선택이 바뀐 자리는 별도 배열과 별도 프레임 번호(`SelectionSlots(frame)`)에 두고 `GpuScene`만 `ChangedSlots`와 함께 읽는다. `ChangedSlots`에 붙이면 두 가지가 틀린다. 끝에 붙인 자리를 `ValueSlots`가 값이 바뀐 자리로 읽어 가상 그림자 페이지를 버린다. 프레임 번호를 지금으로 바꾸면 비우지 않은 지난 프레임의 자리와 모양 변경이 되살아난다. distance field, Radia, voxel 추적도 `ChangedSlots`를 읽으므로 나누면 그쪽의 헛일도 없다.
- `GpuScene`이 그 프레임에 이 행을 들르게 하되 `MarkRowShape`와 `MarkAllChanged`는 부르지 않는다. 뒤의 것은 묶음의 모든 행을 다시 올린다.
- 이전 변환, chunk 상자, `shapeFrame`은 건드리지 않는다. 그래서 선택만 바뀐 프레임에는 velocity가 생기지 않고, 그림자 캐시와 가상 그림자 페이지와 가상 텍스처가 무효가 되지 않는다.
- GPU Scene 행의 표시는 행마다 정한다: `GpuSceneInstanceFlagEditorSelected` = 전체 선택이거나 그 자리의 bit. 라이트맵 밀도 보기도 이 비트를 읽으므로 고른 인스턴스만 선택색이 된다.
- 장면 행의 표시(`RenderInstanceEditorSelected`)는 켜지 않는다. 외곽선 묶음 번호는 싣는다. "일부만 고름"은 `RenderInstanceGroup::SelectedCount()`가 0보다 큰 것으로 안다. 표시 32비트는 모두 쓰고 있어 새 비트를 두지 않는다.

**그리기.** 선택 pass는 고른 인스턴스만 후보로 넣는다. 정점 단계에서 버리면 하나를 골라도 그 묶음의 보이는 정점을 모두 돌린다.

- `AppendEditorBatches`가 고른 행을 모을 때 일부만 고른 묶음도 넣는다. view마다 `VisibleInstances` 하나(`selectedInstances`)를 만들어 `DrawRows::instances`에 넘긴다. 셰이더는 바뀌지 않는다.
- `DrawRows`를 만드는 곳은 둘이다: `SplitListRows`(Polyte)와 묶음을 붙이는 lambda(보통 메시). 집기와 선택이 같은 코드를 쓰므로, 선택일 때만 두 곳 모두 `selectedInstances`를 쓰게 인자로 나눈다. 한쪽만 바꾸면 그쪽이 묶음 전체의 외곽선을 그린다. 집기의 목록은 그대로다.
- 일부만 고른 묶음은 보이는 chunk마다 `slots`에 고른 bit를 곱하고, 0이 된 chunk는 뺀다. 남은 것이 없으면 그 행을 뺀다. 전체를 고른 묶음은 보이는 목록을 그대로 옮긴다. 목록에 없는 묶음은 모두 그리는 것으로 다뤄지므로, 넘기는 묶음 행은 모두 목록에 있어야 한다.
- 후보 번호(`firstInstance`)는 남은 chunk에서 다시 센다. 번호는 `slots`가 아니라 점유한 자리로 센다(`VisibleInstanceChunk`).
- LOD 목록(`DrawRows::lods`)은 행과 chunk 번호로 찾으므로 그대로 쓴다. 인스턴스마다 LOD가 달라도 각자의 LOD로 그린다.
- 보통 메시(`AppendInstanceBatches`)와 Polyte(`AppendPolyteListRows`의 `RowInstances`)가 같은 목록을 읽는다.

**가상 텍스처.** 가상 텍스처에만 그리는 물체는 고르면 편집 화면에 보이고 먼저 다시 그린다(`VirtualTexturePrimitives.cpp`의 `IsHidden`, `IsEdited`). 일부만 고른 묶음은 고르지 않은 것으로 본다. 보이게 하면 묶음 전체가 갑자기 나타난다. 숨은 묶음에는 외곽선도 없다. 숨은 행은 `RenderInstanceVisible`이 꺼져 `visibleRows`에 들지 않고, 같은 까닭으로 뷰포트에서 집히지도 않는다. 숨길 물체를 보이는 view에서는 다른 묶음과 같이 집히고 외곽선도 나온다.

**시험.** 렌더러 단위 시험: 고른 자리만 후보에 듦(보통 메시와 Polyte), LOD가 섞인 묶음, 화면 밖의 고른 자리, 전체와 일부를 함께 켬, 비운 자리를 다시 씀, `all` 뒤, 세대가 다른 자리, 선택만 바뀐 프레임에 `shapeFrame`과 이전 변환과 가상 텍스처가 그대로임, WPO와 custom data를 쓰는 묶음에서 선택만 바꾼 프레임에 `VirtualShadows().Invalidations()`가 비어 있음, 변환이 바뀐 바로 다음 프레임에 선택만 바꾸면 `ShapeChanges`와 이전 변환이 비어 있음, 고른 행과 고르지 않은 행이 섞인 화면에서 집기 묶음(`hitProxyBatches`)이 그대로임. WorldIntegration: 렌더 인스턴스를 다시 만든 뒤와 거부된 packet 뒤에 다시 보냄. Sandbox 장면 PK에 묶음 하나와 고른 자리 둘을 더해 외곽선이 그 둘레에만 있음을 확인한다.
