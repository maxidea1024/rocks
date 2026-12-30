## 27. Control Rig — 그래프: 식, 읽는 때, 노드

### 28.6 식

UE 핀 하나는 Rocks 핀 하나가 아닐 때가 많다. `Aim`은 `Primary.Axis`처럼 구조 하나에 여러 칸을 묶고, `Parent Constraint`의 부모는 (요소, 가중)의 배열이고, `FName` 핀이 컨트롤을 가리킨다. 핀마다 따로 처리하면 연결된 것, 상수인 것, 일부만 연결된 것마다 갈래가 생긴다.

그래서 변환은 핀이 아니라 **식**을 다룬다(CTRD65). UE 핀의 경로 하나는 다음 가운데 하나로 읽힌다.

| 식 | 뜻 |
|---|---|
| 상수 | 핀의 값 |
| 출력 | Rocks 노드의 출력 핀과 그 성분 |
| 칸의 묶음 | 구조의 칸마다 식 하나 |
| 원소의 목록 | 배열의 원소마다 식 하나 |

식을 Rocks 핀에 놓을 때 타입을 보고 정한다.

| 놓을 핀 | 식 | 하는 일 |
|---|---|---|
| 어느 것이나 | 상수, 타입이 맞는 출력 | 값을 적거나 잇는다 |
| 벡터, 각도, 색, 변환 | 칸의 묶음 | 상수 칸을 핀에 적고 이어진 칸을 성분 핀에 잇는다. 변환의 회전 아래와 `Any` 핀에는 성분이 없으므로 `Make` 노드를 넣는다 |
| 요소 | 이어진 `Name`이나 `Type` | `Make Item`을 넣는다 |
| 배열 | 이어진 원소가 있는 목록 | `Make Array`. 64개를 넘으면 나눠 만들어 `Join Arrays`로 잇는다 |
| 각도와 벡터 사이 | 출력 | `Break`와 `Make`를 넣는다 |
| `Name` | 요소 | `Break Item`의 이름 |
| 열거형 | 이어진 `Int` | 값마다 견주는 `If`의 사슬. 열거자가 16개를 넘으면 옮기지 못한다 |
| `Int` | Rocks 열거형의 출력 | `Select`로 UE의 수로 바꾼다 |

- UE 구조를 만드는 `Make`와 푸는 `Break`는 노드가 되지 않고 식으로 풀린다. `ArrayMake`, `Constant`, `Reroute`, 배열의 `Clone`, 열거형의 캐스트도 그렇다. 원소가 모두 상수인 배열은 `Constant` 노드 하나가 된다.
- UE 열거형에 대응하는 Rocks 열거형이 없으면 수로 옮긴다. 수를 거쳐 다른 열거형으로 캐스트한 상수는 값이 같은 열거자가 된다.
- 핀은 전체를 한 번만 읽고, 안쪽은 그 식에서 꺼낸다. 이어진 원소가 많은 배열도 연결의 수에 비례해 끝난다. `Reroute`와 `Constant`는 값을 지나 보내기만 하므로 읽는 쪽마다 읽는다.
- 덤프에 값이 없는 배열 핀도 이어진 원소의 가장 큰 번호만큼 원소가 있다. 65536개를 넘으면 옮기지 못한다.
- 벡터, 변환처럼 Rocks의 값 하나가 되는 구조의 칸은 덤프가 아니라 임포터의 표가 정한 차례를 쓴다. `EulerTransform`은 UE의 칸 차례(이동, 회전, 크기)가 Rocks 변환의 수 차례와 다르다.
- 연결의 고리(깨진 덤프)를 읽은 노드는 옮기지 못한다.
- 읽는 쪽의 경로가 출력보다 깊으면(`Transform.Translation.X`) 성분 핀, `Break Item`, `Get At Index`로 내려간다. `Any` 출력과 변환의 회전에는 성분 핀이 없으므로 그 타입의 `Rig.Constant`를 거친 뒤 내려간다.
- 요소의 종류는 UE의 비트값(`Null`은 2, `Socket`은 128)이고, Rocks는 요소의 종류와 찾기의 종류가 다른 열거형이다. 핀이 어느 쪽인지 보고 바꾼다. 여러 비트를 합친 값은 찾기에서 `All`이 아니면 옮기지 못한다.

### 28.7 읽는 때

