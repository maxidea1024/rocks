# 렌더러(Renderer) 설계 — 56. 스플라인 메시 설계(CM6b4·CM6b5 — 곡선을 따라 휜 정적 메시)

[목차](README.ko.md)

## 56. 스플라인 메시 설계(2026-12-27, 개정 900)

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

값 하나는 float4 9개다(`Engine/Shaders/Shared/SplineMeshLayout.h`):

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
| 8 | Polyte culling 값 셋(56.10.1절) | 0 |

- 행마다 지금 값 9개와 이전 프레임 값 9개, 모두 18개를 잇달아 둔다. 자리는 인스턴스 묶음의 custom data 버퍼(55.3절)에서 같은 구간 할당기로 얻는다. 정점 셰이더가 이미 읽는 버퍼라 새 묶음 자리가 없다.
- GPU Scene 행의 `BoundsExtent.w`는 묶음이면 `묶음 번호 + 1`, 스플라인이면 `−(첫 원소 + 1)`, 그 밖에는 0이다. 읽는 곳은 모두 `Scene/GpuSceneRowLink.rsh`의 함수를 쓴다. 원소 번호는 float가 정확히 담는 2^24 아래다(55.3절의 상한과 같다).
- 버퍼가 가득 차면 그 행은 GPU 행이 없는 것처럼 기다린다. 곧은 메시로 그리지 않는다.

### 56.4 이전 값과 속도

갱신이 오면 지금 값이 이전 값이 된다. 다음 프레임에 새 갱신이 없으면 이전 값을 지금 값에 맞춘다(움직인 행의 변환과 같은 규칙). 새 인스턴스와 이어지지 않는 이동(`ResetSceneVelocity`)은 이전 값도 지금 값으로 둔다. 이전 값이 다른 프레임에는 변환이 그대로여도 velocity를 쓴다.

### 56.5 정점 입력

정점 입력 타입 `SplineMesh`(`VertexInput/SplineMeshVertexInput.rsh`)는 정적 메시 입력에 `STATIC_MESH_SPLINE`을 켠 것이다. 식은 `VertexInput/SplineMeshFormula.rsh`에 있고, 메시 pass는 자기 버퍼를 읽는 `SplineMeshDeform.rsh`로 쓴다.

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
| Polyte | cluster를 휜다(56.10절). Polyte로 그리지 못하는 화면은 fallback 메시를 정점 셰이더가 휜다 |

### 56.8 머티리얼 사용 대상

쿠킹이 이 입력의 셰이더를 언제 만드는지다(머티리얼 시스템 8.4절). 선언이 먼저이고, 아래를 더한다.

- **레벨.** `SplineMeshComponent`의 노드 태그가 메시와 바꾼 머티리얼의 id를 `VertexInputAsset.SplineMesh`로 낸다. 태그의 id가 머티리얼(또는 그 인스턴스)이거나, 머티리얼을 쓰는 메시이면 `SplineMesh`가 더해진다. 레벨 전체에 거는 규칙은 그 레벨의 모든 머티리얼을 한 번 더 컴파일하게 하므로 쓰지 않는다.
- **prefab.** prefab 패키지는 컴포넌트의 값을 태그로 내지 않는다. 스플라인 메시가 든 prefab은 `MeshVertexInputType = SplineMesh`를 내고, 그 prefab이 참조하는 메시와 머티리얼 전부가 대상이다. 넓게 잡는 쪽이다.
- **알 수 없는 것.** 실행 중에 코드가 붙인 머티리얼, 레벨에 놓은 prefab이나 변형 prefab이 바꾼 메시와 머티리얼, 저장하지 않은 레벨은 선언이 필요하다. 없으면 56.6절의 기본 머티리얼이다.

### 56.9 컴포넌트

- `SplineMeshComponent`가 렌더 상태를 만든다. 추가에 `splineMesh`와 휜 상자를 싣는다.
- `UpdateMesh()`는 메시가 그대로이고 렌더 프리미티브가 있으면 `RenderSceneSubsystem::MarkSplineMeshDirty(RenderPrimitiveId)`를 부른다. 메시를 아직 읽지 못한 컴포넌트와, 다른 메시를 그리고 있는 앞 프리미티브는 건너뛴다: 곡선의 범위가 새 메시에 맞춘 값이라 옛 메시에 맞지 않는다. 메시가 바뀌면 지금처럼 다시 만든다. bounds, 물리, 내비게이션 갱신은 두 경우가 같다.
- 거부된 packet은 표시를 되돌려 다음에 다시 보낸다.

### 56.10 Polyte(CM6b5)

cluster와 page를 바꾸지 않는다. 정점을 읽은 뒤 휘고, culling이 보는 구와 상자를 휜 것으로 바꾼다. 후보, 목록, 그림자, 셰이딩 타일은 정적 메시와 같다.

