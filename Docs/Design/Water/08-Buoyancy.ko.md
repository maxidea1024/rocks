# 8. 부력과 수영

[목차](README.ko.md)

## 8.1 두 가지 길

| | 구 부력 `BuoyancyComponent` | 모양 부력 `BuoyancySubsystem` |
|---|---|---|
| 플러그인 | `Water` | `WaterBuoyancy` |
| 쓰는 곳 | 배, 탈것처럼 손으로 맞추는 물체 | 나무 상자, 통, 잔해처럼 많은 물체 |
| 설정 | 구(pontoon)마다의 자리와 크기, 많은 계수 | 물의 밀도와 항력만 |
| 계산 | 구의 잠긴 부피 | 충돌 모양의 잠긴 부피 |
| 네트워크 | 서버에서 계산 | 서버에서 계산 |

한 물체에 둘 다 걸면 부력이 두 번 든다. `BuoyancyComponent`가 있는 물체는 모양 부력에서 뺀다.

## 8.2 언제 계산하는가

둘 다 Physics 단계의 고정 스텝마다, 사용자의 Fixed Tick 뒤, 물리 step 바로 앞에서 계산한다(`World/Physics/BodyForce.h`의 힘은 그 스텝에만 든다).

Subsystem이 이 자리에서 계산할 방법이 지금은 없다. Subsystem은 Fixed Tick을 가질 수 없고, 엔진 단계는 자리마다 콜백이 하나이며 물리 step의 자리는 물리가 이미 쓴다. 엔진에 `PhysicsPrepare` 단계를 더한다(WE11). 여러 Subsystem이 차례를 정해 함께 등록할 수 있다.

- 몸의 위치와 속도는 `ReadKinematics`로 읽는다. 컴포넌트의 transform은 프레임에 한 번만 바뀌므로 둘째 스텝부터 틀린다(물리 3.2절).
- 파도는 그 스텝의 시각으로 계산한다(3.4절).
- **잠듦.** 지금은 힘을 주면 늘 몸이 깨고 잠드는 시계가 되돌아간다(`ApplyBodyForce`). 그대로 쓰면 잔잔한 호수에 뜬 상자도 영원히 잠들지 못한다. 힘에 "깨우지 않음"(`BodyForce::wake = false`)을 더해 달라고 물리에 요청한다(WE11).
  - 잔잔한 물에서는 깨우지 않는 힘을 쓴다. 가라앉음이 멎으면 잠들고, 잠든 물체는 계산하지 않는다.
  - 최대 파고가 1 cm를 넘는 바디에서는 깨우는 힘을 쓴다. 파도 위에서 잠들면 공중에 멈춘 것처럼 보인다. UE의 기본(`bKeepFloatingObjectsAwake` 거짓)과 다르다. 설정으로 UE처럼 할 수 있다.
  - 물의 높이, 자리, 모양, 파도가 바뀌거나 바디가 사라지면 그 물에 잠긴 몸을 모두 깨운다.

UE의 `Buoyancy` 플러그인은 물리 스레드의 콜백에서 계산하고, `UBuoyancyComponent`는 게임 스레드와 비동기 두 벌의 식을 갖는다. 두 벌의 결과가 서로 다르다. Rocks의 물리는 동기 고정 스텝이라 한 벌이면 된다.

물체가 많으면 스텝마다의 계산을 셋으로 나눈다. `PhysicsScene`은 게임 스레드에서만 부를 수 있다.

1. 게임 스레드에서 몸의 위치와 속도를 모은다.
2. 작업 스레드에서 몸마다 힘을 계산한다.
3. 게임 스레드에서 몸의 handle 순서로 힘을 준다. 스레드 수와 결과가 상관없다.

부력은 서버가 계산하고 결과를 복제한다. 클라이언트에서 복제된 몸은 kinematic이라 계산하지 않는다. 내가 모는 배를 클라이언트가 미리 계산하는 일은 물리 몸의 예측이 생긴 뒤다(네트워킹 9.12절). ragdoll은 몸마다 계산하고, 클라이언트마다 다를 수 있다.

## 8.3 모양 부력

### 물에 닿은 물체 찾기

바디마다 `OverlapBody`로 겹친 동적 물체를 찾는다. 최대 파고만큼 위로 넓히고 `ignoreBlocks`를 켠다(물의 프로필에 "막음"인 지형이 빠진다). 물의 충돌은 질의 전용이라 물리 접촉이 생기지 않는다. 바다처럼 큰 바디는 겹친 것이 많으므로, 지난 스텝의 목록에 들어온 것과 나간 것만 반영한다. 겹침 목록은 프레임마다 한 번 다시 찾으므로, 물이 움직이거나 높이가 바뀌어도 낡지 않는다(UE는 바디가 더해지고 빠질 때만 물의 자료를 만든다).

