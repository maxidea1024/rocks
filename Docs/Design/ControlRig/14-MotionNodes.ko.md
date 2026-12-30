# 14. 풀이 노드: 사슬, 움직임, 시간

[13장](13-SolverNodes.ko.md)에 이어지는 CTR7의 나머지다. 사슬 핀, 짝이 되는 배열, 방향의 기준, 가중, 요소 수만큼의 기억은 13.2절과 13.3절의 규칙이다.

## 14.1 사슬의 모양

| 노드 | 핀 |
|---|---|
| `Distribute Rotation` | `Items[]`, `Rotations[]`, `Ratios[]`, `Ease`, `Weight`, `Move Children` |
| `Twist Bones` | `Items[]`, `Twist Axis`(1,0,0), `Pole Axis`(0,1,0), `Ease`, `Weight`, `Move Children` |
| `Fit Chain On Curve` | `Items[]`, `Start`, `Start Control`, `End Control`, `End`(곡선의 네 점), 속성 `Alignment`(`Stretched` 기본, `Front`), `Minimum` 0, `Maximum` 1, `Samples` 12(4–64), `Primary Axis`(1,0,0), `Secondary Axis`(0,0,0), `Pole`(13.3절의 기준, `Pole Kind`는 `Position` 기본), `Weight`, `Move Children` |
| `Slide Chain` | `Items[]`, `Slide Amount`, `Weight`, `Move Children` |
| `Chain Info` | 값 노드. `Items[]`, `Ratio`, `Initial` → `Transform`, `Length`, `Distance`, `Stretch`, `Segment`, `Segment Start`, `Segment End`, `Segment Length`, `Segment Ratio`, `Segment Stretch` |
| `Modify Transforms` | `Items[]`, `Values[]`, 속성 `Mode`(`Override Local`, `Override Global`, `Additive Local`(기본), `Additive Global`), `Weight`, `Move Children` |

`Twist Bones`와 `Fit Chain On Curve`는 UE에서 낡은 노드로 표시되어 있다. 그래도 만든다. UE가 대신 권하는 것은 스플라인 노드이고(CTR7h), 비틀림을 나누는 일과 점 넷으로 맞추는 일에는 이쪽이 짧다.

**`Distribute Rotation`**

- 요소의 비율은 `번호 / (수 − 1)`이고 요소가 하나면 0이다. 비율이 붙은 회전들 가운데 앞뒤 둘 사이를 `Ease`로 휘어 slerp하고, 요소의 지금 local 회전 뒤에 곱한다.
- `Rotations`와 `Ratios`가 모두 비면 할 일이 없다. `Ratios`만 비면 회전을 고르게 놓는다. 회전이 하나면 모두에 그대로 준다.
- 비율은 0에서 1로 자르고 순서가 섞여 있어도 된다. 같은 비율이 둘이면 배열에서 뒤의 것을 쓴다. 가장 작은 비율보다 앞이거나 가장 큰 비율보다 뒤인 요소는 가까운 끝의 회전을 쓴다.
- 표는 매번 만든다. UE는 처음 한 번만 만들어, 실행 중에 비율을 바꿔도 따라오지 않는다. 자른 비율과 자르지 않은 비율을 섞어 견주는 것도 고친다.

**`Twist Bones`**

- 처음과 끝 요소의 `Pole Axis`가 비틀림 축 둘레로 얼마나 다른지를 짧은 쪽으로 재고, 사슬 길이의 비율을 `Ease`로 휜 만큼 사이의 요소에 나눈다. 비틀림 축의 방향과 자리는 그대로다.
- 굽은 사슬에서는 비틀림 축의 방향이 요소마다 다르다. 처음 요소의 극 방향을 이웃한 비틀림 축 사이의 가장 짧은 회전으로 차례로 옮겨 온 것이 그 요소의 비틀림 0이다. 처음과 끝의 상대 회전을 통째로 slerp하는 UE는 사슬이 굽은 만큼도 비틀림으로 센다.
- 처음과 끝의 global은 그대로다. 앞 요소를 비틀면 자식인 끝도 따라 돌므로 끝을 제자리에 다시 놓는다(UE는 그대로 두어 끝이 더 돈다).
- 자리를 바꾸지 않으므로 가중은 회전에만 건다. CTRD40처럼 마디를 다시 잇지 않는다.
- 요소가 셋보다 적거나 두 축이 나란하면 `InvalidValue`다. 사슬의 길이가 0이면 비율을 정할 수 없으므로 그대로 둔다.

**`Fit Chain On Curve`**

- `Minimum`과 `Maximum`은 곡선에서 쓸 구간이고 길이의 비율이다. 0에서 1로 자른다. `Minimum`이 더 크면 곡선을 거꾸로 간다.
- 요소가 둘보다 적거나 네 점이 모두 겹치면 `InvalidValue`다.
- `Stretched`는 요소의 자리를 사슬 길이의 비율대로 그 구간에 놓는다. 처음과 끝이 구간의 끝에 정확히 닿는다. 사슬의 길이가 0이면 고르게 놓는다. UE는 현의 길이로 걸어가 끝이 조금 모자라거나 넘친다.
- `Front`는 마디의 길이를 지킨다. 앞 요소에서 **직선 거리**가 마디의 길이인 곡선 위의 자리를 찾는다. 곡선을 따라 잰 길이로 놓으면 굽은 곳에서 마디가 짧아진다. 곡선이 모자라면 구간의 끝에서 접선으로 이어 간다. 끝 점과 조절점이 겹쳐 접선이 0이면 그 앞의 조절점에서 방향을 구한다.
- 첫째 축은 다음 요소를 본다. 마지막 요소는 앞 마디의 방향이다. 이웃과 겹쳐 방향이 없으면 그 자리에서 곡선이 가는 쪽이다. `Secondary Axis`가 0이면 가장 짧은 회전으로 두고, 아니면 `Pole` 쪽으로 굴린다.
- UE의 `Rotations` 핀은 두지 않는다. 뒤에 `Distribute Rotation`을 이으면 같다. 회전을 휘는 `RotationEaseType`도 거기의 `Ease`다.