값이 맞아도 읽는 때가 다르면 결과가 다르다. 두 엔진 모두 값 노드를 처음 쓰일 때 한 번 계산하고 다시 쓴다(ControlRig 3.4절). 다른 것은 다음과 같고, 거의 모두 **숨은 변수**로 맞춘다(CTRD66). 숨은 변수는 임포터가 rig에 더하는 비공개 변수다. 이름은 `UE노드_핀`이고 겹치면 번호를 붙인다.

| 경우 | UE | 하는 일 |
|---|---|---|
| UE의 실행 노드가 Rocks에서는 값 노드다(`Find Closest Item`, `Spherical Pose Reader`, `Make Transform Array Relative` 등) | 실행 줄의 그 자리에서 잰다 | 그 자리에서 숨은 변수에 적고, 읽는 쪽은 변수를 읽는다 |
| 다른 이벤트의 출력, 뒤에 도는 노드의 출력, 돌지 않을 수 있는 노드의 출력을 읽는다 | 앞에 적힌 값이 남아 있다 | 낸 노드 바로 뒤에서 숨은 변수에 적고, 읽는 쪽은 변수를 읽는다. 어느 연결인지는 따로 셈하지 않고 컴파일러의 진단 `ValueNotReady`와 `ValueMaybeMissing`으로 찾는다 |
| 입출력 핀에 변수를 통째로 이었다 | 노드가 그 변수를 고친다 | Rocks 노드의 핀도 `InOut`이면 그대로 잇는다. 아니면 노드 뒤에 그 출력을 변수에 적는 `Set Variable`을 넣는다. 배열만이 아니라 모든 타입이 그렇다 |
| 변수에서 온 값을 풀거나 바꾸는 노드를 끼운다 | 읽을 때마다 변수의 지금 값이다 | 읽는 노드마다 따로 끼운다. 뿌리가 변수이거나 제자리에서 고친 출력일 때만이다. 그 밖에는 같은 출력에 하나만 끼운다 |

- 입출력 핀에 변수가 아닌 출력을 이었으면 UE는 원래 노드의 값까지 바꾼다. 그 출력을 다른 노드도 읽거나 반복 안에서 거듭 고치면 출력을 숨은 변수에 담고 모두 그 변수를 쓴다. 나눠 쓰는 곳이 없으면 고친 노드의 출력을 다음 노드가 받으므로 변수를 만들지 않는다. 값 노드의 출력은 이벤트마다 다시 계산되므로, 여러 이벤트가 쓰면 이벤트마다 처음 쓰는 자리 앞에서 한 번씩 담는다. `Sequence`처럼 언제나 먼저 도는 갈래에 쓰는 노드가 있으면 그 안이 처음 쓰는 자리이고, 조건에 따라 도는 갈래면 갈래의 앞이다.
- 입출력 핀에 출력이나 변수의 일부(배열의 원소, 벡터의 성분)를 이었으면 Rocks의 노드는 사본을 고친다. 경고한다. 구조 변수의 칸은 Rocks에서도 변수이므로 그 변수가 고쳐지고 경고하지 않는다.
- `Clone`, `Make`, `Break`, 캐스트는 노드가 되지 않지만 UE에서는 값을 베낀다. 변수에서 온 칸은 `Constant` 노드를 거쳐 처음 쓰일 때의 값으로 굳힌다. 그래서 변수의 `Clone`을 고쳐도 변수는 그대로다.
- 구조 변수를 통째로 쓰는 `Set Variable`의 값이 그 변수 자신을 읽으면(`X`와 `Y`를 서로 바꾸는 대입) 모든 칸을 임시 변수에 담은 뒤에 옮긴다. 칸마다 따로 이은 것은 UE도 차례대로 적으므로 그대로 둔다.
- 구조의 배열을 도는 `For Each`는 첫 칸만 반복 노드가 낸다. 몸통이 배열을 고칠 수 있으면 나머지 칸도 바퀴의 첫머리에서 담는다. `Count`는 반복에 들어가기 전에 잰다.

반복의 출력을 몸통 밖에서 읽으면 UE에서는 끝날 때 남은 값이다. 그 값을 숨은 변수에 담고, 밖에서는 변수를 읽는다. 반복까지 가지 않은 프레임에는 앞 프레임의 값이 남는다.

