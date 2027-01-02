# 렌더러(Renderer) 설계 — 60. view마다의 동적 메시 설계(VMD1–VMD4)

[목차](README.ko.md)

## 60. view마다의 동적 메시 설계(2027-01-02, 초안 — 구현 전)

view마다 모양이 다른 작은 메시를 머티리얼로 그린다. 첫 사용자는 `MaterialBillboardComponent`([엔진 런타임 48장](../EngineRuntime/48-MaterialBillboard.ko.md))다. 컴포넌트 세션이 설계하고 구현하며, 렌더러 쪽은 렌더 세션이 검토한다.

렌더러 코드는 머티리얼 그리기 준비(59장, origin/feature/polyte-instance-runs)의 묶음이 트렁크에 오른 뒤에 쓴다. 같은 파일과 함수 인자가 바뀌기 때문이다.

### 60.1 근거(UE 5.8)와 목표

- UE는 프록시의 `GetDynamicMeshElements`를 렌더 스레드에서 보이는 view마다 부른다. 프록시가 정점을 만들어 `FMeshBatch`로 낸다(`EN/Private/Components/MaterialBillboardComponent.cpp:115–245`).
- 정점 팩토리는 정적 메시와 같은 `FLocalVertexFactory`다. 셰이더 종류가 늘지 않는다.
- 그리기는 그림자를 던지지 않고(`:207`), 양면이고(`:211`), 움직이면 불투명만 velocity를 쓴다(`:254`).

목표:

1. 정점은 그 view의 카메라로 만든다. 주 화면이 아닌 view(반사 캡처의 면, scene capture)에서도 맞아야 한다.
2. 정점 입력은 `StaticMesh` 그대로다. 머티리얼 셰이더의 종류를 늘리지 않는다.
3. 장면 행은 물체마다 하나다. 컬링, 고르기, 정렬은 다른 물체와 같은 길을 지난다.
4. 쓰지 않는 프레임의 비용은 0이다.

### 60.2 왜 게임 쪽이 정점을 미리 만들지 않는가

게임 쪽이 아는 view는 packet의 `views`뿐이다. 반사 캡처의 면 여섯은 렌더러가 스스로 만들므로 packet에 없다. 게임 쪽에서 정점을 만들면 캡처에 주 화면을 보는 사각형이 찍힌다.

그래서 packet에는 만드는 함수와 그 입력을 싣고, 렌더러가 view를 정할 때 부른다. UE와 같은 꼴이다.

### 60.3 넘기는 값(RenderData)

`RenderData/RenderViewMesh.h`에 둔다.

| 타입 | 내용 |
|---|---|
| `RenderInstanceKind::ViewMesh` | 장면 행의 새 종류(값 5). 메시와 section 머티리얼이 없고 `localBounds`를 호출자가 준다 |
| `RenderViewMeshPart` | 머티리얼 하나로 그리는 구간: `material`, `firstIndex`, `indexCount` |
| `RenderViewMesh` | 물체 하나: `object`(행 ID), `parts`, `indices`(uint16), `vertexCount`, `payload`, `build` |
| `RenderViewMeshView` | 만드는 함수가 받는 view: 카메라 위치, `viewToWorld`, `worldToClip`, `viewToClip`, 지금 프레임의 `localToWorld` |
| `RenderViewMeshVertex` | 로컬 위치, 접선, 법선, 쌍법선 부호, UV 하나, 색 |

`RendererFramePacket::viewMeshes`는 `Span<const RenderViewMesh>`다.

```cpp
using RenderViewMeshBuild = void (*)(const void* payload, const RenderViewMeshView& view,
                                     Span<RenderViewMeshVertex> vertices) noexcept;
```

- **모양은 프레임에 고정이다.** 정점 수, index, 요소와 머티리얼은 모든 view에서 같고 정점 값만 다르다. 그래서 그리기 항목은 view를 보기 전에 만들 수 있다.
- **수명.** `payload`, `parts`, `indices`는 프레임 arena에 있고 packet을 적용하는 동안만 읽는다. `payload`는 게임 객체나 에셋을 가리키지 않는다. 커브는 키를 복사해 싣는다.
- **`build`의 규칙.** 렌더 lane에서 부른다. 할당하지 않고, 전역 상태를 바꾸지 않고, 같은 입력에 같은 값을 쓴다. 한 프레임에 여러 번 불리거나 한 번도 불리지 않을 수 있다.
- **상한.** 물체 하나는 정점 65,536개, 요소 64개까지다.