**`Slide Chain`**

- 사슬이 지나는 길(지금의 요소를 이은 선)을 따라 `Slide Amount × 길이`만큼 민다. **양수면 뿌리 쪽이고 음수면 끝 쪽이다**(UE와 같다). 길을 벗어나는 요소는 처음이나 끝에 멈춘다.
- 회전은 요소마다 옛 마디의 방향에서 새 마디의 방향으로 가장 짧게 돌린다. 마지막 요소는 앞 마디의 방향이다. 옮긴 뒤 이웃과 겹쳐 방향이 없으면 그 자리에서 길이 가는 쪽이다. 끝에 모이는 순간에도 회전이 튀지 않고, `Slide Amount`가 0이면 아무것도 바뀌지 않는다.
- UE의 `Primary Axis`는 두지 않는다. UE는 축을 새로 맞춰 0이어도 회전이 바뀔 수 있다. 여기서는 길이 방향을 정하므로 축이 필요 없다. 축을 맞추려면 앞에 `Aim`을 둔다.
- 크기는 지나는 마디의 둘 사이를 섞는다. 요소가 둘보다 적으면 `InvalidValue`이고, 사슬의 길이가 0이면 할 일이 없다.

**`Chain Info`**

- `Ratio`는 0에서 1로 자른다. `Stretch`는 지금 길이를 `Initial` 길이로 나눈 것이다. `Transform`의 자리와 크기는 직선으로, 회전은 slerp로 마디의 둘 사이를 섞는다.
- `Initial`이면 길이와 변환을 모두 `Initial` 자세에서 잰다. 늘어난 정도는 1이다.
- `Distance`는 첫 요소에서 사슬을 따라 잰 거리(`Ratio × Length`)다. `Segment`는 그 자리가 든 마디의 번호이고 `Segment Start`와 `Segment End`는 그 양쪽 요소다. 길이가 없는 마디는 고르지 않는다.
- 요소가 없으면 `InvalidValue`다. 하나면 앞뒤가 모두 그 요소다. 길이가 0인 사슬이면 첫 요소의 변환이다. 길이가 0인 마디의 비율은 0, `Initial` 길이가 0인 것의 늘어난 정도는 1이다.

**`Modify Transforms`**

- 덮는 방식은 `Set Transforms`와 같다. 더하는 방식은 `Values`를 항등과 가중으로 섞은 뒤 local이면 앞에, global이면 뒤에 곱한다(UE와 같다). `Values`는 `Items`와 수가 같아야 한다(13.3절).
- 항목이 틀리면 그것만 뺀다. 같은 요소가 여럿이면 뒤의 것만 쓴다.
- UE의 `Weight Minimum`과 `Weight Maximum`은 두지 않는다. `Remap`으로 된다.

## 14.2 사슬의 움직임

**고정한 걸음.** 스프링과 진자는 1/60초씩 나눠 푼다.

- 남은 시간은 상태에 두고, 보이는 값은 앞 걸음과 지금 걸음 사이를 섞는다. 그래서 보이는 것은 많아야 1/60초 늦다.
- 한 프레임에 여러 걸음을 가면 입력(붙든 점, 목표, 중력의 기준)을 앞 프레임과 지금 프레임 사이에서 걸음의 시각만큼 섞는다. 마지막 값으로만 풀면 30프레임에서 움직이는 팔의 꼬리가 60프레임과 다르게 흔들린다.
- 섞은 뒤 붙든 점은 지금 프레임의 자리에 다시 맞춘다. 그러지 않으면 꼬리의 뿌리가 몸에서 1/60초만큼 떨어진다.
- 걸음의 시각은 그 걸음이 끝나는 때다. 한 프레임의 k번째 걸음은 `(k ÷ 60 − 남아 있던 시간) ÷ 지난 시간`만큼 섞은 입력으로 푼다. 걸음을 버린 프레임은 고르게 나눈다.
- 첫 실행은 지금 자세에서 속도 0으로 시작하고 시간을 쓰지 않는다. 요소가 바뀐 때(13.2절)도 같다.
- 푼 값이 유한하지 않게 되면 `NotFinite`를 알리고 다음 실행에 처음부터 시작한다. 이 실행에는 쓰지 않는다.
- 한 번에 푸는 걸음은 30까지이고 **넘는 시간은 버린다.** CTRD31은 긴 프레임을 자르지 않는다. 버리지 않으면 밀린 걸음이 다음 프레임들에 이어져 느린 기기가 더 느려진다.
- 가중이 0이어도 계속 푼다. 쓰기만 건너뛴다. 가중을 되돌리는 순간 멈춰 있던 속도로 튀지 않게 한다.

**노드 하나에 상태의 종류는 하나다**(4.4절). UE의 `Chain Harmonics`는 기울이기, 물결, 진자를 한 노드에 담지만 셋의 기억이 다르다. 그래서 셋으로 나눈다. `Spring IK`도 기억이 없는 것과 있는 것으로 나눈다(CTRD44).

