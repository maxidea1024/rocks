# 15. 스플라인 노드

CTR7h다. UE `ControlRigSpline` 플러그인의 노드 가운데 낡지 않은 것에 대응한다. 사슬 핀, 짝이 되는 배열, 가중의 규칙은 13.3절, 곡선에 사슬을 놓는 규칙은 14.1절이다.

## 15.1 스플라인은 변환의 배열이다

값에 새 타입을 더하지 않는다. `Make Spline`이 조절점에서 곡선을 만들어 고르게 자른 **표본**을 `Spline[]`(Transform의 배열)로 내고, 나머지 노드는 이 배열만 읽는다(CTRD46). UE에서 스플라인을 읽는 노드도 표본만 읽는다(`FControlRigSpline::TransformAtParam`). 차이는 그 표본이 숨은 공유 객체인지 보이는 배열인지다.

- 배열이라 변수에 담고, 원소를 고치고, 이벤트 사이에 넘길 수 있다. 요소들의 변환을 모은 배열도 그대로 스플라인이다(꺾은 선).
- 이웃한 표본 사이는 직선이다. 자리와 크기는 직선으로, 회전은 slerp로 섞는다.
- `U`는 배열의 번호를 0에서 1로 적은 것이다. 표본은 조절점 사이마다 같은 수라, 길이를 제한하지 않은 열린 `Hermite`에서 `U`가 `i / (점의 수 − 1)`이면 정확히 `i`번 점이다.
- 빈 배열은 `InvalidValue`다(디버그 노드인 `Draw Spline`은 그리지 않을 뿐이다). 표본이 하나거나 자리가 모두 겹치면 그 자리의 값이고 접선은 회전의 X축이다. 길이가 있어야 하는 사슬 노드는 `InvalidValue`다.
- 닫힌 스플라인은 마지막 표본의 자리가 첫 표본과 같다. 따로 적는 표시는 없다. 두 자리가 같으면 읽는 노드는 이음매에서 양쪽 마디를 이웃으로 본다.

## 15.2 노드

| 노드 | 핀 |
|---|---|
| `Make Spline` | 값 노드. 속성 `Point Type`(`Transform` 기본, `Vec3`), `Spline Type`(`Hermite` 기본, `B-Spline`), `Closed`(거짓), `Frames`(`Up Axis` 기본, `Carried`), `Limit Length`(거짓). `Points[]`, `Samples Per Segment` 16(1–64), `Limit Length`면 `Rest Points[]`, `Compression` 0, `Stretch` 0 → `Spline[]` |
| `Sample Spline` | 값 노드. 속성 `Ratio By`(`Parameter` 기본, `Length`), `Up Kind`(`Spline` 기본, `Direction`, `Position`). `Spline[]`, `Ratio`, `Primary Axis`(1,0,0), `Secondary Axis`(0,0,1), `Up Kind`가 `Spline`이 아니면 `Up`(0,0,1)과 `Roll` 0(도) → `Transform`, `Tangent`, `U`, `Length` |
| `Closest On Spline` | 값 노드. `Spline[]`, `Position` → `U`, `Closest Position`, `Distance`, `Length` |
| `Spline Length` | 값 노드. `Spline[]` → `Length` |
| `Fit Chain On Spline` | `Fit Chain On Curve`(14.1절)에서 네 점과 `Samples` 대신 `Spline[]`을 받는다. `Initial Lengths`(참)가 더 있다 |
| `Spline Constraint` | `Items[]`, `Spline[]`, 속성 `Alignment`(`Stretched` 기본, `Front`)와 `Ratio By`(`Parameter` 기본, `Length`), `Minimum` 0, `Maximum` 1, `Primary Axis`(1,0,0), `Secondary Axis`(0,0,1), `Initial Lengths`(참), `Weight` 1, `Move Children` |
| `Points From Chain` | 값 노드. 속성 `Closed`(거짓). `Items[]`, `Count` 4, `Initial` → `Points[]`(Transform) |
| `Draw Spline` | 디버그 실행 노드(9.11절). `Spline[]`, `Color`, `Thickness`, `Space`, `Enabled` |

`Fit Chain On Spline`, `Spline Constraint`, `Points From Chain`의 `Items[]`는 사슬이다. 하나라도 틀리면 아무것도 하지 않는다(13.3절).

UE와의 대응이다. 가져오는 도구(CTR13)도 이 표를 따른다.

