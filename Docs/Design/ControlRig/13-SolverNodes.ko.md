# 13. 풀이 노드: 구속과 IK

CTR7이 만드는 노드 가운데 요소를 다른 요소나 목표에 맞추는 것이다. 사슬의 모양과 움직임, 시간에 따라 바뀌는 값은 [14장](14-MotionNodes.ko.md)이 정한다. 여기서 따로 정하지 않은 것(요소 핀, 가중, 실패, 일의 셈)은 9.2절과 같다.

## 13.1 나누는 차례

| 단계 | 내용 |
|---|---|
| CTR7a | 요소 수만큼의 기억(13.2절), 방향의 기준과 사슬(13.3절), 구속과 Aim(13.4, 13.5절) |
| CTR7b | `IkRig`의 두 마디 풀이와 사슬 풀이, 그것을 쓰는 노드(13.6, 13.7절) |
| CTR7c | 전신 IK(13.8절) |
| CTR7d | 사슬의 모양(14.1절) |
| CTR7e | 사슬의 움직임(14.2절) |
| CTR7f | 시간에 따라 바뀌는 값(14.3절) |
| CTR7g | 가까움으로 섞기(14.4절) |
| CTR7h | 스플라인 노드([15장](15-SplineNodes.ko.md)). `ControlRigSpline`의 노드 가운데 낡지 않은 것. 스플라인은 표본의 배열이다(CTRD46) |

단계마다 노드와 시험을 함께 넣는다.

## 13.2 요소 수만큼의 기억

지금의 상태(`State<T>`)는 크기가 노드마다 정해져 있다. 진자, 스프링, 지난 값의 기록은 요소나 표본의 수만큼 기억해야 한다.

```cpp
// RigNodeContext. 프레임을 넘어 이어지는 배열이다. State<T>에 딸린다: 반복의 차례마다 따로 있고, 상태가 처음부터 시작하면
// 이것도 0이다. count나 owner가 앞과 다르면 상태와 배열을 모두 0으로 채우고 isNew가 참이다. owner는 누구의 기억인지다(요소
// 키들의 해시). 한 노드가 한 번 도는 동안 한 번만, State<T>를 고치기 전에 부른다. 실패하면 오류를 알리고 비어 있다.
template <typename T>
Span<T> History(usize count, uint64 owner, bool& isNew) noexcept;
```

- **요소가 바뀌면 처음부터다.** 수만 같고 다른 사슬이 앞 사슬의 속도를 이어받지 않게 한다. 배열만 지우면 `State<T>`에 적어 둔 시간과 쓸 자리가 남으므로 둘을 함께 지운다.
- **0개를 기억하는 것은 이어지지 않는다.** 그때마다 상태도 처음부터다. 요소를 모두 뺐다가 다시 넣으면 새로 시작한다.
- **자리.** 실행기가 노드와 차례마다 블록 하나를 갖는다. 차례마다 수가 다를 수 있어 한 덩어리로 잇지 않는다. 바이트로 옮길 수 있는 타입만 담고, 인스턴스를 베낄 때(CTRD30) 함께 베낀다. 늘어날 때만 할당한다.
- **한도.** 한 노드의 모든 차례를 더해 16MB, 한 인스턴스에서 64MB다. 넘으면 `LimitExceeded`다. 묻는 평가마다 베끼는 양이기도 하다.
- 노드의 상태 종류(`stateUse`)를 따른다. `Cache`인 노드에서는 메모리가 모자라거나 한도를 넘어도 오류가 아니고 비어 있다. 노드는 기억 없이 계산한다.

**임시 배열 여럿.** `Scratch<T>`는 한 노드에 하나다. 지금의 `SplitScratch`는 둘로만 나눈다. 전신 IK와 `Multi FABRIK`은 넷 이상이 필요하므로, 한 번 빌린 바이트를 정렬을 맞춰 몇으로든 나누게 넓힌다.

## 13.3 함께 쓰는 핀

**짝이 되는 배열.** UE는 `(요소, 가중)` struct의 배열을 핀으로 쓴다. Rocks의 값에는 struct가 없으므로 `Parents[]`와 `Weights[]`처럼 나란한 배열을 쓴다(CTRD41).

