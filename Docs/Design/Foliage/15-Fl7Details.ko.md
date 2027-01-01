# 15. FL7 세부: 식물 그래프의 바탕

[목차](README.ko.md)

[3장](03-PlantGrowth.ko.md)의 앞부분이다. 그래프 에셋, 노드 틀, 뼈대 자료, 씨앗 노드, 뼈대 고치기 노드를 만든다. 성장(FL8)과 메시(FL9)가 이 위에 선다. UE 쪽 근거는 `Experimental/ProceduralVegetationEditor/Source/ProceduralVegetation`(아래에서 `PV/`)이다.

## 15.1 단계

| 단계 | 내용 | 시험으로 확인하는 것 |
|---|---|---|
| FL7a | `PlantSkeleton`, 검사, 순회, 점과 가지 빼기 | 손으로 만든 작은 뼈대 |
| FL7b | `PlantGraph` 플러그인과 에셋, 도메인 `Plant`, 노드 등록, 계산기(캐시, 취소) | 문서 왕복, 바뀐 노드만 다시 계산 |
| FL7c | 씨앗 노드 둘, 고치기 노드 여덟 | 손계산한 값 |

- **Manual Edit**은 FL11로 옮긴다. 화면에서 점을 끄는 도구와 함께여야 쓸모가 있다.
- **Object Interaction**은 FL8로 옮긴다. 빛 계산의 BVH와 광선을 함께 쓴다.
- **Subgraph** 노드, `PlantGraphInstance`, 밖으로 낸 값은 FL10a로 옮긴다. 값을 밖으로 내는 화면과 함께 설계한다. 접은 노드는 NodeGraph의 기능이라 FL7b부터 된다.

## 15.2 뼈대 자료

`PlantSkeleton`은 점, 점의 성장 자료, 가지의 세 배열이다.

| 배열 | 한 줄의 필드 |
|---|---|
| `points` | `position`(cm), `radius`(cm), `lengthFromRoot`(뿌리부터 가지를 따라 잰 길이), `lengthFromSeed`, `budNumber` |
| `growth` | `directions`(끝눈, 곁눈, 밝은 쪽, 덜 밝은 쪽, 안내 곡선, 위), `hormones`(끝눈, 곁눈, 곁눈 억제, 뿌리, 에틸렌, 시토키닌), `light`(받은 양, 자원, 가지, 충돌), `development`(세대, 눈 나이, 가지 나이, 나이 쇠퇴, 빛 쇠퇴, 상대 나이), `meristem` 일곱 값, `status` 열 값, `seedRadius`, `seedRadiusRatio` |
| `branches` | `number`, `parentNumber`(줄기는 0), `plantNumber`, `sourceBudNumber`, `generation`(줄기는 1), `points`(뿌리 쪽부터의 점 번호) |

`growth`는 비었거나 `points`와 길이가 같다. 메시나 그림에서 뽑은 뼈대에는 없다. 쓰는 노드가 `HasGrowth()`를 보고 오류를 낸다. 잎, 본, 줄기 단면의 표는 FL9에서 더한다.

**규칙.** 노드의 출력은 모두 이것을 지킨다. 계산기가 노드마다 검사한다(15.5절).

| 번호 | 규칙 |
|---|---|
| PS1 | 모든 값이 유한하다. `radius`와 길이는 0 이상이다 |
| PS2 | 가지 번호와 눈 번호는 1 이상이고 겹치지 않는다 |
| PS3 | 가지마다 점이 하나 이상이고, 부모는 있는 가지이며 돌고 도는 일이 없다. 식물 번호는 부모와 같다 |
| PS4 | 줄기가 아닌 가지의 첫 점은 부모의 점 가운데 하나다(붙은 점). 나머지 점은 그 가지만의 것이다 |
| PS5 | 어느 가지에도 들지 않은 점은 없다 |
| PS6 | 식물 하나에 줄기가 하나다 |

- UE는 자식과 모든 조상의 번호 목록도 가지마다 저장한다. 부모 번호에서 얻을 수 있는 것이라 저장하지 않는다. 어긋날 수 없다.
- UE는 붙은 점을 `lengthFromRoot`의 비교, 눈 번호의 비교, 점 번호의 비교로 자리마다 다르게 찾는다(`PVGravity.cpp`, `PVTreeFacade.cpp`, `PVPlantTraversalHelper.h`). Rocks는 PS4 하나로 찾는다.

**순회.** `PlantSkeletonTree`가 뼈대에서 한 번 만든다. 가지 번호에서 색인으로 가는 표, 가지마다 자식 목록(붙은 점의 차례), 뿌리에서 끝으로 도는 차례를 갖는다. 재귀를 쓰지 않는다. 마디가 수만 개인 줄기에서도 스택이 자라지 않는다.

**빼기.** `RemoveFromPlantSkeleton(skeleton, points, branches)`는 표시한 점과 가지를 빼고 번호를 다시 맞춘다. 자식 가지가 붙은 점을 빼면 그 가지와 그 아래를 모두 뺀다. 줄기를 빼면 식물이 없어진다. 눈 번호와 가지 번호는 바꾸지 않는다.

