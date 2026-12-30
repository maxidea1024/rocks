# 10. 기본 노드: 값

값만 다루는 노드다. 모두 `Pure`이고 [9.2절](09-HierarchyNodes.ko.md)의 규칙을 따른다. 배열을 고치는 노드만 `Execution`이다.

## 10.1 계산의 규칙

- **잘못된 계산은 0이다.** 0으로 나누기, 음수의 제곱근, 범위 밖의 `Arc Sine`은 0을 내고 `InvalidValue`를 알린다. 벡터는 한 성분이라도 틀리면 전체가 0이다. 결과가 유한하지 않으면 그 성분을 0으로 하고 `NotFinite`다. 애니메이션 그래프 13.4절과 같다. `Remap`과 `Wrap`만 다르다(10.2절).
- **0에 가깝다**는 것은 절댓값이 1e-8 이하다(UE `SMALL_NUMBER`). 벡터는 길이가 1e-4 이하면 0으로 본다. UE는 성분마다 1e-4와 견준다.
- **정수의 넘침**은 2의 보수로 감는다. 0으로 나누면 0이고, 최솟값을 −1로 나누면 최솟값이다.
- **각도**는 수학 함수에서 라디안이고 `Rotator`에서 도다. UE와 같다. 핀의 화면 이름에 단위를 적는다(`Angle (Radians)`). 바꾸는 노드가 있다.
- **비교**는 정확히 견준다. `-0`과 `0`은 같다. 가까운지는 `Nearly Equal`이 본다.
- **회전의 길이.** 입력의 사원수는 길이를 1로 맞춰 읽는다. `Quaternion` 핀의 성분 하나에만 값을 이으면 길이가 1이 아니게 되는데, 그대로 쓰면 돌린 벡터의 길이가 바뀌고 부모 기준으로 바꿨다 되돌린 값이 어긋난다. 길이가 0이면 결과는 기본값이고 `InvalidValue`다. `Transform`의 회전도 같다. UE의 `Rotate Vector`와 `Get Axis`는 맞추지 않는다.
- **차례가 있는 핀.** 회전과 변환을 잇는 노드의 핀은 `First`와 `Then`이다. 이름이 곧 차례다.

## 10.2 수와 벡터

`수`는 `Int`와 `Float`, `벡터`는 `Vec2`와 `Vec3`다. 벡터는 성분마다 한다. 핀의 기본값이 1인 것은 괄호에 적는다.

| 노드 | 타입 | 규칙 |
|---|---|---|
| `Add`, `Subtract` | 수, 벡터, `Color`, `Rotator` | 각도는 성분마다 더한다. 돌리는 것은 10.5절의 `Combine Rotations`다. 사원수를 이으면 각도로 바뀌므로 도움말에 적는다 |
| `Multiply`(`B` 1) | 수, 벡터, `Color` | |
| `Divide`(`B` 1) | 수, 벡터 | |
| `Modulo`(`B` 1) | 수, 벡터 | 나누는 수가 0 이하면 0이고 `InvalidValue`다. UE는 0에 아주 가까운 수도 0으로 본다. 부호는 나뉘는 수를 따른다 |
| `Scale`(`Factor` 1) | 벡터, `Color`, `Rotator` × `Float` | |
| `Minimum`, `Maximum` | 수, 벡터 | |
| `Clamp`(`Maximum` 1) | 수, 벡터 | 최소가 최대보다 크면 최소다 |
| `Negate`, `Absolute`, `Sign` | 수, 벡터 | `Sign`은 0이면 1이다(UE와 같다) |
| `One Minus` | `Float` | |
| `Power`(`Exponent` 1) | 수 | 정수의 음수 지수는 0이고 밑이 1이나 −1이면 그대로 계산한다(UE는 (−1)의 −5제곱을 1로 한다). 밑이 0이고 지수가 음수면 `InvalidValue` |
| `Square Root`, `Exponential` | `Float` | |
| `Floor`, `Ceiling`, `Round` | `Float`, 벡터 | `Round`는 절반을 위로 올린다. UE처럼 0.5를 더한 뒤 내리지 않는다. 2의 52제곱을 넘는 수에서 한 칸 밀린다 |
| `Floor To Int`, `Ceiling To Int`, `Round To Int`, `Truncate To Int` | `Float` → `Int` | `int32` 밖이면 가까운 끝값. UE의 `To Int`는 `Floor To Int`다 |
| `To Float` | `Int` → `Float` | 이어도 저절로 바뀌지만, `Any` 노드가 `Float`로 계산하게 할 때 쓴다 |
| `Enum To Int` | `Enum` → `Int` | |
| `Wrap`(`Maximum` 1) | `Float` | 범위 안으로 감는다. 양 끝은 그대로다. 폭이 0이면 최소다. 최소가 최대보다 크면 최소이고 `InvalidValue`다 |
| `Remap`(두 `Maximum`이 1) | `Float`, 벡터 | `Clamp` 핀(거짓). 들어오는 폭이 0인 성분은 나가는 최소이고 `InvalidValue`다. 나머지 성분은 그대로 계산한다. UE는 벡터의 한 성분만 폭이 0이어도 전체를 최소로 한다 |
| `Lerp`(`B` 1) | `Float`, 벡터, `Color`, `Quaternion`, `Transform` | 회전과 변환의 `B`는 항등이다. 비율을 자르지 않는다. 회전은 짧은 쪽의 slerp이고, 두 회전이 가까워도 비율이 0에서 1 밖이어도 각이 비율에 비례한다. UE는 약 1.6° 안에서 선형으로 섞어 비율이 크면 어긋난다. 각도를 이으면 사원수로 바뀌어 섞인다 |
| `Sum`, `Average` | 배열의 `Int`, `Float`, 벡터 | 비면 0이고 알리지 않는다(UE의 평균은 경고한다). 정수의 평균은 버린다. 실수의 합이 `Float`를 넘치면 평균도 0이고 `NotFinite`다 |
| `Math Constant` | `Float` | 열거형 핀으로 고른다: `Pi`, `Half Pi`, `Two Pi`, `E` |

