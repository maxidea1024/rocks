# 지형 — 6.8 TN11 세부: grass

[목차](README.ko.md) · 뼈대와 UE 사실은 [6.5절·6.6절](06-SplinesGrass.ko.md)

### 6.8 TN11 세부 — grass(개정 225)

지형 머티리얼이 "어디에 무엇이 얼마나"를 내고, 카메라 둘레에 인스턴스를 놓는다. 선행: 인스턴스 id와 렌더 상태([엔진 런타임 43.11절·43.12절](../EngineRuntime/43-InstancedStaticMesh.ko.md)), 인스턴스 묶음과 grass map 그리기([렌더러 55장](../Renderer/55-InstancedMeshDesign.ko.md)).

#### 6.8.1 에셋 `TerrainGrassType`

`Terrain/Grass/TerrainGrassType.h`. 필드는 `varieties`(`Array<TerrainGrassVariety>`)와 `enableDensityScaling`(참 — `terrain.grass.density_scale`을 따른다)이다.

`TerrainGrassVariety`(UE `FGrassVariety`와 같은 값, 같은 기본값):

| 묶음 | 필드 |
|---|---|
| 메시 | `grassMesh`, `overrideMaterials`, `minLod`(−1–8, −1 = 메시 값) |
| 밀도 | `grassDensity`(품질 수준별, 10 m × 10 m당 수, 0–1000, 기본 400), `allowedDensityRange`(0–1) |
| 배치 | `useGrid`(참), `placementJitter`(0–1, 기본 1), `scaling`(Uniform·Free·LockXY), `scaleX`·`scaleY`·`scaleZ`(최소·최대, 1–1), `weightAttenuatesMaxScale`(끔), `maxScaleWeightAttenuation`(0.5), `randomRotation`(참), `alignToSurface`(참), `alignToTriangleNormals`(참) |
| 거리 | `startCullDistance`·`endCullDistance`(품질 수준별, cm, 기본 10000) |
| 그리기 | `receivesDecals`(참), `affectDistanceFieldLighting`(끔), `castDynamicShadow`(참), `castContactShadow`(참), `lightingChannels` |

- `alignToTriangleNormals`는 `alignToSurface`와 `useGrid`가 모두 켜졌을 때만 뜻이 있다(편집 조건). Halton 배치는 늘 삼각형 법선을 쓴다.
- UE의 `bKeepInstanceBufferCPUCopy`는 두지 않는다. Rocks 컴포넌트는 CPU 데이터를 늘 갖는다. `ShadowCacheInvalidationBehavior`는 가상 그림자 맵이 생기는 단계에 더한다.
- UE 필드 둘은 읽는 쪽이 생기는 단계에 더한다: `bUseLandscapeLightmap`(인스턴스가 지형 lightmap을 읽는 길 — Ignis), `InstanceWorldPositionOffsetDisableDistance`(렌더러가 그 거리를 읽을 때). 읽지 않는 필드를 먼저 저장하지 않는다.
- 품질별 값은 지금의 `TerrainPerQualityFloat`를 쓴다. 품질 수준은 CVar 묶음 `quality.terrain`이다.
- 상태 해시 `StateHash()`는 모든 필드의 해시다. 에셋을 고치면 그 type의 인스턴스만 다시 만든다. grass map은 그대로다.

**이름으로 잇는다.** 머티리얼 `Terrain.GrassOutput` 원소에 필드 `grassType`(`material::MaterialAssetReference`)을 더한다. 지형의 공유 속성 `grassTypeOverrides`(이름 → `TerrainGrassType`, region마다 바꿀 수 있음 — UE `GrassTypesOverrides`)가 같은 이름의 에셋을 바꾼다. grass map과 캐시의 키는 에셋이 아니라 이름이다.

원소의 에셋이 비어 있고 바꾸는 값도 없으면 그 이름은 인스턴스를 만들지 않는다. 머티리얼 쿠킹은 `CheckGrassOutput`이 "Grass type not set." Warning을 낸다. 지금의 "읽는 곳이 없음" Warning은 지운다. UnrealExchange의 `GrassType` 경고도 지우고 `ULandscapeGrassType`을 이 에셋으로 옮긴다.