| 노드 | 상태 | 핀 |
|---|---|---|
| `Item Harmonics` | `Kept` | `Items[]`, `Ratios[]`, `Speed`(1,1,1), `Amplitude`(0,70,0)°, `Frequency`(1,0.6,0.8), `Offset`(0,1,2), `Noise`(0,0,0), `Ease`, `Minimum` 0.5, `Maximum` 1, 속성 `Rotation Order` `YZX`, `Weight`, `Move Children` |
| `Chain Reach` | 없음 | `Items[]`, `Target`(13.3절의 기준), `Axis`(1,0,0), `Minimum` 0, `Maximum` 0, `Ease`, `Weight`, `Move Children` |
| `Chain Wave` | `Kept` | `Item Harmonics`와 같다. 기본이 다르다: `Amplitude`(0,57.3,0)°, `Minimum` 0, `Maximum` 1, `Rotation Order` `ZYX`. 비율에 곱하는 곡선은 속성이다(CTRD20) |
| `Chain Pendulum` | `Continuous` | `Items[]`, `Stiffness` 2, `Gravity`, `Blend` 0.75, `Drag` 0.98, `Minimum` 0, `Maximum` 0.1, `Ease`, `Unwind Axis`(0,1,0), `Unwind Minimum` 0.2, `Unwind Maximum` 0.05, `Weight`, `Move Children` |
| `Spring IK` | 없음 | `Items[]`, `Chain Strength` 256, `End Strength` 64, `End Ratio` 0.5, `Root Strength` 64, `Root Ratio` 0.5, `Damping` 0.4, `Pole`(13.3절의 기준, 기본 `Direction` (0,0,1)), `Flip Pole` 거짓, `Primary Axis`(1,0,0), `Secondary Axis`(0,1,0), 속성 `Iterations` 10(1–32), `Keep Lengths` 참, `Weight`, `Move Children` |
| `Spring IK Over Time` | `Continuous` | `Spring IK`에서 `Iterations`를 뺀 것 |

**`Item Harmonics`**

- 축마다 `sin(위상 + 빈도 × 비율 + 오프셋 + 소음) × 크기 × 세기`다. 세기는 비율을 `Ease`로 휜 뒤 `Minimum`과 `Maximum` 사이로 옮긴 것이다. `Ratios`가 비면 번호를 고르게 나눈다.
- 위상은 `속도 × 지난 시간`을 `double`로 쌓는다. `시간 × 속도`로 구하면 속도를 바꾸는 순간 물결이 뛴다. 첫 실행의 위상은 0이고 그 뒤로는 지난 시간을 더한 다음에 셈한다. UE는 셈한 다음에 더해 한 프레임 늦다.
- 가중이 0이어도 위상은 나아간다. 쓰기만 건너뛴다.
- 각은 축마다 양의 방향(축 둘레의 오른손 회전)이고 `Rotator`의 부호가 아니다. 지금 local 회전 뒤에 곱해 local로 쓴다. 자식은 부모의 물결을 물려받는다(UE와 같다).
- 상태가 `Kept`라, 갈래에서 빠졌다 돌아와도 물결이 처음부터 뛰지 않는다.

**`Chain Reach`, `Chain Wave`, `Chain Pendulum`**

- `Chain Reach`는 요소의 부모를 기준으로 `Axis`를 목표 쪽으로 세기만큼 기울인다. 부모인 요소부터 차례로 기울이고, 자식은 부모가 기운 뒤의 자리에서 잰다. 세기는 `Minimum`과 `Maximum` 사이를 번호의 비율로 섞은 뒤 `Ease`로 휘고, 도는 각에 비례한다. UE는 두 방향을 직선으로 섞어 반대쪽 목표에서 세기 0.5의 방향이 없다.
- `Chain Wave`의 크기는 UE가 라디안 (0,1,0)이고 여기는 도다. 세기는 `Minimum`과 `Maximum` 사이를 섞은 뒤 `Ease`로 휜다(UE와 같고 `Item Harmonics`와 차례가 다르다).
- `Chain Pendulum`의 `Blend`와 `Drag`는 1/60초마다의 값이다. UE는 `Drag`를 프레임마다 곱해 프레임 수에 따라 달라진다.
- 진자의 끝은 **다음 요소의 자리**다. 마지막 요소는 앞 마디의 방향과 길이를 쓴다. UE는 자기의 local 이동을 끝으로 써서 한 마디씩 밀린다. 되감는 축을 구할 때 벡터에서 스칼라를 빼는 것도 고친다.
- 진자의 끝은 붙든 점에서 마디의 길이만큼 떨어진 구 위를 움직인다. 걸음마다 속도를 `중력 + 세기 × 쉬는 마디`(cm/s)로 `Blend`만큼 섞고 `Drag`를 곱한다. `Gravity`는 가속도가 아니라 끝을 미는 속도다(UE와 같다). `Blend`와 `Drag`는 0에서 1로 자른다.
- 걸음마다 뿌리부터 내려가며 요소의 쉬는 회전을 앞 요소의 푼 회전에 붙이고, 끝 쪽으로 돌리고, 되감은 뒤 세기만큼 섞는다. 보일 때는 두 걸음의 마디 방향을 섞어 지금 프레임의 자세에 같은 일을 한다.
- 되감기는 끝을 향한 축 둘레로, 쉬는 회전의 `Unwind Axis`가 있던 쪽으로 돌린다. 정도는 `Unwind Minimum`과 `Unwind Maximum` 사이다. UE는 부모의 축을 기준으로 해서 가만히 있는 자세도 비튼다.
- UE는 뿌리에서 첫 자식만 따라간다. 여기는 요소를 핀으로 받는다. `Chain Pendulum`의 `Items[]`는 사슬이다(13.3절).

**`Spring IK`**