**크기.** 점 100만, 가지 50만이 상한이다. 넘으면 노드의 오류다.

## 15.3 플러그인과 에셋

`Engine/Plugins/Editor/PlantGraph`를 만든다. FL7에서는 모듈 둘이다. 편집기(`PlantGraphEditor`)는 FL10a에서 더한다.

| 모듈 | 종류 | 내용 |
|---|---|---|
| `PlantGraph` | Runtime, `requiresEditorData` | `PlantGraph` 에셋(편집 전용 문서와 배치)과 노드 속성 struct |
| `PlantGraphTools` | Developer, `requiresEditorData` | 뼈대, 노드의 계산, 도메인 등록, 계산기 |

- 기본은 끔이다. `RocksStrata`, `Commandlet`, 시험 타깃이 적는다. 프로젝트가 켜야 에디터에서도 시작한다.
- `FoliageWind`에 기대는 것은 내보내기가 바람 자료를 만드는 FL13부터다. 지금은 기대는 플러그인이 없다.
- 에셋은 `TextureGraph`와 같은 꼴이다. 쿠킹하면 빈 객체가 되고 게임이 참조할 일이 없다.

## 15.4 노드

노드의 설정은 핀이 아니라 **속성 struct 하나**(`NodeTypeDescriptor::propertiesStruct`)에 둔다. 곡선과 배열이 많아 핀에 둘 수 없고, UE도 세부 창에서 고친다. 핀은 뼈대와 값 묶음만 나른다. 핀 형식은 `Seeds`(씨앗 점)와 `Skeleton`이다. 뒤의 단계가 형식을 더한다. 저장되는 것은 형식의 이름이라 더해도 옛 문서가 열린다.

노드를 더하는 자리는 `PlantNodeType` 표 한 줄이다: 종류 이름, 핀, 속성 struct, 계산 함수. 등록과 계산기가 같은 표를 읽는다.

**씨앗**

| 노드 | 입력 → 출력 | 계산 |
|---|---|---|
| Point Scatter | → `Seeds` | 원이나 네모 안에 `count`개(1)를 놓는다. `radius`(100 cm), `minSpacing`(0), `seedRadius`의 범위, `randomSeed`. 하나면 가운데에 놓는다. 간격을 지키며 놓을 자리를 못 찾으면 놓은 만큼만 내고 모자란 수를 경고로 알린다 |
| Seed Generator | `Seeds` → `Skeleton` | 씨앗마다 점 하나짜리 줄기를 만든다. 방향과 첫 호르몬은 `PV/Private/Implementations/PVSeedGenerator.cpp`의 값이다. `avoidance`, `avoidanceBias`, `avoidanceCenterReduction`으로 바깥이나 이웃의 반대쪽으로 기울인다 |

UE의 Point Scatter는 PCG 하위 그래프를 부르고, 그 그래프는 에셋이라 내용을 볼 수 없다. 그래서 값은 Rocks가 정했다.

**뼈대 고치기**(모두 `Skeleton` → `Skeleton`)

| 노드 | 계산 |
|---|---|
| Gravity | 마디마다 정한 방향(중력)이나 밝은 쪽(굴광성)으로 `gravity / 10 × (1 − 굵기를 0–1로 맞춘 값) × 각도 보정`만큼 돌린다. 앞 마디의 회전이 뒤로 쌓이고 자식 가지가 이어받는다. 굴광성에는 `growth`가 있어야 한다 |
| Slope | 뿌리에서 가까울수록 비탈 쪽으로 기울이고 끝은 선 채로 둔다. 세기는 `(1 − 뿌리까지의 거리 ÷ 키)^bendStrength`다. 회전의 중심은 원점이나 줄기 밑동이다 |
| Scale | 밑동을 중심으로 자리, 길이, 굵기에 `scale`을 곱한다 |
| Carve | 기준(뿌리부터의 길이, 밑동부터, 높이, 굵기)으로 잰 값을 0–1로 맞추고 `1 − carve`를 넘는 끝쪽을 자른다. 마지막 점은 자르는 자리로 옮기고 남은 점의 굵기를 줄인다. 밑동부터는 줄기의 아래를 자르고 남은 것을 내린다 |
| Remove Branches | 가지마다 값(길이, 굵기, 빛, 나이, 세대)을 구해 `threshold`보다 작은 것을 그 아래 가지와 함께 뺀다. 길이와 굵기는 그 식물에서 가장 큰 가지에 대한 비율이다 |
| Rotate Branches | 가지를 부모의 끝눈 방향을 축으로 돌린다. 세대 범위, 식물과 가지를 따라 걸리는 곡선 둘, 번갈아 뒤집기, 무작위 |
| Simplify | 갈라지는 점과 끝 점 사이를 Douglas-Peucker로 줄인다. 1이면 사이의 점이 모두 없어진다 |
| Recompute Point Scale | 굵기를 다시 정한다: 밑동 굵기를 정함, 가장 굵은 값을 밑동으로 삼음, 지금 굵기를 부드럽게 이음. 이름은 UE의 것을 두되 화면에는 `Recompute Radius`로 쓴다 |