#### 6.8.2 grass map

`TerrainGrassMap`(`Terrain/Grass/TerrainGrassMap.h`): component 정점 격자의 높이 평면(uint16)과 이름마다 weight 평면(uint8). 모두 0인 평면은 담지 않는다. 상태 셋을 구별한다: 아직 없음(null), 계산했고 비었음, 값 있음. 만든 뒤 바뀌지 않는 공유 객체라 작업 스레드가 잠금 없이 읽는다.

높이를 heightmap에서 다시 읽지 않고 담는 까닭은 머티리얼의 WPO가 더해진 값이기 때문이다.

**생성 키.** 무엇이 바뀌면 다시 만드는지다: 형식 버전, 병합한 높이의 해시(법선 제외), 머티리얼이 읽는 weightmap의 해시, 그 component가 쓰는 머티리얼의 해시(인스턴스부터 부모까지 패키지 내용 해시와 정적 파라미터), WPO가 있으면 component 회전. grass type 에셋은 들지 않는다.

**에디터에서 만들기**(`TerrainEditor`의 `TerrainGrassBuilder`). 병합이 끝난 component의 키를 견주고, 다르면 요청 목록에 넣는다. TNR10에 요청을 보내고 결과를 받는다.

- 카메라에 가까운 것부터, 한 번에 `terrain.grass.map.max_rendering`(3)개다.
- 도구가 stroke를 하는 동안과 병합이 남아 있는 동안은 새로 시작하지 않는다. 앞의 grass는 그대로 보인다.
- 결과가 왔을 때 키가 이미 달라졌으면 버리고 다시 요청한다.
- `NotReady`(셰이더나 텍스처 준비 중)는 다음 Tick에 다시 보낸다. 다른 오류는 Error 한 번이고, 키가 바뀔 때까지 다시 시도하지 않는다.
- grass 원소가 없는 머티리얼은 GPU를 거치지 않고 "비었음"이 된다.

**저장(TND26).** grass map은 편집 데이터와 같은 bulk에 생성 키와 함께 저장한다(UE와 같다). 에디터는 레벨을 저장하기 전에 남은 map을 끝까지 만든다. 진행 창에서 취소할 수 있고, 취소하면 그 component는 키가 낡은 채 저장된다. 레벨을 다시 열었을 때 키가 같으면 GPU를 거치지 않는다.

**쿠킹.** 쿠커는 저장된 map을 압축해 `componentData` 행에 더한다. GPU가 필요 없다. 키가 낡았거나 map이 없으면 쿠킹 Error다: `Grass map of terrain component {Component} is out of date. Open and save the level, or run --run=terrain-grass`. 명령 `terrain-grass`는 레벨을 열어 map을 만들고 저장한다. GPU 장치가 있는 프로세스에서만 돈다. 이름 → grass type 에셋 테이블도 같이 쿠킹한다. 게임에는 머티리얼 그래프가 없기 때문이다. 이 에셋들은 레벨의 의존성으로 신고한다.

- `stripGrassWhenCookedServer`(참)와 `stripGrassWhenCookedClient`(끔)가 대상마다 뺀다. UE 기본값은 둘 다 끔이다. Rocks 서버는 렌더가 없으므로 서버 쪽 기본을 켠다.
- 런타임 생성(UE `UseRuntimeGeneration`)은 두지 않는다(TND27). 쿠킹한 게임에서 높이가 바뀌는 기능이 없다. 게임이 지형을 고치는 기능이 생기면 그 단계가 더한다.

#### 6.8.3 배치 계산

`TerrainGrassPlacement`(`Terrain/Grass/TerrainGrassPlacement.h`)는 순수 함수다. 입력은 grass map, variety 값, 하위 구역, seed, 제외 상자다. 출력은 `InstancedStaticMeshInstances`다(43.12절 — 워커에서 만들고 게임 스레드가 통째로 옮긴다).