- 처음과 끝은 붙들어 두고 사이의 점을 스프링으로 푼다. 스프링은 이웃 사이, 뿌리와 사이(셋째부터), 끝과 사이(뒤에서 셋째까지)의 세 가지다. 뿌리와 끝의 바로 이웃은 이웃 사이의 스프링이 이미 잇는다. 점은 극이 정한 면 위에 있다.
- 쉬는 길이는 `Initial`에서 잰 거리에 지금의 크기를 `Initial`의 크기로 나눈 값을 곱한다(13.6절과 같다).
- 걸음마다 스프링의 힘을 더하고, 속도에서 앞 속도의 `Damping`만큼을 빼고, 자리를 옮긴 뒤 극의 면에 놓는다. 처음과 끝이 붙드는 점이면 스프링은 사이의 점만 움직인다. 두 점이 모두 움직이면 반씩이다.
- 1/60초에 풀 수 없을 만큼 센 스프링은 세기 셋을 같은 비로 낮춘다. 기준은 `2 × Chain Strength + End Strength + Root Strength`가 3600(1/60초의 제곱의 역수)을 넘을 때다. 음수인 세기는 0이다. 그러지 않으면 점이 걸음마다 멀어지며 튄다.
- 풀기 전에 **한 번** 사이의 점을 처음과 끝을 이은 축 둘레로 돌려 굽은 쪽(축에서 벗어난 것의 합)이 극을 보게 한다. `Flip Pole`이면 반대쪽이다. 그 뒤의 걸음은 극의 면이 돈 만큼만 함께 돌린다. UE처럼 프레임마다 다시 재면 굽은 쪽이 뒤집히는 순간 점이 모두 반대편으로 튄다. 극이 처음과 끝을 이은 선 위에 있으면 면이 없으므로 돌리지 않고, 면이 다시 생기면 마지막으로 있던 면에서 잇는다. `Pole`이 방향이면 극은 두 끝의 가운데에서 그쪽으로 사슬의 길이만큼 떨어진 자리다.
- 걸음마다 사슬의 가운데가 극의 반대쪽으로 넘어가지 않게 한다. 사이의 점들이 벗어난 평균이 두 끝 거리의 0.1%보다 작으면 가운데가 부푼 모양으로 그만큼 옮기고, 넘어가던 속도를 없앤다. 두 쪽이 모두 스프링이 쉬는 자리라서, 이것이 없으면 흔들리다 거꾸로 굽은 채 멈춘다. 다 펴진 사슬이 굽을 쪽도 이것이 정한다. 점 하나하나는 반대쪽에 있을 수 있다(S자).
- 보이는 것은 두 끝을 이은 선에서 벗어난 만큼을 지금의 두 끝에 붙인 것이다. 점의 자리를 그대로 보이면, 걸음을 기다리는 1/60초 동안 초속 6m로 달리는 몸이 사이의 점을 10cm 두고 간다.
- 첫째 축은 다음 요소를, 둘째 축은 극 쪽을 본다. 극 쪽은 첫 요소에서 구해 마디를 따라 비틀지 않고 옮긴다. 마지막 요소의 회전은 그대로다.
- `Spring IK`는 지금 자리에서 속도 0으로 `Iterations` 걸음을 푼다. 1에서 32로 자른다. UE는 앞 프레임의 속도가 남아 같은 자세에서도 결과가 다르다. `Spring IK Over Time`은 앞 프레임의 점에서 이어 가고 지난 시간만큼 간다. UE는 `Live`일 때 지난 시간에 `Iterations`를 곱해 열 배 빠르다.
- `Keep Lengths`가 참이면 마디의 길이를 쉬는 길이로 되돌린다. 뿌리부터 잇기 때문에 끝은 목표에서 떨어질 수 있다.
- 요소가 셋보다 적으면 `InvalidValue`다.

꼬리와 줄을 충돌까지 넣어 푸는 일은 물리의 몫이다(CR43).

## 14.3 시간에 따라 바뀌는 값

모두 값 노드다. **입력이 그대로면, 같은 시간을 몇 프레임에 나눠 갔는지와 상관없이 같다(CTRD42).** 입력이 프레임마다 바뀌면 입력을 읽은 횟수가 달라 완전히 같을 수는 없다. 지키는 정도는 셋이다.

| 정도 | 노드 |
|---|---|
| **정확**: 걸음을 나누지 않고 식으로 푼다 | `Accumulate`와 `Accumulate Multiply`와 `Accumulate Blend`의 `Per Second`, `Damp`, `Alpha Interpolate`, `Spring Interpolate`, `Accumulated Time`, `Time Loop`, `Timer`, `Average Over Time`, `Value Over Time` |
| **고정한 걸음**(14.2절) | `Verlet`, `Spring Rotation` |
| **실행마다**: 프레임 수에 따라 다르다 | `Per Second`가 거짓인 `Accumulate` 셋, `Delta From Previous`, `Toggled`, `Duration`이 0인 `Flip Flop`과 `Once` |

**첫 실행과 멈춘 시간**

- 첫 실행은 지난 시간이 0이어도 상태를 `Start`, `Target`, `Value`로 시작한다. 첫 실행의 지난 시간은 쓰지 않는다. 시작한 값이 그대로 나온다.
- 그 뒤로 지난 시간이 0이면 **상태는 그대로 두고 출력은 다시 셈한다.** `Time Loop`의 `Normalize`나 `Timer`의 `Duration`처럼 지금 입력으로 정해지는 출력은 멈춘 동안에도 바뀐다.
- 이때 한 프레임짜리 출력(`Just Started`, `Just Finished`, `Toggled`, `Duration` 0인 `Once`)은 거짓이고 `Delta`는 0(회전과 변환은 항등)이다. 첫 실행은 지난 시간이 0이어도 다르다: `Once`와 `Just Started`는 참이고, `Duration`이 0 이하인 `Timer`는 `Just Finished`도 참이다.
- 넘친 값은 상태에 두지 않는다. `NotFinite`를 알리고 상태는 앞의 것 그대로다. 틀린 입력으로 끝난 실행도 상태를 바꾸지 않고, 그것이 첫 실행이면 다음 실행이 시작한다.