한 물체가 여러 바디에 겹치면 수면이 높은 바디부터 계산하고, 모양 하나는 한 바디에서만 잠긴다(UE와 같다). 강과 바다가 만나는 곳에서 부력이 두 번 들지 않는다.

### 잠긴 부피와 힘

모양은 `PrimitiveComponent::BuildBodyGeometry`로 얻는다. scale을 곱하기 전의 값이고 용접된 자식은 따로 나온다. 몸 하나의 모양을 한 번 합쳐 두고, 모양, scale, 용접이 바뀔 때만 다시 만든다. 삼각형 충돌만 있는 몸은 부피가 없으므로 빼고 한 번 경고한다.

모양마다(상자, 볼록, 구, 캡슐):

1. 모양의 중심에서 수면의 위치와 법선을 얻는다(UE는 파도가 있거나 구운 물일 때만 이렇게 하고, 나머지는 물체에서 가장 가까운 수면 한 점을 모든 모양에 쓴다). 그 평면으로 모양을 자른다. 한 모양 안에서는 수면을 평면으로 본다.
2. 잘린 모양의 면을 삼각형으로 나누고, 안쪽 기준점과 이은 사면체로 부피와 부피 중심을 구한다.
3. 부력 `ρ·V·g`를 부피 중심에 위로 준다. 중력은 그 물체의 중력을 쓴다. CVar로 수면의 법선 방향으로도 줄 수 있다(UE `bBuoyancyAlgorithmsAccurateBuoyancyAlongNormal`).
4. 잠긴 삼각형마다 상대 속도로 항력과 양력을 준다.
   - 물의 속도는 삼각형의 중심에서 얻고 수면 평면에 투영한다.
   - 상대 속도 `r = 물 − 물체의 그 점`과 바깥쪽 법선이 같은 쪽을 보는 면(`r·n ≥ 0`)에만 준다. 부호는 UE의 식 그대로다.
   - `A' = A·(r·n)/|r|`, 항력 `½·ρ·|r|·r·A'·drag`, 양력 `½·ρ·|r|·(r × (n × r)/|n × r|)·A'·lift`.
5. **부피 맞추기**: 충돌 모양의 부피는 실제 부피(질량 ÷ 밀도)와 다르다. `실제 < 모양`이면 잠긴 부피에 그 비를 곱한다. 그래서 속이 빈 상자도 밀도대로 뜬다.

구와 캡슐은 면을 나눈 볼록 모양으로 근사한다. UE는 둘을 경계 상자로 계산해, 공이 상자처럼 뜬다. 구의 부력은 중심에 주어 회전력이 생기지 않는다.

**UE와 다른 것**

- 부피 중심을 사면체의 부피로 가중한다. UE의 삼각형 길은 넓이로 가중해 겉면의 중심을 쓴다. 기운 물체의 복원력과, 좌우가 다른 물체의 중심이 어긋난다.
- 항력이 한 스텝에 상대 속도를 뒤집지 못하게 자른다. 가벼운 물체가 센 물살에서 튀지 않는다. UE의 `UseImplicitDrag`(기본 켜짐)처럼 `1/(1 + β·Δt)`를 곱하는 방식으로 한다. 한 스텝의 속도 변화는 500 cm/s, 5 rad/s로 자른다.
- Jolt의 `GetSubmergedVolume`을 쓰지 않는다. 부피와 중심은 주지만 삼각형마다의 항력은 계산할 수 없다. 대신 시험에서 부피를 견주는 기준으로 쓴다.
- **길이 하나다.** UE는 파도가 있거나 구운 물이면 삼각형으로 계산하고, 파도 없는 강, 호수, 바다는 상자를 나눈 근사로 계산한다(`p.Buoyancy.bUseAccurateIntegrationForSplines` 기본 0). 그 근사는 항력이 `1 − drag·Δt` 감쇠이고, 양력이 없고, 수면의 법선 쪽으로 민다. Rocks는 늘 삼각형으로 계산한다. 파도를 켜고 끌 때 배의 거동이 바뀌지 않는다. 대신 **파도 없는 물에서는 UE와 움직임이 다르다**.

### 설정

`Project Settings > Water Buoyancy`에 둔다.

| 필드 | 기본 | 뜻 |
|---|---|---|
| `enabled` | 참 | |
| `waterDensity` | 1 g/cm³ | |
| `waterDrag`, `waterLift` | 1, 0 | |
| `keepFloatingObjectsAwake` | `WavyWater` | `Never`(UE의 기본), `WavyWater`, `Always` |
| `surfaceTouchEvents` | Begin, End | 낼 이벤트 |
| `minTouchSpeed` | 100 cm/s | 이보다 느리게 닿으면 이벤트를 내지 않음 |
| `includeWaves` | 참 | 파도를 넣음 |