1. 한 변 수 N = ceil(√|Ex · Ey · density ÷ 10⁶|). E는 component 크기 × scale이다. 밀도는 배율을 곱한 값이다.
2. 하위 구역 한 변 S = clamp(ceil(N ÷ √max(1024, 최대 수)), 1, 16). 구역마다 N ÷ S다.
3. 격자: 칸 중심에서 ±`clamp(jitter, 0, 0.99)` × 칸 ÷ 2만큼 흔든다. 아니면 Halton(2, 3)이고, 시작 번호는 variety와 구역을 지나며 이어진다.
4. weight는 bilinear로 읽는다. weight > 최소, weight ≤ 최대, weight ≥ 난수이고 제외 상자 밖이면 둔다.
5. 높이는 지형 삼각형의 무게중심 보간이다. 대각선은 (0, 0)–(1, 1)이고 충돌·렌더와 같다.
6. scale, 회전, 법선 맞춤을 준다. `weightAttenuatesMaxScale`이면 최대 scale을 weight로 줄인다. 격자는 이웃 격자 점에서 매끈한 법선을 구하고, `alignToTriangleNormals`나 Halton이면 삼각형 법선이다.
7. 인스턴스 변환은 component 기준 상대 값이고 grass 컴포넌트의 scale은 1이다.

seed는 문자열 `이름_type_sectionX_sectionY_subX_subY_variety`의 해시다. 난수는 Core `RandomStream`이다. 식은 UE와 같지만 난수 값은 같지 않다. 같은 입력은 어느 기계에서나 같은 결과를 낸다.

구멍(9.3절 구멍 weight)인 칸에는 놓지 않는다. UE는 놓는다: 구멍 위에 풀이 떠 보인다. 머티리얼에서 weight를 빼는 것을 사람이 기억하지 않아도 되게 한다(TND28). 구멍은 grass map 만들기가 weight를 0으로 눌러 반영한다.

#### 6.8.4 수명(`TerrainGrassSystem`)

`TerrainWorldSubsystem`이 하나를 갖고 Tick마다 돌린다. 렌더가 없는 World는 만들지 않는다.

**카메라.** 지난 프레임에 그린 view의 위치를 쓴다(UE `ViewLocationsRenderedLastFrame`). Rocks World에는 이 값이 없으므로 `World::ViewLocations()`를 더한다. `RenderSceneSubsystem`이 프레임을 만들 때 채운다(반사 capture와 썸네일 view는 넣지 않는다). 게임과 에디터 viewport가 같은 길이다. view가 없으면 아무것도 만들거나 버리지 않는다.

**Tick 한 번.**
1. 지형마다 가장 먼 끝 거리로 먼저 거른다. 그 뒤 component → 이름 → variety → 구역 순서로 본다.
2. 필요 거리 = 끝 거리 × `cull_distance_scale`. 구역 상자까지 거리가 필요 거리 × `guard_band_multiplier` 안이면 만들고, `guard_band_discard_multiplier` 안이면 유지한다.
3. 만들 것은 가까운 순으로 프레임당 `max_create_per_frame`개, 동시에 `max_async_tasks`개다. 에디터에서 지형 모드가 켜져 있으면 4배다.
4. 작업이 끝나면 게임 스레드가 프레임당 하나씩 받아 컴포넌트에 넣는다. 받을 때 항목이 이미 버려졌거나 입력 번호가 바뀌었으면 결과를 버린다.
5. 유지 거리 밖에 `min_time_to_keep`초와 `min_frames_to_keep` 프레임이 모두 지난 것을 프레임당 하나씩 지운다.

**다시 만들기.** 제외 상자, grass map, type 상태 해시, 배율 CVar가 바뀌면 그 항목만 다시 계산한다. 새 결과를 넣을 때까지 앞의 인스턴스를 그대로 둔다. 컴포넌트를 새로 만들지 않고 `SetInstances`로 바꾸므로 깜빡임이 없다.