- **값의 배열**(`Targets[]`, `Values[]`, `Rotations[]`)은 수가 같아야 한다. 다르면 비어 있을 때도 `InvalidValue`이고 아무것도 쓰지 않는다. 앞 노드가 실패해서 비어 온 목표를 원점으로 읽지 않는다(CTRD24).
- **정도의 배열**(`Weights[]`, `Ratios[]`, `Turn Limits[]`)만 비워 둘 수 있다. 비면 모두 기본값이다. 비어 있지 않은데 수가 다르면 `InvalidValue`다.
- 요소의 배열과 값의 배열이 모두 비면 할 일이 없다. 오류가 아니다.

**방향의 기준.** 목표를 받는 핀은 속성 둘로 뜻을 고른다(CTRD43). 한 노드에 둘 이상 있을 수 있으므로 이름 앞에 무엇의 기준인지를 붙인다(`Target Kind`, `Up In Space`, `Pole Space`).

| 속성 | 값 | 핀 |
|---|---|---|
| `… Kind` | `Position`, `Direction` | `Vec3` 하나 |
| `… In Space`(기본 거짓) | 참이면 | `… Space` 요소가 더 생긴다. 핀의 값은 그 요소의 회전과 자리로 옮긴다. 크기는 쓰지 않는다(UE와 같다) |

UE는 `Space`가 빈 이름이면 원점으로 읽는다. 여기서 빈 이름은 없는 요소다. 컨트롤 하나를 겨누려면 `In Space`를 켜고 값을 0으로 둔다.

**사슬.** `Items[]`는 뿌리에서 끝의 차례다. `Get Chain`(9.7절)이 준다.

- 틀린 항목만 빼는 9.2절과 달리 **사슬 전체를 쓰지 않는다.** 하나를 빼면 다른 모양의 사슬이 된다. 없는 요소는 `MissingElement`, 같은 요소가 두 번 있거나 뒤의 것이 앞의 것의 조상이면 `InvalidValue`다.
- 이웃한 둘이 실제 부모와 자식이 아니어도 된다. 자리와 길이는 지금 global에서 재고, 쓰기는 CTRD23을 따른다.
- `FABRIK`, `CCDIK`, `Twist Bones`, `Fit Chain On Curve`, `Slide Chain`, `Chain Info`, `Chain Pendulum`, `Spring IK`와 15.2절의 세 노드의 `Items[]`가 사슬이다. 나머지는 요소의 목록이라 9.2절대로 틀린 것만 뺀다.

**사슬의 가중(CTRD40).** 1보다 작으면 항목마다 다음을 섞고 처음부터 다시 잇는다.

1. 첫 항목의 자리는 직선으로 섞는다.
2. 회전은 짧은 쪽으로 slerp한다.
3. 앞 항목의 회전 기준으로 본 이 항목까지의 벡터를 앞과 푼 뒤에서 구해, 방향은 짧은 회전으로, 길이는 직선으로 섞는다. 앞 항목의 섞은 회전에 붙인다.

방향까지 섞어야 한다. 관절이 `Primary Axis` 위에 있지 않은 사슬은, 푼 벡터를 그대로 붙이면 가중이 0에 가까워도 관절이 옮겨 간다. 끝의 크기도 직선으로 섞는다. 자리를 직선으로만 섞는 UE의 `FABRIK`과 `CCDIK`는 중간 가중에서 팔이 짧아진다. `Set End`처럼 끝을 목표에 놓는 일은 푼 결과의 일부이고 섞기 전에 한다. 갈라지는 사슬과 전신 IK는 뿌리에서부터 나무를 따라 같은 일을 한다.

**디버그.** UE의 노드마다 있는 디버그 설정은 두지 않는다. 선은 디버그 노드(9.11절)로 그린다. 풀이가 안에서 정한 것(극의 자리)만 그 노드의 출력으로 준다.

## 13.4 구속

| 노드 | 하는 일 |
|---|---|
| `Parent Constraint` | 자리, 회전, 크기를 함께 따른다 |
| `Position Constraint`, `Rotation Constraint`, `Scale Constraint` | 하나만 따른다 |
| `Constrained Transform` | 값 노드. `Input`이 처음 자리일 때 `Parent Constraint`가 줄 global. 요소에 쓰지 않는다(UE `Parent Constraint Math`) |

핀은 `Child`, `Parents[]`, `Weights[]`, `Weight`, `Move Children`이다. 속성은 `Keeps Offset`(기본 참), 축마다의 켜기(기본 모두 참), `Rotation Mix`(`Average` 기본, `Shortest`), `Rotation Order`(축을 끌 때의 각도 차례, 기본 `XZY`)다.