| 출력 | 정상으로 끝남 | `Break`로 끝남 | 한 번도 돌지 않음 |
|---|---|---|---|
| `For Loop`의 `Index` | `Count` | 멈춘 번호 | 0 |
| `For Each`의 `Index` | 배열의 길이 | 멈춘 번호 + 1 | 0 |
| `For Each`의 `Element` | 마지막 원소 | 다음 원소. 없으면 그대로 | 앞 값 |
| `Ratio` | 마지막 바퀴의 값 | 멈춘 바퀴의 값 | 0 |
| `For Each Pose Cache Element`의 항목과 변환, 커브 값 | 빈 요소, 항등 변환, 0 | 멈춘 항목 | 빈 요소, 항등 변환, 0 |

`For Each`의 `Ratio`는 끝난 뒤 UE에서 1보다 크다(길이가 3이면 1.5). 비율이 1을 넘는 것은 UE의 결함이므로 마지막 바퀴의 값을 남긴다.

- `Critical Spring Damp`는 자리와 속도를 핀으로 넘긴다. `Use Current`를 켠 `Spring Interpolate`로 옮기고 두 변수에 되적는다. 속도 변수만 밖에서 바꾸는 rig는 결과가 다르므로 경고한다.
- 함수에 변수를 이은 입력은 UE에서 변수 자체다. Rocks는 복사한다(CTRD51). 함수 안에서 그 변수를 고친 뒤 입력을 다시 읽으면 결과가 다르다. 그런 함수를 부르면 경고한다.

### 28.8 노드 표

UE 노드마다 Rocks 노드 여럿, 속성, 핀의 식을 적은 표를 둔다(CTRD67). 표는 짧은 글이고 노드 하나가 한 묶음이다. 들여쓰지 않은 줄이 UE 노드의 이름이고, 여럿을 적으면 함께 쓴다. 두 칸 들여쓴 줄이 대응이다. 표는 분야마다 `ExchangeRig…Table.cpp` 하나이고 문법은 `ExchangeRigNodeTable.h`에 있다.

```text
GetControlFloat
  value = Rig.GetControlValue{type: "Float"}(control(Control))
  limits = Rig.GetControlLimits{type: "Float"}(control(Control))
  FloatValue -> value.Value
  Minimum -> limits.Minimum
  Maximum -> limits.Maximum
PositionConstraintLocalSpaceOffset
  Rig.PositionConstraint{keepsOffset: bMaintainOffset, followsX: Filter.bX,
    followsY: Filter.bY, followsZ: Filter.bZ}(Child, Parents.Item, Parents.Weight, Weight)
```

| 줄 | 뜻 |
|---|---|
| `이름 = 노드{속성: 식}(식, 핀: 식, 핀?: 식)` | Rocks 노드를 하나 만든다. 뒤에서 쓰지 않으면 이름을 적지 않는다. `핀?`은 속성에 따라 없을 수 있는 핀이다 |
| `UE핀 -> 식` | UE 출력의 식 |
| `when 설정 is 값 …` | 설정이 값 가운데 하나면 아래 줄을 쓴다. 겹쳐 쓸 수 있다 |
| `each 배열` | 원소마다 아래의 노드를 만들어 차례로 잇는다(`Set Multiple Controls` 등). 배열이 통째로 이어졌으면 옮기지 못한다 |
| `drop UE핀` | 뜻을 알고 버린다. `unless 값`이 있으면 그 값이 아닐 때 경고한다 |
| `differs 까닭` | 옮기고, 결과가 다를 수 있다고 까닭을 알린다. 이것만 든 `when`은 설정이 이어져 있으면 언제나 알린다 |
| `none 까닭` | 옮기지 못한다. `when` 안에도 쓴다 |
| `skip` | 자세에 영향이 없는 노드다. 실행 줄에서 뺀다 |