| 노드 | 타입 | 핀 → 출력 | 상태 |
|---|---|---|---|
| `Accumulate` | Float, Vec2, Vec3 | `Increment`, `Start`, `Per Second`(거짓) → `Result` | `Continuous` |
| `Accumulate Multiply` | 위와 Quaternion, Transform | `Factor` 1, `Start` 1, `Per Second`, `Before`(회전과 변환) → `Result` | `Continuous` |
| `Accumulate Blend` | 위와 같다 | `Target`, `Start`, `Blend`, `Per Second` → `Result` | `Continuous` |
| `Accumulate Range` | Float, Vec2, Vec3 | `Value` → `Minimum`, `Maximum` | `Continuous` |
| `Delta From Previous` | Float, Vec2, Vec3, Quaternion, Transform | `Value` → `Delta`, `Previous` | `Continuous` |
| `Average Over Time` | Float, Vec3, Transform | `Value`, `Seconds` 0.25, 속성 `Maximum Seconds` 1, `Samples` 64(2–512) → `Result` | `Continuous` |
| `Value Over Time` | Float, Vec3, Transform | `Value`, `Seconds Ago` 0.5, 속성 `Maximum Seconds` 1, `Samples` 64(2–512) → `Result` | `Continuous` |
| `Damp` | Float, Vec3, Quaternion | `Target`, `Smoothing Seconds` 0.2 → `Result` | `Continuous` |
| `Spring Interpolate` | Float, Vec3 | `Target`, 속성 `Use Current`(거짓)면 `Current`, `Strength` 4, `Damping` 1, `Force`, `Target Velocity` 0 → `Result`, `Velocity` | `Continuous` |
| `Spring Rotation` | Quaternion | 위와 같다. `Force`와 `Velocity`는 `Vec3` | `Continuous` |
| `Verlet` | Vec3 | `Target`, `Strength` 64, `Damping` 0.01, `Blend` 5, `Force` → `Position`, `Velocity`, `Acceleration` | `Continuous` |
| `Alpha Interpolate` | Float, Vec3 | `Value`, `Scale` 1, `Bias` 0, 속성으로 켜는 `Map Range`(`Source Minimum` 0, `Source Maximum` 1, `Target Minimum` 0, `Target Maximum` 1), `Clamp`(`Clamp Minimum` 0, `Clamp Maximum` 1), `Interpolate`(`Speed Up` 10, `Speed Down` 10)의 핀 → `Result` | `Continuous` |
| `Accumulated Time` | Float | `Speed` 1 → `Time` | `Continuous` |
| `Time Loop` | Float | `Speed` 1, `Duration` 1, `Normalize` → `Absolute`, `Relative`, `Flip Flop`, `Even` | `Continuous` |
| `Timer` | Float | `Duration` 1, `Speed` 1, `Repeats` 거짓, `Reset` → `Time`, `Ratio`, `Just Started`, `Just Finished`, `Is Running` | `Continuous` |
| `Toggled` | Bool | `Value` → `Result` | `Kept` |
| `Flip Flop` | Bool | `Start`, `Duration` → `Result` | `Kept` |
| `Once` | Bool | `Duration` → `Result` | `Kept` |

**쌓는 노드**

- `Accumulate Multiply`의 `Before`는 회전과 변환에서 `Factor`를 어느 축으로 곱할지다. 거짓이면 부모의 축이고(쌓인 값 다음에 `Factor`), 참이면 쌓인 값의 축이다. UE의 `Flip Order`는 회전과 변환에서 뜻이 서로 반대다. 옮길 때 회전은 뒤집고 변환은 그대로 둔다.
- `Accumulate Multiply`의 `Per Second`는 `Factor`를 지난 시간만큼 거듭제곱한다. 회전은 축을 두고 각에 시간을 곱한다. 변환은 크기, 회전, 이동을 **따로** 나아가게 한다. 크기는 거듭제곱, 이동은 시간을 곱한 것이다. 셋을 함께 거듭제곱하면 나선이 되고, 프레임을 나누는 방법에 따라 달라진다. 0보다 작은 수면 `InvalidValue`다.
- UE는 1과 `Factor` 사이를 직선으로 섞어 프레임이 많을수록 커지고, 변환의 이동은 0이 아니라 1에서 섞어 가만히 있어도 움직인다.
- `Accumulate Blend`의 `Per Second`는 `1 − exp(−Blend × 시간)`만큼 간다. 거짓이면 실행마다 `Blend`만큼이고 1에서 자른다. `Blend`가 음수면 목표에서 멀어지며 커지므로 `InvalidValue`다.
- `Per Second`가 거짓인 것은 UE에서 옮기기 위한 것이다. 프레임 수에 따라 달라진다고 도움말에 적는다.
- `Delta From Previous`는 모든 타입에서 `지금 − 앞`이다(회전과 변환은 앞을 기준으로 본 지금). UE는 수와 벡터에서만 부호가 반대다.

**지난 값을 보는 노드**

- 표본에 **시각을 함께 적는다.** 마지막 표본은 늘 지금 값이다. 그 앞의 표본과의 간격이 `Maximum Seconds / Samples`보다 짧으면 새 표본을 더하지 않고 마지막 것을 고친다. 고치는 표본과 구간의 앞 끝을 감싸는 표본이 있어야 구간을 다 덮으므로 기억하는 자리는 `Samples`보다 둘 많다. 구간은 `Maximum Seconds`를 넘지 않게 자른다. 표본의 수가 구간의 핀을 따라 바뀌면 13.2절의 규칙대로 기억을 모두 잃으므로, 최대를 속성으로 둔다.
- `Average Over Time`은 지난 `Seconds` 동안의 평균이다. 표본 사이를 직선으로 보고 넓이를 구해 시간으로 나눈다. 구간이 0이면 지금 값이다. 기록이 모자라면 있는 만큼의 평균이다. UE는 지난 프레임 `Buffer Size`개의 평균이다. 옮길 때는 60으로 나눈 초로 바꾼다.
- `Value Over Time`은 그 시각의 앞뒤 표본을 섞는다. 기록이 모자라면 가장 오래된 값이다.
- 변환은 크기와 이동을 직선으로 섞는다. 회전은 이웃한 표본끼리 부호를 맞춰 더하고 정규화한다. 구간에서 반 바퀴를 넘게 돌아도 지나온 길의 가운데다.