`Int`와 `Float`를 섞으면 `Float`로 계산한다(8.6절). 예: `For Loop`의 `Index`를 4나 `Int` 변수로 나눠 `Float` 핀에 이으면 0, 0.25, 0.5다. 이어진 것이 모두 `Int`일 때만 정수의 나눗셈이다. 이어진 것이 `Index`뿐이고 핀에 0.5를 적었으면 `Int`로 정해져 오류다. 오류의 글이 `To Float`를 쓰라고 알린다.

범위의 한도가 NaN이면 값을 그대로 내지 않고 `NotFinite`를 알린다. NaN은 게임이 넣은 변수로만 들어온다.

## 10.3 삼각 함수와 벡터

| 노드 | 규칙 |
|---|---|
| `Sine`, `Cosine`, `Tangent`, `Arc Sine`, `Arc Cosine`, `Arc Tangent`, `Arc Tangent 2` | 라디안 |
| `To Degrees`, `To Radians` | `Float`, `Vec3` |
| `Law Of Cosines` | 세 변 → 세 각과 `Valid`. 삼각형이 아니면 거짓이고 알리지 않는다 |
| `Dot` | 벡터, `Quaternion` → `Float` |
| `Cross` | `Vec3` |
| `Length`, `Length Squared`, `Distance` | 벡터 → `Float` |
| `Normalize` | 벡터, `Quaternion`. 길이가 0이면 0벡터(사원수는 항등)이고 `InvalidValue` |
| `Set Length`(1) | 벡터. 길이가 0이면 0벡터이고 `InvalidValue` |
| `Clamp Length`(최대 1) | 벡터. 범위 안이면 그대로다. 0벡터는 최소가 0보다 클 때만 `InvalidValue`다. UE는 늘 알리는데, 쉬는 자세의 0벡터는 잘못이 아니다. 음수인 한도는 0이고, 최소가 최대보다 크면 최소다 |
| `Reflect Vector`(법선 X) | `Vec3`를 법선으로 뒤집는다. UE `Mirror`. 법선의 길이가 0이면 0벡터이고 `InvalidValue` |
| `Angle Between` | `Vec3` 둘 → 라디안. 길이가 0인 것이 있으면 0이고 `InvalidValue` |
| `Is Parallel`, `Is Orthogonal` | `Vec3` 둘과 `Tolerance`(0.0175) → `Bool`. 허용치는 어긋난 각의 sin이고 기본은 약 1°다. UE도 약 1°로 견주지만 핀이 없다 |
| `Bezier` | 점 넷과 비율 → 자리와 접선. UE 노드는 낡았지만 척추와 꼬리를 휘는 데 흔해 둔다. 점 넷을 묶는 타입은 두지 않는다. 점이 겹쳐 방향이 없으면 접선은 0벡터이고 알리지 않는다(UE와 같다) |

## 10.4 참·거짓, 비교, 상수, 나누기