1. 없는 부모는 알리고 뺀다. 자식에 기대는 부모(자식의 자손)는 `ParentCycle`로 알리고 뺀다. 결과를 다시 읽어 프레임마다 쌓인다.
2. 부모마다의 가중을 0에서 자르고 합이 1이 되게 나눈 뒤, 1e-4보다 작은 것을 빼고 다시 나눈다. 남은 것이 없으면 아무것도 하지 않는다.
3. **부모마다 갈 곳을 먼저 정한다.** 부모의 값을 자식의 부모 기준으로 바꾼다. `Keeps Offset`이면 `Initial`에서 같은 기준으로 잰 간격을 거기에 더한다.
   - `Parent Constraint`: 부모에서 본 자식의 상대 변환을 지금 부모에 붙인다.
   - `Position`은 뺄셈, `Rotation`은 `부모⁻¹ × 자식`, `Scale`은 나눗셈이다.
4. **그다음에 섞는다.** 자리는 가중 평균이다. 크기는 `Parent Constraint`에서 가중 평균, `Scale Constraint`에서 가중 거듭제곱의 곱이다(UE와 같다). 회전의 `Average`는 지금까지의 합과 같은 쪽으로 부호를 맞춘 성분의 합을 정규화한 것이다(UE와 같다). `Shortest`는 하나씩 slerp로 더한다.
5. 끈 축은 지금 값을 둔다. 회전은 `Rotation Order`의 각도로 나누며, 같은 회전인 각도 둘 가운데 지금 각도에 가까운 쪽을 고른 뒤 축을 끈다.
6. `Weight`로 지금 local에서 섞어 쓴다. 자식이 컨트롤이면 오프셋을 뺀 local로 쓴다.

- `Constrained Transform`은 따를 부모가 하나도 없거나 실패하면 `Input`을 그대로 낸다. 뒤의 노드가 원점으로 튀지 않게 한다.
- 가중은 가장 큰 것으로 먼저 나눈 뒤 더한다. 큰 수를 준 가중이 넘쳐 0이 되지 않게 한다.
- 축을 끌 때의 각도는 지금 회전에서 읽는다. 가운데 각도가 꼭 90°면 나머지 두 축이 겹쳐, 끈 축의 각도를 되찾지 못한다. 그런 자세를 지나는 rig는 `Rotation Order`를 바꾼다.

UE와 다른 것:

- **간격을 부모마다 더한 뒤 섞는다.** UE의 `Rotation Constraint`는 섞은 뒤에 더한다. 좌우가 뒤집힌 두 본(180° 차이)을 반씩 따르면, 한쪽이 1°만 돌아도 섞은 값의 부호가 뒤집혀 자식이 179.5° 돈다. 부모마다 더하면 0.5°다.
- `Shortest`에서 부모마다의 slerp 비율은 `지금 가중 / 지금까지의 합`이다. UE는 자리에는 이것을, 회전에는 `지금 가중`만 써서 가중이 같은 부모 셋이 고르게 섞이지 않는다.
- 각도 둘 가운데 고르는 일을 모든 구속에서 한다. UE는 `Aim Constraint`에서만 한다. 하지 않으면 축 하나를 끄는 순간 팔이 180° 돌 수 있다.
- 음수인 크기는 부호를 첫 부모에서 가져오고 절댓값을 섞는다. UE의 `Scale Constraint`는 부모가 둘 이상일 때 음수의 거듭제곱이라 NaN이다. 거듭제곱에서는 1e-4보다 작은 크기를 1e-4로 본다(UE와 같다). 가중이 작은 0 하나가 결과를 0으로 만들지 않는다.
- `Scale Constraint`가 간격을 지킬 때는 부모마다 커진 배율을 섞고 자식의 처음 크기를 한 번 곱한다. 자식의 크기까지 거듭제곱하지 않는다.
- `Shortest`의 값은 UE와 견주지 않는다. 위의 비율을 고쳐서 부모가 셋 이상이면 다르다.
- 간격을 잴 때 부모의 크기가 0인 축은 1로 보고, 지금 부모에 붙일 때도 그렇게 한다. 그래서 가만히 있으면 자식도 제자리다.

## 13.5 Aim

