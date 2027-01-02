# 렌더러(Renderer) 설계 — 60. view마다의 동적 메시 설계(VMD1–VMD4)

[목차](README.ko.md)

## 60. view마다의 동적 메시 설계(2027-01-03, 교차 검증 반영 — 구현 전)

view마다 모양이 다른 작은 메시를 머티리얼로 그린다. 첫 사용자는 `MaterialBillboardComponent`([엔진 런타임 48장](../EngineRuntime/48-MaterialBillboard.ko.md))다. 컴포넌트 세션이 설계하고 구현하며, 렌더러 쪽은 렌더 세션이 검토한다.

렌더러 코드는 머티리얼 그리기 준비(59장, origin/feature/polyte-instance-runs)의 묶음이 트렁크에 오른 뒤에 쓴다. 같은 파일과 함수 인자가 바뀌기 때문이다.

### 60.1 근거(UE 5.8)와 목표

- UE는 렌더 스레드에서 프록시의 `GetDynamicMeshElements`를 불러, 보이는 view마다의 정점을 만들게 한다(`EN/Private/Components/MaterialBillboardComponent.cpp:114–245`).
- 정점 팩토리는 정적 메시와 같은 `FLocalVertexFactory`다. 셰이더 종류가 늘지 않는다.
- 그림자를 던지지 않고(`:207`) 양면이다(`:211`).

목표:

1. 정점은 그 view의 카메라로 만든다. 렌더러가 스스로 만드는 view(반사 캡처의 면)에서도 맞아야 한다.
2. 정점 입력은 `StaticMesh` 그대로다. 머티리얼 셰이더의 종류를 늘리지 않는다.
3. 장면 행은 물체마다 하나다. 컬링, 고르기, 정렬, 머티리얼 준비와 대체는 다른 물체와 같은 길을 지난다.
4. 이런 물체가 없는 프레임의 비용은 0이다.

### 60.2 누가 정점을 만드는가

게임 쪽이 아는 view는 packet의 `views`뿐이다. 반사 캡처의 면 여섯은 렌더러가 만들므로 게임 쪽이 정점을 미리 만들 수 없다.

그래서 게임은 **모양의 묘사**를 바뀔 때만 보내고, 장면 행이 그 사본을 가진다. 렌더러가 view마다 묘사에서 정점을 만든다. 지금 묘사는 카메라를 보는 사각형 하나뿐이다. 다른 모양이 필요해지면 묘사의 종류를 더한다.

초안은 프레임마다 함수 포인터와 입력을 packet에 실었다. 버린 이유: 입력의 사본을 프레임마다 만들어야 하고, 머티리얼이 바뀌는 동안 옛 요소를 이어 보내는 규칙이 따로 필요하다.

### 60.3 넘기는 값(RenderData)

`RenderInstanceKind::ViewMesh`(값 5)를 더한다. 이 종류의 행은 메시가 없다. `RenderInstanceDesc`에 쓰는 값은 다음과 같다.

| 칸 | 뜻 |
|---|---|
| `sectionMaterials` | 요소 순서의 머티리얼. 머티리얼이 없는 요소는 게임 쪽이 뺀다(그대로 보내면 기본 머티리얼로 그려진다) |
| `viewMesh` | `RenderViewMeshDesc`(`RenderData/RenderViewMeshDesc.h`). 이 종류에서만 읽는다 |

`RenderViewMeshDesc`는 `quads`(`Span<const RenderViewQuad>`), `boundsRadius`(cm), `unbounded`다. `RenderViewQuad`는 세로와 가로 반 크기, 화면 기준 여부, 크기 커브와 불투명도 커브다. 커브는 `TangentCurveKey`의 span, 앞뒤 외삽, 기본값이고, 커브가 없으면 배율 1이다.

값만 바뀌면 `SceneChangeList::viewMeshUpdates`로 보낸다. 요소의 수나 머티리얼이 바뀌면 행을 다시 만든다. 그러면 새 머티리얼이 준비될 때까지 옛 행을 그리는 지금의 메시 규칙이 그대로 맞는다.

span은 packet을 적용하는 동안만 읽고 `RenderScene`이 복사한다.

