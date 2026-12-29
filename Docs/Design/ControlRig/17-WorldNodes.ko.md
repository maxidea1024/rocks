# 17. World를 묻는 노드

CTR9의 앞쪽(CTR9a)이다. 발이 디딜 땅이나 손이 닿을 벽을 rig 안에서 찾는다. UE `RigUnit_WorldCollision.h`의 노드 여섯에 해당한다(5.0에서 폐기한 `Sphere Trace` 하나는 빼고 센 것이다). 뒤쪽(CTR9b)은 pose의 애니메이션 속성을 읽고 쓰는 노드 둘이다(17.7절).

독립 설계, 반례, 사실 확인의 셋으로 교차 검증하고 반영했다.

## 17.1 묻는 길

`ControlRig` 모듈은 World를 모른다(1.3절). 물음과 답의 타입을 `Collision` 모듈에 두고, 답하는 것은 World를 아는 쪽이 만든다.

```cpp
// Collision 모듈. World 좌표, cm다.
struct CollisionTrace {
    Vec3d start;
    Vec3d end;
    // 0 이하면 선이다.
    double radius = 0.0;
    // Channel, ObjectTypes, Profile 가운데 하나다. 아래 셋 가운데 고른 것만 읽는다.
    CollisionTraceFilter filter = CollisionTraceFilter::Channel;
    CollisionChannel channel = CollisionChannel::Visibility;
    // 채널 번호의 bit다.
    uint64 objectTypes = 0;
    // 묻는 동안만 읽는다.
    StringView profile;
    bool traceComplex = true;
};

struct CollisionTraceHit {
    // 닿은 점과 그 자리의 면의 방향이다.
    Vec3d position;
    Vec3d normal;
    // 멈춘 자리의 구의 중심이다. 선이면 position이다(오차는 있다).
    Vec3d center;
};

// Clear는 막는 것이 없음, InvalidFilter는 고르는 값이 잘못돼 묻지 않음이다.
enum class CollisionTraceResult : uint8 { Clear, Hit, InvalidFilter };

class CollisionQuery {
public:
    // Hit일 때만 hit를 채운다.
    virtual CollisionTraceResult Trace(const CollisionTrace& trace,
                                       CollisionTraceHit& hit) const noexcept = 0;
};
```

- `RigExecuteInput`과 `AnimationGraphEvaluation`에 `const CollisionQuery* collision`을 더한다. `nullptr`이면 노드는 닿지 않았다고 답한다. UE도 World가 없으면 그렇다. 포인터는 한 번의 실행이나 평가 동안만 유효하다. 노드는 `RigNodeContext::Collision()`으로 읽는다.
- `World` 모듈의 `ActorCollisionQuery`가 `LineTraceFirst`와 `ShapeTraceFirst`로 답한다. 만들 때 준 Actor 하나를 무시한다. UE와 같다.
- **누가 갖는가.** 실행을 시작하는 함수가 스택에 만들고, 입력을 만드는 도우미(`MakeInput`, `MakeGraphEvaluation`)에 넘긴다. 도우미 안에서 만들면 돌아올 때 없어진다. 도우미의 인자는 기본값이 없다. 빠뜨리면 조용히 "닿지 않음"이 되기 때문이다.
- 이 길을 지나는 곳: 본 그래프의 평가와 물음, 후처리 그래프의 평가와 물음, `ControlRigComponent`의 만들기, 풀이, 이름을 붙인 이벤트.
- 발을 딛는 애니메이션 노드도 같은 길을 쓴다.

**스레드.** World의 질의는 게임 스레드에서 물리 step 밖에서만 한다(물리 모듈 3.2절). pose의 평가와 rig의 실행은 지금 모두 게임 스레드에 있다. 물음의 끝점을 그래프가 계산하므로 미리 모아 둘 수 없다. 평가를 작업 스레드로 옮길 때는 이 노드가 있는 rig를 게임 스레드에 남긴다. `ActorCollisionQuery`는 만든 스레드에서 부르는지를 단언한다.

## 17.2 답하는 쪽

`ActorCollisionQuery::Trace`가 묻기 전에 고르는 값을 본다. World의 질의는 잘못된 값에 `WorldStatic` 채널로 묻는데(UE와 같다), 그러면 잘못 적은 이름을 알아챌 수 없다.

| 고르는 법 | 묻는 것 | `InvalidFilter` |
|---|---|---|
| `Channel` | 그 채널, 모두 막음 | — |
| `ObjectTypes` | 물체 종류의 bit. 질의 채널(`Visibility` 등)의 bit는 뺀다 | 남은 bit가 없음 |
| `Profile` | 그 profile의 물체 종류를 채널로, 그 응답으로 | 표에 없는 이름 |