**목표를 따라가는 노드**

- `Damp`는 `exp(−시간 / Smoothing Seconds)`만큼 남긴다. `Smoothing Seconds`가 0 이하면 바로 목표다. 결과를 노드가 기억한다. UE는 값을 변수로 넘겨받는다.
- `Spring Interpolate`는 수와 벡터에서 스프링의 식을 그대로 푼다. `Strength`는 감쇠가 없을 때 1초에 떠는 수다. 상태는 첫 `Target`에서 속도 0으로 시작한다. `Use Current`가 참이면 자리는 핀에서 받고 속도만 기억한다. `Force`는 가속도이고 `Strength`가 0이면 속도에만 더한다.
- 회전의 스프링은 노드가 따로다(`Spring Rotation`). `Force`와 `Velocity`의 타입이 회전이 아니라서 `Any` 핀으로 묶을 수 없다. 축과 각으로 보면 직선이 아니라 식이 없으므로 고정한 걸음으로 푼다. 걸음마다 목표에서 벗어난 회전을 축과 각의 벡터로 보고 `Spring Interpolate`의 식을 쓴다. 그래서 아무리 세도 튀지 않는다. 목표가 먼 쪽에 있으면 짧은 쪽으로 간다. `Force`와 `Velocity`는 도를 단 `Vec3`이고(°/s², °/s) 축은 도는 값의 것이다(UE와 같다). `Use Current`와 함께 쓰면 걸음 사이를 섞을 앞 자리가 없으므로, 받은 자리에서 지난 시간을 1/60초 이하의 고른 걸음으로 나눠 푼다.
- UE의 `Critical Spring Damp`는 `Damping` 1인 `Spring Interpolate`다. 옮길 때 `Strength`는 `1 / (π × Smoothing Time)`이다.
- `Verlet`은 UE의 식을 1/60초로 푼다. `Strength`가 너무 세어 걸음마다 목표를 지나쳐 떨 만큼이면 그 앞까지 낮춘다(기본값에서 약 1387). UE는 `Damping`을 프레임마다 곱하고 `Force`에 `시간 × 60`을 곱한다. 낮추지 않는 `Strength`면 60프레임에서 같다.
- `Alpha Interpolate`의 차례는 **`Map Range` → `Scale`과 `Bias` → `Clamp` → `Interpolate`**다(UE와 같다). 마지막은 앞 결과에서 `1 − exp(−속도 × 시간)`만큼 간다. 커질 때는 `Speed Up`, 작아질 때는 `Speed Down`(기본 10)이고 0 이하면 바로 간다. 벡터는 축마다 따로 고른다. UE는 `속도 × 시간`만큼 가서 프레임 수에 따라 다르다.

**시간을 세는 노드**

- `Time Loop`는 음수 속도에서도 0과 `Duration` 사이다. `Duration`이 0 이하면 출력이 모두 0이고 `Even`은 참이다.
- `Timer`는 `Duration`에 닿으면 멈추고 `Just Finished`가 한 프레임 참이다. `Repeats`면 남은 시간을 이어서 다시 시작하고, 한 프레임에 여러 번 넘어도 `Just Finished`는 한 번 참이다. 다시 시작한 것은 시간이 흐른 다음 실행의 `Just Started`가 알린다. 그래서 되풀이할 때마다 끝과 시작이 이 차례로 한 번씩 온다(UE와 같다). `Reset`이 참인 동안 0에 머물고 모든 출력이 거짓이다. 놓은 실행이 `Just Started`다. `Duration`이 0 이하면 첫 실행에 바로 끝나고 `Ratio`는 1이다. 음수 속도는 0으로 본다.
- `Flip Flop`은 `Duration`마다 뒤집는다. 긴 프레임이면 지나간 횟수만큼 뒤집는다. `Duration`이 0 이하면 실행마다 뒤집는다. 첫 실행은 `Start`다.
- `Once`는 첫 실행부터 `Duration` 동안 참이고 그 뒤로 거짓이다. 0 이하면 첫 실행에만 참이다. UE의 `Run Once`는 `Once`와 `Branch`다.
- `Toggled`는 값이 앞 실행과 다르면 참이다. 첫 실행은 거짓이다.

## 14.4 가까움으로 섞기

**`RBF Interpolate`**: 속성 `Input Type`(`Quaternion` 기본, `Vector`), `Rotation Distance`, `Vector Distance`, `Kernel`(`Gaussian` 기본, `Exponential`, `Linear`, `Cubic`, `Quintic`). 핀은 `Input`, `Targets[]`, `Values[]`(Any: Float, Vec3, Quaternion, Transform, Color), `Default`(Any), 회전의 `Swing Angle`과 `Twist Angle`에서만 `Twist Axis`(1,0,0), `Radius`(벡터 5, 각을 재는 거리는 45°), `Normalize`(거짓) → `Result`, `Weights[]`.

- **거리.** 각은 라디안으로 재고 `Radius`는 도로 받아 바꾼다. 부호만 다른 두 quaternion은 같은 회전이다.