**검사.** 아래는 계약 위반이다. 세고, 이유마다 Error를 한 번 남기고, 그 추가나 갱신을 버린다: 요소가 없거나 64개를 넘음, 머티리얼 수와 요소 수가 다름, 유한하지 않거나 음수인 값, 시각 순이 아닌 커브 키, 종류가 다른 행의 갱신, `CastShadow`가 켜진 행.

### 60.4 정점과 버퍼(`ViewMeshTable`)

정점을 만드는 자리는 `AddViewResult`가 보이는 행을 고른 뒤, 묶음을 만들기 전이다. 화면, scene capture, 반사 캡처의 view가 모두 이 함수를 지난다.

- 보이는 `ViewMesh` 행마다, view마다 한 번만 만든다. 실패(60.9절)도 적어 두어 깊이와 base pass가 같은 답을 본다.
- 식은 [엔진 런타임 48.3절](../EngineRuntime/48-MaterialBillboard.ko.md)이 정한다. 투영은 jitter가 없는 것을 쓴다. 역행렬과 위치는 double로 계산하고 마지막에 float로 바꾼다.
- 모든 view의 정점을 CPU 배열 하나에 잇고 프레임마다 그래프 버퍼 하나로 올린다. index는 모든 사각형이 함께 쓰는 여섯 개와, 뒤집은 여섯 개다.
- 그리기는 자기 구간의 시작을 `streamOffsets`로 준다. `DrawIndexed`에 정점 시작 번호가 없다.
- 정점 배치는 한 번 만든 고정 `RenderMesh` 틀을 `BuildMaterialVertexLayout`에 넣어 얻는다. 스트림 하나에 위치, 접선, UV 하나, 색을 둔다. 머티리얼이 읽는 나머지 UV는 마지막 UV를 되풀이한다(지금 규칙).
- **정점과 index의 출처를 고르는 함수는 하나다.** `recordDraws`, `recordMaterialDraws`, 선택, hit proxy가 모두 이 함수를 쓴다. 한쪽만 다르면 깊이와 base가 어긋난다.

### 60.5 그리기 항목과 순서

- 항목은 정적 메시와 같은 `BuildSectionItems`로 만든다. 면은 언제나 자르지 않는다. 그림자 항목은 만들지 않는다.
- `InstanceBatch`에 첫 정점의 번호를 더한다. 묶음은 요소마다 하나(인스턴스 1)이고 다른 행이나 요소와 합치지 않는다.
- **반투명:** 지금의 정렬을 그대로 쓴다. 한 행의 요소는 거리가 같아 항목 번호 순으로 그려지므로 뒤 요소가 위에 온다.
- **불투명, masked:** 정렬 키에서 이 종류는 머티리얼 번호를 빼고 (행, 요소) 순으로 둔다. 제출 순서는 언제나 같다. 다만 **겹친 불투명 요소의 앞뒤는 약속하지 않는다.** 크기가 다른 요소는 같은 평면이어도 보간한 깊이가 마지막 자리에서 다를 수 있다. UE도 같다. 겹치는 요소는 반투명으로 쓴다.

### 60.6 들어가는 pass

| pass | 넣는가 |
|---|---|
| 깊이, 머티리얼 깊이, base pass(Forward+, GBuffer) | 예 |
| 반투명, 굴절, 물 깊이, 하늘 재질, `RadiaFrontLayer` | 예(머티리얼과 행의 플래그대로) |
| velocity(위치만, 머티리얼, motion vector offset, 반투명) | 예(60.7절) |
| custom depth, Wireframe, hit proxy, 선택 외곽선, decal 받기 | 예 |
| 그림자(CSM, atlas, VSM, 반투명 그림자) | 아니오 |
| 광선 추적, Radia 카드, 거리장, voxel화, Polyte, 가상 텍스처 page, 볼륨 안개 voxel화, 하늘 캡처, Lightmap Density | 아니오 |

캡처 view는 불투명과 masked만 그린다(지금 규칙). 반사 캡처에는 `RenderInstanceNoReflectionCapture`가 없는 행이 모두 들어간다. UE의 정적 캡처는 정적 조명이 없는 물체를 빼므로(`R/SceneVisibility.cpp:3981–3991`) 빌보드가 찍히지 않는다. 이 차이는 이 종류만의 것이 아니라 Rocks의 움직이는 물체 모두의 것이므로 여기서 따로 고치지 않는다.

WPO의 최대 변위와 켜짐은 머티리얼에서 정적 메시와 같이 얻어 행에 둔다.