뜨는 물체는 물의 충돌 프로필에 겹치는 시뮬레이션 몸 전부다. 물체의 프로필에서 물 채널을 무시하게 하면 뜨지 않는다. UE의 `CollisionChannelForWaterObjects`는 물리 스레드에서 물을 알아보려고 물에 쓰는 채널이라 옮기지 않는다. Rocks는 바디를 직접 안다.

큰 배는 한 점이 아니라 모양마다 수면과 유속을 얻으므로, 뱃머리와 꼬리가 다른 높이에 있어도 맞는다.

이벤트 `OnSurfaceTouchBegin`, `OnSurfaceTouching`, `OnSurfaceTouchEnd`는 물체, 바디, 닿은 자리, 속도, 잠긴 부피를 준다. 물보라 효과와 소리가 쓴다. 일부만 잠긴 동안에만 나고, 다 잠기면 `OnSurfaceTouchEnd`다. 견주는 속도는 물에 대한 것이 아니라 물체의 속도다. UE와 같다. 스텝 안에서 모아 물리 결과 단계에서 낸다.

## 8.4 구 부력

`BuoyancyComponent`는 액터의 시뮬레이션하는 몸에 붙는다. 필드는 UE와 같다.

| 필드 | 기본 |
|---|---|
| 구마다 `relativeLocation` 또는 `centerSocket`, `radius` | (0,0,0), 100 cm |
| `centerPontoonsOnCenterOfMass` | 참 |
| `buoyancyCoefficient`, `buoyancyDamp`, `buoyancyDamp2` | 0.1, 1000, 1 |
| `rampMinSpeed`, `rampMaxSpeed`, `rampMax` | 20, 50 km/h, 1 |
| `maxBuoyantForce` | 5,000,000 |
| `applyDrag`, `dragCoefficient`, `dragCoefficient2`, `angularDragCoefficient`, `maxDragSpeed` | 거짓, 20, 0.01, 1, 15 km/h |
| `applyRiverForces`, `shorePushFactor`, `riverPathWidth`, `maxShorePushForce` | 참, 0.3, 300 cm, 300 |
| `waterVelocityStrength`, `maxWaterForce` | 0.01, 10000 |
| `alwaysAllowLateralPush`, `allowCurrentWhenMovingFastUpstream` | 거짓, 거짓 |
| `applyDownstreamRotation`, `downstreamAxis`, `strength`, `stiffness`, `damping`, `maxAcceleration` | 거짓, 0, 0.05, 20, 5, 10 |

구 하나의 힘은 이렇다. d는 구의 바닥에서 수면까지를 [0, 2R]로 자른 값이다.

- 잠긴 부피 `V = (π/3)·d²·(3R − d)`.
- 감쇠 `max(damp·v + sign(v)·damp2·v², 0)`, v는 몸 전체의 위쪽 속도다(UE와 같다).
- 힘 `clamp(V·coefficient·ramp − 감쇠, 0, maxBuoyantForce)`에 질량을 나눈 계수를 곱해 위로 준다. ramp는 1에서 `rampMax`까지 전진 속도로 오른다.
- 들어가고 나갈 때 `OnPontoonEnteredWater`, `OnPontoonExitedWater`를 낸다. 구마다 `fxEnabled`로 효과를 끌 수 있고, 마지막에 얻은 수면의 정보를 읽을 수 있다.

강에서는 더한다.

- 유속 방향으로 민다. 강을 따라가는 속도의 **크기**가 유속보다 크면 밀지 않는다. 거슬러 빨리 올라가는 배도 밀지 않는다. `allowCurrentWhenMovingFastUpstream`이면 민다.
- `shorePushFactor`가 0 이상이면 기슭 쪽으로, 음수면 가운데의 `riverPathWidth` 길로 모은다. 길 안에서는 옆 움직임을 줄인다.
- `applyDownstreamRotation`이면 `downstreamAxis`가 하류를 향하게 돌린다.

구의 계수를 질량으로 나누는 계산(`ComputeSprungMasses`)은 질량 중심에서 구까지의 거리로 정한다. 구가 하나면 그것이 다 받고, 둘이면 질량 중심을 그은 비율로 나누고, 셋 이상이면 몫의 차이가 가장 작은 답을 고른다(UE와 같다). 한 줄로 놓여 답이 정해지지 않으면 그 줄 위에서 둘일 때처럼 나눈다.