| 거리 | 뜻 |
|---|---|
| 회전 `Arc Length`(기본) | 두 회전 사이의 각 |
| 회전 `Euclidean` | 네 성분의 거리. `min(|a − b|, |a + b|)`이고 각의 절반쯤이다 |
| 회전 `Swing Angle` | 두 회전이 `Twist Axis`를 보내는 방향 사이의 각. UE는 비틀림을 뺀 두 회전 사이의 각이라, 축이 뒤집히는 자리에서 튄다 |
| 회전 `Twist Angle` | `Twist Axis` 둘레로 돈 각의 차이. 짧은 쪽이다. UE는 179°와 −179°의 차이를 358°로 본다. 축이 거의 뒤집힌 자세에서는 비틀림이 정해지지 않아 값이 빨리 바뀐다 |
| 벡터 `Euclidean`(기본), `Manhattan` | 그대로 |
| 벡터 `Arc Length` | 방향 사이의 각. 길이가 0이면 `InvalidValue`다 |

- **모양.** 거리를 `Radius`로 나눈 것을 `x`라 할 때 `Gaussian`은 `exp(−x²)`, `Exponential`은 `exp(−2x)`, `Linear`, `Cubic`, `Quintic`은 `1 − x`, `1 − x³`, `1 − x⁵`(음수면 0)이다. UE의 `Gaussian`은 `exp(−거리 / Radius²)`다. 제곱이 거리에 있지 않아 이름과 다르고, 목표에서 꺾이고, 단위를 바꾸면 모양이 달라진다. 결함으로 보고 고친다. UE의 값과 같게 하려면 `Exponential`에 `Radius`를 `2 × Radius²`(각이면 라디안으로 셈한 것)로 준다.
- 목표는 64개까지다. 넘으면 `LimitExceeded`다. `Values[]`의 수가 다르면 `InvalidValue`(CTRD41), 목표가 없으면 `Default`다.
- 목표마다의 계수는 연립방정식으로 구한다. 계수는 목표 수의 제곱만큼의 기억에 두고 상태는 `Cache`다. 목표와 설정의 해시가 같으면 앞에서 구한 것을 쓴다. 기억을 얻지 못하면 매번 구한다.
- **풀 수 없는 배치**(같은 목표가 둘, 거의 같은 목표)는 조건수가 `10⁸`을 넘는 것으로 가려 `InvalidValue`다. UE는 행렬식이 0에 가까우면 가중을 모두 0으로 한다. 행렬식은 목표가 많고 멀기만 해도 작아지므로 잣대로 맞지 않는다. `Gaussian`은 목표의 간격이 `Radius`의 1/3보다 촘촘하면 풀리지 않는다. 그때는 `Radius`를 줄이거나 `Exponential`을 쓴다. 도움말에 적는다.
- 구한 가중은 0에서 1로 자른다(UE와 같다). UE는 `Normalize`일 때만 자르는 대신 가장 작은 음수를 모두에 더한다. 그러면 상관없는 먼 목표가 섞이므로 따르지 않는다.
- **어느 목표에서도 먼 입력.** 가중의 합이 1보다 작으면 나머지는 `Default`의 몫이다. `Normalize`면 합으로 나누고, 합이 0이면 `Default`다. 합이 1을 넘으면 `Normalize`가 거짓이어도 수, 벡터, 색은 그대로 더하고(UE와 같다) 회전은 정규화한다. 목표가 하나일 때도 같다. UE는 하나면 늘 그 값이다. 그렇게 쓰려면 `Normalize`를 켠다.
- 목표 위에 있으면 그 값 그대로다. 회전은 `Σ 가중 × q × qᵀ`의 고윳값이 가장 큰 방향이다. 부호를 어느 회전에 맞춰 더하면, 가중이 0인 먼 목표가 부호를 정해 가까운 두 목표가 서로를 지운다. 고유벡터는 목표의 차례와 부호에 상관없고 끊기지 않는다. 반대쪽 회전 둘이 같은 가중으로 맞서면 가중이 큰(같으면 앞의) 회전이다. UE는 앞까지의 합에 부호를 맞춘다.

**`Spherical Pose Reader`**: `Item`, `Axis`(1,0,0), `Rotation Offset`(Rotator, UE의 Euler (90,0,0)과 같은 roll 90°), `Active Size` 0.1, `Falloff Size` 0.2, 두 영역마다 폭과 높이의 양쪽 배율 1, `Flip Width`, `Flip Height`, 속성 `In Space`면 `Space` → `Value`.

1. **기준 틀**은 `Initial`에서 잰 요소의 local 회전 뒤에 `Rotation Offset`을 곱하고 지금 부모(또는 `Space`)에 붙인 것이다. 재는 각은 `Axis`의 지금 방향과 이 틀의 **Z축** 사이의 각이다. 그래서 기본값에서 쉬는 자세의 값은 1이 아니라 0이다. 쉬는 방향을 재려면 `Rotation Offset`으로 Z축을 그쪽에 놓는다. 도움말에 적는다.
2. 각을 180°로 나눈 것이 거리이고, Z축 둘레의 방향이 폭(X)과 높이(Y)의 방향이다. 정확히 앞이면 1, 정확히 뒤면 0이다.
3. 크기 1은 180°다. 안쪽은 0.5°에서 178° 사이로, 바깥은 안쪽보다 1° 이상 크고 179° 이하로 자른다. 배율은 0 이상이다. 바깥의 배율은 0에서 1이고 안쪽 경계와 바깥 경계 사이를 섞는 정도라, 바깥이 안쪽보다 작아지지 않는다. `Flip`은 양쪽 배율을 맞바꾼다.
4. 안쪽 타원 안이면 1, 바깥 타원 밖이면 0이다. 사이면 **가운데에서 그 방향으로 나간 선**이 두 경계와 만나는 거리 `안`과 `밖`으로 `1 − (거리 − 안) / (밖 − 안)`이다.

