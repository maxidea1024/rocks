# 엔진 런타임 — 48. 머티리얼 빌보드(MaterialBillboardComponent, CM8)

[목차](README.ko.md)

## 48. 머티리얼 빌보드(2027-01-03, 교차 검증 반영 — 구현 전)

카메라를 보는 사각형 여러 장을 머티리얼로 그리는 컴포넌트다(UE `UMaterialBillboardComponent`). 빛 번짐, 먼 불빛, 표시판에 쓴다. 그리는 길은 [렌더러 60장](../Renderer/60-ViewMeshDesign.ko.md)이 정한다.

UE 근거: `Engine/Private/Components/MaterialBillboardComponent.cpp`(5.8.4).

### 48.1 BillboardComponent와 다른 점

`BillboardComponent`는 텍스처 한 장을 단순 요소로 그리는 편집용 표시다. 이 컴포넌트는 머티리얼을 쓰고, 조명과 반투명과 깊이에 다른 메시와 같이 참여한다. 게임에서 보인다.

### 48.2 데이터

요소 하나는 `MaterialBillboardElement`(struct)다.

| 필드 | 기본값 | UE | 뜻 |
|---|---|---|---|
| `material` | 없음 | `Material` | 없으면 그 요소를 그리지 않는다 |
| `halfHeight` | 32 | `BaseSizeX` | 세로 반 크기 |
| `halfWidth` | 32 | `BaseSizeY` | 가로 반 크기 |
| `sizeIsInScreenSpace` | 거짓 | `bSizeIsInScreenSpace` | 거짓이면 cm, 참이면 화면 기준 |
| `distanceToSizeCurve` | 없음 | `DistanceToSizeCurve` | 거리(cm) → 크기 배율 |
| `distanceToOpacityCurve` | 없음 | `DistanceToOpacityCurve` | 거리(cm) → 정점 색 알파의 배율 |

**크기 이름이 UE와 다르다.** UE의 `BaseSizeX`는 설명이 "가로"지만 실제로는 세로로 곱한다(`:186–189`가 `WorldSizeX`를 `TangentY`에 곱한다). 화면 모양은 UE와 같게 두고 이름만 실제 방향으로 지었다. Unreal에서 옮길 때 `BaseSizeX`는 `halfHeight`로 간다.

컴포넌트는 요소 배열 `elements`(최대 64개) 하나를 더 갖는다. 충돌은 기본 `NoCollision`이다.

API: `Elements()`, `SetElements`, `AddElement`, 요소 번호로 읽고 쓰는 `ElementMaterial(index)`와 `SetElementMaterial(index, …)`. 음수나 유한하지 않은 크기는 `InvalidArgument`, 64개를 넘으면 `CapacityExceeded`다. 음수를 막는 것은 뒤집힌 UV가 필요하면 머티리얼이 하면 되기 때문이다.

### 48.3 정점 식

view마다 요소마다 정점 4개다.

- `거리` = 카메라와 컴포넌트 원점 사이(cm).
- `h` = `halfHeight` × 크기 커브(거리), `w` = `halfWidth` × 크기 커브(거리).
- 화면 기준이면 `h`에 `W`를, `w`에 `W × 비율`을 곱한다. `W`는 원점의 clip w이고, `비율`은 투영 행렬의 M00 ÷ M11이다(원근이면 세로 반 화각의 tan ÷ 가로 반 화각의 tan). 직교 투영은 `W`가 1이라 크기가 cm이고 가로에만 비율이 곱해진다.
- 월드 위치 = 원점 ± `w` × 화면 오른쪽 ± `h` × 화면 위쪽. 로컬로 옮길 때 `localToWorld`의 역행렬을 쓴다. 그래서 컴포넌트의 회전과 scale은 그림에 나타나지 않는다.
- UV: 왼쪽 위 (0, 0), 왼쪽 아래 (0, 1), 오른쪽 위 (1, 0), 오른쪽 아래 (1, 1).
- 접선은 화면 오른쪽, 쌍법선은 화면 아래(V가 커지는 쪽), 법선은 view 앞 방향의 반대다. 카메라 위치를 향하는 것이 아니다.
- 방향은 위치와 다르게 옮긴다. 셰이더가 축마다 정규화한 `localToWorld`로 방향을 되돌리므로, 로컬 방향은 그 정규화한 행렬의 역행렬로 구한다. scale이 든 행렬의 역행렬을 쓰면 축마다 다른 scale에서 조명이 기운다(UE의 결함이라 따르지 않는다).
- `localToWorld`의 행렬식이 음수면 쌍법선 부호와 정점을 잇는 순서를 뒤집는다. 셰이더가 둘에 행렬식의 부호를 다시 곱하기 때문이다.
- 정점 색은 흰색이고 알파만 불투명도 커브(거리)다. [0, 1]로 자른다.

