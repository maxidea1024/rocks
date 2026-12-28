# 3. 골반과 사슬

기호: `S`는 원본, `T`는 대상, `0`은 리타깃 pose, 없으면 지금 프레임이다. 모두 component 공간이고 계산은 double로 한다.

## 3.1 골반 옮기기 — `PelvisRetargetStep`

키 비율로 줄인 원본의 움직임을 대상의 골반에 준다. 보통 목록의 맨 앞이다.

| 설정 | 기본 | 뜻 |
|---|---|---|
| `sourceBone`, `targetBone` | 빈 이름 | 비면 rig의 `pelvisBone` |
| `blendToAbsolute` | 0,0,0 | 축마다. 0이면 키 비율로 줄인 움직임, 1이면 원본이 움직인 거리 그대로. 키가 작은 캐릭터의 위아래 흔들림을 살릴 때 Z만 올린다 |
| `rotationAlpha`, `translationAlpha` | 1, 1 | 0이면 리타깃 pose |
| `localRotationOffset`, `globalRotationOffset` | 0 | 앞의 것은 본의 축, 뒤의 것은 메시의 축으로 더 돌린다 |
| `localOffset`, `globalOffset` | 0 | 더 옮길 거리(cm) |
| `scaleHorizontal`, `scaleVertical` | 1, 1 | 앞의 것은 리타깃 pose에서 벗어난 수평 거리에, 뒤의 것은 바닥에서 잰 높이에 곱한다 |
| `blendToSource`, `blendToSourceWeights` | 0, (1,1,1) | 원본의 골반 자리로 섞는다 |
| `floorConstraintWeight` | 0 | 앉거나 엎드릴 때 가랑이의 높이를 비율로 맞춘다 |
| `sourceCrotchOffset`, `targetCrotchOffset` | 0, 0 | 골반 본에서 가랑이까지(cm). 양수로 적는다(아래) |
| `usesGroundFalloff`, `groundFalloffPercent` | 거짓, 0.9 | 바닥에서 멀어질수록 위의 맞추기를 줄인다 |
| `affectIkHorizontal`, `affectIkVertical` | 1, 0 | 이 step이 고친 만큼을 IK 목표도 따라갈지 |

회전:

1. `R = S회전 · S0회전⁻¹ · T0회전`
2. `R = globalRotationOffset · R · localRotationOffset`
3. `T0회전`과 `R`을 `rotationAlpha`로 섞는다.

위치:

1. 비율 `k = T0높이 / S0높이`. 높이는 Z다. 어느 쪽이든 1e-4cm 이하면 비율을 구하지 못한다. 그쪽을 알리고 `k = 1`로 둔다.
2. `P = S자리 · k`. 비율을 구하지 못했으면 `T0자리 + (S자리 − S0자리)`다. 자리를 그대로 옮기면 골반의 높이만큼 묻히거나 뜬다. `blendToAbsolute`로 `T0자리 + (S자리 − S0자리)`와 축마다 섞는다.
3. 바닥 맞추기: `floorConstraintWeight`가 0이 아니고 원본의 골반이 리타깃 pose보다 낮거나 같을 때만 한다. 원본의 가랑이 높이가 리타깃 pose의 몇 배인지 구해 대상의 가랑이 높이에 곱하고, 그 높이로 섞는다. 높을 때는 2의 결과가 그대로다. 기준 높이에서 두 값이 같으므로 이어진다.
4. 여기까지를 "옮긴 자리"로 기억한다.
5. `blendToSource` → 높이에 `scaleVertical` → 리타깃 pose에서 벗어난 수평 거리에 `scaleHorizontal` → `globalOffset` → 돌린 축으로 `localOffset` → `translationAlpha`로 `T0자리`와 섞는다.
6. `고친 거리 = 마지막 자리 − 옮긴 자리`를 `RetargetFrame`에 적는다. 목표를 만드는 step이 쓴다(4.1절). 자리가 유한하지 않아 골반을 옮기지 못했으면 적지 않는다.