| 노드 | 핀 |
|---|---|
| `Aim` | `Item`, `Primary Axis`(1,0,0), `Target`, `Primary Weight` 1, `Secondary Axis`(0,0,1), `Up`, `Secondary Weight` 1, `Weight`, `Move Children`. `Target`과 `Up`은 13.3절의 기준을 따로 갖는다. `Target Kind`의 기본은 `Position`이다. `Up`의 기본은 `Direction` (0,0,1)이다(UE의 기본은 자리 (1,0,0)이다) |
| `Aim Transform` | 값 노드. `Item` 대신 `Value` → `Result`(UE `Aim Math`) |
| `Aim Constraint` | 13.4절의 핀과 `Aim Axis`(1,0,0), `Up Axis`(0,0,1), `Up` |

1. 첫째 축을 목표 쪽으로 돌린다. 가장 짧은 회전에 가중을 곱한 각만큼 돈다. 정반대면 둘째 축을 축으로 돈다.
2. 둘째 축을 위쪽에 맞춘다. 첫째 축에 수직인 면에서만 돈다. 정반대면 첫째 축을 축으로 돈다.
3. `Aim`과 `Aim Transform`의 `Weight`는 겨눈 회전을 지금 회전과 slerp로 섞는다(9.2절). `Primary Weight`와 `Secondary Weight`는 1과 2에서 도는 각에 곱한다.

- 첫째 축이 0이거나 어느 축이 유한하지 않으면 저작 실수이므로 `InvalidValue`이고 아무것도 쓰지 않는다. 둘째 축이 0이면 2를 건너뛴다. 굴리지 않겠다는 뜻이고 UE도 그렇다. `Two Bone IK`와 `Spring IK`의 둘째 축도 같다.
- `Aim Transform`은 실패하면 `Value`를 그대로 낸다.
- 목표가 요소의 자리와 1e-4보다 가까우면 1을 건너뛴다. 위쪽이 첫째 축과 나란해(수직 성분이 1e-4보다 작다) 굴릴 곳을 알 수 없으면 2를 건너뛴다. 둘 다 오류가 아니다. 겨누는 컨트롤이 머리를 지나가는 프레임마다 로그가 쌓이지 않게 한다. 목표가 머리 위를 지나갈 때 굴림이 뒤집히는 것은 위쪽을 하나로 정한 데서 오는 것이라 막지 않는다.
- UE는 방향 둘을 직선으로 섞고 정규화해서, 정반대를 반만 겨누면 방향이 0이 된다. 각으로 돌리면 언제나 방향이 있다. 정반대 근처에서 어느 쪽으로 도는지가 바뀌는 것은 같다.
- `Aim Constraint`는 부모들의 자리를 섞어 목표로 삼는다. 간격은 `Initial`에서 같은 계산을 한 회전과 자식의 차이다. 겨누기는 간격을 뺀 회전에서 시작한다. 그래야 매 프레임 지금 회전에서 시작해도 굴림이 쌓이지 않는다. 간격을 잴 때 `Weight`는 1로 계산한다. UE는 겨눌 때 `Weight`를 곱하고 마지막에 또 섞어서 가중이 두 번 걸린다. 위쪽의 종류도 UE는 간격을 잴 때 정하기 전에 읽어 늘 자리로 다룬다. 둘 다 고친다.
- `Up`의 값은 `Initial`에서도 지금 것이다. `Up In Space`가 거짓이고 `Keeps Offset`이 참이면 `Up`을 바꿔도 간격과 상쇄된다. 굴리려면 `Up In Space`를 켜고 그 요소를 움직이거나 `Keeps Offset`을 끈다. 도움말에 적는다.

## 13.6 두 마디

`IkRig`에 공개 함수로 둔다. `LimbIk`에 있던 관절 셋의 식을 안쪽 함수(`TwoBoneMath`)로 꺼내 둘이 함께 쓴다. 둘은 서로 부르지 않는다. `LimbIk`의 결과는 무작위 20만 번에서 꺼내기 전과 비트까지 같았다.

