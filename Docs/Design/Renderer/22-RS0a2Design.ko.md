# 렌더러(Renderer) 설계 — 22. RS0a2 설계

[목차](README.ko.md)

## 22. RS0a2 설계(개정 21–22, 2026-11-29)

17.2절 RS0a의 나머지(21.10절 순서)인 렌더러 런타임의 구현 설계다. RS0a1(21장 — 셰이더 타입·정점 입력·공급 함수)은 끝났다. RS0a2는 머티리얼 없이 장면을 받아 depth·velocity·HZB를 만든다. 색(base pass)·머티리얼·화면 연결은 RS0b다. 결정은 권장안으로 확정했다(22.10절). 개정 22는 교차 리뷰(막는 문제 2·중요 6·사소 8)를 반영했다.

### 22.1 하위 단계

| 단계 | 내용 | 완료 기준(17.2절 RS0a) |
|---|---|---|
| RS0a2a | `RenderData` 값 타입(22.2절), `RenderIdAllocator`, `Renderer` 모듈 골격(엔진 묶음 등록), `RenderScene`(변경 목록 적용·이전 변환 — 22.3절), 렌더 메시 표(22.5절 CPU), 그리기 항목 캐시(22.3절) | (a) 같은 변경 목록 열 → 같은 장치 호출 열(기록 backend), 적용 순서 |
| RS0a2b | `RenderView`·`ViewHistory`(22.4절), 가시성 V1(22.6절), `View`·`Scene` 공유 slot 등록과 채우기(22.8절) | (b) 가시 집합 = CPU 참조 |
| RS0a2c | `GpuScene`(22.7절 — 행 배정·격리·변경 행 업로드), `InstanceIndices` 묶음, 메시 GPU 자원 import·정점 배치(22.5절) | (c) GPU Scene 행 재사용이 slot GPU 완료 gate 전에는 없음 |
| RS0a2d | depth prepass·velocity·HZB pass(22.9절), `HzbBuildCompute` 셰이더 타입, Sandbox `--renderer-self-test`(22.11절) | (e) reversed-Z·앞면·velocity 부호, RenderBase 10.5절 RS0 기준, 17장 공통(lane·인라인 결과 동일, 검증 계층 오류 0) |

화면 연결(Sandbox `--engine` 화면을 Renderer pass로 바꾸기)·tone map 연결·공용 기본 정점 stream(머티리얼 pass만 쓴다)은 RS0b다(17.2절 표를 함께 고친다 — 결정 RA1).

### 22.2 `RenderData` 값 타입

게임 lane이 만들고 프레임 packet으로 넘기는 값이다(4.2절). 프레임 packet(`RendererFramePacket`)을 `ROCKS_LANE_TRANSFERABLE`로 등록하고 나머지 값은 packet 안에서 넘는다(RenderBase 5.2절 — 객체 참조·이벤트 필드 없음, 개정 23). 가변 목록은 프레임 arena의 `Span`이다.

- **장면 id.** `RenderSceneId`는 (SessionId, WorldEpoch, 장면 번호)다(계획 11.4절·4.2절의 id domain). 프레임 packet이 장면 id를 싣고, 렌더러는 장면 id마다 `RenderScene`·`ViewHistory`를 둔다(Editor World와 Tryout World가 섞이지 않는다 — 결정 RA2).
- **id.** `RenderInstanceId`·`RenderMeshId`·`ViewId`는 `SlotHandle`(index + generation, 1부터)이다. 게임 lane의 `RenderIdAllocator`가 예약하고 해제한다. Core `SlotArray`는 해제 즉시 같은 index를 다시 주므로(LIFO) 할당기는 **보류 해제 목록**을 둔다: 해제한 index는 그 해제를 실은 프레임 packet을 제출한 뒤(`SubmitFrame` 다음)에야 할당 가능 목록으로 옮긴다. 그래서 같은 packet 안에 "제거한 index의 새 추가"가 없다(인스턴스는 있더라도 generation이 달라 적용 순서 제거 → 추가로 안전하다. 메시는 추가 → 제거 순서라 같은 index 재추가가 계약 위반이므로 보류 해제가 반드시 필요하다). id index 상한은 `RenderIdIndexLimit`(2^24)이고 할당기는 넘으면 `CapacityExceeded`, 렌더러는 넘는 index의 명령을 계약 위반으로 무시한다(장면·메시 표가 잘못된 index로 커지지 않는다 — 개정 23). 해제 확정은 보류 목록을 정렬해 할당 가능 목록과 한 번에 merge한다(대량 해제에도 선형).
- **`RenderMeshDesc`**(22.5절): 정점 stream 목록, index 버퍼, section 목록, local bounds(상자 중심·반 크기, 구 반지름), `texCoordCount`.
- **버퍼 참조(개정 23).** `RenderData`는 장치 모듈에 의존하지 않는다(3.2절 — MaterialSchema 같은 쿠킹 도구가 RenderData를 쓴다). 그래서 버퍼 참조는 RenderBase `RenderHandle`이 아니라 같은 slot 값의 `RenderBufferRef { SlotHandle slot; }`이고, 렌더러가 `RenderHandle{ref.slot}`으로 바꾼다(게임 lane은 `RenderLane::ReserveHandle`이 준 handle의 slot을 담는다).
- **`RenderInstanceDesc`**: `kind`(RS0은 `StaticMesh`만), `mesh`(`RenderMeshId`), `localToWorld`(double 4×4 — 행 벡터 `p·M`, cm), `actorWorldPosition`(double3 — UE `ActorWorldPosition`), `flags`(`CastShadow`·`Movable`·`Visible`), `maxDrawDistance`(cm, 0 = 무한).
- **`RenderInstanceTransform`**: `id`, `localToWorld`, `actorWorldPosition`, `teleport`(true면 이전 = 현재 — 4.2절).
- **`SceneChangeList`**: `meshAdds`·`removes`·`adds`·`transforms`·`flagUpdates`·`meshRemoves`. 적용 순서는 이 순서다: 메시 추가 → 인스턴스 제거 → 인스턴스 추가 → 변환 갱신 → 플래그 갱신 → 메시 제거(인스턴스가 쓰던 메시를 같은 프레임에 지우는 경우를 받는다).
- **`ViewDesc`**: `id`, `cameraLocation`(double3), `cameraRotation`(`Rotator<double>` — UE pitch·yaw·roll 도), `projection`(Perspective·Orthographic), `horizontalFov`(라디안 — 원근), `nearPlane`(cm — 원근), `orthoWidth`·`orthoNearPlane`·`orthoFarPlane`(cm — 직교, 기본 UE `OrthoNearClipPlane` 0·`OrthoFarClipPlane` 2,097,152), `renderSize`·`bufferSize`(픽셀 — buffer ≥ render)·`viewRectMin`, `time`·`realTime`·`deltaTime`(초), `cut`(첫 프레임·카메라 컷), `cullingSign`(RS0은 +1만 — 22.4절), `preExposure`(RS0은 1).
- 프레임 packet: `RendererFramePacket { RenderSceneId scene; SceneChangeList changes; Span<const ViewDesc> views; }`. 장면 하나에 view 여럿(5.1절 `ViewSet`)이다.

### 22.3 `RenderScene`과 그리기 항목 캐시(RS0a2a)

