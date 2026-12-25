# 렌더러(Renderer) 설계 — 56. 스플라인 메시 설계(CM6b4·CM6b5 — 곡선을 따라 휜 정적 메시)

[목차](README.ko.md)

## 56. 스플라인 메시 설계(2026-12-26, 개정 750)

`SplineMeshComponent`([엔진 런타임 46장](../EngineRuntime/46-SplineMesh.ko.md))를 그린다. 지형 세션이 설계하고 구현한다. 휘는 식은 46.3절이 정하고 이 장은 옮긴다. CM6b4는 정점 셰이더로 그리는 길 전부, CM6b5는 Polyte 메시다.

### 56.1 근거(UE 5.8)와 목표

- **값.** `FSplineMeshShaderParams`(`Engine/Shaders/Shared/SplineMeshShaderParams.h`)를 GPU Scene payload에 둔다. 셰이더는 `SplineMeshCommon.ush`의 단면 함수로 위치와 접선 기준을 휜다.
- **제자리 갱신.** 곡선만 바뀌면 프록시를 다시 만들지 않고 `UpdateSplineMeshParams_RenderThread`로 값만 바꾼다(`SplineMeshComponent.cpp:541–569`).
- **앞뒤.** 시작 배율의 부호가 다르면 뒤집어 그린다(`SplineMeshSceneProxy.cpp:82`).
- **머티리얼.** `bUsedWithSplineMeshes`가 켜진 머티리얼만 이 정점 팩토리를 컴파일한다(`Material.h:786`).
- **Lumen과 거리장.** 스플라인 메시는 거리장과 Lumen 카드를 갖지 않는다.

목표: 화면, 그림자, 속도, 충돌, 구운 라이트맵이 같은 모양을 본다. 곡선을 실행 중에 바꾸어도 렌더 상태를 다시 만들지 않는다. 같은 메시와 머티리얼의 조각은 인스턴스 draw 하나로 모은다.

### 56.2 장면으로 보내는 값(RenderData)

`RenderInstanceKind::SplineMesh = 4`다. `RenderInstanceDesc`에 두 값을 쓴다:

| 칸 | 뜻 |
|---|---|
| `splineMesh` | `RenderSplineMeshDesc`(`RenderData/RenderSplineMeshDesc.h`). 이 종류에서만 읽는다 |
| `localBounds` | 휜 상자(`DeformBounds`). 렌더러가 메시 상자로 대신하지 않는다 |

`RenderSplineMeshDesc`는 float 값이다: 양 끝의 위치, 접선, 배율, offset, roll, 위 방향, 진행 축, smoothstep, 메시 구간(`low`, `range`), 비율의 범위(`minRatio`, `maxRatio`), Polyte cluster 경계 배율. `range`는 46.3절의 문턱값 이하면 0이고, 그때 비율은 0이다.

곡선이 바뀌면 `SceneChangeList::splineMeshUpdates`의 `RenderSplineMeshUpdate{id, splineMesh, localBounds}`(`RenderData/RenderSplineMeshUpdate.h`)를 보낸다. 적용 순서는 인스턴스 묶음 갱신 뒤, 경계 갱신 앞이다. 같은 packet에서 더한 인스턴스에 와도 된다(마지막 값이 이긴다). 종류가 다르거나 유한하지 않은 값은 계약 위반으로 세고 버린다.

### 56.3 GPU 배치

값 하나는 float4 8개다(`Engine/Shaders/Shared/SplineMeshLayout.h`):

| 행 | xyz | w |
|---|---|---|
| 0 | 시작 위치 | 시작 roll |
| 1 | 끝 위치 | 끝 roll |
| 2 | 시작 접선 | `low` |
| 3 | 끝 접선 | `range` |
| 4 | 시작 배율 xy, 끝 배율 x | 끝 배율 y |
| 5 | 시작 offset xy, 끝 offset x | 끝 offset y |
| 6 | 위 방향 | 축(0–2) + smoothstep이면 4 |
| 7 | `minRatio`, `maxRatio`, cluster 경계 배율 | 0 |

- 행마다 지금 값 8개와 이전 프레임 값 8개, 모두 16개를 잇달아 둔다. 자리는 인스턴스 묶음의 custom data 버퍼(55.3절)에서 같은 구간 할당기로 얻는다. 정점 셰이더가 이미 읽는 버퍼라 새 묶음 자리가 없다.
- GPU Scene 행의 `BoundsExtent.w`는 묶음이면 `묶음 번호 + 1`, 스플라인이면 `−(첫 원소 + 1)`, 그 밖에는 0이다. 읽는 곳은 모두 `Scene/GpuSceneRowLink.rsh`의 함수를 쓴다. 원소 번호는 float가 정확히 담는 2^24 아래다(55.3절의 상한과 같다).
- 버퍼가 가득 차면 그 행은 GPU 행이 없는 것처럼 기다린다. 곧은 메시로 그리지 않는다.