#### 56.10.1 값

GPU 배치(56.3절)의 행 8이다.

| 행 | x | y | z | w |
|---|---|---|---|---|
| 8 | `polyteMaxStretch` | `polyteErrorScale` | `polyteBulge` | 0 |

- **`polyteMaxStretch`(L).** 메시 안의 두 점 사이 거리가 휜 뒤 늘어나는 배율의 상한이다. 메시 상자를 진행 축으로 64구간으로 나누고, 구간마다 단면 상자의 네 귀퉁이에서 미분의 크기를 잰다. 미분은 단면 안의 자리에 대해 1차식이고 크기는 볼록하므로 귀퉁이의 값이 그 단면의 최댓값이다. 한 구간의 두 반쪽에서 잰 미분이 지금까지의 최댓값의 1/8보다 크게 다르면 그 구간을 반으로 나눠 다시 잰다(여덟 번까지). 고른 64구간만으로는 접선이 급히 도는 곡선의 봉우리를 놓친다. 구간 사이의 몫으로 1/16을 더한다. 미분의 크기는 JᵀJ의 행 합(Gershgorin)으로 위에서 막는다. 단면의 방향이 튀는 곡선(접선이 위 방향과 나란한 자리)은 값이 아주 커지고 10⁶에서 멈춘다.
- **`polyteErrorScale`.** 메시 오차(cm)를 화면에 옮기는 배율이다. UE와 같다: 진행 축은 (곡선 길이 + 비틀림 × 단면 반지름) ÷ 메시 길이, 단면 두 축은 양 끝 배율의 평균이고, 셋 가운데 가장 작은 것이다.
- **`polyteBulge`(cm).** 상자 표본 사이로 곡선이 부푸는 양을 정하는 2차 미분(비율에 대한)의 상한이다. 같은 구간들의 귀퉁이에서 2차 차분으로 재고 1/16을 더한다.

`WorldIntegration`의 `SetSplineMeshPolyteValues(curve, meshBox, desc)`가 추가와 곡선 갱신 때 계산한다. 메시에 Polyte 데이터가 없으면(`StaticMeshLoadInfo::hasPolyte`) 부르지 않고 기본값(1, 1, 0)을 둔다. 곡선을 매 프레임 바꾸는 보통 메시가 이 값을 치르지 않게 하는 것이다(UE `r.SplineMesh.SkipUpdatingMeshDeformScaleForNonNaniteMeshes`와 같은 까닭).

#### 56.10.2 LOD 구

구의 중심은 휜 자리로 옮기고 반지름에는 L을 곱한다. 오차에는 `polyteErrorScale`을, 하드웨어 래스터를 고르는 모서리 길이에는 L을 곱한다.

**틈이 없다.** Polyte는 부모의 구가 자식의 구를 감싸고 오차가 줄지 않는 것에 기댄다(Polyte 5.3절). 휘는 함수 f가 거리를 L배 넘게 늘리지 않으면, 부모 (a, R)이 자식 (b, r)을 감쌀 때 |f(a) − f(b)| ≤ L·|a − b| ≤ L·(R − r)이다. 따라서 (f(a), L·R)도 (f(b), L·r)을 감싼다. 같은 묶음의 cluster는 구가 같으므로 옮긴 구도 같은 값이다. UE는 중심의 배율과 평균 배율을 쓰며, 이 포함 관계가 깨져 cluster가 겹치거나 빠질 수 있다고 소스에 적어 두었다(`NaniteClusterCulling.usf:143–147`).

소프트웨어 래스터의 삼각형은 64픽셀을 넘지 않아야 한다(PYD21). 모서리 배율로 L을 쓰므로 늘어난 삼각형도 이 한계를 지킨다. 값이 아주 큰 곡선은 가장 자세한 cluster를 하드웨어로 그린다. 느리지만 틀리지 않는다.

#### 56.10.3 상자

노드와 cluster의 상자는 진행 축으로 고르게 나눈 단면 여덟 개를 휘어 감싼다(UE와 같은 수). 그 뒤 축마다 `min(polyteBulge × 비율 간격² ÷ 8 + L × 거리 간격 ÷ 32, L × 거리 간격 ÷ 2)`를 더한다. 1/32의 몫은 `polyteBulge`를 잰 표본이 놓칠 수 있는 꺾임이다: 표본은 1차 미분이 L의 1/8보다 적게 바뀐 구간을 더 나누지 않고, 그만큼 꺾인 길은 선분에서 간격의 1/32배보다 멀지 않다. 간격은 이웃한 두 단면 사이의 곡선 비율과 메시 거리(cm)다. 표본 사이의 점은 두 표본을 이은 선분에서 앞의 값보다, 가까운 표본에서 뒤의 값보다 멀지 않으므로 상자가 메시를 감싼다. 단면의 방향이 튀는 곡선은 2차 미분이 아주 커져 뒤의 값이 쓰인다. 작은 cluster에서는 0에 가깝다. 마지막으로 반 크기에 `polyteClusterBoundsScale`을 곱한다.