- `radius`가 0 이하면 선이다. 거의 0(`KindaSmallNumber`)인 구도 World가 선으로 바꾼다.
- 물리 장면이 없는 World면 닿는 것이 없다. 고르는 값은 그때도 먼저 보므로 잘못된 값은 `InvalidFilter`다.
- `position`은 `HitResult::impactPoint`, `normal`은 `impactNormal`, `center`는 `location`이다. 구가 상자의 모서리에 닿아도 `normal`은 면의 방향이다. 삼각형, 볼록한 모양, 높이 필드의 모서리에서는 지금 닿은 점에서 구의 중심 쪽을 향한다. UE는 이때도 면의 방향을 준다(`FindGeomOpposingNormal`). 물리 모듈이 고칠 일이고, 고치면 이 노드도 따라간다. 그때까지 메시 계단의 모서리에 발을 맞추려면 닿은 자리에서 `Line Trace`로 한 번 더 묻는다.
- 처음부터 겹쳐 있으면 닿은 것이다. 구의 `center`는 시작점, `position`은 가장 깊이 겹친 접촉점이고 `normal`은 구를 밀어낼 방향이다. 볼록한 모양 안에서 시작한 선은 `position`이 시작점이고 `normal`이 선의 반대 방향이다. 길이가 0인 선은 닿지 않고, 길이가 0인 구는 겹침만 본다.
- `traceComplex`가 참이면 단순한 모양 대신 삼각형과 견준다. 둘을 함께 보는 것이 아니다. 삼각형이 없는 메시는 놓친다. 계단 위에 비스듬한 단순 모양이 있으면 캡슐은 비탈을, 발은 계단을 따른다. 움직임의 충돌과 같게 하려면 끈다.

## 17.3 노드

| 노드 | 핀 | UE |
|---|---|---|
| `Line Trace` | `Start`, `End`, 고르는 핀 → `Hit`, `Position`, `Normal` | `Line Trace By …` 셋 |
| `Sphere Trace` | `Start`, `End`, `Radius`(5), 고르는 핀 → `Hit`, `Position`, `Normal`, `Center` | `Sphere Trace By …` 셋 |

둘 다 값 노드이고 분류는 `Collision`이다. `Center`는 UE에 없는 것이다. 속성은 둘이다.

| 속성 | 기본 | 뜻 |
|---|---|---|
| `filter` | `Channel` | 무엇에 닿는지 고르는 법. 고르는 핀이 달라진다 |
| `traceComplex` | 참 | 단순한 모양 대신 삼각형과 견주는지. UE는 늘 참이다 |

| `filter` | 고르는 핀 |
|---|---|
| `Channel` | `Channel`(열거형 `CollisionChannel`, 기본 `Visibility`) |
| `ObjectTypes` | `Object Types`(`CollisionChannel[]`) |
| `Profile` | `Profile`(이름) |

UE의 profile로 묻는 구는 반지름의 기본이 0이다. 옮길 때(CTR13) 값을 적는다.

**자리.** 핀의 자리는 모두 rig 공간이다.

- 점은 `rigToWorld`로 바꿔 묻고 거꾸로 되돌린다. `Radius`는 World의 cm이고 크기를 곱하지 않는다. UE와 같다.
- `rigToWorld`의 회전이 R, 축마다의 크기가 S일 때 면의 방향 n은 `normalize(S · (R⁻¹ n))`으로 되돌린다. 크기로 나누는 것이 아니라 곱한다. 점이 1/S배가 되면 면의 방향은 S배로 기운다. UE는 나누므로 길이가 1이 아니고, 축마다 크기가 다르면 면에 수직이지도 않다. 예: S = (2, 1, 1), n = (0.707, 0.707, 0)이면 맞는 답은 (0.894, 0.447, 0)이고 UE의 답은 (0.354, 0.707, 0)이다.
- 크기의 어느 축이 0이면 되돌릴 수 없다. 묻지 않고 닿지 않은 것으로 한다. UE는 묻고 `Hit`이 참일 수 있지만 자리는 뜻이 없다. 줄였다 키우는 캐릭터에서 흔하므로 알리지 않는다.

**닿지 않은 답.** `Hit`은 거짓, `Position`과 `Center`는 0, `Normal`은 (0, 0, 1)이다. UE와 같다. 쓰는 쪽은 `Hit`으로 갈라야 한다. 아래의 오류에서도 이 답이다.

| 경우 | 알림 |
|---|---|
| 핀이나 World로 바꾼 끝점이 유한하지 않음 | `NotFinite` |
| 끝점 사이나 `Radius`가 10⁹ cm를 넘음 | `InvalidValue`. 물리의 `float`이 담지 못한다 |
| 채널의 번호가 0–63 밖(배열의 원소도) | `InvalidValue`. 게임이 변수에 아무 수나 넣을 수 있다 |
| 빈 `Profile`, 없는 이름, 물체 종류가 하나도 없음 | `InvalidValue`. 묻는 상대가 없으면 이름은 확인하지 못하므로 빈 것만 알린다 |
| 묻는 상대가 없음, 물리 장면이 없음 | 없음. 고르는 값이 잘못됐으면 위와 같이 알린다 |