| UE | 여기 |
|---|---|
| `Spline From Points`, `Spline From Transforms` | `Make Spline`의 `Point Type`. UE는 이 노드가 돌 때마다 스플라인을 비워, 여기 적은 `Compression`과 `Stretch`는 아래의 노드로 점을 바꿀 때만 듣는다 |
| `Set Spline Points`, `Set Spline Transforms` | `Make Spline`에 지금 점을 `Points[]`로, `Limit Length`를 켜고 처음 점을 `Rest Points[]`로. 처음 점은 만들기 이벤트에서 변수에 담는다 |
| `Position From Spline`, `Tangent From Spline`, `Transform From Spline`, `Get Length At Param Of Spline` | `Sample Spline` |
| `Transform From Spline (with UpVector)` | `Sample Spline`의 `Up Kind`를 `Direction`으로, `Secondary Axis`를 (0,1,0)으로 |
| `Parameter At Length Percentage` | `Sample Spline`의 `Ratio By`를 `Length`로 하고 `U`를 읽는다 |
| `Get Length Of Spline`, `Closest Parameter From Spline`, `Draw Spline` | `Spline Length`, `Closest On Spline`, `Draw Spline` |
| `Fit Chain on Spline Curve`, `Spline Constraint` | `Fit Chain On Spline`, `Spline Constraint` |
| `Fit Spline Curve on Chain` | `Points From Chain`을 `Make Spline`에 잇는다 |

## 15.3 `Make Spline`

- **`Hermite`**는 점을 지난다. 점 `i`의 접선은 `(점[i+1] − 점[i−1]) / 2`이고, 열린 곡선의 끝에서는 이웃 하나와의 차이다(UE와 같다). 조절점이 둘씩 겹치면 그 점의 너머로 나갔다 돌아온다.
- **`B-Spline`**은 고른 3차다. 열린 것은 처음과 끝 점에 닿고 사이의 점은 끌어당기기만 한다. 점이 넷보다 적으면 차수를 `점의 수 − 1`로 낮춘다. 닫힌 것은 점이 셋이어도 3차이고, `U`가 `i / 점의 수`인 자리는 `(점[i−1] + 4 점[i] + 점[i+1]) / 6`이다.
- 점은 열린 곡선에서 둘, 닫힌 곡선에서 셋이 있어야 한다. 모자라면 `InvalidValue`다. UE는 넷이다. 점은 256개까지, 표본은 4097개까지이고 넘으면 `LimitExceeded`다. 표본마다 명령 하나를 쓴다.
- 표본의 수는 `구간의 수 × Samples Per Segment + 1`이다. 구간은 열린 곡선에서 `점의 수 − 1`, 닫힌 곡선에서 점의 수다. UE는 1을 더하지 않고 닫힌 곡선도 하나 모자란 구간으로 세어, 표본이 조절점을 비켜 간다.
- 표본에 딸린 회전과 크기는 `U × 구간의 수`가 든 두 조절점의 것을 섞은 것이다. 닫힌 곡선은 마지막 점과 첫 점 사이도 섞는다. UE는 자리와 회전의 구간을 다르게 세어 닫힌 곡선에서 회전이 어긋난다. `Vec3`면 회전은 항등이고 크기는 1이다. UE의 크기는 늘 1이다.
- **접선**은 곡선의 식에서 구한다. 0이면 뒤에서 가장 가까운 0이 아닌 접선, 없으면 앞의 것이다. 닫힌 곡선의 마지막 표본은 첫 표본의 것이다. 점이 모두 겹치면 섞은 회전의 X축이다.
- **표본의 틀.** X축은 접선이다. 나머지는 `Frames`가 정한다.
  - `Up Axis`는 섞은 회전의 Y축을 접선에 수직으로 눕힌 것이 Y축이다(UE와 같다). 굴림을 조절점마다 정할 수 있다. 접선이 그 Y축을 지나면 틀이 반 바퀴 돈다. 정확히 나란하면 섞은 회전의 X축을 접선으로 가장 짧게 돌린 것이다.
  - `Carried`는 첫 조절점의 회전을 접선으로 가장 짧게 돌린 것이 첫 틀이고, 뒤로는 접선이 도는 만큼만 돌린다. 스플라인 안에서는 접선이 어디를 지나도 틀이 튀지 않는다. 닫힌 곡선은 한 바퀴 돌아 남는 비틀림을 길이의 비율대로 나눈다. 남는 비틀림이 ±180°를 지나는 순간과, 첫 접선이 첫 회전의 X축과 반대가 되는 순간에는 튄다. 상태가 없으면 피할 수 없다. 도움말에 적는다.