### 60.7 velocity

정점은 지금 프레임의 로컬 위치 하나뿐이고 셰이더가 거기에 이전 변환을 곱한다. UE처럼 이전 `localToWorld`를 그대로 쓰면, 도는 부모에 붙은 빌보드가 화면에서 멈춰 있어도 velocity를 낸다. 그러면 TAA와 motion blur가 번진다. 분명한 결함이므로 고친다.

**이 종류의 행은 이전 변환으로 "지금의 회전과 scale에 이전 위치를 넣은 행렬"을 쓴다.** 위치가 그대로면 움직인 행으로 보지 않는다. 이전 변환을 적는 자리가 셋(그 프레임의 첫 갱신, teleport, 다음 프레임의 정리 — `RenderScene.cpp:777`, `:789`, `:1056`)이므로 함수 하나를 함께 쓴다.

 velocity를 쓰는 행을 고르는 나머지 규칙(WPO, 픽셀 애니메이션, 반투명 velocity)은 정적 메시와 같다.

### 60.8 경계와 컬링

- 호출자는 월드의 반지름 `boundsRadius`를 준다. 그림이 물체의 회전과 scale을 따르지 않기 때문이다.
- GPU Scene과 머티리얼의 경계 노드는 로컬 경계에 행렬을 곱해 쓴다. 그래서 행에는 **행렬을 곱하면 그 공을 담는 로컬 경계**를 둔다. CPU의 월드 경계도 지금의 함수로 이 값에서 얻는다. CPU와 GPU의 식이 갈라지지 않는다.
  - 상자: 중심 0, 로컬 축 i의 반 크기 = `boundsRadius` × (역행렬에서 로컬 좌표 i를 만드는 세 계수의 길이). TRS 행렬이면 반지름 ÷ 그 축의 scale이다.
  - 공: 행렬의 세 축이 서로 수직이면 `boundsRadius` ÷ 가장 작은 축 scale, 아니면 상자의 반 대각선.
- 이렇게 얻은 월드 경계는 처음의 공보다 클 수 있지만 작지는 않다.
- **변환의 회전이나 scale이 바뀌면 로컬 경계를 다시 구해 올린다.** 위치만 바뀌면 그대로다. 호출자는 변환만 보내고, 계산은 `RenderScene`이 한다.
- `unbounded`면 아주 큰 상자이고 가림 판정에서 뺀다(`RenderOcclusionTest::Never`). 원점이 화면 밖이어도 frustum 판정을 통과해야 한다.
- GPU 인스턴스 컬링의 목록에는 다른 물체처럼 요소마다 항목 하나를 넣는다. pass의 그리기 전체가 그 목록을 읽으므로 빠지면 안 된다.
- 행렬을 뒤집을 수 없으면(scale 0) 그 행을 그리지 않는다.

### 60.8.1 행의 종류를 가르는 자리

지금 코드의 `Particles` 비교는 뜻이 둘이다. "메시가 없다"는 판정 함수 `HasMesh(kind)`로 바꾸고, "입자다"는 그대로 둔다. 새 종류가 따로 할 일이 있는 곳은 갈래를 더한다. 줄 번호는 `origin/feature/polyte-instance-runs`(4e504e95c2)의 것이다. 구현을 시작할 때 다시 찾는다.

**Renderer**