Main의 가림 시험은 이전 값으로 휜 상자를 이전 화면에 놓는다. 인스턴스 단계는 GPU Scene 행의 휜 상자를 그대로 쓴다. 그 상자(`DeformBounds`)도 단면 사이에서 돌거나 커지는 몫까지 감싸야 한다: 인스턴스를 버리면 노드와 cluster의 상자는 보지 않는다(ER 46.5절).

#### 56.10.4 정점

page에서 위치를 읽는 곳은 모두 `Polyte/PolyteDeform.rsh`를 거친다. `LoadPolyteDeform(row, previous)`가 값을 한 번 읽고 `DeformPolytePosition(deform, local)`이 옮긴다. 스플라인이 아닌 행은 위치를 그대로 돌려준다.

| 곳 | 값 |
|---|---|
| 소프트웨어·하드웨어 래스터, 그림자와 목록의 고정 기능 칸, Overdraw | 지금 |
| 머티리얼 래스터와 셰이딩의 정점(`MeshPassPolyteCorner.rsh`, `STATIC_MESH_POLYTE`) | 지금과 이전, 법선과 tangent |
| 깊이와 velocity 내보내기 | 지금과 이전 |
| 변위의 나누기(`PolyteTessellate.rsf`)와 작은 삼각형(Polyte 9장) | 나눌 삼각형의 자리는 지금, 미는 방향은 휜 법선 |

- 두 래스터는 같은 함수를 부르고 그 함수의 중간값이 모두 `precise`이므로 이웃 cluster의 같은 정점은 같은 clip 값이다. 부르는 쪽의 `precise`는 SPIR-V에서 함수 안으로 이어지지 않으므로 식(`SplineMeshFormula.rsh`) 안에 선언하고, `lerp`, `cross`, `smoothstep` 대신 사칙연산을 쓴다. `sincos`와 `sqrt`는 장치에 맡긴다. 셰이더 단계 사이에서 같은 값을 주는지는 장면 `SM`과 래스터 자기 시험이 본다.
- 앞뒤는 행의 음수 배율과 곡선 시작 자리의 거울상 가운데 하나만 참일 때 뒤집는다(56.5절).
- tangent를 저장하지 않은 삼각형은 휘기 전의 위치와 UV로 tangent를 만들고 휜다. 정적 메시 경로와 같은 결과다.
- 속도의 이전 위치는 이전 값으로 휜다. UE는 하지 않는다(`NaniteVertexDeformation.ush:165`).

Polyte의 파라미터 묶음 가운데 위 셰이더의 것에 `polyteInstanceCustomData`(InstanceCustomData)를 더한다. 메시 pass는 이미 가진 `instanceCustomData`를 쓴다.

#### 56.10.5 소비자와 기준 구현

- `IsPolyteKind`가 `SplineMesh`를 받는다. `PolyteFallbackReason::NotStaticMesh`는 skinned 메시에만 남는다. 머티리얼 셰이더는 `Polyte` 입력의 것이라 `SplineMesh` 입력이 없어도 그린다.
- Radia 카드에는 넣지 않는다(MRD51).
- 그림자 캐시는 `ShapeFrame`으로 다시 그린다. page 서명은 정적 메시와 같다.
- CPU 기준 구현(`PolyteCullReference`, `PolyteRasterReference`)이 같은 식을 double로 계산한다. 휘는 식은 Renderer의 `SplineMeshReference`에 두고 셰이더, `SplineMeshCurve`와 대조한다. 식의 셰이더 파일은 `VertexInput/SplineMeshFormula.rsh` 하나이고, 메시 pass와 Polyte가 자기 버퍼 이름을 매크로로 준다.

#### 56.10.6 단순화와 `maxEdgeLengthFactor`

계층의 오차는 휘지 않은 메시에서 잰다. 곧은 관의 옆면처럼 평평한 부분은 모서리를 접어도 오차가 0이라, 아무리 가까이서 보아도 접은 cluster가 그려지고 곡선이 각진다. 엔진이 오차를 바꾸지는 않는다. UE와 같이 메시의 `VirtualGeometrySettings::maxEdgeLengthFactor`(UE `MaxEdgeLengthFactor` — `EngineTypes.h:3360–3365`, 스플라인 메시와 WPO로 모양이 바뀌는 메시에 쓰라고 적혀 있다)를 켠다. 값이 F면 접은 모서리 길이의 1/F을 오차로 친다. 휘어 쓸 메시는 16을 권한다(지형의 기본값과 같다). 장면 `SM`의 메시도 16이다.

