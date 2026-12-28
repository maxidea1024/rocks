# 렌더러(Renderer) 설계 — 38. RS12 설계(skinned 메시)

[목차](README.ko.md)

## 38. RS12 설계(2026-12-13, 개정 320)

17절 RS12 행(skinned 메시: 정점 입력 타입, 현재·이전 pose, 두 경로·그림자·투명, 본 행렬 typed buffer — RenderBase 결정 R18, morph 희소 목록 — MeshAnimationAssets MR2)의 세부다. 단계마다 구현 전에 세부 절을 덧붙인다.

경로 약어: **EP/** = `Engine/Source/Runtime/Engine/Private`, **SH/** = `Engine/Shaders/Private`(UE 5.8 로컬 클론).

### 38.1 근거(UE 5.8)

- **정점 셰이더 skinning이 기본.** `r.SkinCache.CompileShaders` 기본 0 = 인라인(VS) 셰이더만 컴파일, skin cache(compute)는 1·2에서만(EP/GPUSkinCache.cpp:93–100). 그래서 `r.SkinCache.Mode` 1(:105)이어도 기본 빌드는 VS skinning이다.
- **GPU skin 정점 입력**(SH/GpuSkinVertexFactory.ush): 영향 번호 `uint4 BlendIndices`·가중치 `float4 BlendWeights`, 8개면 Extra 둘(:60–63, 스트림당 4 — :28). 본 행렬 가중 합 `CalcBoneMatrix`(:541)로 위치·tangent를 옮기고(`SkinPosition` :581–600), 이전 위치는 `PreviousBoneMatrices`(:563)로 같은 가중 합(`SkinPreviousPosition` :603–) — velocity. 본 행렬은 인스턴스 장면 자료로 찾는다(`GetComputeBoneMatrixInputs(SceneData, …)` :529).
- **morph target은 GPU**(`r.MorphTarget.Mode` 1, EP/SkeletalRenderGPUSkin.cpp:68–75). compute `GPUMorphUpdateCS`(SH/MorphTargets.usf:113)가 활성 morph의 희소 변화량을 양자화 정수로 `InterlockedAdd` 누적하고(:145–156) 정규화 pass가 float 변화량 버퍼로 바꾼다. VS가 위치 변화량(`DeltaPosition` ATTRIBUTE9)·법선 변화량(ATTRIBUTE10)을 skinning 전에 더하고(`MorphPosition` :506–508), 이전 위치는 이전 morph 버퍼(:511–525, 버퍼 pool 두 벌 — EP/SkeletalRenderGPUSkin.cpp:319–343).
- **섹션 분할 없음·통합 bone map**(RenderBase 결정 R18 근거 — `RendererSettings.h:1520–1527`, `SkeletalMeshLODRenderData.h:47, 173`).

### 38.2 Rocks 설계(결정 — 권장안)

- **VS skinning(인라인)만.** skin cache(compute로 미리 skin한 정점 버퍼)는 두지 않는다(UE 기본 빌드와 같다 — 후속 측정 뒤 판단).
- **정점 입력 타입 `SkinnedMesh`**(MaterialSchema `SkinnedMeshVertexInputName` — 이미 정한 이름). 정적 메시 계약(21.5·21.6.1절 함수 다섯)을 그대로 주고 위치·tangent 기저를 skin한다. stream location: 정적 메시 0–7(21.5절) + 영향 번호 8·가중치 9(영향 8개면 + 10·11)이다(RenderBase 10.4절 skinned 행 — 속성 12개). 번호 `UByte4`·`UShort4`(uint 계열)와 가중치 `UByte4Unorm`·`UShort4Unorm`(float 계열)은 정점 배치만 다르다(결정 R19). 영향 8개는 같은 셰이더가 `MeshDrawConstants` bit로 Extra를 읽는다(UE `NumBoneInfluencesParam`과 같은 역할 — 퍼뮤테이션 없음). 위치 전용 갈래(`VERTEX_INPUT_POSITION_ONLY` — depth·그림자)도 skin한다.
- **본 자료 버퍼(장면 공유 자원).** `SceneResources::skinData`(`RGBA32Float` typed buffer, 프레임마다 업로드 — RenderBase 10.5절 경로)다. 레코드의 헤더는 버퍼 앞에 모은다: 행이 사는 동안 같은 자리(`RenderScene::SkinSlot`)이고 빈 자리는 0이다. GPU Scene 항목이 이 자리를 가리켜 Polyte 셰이더도 찾는다(Docs/Design/Polyte 8.5절). skinned 인스턴스마다 레코드 하나: 헤더 float4 1개(uint 비트 — 현재 본 첫 원소, 이전 본 첫 원소, 본 수, morph 변화량 첫 원소 또는 없음 마커) + 현재 본 × 3 + 이전 본 × 3(본 하나 float4 3개 = 행 벡터 4×3 affine 열 셋, `dot(float4(p, 1), c_i)` — R18). 그리기는 레코드 헤더 위치를 `MeshDrawConstants::reserved0` 자리(이름 `skinRecord` — 개정 476에 `vertexInputRecord`로 개명, 45.2.8절)로 받는다(R18). 그래서 skinned 인스턴스는 그리기 하나에 하나다(UE GPU skin 컴포넌트도 컴포넌트마다 그린다). 정적 메시 그리기는 0이고 읽지 않는다.
- **장면 API.** `RenderInstanceKind::SkinnedMesh`, `RenderMeshDesc`에 skin 필드(영향 stream 위치 8·9(+10·11), bone map 크기 `boneCount`, 영향 수 4·8), `SceneChangeList::skinPoses`(`RenderSkinPose` — 인스턴스, 현재 skinning 행렬 bone map 순 `Span<const SkinningMatrix>`(AnimationRuntime 형식 그대로), teleport). 렌더러가 인스턴스마다 직전 pose를 갖고(처음·teleport면 이전 = 현재 — 변환 teleport와 같은 규칙, 22.9절) 프레임마다 레코드를 쓴다. pose가 오지 않은 프레임은 직전 pose를 현재·이전 둘 다로 쓴다(움직임 없음 — UE `BoneUpdatedFrameNumber` 비교 SH/GpuSkinVertexFactory.ush:614와 같은 뜻).
- **용량.** 레코드 합이 `texelBufferElements`를 넘으면 R18 넘침 규칙(조각 view, 그래도 안 되면 `Unsupported` + `RenderNotices`) — 조용히 빼지 않는다.
- **morph(RS12c — 38.5c절이 누적 방식을 정점 기준 gather로 바로잡았다).** 정점 입력 타입 `SkinnedMeshMorph`(이미 정한 이름 — `SkinnedMesh` + 변화량 더하기). compute가 활성 morph마다 dispatch 하나로 희소 목록(렌더 정점 번호, 위치·법선 변화량 `Half4` — MR2)을 가중치 곱해 인스턴스 변화량 구간(`RGBA32Float` 정점당 float4 2개 — 위치·법선)에 더한다. 한 morph 안 정점 번호는 겹치지 않아 원자 연산 없이 결정적이다(UE `InterlockedAdd` 양자화 대신 — GLES 3.1에 image atomic이 기본 없고 순서 무관 결과를 얻는다). 이전 변화량은 직전 프레임 구간(두 벌)이다. VS는 `SV_VertexID`로 읽는다.
- **월드 연결(RS12d).** `SkinnedMeshComponent`가 render 상태에서 skinned 렌더 캐시(쿠킹 `SkinnedRenderLod` 업로드 — 정적 메시 캐시와 같은 방식, LOD별 bone map)와 인스턴스를 만들고, 프레임마다 `SkinningMatrixHistory::Current()`와 morph 가중치를 `skinPoses`로 보낸다(LOD가 바뀌면 그 LOD bone map 순). codex/usd-gltf-import 브랜치의 CPU skinning(정점 버퍼 갱신)은 병합하지 않는다 — 시연 장면만 RS12d 뒤 이 경로로 옮긴다.
- **시험(CPU skinning 기준).** Sandbox 장면 W(skinned): 절차 skinned 상자(본 둘, 영향 4·8 두 메시)를 같은 pose로 CPU skin한 정적 메시와 나란히 그려 두 경로 깊이·GBuffer·장면 색이 허용 안(float 합 순서 차 — 경계 픽셀 비율 상한), 그림자 맵 깊이, 투명 pass, 위치 전용 pass를 대조한다. RS12b는 pose를 바꾼 프레임의 velocity를 CPU skin한 이전·현재 위치의 투영 차와 대조, RS12c는 morph + skin CPU 참조, RS12d는 컴포넌트 경로가 같은 GPU 결과를 내는지 본다.

### 38.3 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| RS12a | `SkinnedMesh` 정점 입력(위치·기저·위치 전용, 영향 4·8), `skinData` 버퍼·레코드, `RenderInstanceKind::SkinnedMesh`·메시 skin 필드·`skinPoses`, 그리기 분리(`skinRecord`), 넘침 규칙, 장면 W CPU skinning 대조(두 경로·그림자·투명) | — |
| RS12b | 이전 pose·velocity(teleport·pose 없는 프레임), velocity 대조 | RS12a |
| RS12c | `SkinnedMeshMorph` — morph compute·이전 변화량·velocity, CPU 참조 | RS12b |
| RS12d | `SkinnedMeshComponent` 연결(렌더 캐시·LOD bone map·pose·morph 가중치), 시연 장면 이관 | RS12c |

### 38.4 완료 기준

- 형식 넷(D3D12·D3D11·OpenGL ES·Vulkan software)에서 장면 W 대조 어긋남 0(경계 비율 상한 안)과 공허 방지(skinned 픽셀 하한, 본이 실제로 움직인 픽셀 하한).
- `skinData` 넘침은 단위 시험(작은 상한)으로 Unsupported·알림을 본다.
- 머티리얼 쿠킹이 `SkinnedMesh` 사용 대상 머티리얼만 그 퍼뮤테이션을 만들고, 없는 머티리얼로 skinned 메시를 그리면 기본 머티리얼(23.6절)로 그린다(Warning 한 번 — 조용한 대체 금지).

### 38.5 단계 세부

#### 38.5a RS12a 세부(개정 321)

- **셰이더.** 정적 메시 원문에 `STATIC_MESH_SKINNED`(기본 0)를 둔다. `SkinnedMeshVertexInput.rsh`는 이것을 1로 정의하고 `StaticMeshVertexInput.rsh`를 include한다(한 원문 — 정적 메시 계약 함수가 같다). skinned면 `VertexInputAttributes`에 `uint4 boneIndices : ATTRIBUTE8`·`float4 boneWeights : ATTRIBUTE9`·`uint4 boneIndicesExtra : ATTRIBUTE10`·`float4 boneWeightsExtra : ATTRIBUTE11`을 위치 전용 갈래에도 더한다. 영향 4개 메시는 10·11에 공용 0 stream(빈 UV·색과 같은 장치)을 묶어 가중 0이 된다 — 셰이더 갈래·draw bit 없음(38.2절의 bit 대신 — 더 단순하다).
- **skin 계산**(`VertexInput/SkinnedMeshSkinning.rsh`): 레코드 헤더 `sceneResources_skinData[MeshDraw.vertexInputRecord]`(uint 비트: x 현재 본 첫 원소, y 이전 본 첫 원소, z 본 수, w morph 자리 — RS12c 전 0xFFFFFFFF), 본 k 열 = `skinData[first + k × 3 + i]`. 가중 합 열 셋 `c_i = Σ w_j × C_i(idx_j)`(UE `CalcBoneMatrix`), 위치 `p′_i = dot(float4(p, 1), c_i)`, tangent·법선은 열의 xyz로 옮겨 정규화(UE `SkinTangents` — T′ = normalize(B·T), N′ = normalize(B·N), 재직교화 없음), 부호는 정적 메시와 같다(N.w × 행렬식 부호). 이전 위치는 같은 가중으로 이전 본(RS12a는 레코드에 이전 = 현재를 써서 velocity 0 — RS12b가 채운다).
- **계약 추가.** `GetVertexInputPreviousLocalPosition(input)`(정적 메시는 위치 그대로) — 위치 전용 velocity pass가 이전 위치에 쓴다. 머티리얼 pass의 local·이전 local 위치(`localPosition`·`previousLocalPosition`·`primitivePosition`)도 skin한 값이다(UE도 skin 뒤 위치를 머티리얼 local로 준다).
- **셰이더 타입 거르기.** 머티리얼 pass·엔진 메시 pass의 `IsStaticMesh`를 "메시 정점 입력(StaticMesh·SkinnedMesh)"으로 넓힌다. 머티리얼 쪽은 쿠커가 사용 대상(`VertexInputUsage`)에 있는 정점 입력만 열거하므로 skinned 메시를 쓰는 머티리얼만 그 퍼뮤테이션을 갖는다(엔진 기본 머티리얼은 모든 머티리얼 정점 입력 — 21.4절 규칙). `SceneResources::skinData`(`ShaderBuffer<ShaderFloat4>`)를 더하고 정적 메시 원문은 읽지 않는다(컴파일러가 바인딩을 뺀다). `MeshDrawConstants::reserved0` → `skinRecord`.
- **장면 API.** `RenderInstanceKind::SkinnedMesh`(메시가 skin 메시여야 — 아니면 그 추가를 거부, 계약 위반 Error), `RenderMeshDesc::boneCount`(0이면 정적 메시)·`influencesPerVertex`(4·8), `RenderSkinBone`(열 셋 × float4 — AnimationRuntime `SkinningMatrix`와 같은 배치), `SceneChangeList::skinPoses`(`RenderSkinPose` — 인스턴스, 본 `Span<const RenderSkinBone>`(메시 boneCount와 같은 수 — 다르면 그 갱신 거부, Error), teleport)는 인스턴스 추가·변환 뒤에 적용한다. pose가 한 번도 오지 않은 skinned 인스턴스는 본 단위 행렬로 그린다(bind pose).
- **렌더러.** `MaterialGpu`의 메시 pass를 정점 입력마다 둔다(`skinned` — 같은 머티리얼의 SkinnedMesh pass, 묶음에 없으면 비고 그 머티리얼로 그린 skinned 그리기는 엔진 기본 머티리얼로 대체 + Warning 한 번, 38.4절). 엔진 위치 전용 pass(depth·velocity·그림자)도 SkinnedMesh로 한 벌 더 연다. 프레임마다 장면의 skinned 인스턴스(그리는 것)마다 레코드를 `skinData`(`RGBA32Float` typed — 비면 1원소 0)에 올리고, 그리기 항목은 skinned 인스턴스를 묶지 않는다(`DrawItemKey`에 인스턴스 행 — 그리기 하나에 인스턴스 하나, `skinRecord` 루트 상수). 넘침은 R18 규칙(이번은 조각 없이 `Unsupported` 알림 — 조각은 RS12d 측정 뒤).
- **시험.** Sandbox 장면 W: 절차 skinned 상자 메시 둘(영향 4·영향 8, 본 셋 — 위쪽 본이 회전·이동한 pose)과 같은 pose로 CPU skin한 정적 메시를 같은 자리에 따로 그린 run을 비교한다. 두 경로 깊이·GBuffer A(법선)·장면 색, 그림자 맵(그림자 frame), 투명 머티리얼 하나가 허용 안(float 순서 차 — 경계 픽셀 비율 상한)이고 skinned 픽셀·움직인 픽셀 하한. 단위: `RenderScene` skin pose 적용·거부(본 수 다름, 정적 메시에 SkinnedMesh), 레코드 배치(헤더·열), 셰이더 타입 열거(SkinnedMesh 조합 수).

- **구현 기록(개정 322).** 위 세부와 다르게 정한 것:
  - 레코드 헤더는 uint 비트가 아니라 **정수값 float**이다(typed buffer float의 비트 패턴은 장치가 denormal을 0으로 내릴 수 있다). morph 없음은 -1이다.
  - 영향 4개 메시의 둘째 벌(location 10·11)은 공용 기본 stream의 `UByte4`(offset 4)·`UByte4Unorm`(offset 8) 0 바이트다. 같은 버퍼·stride이고 offset이 한 정점 안인 메시 stream(영향 8개의 두 벌)은 장치 stream 하나에 attribute offset으로 묶는다(interleave).
  - 머티리얼 정점 location은 12개(`MaterialLocationCount`), 파이프라인 이름 자리(`MaxPipelineNamedSlots`)·그리기 buffer view(`MaxDrawBufferViews`)는 8이다(렌더러 개정 491에서 16 — 45.2.10절. skin 자료 자리 `SkinDataSlot` 4 — 위치 전용 pass 자원 지도가 4자리로 넘쳤다).
  - 머티리얼 없는 위치 전용 그리기는 그리기마다 상수 자리·자원 지도를 가질 수 있다(`DrawBatch::slotMap`·`resourceMap`). skinned 위치 전용 셰이더는 skin 자료 때문에 정적 셰이더와 자리가 달라, pass 지도(정적 셰이더 것)로 묶으면 view 상수가 엇갈려 아무것도 그리지 않았다.
  - skin 셰이더는 영향 여덟을 펼친 비-inout 함수다. FXC(D3D11)가 조건부 inout 구조체 쓰기를 미초기화(X4000)로, 한 번 도는 반복문을 X3557로 보고 엔진 셰이더 -WX가 쿠킹을 막았다.
  - 이전 pose는 이미 장면이 갖는다(이 프레임 첫 갱신이면 이전 = 직전 현재, teleport·첫 pose면 이전 = 새 값). velocity pass는 `GetVertexInputPreviousLocalPosition`으로 읽는다. 움직임 판정(`IsInstanceMoving`·`HasSceneChanges`에 pose 넣기)과 velocity 대조는 RS12b다.
  - 장면 W는 기둥(120 cm, 6마디, 본 셋, z에 따른 가중 — 영향 8개는 같은 가중을 두 벌로 나눔) 한 개를 run 셋(GPU pose, CPU skin 정적 메시, GPU bind)으로 그려 Forward+·Deferred 깊이·장면 색·GBuffer A 법선을 대조한다. 그림자는 directional 그림자가 바닥에 지는 장면 색으로 함께 본다. 투명 skinned 대조는 TestContent에 skinned 사용 투명 머티리얼이 필요해 RS12d로 미룬다.
  - 같이 고친 것: `MaterialCookProcessorTests`가 VC4a(VoxelMaterial 짝) 뒤 맞지 않던 항목 수·텍스처 예산·기본 머티리얼 정점 입력 수를 바로잡았다.

#### 38.5b RS12b 세부(개정 323)

- **움직임 판정.** `IsInstanceMoving(scene, row)`는 변환이 바뀐 행에 더해 **이번 프레임에 pose가 바뀐 skinned 행**도 참이다. `RenderScene::IsSkinMoving(row)`는 이번 프레임(`LastFrame`)에 pose 갱신이 있고, 이전 본과 현재 본이 한 값이라도 다르면 참이다. 그래서 첫 pose·teleport(이전 = 새 값)와 pose가 오지 않은 프레임(이전 = 현재)은 움직이지 않는다. velocity pass는 이 행을 SkinnedMesh 위치 전용 velocity 셰이더로 그린다. 셰이더는 `GetVertexInputPreviousLocalPosition`(이전 본)과 이전 변환을 쓴다. 움직이지 않는 skinned 행은 정적 행처럼 velocity를 쓰지 않는다(카메라 움직임은 depth 재구성). UE와 같다: UE도 본 갱신 프레임 번호(`BoneUpdatedFrameNumber`)가 이번 프레임이 아니면 이전 = 현재를 쓴다(SH/GpuSkinVertexFactory.ush:614).
- **PathTracing 무효화.** `skinPoses`가 비지 않은 packet은 장면을 바꾼다(`HasSceneChanges`). UE는 morph 갱신(EP/SkeletalRenderGPUSkin.cpp:418–421)과 skinned 컴포넌트의 bounds·변환 갱신(`UpdatePrimitiveTransform`)으로 누적을 버린다. Rocks는 pose가 bounds를 바꾸지 않으므로 pose 목록 자체를 변경으로 본다.
- **시험.**
  - Sandbox 장면 W에 velocity run 셋을 더한다(영향 4개, 두 경로). 이전 pose는 결정 pose의 절반 각도·이동이다.
    - **pose 바뀜**: 첫 프레임에 이전 pose, 내보내는 프레임에 결정 pose를 보낸다.
    - **teleport**: 내보내는 프레임의 pose가 teleport다.
    - **pose 유지**: 내보내기 한 프레임 전에 결정 pose를 보내고 내보내는 프레임에는 보내지 않는다.
  - velocity CPU 참조는 픽셀 중심 광선을 CPU skin한 현재 삼각형에 쏴서 맞은 삼각형과 world 무게중심을 구한다. 같은 무게중심으로 이전 pose skin 정점을 보간한 점의 이전 view UV에서 현재 UV를 뺀다. GPU가 원근 보정 보간한 이전 clip 위치와 같은 값이다(선형이라).
  - 경계(이웃 8 픽셀의 맞은 삼각형 쪽 — 기둥·바닥·빈 곳이 다름)는 뺀다. 허용 오차는 장면 C와 같은 1e-3 UV다.
  - 바닥과 빈 곳은 마커(65504, 0)다. teleport·pose 유지 run은 기둥도 마커다.
  - pose 바뀜 run은 깊이·색이 결정 pose CPU run과 같아야 하고, 기둥 velocity 픽셀 하한(300)을 둔다.
  - 단위 시험: `IsSkinMoving`·`IsInstanceMoving`(첫 pose·변경·유지·teleport·같은 값 다시 보냄)과 PathTracing 무효화(pose만 있는 packet)를 본다.

#### 38.5c RS12c 세부(개정 324)

- **누적 방식 바로잡음(38.2절·EngineShaders SLD17 대신).** UE는 활성 morph 항목을 정점에 흩어 정수 고정소수점 `InterlockedAdd`로 더한다(SH/MorphTargets.usf:113–157). Rocks의 `RWBuffer`는 GLES에서 image buffer이고 GLES 3.1은 image atomic이 core가 아니다. 엔진 compute도 모두 atomic 없이 결정적으로 짰다(빛 격자·간접 인자·SSS 타일). 38.2절의 morph마다 dispatch하는 안은 dispatch 사이 쓰기 barrier가 morph 수만큼 든다. 그래서 **정점 기준 gather**로 한다: 스레드 하나가 정점 하나를 맡아 그 정점에 닿는 morph 항목을 고정 순서(morph 번호 오름차순)로 `가중치 × 변화량` 더한다. 원자 연산·barrier가 없고 dispatch 하나이며 순서가 고정이라 모든 형식에서 결정적이다. 결과(정점마다 위치·법선 변화량 합)는 UE normalize pass 뒤 버퍼와 같은 뜻이다. 정수 배율이 없으니 UE의 프레임마다 배율 계산(EP/SkeletalRenderGPUSkin.cpp:1409–1484)도 없다.
- **메시 자료(`RenderMeshDesc`).** morph가 있는 skinned 메시는 다음을 준다(정적 메시·morph 없는 skinned는 비움). 모두 `MeshBufferReadUsage` 버퍼다.
  - `morphTargetCount`: morph 수.
  - `morphOffsets`: 정점마다 uint32, 정점 수 + 1개 prefix(정점 v의 항목은 `[offsets[v], offsets[v + 1])`). `R32Uint`로 읽는다.
  - `morphEntries`: 항목마다 16 byte `uint4`(x morph 번호, y half2(위치 x·y), z half2(위치 z·법선 x), w half2(법선 y·z)). 정점 순, 한 정점 안은 morph 번호 오름차순이다. `R32G32B32A32Uint`로 읽는다.
  - MR2의 morph별 희소 목록(렌더 정점 번호, 위치·법선 `Half4`)과 같은 값을 정점 순으로 다시 놓은 것이다. 바꾸는 일은 skinned 렌더 캐시 쿠킹(RS12d)이 한다.
  - 검사(메시 추가 거부, Error): skinned가 아닌 메시의 morph, `morphTargetCount` 0인데 버퍼가 있음 또는 그 반대, 정점 수 0.
- **장면 API.** `RenderSkinPose::morphWeights`(`Span<const float>`)는 메시 morph 수와 같은 수다(morph 없는 메시는 0개). 다르거나 유한하지 않으면 그 갱신을 거부한다(Error). 장면은 가중치도 본처럼 현재·이전을 갖는다(첫 갱신·teleport·갱신 없는 프레임 규칙 같음). `IsSkinMoving`은 가중치가 바뀌어도 참이다. 음수·1 넘는 가중치도 그대로 쓴다(UE와 같다).
- **프레임 자료.** 그리는 morph skinned 행마다:
  - 가중치를 `MorphWeights`(`R32Float` typed, 행마다 현재 morph 수 + 이전 morph 수)에 올린다.
  - gather CS(`MorphGatherCompute`, 64 스레드, 정점마다 하나)가 `MorphDeltas`(`R32Uint` RW, 정점마다 uint 8 = 위치 xyz·0·법선 xyz·0의 float 비트)의 현재 구간에 쓴다.
  - 가중치가 이번 프레임에 바뀌었으면(이전 ≠ 현재) 이전 가중치로 한 번 더 dispatch해 이전 구간에 쓴다. 아니면 이전 구간 = 현재 구간이다.
  - 현재·이전 가중치가 모두 0이면 dispatch하지 않고 morph 없음으로 그린다.
  - 넘침(`MorphDeltas` 원소가 `texelBufferElements` 초과)은 skin 레코드와 같은 규칙이다(`Unsupported` 알림, 그 행은 그리지 않는다 — Error 한 번).
- **skin 레코드.** 헤더 w(morph 자리)는 morph 헤더 원소 번호다(없으면 -1). morph 헤더는 레코드 헤더 바로 다음 float4 하나(정수값 float: 현재 변화량 첫 uint 원소, 이전 변화량 첫 uint 원소, 정점 수, 0)이고 본 열은 그 뒤다.
- **셰이더.** `SkinnedMeshMorphVertexInput.rsh`는 `STATIC_MESH_SKINNED 1`·`STATIC_MESH_MORPH 1`로 같은 원문을 include한다. 입력에 `uint vertexId : SV_VertexID`를 더한다(그리기는 base vertex 0 — index 값이 정점 번호). skin 전에:
  - 위치에 변화량을 더한다(이전 위치는 이전 변화량).
  - 법선은 `normalize(N + dN)`이다.
  - tangent는 새 법선에 대해 직교화한 `normalize(T − dot(T, N′)N′)`이다(UE GpuSkinVertexFactory.ush:742–747).
  - 헤더 w가 -1이면 더하지 않는다.
  - `SceneResources`에 `morphDeltas`(`ShaderBuffer<uint>`)를 더한다(메시 pass 자원 이름 자리 하나 — 8 안).
- **셰이더 타입·머티리얼.** 메시 정점 입력이 셋(StaticMesh·SkinnedMesh·SkinnedMeshMorph)이 된다. 엔진 기본 머티리얼과 엔진 위치 전용 pass는 셋 다 연다. 프로젝트 머티리얼은 쿠커의 사용 대상에 있을 때만 갖는다. morph 메시를 그 퍼뮤테이션이 없는 머티리얼로 그리면 엔진 기본 머티리얼로 대체한다(Warning 한 번 — 38.4절 규칙).
- **시험.**
  - 장면 W morph: 기둥에 morph 둘을 더한다.
    - A: 가운데 고리(z 60) 정점이 바깥으로 10 cm 부풀고 법선이 기운다.
    - B: 윗면 정점이 y로 14 cm 옮겨진다.
  - 가중치 (0.75, −0.4)와 결정 pose로 GPU run을 그린다. CPU 참조는 같은 half 변화량을 가중 합해 skin한 정적 메시다. 깊이·색·법선 대조(영향 4, 두 경로)와, morph가 실제로 움직인 픽셀 하한(morph 없는 결정 pose run 대비)을 본다.
  - velocity run: 첫 프레임 (0.25, 0.2)·이전 pose → 내보내는 프레임 (0.75, −0.4)·결정 pose. CPU 참조는 이전 가중치·이전 pose로 만든 이전 정점을 광선 무게중심으로 보간한다(38.5b절 방식).
  - 단위: 메시 morph 검사·가중치 적용·거부·`IsSkinMoving`(가중치만 바뀜)·레코드 morph 헤더·셰이더 타입 열거(정점 입력 셋).
- **구현 기록(개정 325).**
  - 메시 morph 버퍼 시작 byte는 원소 크기 배수다(offsets 4, entries 16 — `RenderMorphOffsetBytes`·`RenderMorphEntryBytes`, 아니면 메시 추가 거부). gather CS는 시작 원소를 상수(`MorphGatherConstants::sources`)로 받는다.
  - gather pass가 하나도 없는 프레임(작업 없음·모두 준비 안 됨)은 0 하나를 올린 읽기 버퍼를 `morphDeltas`에 묶는다. 그래프는 만든 pass 없는 버퍼 읽기를 거부한다.
  - morph 자료 버퍼가 아직 준비되지 않았거나 gather 파이프라인이 없으면, 그 행의 skin 레코드를 지워 이번 프레임 그리지 않는다(Error 한 번 — morph 없이 조용히 그리지 않는다).
  - 위치 전용 pass·머티리얼 pass는 메시 morph 수로 SkinnedMesh·SkinnedMeshMorph 셰이더를 고른다. 이름 자리는 `MorphDeltasSlot` 5다.
  - 장면 W morph 수치는 부풂 10 cm·윗면 이동 14 cm다(6·8 cm는 morph로 움직인 픽셀이 293개로 하한 300 아래).
  - 결과: 네 형식 모두 morph·morph 변경 run의 깊이·색·법선 어긋남 0, morph로 움직인 픽셀 353, velocity 어긋남 0(최대 3.1e-5 UV).
- **RS12d로 미룸.** 쿠킹이 morph별 희소 목록을 정점 순으로 바꾸는 일, 컴포넌트의 morph 가중치 전달, 투명 skinned 대조.

#### 38.5d RS12d 세부(개정 326)

경로 약어: **WI/** = `Engine/Source/Runtime/WorldIntegration`, **MS/** = `Engine/Source/Runtime/Mesh/Public/Mesh/SkeletalMesh`.

- **현재 상태(조사).**
  - 쿠킹 LOD(MS/SkinnedRenderLod.h:35–67)는 한 blob 안 stream들이다: 위치 Float3, 기저 한 stream에 원소 둘(tangent·법선 Byte4/Short4Snorm), UV 쌍, 색(전부 흰색이면 없음), 영향 번호(bone map ≤ 256이면 UByte4, 아니면 UShort4), 가중치(합 255면 UByte4Unorm, 아니면 UShort4Unorm — 번호 폭과 따로), 영향 8개는 같은 stream에 원소 둘 interleave, index UInt16/32.
  - 번호는 LOD 통합 bone map 순이고 section은 섹션 분할 없음(R18)이다.
  - morph는 morph마다 희소 목록(`SkinnedMorphTarget` — 항목 20 byte: uint32 정점 + Half4 위치 + Half4 법선, 정점 오름차순, MS/SkinnedMorphTarget.h:13–26)이다.
  - `SkinnedMeshComponent`는 `SkinningMatrixHistory`(현재 = LOD bone map 순 `SkinningMatrix` — `RenderSkinBone`과 같은 배치)와 `MorphWeights()`(예측 LOD morph 순)를 갖지만 render state가 없다(WI/Components/SkinnedMeshComponent.h:24 "렌더 proxy는 RS12").
  - 렌더 장면 서브시스템은 `StaticMeshComponent` 전용이고 정적 메시 캐시는 LOD 0·stream 8자리다.
- **나눔.**

| 단계 | 내용 |
|---|---|
| RS12d1 | skinned 렌더 캐시: 쿠킹 LOD → `RenderMeshDesc`(stream 12자리, skin·morph 필드), morph 목록 → 정점 순 CSR 변환, LOD마다 메시 하나, 업로드·상태·해제. 위치 상수를 RenderData로 옮긴다 |
| RS12d2 | 컴포넌트 render state: 서브시스템이 skinned 컴포넌트를 primitive로 다루고(종류 마커), 인스턴스 `SkinnedMesh` 추가, 프레임마다 pose·morph 가중치, LOD가 바뀌면 그 LOD 메시로 다시 추가 |
| RS12d3 | 투명 skinned 대조(TestContent 투명 머티리얼에 `SkinnedMesh` 사용 대상 선언), Sandbox 장면 W에 컴포넌트 경로 run(같은 GPU 결과) |

- **RS12d1 결정.**
  - **CSR 변환은 업로드 때 렌더 캐시가 한다**(38.5c절의 "쿠킹이 바꾼다"를 바꿈). 메시 에셋 형식(메시 세션 소유)을 바꾸지 않고, 변환은 항목 수에 비례하는 CPU 한 번이다(정점마다 개수 → prefix → 채우기, morph 번호 오름차순은 morph 순서대로 채워서 저절로 맞다). 항목의 Half4 w(0)는 버린다.
  - 메시 버퍼 하나에 LOD blob 그대로 + 정렬(16 byte) 뒤 offsets + entries를 붙여 올린다(정적 캐시와 같은 `RenderBufferUpload`, 용도 Vertex | Index | `MeshBufferReadUsage`).
  - stream 배치: 기저 원소 둘 → location 1·2(같은 버퍼, offset·offset + 원소 크기, stride 원소 크기 × 2), UV 쌍 → 3–6, 색 → 7, 영향 번호·가중치 → 8·9, 영향 8개면 10·11(같은 stream, 두 번째 원소).
  - 위치 상수(`RenderMeshBoneIndicesLocation` 등 8–11, 영향 수 4·8)를 `RenderData/RenderMeshDesc.h`로 옮긴다. WorldIntegration은 Renderer에 의존하지 않는다. Renderer는 그 이름을 그대로 쓴다.
  - 캐시 키는 (에셋, LOD)다. 데이터가 빈 LOD(`vertexCount` 0)는 Failed다(조용히 다른 LOD로 바꾸지 않는다 — 요청자가 있는 LOD를 고른다).
  - bounds는 메시 확장 bounds(`SkeletalMeshExtendedBounds`)다. 본이 움직여도 bounds가 고정이라 culling이 skinned 정점을 자르지 않게 한다. 인스턴스 bounds 갱신은 하지 않는다(UE도 컴포넌트 bounds는 물리 자산·고정 확장 — 주의만).
  - 시험(단위): 쿠킹 LOD 시험 바이트(`Mesh/Tests/SkinnedLodTestBytes.h`)로 stream 배치(영향 4·8, 번호·가중치 폭 둘)와 CSR(정점별 항목·순서·half 값)을 대조하고, 빈 LOD Failed, 해제 뒤 handle 회수를 본다.
- **RS12d1 구현 기록(개정 327).**
  - 범위를 순수 변환으로 줄였다: `MakeSkinnedMeshRenderDesc`·`BuildSkinnedMorphCsr`·`SkinnedMeshUploadLayoutOf`(WI/Meshes/SkinnedMeshRenderDesc.h)와 단위 시험이다.
  - 캐시(에셋·LOD별 업로드·상태·해제)는 RS12d2로 옮긴다. 정적 메시 캐시를 베끼면 수명·통지 코드가 둘이 되므로, 정적 캐시를 (에셋, LOD, 종류) 키로 일반화하는 쪽을 그 단계에서 정한다.
  - 정적·skinned 공통 stream·index·section 변환은 WI 내부 헤더 `MeshRenderDescCommon.h`(템플릿 `FillCommon`)로 뺐다. 정적 변환도 이것을 쓴다(동작 같음 — 기존 시험 통과).
  - location 상수(0–11, UV 쌍 수, 영향 수 4·8, morph 원소 크기)는 `RenderData/RenderMeshDesc.h`로 옮겼다.
  - CSR은 정점마다 개수 → prefix → morph 순서대로 채우고, offsets를 cursor로 썼다가 한 칸씩 되돌린다(추가 배열 없음).
- **RS12d2 세부(개정 328).**
  - **메시 키.** 렌더 메시는 `RenderMeshKey{asset, lod, kind}`(kind `Static`·`Skinned`)로 찾는다. 정적 메시는 lod 0이다(정적 LOD 선택은 RS 후속 — 지금과 같다). skinned는 LOD마다 bone map이 달라 LOD마다 렌더 메시 하나다.
  - **캐시 일반화.**
    - `StaticMeshRenderCache` → `MeshRenderCache`, `StaticMeshRenderInfo`·`StaticMeshRenderState` → `MeshRenderInfo`·`MeshRenderState`(하위호환 없이 이름을 바꾼다).
    - 수명·통지·Retire 규칙은 그대로이고, `Upload`만 종류로 갈린다. 정적은 StaticMesh LOD 0 → `MakeStaticMeshRenderDesc`이다. skinned는 SkeletalMesh LOD → `BuildSkinnedMorphCsr` → `SkinnedMeshUploadLayoutOf`(버퍼 크기 = layout 전체) → `MakeSkinnedMeshRenderDesc`, bounds `SkeletalMeshExtendedBounds`이다.
    - 요청 타입은 종류마다 StaticMesh·SkeletalMesh다.
    - `RenderSceneResources`·`RenderSceneConnection`(메시 테이블·slot·sendable·retire)도 키를 `RenderMeshKey`로 바꾼다.
  - **서브시스템.**
    - `AddPrimitive`는 컴포넌트 종류(정적·skinned)를 프리미티브에 적는다.
    - 공통 값(변환·visible·그림자·decal·contact shadow 플래그, section 머티리얼 `RenderMaterial`)은 `MeshComponent` 공통 접근으로 읽는다.
    - skinned 프리미티브는 다음을 따른다.
      - 메시 = (skinned 에셋, 컴포넌트 `PredictedLod()`, Skinned), 인스턴스 kind `SkinnedMesh`다.
      - Live 중 예측 LOD가 바뀌면 옛 LOD로 계속 그리다가 새 LOD가 준비된 뒤 바꾼다(MeshEditor 13.3절). 새 인스턴스의 첫 pose는 렌더러 규칙상 teleport(velocity 0 한 프레임)다. UE도 LOD가 바뀐 프레임은 이전 본이 새 LOD 배치가 아니어서 이전 위치를 쓰지 못한다 — 주의만.
  - **pose 전송.**
    - Live skinned 프리미티브(추가가 갔거나 이번 packet에 실림)는 컴포넌트 skinning이 새 프레임을 만들었을 때만(컴포넌트 skinning 프레임 번호가 마지막으로 보낸 값과 다름) `skinPoses`에 싣는다. 내용은 `SkinningHistory().Current()`(LOD bone map 순 — `RenderSkinBone`과 같은 배치)와 `MorphWeights()`의 arena 복사본이다.
    - 매 프레임 보내지 않는 까닭은 pose 목록이 PathTracing 누적을 지우기 때문이다(38.5b절).
    - 본 수가 그 LOD bone map 크기와 다르거나 가중치 수가 그 LOD morph 수와 다르면(skinning이 아직 옛 LOD 배치) 그 프레임은 싣지 않는다.
    - 받아들여지지 않은 packet이면 다음 프레임에 다시 싣는다.
  - **컴포넌트.**
    - `SkinnedMeshComponent`가 Render 상태를 원하고(`WantsSystemState(Render)`), 만들기·없애기·변환 마커·메시 바뀜은 정적 메시 컴포넌트와 같다.
    - `SkeletalMeshComponent`의 Physics 상태 override는 base를 이어 부른다.
    - 컴포넌트는 skinning 프레임 번호 접근자를 준다.
  - **시험(단위).**
    - 가짜 자원 장면 시험: skinned 프리미티브 추가(메시 키 LOD·Skinned, 인스턴스 kind), pose는 skinning 프레임이 바뀔 때만, 본·가중치 수 다르면 싣지 않음, 예측 LOD 바뀜은 제거 + 새 키 추가, 받아들여지지 않은 packet 뒤 다시 실음.
    - 캐시 시험: 실제 쿠킹 skeletal LOD 업로드 크기·기술(가능한 범위 — 정적 캐시 시험과 같은 도구).
- **RS12d2 구현 기록(개정 329).**
  - 두 번에 나눴다.
    - RS12d2a(f611b0cbd): 캐시·키 일반화와 skinned 업로드다. 연결의 `Use`·`Unuse`는 키 타입 템플릿, 해제 대기 항목은 `released` 마커다(메시는 키를 `mesh`에 둔다).
    - RS12d2b: 컴포넌트·서브시스템이다.
  - Render 상태 공통 몫(`CreateRenderPrimitive`·`DestroyRenderPrimitive`·`MarkRenderPrimitiveTransformDirty`와 프리미티브 id)은 `MeshComponent`로 올렸다. 정적·skinned 컴포넌트는 override에서 이것만 부른다(베끼지 않음).
  - `SkinnedMeshComponent::RenderLod()`(예측 LOD를 LOD 수로 자름)를 skinning과 렌더 장면이 같이 쓴다. skinning frame·LOD 접근자(`HasSkinningFrame`·`SkinningFrame`·`SkinningLod`)를 더했다.
  - 서브시스템은 공통 값(변환·플래그)을 `With<MeshComponent>`로 읽고, 메시 키·section 머티리얼은 종류별 `With`로 읽는다(generic lambda 하나). Live skinned 프리미티브의 `RenderLod`가 메시 키 LOD와 다르면 `RestartPrimitive`(제거 쌓기·자원 놓기·대기)다.
  - pose는 `BuildSkinPose`가 싣는다. 조건은 새 skinning frame, 같은 LOD 배치, 본 수 = 메시 boneCount, 가중치 수 = 메시 morph 수다. `SkinningMatrix`→`RenderSkinBone`은 배치가 같아 복사한다(static_assert). 받아들여진 frame만 기억한다.
  - 시험: `WorldIntegration_RenderSceneSendsSkinnedPoses`. 가짜 자원은 skinned 키에 LOD 기술(본 2, morph LOD + 1)을 주고, 시험 skinned 자산 도구(`SkinnedAssets`)는 시험 묶음 타입 템플릿이 됐다.
- **RS12d3 세부(개정 330).**
  - **투명 skinned 대조.**
    - TestContent `M_Translucent`(Unlit 투명, emissive 0.9·0.2·0.1, opacity 0.35)의 사용 대상에 `SkinnedMesh`를 더한다(`usage.vertexInputs` — 그 퍼뮤테이션을 쿠킹한다, 기존 시험은 그대로).
    - 장면 W에 투명 run 쌍을 더한다. 기둥 section 머티리얼이 `M_Translucent`이고, GPU skinning(결정 pose)과 CPU skin 정적 메시를 그린다.
    - 투명은 깊이를 쓰지 않으므로 두 경로 장면 색만 대조한다(허용·경계 비율 상한은 불투명과 같다).
    - 공허 방지: 같은 pose의 불투명 GPU run과 색이 다른 픽셀(투명 기둥이 실제로 그려진 자리)이 하한(300) 이상이다.
  - **Sandbox 컴포넌트 경로 run은 미룬다.** TestContent에 쿠킹 skeletal 메시 자산이 없다(가져오기·쿠킹 경로는 메시 세션 몫이고 시연 자산은 최종 화면 단계에서 정한다). 컴포넌트 → 렌더러 경로는 RS12d2 단위 시험(메시 키·인스턴스 kind·pose 전송·LOD 재추가)과 RS12a–c 장면 W(같은 렌더러 API)로 덮는다.
  - **구현 기록(개정 331).** 머티리얼 원문의 목록 값은 쉼표 목록 텍스트(`"usage.vertexInputs": "StaticMesh,SkinnedMesh"`)다. JSON 배열은 값 텍스트가 아니라 거부되고, 괄호는 이름에 들어가 등록되지 않은 정점 입력이 된다. 결과: 네 형식 모두 투명 기둥 픽셀 967, 두 경로 색 어긋남 0.
  - **RS12 끝.** 남은 후속: 조각 view(skin 레코드 넘침 — RS12d 측정 뒤), skin cache(compute), 컴포넌트 경로 시연(최종 화면).

#### 38.5e RS12e 천 정점 입력 SkinnedMeshCloth(개정 445 — 천 CX8b, 개정 448 — RS12e2 구현 기록, 개정 452 — RS12e3 세부·구현 기록)

[천 시뮬레이션](../ClothSimulation/05-Render.ko.md) 5.2절 요청 CXR1의 구현 설계다. 렌더 세션이 동의해(2026-12-18) 물리 세션이 구현한다. 식은 천 14.2절 CPU 참조 `ApplyClothToRenderVertices`(UE 정점 팩토리 천 갈래)이고, GPU 결과는 그 함수와 대조한다.

**UE 근거**(EP/ = `Engine/Source/Runtime/Engine/Private`, SH/ = `Engine/Shaders/Private`).

- 천 데이터가 있는 섹션은 늘 천 정점 팩토리(`TGPUSkinAPEXClothVertexFactory` — `GPUSKIN_APEX_CLOTH`)로 그린다. 시뮬레이션 결과가 없거나 결과 LOD가 그리는 LOD보다 크면 `bEnabled`가 거짓이고 skin만 쓴다(EP/SkeletalRenderGPUSkin.cpp:1143–1182).
- 천 섹션에는 morph를 적용하지 않는다(`bSectionUsingMorph`에 `!bSectionUsingCloth` — :1147).
- 천 섹션 머티리얼에 `MATUSAGE_Clothing`이 없으면 Warning 뒤 기본 머티리얼이다(EP/SkeletalMeshSceneProxy.cpp:242–255).
- 위치·기저 식은 SH/GpuSkinVertexFactory.ush `ClothingPosition`(:419–489)·`SkinTangents`(:649–768)·`VertexFactoryGetInstanceSpacePosition`(:840–849)이다. 이전 위치는 이전 시뮬레이션 버퍼와 `PreviousClothToLocal`로 같은 식을 부르고, 섞기 무게·world scale은 지금 값이다(:941–947). 이전 버퍼가 아직 없으면(첫 프레임) 지금 버퍼를 쓴다(EP/GPUSkinVertexFactory.cpp `GetClothBufferIndexForReading`).
- 시뮬레이션 위치·법선은 프레임마다 정점당 float 6개로 올린다(`UpdateClothSimulationData`).
- skin cache compute 갈래의 세 차이는 따르지 않는다(천 14.2절).

**결정(권장안).**

1. **compute 한 번 + VS 섞기.** UE VS는 정점마다 영향 다섯을 pass마다 다시 계산한다(depth·base·그림자 cascade·velocity). Rocks는 morph gather(38.5c절)처럼 CS `ClothDeformCompute`가 프레임에 한 번, 천 섹션 정점마다 천 점·기저·섞기 무게를 버퍼에 쓴다. VS는 그 값과 skin 결과를 섞기만 한다. 원자 연산이 없고 정점마다 독립이라 결정적이다. 식은 UE 정점 팩토리 경로와 같다(합 순서도 영향 순서 그대로).
2. **천 결과 버퍼 `SceneResources::clothVertices`**(`ShaderBuffer<uint32>`, R32Uint — 자원 자리 `ClothVerticesSlot` 6). 새 공유 상수 slot은 만들지 않는다(16 중 12 사용). 천 그리기가 없으면 1원소 0이다. `SkinnedMeshCloth` 정점 입력만 읽는다.
   - 현재 구간은 섹션 정점마다 uint 12개(float 비트)다: (P′.xyz, w_t), (X_c.xyz, 0), (Z_c.xyz, 0). P′ = `clothToLocal`로 옮긴 천 점, w_t = blendWeight × simul이다. X_c·Z_c는 천 14.2절 6의 천 기저다(`TransformVector` 뒤 정규화하지 않음). w_t가 0인 정점(영향 0이 0xFFFF, W ≤ 1e-4)은 모두 0이다(VS가 0을 곱한다 — UE의 단위 기저 대신 0이어도 결과가 같다).
   - 이전 구간은 정점마다 uint 4개 (P′_prev.xyz, w_t_prev)다. 이전 시뮬레이션 값·이전 `clothToLocal`과 지금 blendWeight·worldScale로 계산한다. 이전이 지금과 같으면 따로 계산하지 않고 이전 구간 = 현재 구간이다(stride 3 quad).
3. **메시 자료 `RenderMeshDesc::clothSections`**(`Span<const RenderMeshClothSection>` — section 번호 엄격 증가). 항목마다 다음 값이다.
   - `section`(메시 section 번호), `dataIndex`(천 데이터 번호 — 쿠킹 `SkinnedClothSection::dataIndex`), `firstVertex`·`vertexCount`(섹션 정점 구간), `influenceCount`(1·5), `requiredSimVertices`(매핑이 쓰는 시뮬레이션 정점 번호 최댓값 + 1 — 업로드 때 매핑을 한 번 훑어 구한다, 0xFFFF 영향의 번호는 보지 않음).
   - `mappingsBuffer`·`mappingsOffset`(메시 버퍼와 그 안 시작 byte, 4 byte 배수)이다. 쿠킹 LOD 덩어리 안 매핑 stream을 그대로 쓴다(64 byte 매핑 — 천 7.7.3절 배치). 덩어리 안 시작이 4 byte 정렬일 뿐이라 R32Uint view로 읽는다.
   - 검사(메시 추가 거부): skinned 메시가 아님, section 범위 밖·순서, 영향 수, 정점 구간이 메시 밖, 시작 byte가 4의 배수가 아님, `requiredSimVertices` 0, dataIndex 중복(섹션 하나에 dataIndex 하나 — 쿠킹 검사와 같음).
4. **장면 API `SceneChangeList::clothUpdates`**(skinPoses 다음에 적용). `RenderClothUpdate{id, data, blendWeight, worldScale, teleport}`이고 `data`는 `Span<const RenderClothData>`다.
   - `RenderClothData{dataIndex, positions, normals, clothToLocal}`이다. positions·normals는 `Span<const Vec3>`(출력 공간 — 기준 본 공간, 천 3.2절)이다. `clothToLocal`은 `RenderSkinBone`(행 벡터 4×3 affine의 열 셋 — 기준 본 → 컴포넌트, 컴포넌트 scale의 역 포함)이다.
   - 갱신은 그 인스턴스의 천 자료 전체를 바꾼다. 빈 `data`면 천을 끈다(천 섹션은 skin만). 갱신이 없는 프레임은 직전 값을 현재·이전으로 쓴다(skin pose 규칙과 같음). 처음 받은 dataIndex와 teleport는 이전 = 현재다. teleport는 그 프레임 동안 유지한다(같은 프레임 뒤 갱신도 이전 = 새 값 — 변환 teleport 규칙과 같음).
   - 거부(그 갱신 전체 — Error, 계약 위반 수): skinned가 아님, 메시에 천 섹션이 없음, 메시 천 섹션에 없는 dataIndex·중복, positions·normals 길이가 다르거나 그 dataIndex 섹션의 `requiredSimVertices`보다 작음, 유한하지 않은 값(위치·법선·행렬·blendWeight·worldScale).
   - 결과 LOD 판정(결과 LOD ≠ 그리는 LOD면 보내지 않음 — 천 5.2절)은 보내는 쪽(CX8c 컴포넌트) 몫이다. 렌더러 메시는 LOD 하나라 LOD를 모른다.
   - `IsSkinMoving`은 이번 프레임 천 갱신이 있고 이전 ≠ 현재(위치·법선·행렬 중 하나)여도 참이다. 값이 바뀐 갱신(자료 구성·직전 현재와 다른 값·섞기 무게·world scale)만 `ShapeFrame`을 올리고 `HasSceneChanges`도 그때만 참이다(PathTracing 누적 무효화 — 천 CX8c가 매 packet 보내므로 목록 유무로 판단하지 않는다, 천 14.3절).
5. **프레임 자료**(`BuildSkinRecords` 확장 — `ClothFrameData`).
   - 천 섹션(skinned 행 × 메시 천 섹션)마다 레코드 묶음 2원소를 행 레코드 뒤에 붙인다. 헤더 복사본(x·y·z는 행 헤더와 같음, w = 천 헤더 원소 또는 -1)과 천 헤더(정수값 float — 현재 quad, 이전 quad, `firstVertex`, 이전 stride quad 수 1·3)다. 그 섹션 dataIndex의 자료가 없으면 w = -1(skin만)이다.
   - 그리기는 `SkinRecordOf(row, section)`으로 묶음 헤더를 받는다(천 섹션이 아니면 행 레코드). 천 섹션 정점 입력은 w를 천 헤더로만 읽는다(morph 없음 — UE).
   - 시뮬레이션 자료 `ClothSimData`(RGBA32Float typed, CS만 읽음)는 작업마다 헤더 4원소(clothToLocal 열 셋, (|worldScale|.xyz, blendWeight))와 시뮬레이션 정점마다 2원소((위치, 0), (법선, 0))다. 작업은 섹션마다 현재 하나, 움직였으면 이전 하나 더다(이전 자료 구간은 따로).
   - 원소 합(레코드·`ClothSimData`·`clothVertices`)이 `texelBufferElements`를 넘으면 결정 R18 넘침 규칙이다(`Unsupported` — 조용히 빼지 않는다).
6. **CS `ClothDeformCompute`**(64 스레드, 원문 `/Engine/Private/Skinning/ClothDeform.rsf`, 퍼뮤테이션 없음, 모든 형식).
   - 읽기 `Buffer<uint> ClothMappings`(메시 버퍼 R32Uint view), `Buffer<float4> ClothSimData`, 쓰기 `RWBuffer<uint> ClothVerticesOut`(r32ui)다.
   - 상수 `ClothDeformConstants{counts(정점 수, 영향 수, 자료 헤더 원소, 출력 첫 uint), sources(매핑 첫 uint 원소, 시뮬레이션 정점 수, 출력 stride quad 수 3·1, 0)}`이다.
   - 시뮬레이션 번호는 `min(번호, 정점 수 − 1)`로 읽는다(장면 검사를 통과했으면 무동작 — 범위 밖 GPU 읽기만 막는다).
   - 파이프라인이 없거나 메시 버퍼가 준비되지 않으면 그 천 섹션 묶음을 `NoSkinRecord`로 지워 그 프레임 그리지 않는다(Error 한 번 — 천 없이 조용히 그리지 않는다, morph와 같은 규칙).
7. **정점 입력 `SkinnedMeshCloth`**(`SkinnedMeshClothVertexInput.rsh` — `STATIC_MESH_SKINNED 1`·`STATIC_MESH_CLOTH 1`, MORPH와 함께 쓰면 `#error`). 입력에 `SV_VertexID`를 더한다(base vertex 0).
   - 위치 = lerp(skin 위치, P′, w_t), 이전 위치 = lerp(이전 skin 위치, P′_prev, w_t_prev)다.
   - 기저: skin X·Z(정규화 — RS12a)를 X = X_c·w_t + X·(1 − w_t), Z = Z_c·w_t + Z·(1 − w_t)로 섞고 그 뒤 scale 없는 local → world로 옮긴다(UE `CalcTangentToWorld` — 다시 정규화하지 않음). 부호는 skin과 같다(N.w × 행렬식 부호).
   - 헤더 w가 -1이면 skin만이다.
8. **셰이더 타입·머티리얼.**
   - 이름 `SkinnedMeshCloth`(MaterialSchema `SkinnedMeshClothVertexInputName`, RendererShaders 같은 이름)다. 메시 정점 입력이 넷이 된다. 엔진 기본 머티리얼·엔진 위치 전용 pass(depth·velocity·그림자·Wireframe)는 넷 다 연다.
   - 쿠킹 유도: SkeletalMesh 태그 훅이 어느 LOD에든 `clothSections`가 있으면 `VertexInputType = SkinnedMeshCloth`를 낸다(UE `bUsedWithClothing`). 머티리얼 쿠킹의 암시 StaticMesh 규칙(8.4절 개정 126)에 이 입력도 넣는다.
   - 렌더러 `MaterialGpu::cloth`(그 머티리얼의 SkinnedMeshCloth pass)다. 없으면 엔진 기본 머티리얼로 그린다(Warning 한 번 — 38.4절 규칙, UE 사용 마커 경고와 같음).
9. **pass 고르기.** skinned 그리기의 section이 메시 천 섹션이면 cloth 셰이더, 아니면 morph 수로 SkinnedMesh·SkinnedMeshMorph다(지금 규칙).
10. **GLES 자원 수.** VS가 읽는 typed buffer가 하나 는다(instanceData·instanceIndices·skinData·morphDeltas 다음 clothVertices). GLES31_PC 상한을 낮춘 컴파일 오류 문구로 정점 단계 텍스처 단위 수를 재서 구현 기록에 적는다(44장 개정 443 방식).

**나눔.**

| 단계 | 천 단계 | 내용 |
|---|---|---|
| RS12e1 | CX8b1 | 자료 경로: `RenderMeshClothSection`·메시 테이블 검사, `RenderClothUpdate`·장면 적용·거부·움직임, `BuildSkinRecords` 천 묶음·작업·자료, WorldIntegration 쿠킹 LOD → `clothSections`(`requiredSimVertices` 훑기)와 단위 시험 |
| RS12e2 | CX8b2 | 셰이더·렌더러: `ClothDeform.rsf`·정점 입력·셰이더 타입·`clothVertices` 자원·pass 고르기·`MaterialGpu::cloth`, 쿠킹 유도(태그 훅·암시 StaticMesh), 타입 열거 시험 |
| RS12e3 | CX8b3 | Sandbox 장면 W 천 run: GPU 천과 CPU 참조(`ApplyClothToRenderVertices`로 만든 정적 메시) 대조, 형식 넷 |

**시험.**

- 단위:
  - 메시 테이블: 천 섹션 검사(각 거부 조건).
  - 장면: 갱신 적용·거부(조건마다)·빈 갱신 끔·갱신 없는 프레임 이전 = 현재·teleport·첫 자료·`IsSkinMoving`(천만 바뀜)·`HasSceneChanges`.
  - 레코드: 천 섹션 묶음 배치, 자료 없는 섹션 w = -1, 움직임 여부에 따른 작업 수·이전 stride, 넘침 Unsupported.
  - WorldIntegration: 쿠킹 LOD 시험 바이트의 천 섹션 → `clothSections`(`requiredSimVertices`·시작 byte).
  - 셰이더 타입: 정점 입력 넷·조합 수. 태그 훅: 천 있는 메시가 `SkinnedMeshCloth`를 냄. 머티리얼 쿠킹: 암시 StaticMesh.
- 장면 W(RS12e3): 기둥 윗마디 섹션을 천 섹션으로 한다. 시뮬레이션 메시는 기둥 정점 자체(결정 pose로 CPU skin한 위치 + 결정 변형)이고 매핑은 손으로 만든다(위치 무게중심 (1, 0, 0)·거리 0, 법선 끝점 거리 1, tangent 끝점은 이웃 정점 쪽 중점).
  - run: 영향 하나(blend 1, `clothToLocal` 회전·이동), 영향 다섯(가중 평균·정적 비율, blend 0.75), velocity(이전 시뮬레이션 값이 다름)다.
  - 각 run을 CPU 참조(같은 pose CPU skin → `ApplyClothToRenderVertices` → 정적 메시)와 Forward+·Deferred 깊이·장면 색·GBuffer A 법선으로 대조한다(RS12a 허용·경계 비율). velocity는 38.5b절 방식이다.
  - 천이 움직인 픽셀 하한(같은 pose skinned run 대비)을 둔다.
  - 형식 넷 모두 어긋남 0이어야 한다. 셰이더 include가 바뀌므로 캐시 없는 쿠킹으로 확인한다.

**세부 RS12e3(천 CX8b3, 2026-12-18, 개정 452).** 장면 W 천 run은 영향 4 변종에서만 돈다. 머티리얼은 엔진 기본 머티리얼(법선 맵 없음)이다.

- 메시:
  - GPU 천 run의 기둥은 섹션 둘이다. 섹션 0은 아래 뚜껑(천 아님 — `SkinnedMesh` 셰이더)이고 섹션 1은 옆면·위 뚜껑(천 섹션)이다. index는 아래 뚜껑 삼각형을 앞으로 옮긴 순서다. 천 섹션 정점 구간은 메시 정점 전부이고 dataIndex 0이다. 아래 뚜껑 정점도 구간 안이지만 섹션 1 삼각형이 쓰지 않으므로 skin만 매핑이다.
  - 매핑은 64 byte 배치(`WriteClothRenderMapping`)로 메시 버퍼 하나에 정점 순으로 둔다(시작 byte 0).
  - CPU 참조 run은 섹션 하나 정적 메시다. 정점은 결정 pose CPU skin 결과(`ClothRenderVertex` — X·Z 정규화, Y = normalize(Z × X), 부호 1)에 `ApplyClothToRenderVertices`를 부른 위치·법선(Z)·tangent(X)다.
- 천 정점과 시뮬레이션 메시:
  - 천 정점은 bind z ≥ 80 cm(윗마디 — 본 2 구간)다. 나머지 정점은 영향 0의 비율 칸이 0xFFFF(skin만)다.
  - 시뮬레이션 정점은 메시 정점 전부(번호 같음)다. 정점 i의 값은 결정 pose로 CPU skin한 위치 s_i에 변형 δ_i = (0, 32·t_i, 0) cm를 더한 점, 법선은 normalize(skin 법선 + (0, 0, 0.5·t_i))다. t_i = clamp((bind z − 60) / 60, 0, 1)이다. 둘 다 `clothToLocal`의 역으로 천 공간에 옮긴다(위치는 점, 법선은 회전만).
  - `clothToLocal`은 Z축 20° 회전 + 이동 (5, −3, 10) cm(scale 1)다. 렌더러에는 `ToMatrix` 열 셋(CX8c와 같은 변환)으로, CPU 참조에는 같은 `Transform`으로 넘긴다. worldScale은 1이다.
- 매핑(정점 i, 영향 k — 번호 (i, p, i, 비율 r_k), 무게 w_k):
  - 위치 무게중심 (1, 0, ·)·거리 d_k, 법선 끝점 (1, 0, 0)·거리 d_k + 1이다(천 법선 = 시뮬레이션 법선).
  - tangent 끝점은 짝 정점 p 쪽 점·거리 d_k다. 옆면 짝은 같은 열의 위 줄(맨 윗줄은 아래 줄), 뚜껑 짝은 x 방향 이웃 모서리다. p가 bind tangent 쪽이면 무게중심 (0.5, 0.5, 0), 반대쪽이면 (1.5, −0.5, 0)이라 천 tangent가 늘 skin tangent 쪽이다(면 안에서 tangent가 뒤집혀 보간이 0이 되는 일이 없다).
  - 영향 하나 run: d 0, r 0, blend 1.
  - 영향 다섯 run: w (0.4, 0.3, 0.2, 0.1, 0.25), d (0, 2, 4, 6, 0) cm, r (0, 8192, 16384, 0, 0xFFFF), blend 0.75다. 마지막 영향은 skin만이라 가중 평균에서 빠지고 정적 비율 분모(÷5)에는 든다. w_t = 0.75 × 3.625 / 5다.
- 프레임(셋):
  - 영향 하나 run은 같은 갱신을 프레임마다 보낸다(CX8c처럼). 같은 값 갱신은 움직임이 아니므로 velocity가 쓰이지 않아야 한다(마커 대조).
  - 영향 다섯 run은 첫 프레임에만 보낸다(갱신 없는 프레임은 직전 값 유지).
  - velocity run(영향 하나)은 첫·둘째 프레임에 이전 값(δ × 0.5, `clothToLocal` Z축 10° + 이동 (2, −1, 4) cm)을, 내보내는 프레임에 결정 값을 보낸다. pose는 셋 다 첫 프레임에만 보낸다(skin은 움직이지 않음).
- 대조:
  - 각 GPU run을 같은 값의 CPU 참조 run과 Forward+·Deferred 깊이·장면 색·GBuffer A 법선으로 대조한다(RS12a 허용·경계 비율, `CheckSkinnedScene`). velocity run은 영향 하나 CPU 참조와 대조한다.
  - 움직인 픽셀 하한은 같은 pose GPU skinned run(천 없음)과 다른 픽셀 수다(RS12a 하한 300).
  - velocity run의 velocity는 CPU 참조의 이전·현재 위치로 38.5b절 광선 방식 대조를 한다(기둥 픽셀 전부 — 천이 아닌 정점은 차 0).

**구현 기록 RS12e1(천 CX8b1, 2026-12-18).**

- RenderData: `RenderMeshClothSection`(`RenderMeshClothSection.h`), `RenderClothData`, `RenderClothUpdate`(파일마다 하나)다. 매핑 자리는 morph 전용 이름 `RenderMorphBufferDesc`를 빌리지 않고 `mappingsBuffer`·`mappingsOffset` 두 칸으로 했다(결정 3 문구 고침). `RenderSkinBone`은 `RenderClothData`도 쓰므로 `SceneChangeList.h`에서 `RenderSkinBone.h`로 옮겼다(SceneChangeList가 계속 include — 쓰는 쪽 변경 없음).
- 메시 테이블: `ValidateRenderMeshDesc`에 결정 3 검사와 매핑 버퍼 null·`vertexCount` 0(천 섹션이 있을 때)을 더했다. `RenderMesh::clothSections`로 복사하고 제거 때 비운다.
- 장면: 행마다 천 결과(현재·이전 자리와 값 배열)를 두고 `ClothSlotCount`·`FindClothSlot`·`ClothSlot`·`PreviousClothSlot`·`IsClothSlotMoving`·`ClothBlendWeight`·`ClothWorldScale`로 읽는다(보기 `RenderClothSlot` — `Renderer/RenderClothSlot.h`). 이전 값 출처는 그 프레임 첫 갱신이면 직전 현재, 같은 프레임 두 번째부터는 이미 정한 이전(프레임 시작 값)이다. 처음 받은 dataIndex와 정점 수가 바뀐 dataIndex(천 LOD 전환 등 — 이전과 현재 정점 대응이 없음), teleport는 이전 = 새 값이다(teleport는 행의 `teleportFrame`으로 그 프레임 뒤 갱신까지 유지 — 리뷰 반영). 레코드는 float 번호(data 원소·천 결과 quad)가 2^24를 넘어도 Unsupported이고, 레코드가 실패한 프레임은 호출자가 천 섹션 그리기를 건너뛴다(RS12e2). 용량은 `Reserve`가 갱신마다 확보한다(적용은 실패하지 않음). 인스턴스 추가는 천 상태를 지운다.
- 레코드: `RendererGpu.cpp`를 건드리지 않도록 `BuildSkinRecords`는 그대로 두고 `BuildClothRecords`(`Renderer/ClothRecords.h`)가 skin 자료 끝에 천 묶음을 붙인다. 그리기 레코드 함수 이름은 `ClothSectionSkinRecord`다(`RendererGpu::SkinRecordOf` 멤버가 같은 이름의 자유 함수를 가린다). 원소 번호는 uint32로 담으므로 상한은 min(`texelBufferElements`, 2^32 − 1)이다.
- WorldIntegration: `MakeSkinnedClothRenderSections`(`MakeSkinnedMeshRenderDesc` 뒤 — 그 함수가 desc를 새로 채운다)를 메시 렌더 캐시가 부른다. 모든 정점이 skin만인 천 섹션의 `requiredSimVertices`는 1이다(메시 테이블이 0을 거부하므로 — 천 결과 정점 하나 이상이면 된다).
- `HasSceneChanges`의 `clothUpdates`는 `Renderer.cpp`라 RS12e2로 옮겼다(렌더 VC6b push 전 편집 금지 파일).
- 시험: `RenderMeshTable_ClothSectionsAreValidated`, `RenderScene_ClothUpdates`, `ClothRecords_SectionBlocksAndJobs`(Renderer), `WorldIntegration_SkinnedClothRenderSections`.

**구현 기록 RS12e2(천 CX8b2, 2026-12-18, 개정 448 — 렌더 VC6b 리뷰 반영 447·VC6c 세부 446과 같은 때라 다음 번호).**

- 셰이더: `Skinning/ClothDeform.rsf`(`ClothDeformCompute`)가 CPU 참조 `ClothRenderDeformVertex`를 옮겼다. 매핑은 uint 16개(위치·법선·tangent 무게중심 12, 번호 uint16 넷을 uint 둘에, weight 1, 채움 1)로 읽는다. 천 영향이 아닌 영향은 건너뛴다(UE·CPU처럼 — 그 매핑 값이 유한하지 않아도 섞이지 않는다). w_t = 0 정점은 값을 곱하지 않고 0을 고른다. 정점 입력은 `SkinnedMeshClothVertexInput.rsh`(`STATIC_MESH_SKINNED`·`STATIC_MESH_CLOTH`)이고 `StaticMeshVertexFetch.rsh`가 `STATIC_MESH_CLOTH`일 때 `SV_VertexID`를 더하고 위치·이전 위치·기저를 섞는다(MORPH와 함께면 `#error`). 천 결과는 `SkinnedMeshSkinning.rsh`의 `ClothPositionOf`·`ClothBasisOf`가 읽는다. 헤더 w가 음수면 quad 0을 읽고 0을 고른다(곱하지 않음 — 버린 작업의 초기화 안 된 값이 NaN이어도 섞이지 않는다).
- 셰이더 타입·이름: `ClothDeformComputeType`(이름 `ClothMappings`·`ClothSimData`·`ClothVerticesOut`, 그룹 64), `ClothDeformConstants`(`Name = "ClothDeform"`, RootConstants), `SceneResources::clothVertices`, 정점 입력 `SkinnedMeshClothVertexInputName`(MaterialSchema 같은 이름)이다. 엔진 타입 134, 정점 입력 넷이다.
- 쿠킹 유도: `MeshTypeHooks`가 원본 LOD 하나라도 `clothBindings`가 있으면 `SkinnedMeshCloth` 태그를 낸다(쿠킹 `clothSections`의 소스 — 에디터 객체에는 쿠킹 LOD가 없다). 암시 StaticMesh 규칙에 천 입력을 넣었다.
- 렌더러:
  - `BuildClothRecords`는 `BuildSkinRecords` 뒤, skin 자료 올리기 전이다. 결과는 멤버 `frameCloth_`(프레임마다 다시 채움)와 `frameClothReady_`다. Unsupported면 Error 한 번 뒤 그 프레임 천 섹션을 그리지 않는다.
  - `ClothSimData`는 RGBA32Float로 올린다. `ClothVertices`는 `CreateUintBuffer`(원소 `vertexElements`)이고 작업마다 dispatch 하나다(`AddClothDeformPasses`). pass가 없으면 0 대체 buffer다. 대체는 quad 셋(uint 12)이라 천 결과 없는 섹션의 VS 읽기도 범위 안이다.
  - 섹션을 빼는 경우: 파이프라인이 없으면 Error 한 번 뒤 모든 천 섹션을 뺀다. 매핑 버퍼가 준비되지 않았으면 메시 상태 보고 뒤 그 섹션을 뺀다. 매핑 view를 만들지 못하면(OutOfMemory 제외) Error 한 번 뒤 그 섹션을 뺀다(리뷰 반영 — 프레임 실패로 키우지 않음).
  - 그리기 레코드는 `SkinRecordOf(row, mesh, section)`이다. 천 섹션은 천 묶음만 쓰고(`frameCloth_.records` 이진 검색 — 없으면 NoSkinRecord, 행 레코드로 대체하지 않음) morph가 준비되지 않아 지운 행 레코드와는 무관하다(천 섹션은 morph를 쓰지 않는다 — UE도 그린다).
  - pass 고르기: 위치 전용(depth·velocity·그림자·Wireframe)은 `depthClothShaders_` 등이고, 머티리얼 pass는 `MaterialGpu::cloth`다. 없으면 엔진 기본 머티리얼(Warning 한 번)이다. 엔진 기본 머티리얼 묶음은 `usedWithMaterials` 입력 전부라 천 pass도 있다.
  - 자원 자리는 `ClothVerticesSlot` 6이다(`MeshPassBindingNames`). `morphDeltasView`를 선언하던 pass 접근 열 곳과 구름·안개 voxel화의 장면 buffer 목록 셋에 천 결과 view를 더했다.
- `HasSceneChanges`: `RenderScene::ClothChangeFrame()`(값이 바뀐 천 갱신이 `ShapeFrame`을 올린 마지막 프레임)이 이번 프레임이면 PathTracing 누적을 무효화한다. 천 목록 유무는 보지 않는다.
- UE와 다른 점(리뷰 확인, 결정 7 그대로): UE는 기저 행렬 셋째 줄까지(쌍법선 `cross(Z_c, X_c)·부호` 포함) 섞는다. Rocks는 섞은 T·N에서 B = cross(N′, T′)·부호를 다시 만든다(정점 입력 기저가 T·N·부호만 나른다). 0 < w_t < 1에서 B가 조금 다르다(법선은 같다). RS12e3 대조는 GBuffer A 법선이라 영향이 없고, 대조 머티리얼은 법선 맵을 쓰지 않는다.
- GLES 자원 수(개정 443 방식 — GLES31_PC `sampledTextures`를 3으로 낮춘 캐시 없는 쿠킹의 오류 문구): 천 VS(depth·base·GBuffer·그림자·velocity·Wireframe·voxel)는 정점 단계 텍스처 단위 4(instanceData·instanceIndices·skinData·clothVertices — morph VS와 같다, morph VS는 clothVertices 대신 morphDeltas), 반투명 VS는 6이다(상한 16 — 머티리얼 VS 텍스처 몫 10 이상). 천 변형 CS는 2(매핑·시뮬레이션 자료)이고 쓰기 image 하나다.
- 확인: 바뀐 시험(`RendererShaders_*` 13, `MeshTypeHooks_SkeletalMeshTags`, `MaterialCook_SkinnedUsageImpliesStaticMesh`·`UsageDerivationRealMeshes`, `RenderScene_ClothUpdates` — ClothChangeFrame·무효화, `ClothRecords_*`, `PathTracing_*`, `RenderScene_Skinned`·`Morph`)이 통과했다. 캐시 없는 쿠킹(엔진 Windows 형식 셋, Sandbox TestContent 형식 넷 — 395개 쿠킹·재사용 0)이 오류 없이 끝났다. GPU 결과와 CPU 참조의 대조는 RS12e3(장면 W)이다.

**구현 기록 RS12e3(천 CX8b3, 2026-12-18, 개정 452).**

- Sandbox: 천 자료·CPU 참조는 `MaterialSceneSkinnedCloth.h/.cpp`(`BuildSkinnedSceneCloth`·`DeformSkinnedSceneCloth`·`SkinnedSceneClothColumns`·`CheckSkinnedClothVelocity`)다. run 다섯(`GpuCloth`·`CpuCloth`·`GpuClothMultiple`·`CpuClothMultiple`·`GpuClothChange`)은 `RunSkinnedScene` 모드이고 `RunSkinnedClothScenes`(ROCKS_NOINLINE — 장면 W 스택 크기)가 돌린다. Sandbox 모듈이 Cloth에 의존한다.
- velocity 광선 대조는 `CheckColumnVelocity`(index·현재·이전 위치를 받음)로 일반화해 skin·morph·천 run이 같이 쓴다.
- 변형 y 이동은 처음 16 cm로 했을 때 영향 하나 run의 움직인 픽셀이 213으로 하한 300에 못 미쳐 32 cm로 올렸다(세부 문구 고침).
- 리뷰 반영: 천 정점에 tangent 짝이 없으면 자료 만들기 실패(기저 퇴화를 조용히 통과하지 않음), 아래 뚜껑을 앞으로 옮기기 전에 옮길 index가 모두 바닥(z 0)인지 확인, 뚜껑 index 수 상수를 기하 상수 옆(`MaterialSceneSkinned.h`)으로 옮김, `SkinnedSceneClothColumns`는 WorldIntegration `ClothRenderColumns`와 같은 변환임을 주석으로 명시.
- 확인(형식 넷 — D3D12·D3D11·OpenGL ES·Vulkan software, `--renderer-self-test` 모두 PASS 0 failures): 영향 하나 run 덮인 픽셀 14,616·움직인 픽셀 375, 영향 다섯 run 14,702·443, velocity run 375. Forward+·Deferred 모두 깊이·색·법선 어긋남 0이다. velocity는 기둥 픽셀 635에서 어긋남 0이다(영향 하나 run 최대 0 — 같은 값 갱신은 쓰지 않음, velocity run 최대 1.5e-5).

#### 38.5f 이후

(RS13부터는 새 장.)