| 자리 | 지금의 뜻 | 바꿀 것 |
|---|---|---|
| `GpuScene.cpp:128` `IsPolyteKind` | 입자가 아니면 Polyte 가능 | `ViewMesh`도 거짓. 쓰는 곳(`PolyteRowSource`, `PolyteSectionTable`, `PolyteRowOf`)은 그대로 |
| `GpuScene.cpp:197` | 메시 없음 | `HasMesh`(아니면 Fatal) |
| `RenderScene.cpp:674` | 메시 없음 | `HasMesh`. section 항목은 묘사에서 만든다 |
| `RenderScene.cpp:821` 경계 갱신 | 입자이거나 동적 정점 | `HasMesh`로 null 역참조를 막는다. `ViewMesh`의 경계는 묘사 갱신으로만 바뀌므로 계약 위반 |
| `RenderScene.cpp:1999` | 입자(프레임 항목 비우기) | 그대로 |
| `RenderScene.cpp:2043`, `:2058` 추가 검사 | 종류별 규칙 | `ViewMesh` 갈래를 더한다(60.3절) |
| `RenderScene.cpp:2472` | 메시 없음 | `HasMesh` |
| `RenderScene.cpp:2568`, `:2673`, `RenderSceneMeshPrepares.cpp:62` | 메시 없음(거부) | `HasMesh` |
| `InstanceBatches.cpp:258` 움직임 | 입자는 늘 움직임 | 그대로. `ViewMesh`는 행의 이전 변환으로 판정 |
| `InstanceBatches.cpp:325`, `:392`, `:600` | 입자 묶음 | 그대로. `ViewMesh`는 첫 정점 번호가 든 묶음 갈래를 더한다 |
| `InstanceBatches.cpp:545` | 섹션 상태 없음 | 그대로. `ViewMesh`는 섹션 상태를 가진다 |
| `InstanceBatches.cpp:725` | GPU Scene의 행으로 그리지 않음 | 그대로. `ViewMesh`는 넣는다 |
| `PolyteFallbackRows.cpp:112` | Polyte 가능하지 않음 | `IsPolyteKind` |
| `RendererShadows.cpp:105`, `:686`, `VirtualShadowMeshDraws.cpp:30` | 그림자 | 바꾸지 않는다. 그림자를 던지는 행이 아니다(60.3절의 검사) |
| `RendererSurfaceTrace.cpp:366` | 메시 표면 없음 | `HasMesh` |

`StaticMesh`, `SkinnedMesh`, `InstancedStaticMesh`, `SplineMesh`를 하나씩 대는 허용 목록(`DistanceFieldScene`, `RadiaScene`, `RaySceneInstances`, `RendererVoxelConeTracing`, `VirtualTexturePrimitives`, `VirtualShadowSceneState`)에는 새 종류가 들지 않는다. 고칠 것이 없다.

**WorldIntegration**(`Private/Rendering`)

| 자리 | 지금의 뜻 | 바꿀 것 |
|---|---|---|
| `RenderSceneMeshLods.cpp:177` | 메시 없음(LOD 없음) | `HasMesh` |
| `RenderScenePrimitiveReadiness.cpp:51` | 메시 없음 | 메시 확인만 `HasMesh`로 건너뛴다. 머티리얼 확인은 한다 |
| `RenderSceneSubsystem.cpp:711` 빼기 | 입자(바로 뺌) | 그대로. `ViewMesh`는 메시처럼 새 행이 그려질 때까지 옛 행을 둔다 |
| `RenderSceneSubsystem.cpp:1339` `IsSendable` | 입자(아무것도 안 기다림) | `ViewMesh`는 메시만 건너뛰고 머티리얼은 기다린다 |
| `RenderSceneSubsystem.cpp:1500` | 입자(ID만 기다림) | 그대로. `ViewMesh`는 머티리얼을 준비한다 |
| `RenderSceneSubsystem.cpp:2245` 편집기 섹션 | 섹션 없음 | 그대로. `ViewMesh`는 요소가 섹션이다 |
| `RenderSceneSubsystem.cpp:2301` | 입자의 경계 갱신 | 그대로. `ViewMesh`는 같은 자리에서 묘사 갱신을 보낸다 |
| `RenderSceneSubsystem.cpp:2322` | 입자의 추가 값 | 그대로. `ViewMesh`는 묘사를 arena에 복사한다 |

### 60.9 오류와 한도

- 정점 버퍼는 프레임마다 64 MiB까지다. 넘으면 넘친 행을 그 view에서 빼고 Warning을 한 번 남긴다.
- 정점이 유한하지 않으면 그 view에서 그 요소를 빼고 Error를 한 번 남긴다.
- 머티리얼이 준비되지 않았거나 실패하면 정적 메시와 같은 규칙을 따른다.
- 할당 실패는 프레임 오류로 돌려주고, 그 프레임의 자료를 비운다.

### 60.10 단계와 완료 기준