- 렌더 lane 소유 SoA 표다. 행 = `RenderInstanceId.index`(빈 행은 alive 0). 칸: generation, alive, mesh, 현재·이전 local-to-world(double), actor 위치(double3), flags, world bounds(메시 local bounds × 변환 — UE `FBoxSphereBounds::TransformBy` 식, Core `TransformBoxSphereBounds`: World `TransformComponentBounds`의 식을 Core `BoxSphereBounds.h`로 옮겨 World·렌더러가 같이 쓴다 — 개정 23), 행렬식 부호, GPU Scene 행(22.7절), `dirtyFrame`, 그리기 항목 키.
- **적용.** 22.2절 순서, 목록 순서대로다. 같은 프레임 같은 id 갱신이 둘이면 뒤가 이긴다. generation이 다르거나 없는 id에 대한 명령, 살아 있는 인스턴스가 쓰는 메시의 제거는 계약 위반이라 그 명령만 무시하고 Log Error다(게임 lane 버그를 드러낸다 — 메시는 남는다).
- **이전 변환(리뷰 B1).** 변환 갱신을 받은 행은 이전 = 직전 현재, 현재 = 새 값이고 **직전 이동 목록**(이번 프레임)에 넣는다. 다음 프레임 적용 끝에 직전 이동 목록에 있었고 이번에 갱신이 없는 행은 이전 = 현재로 바꾸고 `dirtyFrame`을 표시한다(GPU 항목 4–7을 다시 올린다 — UE도 움직인 다음 프레임에 GPU 갱신을 강제한다, `R/RendererScene.cpp:3329–3336`). 전수 순회 없이 목록만 본다. `teleport`와 추가된 행은 이전 = 현재다. 추가와 같은 packet의 변환 갱신은 보통 갱신이라 이전 = 추가 값이다(UE와 같다 — `RendererScene.cpp`의 추가 `UpdateTransform(cur, cur)` 뒤 같은 batch `UpdatedTransforms`가 이전을 옛 값으로 덮는다). 같은 프레임 갱신이 둘 이상이면 이전은 프레임 시작의 현재이고, 그 가운데 `teleport`가 하나라도 있으면 그 프레임의 뒤 갱신도 이전 = 현재다(개정 23).
- **그리기 항목 캐시(4.2절, 17.2절).** 인스턴스마다 pass별 그리기 항목 키를 추가·메시 교체·행렬식 부호가 바뀔 때만 다시 만든다. RS0a2의 키는 (pass, 메시, 컬 방향)이다(머티리얼이 오면 셰이더 집합·상태 묶음이 더해진다 — RS0b). 프레임마다 묶음은 가시 목록과 이 키로 만든다(22.7절).
- **적용 단위(개정 23).** 렌더러는 packet의 장면 행·메시 표 용량을 먼저 확보하고 적용한다(할당 실패면 packet 전체가 바뀌지 않는다 — 메시 desc 목록 복사의 할당 실패만 앞선 메시 추가가 남는다). 프레임 번호는 1부터 단조 증가하고 장면은 같거나 작은 번호를 거부한다.
- **결정성.** 적용·가시성·묶음은 행 번호 순이다(해시·포인터 순서를 쓰지 않는다). 같은 packet 열이면 같은 장치 호출 열이다(완료 기준 (a)).

### 22.4 `RenderView`·`ViewHistory`(RS0a2b)

- 투영의 검사와 view·clip 행렬, 절두체는 RenderData의 `ViewFrustum.h`(`ValidateViewProjection`, `TryMakeViewToClip`, `TryMakeViewFrustum`)가 만든다. 텍스처 스트리밍이 렌더러 없이 같은 절두체를 쓴다([텍스처 스트리밍](../TextureStreaming/05b-ShadersAndVisibility.ko.md) 5.8.2절).
- `RenderView`는 `ViewDesc`에서 만든다. 좌표는 UE와 같다(1절): translated world = world − 카메라 위치(PreViewTranslation = −카메라), view 공간 +X 오른쪽·+Y 위·+Z 전방.
  - `translatedWorldToView` = `MakeViewRotation(cameraRotation)`(Core `MatrixFactory`). `translatedWorldToCameraView` = 같은 값(일반 view — 그림자 view만 다르다).
  - `viewToClip`: 원근은 `TryMakePerspective(horizontalFov / 2, renderSize.x, renderSize.y, nearPlane)`(reversed-Z 무한 원평면 — UE `FReversedZPerspectiveMatrix`). 직교는 `TryMakeOrtho`(reversed-Z, `orthoWidth`·`renderSize` 비율·`orthoNearPlane`·`orthoFarPlane` — UE `FReversedZOrthoMatrix`).
  - jitter는 RS0에서 0이다(TAA RS6). `translatedWorldToClip`·`…NoJitter`를 둘 다 채운다. 역행렬은 double로 계산해 float로 내린다.
  - 카메라 위치는 double-float로 나눈다: high = float(v), low = float(v − high)(성분마다 — UE `FDFScalar`와 같다, `SplitDoubleFloat`).
  - FOV 칸: 원근은 `fieldOfView` = (horizontalFov, 2·atan(tan(horizontalFov/2)·h/w)), `tanAndInvTanHalfFov` = (tan x, tan y, 1/tan x, 1/tan y). 직교는 UE처럼 tan·역수 1, fieldOfView 0(`GetTanAndInvTanHalfFOV`). 1인칭 칸은 장면 값·scale 1(1인칭 기능 전).
  - 그 밖의 `View` 칸은 21.8절 그대로다(`temporalAaParams` (0, 1, 0, 0), `resolutionFraction` (1, 1), 노출 1, mip bias 0, 미분 배율 1, `stateFrameIndex`·`frameIndexMod8` = 렌더러 프레임 번호).
- **`cullingSign`.** `ViewDesc`는 rotator만 받아 거울 변환을 표현하지 못한다. RS0은 +1만 받고, −1이면 계약 위반으로 그 view를 그리지 않고 Log Error다(거울 view — planar 반사 — 단계에서 view 행렬 입력과 함께 연다).
- **`ViewHistory`**는 (장면 id, `ViewId`)를 키로 렌더러가 갖는다. 담는 것: 직전 view 행렬 묶음, 직전 카메라 DF, 직전 `time`·`realTime`, 직전 HZB(RS4가 쓴다 — RS0a2는 만들어 두기만), 직전 렌더 프레임 번호.
  - 이전 값이 이번 값과 같아지는 경우(이전 = 현재): 처음, `cut`, 직전 렌더 프레임 ≠ 이번 − 1(view가 몇 프레임 빠졌다 돌아옴 — 리뷰 M4).
  - 크기가 바뀌면 이전 행렬은 두고 크기에 묶인 history(HZB)만 버린다(UE도 history 텍스처만 버린다).
  - 마지막으로 온 뒤 장면 적용이 `ViewHistoryIdleFrames`(= 프레임 slot 수 + 1)번을 넘으면(IdleFrames + 1번째 적용에서) history를 버린다(GPU 자원은 lane Retire).