```cpp
namespace rocks {

// 두 마디 팔다리의 풀이다. 자리만 다룬다. 할당하지 않는다.
struct TwoBoneIkInput {
    Vec3d root;
    Vec3d joint;
    Vec3d end;
    Vec3d goal;
    // 관절이 굽을 쪽이다. root에서 본 방향이고 길이는 상관없다. 0이거나 뿌리와 목표의 선과 나란하면 joint가 있던 쪽을 쓴다.
    Vec3d bend;
    // joint도 그 선 위에 있을 때 굽을 쪽을 정한다.
    Quatd rootRotation;
    double upperLength = 0.0;
    double lowerLength = 0.0;
    bool allowsStretch = false;
    double stretchStart = 0.75;
    double maximumStretch = 1.25;
};

struct TwoBoneIkResult {
    Vec3d joint;
    Vec3d end;
    // root에서 end로 가는 방향이다(단위). 둘이 겹쳐 있어도 있다.
    Vec3d direction;
    // 굽은 쪽의 방향이다(단위, direction에 수직). 다 펴도 있다.
    Vec3d bend;
    // 받은 joint가 root와 goal의 선 위에 있었다.
    bool isStraight = false;
};

// 두 본의 길이가 모두 0이면 거짓이다.
ROCKS_IKRIG_API bool SolveTwoBoneIk(const TwoBoneIkInput& input, TwoBoneIkResult& result) noexcept;

} // namespace rocks
```

- **굽는 쪽**은 `bend`, `joint`가 있던 쪽, `StraightLimbBend(선, rootRotation)`의 차례로 처음 쓸 수 있는 것이다. `joint`는 선에서 벗어난 거리가 0.01cm보다 작으면 쓸 수 없는 것으로 본다(`LimbIk`과 같다). `bend`는 방향이므로 길이를 1로 맞춘 뒤 선에 수직인 몫이 1e-4보다 작으면 쓸 수 없다.
- **목표가 뿌리에 있으면** 끝이 있던 쪽으로 접는다. UE는 X축으로 놓는다.
- **닿지 않으면** 끝은 팔에서 떨어지지 않고 가장 가까운 곳에 머문다. 너무 가까워 접을 수 없을 때도 그렇다. UE는 너무 가까우면 끝을 목표에 놓아 아래팔이 늘어난다.
- **늘이기.** `r = 거리 / (위 + 아래)`가 `stretchStart`를 넘으면 두 길이에 `1 + (maximumStretch − 1) × clamp((r − stretchStart) / (maximumStretch − stretchStart), 0, 1)`을 곱한다. `maximumStretch`가 1이나 `stretchStart`보다 크지 않으면 늘이지 않는다.

| 노드 | 핀 |
|---|---|
| `Two Bone IK` | `Upper`, `Lower`, `End`, `Target`(Transform), `Primary Axis`(1,0,0), `Secondary Axis`(0,1,0), `Secondary Axis Weight` 1, `Upper Length` 0, `Lower Length` 0, `Weight`, `Move Children`. 속성 `Pole Kind`(`Current` 기본, `Position`, `Direction`)가 `Current`가 아니면 `Pole`, `Pole In Space`까지 참이면 `Pole Space`, `Has End`(기본 참), `Allows Stretch`(거짓)가 참이면 `Stretch Start` 0.75, `Maximum Stretch` 1.25 |
| `Two Bone IK Positions` | 값 노드. `Root`, `Joint`, `End`, `Target`과 극과 길이 → `Solved Joint`, `Solved End` |
| `Two Bone IK Transforms` | 값 노드. `Upper`, `Lower`, `End`, `Target`과 축과 극과 길이 → `Solved Upper`, `Solved Lower`, `Solved End` |
| `Pole Position` | 값 노드. `Upper`, `Lower`, `End`, `Distance`(기본 1, 팔 길이의 배수), `Initial` → `Position`, `Is Straight` |

- **극의 기본은 `Current`다.** 지금 굽은 쪽을 지킨다. UE의 기본인 `Direction` (0,0,1)은 다리에서 발이 골반 아래를 지날 때마다 무릎이 앞뒤로 뒤집힌다.
- `Direction`은 위팔에서 본 방향이다. UE는 방향을 그대로 자리로 써서, 원점에서 먼 팔이 원점 쪽으로 굽는다.
- 값 노드의 출력 이름이 `Solved …`인 것은 한 노드에서 입력과 출력의 이름이 겹칠 수 없어서다. 풀지 못하면 받은 값을 그대로 낸다.
- 길이가 0이면 `Initial`에서 부모 기준으로 본 다음 요소까지의 벡터에 지금의 크기를 곱해 잰다. 크기가 고르면 UE의 값과 같다. 값 노드에는 `Initial`이 없으므로 0이면 받은 자리 사이의 거리다. `Has End`가 거짓이면 `Lower Length`가 있어야 하고, 없으면 `InvalidValue`다.
- 첫째 축은 다음 마디를, 둘째 축은 굽은 쪽을 본다. 둘째 축은 굽는 면 안에서 마디와 함께 돈다. 그래서 아래팔이 90도를 넘게 접혀도 뒤집히지 않는다. `End`는 푼 자리에 놓이고 `Target`의 회전과 크기를 갖는다.
- `Pole Position`은 관절에서 굽은 쪽으로 `Distance × 팔 길이`만큼 나간 자리다. `Distance`는 0에서 자른다. 다 펴서 굽은 쪽이 없으면 `Initial`의 굽은 쪽을 위팔의 회전으로 옮겨 쓰고 `Is Straight`가 참이다. 이것을 `Pole Kind` `Position`으로 되먹이고 지금의 길이로 풀면 **관절의 자리**가 그대로 나온다. 본의 굴림은 둘째 축이 새로 정하므로 되돌아오지 않는다.

