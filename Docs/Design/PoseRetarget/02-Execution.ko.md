# 2. 실행

## 2.1 층

| 층 | 만드는 때 | 담는 것 | 스레드 |
|---|---|---|---|
| `PoseRetarget` | 편집, 로드 | 적은 값 | 에셋 스레드 |
| `RetargetTemplate` | 에셋과 켠 프로필의 조합마다 | 두 rig의 사본, 리타깃 pose, 사슬의 짝, 켜진 step(연결 전) | 불변 |
| `RetargetBinding` | 위의 사본과 (원본 메시, 대상 메시)마다 | 두 뼈대, 푼 리타깃 pose, 푼 사슬, 연결한 step, 쉬는 까닭 | 불변 |
| `RetargetRunner` | 캐릭터마다 | 대상 pose, 목표, step의 작업 메모리와 기억 | 한 번에 한 스레드 |

RTG4까지는 모듈의 시험이 `RetargetTemplate`을 코드로 채운다. step의 클래스는 모듈 안에 있어, 바깥에서는 에셋의 정의로만 만든다(RTG4).

```cpp
auto binding = BindRetarget(made, {sourceHierarchy, targetHierarchy}, allocator); // 메시 짝마다
for (const RetargetBindIssue& issue : binding.Value()->Issues()) { ... }          // 한 번 로그로 낸다
RetargetRunner runner(allocator);                                                 // 캐릭터마다
if (auto bound = runner.Bind(binding.Value()); !bound) { ... }

RetargetInput input;                      // 매 프레임
input.source = sourceComponentPose;       // 원본 메시의 component 공간 변환. 원본의 본 차례
input.sourceEvaluated = sourceBones;      // 값이 있는 본(오름차순). 비면 모두 있다
input.lod = 0;                            // 대상 메시의 LOD
input.deltaSeconds = 0.016;               // 발 고정과 필터가 쓴다. 0이면 기억을 바꾸지도 지우지도 않는다
input.curves = curves;                    // 원본의 커브. 발 고정이 쓴다(2.8절)
input.componentMotion = motion;           // 메시가 지난 프레임에서 움직인 것(2.8절)
runner.Run(input, targetLocal, required);
```

## 2.2 리타깃 pose

두 뼈대를 "같은 자세"로 보이게 하는 pose다. 원본의 기준 pose가 T자이고 대상의 것이 A자이면, 대상의 팔을 들어 올린 회전을 적는다. 그러면 원본이 기준에서 돈 만큼을 대상도 여기서부터 돈다.

- 적는 값: 본마다의 회전(메시 기준 pose의 local 회전 뒤에 곱한다), 골반의 이동(메시 공간). 적지 않은 본은 메시의 기준 pose 그대로다.
- 푸는 차례(UE `AddOrUpdateRetargetPose`): 기준 pose의 component를 구한다 → 골반에 이동을 더한다 → 적은 회전으로 local 회전을 바꾼다 → component를 다시 구한다.
- 같은 본을 두 번 적으면 뒤의 것이다. 에셋의 검사(5.1절)가 알린다.
- 메시에 없는 본의 회전은 쓰지 않고 알리지 않는다. 본이 더 많은 메시에서 만든 pose를 함께 쓰기 때문이다.
- 원본과 대상이 따로 여러 개를 가질 수 있고 이름으로 고른다. 이름이 비면 메시의 기준 pose다.
- 원본의 크기 설정(4.4절)이 있으면 원본의 리타깃 pose에도 같은 크기를 곱한다.

## 2.3 본 사슬

사슬은 시작 본에서 끝 본까지 이어진 본들이다. 예: 왼팔 = 위팔, 아래팔, 손. 두 뼈대의 본 수가 달라도 사슬끼리 짝지으면 옮길 수 있다. 사슬에 목표 이름을 적으면 IK step이 끝 본을 목표로 끌 수 있다.

연결할 때 푼다:

| 값 | 뜻 |
|---|---|
| 본 번호 | 시작에서 끝의 차례. 끝 본이 시작 본이거나 그 자손이 아니면 그 사슬만 쉰다 |
| 본마다의 비율 | 리타깃 pose에서 시작 본부터 그 본까지의 길이 / 사슬의 길이. 본이 하나면 1이다. 길이가 1e-4cm 이하면 고르게 나눈다 |
| 리타깃 pose의 component와 local | 사슬의 본과 사슬의 부모 |

비율 t에서의 변환은 양옆 본의 자리와 회전을 섞은 것이다(회전은 짧은 쪽). 본이 하나인 사슬은 언제나 그 본이다. 두 사슬의 본 수와 비율이 모두 같으면 섞지 않고 같은 번째 본을 본다. 섞을 두 본과 정도는 연결할 때 구해 둔다.

대상의 사슬에 가상 본이 있으면 그 사슬은 쉰다. 가상 본은 다른 본에서 만들어지는 본이라 옮길 수 없다. 원본의 사슬에는 있어도 된다.

짝은 대상 사슬마다 원본 사슬 하나다. 원본이 없는 대상 사슬은 옮기지 않고 부모를 따라간다. 이것은 잘못이 아니라 알리지 않는다. 한 원본 사슬을 여러 대상 사슬이 써도 된다.

사슬은 시작 본의 번호 차례로 돈다. 같으면 본이 적은 것이 먼저다. 한 본이 두 사슬에 들면 뒤의 것이 이긴다. 연결할 때 알린다.

## 2.4 도는 차례

1. 원본 pose를 읽는다. 자리와 회전만 쓴다. 크기는 component 자리에 이미 들어 있다.
2. 대상 pose를 대상의 리타깃 pose로 채운다.
3. 켜진 step을 적은 차례대로 돌린다. 앞 step의 결과가 뒤 step의 입력이다.
4. local로 바꿔 내보낸다.

보통의 목록: 골반 → 사슬 → IK(목표 만들기, 보폭, 발 고정) → 본 고정 → 루트 모션.

`RetargetStep`의 틀은 IK 솔버와 같다:

```cpp
class RetargetStep {
public:
    virtual Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept = 0;
    // 본과 사슬을 찾아 둔다. 거짓이면 쉰다. 까닭은 context에 적는다.
    virtual Result<bool> Bind(RetargetBindContext& context) noexcept = 0;
    virtual Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept;
    // 여러 캐릭터가 함께 쓰므로 자기 상태를 바꾸지 않는다. 기억은 work에 둔다.
    // 옮기지 못한 본이 있으면 거짓이다.
    virtual bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept = 0;
    // 기억이 있는 step만 만든다. 프로필을 바꿀 때 앞 연결의 기억을 잇는다(5.2절).
    virtual const void* MemoryKind() const noexcept;
    virtual void CarryMemory(const RetargetStep& before, RetargetStepWork& beforeWork,
                             RetargetStepWork& work) const noexcept;
};
```

`RetargetFrame`이 주는 것: 원본 pose(읽기), 대상 pose(`IkPose`), 앞의 골반 step이 적은 값(비율, 고친 거리 — 3.1절), 목표(IK step 안에서), 시간, 커브.

유한하지 않은 값은 두 곳에서 막는다:

- 원본의 본에 유한하지 않은 값이 있으면 그 본은 없는 본으로 본다(2.7절). 결과에 그 본의 번호를 적어 노드가 한 번 알린다.
- step의 계산이 유한하지 않으면 `IkPose`가 그 본이나 그 사슬을 받지 않는다. 그 부분만 step 앞의 자리에 남고, 결과에 step의 번호를 적는다(IKD7).

## 2.5 사슬에 없는 본

`IkPose`에서 본을 옮기면 자손이 따라오므로, 사슬 사이의 본(척추와 머리 사이의 목)과 사슬에 없는 자손(손가락, 무기 본)은 리타깃 pose의 local 그대로 부모에 붙어 있다. 원본의 움직임을 주려면 사슬을 만들거나 본 고정 step(4.3절)을 쓴다.