- **구현 세부(개정 24).**
  - `Renderer`는 `RendererDesc { WorkerScheduler& scheduler; uint32 frameSlots; }`로 만든다. `frameSlots`는 렌더 lane과 같은 값(`MinFrameSlots`–`MaxFrameSlots`)이고 `ViewHistoryIdleFrames`·GPU Scene 격리(22.7절)가 쓴다. 범위 밖이면 Fatal(호스트 구성 오류).
  - **`ViewDesc` 검사.** 다음 위반은 그 view만 그리지 않고 Log Error다(장면 변경은 적용한다): null `ViewId`, 같은 packet 안 같은 `ViewId`, `renderSize` ≤ 0, `viewRectMin` < 0, `viewRectMin + renderSize` > `bufferSize`, 유한하지 않은 카메라 위치·회전·시간, `cullingSign` ≠ +1(RA9), `preExposure` ≤ 0. 원근은 `horizontalFov` ∈ (0, π)·`nearPlane` > 0, 직교는 `orthoWidth` > 0·`orthoFarPlane` > `orthoNearPlane` ≥ 0.
  - **직전 프레임 판정.** `ViewHistory`의 "직전 렌더 프레임"은 그 장면의 적용 번호(`RenderScene::ApplyCount`)다(packet 하나에 장면 하나라 렌더러 프레임 번호는 장면이 여럿이면 장면마다 연속이 아니다). 버림 기준 `ViewHistoryIdleFrames`도 장면 적용 수다. 장면을 버리면 그 장면의 history도 버린다.
  - **프레임 결과.** `ApplyFrame`은 장면 변경 적용 뒤 view마다 `RenderView`(double 행렬·frustum), `ViewConstants` CPU 값(이전 칸은 `ViewHistory`), 가시 행 목록을 만든다(packet view 순서). 상수 블록 `Commit`·`SharedConstantBindings` 묶기는 pass와 함께 RS0a2d다(장치 없이 시험하도록 CPU 값과 GPU 올리기를 나눈다). `SceneConstants.instanceCount`는 GPU Scene(RS0a2c)이 채운다.
  - 행렬 변환: double 행렬을 그대로 float로 내린다(원소마다 가장 가까운 값). 역행렬은 double `TryInverse`다. 검사를 통과한 극단 입력(아주 작은 화각·near·폭, 아주 큰 폭)으로 투영·역행렬·frustum 평면이 유한하지 않으면 그 view를 계약 위반으로 뺀다(`MakeRenderView`가 `Result` — 게임 lane 입력 하나로 렌더 lane을 멈추지 않는다).
  - history 반영: packet의 모든 view가 만들어진 뒤 한꺼번에 반영한다(중간 할당 실패면 바꾸지 않는다). 같은 packet에 같은 `ViewId`가 다시 오면 앞 view의 검사 결과와 상관없이 뒤 view를 뺀다.

### 22.5 렌더 메시(RS0a2a CPU·RS0a2c GPU)

- 렌더러가 `RenderMeshId` → `RenderMesh` 표를 갖는다(장면들이 같이 쓴다). `RenderMeshDesc`:
  - 정점 stream 목록 `{RenderBufferRef buffer, offset, stride, VertexFormat, location}` — location 표는 21.5절(0 위치 필수, 1 tangent, 2 법선, 3–6 UV 쌍, 7 색).
  - index 버퍼 `{RenderBufferRef, offset, IndexFormat}`, section `{firstIndex, indexCount}` 목록, local bounds, `texCoordCount`(0–8).
- 쿠킹 정적 메시(`StaticMeshRenderLod`)를 이 desc로 바꾸는 함수 `MakeStaticMeshRenderDesc(lod, bulkBuffer)`를 둔다(한 bulk 버퍼 안 stream offset — `MeshRenderStream`). bulk 버퍼 업로드는 게임 lane이 `RenderLane::PostResource`로 한다(TextureRenderCache와 같은 방식). 컴포넌트 연결(StaticMeshComponent → 변경 목록)은 CR12·RS0b다(결정 RA7).
- **수명.** 그리기마다 메시 버퍼를 그래프 `ImportBuffer`로 lease해 쓴다. handle이 Pending·Failed이면(`NotFound`) 그 메시의 그리기를 건너뛰고, 상태가 바뀔 때마다 메시마다 한 번 Warning(Pending → Failed는 Error)이다. 게임 lane은 `meshRemoves`를 실은 packet을 제출한 뒤 버퍼를 `Retire`한다(lane FIFO라 제거가 먼저 적용된다).
- **정점 배치.** pass·메시마다 `VertexLayout`을 만든다(RenderBase 10.6절 (3) — desc에 넣지 않는다). 위치 전용 pass는 location 0 stream 하나다. 그리기는 `DrawIndexed`(base vertex·base instance 0 — Graphics 계약)라서 stream마다 정점 버퍼 offset으로 묶는다.

### 22.6 가시성 V1(RS0a2b)

- 5.3절 V1: world bounds 상자를 view frustum과 최대 그리기 거리로 판정한다. **UE 기본처럼 상자만 본다**(구 판정 먼저 하지 않음 — `R/SceneVisibility.cpp:351, 3911`, 리뷰 M1). 평면: 원근은 옆 넷(무한 원평면이라 far 없음), 직교는 옆 넷 + far(UE 주 view처럼 near 평면은 넣지 않는다 — `SceneView.cpp:807` `GetViewFrustumBounds(…, false)`, 개정 24). 평면은 행 벡터 규약 `translatedWorldToView × viewToClip`에서 뽑고(UE `GetViewFrustumBounds`) Core `ConvexVolume`·상자 겹침(`Shapes.h`)을 쓴다(공용 기능 재사용).
- 최대 그리기 거리: bounds 원점과 카메라의 거리 > `maxDrawDistance`면 버린다(UE `R/SceneVisibility.cpp:1011–1029` — fade는 없다).
- 판정은 카메라 상대 double이다(큰 월드에서 경계 물체를 float 오차로 버리지 않게). 경계(거리 = 0)는 보인다로 친다("가시 물체 누락 0" — 계획 13.1절).
- 행을 CP2 `ParallelFor`로 나누고 결과는 view마다 행 번호 순 목록이다. SpatialIndex 후보 축소는 측정 뒤(결정 RA5 — `FlatBoundsSet` 연결은 RS-T8, 26.5절).
- 시험(b): 무작위 장면(크기·위치·회전·음수 scale·거리 상한)과 원근·직교 view에서 V1 = CPU 참조(같은 식 직렬).

### 22.7 `GpuScene`(RS0a2c)