| 노드 | 규칙 |
|---|---|
| `Not`, `And`, `Or`, `Xor`, `Nand` | 두 입력을 모두 계산한다 |
| `Any True`, `All True` | 배열. 비면 `Any`는 거짓, `All`은 참이다(UE와 같다) |
| `Equal`, `Not Equal` | `PoseItem`을 뺀 모든 타입. 사원수는 부호가 다르면 다르다 |
| `Less`, `Less Equal`, `Greater`, `Greater Equal` | 수 |
| `Nearly Equal` | `Float`, 벡터, `Rotator`, `Quaternion`, `Transform`, `Color`. `Tolerance`의 기본은 1e-4. 각도는 한 바퀴를 돌아도 같고(0도와 360도), 사원수는 부호가 반대여도 같다. 1e-8보다 작거나 음수인 허용치는 1e-8이다(UE는 음수면 경고한다) |
| `Constant` | `[Type]`. 적은 값을 그대로 낸다. 같은 값을 여러 곳에 줄 때 쓴다. 배열과 열거형도 된다 |
| `Make Vector 2D`, `Make Vector`, `Make Rotator`, `Make Transform`, `Make Color` | 성분 → 값 |
| `Break Vector 2D`, `Break Vector`, `Break Rotator`, `Break Transform`, `Break Color` | 값 → 성분. `Transform`은 이동, 회전, 크기 |

- `Constant`는 컴파일러의 노드다(8.5절). 명령을 내지 않고 프로그램의 상수가 된다. 핀에 다른 노드를 이으면 처음 쓸 때의 값을 담는다. 속성은 `Get Variable`의 타입 부분과 같다.
- `Make`와 `Break`는 핀의 타입이 정해져 있어 `Any` 노드의 앞뒤에서 타입을 정하는 일도 한다.
- `Int`를 열거형으로 바꾸는 노드는 두지 않는다. 값이 그 열거형에 없을 수 있다. `Select`로 상수를 고른다.

## 10.5 회전, 변환, 도형

| 노드 | 규칙 |
|---|---|
| `Combine Rotations`, `Combine Transforms` | `First`를 먼저, `Then`을 나중에 한다. 9.3절의 `Offset`이 `First`다 |
| `Inverse` | `Quaternion`, `Transform`. `Combine Transforms`로 원래 변환 뒤에 하면 항등이다. 크기가 0인 축은 0이다. UE는 세 축이 모두 0이면 항등을 내고, 거울인(음수인 크기가 홀수 개) 변환의 회전을 거꾸로 돌린다 |
| `Make Relative`, `Make Absolute` | `Vec3`, `Quaternion`, `Transform`: 부모 기준으로, 부모에서 global로. 부모의 핀은 `Transform`이고, `Quaternion`은 부모의 회전만 본다. 크기가 0인 축은 0이다. 아래의 "0과 음수인 크기"를 본다 |
| `Axis Angle To Rotation`(축 X), `Rotation To Axis Angle` | 라디안. 축의 길이가 0이면 항등이고 `InvalidValue`. 나오는 각은 −π보다 크고 π 이하다. 돌지 않으면 축 X와 0이다 |
| `Euler To Rotation`, `Rotation To Euler` | `Rotator`와 `RigRotationOrder` |
| `Rotation Between` | 벡터 둘의 가장 짧은 회전. 반대 방향이면 수직인 축 하나를 늘 같은 것으로 고른다(UE와 같은 축). UE는 약 1.4e-4 라디안 안이면 반대 방향으로 보고, 여기는 1e-8까지 정확히 돌린다. 길이가 0인 것이 있으면 항등이고 `InvalidValue` |
| `Look Rotation` | X축이 벡터를 보고 roll은 0이다. 벡터의 길이가 0이면 항등이고 `InvalidValue`(UE `FromXVector`) |
| `Rotate Vector`, `Unrotate Vector` | `Vec3`와 `Quaternion` |
| `Transform Point`, `Transform Vector`, `Inverse Transform Point`, `Inverse Transform Vector` | `Transform`. 축마다 크기가 다르고 돌아가 있으면 `Inverse`를 거친 것은 정확한 역이 아니다. 그래서 따로 둔다 |
| `Get Axis` | `Quaternion`, `Transform`의 축 하나. `RigAxis`(X, Y, Z와 반대쪽) |
| `Swing Twist`(축 X) | 축을 도는 `Twist`와 나머지인 `Swing`으로 나눈다. `Twist`를 먼저, `Swing`을 나중에 하면 원래 회전이다. 축과 직각으로 반 바퀴 돌아 몫을 정할 수 없으면 모두 `Swing`이다 |
| `Scale Rotation`(1) | 짧은 쪽으로 잰 각(−π에서 π)을 배로 한다. 0이면 항등이고 −1이면 거꾸로다. UE는 `w`가 음수인 회전을 긴 쪽으로 재어, 같은 방향을 어떻게 적었는지에 따라 결과가 다르다 |
| `Mirror` | `Vec3`, `Quaternion`, `Transform`. 거울 축(X), 뒤집을 축(Z), 기준 변환. `Vec3`는 자리로 본다. `Quaternion`은 기준의 회전만 본다. 축의 `Negative`는 같은 축이다 |
| `Accumulate Transforms` | `Transforms[]`, `Parent Indices[]`, `Root`, `To Global`(참) → `Results[]` |
| `Clamp Spatially` | `Vec3`, `Transform`. 모양(평면, 원통, 구, 캡슐), 축(X), 최소, 최대(100), 기준 변환. 아래에 적는다 |
| `Intersect Ray Plane` | 시작과 방향, 평면의 점과 법선 → 자리, 거리, `Hit`. 나란하거나 뒤쪽이면 거짓 |
| `Closest Points On Rays` | 두 반직선 → 가장 가까운 두 점과 거리. UE는 양쪽으로 뻗은 선으로 보고 가운데 점 하나를 준다 |
| `Distance To Plane` | 가장 가까운 점과 부호 있는 거리 |
| `Bounds Of Points` | 점의 배열 → 최소, 최대, 중심, 크기. 비면 모두 0 |
| `Transform Bounds` | 최소와 최대, `Transform` → 옮긴 상자를 감싸는 최소와 최대. 최소가 최대보다 큰 성분은 바꿔 읽는다. 아래의 두 노드도 같다 |
| `Is In Box`, `Distance To Box` | `Point`, `Minimum`, `Maximum`. 안이면 거리는 0이다 |
| `Axes To Rotation` | `X`, `Y` → 회전. `X`는 그대로, `Y`는 직각으로 맞춘다. 나란하면 `X`만 맞추고 `InvalidValue` |