- `,`, `(`, `{`로 끝나는 줄은 다음 줄로 이어진다. `#`으로 시작하는 줄은 설명이다.
- 이름 없는 식은 **그 호출에서 이름으로 주지 않은 핀**에 앞에서부터 놓인다. 속성에 따라 가운데에 생기는 핀(`Pole Space`, `Current`)은 이름으로 준다. 그 핀이 있든 없든 뒤의 식이 밀리지 않는다.
- **고르는 핀이나 속성에 닿은 핀이 이어져 있으면** 값마다 노드를 하나씩 만든다. 실행 노드는 `Branch`나 `Switch`로 가르고 출력은 숨은 변수에 모은다. 값 노드는 `If`로 고른다. `bool`과 값이 여덟 이하인 열거형만이고, 노드 하나에 그런 핀은 하나까지다. 넘거나 수인 속성이면 옮기지 못한다.
- 상수만 내는 UE 노드(`Rotation Order`, `Ease Type`, `Curve`, `Enum`, `Constant`)에 이은 것은 상수로 본다.
- 식에 쓰는 함수는 다음과 같다. 상수는 바로 계산하고 이어진 것이면 노드를 넣는다. 함수의 인자에는 UE의 핀과 상수만 쓴다.

| 함수 | 뜻 |
|---|---|
| `bone`, `pivot`, `control`, `curve`, `socket` | 이름을 요소로. 이름의 배열도 된다 |
| `enum(식, UE이름=Rocks이름 …)`, `axis`, `filter`, `channel`, `controlType` | 열거자를 Rocks의 것으로. 배열도 된다. 이어져 있으면 열거자마다 바꾼 값을 고르고, Rocks에 없는 열거자가 섞여 있으면(예: `TraceTypeQuery3`부터) 그 값에는 첫 열거자를 쓰고 노드에 경고를 남긴다 |
| `pick(참거짓, 식, 식)`, `not`, `any(식 …)`, `is(식, 값)` | 고르기와 참거짓 |
| `isNone`, `isEmpty`, `isIdentity` | 빈 이름이나 요소, 빈 배열, 0이나 항등인지. 이어져 있으면 거짓이다 |
| `hasKeys`, `hasCurveAsset` | 곡선에 키가 있는지, 곡선이 에셋인지 |
| `typeOf`, `isArray` | 핀의 UE 타입과 배열인지. 메타데이터처럼 타입을 받는 노드의 속성을 고른다 |
| `columns(배열, 칸 …)` | 구조의 배열에서 적은 칸만 모은 속성. 적지 않은 칸은 이어져 있어도 된다 |
| `made("속성")` | 이 스플라인을 만든 노드의 설정. rig의 만드는 노드들이 서로 다르면 알 수 없다 |
| `changesParents()` | rig에 부모를 바꾸는 노드가 있는지 |
| `isRead(출력)`, `hasMany(배열)` | 출력을 읽는 노드가 있는지, 원소가 둘 이상일 수 있는지 |
| `isLongerThan(배열, 수)` | 적힌 원소가 그 수보다 많은지. 통째로 이어진 배열은 알 수 없어 거짓이다 |
| `isLimited(이름)` | 컨트롤의 모든 성분에 최소와 최대가 있는지. 모르는 컨트롤이면 거짓이다 |

- 상수 낱말 `Identity`는 항등 변환과 회전이다. 속성에는 수, 열거자, 이름, 이름의 배열, 곡선, 전신 IK의 목표와 뼈 설정을 적는다.
- 실행 노드가 여럿이면 적힌 차례로 실행 줄에 잇는다.
- 표에 있는 핀은 기본값이어도 UE의 값을 적는다. 표에 없는 핀이 있으면 경고한다.
- 모든 요소를 고르는 노드는 `Whole Rig`를 켠다. UE는 모듈에서도 rig 전체를 본다(ControlRig 18.3절).

**코드가 다루는 노드.** 핀의 수나 타입이 노드마다 다르거나 실행 줄을 가르는 것이다.