- **버퍼.** `RGBA32Float` typed buffer 하나(21.7절 항목 13 float4 — `Shared/GpuSceneLayout.h`). 용량(인스턴스) = min(`texelBufferElements` ÷ 13, 설정 `render.gpu_scene.max_instances`(기본 2,097,152)). 버퍼는 128K 행으로 시작해 필요한 만큼 는다(55.4절). 영속 `RenderHandle` 버퍼이고 프레임마다 그래프에 import해 SRV view를 만든다.
- **행.** GPU Scene 행은 장면 행과 따로 배정한다(빈 행 목록, 작은 번호 먼저). 해제한 행에는 "해제" 표시 비트(비트 1 — `GpuSceneInstanceFlagFree`)를 쓴 항목을 올린다(UE도 해제 행을 무효 값으로 지운다 — RS4 GPU 순회 대비).
- **용량 초과(리뷰 I6).** 행이 없으면 그 인스턴스는 장면에 남되 GPU 행 없음(그리지 않음)이고 대기 목록(장면 행 순)에 들어간다. 매 프레임 행이 생기면 대기 목록 앞부터 배정한다. 대기 목록이 비지 않은 프레임마다 Log Error 한 줄(대기 수)이다.
- **격리(완료 기준 (c)).** 제거된 인스턴스의 GPU 행은 해제 프레임 번호와 함께 격리하고 `해제 프레임 + 프레임 slot 수` 이후 프레임에서만 다시 배정한다.
  - 근거(귀납 — 리뷰 I1): 프레임 F의 작업이 slot s를 받으려면 `BeginFrame(F)`가 slot s의 Free를 기다렸고, slot s를 직전에 쓴 프레임 F − S(S = slot 수)는 GPU 완료 뒤 Free가 된다(`RenderLane.cpp` `FinishFrame`·`OnSlotFence`). 버린 프레임(`AbandonFrame`)은 GPU 일이 없고 그 앞 프레임들은 각자의 `BeginFrame`이 이미 기다렸다. 그래서 F 처리 때 F − S 이하 프레임은 GPU 완료다. 프레임 번호는 버린 프레임을 포함하는 `RenderFrameContext::FrameNumber`다. slot 수는 `RenderLane::FrameSlots()`(새 접근자)로 읽는다.
  - 행 덮어쓰기(변환 갱신)는 격리하지 않는다: 장치 `UpdateBuffer`의 복사는 앞 제출의 같은 버퍼 읽기가 끝난 뒤 실행된다(같은 queue — RenderBase 6장 계약에 이 WAR 보장을 적는다: Vulkan backend는 barrier, D3D12는 같은 queue에 연이은 `ExecuteCommandLists`의 앞 일이 끝난 뒤 다음 일이 실행됨, D3D11·GL은 드라이버). async compute queue가 GPU Scene을 읽는 경우(RS4)는 이 보장 밖이다. 그러므로 격리는 GPU 쪽 필요가 아니라 방어(CPU가 행을 다시 쓸 때 직전 프레임의 행 의미가 바뀌지 않게 — 계획 13.1절 "덮어쓰지 않는다"를 "CPU 직접 쓰기만, queue 순서 복사는 예외"로 읽는다, 4.2절도 함께 고친다)다.
- **업로드.** 프레임마다 `dirtyFrame == 이번 프레임`인 행만 연속 구간으로 `Device::UpdateBuffer`한다. 항목 값: 위치 상위 = float(원점), 행렬 열 = 원점 상대 local→world 3×4(float), 이전 판, local bounds·구 반지름, per-instance random 0(비 ISM), actor 상대 위치, 표시 비트(정수값 float).
- **`InstanceIndices`(리뷰 I6).** 프레임마다 (view, pass, 메시, 컬 방향) 묶음 순서로 GPU 행 번호 목록(`R32Uint`)을 만들어 그래프 버퍼로 올린다. section은 같은 목록을 쓴다(section마다 그리기, 같은 `instanceListOffset`). 묶음 안 순서는 행 번호 순. 목록 합계가 `texelBufferElements`를 넘으면 넘는 묶음을 그리지 않고 프레임마다 Log Error 한 줄이다(RS0 장면 크기에서는 일어나지 않는다 — 넘으면 view·pass별 버퍼로 나누는 일을 RS4에서 한다).
- `Scene` slot `instanceCount` = 배정된 GPU 행 최대 번호 + 1.
- **구현 나눔(개정 25).** RS0a2c는 장치 없이 시험하는 CPU 부분이다: `GpuScene`(장면마다 — GPU 행 배정·격리·대기 목록·항목 채우기·업로드 구간과 자료), 업로드 함수(`UploadGpuScene` — 구간마다 `Device::UpdateBuffer`, 시험은 기록 장치의 버퍼 갱신 기록), `InstanceIndices` 묶음(CPU 목록과 묶음 표). GPU 버퍼 만들기(용량 = min(`texelBufferElements` ÷ 13, CVar `render.gpu_scene.max_instances`))·그래프 import·SRV view, 메시 GPU import·정점 배치는 pass를 기록하는 RS0a2d에서 한다(장치·lane이 그때 붙는다). `GpuScene`은 용량을 생성 인자로 받는다.
  - 행 배정 순서: 이번 프레임 제거 행을 먼저 격리하고(같은 프레임 제거 → 재추가는 다른 행을 받는다), 대기 목록과 이번 변경 행 가운데 GPU 행이 없는 살아 있는 행을 장면 행 순으로 배정한다. 격리가 끝난 행(해제 프레임 + slot 수 ≤ 이번 프레임)은 프레임 시작에 빈 행 목록으로 돌아온다.
  - 업로드 대상: 변경 행(GPU 행이 있는 것), 이번에 배정된 대기 행, 이번에 해제한 행(해제 표시 항목). GPU 행 순으로 정렬해 이어진 행을 한 구간으로 묶는다.
  - 실패: `GpuScene::Update`는 필요한 용량(행 표·격리·대기·업로드 목록·항목 자료)을 먼저 모두 확보한다. 확보가 실패하면 매핑을 바꾸지 않고 오류를 돌려주며(렌더러 프레임 실패) 다음 Update가 재동기화한다: 살아 있지 않거나 다른 장면 행을 가리키는 GPU 행을 격리하고, GPU 행 없는 살아 있는 행을 배정하고, 남은 행을 모두 다시 올린다(그 프레임의 제거·변경 목록을 잃었으므로). 격리 목록은 풀린 앞부분을 매 Update 지우고(누적 제거 수만큼 자라지 않는다), 풀린 행은 정렬해 빈 행 목록과 한 번에 merge한다.
  - `InstanceIndices` 상한: 넘는 묶음만 건너뛰고 뒤의 맞는 묶음은 넣는다(결정적 — 키 순서).
  - 장면 제거(`RemoveScene`): RS0a2d에서 장면별 GPU Scene 버퍼를 lane `Retire`하고 같은 id 장면은 새 버퍼를 만든다(이전 프레임 읽기와 섞이지 않게).
  - 프레임 번호: 격리는 `RenderFrameContext::FrameNumber`(lane 프레임)로 센다. 렌더러가 lane에 붙기 전(RS0a2c)에는 `ApplyFrame` 적용 번호를 쓰고(장면 하나 = packet 하나 = lane 프레임 하나), RS0a2d에서 `ApplyFrame`이 lane 프레임 번호를 받게 바꾼다(장면이 여럿이면 적용 번호가 lane 프레임보다 빨리 올라 격리가 짧아지므로).
  - 기록 장치(`RecordingDevice`)는 `UpdateBuffer` 호출마다 (버퍼 handle, offset, byte 수, 내용 해시)를 따로 남긴다(기존 호출 열 값은 그대로).

### 22.8 공유 상수 slot(RS0a2b)

- `Renderer` 모듈 Startup이 호스트 서비스 `EngineShaderHost`의 `SharedConstantSlots()`에 `View`(`ViewConstants`, PerFrame)·`Scene`(`SceneConstants`, PerFrame)를 등록한다(RenderBase 9.5절 — Freeze 전 엔진 모듈 시작 단계. Sandbox는 `engine.Initialize` 뒤 `Freeze`, self-test 호스트는 엔진 묶음 시작 뒤 `Freeze`라 가능하다). `Renderer` 모듈을 Sandbox·Commandlet·EngineTests·EngineModular 엔진 묶음에 넣는다.
- 등록(개정 24): 호스트에 `EngineShaderHost` 서비스가 없으면(쿠커·시험 호스트) 등록하지 않는다. 같은 선언(이름·layout)이 이미 있으면(같은 호스트에서 엔진 묶음 재시작) 그대로 쓰고, 표가 이미 Freeze됐거나 다른 선언과 이름이 겹치면 모듈 시작 실패다(호스트 구성 오류를 숨기지 않는다). 표에 slot 해제가 없으므로 모듈 Shutdown은 등록을 그대로 둔다(엔진 묶음 모듈은 호스트 수명 동안 남는다).
- 프레임마다 view마다 `ConstantBlock<View>`, 장면마다 `ConstantBlock<Scene>`을 채워 `Commit`하고 pass가 `SharedConstantBindings`로 묶는다. `MeshPass` 파라미터 구조체(`SceneResources`)는 그래프 파라미터(`AllocateParameters`·구조체 `AddPass`)로 묶는다.