| 단계 | 내용 | 조건 |
|---|---|---|
| VMD1 | RenderData 타입, 행의 종류와 묘사 사본, 경계, 이전 변환, `HasMesh`로 바꾸기 | 머티리얼 그리기 준비의 묶음이 트렁크에 오른 뒤 |
| VMD2 | `ViewMeshTable`, 정점 출처 함수, 깊이, base, 반투명 | VMD1 |
| VMD3 | velocity, custom depth, 굴절, hit proxy, 외곽선, Wireframe, 캡처 view | VMD2 |
| VMD3b | 파이프라인 미리 준비(60.10.1절) | VMD3과 [파이프라인 미리 준비](../PipelinePrewarm/README.ko.md)의 PPW4 |
| VMD4 | 컴포넌트 연결과 화면 확인([엔진 런타임 48.6절](../EngineRuntime/48-MaterialBillboard.ko.md)) | VMD3 |

#### 60.10.1 파이프라인 미리 준비

이 정점 배치는 한 스트림에 모두 담으므로 정적 메시의 파이프라인을 함께 쓰지 못할 수 있다. 준비하지 않으면 첫 그리기에서 파이프라인을 만드느라 끊긴다.

- 항목이 `BuildSectionItems`에서 나오므로 [미리 준비 6.1절](../PipelinePrewarm/06-Collection.ko.md)의 "그리기와 같은 함수로 요청을 만든다"를 그대로 따른다. 요청의 정점 배치는 60.4절의 고정 틀이다. 메시에서 배치를 읽는 자리는 정점 출처 함수를 거친다.
- 요청은 행을 더하거나 머티리얼이 바뀔 때 낸다. cull은 언제나 None이라 변형이 하나다.
- PPW4가 아직 없으면 이 단계만 뒤로 미루고, 컴포넌트를 더하기 목록에서 숨긴 채로 둔다.

**시험.**

- CPU: 계약 위반마다 버림과 개수, 추가·묘사 갱신·변환 갱신·제거, scale 0.1과 축마다 다른 scale과 기운 행렬에서 로컬 경계 × 행렬이 월드의 공을 담음, scale만 바꾼 갱신이 경계를 다시 올림, 컬링된 행의 정점을 만들지 않음, 같은 view에서 한 번만 만듦, view 둘의 구간이 다름, 항목 순서(불투명과 반투명), GPU 컬링 목록에 요소마다 항목이 있음, 회전만 한 행이 움직인 행이 아님(돌기를 멈춘 다음 프레임도), 이동하며 도는 행과 teleport의 이전 변환, 버퍼 한도, 할당 실패.
- GPU(WARP): scale 0.1과 축마다 다른 scale에서 화면 가장자리의 사각형이 GPU 컬링으로 사라지지 않음, `unbounded`인 물체가 원점이 화면 밖일 때도 그려짐, 처음 보이는 프레임에 파이프라인을 새로 만들지 않음(VMD3b), view 둘에서 각자 카메라를 봄, 깊이 pre-pass를 켜고 끈 그림이 같음, 겹친 반투명의 순서, 그림자가 없음, 움직인 물체의 velocity, 반사 캡처의 면에서 카메라를 봄, 음수 scale에서 양면 머티리얼의 법선, 이런 물체가 없는 프레임의 pass와 버퍼 수가 그대로임.
- 화면: 움직이는 카메라로 연속 프레임을 본다.

### 60.11 정한 것

| # | 결정 | 이유 |
|---|---|---|
| VMD-D1 | 렌더러가 view마다 정점을 만든다 | 캡처의 view를 게임 쪽이 모른다 |
| VMD-D2 | 묘사는 장면 행이 갖고, 바뀔 때만 보낸다 | 프레임마다의 사본과 수명 규칙이 없어지고, 머티리얼 교체가 정적 메시와 같아진다 |
| VMD-D3 | 정점 입력은 `StaticMesh`다 | 셰이더 종류를 늘리지 않는다(렌더 세션 결정) |
| VMD-D4 | 입자 sprite 묶음을 넓히지 않는다 | 요소마다 머티리얼이 다르고 입자 머티리얼 표시가 필요해진다 |
| VMD-D5 | 겹친 불투명 요소의 앞뒤는 약속하지 않는다 | 깊이가 정확히 같다는 보장이 없다. UE와 같다 |
| VMD-D6 | 행에는 물체의 변환 전체를 보낸다 | 이동만 보내면 물체의 회전과 scale을 읽는 머티리얼이 UE와 달라진다 |
| VMD-D7 | 이전 변환은 위치만 이전 값이다 | 도는 부모에 붙은 빌보드의 없는 velocity를 없앤다(UE 결함) |