**한도.** 물음 하나를 명령 256개로 센다. 묻는 상대가 없어도 같다. 한 이벤트에 4천 번쯤이다. 큰 반복이 게임을 멈추지 않게 하는 것이고, 값은 재어 고친다.

**되풀이.** 값 노드이므로 한 블록에서 처음 쓰일 때 한 번 묻는다(8.7절). 반복의 몸통에서는 차례마다 묻는다. UE처럼 같은 입력의 답을 기억해 두지는 않는다.

## 17.4 다른 규칙과 만나는 곳

- `changesOverTime`은 참이다. World가 바뀔 수 있어, 자리가 바뀔 때만 푸는 컴포넌트(12.5절)도 매 프레임 풀고 rig마다 한 번 경고한다.
- pose를 다시 구하지 않는 프레임에는 묻지 않고 앞의 자세가 남는다.
- 화면의 자세를 다시 묻는 것(11.8절)은 입력이 같으면 이미 구한 답을 준다. 그 사이에 World가 바뀌어도 화면과 같은 답이다.
- 무시하는 것은 자기 Actor뿐이다. 손에 붙인 무기가 다른 Actor면 손에서 시작한 물음이 무기에 닿는다. 무기가 막지 않는 채널로 묻는다. 다른 Actor를 움직이는 `ControlRigComponent`는 자기가 앞 프레임에 놓은 것에 닿을 수 있다.
- 이 메시보다 늦게 움직이는 발판은 한 프레임 앞의 자리로 보인다. 급하면 게임이 순서를 건다.
- 만들기 이벤트에서도 물을 수 있다. 만들기는 그래프를 시작할 때 한 번 하므로, 그때 땅이 아직 없으면 `RequestConstruction`을 부를 때까지 그 모양이 남는다.
- 서버에서 pose를 구하지 않으면 묻지도 않는다.
- 쿠킹과 컴파일은 노드를 실행하지 않는다.

## 17.5 채널의 이름

핀의 열거형은 `CollisionChannel`의 64값을 모두 갖는다. 편집기는 `CollisionProfileTable`의 이름을 보이고, 이름이 없는 채널은 숨기고, `Channel`에는 질의 채널을, `Object Types`에는 물체 채널을 고르게 한다(CTR11). 문서에는 열거형의 값을 적으므로 이름을 바꿔도 그대로다.

## 17.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| CTRD54 | 물음의 타입과 인터페이스를 `Collision` 모듈에 둔다. 답은 `World` 모듈의 `ActorCollisionQuery`가 한다 | rig와 애니메이션 그래프가 함께 쓴다. 둘 다 World를 모르고, 채널의 열거형이 이미 거기 있다 |
| CTRD55 | 노드는 둘이고 고르는 법은 속성이다 | UE의 여섯은 같은 일이고 핀 하나가 다르다 |
| CTRD56 | 고르는 값이 잘못됐으면 묻지 않고 알린다 | UE는 `WorldStatic`으로 묻는다. 잘못 적은 이름이 땅에는 닿으므로 다른 것을 놓치는 까닭을 찾기 어렵다 |

## 17.7 애니메이션 속성(CTR9b)

UE의 `Get/Set Animation Attribute`는 클립에 든 값(본마다 이름이 있는 정수, 실수, 글, 벡터, 회전, 변환)을 그래프에서 읽고 쓴다. 값이 클립에서 pose까지 흐르는 길은 [애니메이션 런타임 10장](../AnimationRuntime/10-Attributes.ko.md)이 정한다. 노드의 핀과 섞는 규칙은 그 10.7절에 있고, 여기에는 rig 쪽의 구조와 오류를 적는다.

`ControlRig` 모듈은 pose를 모른다. 그래서 인터페이스 `RigAttributeAccess`를 두고, rig를 돌리는 쪽이 `RigExecuteInput::attributes`로 준다.

```cpp
class RigAttributeAccess {
public:
    // 거짓이면 그런 속성이 없다. 타입은 핀의 타입(Float, Int, Vec3, Quaternion, Transform)으로 고른다.
    virtual bool Read(uint32 bone, Name name, const RigValueSlot& value) const noexcept = 0;
    virtual bool ReadText(uint32 bone, Name name, StringView& text) const noexcept = 0;
    // 오류: 할당 실패.
    virtual Result<void> Write(uint32 bone, Name name, const RigValueView& value) noexcept = 0;
    virtual Result<void> WriteText(uint32 bone, Name name, StringView text) noexcept = 0;
};
```