### 22.9 pass(RS0a2d)

순서는 6.2절 F1·F2·F4·F5다. 모든 view가 같은 장면 snapshot·GPU Scene을 쓴다.

| pass | 셰이더 | 상태 | 출력 |
|---|---|---|---|
| depth prepass | `DepthPositionOnlyVertex` + 빈 PS(`DepthOnlyPixel` — RenderBase 자리표시) | 깊이 `GreaterEqual` 쓰기, clear 0(reversed-Z 먼 쪽), 컬: 행렬식 양수 Back·음수 Front | `SceneDepth`(`D32Float` — RS7d0부터 `RendererGpu::SceneDepthFormat()`, 30.5절) |
| velocity | `VelocityPositionOnlyVertex`·`…Pixel` | 깊이 `GreaterEqual` 읽기·쓰기 없음(UE `CF_DepthNearOrEqual` — `R/VelocityRendering.cpp:1406–1433`), 컬 prepass와 같음, clear = 표지 | `Velocity`(`RGBA16Float`, OpenGL ES는 `RG16Float` — 54.1절 5) |
| HZB | `HzbBuildCompute`(22.9.1) | — | `HzbFurthest`·`HzbClosest` |

- prepass는 불투명 인스턴스 전부다(RS0a는 머티리얼이 없어 전부 위치 전용). prepass 유무는 렌더러 설정 `depthPrepass`(기본 켬 — 21.12절)이고 끄면 RS0a2는 깊이·velocity·HZB를 만들지 않는다(base pass 깊이는 RS0b).
- **velocity(리뷰 B1·I2·I3).**
  - 그리는 인스턴스: 이전 변환 ≠ 현재 변환(성분 차 > 1e-4 — UE `R/VelocityRendering.cpp:899–915`). teleport·추가된 행은 이전 = 현재라 그리지 않는다.
  - 카메라 컷 view(`cut` 또는 22.4절의 이전 = 현재 조건)는 velocity pass를 그리지 않는다(UE `R/VelocityRendering.cpp:847–851`).
  - 인코딩: clear 값은 **쓰지 않음 표지** (65504, 0)(half 최댓값)이고, 쓴 표본은 (이전 − 현재) viewport UV를 ±2로 clamp해 쓴다. 소비자(RS6)는 x ≥ 65504면 깊이와 이전 view 행렬로 카메라 이동분을 구한다. UE는 RG16 unorm 인코딩에서 0을 "쓰지 않음"으로 남긴다(`EncodeVelocityToTexture`) — Rocks는 `RG16Float`(결정 RN6)라 표지 값을 둔다. `VelocityEncoding.rsh`를 이 규칙으로 고친다.
- **22.9.1 `HzbBuildCompute`(리뷰 B2·I4).** `RendererShaders`에 compute 엔진 타입을 더한다(원문 `/Engine/Private/Scene/BuildHzb.rsf`, 엔진 셰이더 04.06 `Scene/BuildHzb.rsf`). UE `HZB.usf`·`R/SceneTextureReductions.cpp`와 같은 규칙이다.
  - 크기: view 크기를 2의 거듭제곱으로 올린 뒤 절반. mip 수 = max(floor(log2(max(x, y))), 1)(`SceneTextureReductions.cpp:145`).
  - mip 0은 깊이에서, 이후 mip은 앞 mip 2×2에서. reversed-Z라 furthest = min, closest = max. view 밖 표본 좌표는 view 가장자리로 clamp한다(`HZB.usf:126–130`).
  - closest는 fp16으로 내릴 때 보수 쪽으로 올린다(`RoundUpF16` — `HZB.usf:76–79, 281`).
  - 형식: 장치 형식 능력에 storage 쓰기가 있으면 `R16Float`(UE), 없으면 `R32Float`(GLES — ES 3.1 image 형식에 r16f가 없다)이고 바꿀 때 Info 로그 한 번(결정 RA6). R32Float에서도 closest는 fp16 올림 값을 쓴다(형식에 따라 결과가 달라지지 않게).
  - mip마다 dispatch 하나. 읽기 view가 mip 범위를 받지 못하는 장치(GLES `textureViewRanges` 거짓)는 텍스처 전체를 묶고 기준 mip을 상수로 넘긴다(`Load(…, mip)`).