계산은 UE의 것과 같고 아래만 다르다.

| UE | Rocks | 까닭 |
|---|---|---|
| Gravity: 중력과 반대로 선 마디에서 섞은 방향이 0이면 NaN | 그 마디는 돌리지 않는다 | 결함 |
| Gravity: `angleCorrection` 1이면 휘지 않는다는 도움말. 실제로는 각도에 따라 덜 휠 뿐이다 | 계산은 같고 도움말을 고친다 | 틀린 설명 |
| Carve: 밑동부터 자르면 자른 자리를 월드 높이 0으로 내린다 | 원래 밑동의 높이로 내린다 | 비탈에 놓인 식물이 땅에서 떨어진다 |
| Carve: 마지막 점의 `lengthFromSeed`에 `lengthFromRoot`를 넣는다 | 자기 값을 섞어 넣는다 | 결함 |
| Carve: 밑동의 굵기가 0이면 0으로 나눈다 | 굵기를 그대로 둔다 | 결함 |
| Rotate Branches: `numGenerations`가 1이면 두 세대를 돌린다 | 한 세대만 돌린다 | 도움말과 어긋난 결함 |
| Simplify: 에틸렌을 남은 점의 차례에 맞춰 다시 섞는다 | 남은 점의 값을 그대로 둔다 | 점이 그 자리에 그대로 있다 |
| Remove Branches: 나이는 "늙은 가지를 뺀다"는 도움말. 실제로는 어린 가지를 뺀다 | 계산은 같고 도움말을 고친다 | 틀린 설명 |

Rotate Branches의 난수는 UE `FRandomStream`과 같은 수열(`render::LcgFractionStream`)을 가지를 도는 차례로 쓴다.

## 15.5 계산

문서는 소유 스레드에서만 읽고 계산은 worker에서 한다. 그래서 둘로 나눈다.

1. `PlantGraphPlan::Build`(소유 스레드): 접은 노드를 펴고, 고른 노드에 이어진 노드만 모아 차례를 정하고, 속성 Record를 struct로 읽는다. 문서의 문제(모르는 노드, 돌고 도는 연결, 빠진 입력, 읽을 수 없는 속성)는 여기서 노드와 함께 알린다.
2. `PlantGraphRunner::Run`(아무 스레드): 계획을 차례로 계산한다. 노드마다 `CancelToken`을 본다. 결과는 바뀌지 않는 값(`PlantValue`)이고 여러 노드가 나눠 쓴다.

**캐시.** 노드의 지문은 종류, 종류의 계산 판, 속성 바이트, 입력의 지문을 BLAKE3로 모은 것이다. 지문이 같으면 앞의 결과를 쓴다. 그래서 끝의 노드만 바꾸면 그 노드만 돈다. 바이트 상한(256 MB)을 넘으면 가장 오래 쓰지 않은 것부터 버린다. 캐시는 메모리에만 있다.

**결정성.** 같은 문서는 같은 결과를 낸다. 시각, 스레드 수, 메모리 주소를 쓰지 않는다.

**검사.** 출력마다 PS1–PS6을 본다. 어기면 그 노드의 내부 오류로 알리고 뒤로 넘기지 않는다. 점 2만 개에서 1 ms 안쪽을 예상하지만 재지 않았다. FL8에서 재고 비싸면 Development 빌드에서만 한다.

**문제 알림.** `PlantGraphProblem`은 노드, 종류, 영어 문구다. 오류는 계산을 멈추고 경고는 쌓는다.

## 15.6 시험

| 자리 | 볼 것 |
|---|---|
| 뼈대 | 규칙마다 어긴 뼈대 하나씩, 자식 차례, 마디 5만 개 줄기, 점을 빼면 그 아래 가지도 빠짐, 식물 둘 가운데 하나만 바뀜 |
| 고치기 | 노드마다 손계산, 세기 0이면 그대로(바이트까지), 마디 길이가 지켜짐(Gravity, Slope, Rotate Branches), 붙은 점이 부모와 함께 움직임, 점 하나짜리 줄기, 굵기가 모두 같은 뼈대, 빈 뼈대, `growth`가 없는 뼈대 |
| 결함 고침 | 15.4절 표의 줄마다 UE라면 틀리는 입력 |
| 씨앗 | 하나, 여럿의 기울기, 같은 seed는 같은 자리, 놓을 수 없는 간격의 경고 |
| 계산기 | 바뀐 노드만 다시 계산(부른 수로 셈), 접은 노드, 순환과 빠진 입력의 문제 노드, 취소, 캐시 상한, 스레드를 바꿔도 같은 결과 |
| 에셋 | 저장 왕복, 쿠킹한 에셋에 문서가 없음, 플러그인을 끈 프로젝트의 알림 |