- **길이의 제한.** `Rest Points[]`로 만든 곡선의 표본 간격 `r`과 견준다. 첫 표본부터 차례로, 고치기 전의 방향 `d`로 `clamp(dot(고치기 전의 지금 − 고친 앞, d), r × Compression, r × Stretch)`만큼 간다(UE와 같다). 앞에서 밀린 만큼을 뒤의 표본이 따라잡고, 조절점을 멀리 끌면 줄처럼 끝이 닿지 않는다.
  - 0이거나 음수면 그쪽은 제한이 없다. UE도 그럴 뜻이지만 `Compression`이 0이면 자르는 식의 아래가 지금 길이가 되어 `Stretch`도 듣지 않는다. `Stretch`만 켠 rig를 옮기면 UE에서는 늘어나던 것이 여기서는 막힌다.
  - 표본의 틀은 제한하기 전의 접선을 따른다(UE와 같다). `Stretch`가 `Compression`보다 작으면 `Compression`이다. 겹친 표본의 방향은 앞의 것이다.
  - 닫힌 곡선은 끝에서 벌어진 틈을 번호의 비율대로 나눠 닫는다. 그래서 제한이 조금 어긋날 수 있다.
  - 점의 수가 다르거나 비면 `InvalidValue`다. 꺼진 제한을 켠 것으로 알지 않게 한다.
  - 줄어드는 쪽을 제한하면 접힌 곳에서 표본의 방향이 뒤집힐 때 끝이 튈 수 있다. UE도 같다.

## 15.4 읽기

**`Sample Spline`**

- `Ratio`는 0에서 1로 자른다. `Length`면 스플라인을 따라 잰 길이의 비율이다. `U`와 `Length` 출력은 어느 쪽으로 읽어도 그 자리의 것이다. 길이가 없는 스플라인에서는 둘이 같다.
- `Tangent`는 길이가 1이다. 표본의 방향은 길이가 있는 앞뒤 마디의 방향을 더한 것이고, 표본 사이는 둘을 섞는다. 더한 것이 0이면 뒤 마디의 방향이다. 겹친 표본은 건너뛰어 가장 가까운 떨어진 표본까지의 방향을 쓴다. 회전의 X축이 아니므로 요소를 모은 배열에서도 맞는다.
- `Up Kind`가 `Spline`이면 `Primary Axis`가 표본의 X축으로, `Secondary Axis`가 Z축 쪽으로 가는 회전이다. 기본값이면 표본의 회전 그대로다. UE는 둘째 축을 첫째 축으로 돌린 **뒤**의 Z축에 맞춰, 첫째 축이 Z면 둘 다 어긋난다. 축을 맞추는 회전은 틀의 안에서 한 번 정한다. 그래서 축이 뒤를 봐도 표본이 이어지면 결과도 이어진다.
- `Direction`이나 `Position`이면 `Aim`(13.5절)과 같다. 시작하는 회전은 위의 것이고 목표는 `Tangent`, 위쪽은 `Up`이다. 접선이 `Up`과 나란하면 굴리지 않는다. `Roll`은 접선 둘레로 더 돌리는 각이고 `U`를 곱한 만큼 돈다(UE와 같다). UE처럼 ±180°로 자르지 않는다. 다른 요소를 기준으로 하려면 앞에서 변환해 넣는다.
- `Primary Axis`가 0이면 `InvalidValue`, `Secondary Axis`가 0이면 굴리지 않는다(14.1절과 같다).

**`Closest On Spline`**은 모든 마디에서 가장 가까운 점을 찾는다. 거리가 같으면 앞의 것이다. 이 노드와 길이를 재는 노드는 표본마다 명령 하나를 쓴다.

## 15.5 사슬

**마디의 길이.** `Initial Lengths`면 `Initial` 자세에서 재고 앞 요소의 지금 크기에 맞춘다. 끄면 지금 자세에서 잰다. UE는 처음 돈 때의 길이를 기억한다. 피벗과 컨트롤은 프레임마다 되돌아가지 않으므로, 지금 자세에서만 재면 `Stretched`가 자기가 놓은 자리를 다시 재며 조금씩 흐른다.