- **22.9.2 구현 나눔과 연결(개정 26).** RS0a2d를 셋으로 나눠 각각 리뷰·커밋한다.
  - **RS0a2d1 — lane 연결·GPU 자원·depth prepass.**
    - `Renderer::ApplyFrame(packet, frameNumber)`: `frameNumber`는 `RenderFrameContext::FrameNumber`(lane 프레임, 버린 프레임 포함 — 22.7절 격리 귀납의 번호)다. 장면 적용·GPU Scene 격리·View 상수 `stateFrameIndex`가 이 번호를 쓴다. 장면마다 단조 증가하면 되고(같은 lane 프레임에 장면 여럿 허용), 시험은 직접 번호를 준다.
    - `RenderLane::FrameSlots()` 접근자(설정 `frameSlots`)를 더한다. 렌더러 생성 인자 `frameSlots`는 이 값이다.
    - `RendererGpu`(렌더 lane 처리기 쪽 객체 — 장치가 있을 때만): 장면마다 GPU Scene 버퍼(`RGBA32Float` typed — 용량 = min(`texelBufferElements` ÷ 13, CVar `render.gpu_scene.max_instances` 기본 2,097,152), 렌더러 생성 인자 `gpuSceneCapacity`는 이 값), 프레임마다 `UploadGpuScene`, 그래프 `ImportBuffer` + SRV view. 장면을 버리면 버퍼를 lane `Retire`한다. `InstanceIndices`는 프레임 그래프 버퍼(`R32Uint`, `CreateBuffer` + 업로드)다.
    - 메시 GPU: `RenderBufferRef` → `RenderHandle{slot}`을 그래프 `ImportBuffer`로 lease한다. Pending·Failed(`NotFound`)이면 그 메시 묶음을 건너뛰고 메시마다 상태가 바뀔 때 한 번 Warning(Pending → Failed는 Error)이다. 정점 배치는 pass·메시마다 `VertexLayout`(위치 전용 pass는 location 0 stream 하나)이고 파이프라인 캐시 키에 들어간다.
    - 상수: view마다 `ConstantBlock`(View, PerFrame)·장면마다 `ConstantBlock`(Scene)을 채워 `Commit`하고 pass가 `SharedConstantBindings`로 묶는다. `SceneResources`는 그래프 파라미터(`AllocateParameters`)로 묶고 `MeshDrawConstants`는 그리기마다 루트 상수다(`instanceListOffset`, `texCoordCount`).
    - depth prepass(22.9절 표): 셰이더 `DepthPositionOnlyVertex` + RenderBase `DepthOnlyPixel`, 컬은 묶음의 `cull`, 출력 `SceneDepth`(`D32Float` — RS7d0부터 깊이·스텐실 형식, clear 0). 묶음마다 section마다 `DrawIndexedInstanced`(인스턴스 수 = 묶음 수).
    - 렌더러 설정 `depthPrepass`(기본 켬)가 꺼지면 pass를 더하지 않는다.
    - Sandbox `--renderer-self-test` 1부: 8장치에서 깊이 readback = CPU 광선-상자 깊이(회전·비균일·음수 행렬식·2^24 cm 밖), `instanceListOffset ≠ 0` 묶음, 뒤를 향한 Plane 컬링, 직교 view 하나, 검증 계층 오류 0.
    - 구현 확정(개정 28): GPU 쪽은 `RendererGpu`(Open·AddDepthPrepass·RemoveScene·Close)이고 렌더 lane 처리기에 묶이지 않는다(장치·handle 표·그래프·파이프라인 캐시를 인자로 받는다). 장면 GPU Scene 버퍼는 렌더 lane 쪽에서 handle 표에 `Reserve`·`BindBuffer`로 잇는다. self-test 1부는 렌더 lane 없이 그래프로 이 경로를 확인한다(handle 표·풀·arena를 직접 둔다 — 기존 그래프 self-test와 같다). 렌더 lane 처리기(OnLaneStart에서 `Open`, 프레임에서 `ApplyFrame`·`AddDepthPrepass`)로 Sandbox `--engine` 화면에 붙이는 일은 화면 색이 생기는 RS0b에서 한다(결정 RA1 — RS0a는 화면에 연결하지 않는다).
    - 용량: 호스트가 `RendererDesc::gpuSceneCapacity = GpuSceneCapacityFor(Caps().limits.texelBufferElements)`로 준다(Boot CVar `render.gpu_scene.max_instances`, Renderer 모듈 `RegisterSettings`가 등록). 깊이 전용 파이프라인은 색 타깃 수 0이다(Vulkan render pass 호환 — self-test에서 확인).
    - 리뷰 반영(개정 28 — 막는 1·중요 4):
      - **handle 회수.** `RendererGpu`는 장면 GPU Scene 버퍼 handle을 직접 지우지 않고 `RemoveScene`·`Close`가 돌려준다. 주인이 lane `Retire`(lane이 있을 때) 또는 `BeginRetire` → `ReleaseRetiredResource` → GPU 완료 뒤 `Remove`로 회수한다(RenderHandleTable 계약 — `Remove`는 Retired handle만 받는다). 생성 실패는 `MarkFailed` → `BeginRetire` → `Remove`다.
      - **업로드 분리.** `UploadScene(scene)`을 `ApplyFrame` 성공 뒤 장면마다 늘 부른다(depth prepass를 그리지 않는 프레임도). `GpuScene`은 업로드 확인 표지(`MarkUploaded` — `UploadGpuScene`이 세운다)를 두고, 올리지 않은 채 다음 `Update`가 오면 재동기화로 배정된 행을 전부 다시 올린다(구간을 잃지 않는다). `AddDepthPrepass`는 같은 프레임의 `UploadScene` 뒤에만 받는다.
      - **장면 여럿.** `Renderer::LastScene()`이 마지막 적용 장면이고 `UploadScene`·`AddDepthPrepass`는 그 장면만 받는다(view·묶음·Scene 상수가 그 장면 것이다). View 상수 블록은 장면마다 따로다. pass 실행 때 읽는 메시 값(texCoordCount·section)은 그래프 arena에 복사한다(실행 전 다른 장면 적용이 메시 표를 바꿔도 된다).
      - **viewport.** pass는 viewport·scissor를 view 사각형(`viewRectMin`, `renderSize`)으로 둔다(깊이 텍스처는 `bufferSize`).
      - **묶기 실패.** 공유 상수·장면 자원 묶기가 실패한 그리기는 건너뛰고 pass마다 Log Error 한 번이다.
      - 메시 desc는 stream offset 4 byte·index offset index 크기 배수여야 한다(Vulkan은 어긋난 index offset 그리기를 조용히 무시한다).
      - 렌더러 설정 `depthPrepass`(끄기)는 base pass가 깊이를 쓰는 RS0b로 미룬다(RS0a는 늘 prepass).
      - self-test 1부: view z(cm) 절대 오차 0.05로 대조(깊이 값 상대 오차는 직교에서 둔하다), 카메라 2^30 cm, view 사각형 view(버퍼 80×72 안 (8, 5)부터 64²), 2프레임(이동 뒤 재업로드), Pending 메시 건너뛰기, 같은 그래프에 장면 둘, 끝에 handle 표 비움 확인.
  - **RS0a2d2 — velocity.** velocity 묶음(이전 ≠ 현재, 성분 차 > 1e-4), 컷 view 생략, `VelocityEncoding.rsh` 표지 (65504, 0)와 ±2 clamp, pass 상태 `GreaterEqual` 읽기·쓰기 없음. self-test 2부: 정지 표지, 알려진 이동의 값·부호, 이동 다음 프레임 표지, teleport 표지, cut 프레임 velocity pass 없음.
    - 구현 세부(개정 29):
      - 표지·clamp 값은 C++·HLSL 공용 `Shared/VelocityLayout.h`(`VelocityNotWrittenMarker` 65504 — half 최댓값, `VelocityMaxMagnitude` 2)다. pass는 velocity 타깃을 (65504, 0)으로 clear하고 픽셀 셰이더는 (이전 − 현재) viewport UV를 성분마다 [−2, 2]로 clamp해 쓴다.
      - 묶음: `AppendInstanceBatches(…, MeshPass::Velocity, movingOnly = true)` — 현재·이전 local→world 행렬 성분 차의 최댓값이 1e-4보다 큰 행만(UE `VelocityRendering.cpp:899–915`). view의 `historyReset`(처음·cut·빠진 프레임)이면 velocity 묶음을 만들지 않는다.
      - `RendererGpu::AddDepthPrepass`를 `AddScenePasses`로 넓힌다(장면 입력 — GPU Scene import·InstanceIndices·장면 자원 — 을 한 번 만들고 depth·velocity·(RS0a2d3) HZB pass를 차례로 더한다. 출력은 view마다 깊이·velocity(없으면 빈 텍스처)). velocity: view마다 `RG16Float` 타깃(bufferSize)을 만들어 depth prepass 깊이를 읽기 전용(`GreaterEqual`, 쓰기 없음)으로 묶고 velocity 묶음을 그린다. `historyReset` view는 pass도 출력도 없다(소비자는 출력 없음을 "카메라 이동분만"으로 읽는다). 셰이더는 `VelocityPositionOnlyVertex`·`VelocityPositionOnlyPixel`(정점 입력 StaticMesh), 컬은 묶음의 컬, viewport·scissor는 view 사각형이다. 출력 형은 `RendererSceneOutput{view, depth, velocity}`이고 파이프라인 키는 (pass, 컬, stride)다.
      - 리뷰 반영(개정 29): UE `Calculate3DVelocityBase`·`EncodeVelocityToTexture`는 (현재 − 이전) NDC(y 위)이고 Rocks는 (이전 − 현재) viewport UV(y 아래)다 — x는 부호 반대·½, y는 같은 부호·½다(RS6 TAA 이식 때 이 차이를 맞춘다). clip w는 `VelocityMinClipW`(1e-6) 아래로 내리지 않는다(이전 위치가 카메라 뒤·근평면이면 무한·NaN 대신 ±2로 잘린 결정적 값). C++ 소비자는 Renderer 공개 상수(`RendererVelocityNotWrittenMarker` 등 — 공용 헤더와 `static_assert`로 묶음)를 쓴다. self-test 2부는 원근·직교 view 둘, C2는 Immediate 그래프(순수 읽기 전용 깊이 render pass), 카메라 이동 프레임(큰 월드 하위값·yaw — 참조는 이전 view 행렬·이전 카메라), 이전 위치가 카메라 뒤인 음수 scale cube(clamp ±2·Front 컬)를 더한다.
      - self-test 2부: 장면 C(원근 view 하나, 카메라 정지)로 네 프레임 — C1 처음(velocity 출력 없음), C2 cube 이동(+Y·+Z — 값은 맞은 점을 local로 되돌려 이전 변환으로 옮긴 점의 UV 차, 허용 오차 1e-3, x 합 음수로 부호 확인)·teleport cube(표지)·Plane 뒤에서 움직이는 cube(깊이 시험으로 표지), C3 갱신 없음(전부 표지·묶음 없음), C4 cut(출력 없음). 단위 시험은 velocity 묶음의 행 선택(이동·1e-4 이하·teleport·다음 프레임·cut)을 본다.
  - **RS0a2d3 — HZB.** `HzbBuildCompute`(22.9.1절)와 원문 `Scene/BuildHzb.rsf`, 형식 선택(R16Float·R32Float + Info), mip마다 dispatch. self-test 3부: readback 깊이로 CPU가 같은 규칙으로 만든 mip과 같다. `ViewHistory`의 직전 HZB(RS4가 읽는다)를 이때 담는다.
    - 구현 세부(개정 30):
      - 셰이더 타입 `HzbBuildCompute`(RendererShaders, 정점 입력 축 없음). 퍼뮤테이션 `HZB_FORMAT`(0 `R16f`, 1 `R32f` — GLES는 3.2 core image 형식에 r16f가 없어 1만 컴파일). 자원은 원문 선언 + 이름 상수(RenderBase 유틸리티와 같은 결정 SLD27): 읽기 `HzbFurthestSource`·`HzbClosestSource`(`Texture2D<float>`), 쓰기 `HzbFurthestTarget`·`HzbClosestTarget`(쓰기 slot 0·1). 루트 상수 `HzbBuildConstants`(32 byte): `sourceRect`(원본 사각형 min x·y, 끝 x·y — 끝은 제외), `destination`(대상 mip 폭·높이, 원본 view 기준 mip — `TextureViewBaseMip`, closest fp16 올림 여부). 8×8 group.
      - 표본 규칙: 대상 texel `id`의 원본 2×2 첫 좌표는 축마다 `clamp(2·id + min, min, max(끝 − 2, min))`, 둘째는 `min(첫 + 1, 끝 − 1)`이다. UE `Gather4`의 `min(UV − ¼·InvSize, InputViewportMaxBound − InvSize)`가 고르는 texel과 같고(크기 1인 축만 UE는 사각형 밖 texel을 섞는다 — Rocks는 사각형 안), 표본은 정수 `Load`로 읽는다(샘플러·gather 없이 같은 texel). furthest = 넷의 최솟값, closest = 넷의 최댓값.
      - mip 0은 depth prepass 깊이(`SrvCompute` — velocity 뒤, view 사각형이 원본 사각형)에서, mip k는 두 피라미드 각자의 mip k − 1(원본 사각형 = 그 mip 전체)에서 만든다. mip마다 dispatch 하나가 두 피라미드를 함께 쓴다.
      - fp16 맞춤(리뷰 반영): mip 0에서 furthest는 x 이하의 가장 큰 fp16(`RoundDownF16`), closest는 x 이상의 가장 작은 fp16(`RoundUpF16`)으로 내린다(float32 비트로 직접 맞춘다 — 정상 범위는 가수 하위 13 bit, fp16 서브노멀 범위는 2^-24 간격. `f32tof16`·`f16tof32` 왕복은 NVIDIA GLES·Vulkan 최적화기가 항등으로 접어 비교가 틀린다). 그러면 결과가 GPU `f32tof16`의 반올림 방식과 형식(R16Float·R32Float)에 무관하고 양쪽 모두 보수적이다. 뒤 mip은 이미 fp16 값인 입력의 최솟값·최댓값이라 그대로 맞다. UE는 closest만 `f32tof16(x) + 1`(정확한 값도 1 ulp 위, batch 출력마다 다시 올려 mip마다 커진다)이고 furthest는 형식 저장 변환(가장 가까운 값 — 카메라 쪽으로 올라가면 비보수적)이다.
      - 크기·형식: 크기는 `max(RoundUpPow2(renderSize) >> 1, 1)`, mip 수는 `max(floor(log2(max(x, y))), 1)`. `R16Float`의 형식 능력에 `Sampled|StorageWrite`가 있고 storage image 형식이 그 backend에서 선언 가능하면 `R16Float`, 아니면 `R32Float`이고 `RendererGpu`마다 Info 한 번(R32Float에서도 closest는 fp16 올림 값). 텍스처 용도는 `Storage`.
      - 출력: `RendererSceneOutput`에 `hzbFurthest`·`hzbClosest`(그래프 텍스처)를 더한다. 매 view·프레임 만든다(history와 무관).
      - 직전 HZB: `RendererGpu`가 (장면, view)마다 두 피라미드를 export해 handle을 갖는다. `AddScenePasses(…, outputs, retired)`는 그 view의 직전 handle을 `retired`에 넘기고(이번 그래프가 끝난 뒤 주인이 회수 — RS4가 이번 그래프에서 import해 읽을 수 있다, 실패한 호출도 `retired`는 회수한다) 새 handle을 담는다. 이번 프레임에 없는 view의 handle도 `retired`로 넘긴다. `PreviousHzb(scene, view)`는 이번 `AddScenePasses` 전에 담겨 있던 직전 쌍이고 이번 그래프 기록 동안만 유효하다. `historyReset` view, 크기가 바뀐 view, Ready가 아닌 handle(직전 그래프 실패 — 결정 R15의 Failed)은 빈 값이다(RS4가 전체 그리기로 간다). `RemoveScene`·`Close`는 남은 handle을 모두 `retired`에 넘긴다.
      - self-test 3부: 1부의 view 셋(view 사각형 view는 61×50 — 홀수·비정사각, 장면 뒤에 화면을 덮는 배경 Plane을 두어 가장자리 texel의 깊이가 0이 아니므로 clamp를 빼거나 사각형 밖·범위 밖을 읽으면 furthest가 0으로 떨어져 잡힌다)마다 두 피라미드를 읽어 정확히 대조한다. mip 0은 깊이 readback의 최솟값·최댓값을 `RoundDownF16`·`RoundUpF16`한 값, mip k는 GPU의 mip k − 1 readback에서 정확한 최솟값·최댓값이다. 2프레임째 `PreviousHzb`가 1프레임 export와 같고 1프레임 handle이 `retired`에 온다. 3프레임째(장면 A만) view 0은 크기 변경, view 1은 cut, view 2는 빠짐 — 셋 다 `PreviousHzb`가 비고 직전 handle 셋 쌍이 모두 `retired`에 온다.