- **0과 음수인 크기.** 변환을 곱하거나 부모 기준으로 바꾸는 노드는 행렬을 거치지 않고 이동, 회전, 크기를 따로 곱한다. 계층의 부모와 같은 계산이다(`RigTransformMath.h`, 2.3절). UE는 축마다 크기가 다른 거울에서 곱과 역이 어긋나고, 음수인 크기와 0인 크기가 섞이면 회전을 항등으로 잃거나 부모를 무시한다.
- **차례.** UE의 변환 곱(`A * B`)은 `A`가 먼저이고 사원수의 곱은 `B`가 먼저다. 그래서 `Multiply`라는 이름을 쓰지 않는다. UE rig를 가져올 때(CTR13) 사원수의 곱은 핀을 바꿔 잇는다.
- **`Accumulate Transforms`**: 부모의 번호가 비면 바로 앞이 부모다. −1은 `Root`가 부모다. 자기나 뒤의 번호면 `Root`로 보고 `InvalidValue`를 알린다(UE는 알리지 않는다). 번호의 수가 변환의 수와 다르면 빈 배열을 내고 `InvalidValue`를 알린다. `To Global`이 거짓이면 global을 받아 local을 낸다. 쓸 수 없는 항목(유한하지 않거나 회전의 길이가 0)은 부모와 같은 자리로 본다. 원점으로 두면 그 자식이 모두 원점으로 튄다. local을 낼 때는 그 항목의 자식도 항등이다.
- **상자와 반직선**은 값 타입을 두지 않는다. 상자는 최소와 최대, 반직선은 시작과 방향인 `Vec3` 둘이다. UE의 상자 노드 열한 개 가운데 나머지(밀기, 넓히기, 부피 등)는 벡터의 셈으로 된다.
- **`Clamp Spatially`**: 평면은 축을 따라 잰 자리를, 원통은 축까지의 거리를, 구는 원점까지의 거리를 최소와 최대 사이로 한다. 최대가 최소 이하면 최대가 없다. 캡슐은 밖으로 밀어내기만 하고, 최소가 반지름, 최대가 끝에서 끝까지의 길이다. 길이가 지름보다 짧으면 구다. UE와 다른 것은 넷이다.
  - 거리의 최소가 음수면 0으로 본다. UE는 최소와 최대가 모두 음수인 원통에서 자리를 반대쪽으로 넘긴다.
  - 평면은 최대가 0 이하여도 최대다. UE는 최대가 없는 것으로 보아 축의 음수 쪽에 둔 한도가 듣지 않는다. 거리는 최대가 0 이하면 최소 이하이므로 최대가 없다.
  - 축이나 원점에 놓인 점도 정한 방향으로 밀어낸다. UE는 그대로 두어 물체 속에 남는다.
  - 고치지 않은 자리는 기준 변환을 오가지 않고 그대로 낸다.