**검사.** 아래는 계약 위반이다. 세고, 이유마다 Error를 한 번 남기고, 그 물체를 이번 프레임에 그리지 않는다: 살아 있는 `ViewMesh` 행이 아님, 같은 행이 두 번 나옴, `build`가 null, 범위를 벗어난 index나 요소, 상한 초과. `build`가 쓴 값이 유한하지 않으면 그 view에서만 그 물체를 빼고 Error를 한 번 남긴다.

### 60.4 렌더러의 자료(`ViewMeshTable`)

`ParticleDrawTable`과 같은 순서로 쓴다.

| 순서 | 일 |
|---|---|
| `Build(packet.viewMeshes, …)` | 검사하고, 요소마다 그리기 하나를 만들고, `RenderScene::SetViewMeshDraws`로 행에 항목을 싣는다 |
| `GpuScene::Update` 뒤 | 행이 이미 물체의 변환을 가진다. 따로 적을 것이 없다 |
| `BeginView(view)` | 지금 view를 적는다. 정점은 아직 만들지 않는다 |
| `Vertices(draw)` | 그 물체의 정점을 이 view에서 처음 찾을 때 `build`를 부르고 구간을 돌려준다. 같은 view와 물체는 다시 만들지 않는다 |
| `EndFrame()` | packet을 더 읽지 않는다 |
| 올리기 | index와 정점을 frame graph의 버퍼로 한 번 올린다 |

- 컬링된 물체의 정점은 만들지 않는다. `Vertices`는 보이는 행의 묶음을 만들 때만 불린다.
- 정점 버퍼는 모든 view가 함께 쓴다. 그리기는 자기 구간의 시작을 `streamOffsets`로 준다. `DrawIndexed`에 정점 시작 번호가 없기 때문이다.
- 정점은 정적 메시의 스트림 형식(위치, 압축한 접선, UV, 색)으로 바꿔 쓴다. `BuildMaterialVertexLayout`은 메시 대신 스트림 목록을 받는 꼴을 하나 더 갖는다. 머티리얼이 읽는 나머지 속성(다른 UV, lightmap UV)은 기본 스트림이다.
- 올릴 것이 없으면 버퍼도 pass도 만들지 않는다.

### 60.5 그리기 순서

| 머티리얼 | 규칙 |
|---|---|
| 반투명 | 지금의 정렬(우선순위, 거리, 행, 항목 번호)을 그대로 쓴다. 한 물체의 요소는 거리가 같으므로 목록의 뒤가 나중에 그려져 위에 온다 |
| 불투명, masked | 요소마다 묶음 하나다. 행 순서, 그 안에서는 요소 순서로 넣는다. 깊이가 같으면 뒤 요소가 통과해야 하므로 깊이 비교는 지금 pass의 "같거나 가까움"을 그대로 쓴다 |

- 서로 다른 물체의 요소는 한 instance 묶음으로 합치지 않는다. 정점 구간이 다르다.
- 깊이 pre-pass가 있으면 base pass는 같은 깊이만 그린다. 깊이가 같은 불투명 요소가 겹치면 base pass에서도 목록 순서대로 그리므로 뒤 요소가 남는다.
- UE는 불투명을 파이프라인 상태로 정렬하므로 겹친 불투명 요소의 순서를 보장하지 않는다. Rocks는 보장한다.

### 60.6 들어가는 pass

| pass | 넣는가 | 비고 |
|---|---|---|
| 깊이 pre-pass, base pass(Forward+, GBuffer) | 예 | 정적 메시와 같은 셰이더. 언제나 양면 |
| 반투명 | 예 | 조명 방식은 머티리얼을 따른다 |
| velocity | 움직인 행의 불투명만 | 60.7절 |
| custom depth, 굴절, 물 깊이, Wireframe | 예 | 행의 플래그와 머티리얼을 따른다 |
| hit proxy, 선택 외곽선 | 예 | 요소의 마스크를 따른다 |
| decal 받기 | 예 | 행의 플래그 |
| 그림자(CSM, atlas, VSM, 반투명 그림자) | 아니오 | UE도 던지지 않는다. `CastShadow`가 켜진 행은 계약 위반으로 세고 끈다 |
| 광선 추적, Radia, 거리장, voxel화, Polyte | 아니오 | view가 하나가 아니라 모양이 정해지지 않는다 |
| 가상 텍스처 page, 볼륨 안개 voxel화, 하늘 캡처 | 아니오 | |