### 22.10 결정(권장안 확정)

| 번호 | 결정 | 이유 |
|---|---|---|
| RA1 | RS0a는 화면 색·tone map·공용 기본 stream을 연결하지 않고 self-test로 검증한다(RS0b로) | 머티리얼 없이 그릴 색이 없다 |
| RA2 | 장면 id(SessionId·WorldEpoch·번호)마다 `RenderScene`·`ViewHistory` | 계획 11.4절 id domain, 4.2·5.1절 |
| RA3 | GPU Scene 행은 장면 행과 따로 배정, 제거 행은 프레임 slot 수만큼 격리(방어), 해제 행 표지 | 완료 기준 (c), UE 해제 행 지움 |
| RA4 | GPU Scene 용량은 설정 상한(기본 2,097,152), 초과는 대기 목록·모자란 수가 바뀔 때 Error | 버퍼는 필요한 만큼 는다(55.4절, RSI1) |
| RA5 | V1은 전수 상자 판정, 공간 인덱스는 측정 뒤 | 단순·결정적, UE 기본 |
| RA6 | HZB는 `R16Float`(storage 안 되면 `R32Float` + Info), mip마다 dispatch | UE 형식, GLES 한계 |
| RA7 | 메시 GPU 업로드는 게임 lane `PostResource`, 컴포넌트 연결은 CR12·RS0b | TextureRenderCache와 같은 방식 |
| RA8 | velocity는 `GreaterEqual` 읽기, 쓰지 않음 표지 (65504, 0), 컷 view는 그리지 않음 | UE 의미, `RG16Float` |
| RA9 | 거울 view(`cullingSign` −1)는 RS0에서 받지 않는다(Error) | rotator만으로 표현 못 함 |