## 13.7 긴 사슬

풀이는 `IkRig`에 둔다(CTRD39). `LimbIk`은 관절이 넷 이상이면 이미 FABRIK으로 푼다. 걸음 제한과 평균 당기기, 각도 제한을 끈 그 풀이가 이 노드의 것이므로, 임시 배열을 `Span`으로 받는 안쪽 함수로 꺼내 함께 쓴다. 관절이 셋이면 식으로 바로 푼다.

```cpp
struct ChainIkOptions { double precision = 1.0; int32 maxIterations = 10; };

// 관절의 자리만 푼다. 첫 관절은 움직이지 않는다. lengths[i]는 관절 i-1에서 i까지다(0번은 쓰지 않는다).
// startRotation은 곧은 사슬이 굽을 쪽을 정한다. work의 길이는 관절의 수다. 끝에서 목표까지 남은 거리를 돌려준다.
double SolveChainIk(Span<Vec3d> joints, Span<const double> lengths, const Vec3d& goal, const Quatd& startRotation, const ChainIkOptions& options, Span<Vec3d> work) noexcept;

// turned는 돈 각을 모두 더한 것이다(라디안).
struct CcdIkJoint { Vec3d position; Quatd rotation; double turned = 0.0; };
struct CcdIkOptions : ChainIkOptions { bool startsFromTail = true; double stepLimit = math::Pi<double> / 6.0; };

// 관절을 차례로 돌려 끝을 목표에 가져간다. turnLimits(라디안)는 비어 있어도 된다.
double SolveCcdIk(Span<CcdIkJoint> joints, const Vec3d& goal, const CcdIkOptions& options, Span<const double> turnLimits = {}) noexcept;

struct BranchIkGoal { uint32 joint; Vec3d position; };

// 갈라지는 사슬이다. parents[i]는 i보다 앞이고 0번이 뿌리다. BranchIkWork는 관절마다 쓰는 작업 메모리다.
double SolveBranchedIk(Span<Vec3d> joints, Span<const uint32> parents, Span<const double> lengths, Span<const BranchIkGoal> goals, const Quatd& rootRotation, const ChainIkOptions& options, Span<BranchIkWork> work) noexcept;

// from의 점들이 to로 갈 때 fromCenter에 있던 본이 도는 회전이다. 점이 하나면 가장 짧은 회전이다.
Quatd FitChildRotation(Span<const Vec3d> from, Span<const Vec3d> to, const Vec3d& fromCenter, const Vec3d& toCenter) noexcept;
```

| 노드 | 핀 |
|---|---|
| `FABRIK` | `Items[]`, `Target`(Transform), `Precision` 1, `Max Iterations` 10(1 이상. 위는 명령의 한도가 막는다), `Set End` 참, `Weight`, `Move Children` |
| `CCDIK` | `Items[]`, `Target`, `Precision` 1, `Max Iterations` 10, `Start From Tail` 참, `Step Limit` 30°, `Turn Limits[]`(도), `Limit Items[]`, `Set End` 참, `Weight`, `Move Children` |
| `Multi FABRIK` | `Root`, `Ends[]`, `Targets[]`(Vec3), `Precision` 1, `Max Iterations` 4, `Weight`, `Move Children` |