2는 UE처럼 원점에서 잰 자리에 비율을 곱한다. 리타깃 pose의 골반이 원점의 바로 위에 있지 않고 어긋난 거리가 키 비율과 다르면, 원본이 리타깃 pose에 있어도 대상의 골반은 수평으로 조금 옮겨 간다. 예: 원본의 골반이 앞으로 5cm, 대상이 0cm이고 비율이 0.5면 2.5cm다. 싫으면 리타깃 pose의 골반 이동(2.2절)으로 맞춘다.

가랑이까지의 거리는 양수로 적는다. UE의 설명에는 음수라고 적혀 있지만 계산도 화면 표시도 `높이 − offset`이라 양수여야 가랑이가 골반보다 낮다. 그래서 가져올 때(RTG9) 값을 그대로 쓴다.

전체 비율은 `k · (scaleHorizontal, scaleHorizontal, scaleVertical)`이다. 사슬의 `GloballyScaled`가 쓴다. 연결할 때 정해 `RetargetFrame`으로 모든 step에 준다. 그래서 골반 step이 LOD로 쉬거나 목록의 뒤에 있어도 사슬의 자리가 튀지 않는다. 골반 step이 없으면 1이다. 골반 step이 둘이면 비율도 고친 거리도 뒤의 것이 남는다. UE는 처음 것만 쓴다. 뒤에 도는 step이 대상의 골반을 정하므로 그 값이 맞다.

## 3.2 사슬의 회전 — `ChainRetargetStep`

사슬마다의 설정:

| 설정 | 기본 | 뜻 |
|---|---|---|
| `isEnabled` | 참 | 거짓이면 리타깃 pose의 모양으로 부모를 따라간다 |
| `rotationMode` | `Interpolated` | 아래 |
| `rotationAlpha` | 1 | 0이면 리타깃 pose(3.5절) |
| `translationMode` | `None` | 3.3절 |
| `translationAlpha` | 1 | 0이면 리타깃 pose(3.5절) |

같은 사슬의 설정을 두 번 적으면 앞의 것을 쓴다.

먼저 원본 사슬을 대상 사슬의 부모에 옮겨 붙인다. 리타깃 pose에서 두 부모가 어긋난 만큼은 지킨다.

`원본의 새 부모 = S부모0 · T부모0⁻¹ · T부모` (행 벡터 차례로, 먼저 곱하는 것이 왼쪽이다)

거기에 원본 사슬의 지금 local을 이어 옮겨 붙인 사슬을 얻는다. 이렇게 하면 대상의 부모를 덜 돌렸거나 옮기지 않았을 때도 사슬은 부모에서 본 모양을 지킨다.

본마다 `T회전 = 원본의 지금 회전 · 원본의 리타깃 pose 회전⁻¹ · T0회전`이다. 원본의 어디를 볼지가 방식이다:

| 방식 | 원본의 어디를 보나 |
|---|---|
| `Interpolated` | 같은 비율의 변환. 본 수가 달라도 굽은 모양이 고르게 나뉜다 |
| `OneToOne` | 시작에서 같은 번째. 원본이 모자라면 마지막 본 |
| `OneToOneReversed` | 끝에서 같은 번째. 대상이 남으면 앞쪽 본은 리타깃 pose의 local로 부모를 따라간다 |
| `MatchChain` | `Interpolated` 뒤에 뼈의 방향을 원본 사슬의 선에 맞춘다(3.4절) |
| `MatchScaledChain` | 위와 같되 원본의 선을 대상의 길이로 맞춘 뒤 |
| `CopyLocal` | 비율이 가장 가까운 본의 local 회전 차이를 대상의 local에 곱한다. 두 본의 축이 같을 때만 맞다 |
| `None` | 보지 않는다. 리타깃 pose의 local로 부모를 따라간다 |

사슬의 본을 옮기면 자손이 따라오지만, 앞의 골반 step이 놓은 골반은 제자리에 둔다. 루트에 사슬이 있을 때(`루트 → 골반`) 골반이 루트를 따라 한 번 더 도는 것을 막는다. 골반이 그 사슬의 본이면 사슬이 정한다.

## 3.3 사슬의 위치