| UE | Rocks |
|---|---|
| 이벤트 노드 여덟 | 같은 이벤트. 이벤트 그래프가 여럿이면 하나로 모으고 뒤의 그래프를 아래에 놓는다 |
| `User Defined Event`, `InvokeEntry` | `Rig.NamedEvent`, `Rig.CallEvent`. 이름 없는 이벤트를 부르면 옮기지 못한다 |
| `Sequence`, `Branch`, `For Loop`, `For Each`, `Break From Loop`, `Continue Loop` | 같은 흐름 노드. 출력이 64개를 넘는 `Sequence`는 겹쳐 만든다 |
| `Switch`, `Switch Enum` | `Int`의 `Switch`. 경우의 값이 0부터 이어지지 않거나 64개를 넘으면 `Branch`의 사슬이다 |
| `Run Once` | `Rig.Once`와 `Branch`. 뒤에 `Completed`를 잇는다 |
| `Timer`(흐름) | `Rig.Timer`와, `Completed`로 이은 `Branch` 셋. 한 프레임에 여러 갈래가 돌 수 있다 |
| `For Each Pose Cache Element` | `For Each`와 `Break Pose Item` |
| `If`, `Select`, `Equals`, `Not Equals`, 배열 노드, `Print` | 타입을 받는 노드. `Union`은 `Join Arrays`와 `Unique`다. `Other`가 비면 UE처럼 겹친 원소를 그대로 둔다. `Equals`는 벡터, 각도, 사원수, 변환, 색이면 `Nearly Equal`(1e-4)이고 나머지는 정확히 견준다 |
| `Aggregate` | 두 값 노드의 사슬. `A`, `B`, `C`의 합은 `(A+B)+C`다. 출력을 모은 것도 같은 방법으로 푼다 |
| 변수 읽기와 쓰기 | `Get Variable`, `Set Variable` |
| 함수의 입력 인자 읽기 | `Function Input`의 핀. UE도 그렇게 바꿔 읽는다 |
| 이름으로 찾는 채널 노드 | 컨트롤과 채널이 상수면 그 컨트롤의 자식 채널에서 `DisplayName`이나 이름이 같은 요소. 이어져 있으면 `Find Channel` |
| `Set Spline Points`, `Set Spline Transforms` | 처음 점을 만들기에서 담는 노드가 함께 든다(ControlRig 15.2절) |

**타입 맞추기.** UE의 핀에는 타입이 정해져 있고 Rocks의 `Any`는 연결에서 구한다. 상수만 이은 노드는 타입을 알 수 없고 `Int`와 `Float`가 섞이면 `Float`가 된다. 정수 나눗셈처럼 결과가 달라지는 것이 있다. 그래서 식이 타입을 들고 다니고, 놓는 자리에서 맞춘다.

- UE 노드마다 Rocks 노드를 먼저 모두 만들어 출력의 식을 정하고, 그다음에 입력을 놓는다. 노드를 고르는 `when`은 상수와 이어졌는지만 보므로 입력의 식이 없어도 된다.
- 출력의 타입이 놓을 핀의 UE 타입과 다르면 그 사이에 변환 노드를 넣는다. Rocks가 저절로 바꾸는 것(`Int`에서 `Float` 등)도 `Any`에 놓을 때는 넣는다.
- `Any`에 놓는 상수와 이어지지 않은 `Any` 입력은 UE의 타입을 정한 `Constant`로 놓는다. `Any` 묶음의 타입은 언제나 UE의 타입이 된다.
- 다 만든 그래프를 Rocks의 컴파일러로 확인한다. 읽는 때의 진단은 숨은 변수로 고치고(28.7절), 다른 오류가 난 노드는 옮기지 못한 노드다(28.9절). 고칠 것이 없을 때까지 되풀이한다.

사원수의 곱(`Quat Mul`)은 `B`가 먼저다. `Combine Rotations`에 핀을 바꿔 잇는다(ControlRig 10.7절).

### 28.9 옮기지 못한 노드

쿠킹은 에셋 하나만 실패해도 게시하지 않으므로 컴파일되지 않는 rig를 남기지 않는다. 그렇다고 IK 하나가 빠진 rig를 말없이 돌리면 틀린 자세가 나온다. 그래서 결과는 둘이다(CTRD68).

| 결과 | 언제 | 하는 일 |
|---|---|---|
| **옮긴 rig** | 이벤트에서 닿는 노드가 모두 옮겨졌다 | 그대로 쓴다 |
| **멈춘 rig** | 닿는 노드 하나라도 옮기지 못했거나 컴파일 오류가 있다 | 계층, 컨트롤, 변수, 옮긴 노드를 모두 남기고 이벤트의 실행 줄만 끊는다. 입력 자세가 그대로 나간다 |