### 56.4 이전 값과 속도

갱신이 오면 지금 값이 이전 값이 된다. 다음 프레임에 새 갱신이 없으면 이전 값을 지금 값에 맞춘다(움직인 행의 변환과 같은 규칙). 새 인스턴스와 이어지지 않는 이동(`ResetSceneVelocity`)은 이전 값도 지금 값으로 둔다. 이전 값이 다른 프레임에는 변환이 그대로여도 velocity를 쓴다.

### 56.5 정점 입력

정점 입력 타입 `SplineMesh`(`VertexInput/SplineMeshVertexInput.rsh`)는 정적 메시 입력에 `STATIC_MESH_SPLINE`을 켠 것이다. 식은 `VertexInput/SplineMeshDeform.rsh`에 있다.

- **계약.** `GetVertexInputLocalPosition`, `GetVertexInputPreviousLocalPosition`, `GetVertexInputTangentBasis`가 GPU Scene 인스턴스를 받는다. 모든 정점 입력이 같은 모양이고 스플라인만 쓴다. 위치를 내는 pass가 모두 같은 함수를 부르므로 깊이가 base pass와 같다.
- **법선과 tangent.** `DeformDirection`(46.3절 7)과 같은 식으로 휜 뒤 월드로 옮긴다. 자리마다의 거울상(배율 둘과 `range`의 부호)은 쌍법선 부호에 곱한다.
- **앞뒤.** 자르는 방향은 변환의 행렬식 부호와 시작 자리의 거울상 가운데 하나만 참일 때 뒤집는다. 양면 머티리얼의 법선도 같은 값을 본다. 중간에서 부호가 바뀌는 곡선은 시작 자리를 따른다(UE와 같다).
- **머티리얼 값.** `LocalPosition`은 휜 위치다. 물체 경계는 휜 상자다. 인스턴스 custom data와 random은 묶음이 아닌 메시와 같다(0).
- **빼는 pass.** VCT voxel화와 Radia 카드 캡처는 이 입력으로 컴파일하지 않는다(56.7절).

### 56.6 묶기와 그리기

`InstanceBatch::splineMesh`가 정렬 키에 든다. 정적 메시와 파이프라인이 달라 한 묶음이 되지 않는다. 같은 메시, LOD, section, 머티리얼, 자르는 방향의 스플라인 조각은 한 묶음이다. GPU culling과 거리 판정은 정적 메시와 같다. 휜 상자가 GPU Scene 행의 경계다.

위치만 내는 셰이더(깊이, 속도, 그림자, wireframe, 선택, 외곽선)는 `SplineMesh` 입력의 것을 연다. 머티리얼이 이 입력의 셰이더를 갖지 않으면 엔진 기본 머티리얼로 그리고 Warning을 머티리얼마다 한 번 남긴다(스킨 메시와 같다). LOD는 휜 경계로 고른다.

### 56.7 소비자

| 소비자 | 처리 |
|---|---|
| 그림자 캐시 | 정적 메시와 같다. 곡선이 바뀌면 `ShapeFrame`이 올라 다시 그린다 |
| 거리장, Radia 카드, VCT | 넣지 않는다. 곧은 메시의 거리장과 카드는 틀린 자리에 있다. UE도 갖지 않는다 |
| HZB, picking, 외곽선 | 휜 상자와 휜 정점 |
| decal, 라이트 채널, 사용자 깊이 | 정적 메시와 같다 |
| Polyte | CM6b4는 fallback 메시로 그린다. CM6b5가 cluster를 휜다 |

### 56.8 머티리얼 사용 대상

쿠킹이 이 입력의 셰이더를 언제 만드는지다(머티리얼 시스템 8.4절). 선언이 먼저이고, 아래를 더한다.