**UE와 다른 것**: 힘은 스텝마다 계산하므로 프레임률이 달라져도 배의 움직임이 같다. UE는 길이 둘이다. 물리를 비동기로 돌리는 프로젝트는 비동기 길을, 나머지는 게임 스레드 길을 쓴다. 게임 스레드 길은 위의 강 필드 가운데 `shorePushFactor`, `waterVelocityStrength`, `maxWaterForce`만 보고 나머지를 무시하며, 유속으로 미는 힘을 `Δt`로 나눠 프레임률마다 세기가 다르다. Rocks는 필드를 모두 보는 비동기 길의 식을 쓰고, 미는 힘은 비동기 물리의 기본 스텝(1/30초)일 때의 세기에 맞춘 가속도로 둔다. 필드를 켜 두고도 동작하지 않던 UE 프로젝트를 옮기면 배가 다르게 움직일 수 있다.

## 8.5 수영(WE8)

UE에서 물 바디는 물리 볼륨이 아니다. 캐릭터가 물 바디에 들어가도 저절로 헤엄치지 않고, 게임이 직접 이동 방식을 바꾼다. Rocks는 이것을 잇는다.

엔진에 `PhysicsVolumeSource`를 더한다. 컴포넌트가 물리 볼륨으로 답하는 자리다. 종단 속도, 마찰, `waterVolume`, 우선순위를 내고, 잠긴 깊이와 수면의 선을 함수로 답한다. 지금 `PhysicsVolume` Actor를 전제하는 곳을 모두 고쳐야 한다.

| 자리 | 지금 | 고치는 것 |
|---|---|---|
| `SceneComponent::SetPhysicsVolume`, `physicsVolumeChanged` | `PhysicsVolume`이 아니면 실패하고, 이벤트가 Actor를 나른다 | 답하는 컴포넌트도 받고, 이벤트에 컴포넌트를 더한다 |
| `PrimitiveComponent::UpdatePhysicsVolume` | 월드에 볼륨이 없으면 바로 끝나고, 겹친 것의 주인 Actor만 후보다 | 답하는 컴포넌트의 수도 세고 후보에 넣는다 |
| `ResolvePhysicsVolume` | Actor만 안다 | 답하는 컴포넌트에서 값을 얻는다 |
| `CharacterMovement`의 `ImmersionDepth` | 볼륨 root의 형상을 훑고, 형상이 아니면 1(다 잠김)이다 | 답하는 쪽에 묻는다 |
| `CharacterMovement`의 `FindWaterLine` | 움직이지 않는 `WorldStatic`을 땅으로 보고 건너뛰고, 그 뒤 `PhysicsVolume`만 받는다 | 답하는 쪽이면 먼저 묻는다. 물 바디의 object type이 `WorldStatic`이라 그대로면 늘 걸러진다 |

물 바디는 이렇게 답한다.

- 잠긴 깊이와 수면은 질의로 낸다. 시각은 그 스텝의 것이다(3.4절). 파도를 넣을지는 `swimWithWaves`로 정한다(기본 참).
- 발목까지의 물에서 헤엄치지 않는다. 물의 깊이가 `캡슐 반높이 × 1.2`를 넘으면 들어가고, `× 1.0`보다 얕아지면 나온다. 두 값이 같으면 파도마다 들락거린다.
- 볼륨은 지금 자리나 겹침이 바뀔 때만 다시 고른다. 가만히 선 캐릭터에게 물이 차오르면 모른다. 물에 겹친 동안에는 스텝마다 다시 묻는다.
- 강의 유속을 캐릭터에 더한다. 헤엄치는 캐릭터는 유속만큼 흘러간다.
- 바디의 `affectsCharacterMovement`로 끈다. 기본은 참이다.

UE와 다른 동작이므로 사용자에게 알린다. UE에서 가져온 레벨은 이 필드를 거짓으로 둔다. 게임 코드가 이미 수영을 바꾸고 있을 수 있기 때문이다.

## 8.6 시험

| 시험 | 확인하는 것 |
|---|---|
| 정육면체, 밀도 0.5 | 반이 잠긴 채 멈춤. 오차 1% |
| 기운 상자 | 부력의 중심이 해석적으로 구한 값과 같음. Jolt의 `GetSubmergedVolume`과 부피가 같음 |
| 밀도가 물과 같은 공 | 어느 깊이에서든 머묾 |
| 잔잔한 호수의 상자 | 잠듦. 물을 올리면 깸 |
| 파고보다 얇은 강에서 마루에 올라탄 상자 | 겹침 목록에서 빠지지 않음 |
| 가만히 선 캐릭터에게 차오르는 물 | 헤엄이 시작되고, 경계의 파도에서 들락거리지 않음 |
| 강의 통나무 | 유속에 가까워지고 넘지 않음 |
| 30, 60, 120 Hz 프레임 | 같은 시각의 위치가 같음(고정 스텝) |
| 작업 스레드 1개와 8개 | 결과가 비트까지 같음 |
| 강과 바다의 경계 | 부력이 두 번 들지 않음 |
| 물체 1,000개 | 스텝당 시간(목표 1 ms 이하, 작업 스레드 8개) |