- 요소가 둘보다 적으면 비어 있어도 `InvalidValue`다. 푸는 일의 양을 `Spend`한다. `FABRIK`과 `Multi FABRIK`은 요소 수와 되풀이하는 수의 곱, `CCDIK`는 `n(n + 1) / 2`와 되풀이하는 수의 곱이다.
- **회전.** 요소마다 앞의 마디 방향에서 푼 마디 방향으로 가장 짧게 돈다. 첫 요소도 돈다. 자리만 그대로다. UE의 `CCDIK`는 첫 요소의 부모까지 사슬에 넣고 쓴다. 여기서는 받은 요소만 고친다.
- **겹친 관절.** 길이가 1e-4보다 짧은 마디는 앞 관절에 붙어 간다. UE는 길이로 나눠 NaN이 된다.
- **한 줄로 선 사슬.** 곧은 사슬은 FABRIK도 CCDIK도 줄 밖으로 나가지 못한다. 목표가 닿는 거리 안이고 사슬이 거의 곧으면, 목표가 그 선 위에 있는지와 상관없이 `IkChainBend`로 조금 굽히고 시작한다. 얼마나 곧은지는 목표의 선이 아니라 사슬의 선에서 재고, 굽히는 크기는 사슬 길이의 1%까지다. 그래서 목표가 선을 지나가도 모양이 튀지 않는다. 끝 쪽 마디가 더 많이 접히는 모양은 UE의 FABRIK과 같다.
- **닿지 않는 목표**에 `FABRIK`은 곧게 편다. 닿는 거리의 바로 밖에서 갑자기 펴면 가운데 관절이 몇 cm 튄다. 그래서 `Precision`만큼의 띠를 지나는 동안 되풀이한 모양에서 곧은 모양으로 이어지게 편다. `CCDIK`와 `Multi FABRIK`은 따로 펴지 않는다. 되풀이가 이끄는 만큼 펴지고, `CCDIK`에서 `Turn Limits`가 있으면 한도까지다.
- **정밀도는 약속이 아니다.** 되풀이하는 수 안에서 가까이 간다. 거의 다 편 사슬과 관절이 많은 `CCDIK`는 기본 10번으로 1cm에 들지 못할 수 있다. 도움말에 적는다.
- `Set End`가 참이면 끝 요소를 `Target`에 그대로 놓는다. 닿지 않으면 끝이 떨어진다(UE의 기본과 같다). 거짓이면 푼 자리에 두고 회전은 앞의 것이다. UE의 `CCDIK`는 늘 놓는다.
- `CCDIK`의 `Limit Items`가 비면 `Turn Limits`는 비었거나 사슬과 길이가 같다. `Limit Items`를 적으면 `Turn Limits`는 그 요소들의 한도이고 길이가 같아야 한다. 적지 않은 관절의 한도는 `Step Limit`이다. 사슬에 없는 요소의 한도는 쓰지 않고, 같은 요소가 여럿이면 뒤의 것이다.
- `CCDIK`의 `Step Limit`은 한 번에 도는 각이다. `Turn Limits`는 돈 각을 모두 더한 것의 한도이고 되돌아간 것도 더한다. UE는 값 하나를 둘로 쓰고, 요소마다의 한도를 하나라도 적어야 합한 각을 본다.
- **`Multi FABRIK`.** `Root`에서 `Ends`까지의 요소로 나무를 만든다. 끝에서 뿌리로 당기고 뿌리에서 끝으로 잇기를 되풀이한다. 갈라지는 곳의 목표는 갈래들이 원하는 자리의 평균이다.
  - 다른 끝의 조상인 끝도 자기 목표를 따른다. 그 관절에서는 갈래의 평균을 쓰지 않는다. UE는 말없이 뺀다. `Root`의 아래가 아니거나 `Root` 자신이거나 앞에 나온 끝이면 `InvalidValue`이고 그것만 뺀다.
  - 갈라지는 본의 회전은 자식들의 자리에 가장 잘 맞는 회전이다(`FitChildRotation`). UE는 자식마다 차례로 돌려 어느 자식에도 맞지 않는다. 첫 자식의 가장 짧은 회전으로 맞춘 뒤 그 축 둘레의 가장 좋은 각을 식으로 구해 거기서 시작한다. 그래서 자식들이 정확히 반대로 뒤집힌 경우에도 풀린다.
  - `Root`는 옮기지 않지만 돌린다. UE는 돌리지 않아 첫 마디가 뿌리에서 미끄러진다.

## 13.8 전신 IK

| 핀 | 뜻 |
|---|---|
| `Root` | 풀 범위의 맨 위 본 |
| `Items[]`, `Targets[]` | 목표의 본과 가야 할 global |
| `Position Weights[]`, `Rotation Weights[]` | 지금 자리에서 목표로 간 정도. 비어 있으면 1 |
| `Weight`, `Move Children` | |