**컴포넌트.** `GrassInstancedStaticMeshComponent`(ISM 상속, `Terrain` 모듈)다. 저장하지 않고 Inspector와 Outliner에 나오지 않는다. 충돌, 내비게이션, picking이 없다(picking은 뒤의 지형을 고른다). 지형 component의 region Actor에 붙고, region이 내려가면 함께 없어진다. 인스턴스 0개인 결과는 컴포넌트를 만들지 않고 "비었음"으로 기억한다.

**제외 상자.** `AddGrassExclusionBox(owner, box)`, `RemoveGrassExclusionBox(owner)`, `ClearGrassExclusionBoxes()`. 소유자는 약한 참조다. 상자가 닿는 구역만 다시 만든다. 이때는 프레임당 생성 수 상한을 받지 않는다.

**끄기.** `Terrain::SetGrassEnabled(false)`와 `terrain.grass.enable 0`은 있는 것을 모두 지우고 돌고 있는 작업의 결과를 버린다.

**CVar.** 6.6절 목록에 `terrain.grass.guard_band_discard_multiplier`(1.4), `terrain.grass.map.max_rendering`(3), `terrain.grass.tick_interval`(1), 명령 `terrain.grass.flush`를 더한다.

#### 6.8.5 에디터

- Content Browser의 Terrain 묶음에 "Terrain Grass Type". 편집은 공용 에셋 상세 창이다.
- 지형 Inspector의 Grass 묶음: Grass Type Overrides, 두 Strip 속성.
- Build 메뉴의 "Build Grass Maps"(UE와 같은 자리). 낡은 map의 수를 보이고 만든다.
- 상태는 지형 패널이 아니라 진행 표시로만 보인다: `Building grass maps ({Remaining} left)`.

#### 6.8.6 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| TN11a | `TerrainGrassType`, 노드 필드, 재정의, 교환, 검사 문구 | — |
| TN11b | `TerrainGrassMap` 형식과 저장, 생성 키, 배치 계산 | TN11a, CM6a4a(`InstancedStaticMeshInstances`) |
| TN11c | 수명, 컴포넌트, 제외 상자, CVar, `World::ViewLocations` | TN11b |
| TN11d | TNR10 연결, `TerrainGrassBuilder`, 저장 전 완성 | TNR10, `render-fu13` |
| TN11e | 쿠킹, 빼기, `terrain-grass` 명령, 에디터 화면 | TN11d |

TN11a–TN11c는 렌더러를 기다리지 않는다. 시험은 손으로 만든 grass map을 쓴다. 화면에 나오는 것은 RSI2 뒤다.

#### 6.8.7 시험

1. 배치: UE 식의 참조 계산과 개수·위치 규칙 대조(격자, Halton, 하위 구역 나눔), 같은 입력 두 번과 워커 수를 바꾼 결과의 byte 일치, 이웃 구역 사이 겹침과 틈 없음, 기울어진 면에서 높이와 법선, 구멍 칸과 제외 상자 안 0개, weight 범위 경계.
2. map: 형식 왕복, 잘린 byte 거부, 0 평면 제거, 세 상태 구별. 키가 높이·weight·머티리얼 부모·정적 파라미터마다 바뀌고 grass type과 법선에는 바뀌지 않음.
3. 수명: 다가가면 생기고 멀어져도 시간과 프레임이 지날 때까지 남음, 프레임당 상한, 늦게 온 결과 버리기, region 내림, 끄기, 다시 만드는 동안 앞 것이 남음, view가 없으면 그대로. 시간은 시험이 준다.
4. 에디터: 편집 → 새 map → 인스턴스, stroke 중 멈춤, 저장 전 완성과 취소, 다시 열면 GPU 요청 0개, undo.
5. 쿠킹: 낡은 키 Error, 대상별 빼기, 증분 재쿠킹, 쿠킹한 게임의 인스턴스가 에디터와 byte 일치, 에셋 의존성.
6. 화면: 산맥 장면의 풀 layer에 풀을 놓은 그림. 거리 fade, 그림자, 구멍 둘레를 직접 본다.
