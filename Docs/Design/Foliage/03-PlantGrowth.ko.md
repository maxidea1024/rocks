# 3. 식물 그래프: 자료와 성장

[목차](README.ko.md)

## 3.1 에셋과 계산하는 때

`PlantGraph`는 노드 그래프 문서를 가진 에셋이다. 결과는 보통의 메시 에셋으로 내보낸다. 그래프는 게임에 실리지 않고, 쿠킹도 그래프를 계산하지 않는다. [텍스처 그래프](../TextureGraph.ko.md)의 TGD1과 같은 방식이다.

- 도메인 이름은 `Plant`다. 화면, 되돌리기, 복사, 접기는 NodeGraph와 GraphView의 것을 쓴다.
- 노드는 worker에서 계산한다. 노드의 결과는 입력과 설정의 해시로 기억해, 잎만 바꾸면 성장을 다시 하지 않는다.
- 미리보기를 노드에 고정할 수 있다(UE의 Ctrl+L). 다른 노드를 골라 값을 바꾸면서 마지막 결과를 볼 때 쓴다.
- `PlantGraphInstance`는 그래프를 가리키고, 밖으로 낸 값만 바꾼다. 같은 참나무 그래프로 변형 열 그루를 만들 때 쓴다.
- 하위 그래프(Subgraph) 노드를 넣는다.

## 3.2 뼈대 자료

노드 사이를 흐르는 것은 `PlantSkeleton`이다. 나무를 점과 가지로 나타낸다.

| 표 | 한 줄 | 주요 열 |
|---|---|---|
| 점(Points) | 눈(bud) 하나 | 자리, 굵기, 뿌리부터의 길이, 씨앗부터의 길이, 기울기 다섯(바깥, 줄기, 땅, 굵기, 식물), 받은 빛, 분열 조직, 호르몬, 방향 여섯, 상태, 발달 |
| 가지(Branches) | 가지 하나 | 점 목록, 부모, 자식, 가지 번호, 시작한 눈, 식물 번호, 세대, 바람 묶음, 머티리얼 |
| 잎(Foliage) | 붙일 메시 하나 | 메시 번호, 가지, 자리, 위쪽과 법선, 크기, 뿌리부터의 길이, 본 |
| 본(Bones) | 본 하나 | 이름, 부모, 자세, 점, 가지 |
| 그 밖 | — | 잎 메시 이름, 줄기 단면, 정점마다의 점 번호, 전체 값 |

UE는 이 표를 이름으로 찾는 배열 모음(`FManagedArrayCollection`)에 담고, 성장하는 동안에는 눈마다 UObject 하나를 만든다(`NewObject<UPVGrowerPoint>`). Rocks는 둘 다 따르지 않는다(FLD6).

- 열을 필드로 가진 구조체다. 이름을 잘못 적거나 형식이 다르면 컴파일이 안 된다.
- 성장도 같은 배열에서 한다. 눈이 수만 개여도 객체를 만들지 않는다.
- 노드가 요구하는 열이 비었으면 그 노드에 오류를 보인다. 예: 성장 자료 없이 만든 뼈대에 "호르몬으로 잎 배치"를 이으면 까닭을 적는다.

**단위.** 성장 설정은 UE와 같이 미터다(`PlantTargetLength` 5.0 m, `SegmentLength` 0.25 m, `IncrementalRadius` 0.0033 m). UE는 성장이 끝날 때 100을 곱해 cm로 바꾼다(`ConvertPointsToCentimeters`). Rocks도 성장 안에서는 미터로 계산하고 노드의 출력은 cm다. 식에 든 상수가 미터를 전제하므로 안에서 바꾸면 모양이 달라진다. 미터인 설정은 화면에 단위 `m`를 보인다.

**좌표.** 위는 +Z다. 회전과 행렬의 규칙은 엔진과 같다.

## 3.3 노드

UE 5.8의 노드 가운데 폐기된 둘과 개발용 넷을 뺀 전부다.

| 묶음 | 노드 | 하는 일 |
|---|---|---|
| 씨앗 | Seed Generator, Point Scatter | 자랄 자리와 방향을 만든다 |
| 성장 | Grower | 3.4절 |
| 성장 설정 | Growth, Phyllotaxy, Bifurcation, Auxin, Phototropism, Directional, Gravity, Foliage, Age Senescence, Light Senescence | Grower에 잇는 값 묶음. 줄기, 가지, 세대마다 다르게 줄 수 있다. 잇지 않으면 Grower 안의 값을 쓴다 |
| 읽기 | Growth Data Loader, Extract from Mesh, Extract from Image | 저장한 성장, 정적 메시, 흑백 그림에서 뼈대를 얻는다 |
| 뼈대 고치기 | Gravity, Slope, Scale, Carve, Remove Branches, Rotate Branches, Simplify, Recompute Point Scale, Manual Edit, Object Interaction | 휘기, 비탈에 맞추기, 자르기, 솎기. 마지막 둘은 아래에 적는다 |
| 접붙이기 | Graft Palette, Graft Distributor | 미리 키운 작은 나무를 가지로 붙인다 |
| 메시 | Mesh Builder와 설정 여섯(Mesh Detail, Profile Detail, Branch Radius, Displacement, Skeleton Shaping, Material Detail), Plant Profile Loader, Trunk Texture Setup | 4.1절 |
| 잎 | Foliage Palette, Foliage Distributor와 분포 설정 넷(Parametric, Hormone Based, Vector, Condition) | 4.2절 |
| 끝 | Bone Reduction, Export, Save Grower Preset | 4.3절, 4.4절 |
| 구조 | Subgraph | 3.1절 |

계산이 이름만으로 드러나지 않는 노드:

- **Manual Edit**: 눈 번호마다 저장한 이동을 더하고, 눈의 방향을 마디와 함께 돌리고, 길이를 다시 잰다. 점을 지우면 그 점의 자식 가지도 지운다.
- **Object Interaction**: 가지 마디로 장애물의 삼각형에 광선을 쏜다. 피하기는 다음 점을 면을 따라 밀고 뒤쪽을 부드럽게 잇는다. 자르기는 만난 자리에서 안이나 바깥을 잘라 낸다.
- **Extract from Mesh**: 고른 머티리얼의 면 안쪽으로 광선을 쏘아 중심과 굵기를 얻고, 선으로 모아 뿌리와 끝을 찾은 뒤 가지로 잇는다.
- **Extract from Image**: 문턱값으로 그림의 윤곽을 따고 삼각형으로 나눠, 사람이 정한 뿌리에서 끝까지 안쪽 점을 따라 가지를 만든다. 굵기는 윤곽까지의 거리다.

Grower는 앞 Grower의 결과를 받아 이어 키울 수 있다.

## 3.4 성장

Grower는 정해진 횟수(`growthCycles`)만큼 한 해씩 키운다. 한 해의 차례는 `FPVGrower::ExecuteGrowthCycle`과 `CreateSprout`를 그대로 따른다.

1. **나이.** 모든 눈의 나이와 가지 나이를 하나 올린다.
2. **빛.** 눈마다 여러 방향으로 광선을 쏘아 가지, 잎, 장애물에 얼마나 가리는지 잰다. 잎은 **앞 해가 끝날 때의 잎**이다.
3. **쇠퇴.** 늙은 가지는 가늘어지거나 죽고, 빛을 못 받는 가지는 떨어진다. 가지가 버티는 문턱은 `한 해 굵기 × (1 − retentionRadius)`다. 값이 클수록 잘 버틴다. UE의 도움말은 반대로 적혀 있으므로 문구를 옮기지 않는다.
4. **고르기와 늘이기.** 자랄 눈을 고르고 늘어날 길이를 정한다.
5. **끝눈, 곁눈.** 끝눈(apical)은 줄기를 늘이고, 갈라지기(bifurcation)는 끝을 둘 이상으로 나눈다. 곁눈(axillary)은 잎차례가 정한 각도로 새 가지를 낸다.
   - 옥신이 곁눈을 누른다. `apicalDominance`가 크면 곧은 줄기 하나가 되고 작으면 덤불이 된다.
   - 굴광성(phototropism)은 빛 쪽으로, `Directional`은 정한 쪽으로 방향을 튼다.
   - 우선순위 곡선이 나무 높이와 가지 길이에 따라 자라는 양을 줄인다.
6. **굵기.** 새로 자란 눈에서 뿌리까지 길을 따라 굵기를 더하고 호르몬을 고친다.
7. **무게.** 다빈치 규칙으로 무게를 구해 끝에서 뿌리로 더하고, 휘고, 너무 무거우면 부러진다. 땅에 닿으면 없애거나(2세대부터), 꺾거나, 그냥 둔다. 굵기가 먼저라 그 해에 굵어진 가지는 덜 휜다.
8. **잎.** 살아남은 가지에 잎 자리를 만들어 다음 해의 빛 계산에 쓴다.

**잎차례.** Alternate, Opposite, Decussate, Whorled, Spiral과 각도(180, 120, 144, 135도)는 UE와 같다. 기본은 Spiral, 135도, 잎겨드랑이각 35도다.

## 3.5 난수

UE는 난수를 둘 쓴다. 싹 고르기, 늘이기, 끝눈과 곁눈의 방향, 빛 쇠퇴에는 `FRandomStream`도 쓰고, 다른 자리에서는 값이 필요할 때마다 seed로 `std::mt19937`을 만들어 첫 출력의 위 24비트를 쓴다(`FPVGrower::RandomValue`). 자리마다 UE와 같은 것을 쓴다. 뒤의 것은 같은 값을 내는 함수로 만든다(FLD7). 순서가 없는 함수라 여러 스레드에서 불러도 결과가 같다. 첫 출력에는 상태 624칸 가운데 0, 1, 397번만 필요하므로 398칸만 채우면 된다. C++ 표준의 `std::mt19937`과 값을 대조해 시험한다.

UE와 같은 값을 쓰면 같은 설정의 결과를 UE와 나란히 놓고 비교할 수 있다. 모든 자리의 비트가 같을 것을 목표로 하지는 않는다. 빛 계산이 다르기 때문이다(3.6절).

## 3.6 빛 계산

UE는 compute 셰이더로 광선을 쏘고 GPU가 끝날 때까지 기다린다(`FPVLightDetection::ExecuteLightDetection`). Rocks는 CPU에서 계산한다(FLD8).

- 창도 GPU도 없는 도구, 명령줄 내보내기, 시험에서 같은 결과가 나온다. UE 셰이더는 GPU마다 결과가 같도록 식을 고정해 두었으므로, 드라이버 차이가 까닭은 아니다.
- 가지는 원기둥, 잎과 장애물은 삼각형으로 두고 BVH를 만들어 worker에 나눠 쏜다.
- 정해진 방향 64개, 반사 최대 세 번이다(`PVLightDetection.cpp`). 가지는 UE의 원기둥과 같은 모양으로 맞힌다. 세기 식은 FL8에서 UE 셰이더를 읽어 옮긴다.

위험은 속도다. 해마다 눈의 수 × 광선 수만큼 쏜다. FL8에서 눈 2만 개를 30해 키우는 시간을 재고, 편집하기에 너무 느리면 광선을 줄인 미리보기를 둔다. GPU로 돌아가는 것은 그 뒤에 정한다.