- 멈춘 rig는 끊은 이벤트마다 주석을 둔다. 무엇을 채워야 하는지, 그 뒤 어느 핀을 다시 이으면 되는지 적는다. 사람이 몇 군데를 채우고 이으면 돈다.
- 옮기지 못한 노드의 자리는 앞뒤를 이어 둔다. 다시 이었을 때 컴파일되게 하려는 것이다.
  - 실행 노드는 앞과 뒤를 잇는다. 반복과 갈래는 `Completed`로 잇고 몸통과 갈래에만 있던 노드는 함께 옮기지 못한 것이 된다.
  - 입출력 핀의 출력은 그 입력을 그대로 낸다. 다른 출력을 읽던 핀은 자기 값을 쓴다.
  - 그 결과 타입을 잃은 `Any`에는 UE의 타입으로 `Constant`를 넣는다. 더 바뀌지 않을 때까지 되풀이한다.
  - 그 자리에 주석을 둔다. 제목은 UE 노드의 이름이고 글은 이어졌던 핀과 값이다.
- 자세와 상관없는 노드(디버그 그리기, `Print`, 측정, Visual Log)는 옮기지 못해도 멈추지 않는다. 건너뛰고 정보로 알린다.
- 이벤트에서 닿지 않는 노드는 옮기지 못해도 멈추지 않는다. 다만 없는 rig의 함수를 부르는 노드는 닿지 않아도 지운다. 쿠킹의 의존은 닿지 않는 것도 모은다(ControlRig 16.7절).
- 함수가 쓰는 노드를 옮기지 못했으면 그 함수도, 그것을 부르는 같은 에셋의 함수도 옮기지 못한 함수다. 이벤트가 부르면 멈춘 rig다. 부르지 않으면 노드의 경고만 내고 함수의 `Public`을 끈다. 그러면 다른 에셋에서 부르는 rig가 멈춘 rig가 된다. 빈 곳을 채운 뒤 `Public`을 켜고 부르는 rig를 다시 임포트한다.
- 노드마다 경고 `UntranslatedRigNode`를 낸다. `detail`은 까닭(대응 없음, 타입, 이어진 속성, 낡은 노드, 없는 함수, 컴파일 오류)이고 로그에 그래프와 노드의 이름이 남는다. 멈춘 rig는 경고 `RigDisabled`를 하나 더 낸다.

### 28.10 모자란 노드와 대응이 없는 노드

**CTR13d에서 Rocks에 더한 것**

| Rocks | 옮길 UE |
|---|---|
| `Compare Poses`(ControlRig 9.10절) | `Get Pose Cache Delta` |
| `Break Pose`, `Make Pose`(9.10절) | `Get Pose Cache Transform Array`, `Get Pose Cache Items`, `Create Pose Cache`. 계층이 아니라 담은 값을 다룬다 |
| `Break Transforms`, `Make Vectors`, `Break Vectors`(10.6절) | `Transform Array to SRT`, 부모 가중의 배열. 값 노드라 `For Each`로 나눌 수 없다 |
| `Find Channel`(9.4절) | 이름이 이어진 채널 노드 14개. `DisplayName` 메타데이터와 이름을 본다 |
| `Get First Child Chain`(9.7절) | `Chain Harmonics` |
| `CCDIK`의 `Limit Items`(13.7절) | `CCDIK`의 요소마다의 한도 |
| `Remove Tags`의 `Removed`(9.8절) | `Remove Metadata Tag` |

`Intersect Ray`의 비율은 `Closest Points On Rays`의 두 점에서, `Alpha Interpolate`(Quat)는 비율을 섞은 뒤 `Scale Rotation`으로 구한다. 그래서 노드를 더하지 않았다.

**대응 없음.** 표에 까닭과 함께 적는다.

| UE 노드 | 까닭 |
|---|---|
| Pose Asset 노드 13개 | Rocks에 자세 에셋이 없다 |
| `Get User Data`, `Set Shape Library from User Data`, `Shape Exists`, `Cast` | rig가 밖의 객체를 다루지 않는다 |
| `Spawn`/`Get`/`Set Component` | 요소에 붙는 컴포넌트가 없다 |
| `Length`, `Find`, `Reverse`, `Trim Whitespace`, `Split`, `Join`, `To Integer` | 글자열이 없고 이름으로 다룬다(ControlRig 10.7절). 이름에도 있는 것(`Concat`, `Replace`, `Contains`, `Starts With`, `Ends With`, `Chop`, `Left`, `Right`, `Middle`, 대소문자)과 `Pad Integer`는 옮긴다. 이름은 대소문자를 가리지 않는다 |
| `Reset Hierarchy` | 만들기 이벤트가 언제나 처음 계층에서 시작한다. 노드는 지우면 된다 |
| `Matrix` 노드 | 값 타입이 없다 |
| `Now` | 현실의 시각이라 프레임마다 결과가 달라진다 |
| 곡선 에셋을 고른 노드 | 에셋의 키를 노드에 베껴 넣으면 된다 |
| `Set Control Visibility`의 `Pattern` | 이름의 조각으로 컨트롤을 찾는다. `Get Items`와 `For Each`로 고친다 |