- **`Transform`의 `Clamp Spatially`**는 자리만 고친다.
- **행렬**은 두지 않는다. `Axes To Rotation`이 대신한다.

## 10.6 배열

번호가 음수면 뒤에서 센다: −1은 마지막이다(UE와 같다). 그래도 밖이면 `IndexOutOfRange`이고, 읽으면 기본값, 쓰면 아무것도 하지 않는다. 반복에서 `Index − 1`은 첫 차례에 마지막 원소가 된다. 도움말에 적는다. 고치는 노드의 배열은 `InOut`이다.

| 노드 | 종류 | 규칙 |
|---|---|---|
| `Make Array` | 값 | 속성에 원소의 수(1에서 64, 처음 2) |
| `Array Length`, `Is Array Empty` | 값 | |
| `Get At Index` | 값 | |
| `Find In Array` | 값 | → `Index`, `Found`. 없으면 −1 |
| `Slice` | 값 | `Start`, `Count`(1). 배열을 넘는 만큼은 자른다. `Start`가 길이와 같으면 빈 배열이고, 그보다 멀면 `IndexOutOfRange`다. `Count`가 0 이하면 빈 배열이다 |
| `Reversed Copy`, `Join Arrays` | 값 | |
| `Unique` | 값 | 처음 나온 것만 남긴다 |
| `Intersection`, `Exclude` | 값 | `A`에서 `B`에 있는 것, 없는 것. 겹친 것은 한 번만 |
| `Difference` | 값 | 한쪽에만 있는 것. `A`의 것, `B`의 것의 차례. 겹친 것은 한 번만 |
| `Break Transforms` | 값 | 변환의 배열 → `Translations`, `Rotations`, `Scales` |
| `Make Vectors`, `Break Vectors` | 값 | `X[]`, `Y[]`, `Z[]` ↔ 벡터의 배열. 묶을 때 짧은 배열에 없는 성분은 0이다 |
| `Set At Index` | 실행 | |
| `Add To Array` | 실행 | → `Index`. 더하지 못했으면 −1 |
| `Insert Into Array` | 실행 | 그 번호의 앞에 넣는다. 음수는 뒤에서 세므로 −1은 마지막 원소의 앞이다. 밖이면 가까운 끝이다 |
| `Remove From Array` | 실행 | 번호로 지운다 |
| `Append`, `Set Array Length`, `Fill Array`, `Clear Array`, `Reverse Array` | 실행 | `Fill`은 길이와 값을 받는다. 길이가 음수면 `InvalidValue`, 배열의 한도를 넘으면 `LimitExceeded`이고 아무것도 하지 않는다. 한도를 명령으로 세기 전에 보므로 rig가 멈추지 않는다. 늘어난 자리는 타입의 기본값이다 |

- **받는 타입.** 모든 타입이다. 견주는 노드(`Find In Array`, `Unique`, `Intersection`, `Exclude`, `Difference`)는 `PoseItem`을 뺀다. 요소로 찾는 것은 `Find Pose Item`이다.
- UE의 `Difference`도 양쪽을 모두 낸다. 이름만 보고 앞의 것에서 뒤의 것을 뺀 것으로 알기 쉬워 `Exclude`를 따로 둔다. `Union`은 `Join Arrays`와 `Unique`다. `Clone`은 필요하지 않다. 값 노드의 결과는 늘 새 배열이다.
- **같은지**는 `Equal`과 같다. UE는 32비트 해시만 견주므로 드물게 다른 값을 같다고 본다. 여기서는 해시로 후보를 고른 뒤 `Equal`로 견준다(`RigValueSet`). 해시는 성분마다 구하고 `-0`을 `0`으로 본다. `Element`는 키만 본다. NaN이 든 값은 무엇과도 같지 않아 늘 새것이다. 표는 `context.Scratch`에 둔다. 원소의 수에 따라 길을 나누지 않는다. `Find In Array`는 하나만 찾으므로 앞에서부터 견준다.
- **비용.** 값 노드는 배열을 복사한다. 큰 배열을 반복 안에서 고칠 때는 실행 노드를 쓴다. 배열 노드와 배열을 받는 셈(`Sum`, `Average`, `Any True`, `All True`, `Bounds Of Points`, `Accumulate Transforms`)은 다룬 만큼을 명령으로 센다(7.6절).