"부모"는 이미 옮긴 대상의 부모다. "기준 offset"은 리타깃 pose에서 부모에서 본 자리다. "원본의 실제 자리"는 옮겨 붙이지 않은 원본에서, 회전 방식이 보는 곳의 자리다. 회전 방식이 `None`이면 같은 비율의 자리이고, `OneToOneReversed`의 남는 앞쪽 본은 볼 곳이 없어 기준 offset을 쓴다.

| 방식 | 자리 |
|---|---|
| `None` | 부모 · 기준 offset. 뼈의 길이가 그대로다 |
| `GloballyScaled` | 원본의 실제 자리 · 전체 비율(3.1절) |
| `Absolute` | 원본의 실제 자리 |
| `StretchUniformly` | 부모 · (기준 offset · 원본 사슬이 늘어난 비율). 시작 본은 늘이지 않는다 |
| `StretchNonUniformly` | 위와 같되 비율을 원본의 가장 가까운 뼈에서 잰다 |
| `OrientAndScale` | 아래 |

`GloballyScaled`와 `Absolute`의 자리는 원본에서만 나온다. 골반 step의 offset이나 바닥 맞추기로 대상의 골반을 옮겨도 이 사슬은 따라가지 않는다.

`OrientAndScale`은 원본의 뼈가 가리키는 쪽과 늘어난 정도를 따른다. 본마다:

1. 원본의 본은 본 수가 같으면 같은 번째, 다르면 비율이 가장 가까운 본이다. 회전 방식과 상관없다.
2. 리타깃 pose에서 원본 뼈의 방향을 대상 뼈의 방향으로 돌리는 회전 `D`를 연결할 때 구해 둔다.
3. 옮겨 붙인 원본에서 지금 뼈의 방향 `d`와 길이의 비율 `s`를 구한다. `Q`는 원본 뼈의 부모가 리타깃 pose에서 돈 회전이다(사슬의 첫 본이면 옮겨 붙인 새 부모). 뼈의 방향은 부모의 회전이 정하기 때문이다.
4. `자리 = 부모 자리 + (Q · D · Q⁻¹) · d · (대상 뼈의 길이 · s)`
5. 어느 쪽이든 리타깃 pose의 길이가 0.1cm 이하면 비율을 쓸 수 없다. 원본이 부모에서 벗어난 거리를 그대로 더한다.

UE는 4의 괄호가 언제나 `D`다(1.5절). `Q`가 항등일 때, 곧 리타깃 pose에서는 같다.

사슬을 모두 구한 뒤 `IkPose::MoveBones`로 한꺼번에 옮긴다.

## 3.4 원본의 선에 맞추기

`Interpolated`는 회전을 고르게 나누므로 손의 자리가 원본과 조금 다르다. 이 방식은 뼈의 끝이 원본 사슬을 이은 꺾은선 위에 오게 다시 돌린다. 두 사슬 모두 본이 셋 이상일 때만 한다.

1. 옮겨 붙인 원본 사슬의 자리들을 잇고, 시작점을 대상 사슬의 시작 본으로 옮긴다. `MatchScaledChain`이면 시작점을 중심으로 `대상 길이 / 원본 길이`를 곱한다.
2. 시작 본부터 차례로: 꺾은선에서 이 본으로부터 직선 거리가 뼈의 길이와 같은 첫 점을 찾는다(앞 본에서 찾은 곳부터 본다). 선이 모자라면 마지막 조각을 이어 늘인다.
3. 뼈가 그 점을 가리키게 짧은 쪽으로 돌린다. 뒤의 본들은 자리만 따라 옮기고 회전은 지킨다. 그래서 비틀림이 남는다.

길이가 0인 뼈는 건너뛴다. 원본의 선이 한 점이면 맞추지 않는다.

## 3.5 세기

`rotationAlpha`와 `translationAlpha`는 사슬의 local에서 리타깃 pose와 섞는다. component에서 섞으면 뼈의 길이가 달라지기 때문이다. 앞에서부터 부모에 다시 잇는다. UE처럼 범위를 막지 않는다. 1보다 크면 움직임이 과장되고 음수면 뒤집힌다. 유한하지 않은 값이면 그 사슬만 쉬고 알린다.