반사 캡처와 scene capture의 view에는 넣는다. 그 view의 카메라로 정점을 만든다. 반사 캡처는 움직이지 않는 물체만 그리는 지금 규칙을 그대로 따른다.

### 60.7 velocity

정점은 지금 프레임의 로컬 위치 하나뿐이다. velocity pass는 그 위치에 이전 `localToWorld`와 이전 view를 곱한다. 정적 메시 입력이 이미 그렇게 한다. 카메라가 도는 동안 사각형이 도는 만큼은 velocity에 들지 않는다. UE와 같다.

### 60.8 컬링

- 행의 `localBounds`로 view frustum과 거리를 판정한다.
- 화면 크기로 정한 물체는 경계를 정할 수 없다. 호출자가 `RenderOcclusionTest::Never`와 아주 큰 상자를 준다.
- GPU 인스턴스 컬링을 지나는 길에는 넣지 않는다. 물체마다 그리기가 달라 묶을 것이 없다.

### 60.9 오류와 한도

- 정점 버퍼는 프레임마다 64 MiB까지다. 넘으면 넘친 물체를 그 view에서 빼고 Warning을 한 번 남긴다.
- 머티리얼이 준비되지 않았거나 실패하면 다른 메시와 같이 엔진 기본 머티리얼로 그린다.
- 할당 실패는 프레임 오류로 돌려준다.

### 60.10 단계와 완료 기준

| 단계 | 내용 | 조건 |
|---|---|---|
| VMD1 | RenderData 타입, 장면 행 종류, `RenderScene::SetViewMeshDraws`, 행을 종류로 가르는 자리 모두 | 머티리얼 그리기 준비의 묶음이 트렁크에 오른 뒤 |
| VMD2 | `ViewMeshTable`, 정점 올리기, 깊이, base, 반투명 | VMD1 |
| VMD3 | velocity, custom depth, 굴절, hit proxy, 외곽선, Wireframe, 캡처 view | VMD2 |
| VMD4 | 컴포넌트 연결과 화면 확인([엔진 런타임 48.6절](../EngineRuntime/48-MaterialBillboard.ko.md)) | VMD3 |

**시험.**

- CPU: 계약 위반마다 버림과 개수, 컬링된 물체에서 `build`를 부르지 않음, 같은 view에서 한 번만 부름, view 둘에서 서로 다른 구간, 요소의 순서(불투명과 반투명), 구간의 시작값, 버퍼 한도, 할당 실패.
- GPU(WARP): view 둘에서 각자 카메라를 봄, 겹친 요소의 색이 순서를 따름, 그림자가 없음, 움직인 물체의 velocity, 반사 캡처 면에서 카메라를 봄, 물체가 없는 프레임의 pass와 버퍼 수가 그대로임.
- 화면: 움직이는 카메라로 연속 프레임을 본다.

### 60.11 정한 것

| # | 결정 | 이유 |
|---|---|---|
| VMD-D1 | 렌더러가 view를 정할 때 정점을 만든다 | 캡처의 view를 게임 쪽이 모른다 |
| VMD-D2 | 프레임 안에서 정점 수와 요소는 고정이다 | 그리기 항목을 view 앞에서 만들 수 있다 |
| VMD-D3 | 정점 입력은 `StaticMesh`다 | 셰이더 종류를 늘리지 않는다(렌더 세션 결정) |
| VMD-D4 | 입자 sprite 묶음을 넓히지 않는다 | 요소마다 머티리얼이 다르고 입자 머티리얼 표시가 필요해진다 |
| VMD-D5 | 불투명 요소도 목록 순서를 지킨다 | 깊이가 같은 요소의 결과가 프레임마다 바뀌지 않게 한다 |