### 22.11 시험(RS0a2a–d)

**EngineTests(기록 backend `RecordingDevice` — `UpdateBuffer` 기록에 버퍼 handle을 더한다):**
- (a) 같은 packet 열을 두 번 → 같은 장치 호출 열. 적용 순서(메시 추가 → 제거 → 추가 → 갱신 → 메시 제거), stale generation 명령·사용 중 메시 제거의 Log Error와 무시.
- (b) V1 = CPU 참조(원근·직교, 무작위 장면).
- (c) 격리: 행을 지운 프레임부터 slot 수 안의 추가는 다른 행을 받고, 그 뒤에는 같은 행을 다시 받는다(행 할당기 관찰 + `UpdateBuffer` offset). 용량 초과 대기 목록과 Error.
- 이전 변환: 이동 프레임에 이전 ≠ 현재, 다음 프레임(갱신 없음)에 이전 = 현재로 GPU 항목이 다시 올라간다.
- 렌더 lane 모드와 인라인 모드가 같은 장치 호출 열(17장 공통).

**Sandbox `--renderer-self-test`**(엔진 묶음 시작 뒤 `SelfTestShaderHost` 경로 — 손 등록 호스트는 RendererShaders 타입·slot이 빠진다). 8장치(기존 self-test 목록)에서 돌고, 검증 계층 오류 0이다. 반복 확인용으로 `--self-test-device=<이름>`(`d3d12`·`d3d12-warp`·`d3d11`·`d3d11-warp`·`opengl-es`·`opengl-es-on-gl-core`·`vulkan`·`vulkan-software`·`metal` — 장치 이름의 소문자·공백을 `-`로)이면 그 장치 하나만 돌고 장치 사이 대조·생성 실패 probe는 건너뛴다(모르는 이름은 사용법 오류 — 34.5절 RS10b, 개정 282). 모든 self-test 범위에 같다. `--self-test`가 창을 열려고 띄우는 자식도 고른 장치만 쓴다(개정 847). 그 장치의 창 backend(`d3d12`·`d3d11`·`vulkan`·`metal`, `opengl-es`는 `--graphics=opengl`)를 목록에 둔 검사만 돌고, 나머지는 `[NOT RUN] … (… is not the selected device)`로 적는다. 창 검사의 목록에 없는 장치(`d3d12-warp`·`d3d11-warp`·`vulkan-software`·`opengl-es-on-gl-core`)를 고르면 창을 여는 검사는 모두 돌지 않는다. 장치를 고르지 않으면 모두 돈다. 장면은 RenderBase 내장 메시(Cube·Plane — `BuiltinVertex` 위치가 offset 0 `Float3`).

머티리얼 장면만 다시 볼 때는 `--self-test-scenes=<이름,이름...>`(예: `RS,PA`)을 더한다. 고른 장면만 그리고 렌더러의 다른 검사는 하지 않는다. 장면이 아닌 검사(Polyte 선별·래스터, 후처리, 거리장 등)도 하려면 이름 `CHECKS`를 넣는다. `CHECKS`만 고르면 그 검사만, `CHECKS,PY`면 그 검사와 장면 PY를 한다. 다음 검사는 하나씩도 고를 수 있다(개정 843): `HDRCOMPOSITE`, `LENSFLARE`, `OPTICALFLOW`, `FRAMEINTERPOLATION`, `FRAMEGENERATION`, `POLYTE`(Polyte 검사 전부), `VIRTUALSHADOW`(장면이 아닌 가상 그림자 검사 전부 — 페이지, 요청, 마스크, 메시, 지형. Polyte의 가상 그림자는 `POLYTE`에 든다). `--self-test`에 이름 `FRAMEGENERATIONSCREEN`을 주면 엔진 호스트 검사 가운데 프레임 생성의 창 시험(57.7절)만 한다. 이름은 소스와 이 문서의 "장면 XX" 표기(대문자)다. 다른 장면 안에서 함께 그리는 장면은 바깥 장면의 이름으로 고른다. 장면을 시작할 때마다 `Self-test scene PA begins`처럼 시각이 붙은 로그 한 줄을 남긴다(장면 `PA`는 항목마다). 셰이더를 준비하는 동안 몇 분씩 다른 출력이 없어도 어느 장면인지 알고, 장면마다 걸린 시간을 로그로 잰다. 고친 장면을 확인하는 용도이고, push 전에는 전체를 돌린다. WARP 장치는 고정한 판 1.0.23을 쓴다([고정한 WARP](../PinnedWarp.ko.md)). 처음 한 번 `bootstrap --library Direct3DWarp`가 필요하고, 그 판을 올리지 못하면 WARP의 검사는 실패로 끝난다. 장면 `PA`(경로 추적)도 이 판에서 돌린다. 한 시간 가까이 걸릴 수 있다(RayScene 10.16절).
- 인스턴스 변환 = CPU 참조: 알려진 변환의 cube 여럿(회전·비균일 scale·음수 행렬식·2^24 cm 밖 큰 world 위치)을 그리고 표본 픽셀마다 CPU 광선-상자 교차 깊이와 readback 깊이를 대조한다.
- `instanceListOffset ≠ 0` 묶음, 음수 행렬식 묶음(Front 컬)의 픽셀이 보이고 뒤를 향한 Plane은 컬링된다.
- velocity: 정지면 표지, 알려진 이동의 값과 부호, 이동 다음 프레임(정지)은 표지, teleport는 표지, cut 프레임은 velocity pass 없음.
- HZB: readback 깊이로 CPU가 같은 규칙(가장자리 clamp, fp16 올림)으로 만든 mip과 같다.
- 직교 view 하나.