4번은 UE와 다르다. UE는 점이 든 사분면의 타원까지 가장 가까운 거리 둘의 비를 쓴다. 양쪽 배율이 다르면 사분면을 넘는 순간 가장 가까운 점이 바뀌어 값이 튄다(폭 0.3과 0.1인 바깥 타원에서 0.3만큼). 선의 비는 배율이 같으면 UE와 같고 어디서나 이어지며 반복해서 풀지 않는다.

## 14.5 만들지 않는 것

| UE | 까닭 |
|---|---|
| `Point Simulation` | 4.25부터 낡은 노드. 5.2절의 목록에서 뺀다 |
| `Sliding Rotation` | UE 5.8에 없다. 5.2절이 잘못 적었다 |
| 노드마다의 디버그 설정 | 13.3절 |
| 이름으로 본의 처음과 끝을 받는 옛 노드 | `Get Chain`과 `Items[]` |
| `Two Bone IK`의 `FK` 섞기 | 4.23부터 낡은 노드. `Get Pose`와 `Blend Poses`(9.10절)로 된다 |
| 실행 노드 `Timer` | 걸린 시간을 재는 디버그 도구다. 여기의 `Timer`와 이름만 같다. 노드마다의 시간은 프로파일러가 잰다 |
| `Alpha Interpolate`의 Quaternion | 크기와 범위가 회전에 뜻이 없다. `Damp`로 된다 |

## 14.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| CTRD38 | 요소나 표본의 수만큼의 기억은 상태에 딸린 배열이다. 요소가 바뀌면 상태와 함께 버린다(13.2절) | 크기가 정해진 상태에 한도를 크게 잡으면 노드마다 메모리를 버린다 |
| CTRD39 | 두 마디, 사슬, 전신 풀이는 `IkRig`의 함수다. 할당하지 않고 상태가 없다(13.6–13.8절) | 애니메이션 그래프와 게임 코드도 쓴다. 풀이가 두 곳에 있으면 고칠 때 어긋난다 |
| CTRD40 | IK와 사슬 노드의 가중은 회전과 마디의 방향을 섞고 자리를 다시 잇는다(13.3절) | 자리를 직선으로 섞으면 중간 가중에서 뼈가 짧아진다 |
| CTRD41 | struct의 배열 대신 짝이 되는 배열을 쓴다. 값의 배열은 수가 같아야 하고 정도의 배열만 비울 수 있다(13.3절) | 값에 struct가 없다. 빈 목표를 원점으로 읽으면 앞 노드의 실패가 팔을 원점으로 보낸다 |
| CTRD42 | 시간에 따라 바뀌는 노드는 입력이 그대로면 프레임 수와 상관없이 같다. 예외는 14.3절의 표에 적은 것뿐이다 | 30프레임 기기와 서버에서 다른 모양이 된다 |
| CTRD43 | 방향 핀의 뜻과 기준은 핀의 이름을 앞에 붙인 속성으로 고른다(13.3절) | 빈 이름을 원점으로 읽지 않는다(CTRD24). 한 노드에 방향이 둘 있다 |
| CTRD44 | 노드 하나에는 상태의 종류가 하나다. 기억이 다른 일은 노드를 나눈다(14.2절) | 물결은 갈래에서 빠져도 이어지고 진자는 처음부터여야 한다. 한 노드에 있으면 하나는 틀린다 |
| CTRD45 | 가까움으로 섞는 값은 입력이 조금 바뀌면 조금 바뀐다. UE의 식이 튀는 세 곳(`Swing Angle`, `Twist Angle`, `Spherical Pose Reader`의 사분면)은 이어지는 식으로 바꾼다(14.4절) | 자세가 조금 바뀔 때 보정하는 모양이 튀면 눈에 바로 보인다. 원본의 뜻은 그대로다 |

## 14.7 시험

- 13장과 14장의 노드마다 보통 값, 경계, 틀린 입력, **빈 배열**을 넣는다. 등록한 목록과 시험한 목록을 견준다(10.11절).
- **풀이의 성질**을 무작위 사슬로 본다: 마디의 길이, 뿌리의 자리, 가중 0과 1, 겹친 관절과 한 줄로 선 사슬, NaN이 나오지 않는지. 정밀도는 굽을 여유가 있는 짧은 사슬에서만 약속한다(13.7절).
- **가중**은 관절이 `Primary Axis` 위에 있지 않은 사슬로도 본다. 가중이 0으로 갈 때 자리도 앞의 자리로 가야 한다.
- **두 마디**는 각도의 식으로 구한 답과 견준다. `Pole Position`을 되먹이면 관절의 자리가 같다.
- **전신 IK와 `LimbIk`**은 떼어 내기 전의 솔버와 비트까지 같다.
- **프레임 수.** 정확한 노드는 30, 60, 120프레임과 고르지 않은 프레임으로 1초 돌려 같은지 본다. 고정한 걸음의 노드는 같은 시각의 걸음이 같은지, **움직이는 입력**에서 차이가 정한 크기 안인지, 0.5초를 넘는 프레임 뒤에 밀린 걸음이 없는지 본다.
- **멈춘 시간.** 첫 실행의 지난 시간이 0인 경우, 멈춘 동안 입력이 바뀌는 경우.
- **기억.** 요소가 바뀌거나, 갈래에서 빠졌다 돌아오거나, 메모리가 모자라거나, 한도를 넘거나, 묻는 평가를 했을 때.
- **이어짐.** 가까움으로 섞는 노드는 입력을 조금씩 옮기며 값이 튀지 않는지 본다.
- **UE와 견주기.** 다른 것으로 적은 곳을 뺀 식을 옮긴 참조 구현과 무작위 값으로 견준다.