**건너뛰는 것**(자세에 영향이 없다): `Add Spaces`, `Set Channel Hosts`, `Get`/`Set Driven Controls`, 측정, Visual Log, `Is Asset Editor Open`(거짓), `Get Interaction`(거짓과 빈 목록), `Visual Debug` 값 노드(값은 지나간다), `Send Event`(편집기에 알릴 뿐이다).

**뜻이 조금 다른 것.** 옮기고 경고한다.

- `Set Default Parent`는 `Set Parent`다(모든 부모를 바꾸고 전역 자리를 지킨다). `Get Parent` 등의 `bDefault…`가 참이면 처음 부모를 묻는 것인데 Rocks는 지금 따르는 부모를 준다. 부모를 바꾸는 노드가 rig에 없으면 같으므로 그때는 경고하지 않는다.
- `Average Over Time`과 `Value Over Time`의 프레임 수는 60으로 나눈 초다.
- 컨트롤을 만드는 노드의 성분마다 다른 제한은 하나로 합친다(ControlRig 9.9절).
- `Import Skeleton`의 이름공간, 소켓, 가상 본은 고를 수 없다.
- 디버그 그리기의 `World Offset`이 항등이 아니면 버린다.
- 벡터의 `Make Relative`와 `Make Absolute`는 부모가 벡터다. 빼기와 더하기로 옮긴다. 사원수의 것과 `Mirror`는 부모를 `Make Transform`으로 만든다.
- 가중이 1이 아닌 `CCDIK`와 `FABRIK`: UE는 부모를 옮긴 뒤의 자세에서 요소마다 다시 섞어 끝이 가중보다 더 간다. Rocks는 사슬을 한 번 섞는다.
- 가중이 1이 아닌 지역 공간의 `Set Control Vector`와 `Set Control Rotator`: UE는 컨트롤의 값이 아니라 0에서 섞는다. 정수 컨트롤은 UE가 섞은 수를 버림하고 Rocks는 가중 0.5에서 바꾼다.
- `Multi FABRIK`: UE는 뿌리의 회전을 쓰지 않는다. Rocks에서는 뿌리도 사슬 쪽으로 돈다.
- `Spline Constraint`의 `Maximum`이 1이 아니면 UE는 `Stretched`에서 두 번 곱하고 `Front`에서는 쓰지 않는다.
- `RBF Quaternion`과 `RBF Vector` 노드 10개는 `RBF Interpolate`다. UE의 `Gaussian`은 `Radius`를 `2 × Radius²`으로 준 `Exponential`로 옮긴다(ControlRig 14.4절). 결과가 회전이나 변환이면 경고한다. UE는 섞은 회전에 항등 회전을 늘 더해, 목표 위에서도 그 회전의 절반이다. 변환의 크기도 목표에서 멀면 0으로 간다. UE의 결함이라 따르지 않는다. `Swing Angle`은 재는 각이 달라(ControlRig 14.4절) 경고한다. 두 목표가 같은 평면에서 돌 때만 같다. 적힌 목표가 64개를 넘으면 옮기지 못한다.
- `Modify Transforms`의 `Additive Global`에 부모와 자식이 함께 있으면 UE는 자식을 두 번 옮긴다.
- `Chain Harmonics`의 `Reach`와 물결을 함께 켜면 UE는 요소마다 차례로, Rocks는 사슬마다 차례로 한다.
- 스프링이 지금 값을 받으면서 목표에서 시작하는 설정, 참에서 시작하는 `Flip Flop`(UE는 언제나 거짓부터다), 제한이 없는 컨트롤의 최소와 최대를 읽는 것, 정수 컨트롤의 열거형.
- 상자와 광선의 노드는 칸의 묶음과 `Bounds`, `Ray` 노드로 옮긴다. 결과가 다르지 않다.