### 56.11 단계, 결정, 시험

| 단계 | 내용 |
|---|---|
| CM6b4 | 56.2–56.9절 |
| CM6b5 | 56.10절 |

| ID | 결정 | 근거 |
|---|---|---|
| MRD48 | 스플라인 값을 custom data 버퍼에 두고 GPU Scene 행의 부호로 가른다 | GLES와 Vulkan의 단계별 버퍼 수가 한계에 가깝다. 새 버퍼는 모든 메시 pass의 자리를 하나 더 쓴다 |
| MRD49 | 갱신은 값만 바꾸고 이전 값을 함께 둔다 | 다시 만들면 속도가 끊기고 그림자 캐시와 occlusion 이력을 잃는다. 이전 값이 없으면 휘는 동안 TSR이 번진다 |
| MRD50 | 앞뒤는 `range`의 부호도 본다 | UE는 배율만 본다. 메시 구간을 뒤집은 조각의 앞면이 사라진다(ERD262와 같은 까닭) |
| MRD51 | 거리장, Radia, VCT에 넣지 않는다 | 곧은 메시의 값은 틀린 자리에 빛을 막는다. 휜 거리장은 조각마다 새로 구워야 한다 |
| MRD52 | 레벨은 id로, prefab은 타입으로 사용 대상을 유도한다 | 레벨 전체에 걸면 셰이더 수가 두 배가 된다. prefab 형식을 바꾸지 않고 빠짐없이 잡는다 |
| MRD53 | LOD 구의 배율은 평균이 아니라 휘는 함수의 거리 배율 상한이다 | 56.10.2절. 포함 관계가 남아 틈과 겹침이 생기지 않는다. 많이 휜 곡선은 UE보다 자세한 cluster를 고른다 |
| MRD54 | 상자 표본 사이의 부푼 몫을 2차 미분의 상한으로 더한다 | UE는 표본만 감싸고 모자라면 사용자가 배율을 올린다. 화면 가장자리에서 조각이 사라지는 일을 값 조정에 맡기지 않는다 |
| MRD55 | 스플라인 분기를 셰이더 판으로 나누지 않는다 | 판을 나누면 래스터와 culling 셰이더가 두 배가 되고 목록도 나뉜다. 분기 비용은 RSI4에서 재고, 크면 그때 나눈다 |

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
10. Polyte 값: 무작위 곡선과 점 쌍에서 늘어난 거리가 L을 넘지 않음, 무작위 부모와 자식 구의 포함 관계, 휜 상자가 상자 안 무작위 점을 모두 감쌈, 곧은 곡선에서 L이 배율과 같음, 방향이 튀는 곡선의 한계, 유한함.
11. Polyte culling: 기준 구현이 고른 cluster가 단면마다 한 겹임(틈과 겹침 없음), 이전 값의 가림 시험, 하드웨어로 가는 조건, 스플라인과 정적 메시가 섞인 후보.
12. Polyte GPU 자기 시험(culling, 래스터)에 휜 행을 더해 기준 구현과 대조한다. 장면 `SM`에 Polyte run을 더해 대체 메시로 그린 그림과 대조한다. 덜 자세한 cluster(모서리 4픽셀)로 한 번 더 그려 같은 픽셀을 덮는지 본다.

### 56.12 CM6b5 리뷰 기록

구현 커밋을 읽은 리뷰(2026-12-26)의 지적과 처리다.

| 지적 | 처리 |
|---|---|
| 인스턴스 단계의 상자가 휜 메시를 다 감싸지 않아 물체가 통째로 사라질 수 있다. 정점 셰이더 경로와 그림자도 같은 상자를 쓴다 | `DeformBounds`가 단면을 고르게 놓고 부푸는 몫을 더한다(ER 46.5절, ERD265) |
| SPIR-V에서 휘는 식의 중간값에 `NoContraction`이 붙지 않는다 | 식 안의 중간값을 모두 `precise`로 선언하고 내장 함수를 사칙연산으로 바꿨다. 컴파일한 SPIR-V의 사칙연산에 모두 붙은 것을 확인했다 |
| `polyteBulge`는 표본으로 잰 값이라 상한이 아니다 | 표본이 놓칠 수 있는 꺾임의 몫을 상자에 더한다(56.10.3절) |
| 다시 만드는 동안의 앞 프리미티브도 갱신한다는 56.9절이 코드와 다르다 | 코드가 맞다. 문서를 고쳤다 |
| 장면 `SM`이 가장 자세한 cluster만 그린다 | 덜 자세한 cluster의 run을 더했다 |