속성(`RigFullBodyIkProperties`)은 `IkRig`의 전신 솔버의 설정과 같고(IkRig 4.1절), 빼는 본의 목록(`Excluded Bones`)을 더한다(IkRig에서는 연결할 때 준다). 뿌리는 핀이라 속성에 없다. 목표마다의 설정과 본마다의 설정은 본의 이름으로 짝짓는다. 이름이 이 계층에 없으면 `MissingElement`이고 그 칸만 뺀다. 풀 범위에 없는 본의 설정은 쓰지 않고 알리지도 않는다. 목표가 프레임마다 바뀔 수 있어서다. 유한하지 않은 수와 모르는 열거형 값은 rig를 연결할 때 거절한다.

**풀이를 연결에서 뗀다.** 솔버는 메시에 연결할 때 관절의 표를 할당해 둔다. rig의 계층은 인스턴스마다 다르고 목표의 본도 핀으로 온다. 그래서 표를 만드는 일까지 임시 메모리 위에서 하는 공개 함수를 `IkRig`에 둔다(IkRig 4.6절).

```cpp
struct FullBodyIkNode { int32 parent = -1; Vec3d position; Quatd rotation; FullBodyIkBone settings; };
struct FullBodyIkPull { uint32 node = 0; Vec3d position; Quatd rotation; FullBodyIkGoal settings; };

usize FullBodyIkWorkspaceBytes(usize nodeCount, usize goalCount) noexcept;
// nodes의 자리와 회전을 푼 것으로 바꾼다. 할당하지 않는다. workspace는 FullBodyIkWorkspaceAlignment(16바이트)로 정렬한다.
IkSolveOutcome SolveFullBodyIk(const FullBodyIkTuning& tuning, Span<FullBodyIkNode> nodes, Span<const FullBodyIkPull> goals, Span<uint8> workspace) noexcept;
```

- **노드**는 뿌리와 목표의 본과 그 사이의 본이다. 빼는 본과 본이 아닌 요소(피벗, 컨트롤)는 넣지 않고 `parent`가 그것을 건너뛴다. 목표의 본은 아래에 다른 목표가 없어도 노드다. 어느 노드가 몸을 갖는지는 함수가 정한다(지금의 솔버처럼 맨 끝 목표의 본은 부모의 몸이 끈다).
- **차례**는 깊이 우선이고 형제는 계층의 번호 순이다. 차례가 결과를 바꾸므로(IkRig 4.2절) 지금의 솔버와 같게 정한다.
- `FullBodyIkSolver`와 이 함수는 안쪽의 같은 코드(`SolveFullBodyPose`)를 쓴다. 무작위 3,000번에서 솔버의 결과는 떼어 내기 전과 비트까지 같았고, 이 함수의 결과도 솔버와 비트까지 같다.
- **각도 제한의 기준**은 풀기 전 자세의 local 회전이다. 푼 부모(빼는 본은 건너뛴다)를 기준으로 잰다. UE의 도움말은 기준 pose라고 하지만 코드는 들어온 자세에서 잰다(IkRig 4.3절). `Initial`에서 재면 목표가 조금만 움직여도 팔꿈치가 한도까지 튄다.
- 같은 본의 목표가 둘이면 뒤의 것이 이긴다. `Root` 자신도 목표가 된다. `Root`의 아래가 아닌 목표는 `InvalidValue`이고 그 목표만 뺀다. 본이 아닌 요소는 `WrongElementKind`다. 빼는 본의 목록에 `Root`가 있으면 `InvalidValue`이고 그 칸만 뺀다. 빼는 본 자신은 목표가 될 수 있다. 이때 부모의 몸이 그 본을 끈다.
- **목표의 가중**은 0에서 1로 자른다. 0이면 지금 자리(회전)를 지키게 한다. 목표의 크기는 쓰지 않는다.
- 일의 양은 `(되풀이하는 수 + 1) × (노드 + 목표)`를 `Spend`한다.
- 노드가 아닌 본은 부모를 따라간다. `Move Children`이 거짓이면 제자리에 있다.
- `Weight`는 13.3절대로 앞의 자세와 섞는다. 그래서 1보다 작으면 바닥에 둔 발이 바닥에서 벗어날 수 있다. 발을 지키며 세기만 바꾸려면 목표의 가중을 쓴다. 도움말에 적는다.