화면 기준 크기는 화각에 따라 화면에서 차지하는 비율이 달라진다. UE와 같다.

커브 에셋이 아직 없으면 배율 1로 그리고, 준비되면 다시 보낸다. 키가 없는 커브의 값은 커브의 기본값이고, 그것도 없으면 0이다(UE와 같다).

### 48.4 경계

| 경우 | 경계 |
|---|---|
| 화면 기준 요소가 하나라도 있음 | 정할 수 없다. 월드의 끝에 닿는 상자이고 가림 판정에서 뺀다. 원점이 0이 아니어도 월드 밖으로 나가지 않는다(UE는 반 크기가 언제나 월드의 반이라, 원점이 0이 아니면 월드를 벗어난 물체가 된다) |
| 그 밖 | 원점을 중심으로 하는 공. 반지름은 요소마다 √(`halfHeight`² + `halfWidth`²) × 크기 커브의 가장 큰 절댓값, 그 가운데 가장 큰 값 |

경계는 월드의 cm다. 렌더러는 컴포넌트의 회전과 scale을 상쇄한 로컬 경계로 바꿔 쓴다([렌더러 60.8절](../Renderer/60-ViewMeshDesign.ko.md)). `CalcBounds`도 같은 공을 낸다.

UE와 다른 점이 셋이다. 모두 UE가 보이는 물체를 지우거나 너무 크게 잡는 결함이다.

1. UE는 크기 커브를 경계에 넣지 않는다. 배율이 1을 넘으면 화면 가장자리에서 사라진다.
2. UE의 상자는 한 변이 큰 쪽 반 크기라, 기울여 볼 때 모서리를 덮지 못한다.
3. UE는 컴포넌트 scale을 곱한다. 그림은 scale을 따르지 않으므로 1보다 작은 scale에서 일찍 사라진다.

`TangentCurve::TryGetValueRange`는 키 구간 안의 범위만 준다. 키가 둘 이상이고 첫 키의 앞과 마지막 키의 뒤에서 값이 계속 변하는 외삽(Linear, CycleWithOffset 등)이면 범위를 정할 수 없으므로 화면 기준과 같이 다룬다.

### 48.5 렌더 장면 연결

- 장면 행은 `RenderInstanceKind::ViewMesh` 하나다. 머티리얼이 있는 요소만 순서대로 보낸다. 그런 요소가 없으면 행을 만들지 않는다.
- 필드가 바뀌면 `MarkRenderStateDirtyIfPresent`로 행을 다시 만든다. 위치, 회전, scale만 바뀌면 변환만 보낸다.
- 실행 중에 크기만 바꾸면 `viewMeshUpdates`로 묘사만 바꾼다.
- 머티리얼과 커브 에셋은 다른 컴포넌트와 같은 방식으로 읽기를 요청하고 쥔다. 커브는 키를 복사해 보내므로 렌더러가 에셋을 가리키지 않는다.
- 그림자 플래그는 보내지 않는다. 광선 추적에도 들지 않는다.
- 편집기에서 고르고 외곽선을 보이는 것은 `PrimitiveComponent`의 길을 그대로 쓴다.

### 48.6 단계와 완료 기준

| 단계 | 내용 | 조건 |
|---|---|---|
| MB1 | 데이터와 API, 커브 읽기, 경계, 정점 식(`RenderData/RenderViewQuad.h`), 시험 | 코드 끝, 빌드 전 |
| MB2 | 렌더 장면 연결, 머티리얼 읽기 | 렌더러 VMD1–VMD3 |
| MB3 | 더하기 목록, 아이콘, 화면 확인, text-sync | MB2와 에디터 빌드 |

MB1만으로는 화면에 나오지 않으므로 MB2가 끝날 때까지 `HiddenInPicker`로 둔다.

**시험.**

- 정점: 카메라를 어디에 두어도 네 점이 화면과 나란함, 가로와 세로가 뒤바뀌지 않음(UE 값으로 대조), 화면 기준 크기가 거리에 따라 변하지 않음, 직교 투영, 회전하고 scale을 준 컴포넌트, 축마다 다른 scale과 음수 scale에서 셰이더 식으로 되돌린 방향이 화면 축과 같음, 커브 배율.
- 경계: 커브 배율이 1보다 큰 요소의 모서리까지 덮음, 화면 기준이면 가림 판정에서 빠짐, 외삽하는 커브.
- 데이터: 저장 왕복, 잘못된 값의 오류, 64개 상한, 쿠킹이 머티리얼과 커브를 의존으로 담음.
- 화면: 움직이는 카메라에서 연속 프레임.