**`Fit Chain On Spline`**은 길만 다르다. `Minimum`과 `Maximum`은 길이의 비율이고, `Stretched`는 길이의 비율로, `Front`는 직선 거리로 놓는다. 극과 축, 가중, 접선으로 이어 가기는 14.1절이다. 본이 다음 관절을 본다. 폭이 마디보다 좁은 U자에서는 `Front`의 관절이 건너편으로 넘어갈 수 있다.

**`Spline Constraint`**는 회전까지 스플라인에서 가져온다. 본은 다음 관절이 아니라 접선을 보므로, 마디가 성긴 사슬에는 `Fit Chain On Spline`이 낫다. 도움말에 적는다.

- `Minimum`과 `Maximum`은 `Ratio By`의 비율이다. `Stretched`는 요소를 사슬 길이의 비율대로 그 구간에 놓는다. `Parameter`는 조절점 하나를 움직여도 먼 요소가 그대로이고, `Length`는 간격이 고르다. UE는 `Parameter`이고 `Maximum`을 두 번 곱해, 1보다 작으면 끝이 `Maximum`에 닿지 않는다.
- `Front`는 구간의 처음에서 스플라인을 따라 잰 길이로 놓는다(UE와 같다). 굽은 곳에서 마디가 조금 짧아지는 대신 어디서도 튀지 않는다. 구간이 모자라면 끝의 접선으로 이어 가고 회전은 끝의 것이다. UE는 `Front`에서 `Maximum`을 보지 않는다.
- 회전은 그 자리의 표본의 회전에 `Up Kind`가 `Spline`인 `Sample Spline`처럼 축을 맞춘 것이다. `Minimum`이 더 크면 거꾸로 놓고, 표본의 회전을 Z축 둘레로 반 바퀴 돌려 X축이 가는 쪽을 보게 한다. UE는 `Maximum`을 `Minimum`까지 올린다.
- 크기는 요소의 것을 지킨다. UE는 1로 바꾼다.
- 가중은 사슬의 가중(CTRD40)이다. UE에는 없다.

**`Points From Chain`**은 요소들을 지나는 `Hermite`에서 `U`가 고른 `Count`개의 자리를 낸다. 열린 것은 `i / (Count − 1)`, 닫힌 것은 `i / Count`다. 회전과 크기는 앞뒤 요소의 것을 섞는다. `Make Spline`에 이으면 사슬을 따라가는 스플라인이다. `Count`는 2에서 256이고 닫힌 것은 3부터다. 밖의 수는 자른다. 요소가 둘(닫힌 것은 셋)보다 적으면 `InvalidValue`다.

## 15.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| CTRD46 | 스플라인은 표본 변환의 배열이고 새 값 타입이 아니다. 만드는 노드 하나만 조절점을 읽는다 | 공유 객체를 값으로 두면 복사, 저장, 상수, 편집기의 표시를 타입 하나를 위해 모두 새로 만든다(CTRD18과 같은 까닭) |
| CTRD47 | 길이의 제한은 상태가 아니라 `Rest Points[]`와 견준다 | 처음 프레임의 자세가 기준이면 켜는 때에 따라 rig가 다르게 움직인다 |
| CTRD48 | 표본의 틀은 UE의 식이 기본이고, 튀지 않는 틀(`Carried`)을 고를 수 있다 | UE의 식은 조절점마다 굴림을 정하고 앞쪽 점이 뒤의 굴림을 바꾸지 않는다. 옮기는 틀은 그 둘을 잃는다. 하나로 둘 다 할 수 없다 |

## 15.7 시험

- 표본이 조절점을 지나는지, `B-Spline`을 기저 함수의 합과 견준다. 닫힌 곡선의 이음매에서 자리, 접선, 틀이 이어지는지 본다.
- `Carried`의 틀이 한 스플라인 안에서 접선이 어느 축을 지나도 튀지 않는지, `Up Axis`가 UE의 식과 같은지 본다.
- `U`와 길이를 오가면 제자리인지, 겹친 점과 표본 하나, 빈 배열을 본다.
- 길이의 제한이 0, 1, 사이일 때를 UE의 식을 옮긴 참조 구현과 견준다. 닫힌 것은 닫혀 있는지 본다.
- 사슬 노드는 14.1절의 성질(마디의 길이, 끝의 자리, 가중 0과 1)을 무작위 스플라인으로 본다. 두 번 돌려도 자리가 흐르지 않는지, 거꾸로 놓은 것이 뒤집은 스플라인과 같은지 본다.
