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
- **본 자료 버퍼(장면 공유 자원).** `SceneResources::skinData`(`RGBA32Float` typed buffer, 프레임마다 업로드 — RenderBase 10.5절 경로)다. skinned 인스턴스마다 레코드 하나: 머리 float4 1개(uint 비트 — 현재 본 첫 원소, 이전 본 첫 원소, 본 수, morph 변화량 첫 원소 또는 없음 표지) + 현재 본 × 3 + 이전 본 × 3(본 하나 float4 3개 = 행 벡터 4×3 affine 열 셋, `dot(float4(p, 1), c_i)` — R18). 그리기는 레코드 머리 위치를 `MeshDrawConstants::reserved0` 자리(이름 `skinRecord`)로 받는다(R18). 그래서 skinned 인스턴스는 그리기 하나에 하나다(UE GPU skin 컴포넌트도 컴포넌트마다 그린다). 정적 메시 그리기는 0이고 읽지 않는다.
- **장면 API.** `RenderInstanceKind::SkinnedMesh`, `RenderMeshDesc`에 skin 필드(영향 stream 위치 8·9(+10·11), bone map 크기 `boneCount`, 영향 수 4·8), `SceneChangeList::skinPoses`(`RenderSkinPose` — 인스턴스, 현재 skinning 행렬 bone map 순 `Span<const SkinningMatrix>`(AnimationRuntime 형식 그대로), teleport). 렌더러가 인스턴스마다 직전 pose를 갖고(처음·teleport면 이전 = 현재 — 변환 teleport와 같은 규칙, 22.9절) 프레임마다 레코드를 쓴다. pose가 오지 않은 프레임은 직전 pose를 현재·이전 둘 다로 쓴다(움직임 없음 — UE `BoneUpdatedFrameNumber` 비교 SH/GpuSkinVertexFactory.ush:614와 같은 뜻).
- **용량.** 레코드 합이 `texelBufferElements`를 넘으면 R18 넘침 규칙(조각 view, 그래도 안 되면 `Unsupported` + `RenderNotices`) — 조용히 빼지 않는다.
- **morph(RS12c).** 정점 입력 타입 `SkinnedMeshMorph`(이미 정한 이름 — `SkinnedMesh` + 변화량 더하기). compute가 활성 morph마다 dispatch 하나로 희소 목록(렌더 정점 번호, 위치·법선 변화량 `Half4` — MR2)을 가중치 곱해 인스턴스 변화량 구간(`RGBA32Float` 정점당 float4 2개 — 위치·법선)에 더한다. 한 morph 안 정점 번호는 겹치지 않아 원자 연산 없이 결정적이다(UE `InterlockedAdd` 양자화 대신 — GLES 3.1에 image atomic이 기본 없고 순서 무관 결과를 얻는다). 이전 변화량은 직전 프레임 구간(두 벌)이다. VS는 `SV_VertexID`로 읽는다.
- **월드 연결(RS12d).** `SkinnedMeshComponent`가 render 상태에서 skinned 렌더 캐시(쿠킹 `SkinnedRenderLod` 업로드 — 정적 메시 캐시와 같은 방식, LOD별 bone map)와 인스턴스를 만들고, 프레임마다 `SkinningMatrixHistory::Current()`와 morph 가중치를 `skinPoses`로 보낸다(LOD가 바뀌면 그 LOD bone map 순). codex/usd-gltf-import 브랜치의 CPU skinning(정점 버퍼 갱신)은 병합하지 않는다 — 시연 장면만 RS12d 뒤 이 경로로 옮긴다.
- **시험(CPU skinning 기준).** Sandbox 장면 K(skinned): 절차 skinned 상자(본 둘, 영향 4·8 두 메시)를 같은 pose로 CPU skin한 정적 메시와 나란히 그려 두 경로 깊이·GBuffer·장면 색이 허용 안(float 합 순서 차 — 경계 픽셀 비율 상한), 그림자 맵 깊이, 투명 pass, 위치 전용 pass를 대조한다. RS12b는 pose를 바꾼 프레임의 velocity를 CPU skin한 이전·현재 위치의 투영 차와 대조, RS12c는 morph + skin CPU 참조, RS12d는 컴포넌트 경로가 같은 GPU 결과를 내는지 본다.

### 38.3 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| RS12a | `SkinnedMesh` 정점 입력(위치·기저·위치 전용, 영향 4·8), `skinData` 버퍼·레코드, `RenderInstanceKind::SkinnedMesh`·메시 skin 필드·`skinPoses`, 그리기 분리(`skinRecord`), 넘침 규칙, 장면 K CPU skinning 대조(두 경로·그림자·투명) | — |
| RS12b | 이전 pose·velocity(teleport·pose 없는 프레임), velocity 대조 | RS12a |
| RS12c | `SkinnedMeshMorph` — morph compute·이전 변화량·velocity, CPU 참조 | RS12b |
| RS12d | `SkinnedMeshComponent` 연결(렌더 캐시·LOD bone map·pose·morph 가중치), 시연 장면 이관 | RS12c |

### 38.4 완료 기준

- 형식 넷(D3D12·D3D11·OpenGL ES·Vulkan software)에서 장면 K 대조 어긋남 0(경계 비율 상한 안)과 공허 방지(skinned 픽셀 하한, 본이 실제로 움직인 픽셀 하한).
- `skinData` 넘침은 단위 시험(작은 상한)으로 Unsupported·알림을 본다.
- 머티리얼 쿠킹이 `SkinnedMesh` 사용 대상 머티리얼만 그 퍼뮤테이션을 만들고, 없는 머티리얼로 skinned 메시를 그리면 기본 머티리얼(23.6절)로 그린다(Warning 한 번 — 조용한 대체 금지).

### 38.5 단계 세부

(단계마다 구현 전에 38.5a…로 덧붙인다.)