## 10.7 이름

글을 견줄 때는 이름과 같이 영문자의 대소문자를 구별하지 않는다.

| 노드 | 규칙 |
|---|---|
| `Concat Names` | `A` 뒤에 `B` |
| `Append Number` | `Name`, `Number`, `Digits`(1) → `Name`. 모자란 자리는 0으로 채운다. 예: `finger`, 3, 2 → `finger03`. 음수는 앞에 `-`를 붙인다. `Digits`는 0에서 10으로 자른다 |
| `Replace In Name` | `Name`에서 `Old`를 `New`로. `Match`(9.7절): `Anywhere`면 모두, `Start`와 `End`면 그 자리만. `Old`가 비면 그대로다. 넣은 글에서는 다시 찾지 않는다 |
| `Truncate Name` | `Count`(1) 글자를 뗀다. `From End`(참)가 거짓이면 앞에서 뗀다 → `Result`, `Removed`. `Count`가 0 이하면 그대로다. 뗀 글이 이름이 될 수 없으면(`finger_7`에서 `_7`) `Removed`는 빈 이름이고 오류가 아니다 |
| `Name Starts With`, `Name Ends With`, `Name Contains` | 찾는 글이 비면 참이다 |
| `Is Name Empty` | |
| `Get Number Suffix` | 글의 끝에 이어진 숫자 → `Number`, `Found`. 예: `finger_12`와 `finger12`는 12, `finger03`은 3. `int32`를 넘으면 `Found`가 거짓이다. 없으면 `Number`는 0이다(UE는 −1) |

- **빈 이름은 빈 글이다.** 이름 풀은 빈 이름을 "None"으로 적지만 노드는 그렇게 보지 않는다. 결과가 이름이 될 수 없는 글(예: `_7`)이면 `InvalidValue`이고 빈 이름이다.
- 글자는 UTF-8의 코드 포인트로 센다.
- 바뀌지 않은 이름은 다시 만들지 않고 그대로 낸다. 노드가 만들 수 있는 길이보다 긴 이름도 지나간다.
- **한도**(CTRD19). 이름 풀의 이름은 지워지지 않고 엔진 전체에 한도가 있다(기본 65,536개, 16MB). 잘못 만든 rig 하나가 매 프레임 새 이름을 만들어 풀을 채우면 엔진의 다른 곳이 이름을 만들지 못한다. 그래서 셋을 둔다. 넘으면 `LimitExceeded`이고 빈 이름이다.

| 한도 | 값 |
|---|---|
| 노드가 만드는 이름 하나의 길이 | 255바이트 |
| 모든 rig의 노드가 함께 새로 만드는 이름 | 16,384개 |
| 인스턴스 하나가 만들기가 아닌 이벤트에서 새로 만드는 이름 | 만들기 한 번에 1,024개 |

- 이미 있는 이름은 세지 않는다. 여러 스레드가 같은 새 이름을 함께 만들어도 한 번만 센다(`RigNameBudget::FindOrMake`). 같은 rig의 둘째 캐릭터는 첫 캐릭터가 만든 이름을 쓰므로 캐릭터의 수만큼 늘지 않는다. 만들기 이벤트에 인스턴스의 한도를 걸지 않는 까닭도 이것이다. 걸면 깃털 5,000개를 만드는 rig의 첫 캐릭터만 실패한다.
- **비용.** 이름 풀은 잠금 하나를 지난다. 캐릭터 수백이 매 프레임 이름을 만들면 서로 기다린다. 그래서 이름 노드는 앞의 입력과 결과를 상태에 기억하고(`Cache`, 4.4절), 입력이 같으면 풀에 가지 않는다. 실패한 결과는 기억하지 않으므로 고칠 때까지 매번 알린다. 풀에 갈 때마다 명령 64개로 센다(7.6절).
- **대소문자.** 이름은 대소문자를 구별하지 않는다. 이름 노드의 결과와 대소문자만 다른 이름이 이미 있으면 그 이름을 낸다. 견주는 결과는 같고 화면에 보이는 글만 다를 수 있다. 글을 그대로 옮겨야 하는 노드(`Get Animation Attribute`, 17.7절)만 글까지 같은 이름을 찾거나 만든다(`RigNodeContext::MakeExactName`).
- 글자열 타입과 그 노드는 두지 않는다(3.1절). 숫자를 이름에 붙이는 일은 `Append Number`가 한다.