## 2.6 크기

- 원본에서 움직인 크기는 옮기지 않는다(UE와 같다). 자리에는 들어 있다.
- 대상의 본은 메시 기준 pose의 크기를 지킨다. 크기가 2인 본 아래의 자식도 component 공간에서 제자리에 놓인다.
- 크기를 옮기는 step은 본 고정의 크기 복사뿐이다.

## 2.7 LOD와 순간 이동

- step마다 `lodLimit`이 있다. −1이면 늘 돌고, 0 이상이면 메시의 LOD가 그 값 이하일 때만 돈다. IK step의 목표 step은 저마다 `lodLimit`이 있고, IK step이 쉬면 함께 쉰다(4.1절).
- 노드에도 전체와 IK만의 상한이 있다(5.3절).
- LOD로 빠진 본은 `required`에 없다. 사슬의 가운데 본이 빠질 수는 없고(부모가 늘 들어 있다) 끝 본들이 빠질 수 있다. 빠진 본은 계산하지 않고 비율은 바꾸지 않는다. 그래서 LOD가 바뀌어도 남은 본의 결과가 같다. IK step은 끝 본이 빠진 목표만 쉰다.
- 원본은 모든 본이 있어야 한다. 원본 메시의 LOD로 빠진 본은 원본의 리타깃 pose의 local로 부모에 잇는다. UE는 원본의 마지막 값을 쓴다.
- 기억이 있는 step(발 고정, 필터)은 `RetargetRunner::Forget()`이 지운다. 클립을 처음부터 다시 틀거나 순간 이동했을 때 부른다. LOD로 쉬는 step의 기억도 지운다. 남겨 두면 다시 돌 때 오래전에 고정한 자리로 발이 끌려간다.

## 2.8 커브와 움직인 거리

- `curves`는 이름과 값의 목록(`RetargetCurve`)이다. 같은 이름이 둘이면 앞의 것이고, 앞의 것이 유한하지 않으면 없는 것이다. 노드(5.3절)는 대상의 그래프에 이미 있는 커브를 앞에, 원본의 것을 뒤에 넣는다. 대상의 값이 이기는 것은 UE와 같다. 목록에 없는 커브와 유한하지 않은 값은 없는 것이다.
- `componentMotion`은 앞 프레임의 component 공간에 적은 자리를 이번 프레임의 component 공간으로 옮기는 변환이다. 땅에 가만히 있는 점이 이번에는 메시에서 어디에 있는지를 준다. 코드로는 `previousMesh.RelativeToDiscardShear(currentMesh)`다. 움직이는 발판에 서 있으면 `previousMesh`를 발판이 움직인 만큼 먼저 옮긴다. 그러면 고정한 발이 발판과 함께 간다.
- 공중에 있으면 기본값을 준다. 붙을 땅이 없고, 떨어지는 클립에도 발이 거의 멈춘 때가 있기 때문이다.
- 앞 프레임은 `deltaSeconds`가 0보다 컸던 마지막 실행이다. 0인 프레임에서는 보지 않는다. 노드는 그동안 움직인 것을 모아 다음에 준다.
- 회전과 이동만 쓴다. 기본값은 움직이지 않은 것이다. 클립을 만들 때(5.4절)는 루트 모션이 pose에 들어 있으므로 기본값을 쓴다.
- 유한하지 않으면 움직이지 않은 것으로 보고 결과의 `hasInvalidMotion`에 적는다. `deltaSeconds`가 음수이거나 유한하지 않으면 0으로 보고 `hasInvalidTime`에 적는다.
- step이 찾았으나 목록에 없는 첫 커브는 결과의 `missingCurve`다. 커브가 없는 클립도 있으므로 로그로 내지 않고 편집기(RTG8)와 디버그 표시(RTG5)가 보여 준다.