- **레벨.** `SplineMeshComponent`의 노드 태그가 메시와 바꾼 머티리얼의 id를 `VertexInputAsset.SplineMesh`로 낸다. 태그의 id가 머티리얼(또는 그 인스턴스)이거나, 머티리얼을 쓰는 메시이면 `SplineMesh`가 더해진다. 레벨 전체에 거는 규칙은 그 레벨의 모든 머티리얼을 한 번 더 컴파일하게 하므로 쓰지 않는다.
- **prefab.** prefab 패키지는 컴포넌트의 값을 태그로 내지 않는다. 스플라인 메시가 든 prefab은 `MeshVertexInputType = SplineMesh`를 내고, 그 prefab이 참조하는 메시와 머티리얼 전부가 대상이다. 넓게 잡는 쪽이다.
- **알 수 없는 것.** 실행 중에 코드가 붙인 머티리얼, 레벨에 놓은 prefab이나 변형 prefab이 바꾼 메시와 머티리얼, 저장하지 않은 레벨은 선언이 필요하다. 없으면 56.6절의 기본 머티리얼이다.

### 56.9 컴포넌트

- `SplineMeshComponent`가 렌더 상태를 만든다. 추가에 `splineMesh`와 휜 상자를 싣는다.
- `UpdateMesh()`는 메시가 그대로이고 렌더 프리미티브가 있으면 `RenderSceneSubsystem::MarkSplineMeshDirty(RenderPrimitiveId)`를 부른다. 다시 만드는 동안의 앞 프리미티브에도 건다(ERD243과 같은 규칙). 메시가 바뀌면 지금처럼 다시 만든다. bounds, 물리, 내비게이션 갱신은 두 경우가 같다.
- 거부된 packet은 표시를 되돌려 다음에 다시 보낸다.

### 56.10 Polyte(CM6b5)

cluster와 page를 바꾸지 않는다. culling은 cluster 구를 단면으로 옮긴 상자로 재고, 배율은 `polyteClusterBoundsScale`을 곱한다(UE `SplineMeshCommon.ush`의 cluster 경계와 같다). rasterizer와 셰이딩의 정점 가져오기가 `SplineMeshDeform.rsh`를 부른다. 세부는 CM6b5를 시작할 때 이 절에 더한다.

### 56.11 단계, 결정, 시험

| 단계 | 내용 |
|---|---|
| CM6b4 | 56.2–56.9절 |
| CM6b5 | 56.10절 |

| ID | 결정 | 근거 |
|---|---|---|
| MRD48 | 스플라인 값을 custom data 버퍼에 두고 GPU Scene 행의 부호로 가른다 | GLES와 Vulkan의 단계별 버퍼 수가 한계에 가깝다. 새 버퍼는 모든 메시 pass의 자리를 하나 더 쓴다 |
| MRD49 | 갱신은 값만 바꾸고 이전 값을 함께 둔다 | 다시 만들면 속도가 끊기고 그림자 캐시와 occlusion 이력을 잃는다. 이전 값이 없으면 휘는 동안 TSR이 번진다 |
| MRD50 | 앞뒤는 `range`의 부호도 본다 | UE는 배율만 본다. 메시 구간을 뒤집은 조각의 앞면이 사라진다(ERD242와 같은 까닭) |
| MRD51 | 거리장, Radia, VCT에 넣지 않는다 | 곧은 메시의 값은 틀린 자리에 빛을 막는다. 휜 거리장은 조각마다 새로 구워야 한다 |
| MRD52 | 레벨은 id로, prefab은 타입으로 사용 대상을 유도한다 | 레벨 전체에 걸면 셰이더 수가 두 배가 된다. prefab 형식을 바꾸지 않고 빠짐없이 잡는다 |

시험:
1. RenderData와 RenderScene: 추가, 갱신, 순서, 위반(종류, 유한하지 않은 값), 휜 상자, 이전 값이 다음 프레임에 맞음, 자르는 방향의 넷 조합, 할당 실패.
2. GPU 테이블: 구간을 얻고 돌려줌, 묶음과 섞임, 종류 바꿈, 가득 참과 기다림, 다시 올리기.
3. 묶기: 정적 메시와 나뉨, 스플라인끼리 합쳐짐, 속도 묶음.
4. 소비자마다 들거나 빠짐(56.7절).
5. 셰이더 타입: 등록, pass의 완전성, voxel과 Radia에서 빠짐.
6. 식: CPU `SplineMeshCurve`와 셰이더 식을 옮긴 참조의 무작위 대조.
7. 컴포넌트: 렌더 상태, 제자리 갱신, 메시 바꿈은 다시 만듦, 거부된 packet, 앞 프리미티브.
8. 사용 대상: 레벨 태그, 메시를 거친 머티리얼, 인스턴스, 관계없는 머티리얼, prefab.
9. Sandbox 장면 `SM`: GPU로 휜 메시와 CPU로 휘어 구운 정적 메시의 색, 깊이, 속도, 그림자가 같다. 축 셋, roll, 거울상, 뒤집힌 구간, 제자리 갱신.