## 10.8 시간과 곡선

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Delta Seconds` | → `Seconds` | |
| `World Seconds` | → `Seconds` | 벽시계의 날짜와 시각은 두지 않는다. 같은 입력에 같은 결과를 내지 못한다 |
| `Ease` | `Value`, `Type`(`Cubic In Out`) → `Result` | `Value`를 0에서 1로 자른다. 0과 1에서는 어느 종류나 0과 1이다. 종류는 UE와 같은 서른한 가지(`RigEaseType`): 직선, 그리고 열 계열(2차에서 5차, 사인, 원, 지수, 탄성, 뒤로, 되튐)마다 셋(`In`, `Out`, `In Out`) |
| `Evaluate Curve` | `Value` → `Result` | 속성에 곡선 |

**곡선은 노드의 속성에 바로 담는다**(CTRD20). 에셋을 가리키면 rig에 의존 에셋이 생기고, `ControlRig` 모듈이 에셋을 여는 일을 해야 한다. UE도 `FRuntimeFloatCurve`로 담는 것이 기본이다. 여러 rig가 함께 쓸 곡선은 함수(CTR8)로 나눈다.

- 속성의 타입은 `TangentCurve`이고 처음은 (0, 0)에서 (1, 1)까지의 직선이다. 기본값과 같은 속성은 적지 않으므로, 읽을 때 곡선이 없으면 이 직선이다. 키를 모두 지운 곡선은 적히고, 곡선의 `defaultValue`(적지 않았으면 0)를 낸다.
- 읽을 때 키를 설정의 배열로 옮기고 `EvaluateTangentCurveKeys`로 계산한다. 설정은 소멸자가 없어야 해서 곡선 객체를 둘 수 없다. 이 길은 곡선의 검사를 거치지 않으므로, 시간이 유한하고 오름차순인지, 값과 접선과 가중이 유한한지, 열거형이 아는 값인지를 읽는 함수가 보고 아니면 로드를 거절한다. 키는 65,536개까지다.
- 곡선은 `float`로 계산한다. `float`에 들지 않는 입력은 가장 큰 값으로 자른다. 결과가 유한하지 않으면 0이고 `NotFinite`다.
- UE의 두 노드에 있는 입력과 출력의 범위 핀은 `Remap`으로 대신한다. UE는 입력을 0에서 1로 자르고, 여기는 곡선의 끝 값을 이어 쓴다.

## 10.9 난수와 소음

| 노드 | 핀 | 규칙 |
|---|---|---|
| `Random` | `[Type]`(`Int`, `Float`, `Vec3`). `Seed`, `Minimum`, `Maximum`(1), `Hold Seconds` → `Value` | |
| `Noise` | `[Type]`(`Float`, `Vec3`). `Value`, `Speed`(0.1), `Frequency`(1), `Minimum`(−1), `Maximum`(1) → `Result` | `Vec3`이면 앞의 셋이 `Vec3`이고 최소와 최대는 `Float`다 |

**`Random`**

- `Hold Seconds` 동안 같은 값을 준다. 0이면 매번 새로 뽑고, 음수면 처음 값을 계속 쓴다(UE와 같다). `deltaSeconds`가 0인 실행에서는 앞의 값을 그대로 준다(4.4절). NaN이면 알리고 음수로 본다.
- 씨앗이 바뀌면 그 자리에서 처음부터 다시 뽑는다. UE는 앞의 값을 다 쓸 때까지 기다린다.
- **건너뛰어도 상태를 지킨다**(`Kept`, 4.4절). 땅에 닿은 프레임에만 도는 `Random`이 매번 첫 수를 내지 않는다.
- 반복 안에서는 차례를 씨앗에 섞는다. 겹친 반복에서도 바깥과 안쪽의 차례가 같으면 언제나 같은 수열이다(`IterationKey`, 7.5절). 손가락 다섯이 같은 값을 받지 않는다. UE는 씨앗을 손으로 바꿔야 한다.
- `Int`는 두 끝을 모두 낸다. `Float`는 `double`로 뽑고 최대는 내지 않는다. 최소가 최대보다 크면 둘을 바꾸고, 같으면 그 값이다. 유한하지 않은 범위면 0이고 `NotFinite`다.
- 뽑는 법은 `RandomStream`이다. 같은 씨앗이면 어느 기계에서나 같다. UE의 수와는 다르다.
- 캐릭터마다 다르게 하려면 변수로 씨앗을 준다. 인스턴스가 씨앗을 따로 갖지 않는다.

**`Noise`**

- `PerlinNoise1D(Value × Frequency + 쌓인 시간)`이다. 시간에 `Speed`를 곱해 쌓는다. 자리는 `double`로 쌓고 소음의 주기(256)로 감은 뒤 `float`로 넘긴다. 오래 켜 둔 게임에서 소음이 계단이 되지 않는다.
- −1에서 1인 소음을 최소와 최대 사이로 옮긴다. 범위를 넘지 않는다. UE는 절반을 넘어 나간다.
- `Vec3`은 성분마다 다른 자리를 읽는다. UE는 세 성분의 값과 속도가 같으면(기본값이 그렇다) 함께 움직인다.
- 상태는 `Kept`다.

## 10.10 만들지 않거나 미루는 것

| UE | 어디로 |
|---|---|
| `Toggled`, `Flip Flop`, `Once`, `Run Once`, `Timer`, `Time Loop` | 시간에 따라 바뀌는 노드와 함께 CTR7(14.3절) |
| `Damp`, `Spring Damp` | CTR7의 `Damp`와 `Spring Interpolate`(14.3절) |
| `RBF Interpolate`, `Spherical Pose Reader`, `Chain Info`, `Slide Chain`, `Modify Transforms`, `Multi FABRIK`, `Item Harmonics` | 13장과 14장(CTR7) |
| `Frames To Seconds`, `Seconds To Frames` | 프레임 비율이 rig의 입력이 아니다. 나눗셈으로 된다 |
| `Matrix`, `Box`, `Ray`, `Euler Transform`의 타입 | 10.5절 |
| `String`의 노드, `Int To Name`, `Is Name Valid` | 10.7절. `Append Number`, `Is Name Empty` |
| `Vector From Float`, `Color From Float`, 변환과 이동·회전·크기를 묶고 푸는 노드 | `Make`와 `Break` |
| `Is Nearly Zero` | `Nearly Equal`에서 `B`를 비워 둔다 |
| `Transform Array To SRT` | `Break Transforms`(10.6절). UE에서는 값 노드라 `For Each`로 나눌 자리가 없다 |
| `Get Absolute Time`, `Now` | `World Seconds`. 벽시계는 두지 않는다 |
| 열거형과 곡선의 상수 노드 | `Constant`, `Evaluate Curve`의 속성 |
| `Cast Object`, `Make Struct`, `Break Struct` | 그 타입이 없다 |
| `Cast Int To Enum` | 10.4절 |
| `Is Host Being Debugged` | 결과가 편집기에서만 달라지는 rig를 만들게 된다 |

## 10.11 시험

- **노드마다** 보통 값 하나, 경계 값, 틀린 입력 하나를 넣고 값과 오류를 함께 본다. 등록한 노드의 목록과 시험한 노드의 목록을 견줘 빠진 것이 있으면 실패한다.
- **타입마다.** `Any` 노드와 `[Type]` 노드는 받을 수 있는 타입을 모두 돈다.
- **UE와 견주기.** 수학 노드는 UE 함수의 식을 옮긴 참조 구현과 무작위 값으로 견준다. 일부러 다른 것은 표에 적힌 것뿐이다.
- **계층.** 무작위 계층과 무작위 쓰기를 단순한 모형과 견준다. `Initial`, 컨트롤(읽은 값이 쓴 값인지), 가중, 자식을 두고 옮기기, 여럿을 함께 쓰기를 모두 섞는다.
- **만들기.** 이벤트를 두 번 돌려 결과가 같은지, 정방향에서 거절하는지, 이름이 겹칠 때의 번호.
- **배열.** 노드마다 모든 타입을 번호의 목록으로 적은 단순한 모형과 무작위로 견준다. `-0`과 NaN, 길이의 한도, 할당 실패 뒤에 앞의 값이 남는지, 긴 배열을 도는 반복이 명령의 한도에 걸리는지.
- **이름.** `Append Number`와 `Get Number Suffix`의 왕복, 빈 이름, 세 한도, 같은 입력에서 풀에 가지 않는지.
- **할당.** 두 번째 실행부터 할당이 없는지를 노드마다 본다. 배열의 할당이 하나씩 실패할 때 앞의 값이 남는지.
- **문서에서 끝까지.** 단계마다 문서 하나를 컴파일해 실행한다. 두 발의 FK와 IK 바꾸기, 손가락 반복, 거울 rig, 표정의 커브, 손에 붙는 무기를 만든다.