- 값을 보는 일은 노드가 한다. 구현은 유한하고 float의 범위 안이며 회전의 길이가 1인 값만 받는다.
- 구현은 `ControlRigAnimation`의 `ControlRigAttributes`다. 처음 쓸 때 입력을 작업 사본으로 옮긴다. 읽기만 하는 rig는 옮기지 않는다. 앞 실행의 사본을 하나 더 두어, 프레임마다 같은 글을 쓰면 글을 다시 할당하지 않는다.
- `ControlRigComponent`에는 pose의 속성이 없다. 그 rig의 `Found`와 `Success`는 거짓이다.
- 만들기 이벤트에서도 쓸 수 있다. 만들기를 하지 않은 프레임에는 그 값이 없다.
- 화면의 자세를 다시 묻는 것(11.8절)은 속성의 입력도 견주고, 답에 속성을 넣는다.

| 상황 | `Get` | `Set` |
|---|---|---|
| 메시나 속성이 없는 rig, 빈 `Name` | `Default`. 알리지 않는다 | `Success`가 거짓. 알리지 않는다 |
| 메시에 없는 본, 소켓 | `Default`. 알리지 않는다 | `MissingElement` |
| 유한하지 않은 값 | | `NotFinite` |
| float의 범위를 넘는 수, 길이가 0인 회전 | | `InvalidValue` |
| 이름이 될 수 없는 글 | `InvalidValue`와 `Default` | |
| 이름의 한도(10.7절)에 닿음 | `LimitExceeded`와 `Default` | |
| 메모리가 모자람 | `OutOfMemory`와 `Default` | `OutOfMemory` |

- `Set` 하나가 실패해도 이벤트는 이어진다(7.6절). 앞에서 쓴 속성은 pose에 나가고 실패한 것만 빠진다. 만들기 이벤트에서 메모리가 모자라면 만들기 전체를 버린다.
- **글.** 핀의 글은 `Name`으로 오간다. 이름은 대소문자를 구별하지 않지만 `Get`은 글까지 같은 이름을 준다(10.7절). 그래서 `Get`에서 `Set`으로 옮긴 글은 바뀌지 않는다.
- 글을 읽고 쓰는 것은 이름 노드처럼 명령 64개로 센다. 빈 글은 세지 않는다. 앞의 결과는 기억하지 않는다. 기억이 맞는지 보려면 글을 복사해 두고 견주어야 한다. 이름 풀의 잠금은 프레임마다 몇 번이다.

편집기에서 핀을 끌어 노드를 만들면 타입을 그 핀에 맞춘다. 이름의 출력에서 끌어왔을 때는 `Name`이나 `Bone`에 이으려는 것일 수 있어 맞추지 않는다. 메타데이터의 노드(9.8절)와 같다. `Rotator`의 핀이면 `Quaternion`이다. 두 핀은 저절로 바뀐다.

## 17.8 시험

- 가짜 `CollisionQuery`로: 물음에 그대로 가는 것(끝점, 반지름, 고르는 법 셋, `traceComplex`), 기본값, 공간 바꾸기(이동, 회전, 축마다 다른 크기, 거울), 되돌린 면의 방향이 바꾼 평면에 수직인지, 크기 0, 닿지 않은 답, 위 표의 알림 모두, 없는 상대, 상대가 있을 때와 없을 때의 한도, 한 블록에서 한 번만 묻는지, 만들기, 풀이, 이름을 붙인 이벤트.
- 진짜 물리 장면으로(`ActorCollisionQuery`): 채널, 물체 종류, profile과 옛 이름, 질의 채널만 든 목록, 없는 profile이 World의 경고 없이 `InvalidFilter`인지, 자기 Actor, 삼각형과 단순한 모양, 처음부터 겹친 구와 선, 길이 0, 장면이 없는 World.
- 이어진 길: 본 그래프, 후처리 그래프, 자세를 묻는 것, `ControlRigComponent`의 세 이벤트. 쉬는 컴포넌트가 움직이는 장애물을 따라 다시 푸는지.
- 속성: 가짜 `RigAttributeAccess`로 타입 여섯, 뿌리와 소켓과 없는 본, 위 표의 알림 모두, 만들기, 글의 대소문자와 비용, 아무 값이나 주는 쓰기를 본다. 그래프에서는 가중, 섞는 방식, 이벤트 사이에 이어지는 값, 도중에 멈춘 실행, LOD로 빠진 본, 같은 글의 재사용, 물음의 답, 할당 실패, 여러 스레드, 만들기가 쓴 값이 한 프레임만 있는지를 본다. 기억한 답의 비교는 `ControlRigAnswer`만 따로 본다.
