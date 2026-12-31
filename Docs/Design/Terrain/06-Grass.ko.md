# 지형 — 6.8 TN11 세부: grass

[목차](README.ko.md) · 뼈대와 UE 사실은 [6.5절·6.6절](06-SplinesGrass.ko.md)

### 6.8 TN11 세부 — grass(개정 227)

지형 머티리얼이 "어디에 무엇이 얼마나"를 내고, 카메라 둘레에 인스턴스를 놓는다. 선행: 인스턴스 id와 렌더 상태([엔진 런타임 43.11절·43.12절](../EngineRuntime/43-InstancedStaticMesh.ko.md)), 인스턴스 묶음과 grass map 그리기([렌더러 55장](../Renderer/55-InstancedMeshDesign.ko.md)).

#### 6.8.1 에셋 `TerrainGrassType`

`Terrain/Grass/TerrainGrassType.h`. 필드는 `varieties`(`Array<TerrainGrassVariety>`)와 `enableDensityScaling`(참 — `terrain.grass.density_scale`을 따른다)이다.

`TerrainGrassVariety`(UE `FGrassVariety`와 같은 값, 같은 기본값):

| 묶음 | 필드 |
|---|---|
| 메시 | `grassMesh`, `overrideMaterials`, `minLod`(−1–8, −1 = 메시 값) |
| 밀도 | `grassDensity`(품질 수준별, 10 m × 10 m당 수, 0–1000, 기본 400), `allowedDensityRange`(0–1 — 벗어나면 검사가 거부한다) |
| 배치 | `useGrid`(참), `placementJitter`(0–1, 기본 1), `scaling`(Uniform·Free·LockXY), `scaleX`·`scaleY`·`scaleZ`(최소·최대, 1–1. 0과 음수도 받는다), `weightAttenuatesMaxScale`(끔), `maxScaleWeightAttenuation`(0.5), `randomRotation`(참), `alignToSurface`(참), `alignToTriangleNormals`(참) |
| 거리 | `startCullDistance`·`endCullDistance`(품질 수준별, cm, 0–1,000,000, 기본 10000) |
| 그리기 | `worldPositionOffsetDisableDistance`(cm, 0 이상, 기본 0 = 끄지 않음), `receivesDecals`(참), `affectDistanceFieldLighting`(끔), `castDynamicShadow`(참), `castContactShadow`(참), `lightingChannels` |

- `alignToTriangleNormals`는 `alignToSurface`와 `useGrid`가 모두 켜졌을 때만 뜻이 있다(편집 조건). Halton 배치는 늘 삼각형 법선을 쓴다.
- UE의 `bKeepInstanceBufferCPUCopy`는 두지 않는다. Rocks 컴포넌트는 CPU 데이터를 늘 갖는다. `ShadowCacheInvalidationBehavior`는 가상 그림자 맵이 생기는 단계에 더한다.
- `worldPositionOffsetDisableDistance`(개정 315)는 UE `InstanceWorldPositionOffsetDisableDistance`다. 그 거리 밖의 인스턴스는 머티리얼의 WPO를 계산하지 않는다. 컴포넌트의 같은 이름 값에 그대로 넣고, 컬링 거리와 달리 거리 배율과 품질 수준을 곱하지 않는다(UE `LandscapeGrass.cpp:3192`). UE의 `uint32` 대신 컴포넌트와 같은 `int32`다.
- UE `bUseLandscapeLightmap`(인스턴스가 지형 lightmap을 읽는 길)은 읽는 쪽이 생기는 Ignis 단계에 더한다. 읽지 않는 필드를 먼저 저장하지 않는다.
- 그림자: 인스턴스 컴포넌트의 `castShadow`는 `castDynamicShadow`나 `castContactShadow` 가운데 하나라도 켜졌는지다(UE `LandscapeGrass.cpp:3186`). shadow map에는 `castDynamicShadow`가 켜졌을 때만 들어간다.
- 품질별 값은 지금의 `TerrainPerQualityFloat`를 쓴다. 품질 수준은 CVar 묶음 `quality.terrain`이다.
- 상태 해시 `StateHash()`는 모든 필드의 해시다. 에셋을 고치면 그 type의 인스턴스만 다시 만든다. grass map은 그대로다.

**이름으로 잇는다.** 머티리얼 `Terrain.GrassOutput` 원소에 필드 `grassType`(`material::MaterialAssetReference`)을 더한다. 지형의 공유 속성 `grassTypeOverrides`(이름 → `TerrainGrassType`, region마다 바꿀 수 있음 — UE `GrassTypesOverrides`)가 같은 이름의 에셋을 바꾼다. grass map과 캐시의 키는 에셋이 아니라 이름이다. 그 지형의 어느 머티리얼에도 없는 이름을 적었으면 지형마다 Warning 한 번이다(UE `ValidateGrassTypeOverrides` — `Landscape.cpp:712–745`). 머티리얼의 이름을 아는 TN11d가 더한다.

원소의 에셋이 비어 있고 바꾸는 값도 없으면 그 이름은 인스턴스를 만들지 않는다. 머티리얼 쿠킹은 `CheckGrassOutput`이 원소마다 "Grass type not set." Warning을 낸다. grass map이 이 출력을 읽으므로 "읽는 곳이 없음" Warning은 내지 않는다(TN11d2가 지웠다). 노드의 참조는 새 역할 `MaterialAssetReferenceRole::Opaque`다: Build 의존이고, 머티리얼 모듈은 이 에셋의 클래스를 모르므로 노드 선언이 `TerrainGrassType`을 준다(에디터의 참조 칸이 이 클래스만 받는다). 쿠킹에서는 읽는 쪽이 확인한다. UnrealExchange는 노드의 `GrassType` 참조를 물리 재질과 같은 규칙으로 옮긴다(TN11a). `ULandscapeGrassType` 에셋을 옮기는 것은 UE 쪽 추출이 함께 있어야 하므로 TN11f다.

#### 6.8.2 grass map

`TerrainGrassMap`(`Terrain/Grass/TerrainGrassMap.h`): component 정점 격자의 높이 평면(uint16)과 이름마다 weight 평면(uint8). 모두 0인 평면은 담지 않는다. 구멍 칸이 있으면 칸마다 1 bit인 평면도 담는다. 상태 셋을 구별한다: 아직 없음(null), 계산했고 비었음, 값 있음. 만든 뒤 바뀌지 않는 공유 객체라 작업 스레드가 잠금 없이 읽는다.

높이를 heightmap에서 다시 읽지 않고 담는 까닭은 머티리얼의 WPO가 더해진 값이기 때문이다.

**생성 키.** 무엇이 바뀌면 다시 만드는지다. `TerrainGrassMapKey`(`Terrain/Edit/`)가 병합한 편집 소스와 머티리얼 해시에서 만든다: 형식 버전, component 크기, 머티리얼 해시, 병합한 높이와 법선, 모두 0이 아닌 칠 layer마다 id와 weight(구멍 layer도 같다). 법선은 가장자리 정점에서 이웃 component의 높이로도 바뀐다. UE는 법선을 넣지 않아 이웃을 고친 뒤 기울기로 나눈 grass의 가장자리가 낡은 채 남는다.

머티리얼이 무엇을 읽는지는 가려내지 않는다(TND29). 읽지 않는 layer를 칠해도 그 component를 한 번 더 그릴 뿐이고, 가려내는 규칙이 하나라도 틀리면 낡은 grass가 남는다. grass type 에셋의 내용은 들지 않는다. 텍스처, 커브, 파라미터 collection의 내용도 들지 않는다(UE와 같다): 그것만 바꿨으면 "Build Grass Maps"의 전체 다시 만들기를 쓴다.

**머티리얼 해시.** `TerrainGrassMaterial::Read`(`TerrainMaterial/TerrainGrassMaterial.h`)가 머티리얼 하나에서 해시와 grass 이름 목록을 함께 읽는다. 에디터와 쿠커가 같은 함수를 쓴다.

- 해시에 드는 것: instance마다(잎에서 루트로) 필드 전체의 값(`WriteReflected`, 다른 필드에서 나온 텍스처 테이블과 쿠킹 데이터는 뺀다), 루트의 머티리얼 속성, 루트 그래프와 쓰는 함수와 덮은 머티리얼 layer마다 그래프 의미 해시(노드 배치는 들지 않고 파라미터 기본값은 든다), 함수 instance의 덮은 값, 쓰는 aggregate의 칸(이름, 종류, 기본값). aggregate의 잇지 않은 칸은 기본값을 내므로 그 값도 weight를 바꾼다.
- grass 이름은 `Terrain.GrassOutput` 노드에서 읽는다. 루트 그래프, 부르는 함수, 머티리얼 layer를 모두 본다. 번역이 부르지 않는 것은 보지 않는다: 끈 노드와 끈 호출의 함수, 숨긴 layer, 맨 아래 layer의 혼합, `MaterialSample`로만 닿는 그래프. 이것을 가리지 않으면 셰이더에 없는 grass의 map을 쿠킹이 요구한다. 머티리얼 번역기가 노드를 하나만 받으므로 노드는 머티리얼마다 많아야 하나다. 노드의 입력 순서가 셰이더 출력 `GrassWeight<i>`의 번호다. 한 노드에 같은 이름이 둘이면 앞의 입력을 쓰고, 머티리얼 쿠킹이 뒤의 입력에 Warning을 낸다.
- 어느 머티리얼인지: component가 LOD 0에 그리는 소스 머티리얼이다. 구멍을 칠했고 구멍 머티리얼이 있으면 그것, 아니면 3.10.1절 순서의 LOD 0이다(`TerrainCombinationSource::GrassMaterial`). layer 조합 instance가 아니라 사용자가 고른 에셋이다.
- 머티리얼이 없거나, 머티리얼이 아닌 에셋이거나, 부모 사슬이 머티리얼에 닿지 않는 instance면 엔진 기본 머티리얼로 그리므로 grass 출력이 없는 것과 같다.

**자리.** 머티리얼이 world 위치나 world 법선을 읽으면 지형을 옮긴 뒤 map이 달라진다. UE는 이때 옛 map이 남는다. Rocks는 만든 때의 자리(레벨 안에서 component의 위치, 회전, scale)의 해시를 키와 나란히 저장한다(`TerrainStoredGrassMap::placement`, `TerrainGrassMapPlacementKey`). 에디터는 둘 가운데 하나라도 다르면 다시 만든다. 쿠커는 키만 견준다(TND30): 품은 레벨은 쿠킹할 때 인스턴스의 자리로 옮겨져, 만든 때의 자리와 늘 다르다.

**grass 종류 테이블의 저장.** 이름 → grass type 에셋은 `TerrainComponent::grassTypes`에 저장한다(UE `ULandscapeComponent::GrassTypes`). 게임에는 머티리얼 그래프가 없기 때문이다. map을 넣는 `StoreGrassMap`이 map, 키, 이 테이블을 한 번에 바꾸므로 키가 맞으면 테이블도 맞다(머티리얼 해시에 노드의 종류 id가 든다). 필드의 Soft 참조는 레벨의 의존성이 되어 grass type 에셋이 함께 쿠킹된다. `GrassTypes()`는 등록할 때와 값을 넣을 때 이 필드에서 만든다.

**byte 형식**(`TerrainGrassMapFormat`, 판 1). 같은 map은 늘 같은 byte다: 평면은 이름 순서이고, 0 평면이나 순서가 다른 byte는 `CorruptData`다. 이름은 문자열로 저장한다(이름 풀의 번호는 실행마다 다르다). 편집 데이터에는 생성 키, 자리의 해시와 함께 붙는다(2.3절 byte 형식 판 4).

**에디터에서 만들기**(`TerrainEditor`의 `TerrainGrassBuilder`). 병합이 끝난 component의 키를 견주고, 다르면 요청 목록에 넣는다. 그리기는 `TerrainGrassMapRenderer`, 머티리얼 읽기는 `TerrainGrassMaterialSource` 뒤에 둔다. 앞의 것은 렌더러 55.7절로 구현한다(아래 "그리는 쪽"). 그리는 쪽이 없으면 낡은 map을 그대로 두고, grass 출력이 없는 머티리얼의 map만 지운다.

- **언제 견주나.** `TerrainWorldSubsystem::GrassInputSerial`이 바뀌었거나 머티리얼이 바뀐 Tick에만 component 목록을 훑는다. 이 번호는 component가 들고 날 때, 병합 결과나 편집 소스가 바뀔 때, component의 렌더 값(머티리얼, 자리)을 다시 보낼 때 커진다. 높이와 weight의 해시는 `TerrainInfo::MergedRevision`이나 머티리얼 해시가 달라진 component만 다시 계산하고, 한 Tick에 32개까지다(레벨을 연 직후의 멈춤을 막는다).
- **저장하지 않은 머티리얼(TND32).** 머티리얼이나 그것이 쓰는 함수에 저장하지 않은 편집이 있으면 그 머티리얼의 component는 견주지 않고 앞의 map을 둔다. 화면과 쿠킹은 저장한 내용을 쓰므로, 편집 중인 그래프의 해시로 저장하면 옛 머티리얼로 그린 값이 새 키를 갖는다. 저장하면 다음 Tick에 견준다.

- 카메라에 가까운 것부터, 한 번에 `terrain.grass.map.max_rendering`(3)개다.
- 도구가 stroke를 하는 동안과 병합이 남아 있는 동안은 새로 시작하지 않는다. 앞의 grass는 그대로 보인다. 병합을 기다리는 지형의 component는 남은 일로 세지 않는다(병합이 끝나면 `GrassInputSerial`이 바뀌어 다시 센다). spline 갱신의 예약은 기다리지 않는다: 갱신이 실패하면 예약이 남아 grass도 영영 멈춘다. 갱신이 weight를 바꾸면 키가 달라져 다시 만든다.
- Tick의 순서는 훑기, 끝난 결과 넣기, 견주기, 새 요청이다. 훑기를 먼저 해야 내려간 region이나 바뀐 머티리얼의 결과를 넣지 않는다. 훑기가 실패하면(할당 실패) 그 Tick에는 아무것도 하지 않는다. 저장 직전이면 "확인하지 못함"으로 끝난다.
- 요청은 병합과 렌더 자료의 예약이 모두 처리된 Tick에만 보낸다. 받는 쪽은 그때의 지형 데이터와 머티리얼의 revision을 적어 두고, 렌더러가 다른 revision을 적용한 상태면 `NotReady`를 준다(렌더러 55.7절). 그래서 결과는 늘 요청한 때의 키에 맞는 값이다. 키, 자리, 구멍, 이름은 요청할 때의 것을 결과와 함께 저장한다. 그 사이에 키가 또 달라졌으면 저장한 뒤 다시 요청한다.
- 결과를 넣는 것도 편집이 닫힌 Tick에만 한다. 끄는 동안 온 결과는 닫힐 때까지 기다린다.
- `NotReady`(셰이더나 텍스처 준비 중, 옛 revision)는 결과로만 온다. 다음 Tick에 다시 보낸다. 요청이 있는 동안 렌더러가 필요한 텍스처의 전체 mip을 요구하므로 화면 밖의 component도 끝난다. 다른 오류는 Error 한 번이고, 키가 바뀔 때까지 다시 시도하지 않는다.
- 기다리는 component가 나머지를 막지 않게, 아직 시도하지 않은 것, 오래전에 시도한 것 순으로 고르고 같은 순위에서 가까운 것을 고른다. 숨긴 지형의 component(`Begin`이 `NotFound`)는 맨 뒤에서 이따금 다시 묻고, 남은 일로 세지 않는다: 화면이 가만히 있으면 프레임을 이어 가지 않는다. 다시 묻는 것은 한 Tick에 지형 Actor마다 하나, 모두 16개까지다. 하나라도 그려지면 그 Actor의 나머지도 곧바로 요청한다. 저장 직전에는 숨긴 것도 한 번씩 다시 묻는다.
- **모두 다시 만들기**(`RebuildAll` — 콘솔 명령과 `--rebuild`). 다음에 훑기가 성공할 때 모든 component에 표시한다. 편집 중이거나 훑기가 실패해도 명령을 잃지 않는다. 지금 입력의 map이 이미 있는 component는 다시 만들지 못해도 낡은 것이 아니다. 저장 Warning에 넣지 않고 `TerrainGrassBuildSummary::notRebuilt`로 따로 센다. 명령은 하나라도 다시 만들지 못하면 실패로 끝난다.
- 편집 World의 Tick이 멈추는 Tryout 동안에는 남은 일이 있어도 프레임을 더 요구하지 않고, 배경 작업 표시를 거둔다(편집 World 서비스의 `suspended`). Tick이 다시 오면 이어 간다.
- 머티리얼에 없는 이름의 `grassTypeOverrides`는 이름마다 Warning 한 번이다. 지형의 머티리얼을 모두 읽었을 때만 판단한다.
- grass 출력이 없는 머티리얼은 GPU를 거치지 않는다. 있던 map과 종류 테이블을 지운다.

**저장(TND26).** grass map은 편집 데이터와 같은 bulk에 생성 키와 함께 저장한다(UE와 같다). 에디터는 레벨을 저장하기 전에 남은 map을 끝까지 만든다. 진행 작업(`ProgressPresentation::Blocking`)이라 진행 창에서 취소할 수 있다. 취소하면 견주지 않은 component를 모두 견준 뒤에 센다: 이미 맞는 map을 낡았다고 알리지 않는다. 취소하거나 오류가 난 component는 키가 낡은 채 저장되고, 그 수와 처음 몇 개의 자리를 담은 Warning 하나가 나온다. 저장하지 않은 머티리얼을 기다리는 component는 이 수에 넣지 않는다. 여러 레벨을 한꺼번에 저장할 때는 첫 저장이 모든 component를 만들고, 취소했으면 다음 프레임까지 다시 묻지 않는다. 한 component의 `NotReady`는 256번까지만 다시 시도하고, 숨긴 component는 기다리지 않는다. 둘 다 낡은 것으로 남아 Warning에 든다. 자동 저장은 map을 만들지 않고 있는 대로 저장한다. 레벨을 다시 열었을 때 키가 같으면 GPU를 거치지 않는다.

**쿠킹(TN11e1).** `TerrainComponentDataCooker`가 그래픽 backend가 있는 profile에서만 한다. GPU가 필요 없다.

1. component의 grass 머티리얼을 읽는다. grass 출력이 없으면 아무것도 적지 않는다.
2. 생성 키를 다시 구해 저장된 키와 견준다. 다르거나 map이 없으면 `NotReady`와 Error다: `Grass map of the terrain component at section ({X}, {Y}) is out of date; open the level and save it again, or run --run=terrain-grass`. 레벨 쿠킹은 첫 실패에서 멈추므로 레벨마다 한 줄이다.
3. 비지 않은 map을 `TerrainGrassMapFormat::TryPack`으로 눌러 `TerrainCookedComponentData`(판 2)에 더한다. 높이는 9.7.4절의 예측과 압축, 나머지 평면은 압축만이다. 읽을 때 풀어 `SetGrassMap`으로 넣는다.

머티리얼은 에셋이므로 쿠커가 의존 열기로 연다. 열 수 없는 호스트(null)에서 머티리얼이 정해져 있으면 `NotReady`다(충돌 쿠커와 같다). 같은 머티리얼을 쓰는 component마다 다시 읽지 않게, 쿠커는 (머티리얼 id, 지문 닫힘)마다 읽은 결과를 몇 개 기억한다. 행의 너겟 키에는 머티리얼 id와 그 지문 닫힘(머티리얼, instance, 함수, aggregate를 따라간 id와 지문)을 넣는다. 머티리얼은 레벨의 의존이라 그 레벨의 쿠킹 키는 이미 따라간다. 스트리밍 레벨에 굽는 안쪽 레벨의 의존은 바깥 레벨의 키가 따르지 않으므로, 안쪽 레벨의 지형이 쓸 수 있는 머티리얼의 지문 닫힘을 `WriteEmbeddedLevelKey`가 바깥 키에 넣는다. 머티리얼 해시의 판과 생성 키의 판도 레벨의 키에 든다: 판을 올리면 이미 쿠킹한 레벨도 다시 본다.

**메시까지 쿠킹하기.** `TerrainGrassType`의 메시와 머티리얼은 Soft 참조라 기본 설정에서는 쿠킹 대상이 아니다. 그대로 두면 쿠킹한 게임에 풀이 나오지 않는다. `TerrainGrassTypeCookProcessor`(`TerrainTools/Cook`)가 그래픽 backend가 있는 profile에서 그 간선을 따라간다(`CookDependencyRule::Follow`). 서버 profile은 따라가지 않는다.

**명령 `terrain-grass`(TN11e2).** `RocksStrata <프로젝트> --run=terrain-grass --level=</Game/...> [--rebuild]`. 레벨 하나를 열어 낡은 map을 만들고, 새로 만든 map이나 여는 동안 맞춘 것(충돌, 남은 병합)이 있을 때만 저장한다. 공유 머티리얼을 고치면 열지 않은 레벨까지 모두 낡으므로 쿠킹 앞에 돌린다. `--rebuild`는 낡지 않은 map도 다시 만든다. 품은 레벨의 지형은 그 레벨의 이름으로 부른다.

- 종료 코드는 0 성공(할 일이 없던 것 포함), 1 실패, 2 사용법 오류다.
- 하나라도 만들지 못하면 만든 것은 저장하고, 못 만든 component를 표준 오류에 16줄까지 까닭과 함께 쓰고 1로 끝난다. 까닭은 숨김, 머티리얼을 읽을 수 없거나 저장하지 않음, 그리기 실패(로그), 아직 그리지 못함이다. 레벨을 저장하는 동안 마저 만든 것은 만든 수에 든다.
- 읽기 전용 레벨은 열기만 하고 1로 끝난다.
- 장면을 그리는 명령이다([RocksStrata 55.3.1절](../RocksStrata/55-ShellCommandlets.ko.md)). 그래픽 장치를 열 수 없으면 레벨을 열지 않고 1로 끝난다. 엔진 셰이더를 처음 컴파일하는 기계에서는 시작이 오래 걸린다.

**그리는 쪽(TN11d2).** `TerrainSceneGrassRenderer`(`TerrainEditor/Grass/`)가 `TerrainGrassMapRenderer`를 렌더 장면(`World::GetRenderTerrainScene`)의 grass map 요청으로 구현한다. 모듈이 하나를 갖고 모든 편집 World에 쓴다.

- `IsAvailable`: 장면 렌더 서비스가 있고 World가 렌더 연결에 붙어 있다.
- `Begin`: component가 렌더 장면에 있으면 `RequestGrassMap`을 부르고 번호를 준다. component가 다시 보내기를 기다리는 중이거나 장면이 저장된 머티리얼을 아직 다 받지 않았으면(`ShellSceneContent` — RocksStrata 55.3.1절) 번호를 주고 결과를 `NotReady`로 둔다. 그대로 그리면 옛 값으로 그린 map이 새 키를 갖는다. 그 밖에 장면에 없으면(숨김, heightmap 없음, 보내기 실패) `NotFound`다.
- `Wait`: World의 미룬 변경을 처리하고 장면을 한 걸음 진행한다(`ShellSceneRendering::Advance`). 결과가 나오지 않고 돌아올 수 있다: 셰이더를 컴파일하는 동안에도 사람이 취소할 수 있어야 한다.
- `Take`: World마다 따로 꺼낸다. 여러 World의 builder가 렌더러 하나를 함께 쓴다.
- `LoadingCount`: 장면이 아직 읽거나 컴파일하는 것(셰이더, 텍스처, 메시, 저장된 새 내용)의 수다. 0이 아닐 때의 `NotReady`는 다시 시도한 수에 넣지 않는다. 지형 머티리얼 하나의 컴파일이 256번보다 오래 걸린다.
- 저장과 명령의 완성(`Finish`)은 장치를 잃었거나, 읽는 것이 없는데도 결과가 1024번 이어서 오지 않으면 Error를 남기고 그만둔다. 읽는 것이 있어도 그 수가 10분 동안 바뀌지 않으면 마찬가지다. 저장은 그대로 끝나고 남은 map은 낡은 것으로 센다. 이어지는 저장은 다음 Tick까지 다시 기다리지 않는다. UE(`FLandscapeGrassMapsBuilder::BuildGrassMapsNowForComponents`)는 바뀐 것 없이 30초가 지나면 그만둔다. UE는 그 안에서 셰이더를 강제로 컴파일해 끝내지만 Rocks는 다른 스레드의 컴파일을 기다리므로 더 길게 둔다.
- `IsPostponed`: 저장된 새 내용이 에디터의 다음 프레임에 전해진다(`Outdated`). `Finish`는 장면을 한 번 진행한 뒤에도 이러면 기다리지 않고 Warning을 남긴다. 그 map은 다음 Tick이 만든다.
- `Finish`는 돌 때마다 입력이 바뀌었는지 다시 본다. 장면을 진행하는 동안 머티리얼이나 지형이 바뀌면 새 입력으로 다시 만든다.
- 저장하지 않은 텍스처 편집은 가리지 않는다. 텍스처의 내용은 생성 키에 들어가지 않으므로 그동안 만든 map은 화면에 보이는 텍스처의 값이고, 텍스처를 되돌려도 다시 만들지 않는다. 모두 다시 만들기(`RebuildAll`)로 맞춘다.
- 저장하지 않은 편집은 요청하지 않는다(TND32). 화면이 저장하지 않은 편집본을 보이는 동안(RocksStrata 50장)에는 그 머티리얼의 component가 이미 기다리는 상태다.

**우선 모드.** 지형 편집 모드에 있는 동안 `TerrainGrassSystem::SetPrioritized(true)`다. 모드를 나가거나 World가 바뀌면 끈다. UE에는 켜는 함수(`ULandscapeSubsystem::PrioritizeGrassCreation`)만 있고 엔진 안에 부르는 곳이 없다. 모드가 켜는 것은 Rocks가 정한 것이다: 칠한 자리의 grass가 빨리 따라온다.

- **dirty와 undo.** map은 다른 데이터에서 계산한 값이라 undo 기록에 들지 않는다. undo가 높이나 weight를 되돌리면 키가 달라져 다시 만든다. map이 새로 생겨도 레벨을 dirty로 만들지 않는다(높이나 weight를 고친 편집이 이미 dirty로 만들었다). 머티리얼만 바뀐 레벨은 dirty가 아니므로 새 map이 저장되지 않은 채 남는다. `TerrainGrassBuilder`는 map을 넣거나 지운 때의 패키지 저장 수(`TransactionHistory::FindPackageState`)를 적어 두고, 그 뒤 저장하지 않은 map을 낡은 것과 함께 센다(TND34). "Build Grass Maps"와 `terrain-grass`가 그 레벨을 dirty로 만든다.
- **빼는 속성을 두지 않는다**(TND31). UE의 `bStripGrassWhenCookedServer`, `bStripGrassWhenCookedClient`에 대응하는 필드가 없다. 그래픽 backend가 없는 서버는 grass를 읽는 곳이 없어 늘 빼고, 화면이 있는 대상에서 빼는 것은 grass를 없애는 것과 같아 `SetGrassEnabled`나 머티리얼이 할 일이다.
- 런타임 생성(UE `UseRuntimeGeneration`)은 두지 않는다(TND27). 쿠킹한 게임에서 높이가 바뀌는 기능이 없다. 게임이 지형을 고치는 기능이 생기면 그 단계가 더한다.

#### 6.8.3 배치 계산

`TerrainGrassPlacement`(`Terrain/Grass/TerrainGrassPlacement.h`)는 순수 함수다. 입력은 grass map, variety 값(`TerrainGrassRules`), 하위 구역, seed, 제외 상자다. World도 에셋도 만지지 않는다. 출력은 `InstancedStaticMeshInstances`다(43.12절 — 워커에서 만들고 게임 스레드가 통째로 옮긴다).

0. 메시가 비었거나 밀도 ≤ 0이거나 `endCullDistance` ≤ 0인 variety는 건너뛴다(UE `:3006–3007`). 끝 거리 0을 넘기면 인스턴스 컴포넌트에서는 "자르지 않음"이 되므로 여기서 거른다.
1. 한 변 수 N = ceil(√|Ex · Ey · density ÷ 10⁶|). E는 component 크기 × scale이다. 밀도는 배율을 곱한 값이다.
2. 하위 구역 한 변 S = clamp(ceil(N ÷ √max(1024, 최대 수)), 1, 16). 구역마다 N ÷ S다. S가 16이어도 구역의 수가 최대 수를 넘으면 밀도를 최대 수에 맞게 낮추고 `TerrainGrassLayout::densityReduced`를 켠다(UE는 상한을 넘겨 만든다). TN11c가 Warning을 낸다.
3. 격자: 칸 중심에서 ±`clamp(jitter, 0, 0.99)` × 칸 ÷ 2만큼 흔든다. 아니면 Halton(2, 3)이다. 시작 번호는 type마다 1에서 시작해, 앞의 건너뛰지 않은 Halton variety마다 (구역당 수 × S²)만큼, 같은 variety의 앞 구역마다 구역당 수만큼 나아간다. 거리 밖이라 만들지 않은 구역도 센다: 배치가 카메라가 온 길에 따라 달라지지 않는다.
4. weight는 bilinear로 읽는다. weight > 최소, weight ≤ 최대, weight ≥ 난수이고 제외 상자 밖이면 둔다.
5. 높이는 지형 삼각형의 무게중심 보간이다. 대각선은 (0, 0)–(1, 1)이고 충돌·렌더와 같다. 놓을 점이 정수 좌표나 끝 변에 있어도 그 점이 닿은 칸의 삼각형을 쓴다(UE는 이때 법선이 위쪽이 된다). 평지에 맞춘 메시는 UE처럼 위 축 둘레로 180° 돌아 있다.
6. scale, 회전, 법선 맞춤을 준다. scale 난수는 최소와 최대 사이의 자리다. `weightAttenuatesMaxScale`이면 그 난수에 clamp((weight − A) ÷ (1 − A), 0, 1)을 곱한다. A는 `maxScaleWeightAttenuation`이고 1 이상이면 0을 곱한다: weight가 A 이하인 곳은 최소 scale이다. 격자는 이웃 격자 점에서 매끈한 법선을 구하고, `alignToTriangleNormals`나 Halton이면 삼각형 법선이다.
7. 인스턴스 변환은 component 기준 상대 값이고 grass 컴포넌트의 scale은 1이다.
8. **공간 순서로 낸다.** 구역 상자를 16 bit 격자로 나눈 Morton 순서이고, 같은 칸이면 만든 순서다. 렌더러의 chunk(연속 64개)가 좁은 상자를 갖는다(렌더러 55.3절 — UE는 여기서 cluster tree를 만든다, `LandscapeGrass.cpp:2562`).
9. 작업이 이어서 `InstancedStaticMeshInstances::Prepare`를 부른다(43.12절). 메시 bounds와 seed는 배치가 모르는 값이다.

**난수는 후보마다 일곱 개를 늘 뽑는다**(버린 후보도). UE는 남긴 것만 뽑으므로, 한 곳을 칠하면 그 뒤의 모든 풀이 바뀐다. Rocks에서는 칠하거나 variety의 값을 바꿔도 남아 있는 다른 풀이 그대로다.

seed는 이름 키, grass type 에셋의 id, component 자리, 구역, variety 번호의 CRC32다(`TerrainGrassSeed`). UE는 type의 이름을 쓰지만 에셋의 이름을 바꿨다고 풀이 바뀌지 않게 id를 쓴다. 난수는 Core `RandomStream`이다. 식은 UE와 같지만 난수 값은 같지 않다. XY scale이 음수면 UE는 Halton 점의 원점을 반대쪽 끝에 두고 Rocks는 그대로 둔다(분포는 같다). 같은 입력은 스레드 수와 순서에 관계없이 같은 결과다. 플랫폼이 다르면 부동소수점의 끝자리는 다를 수 있다. grass 컴포넌트의 `instancingRandomSeed`도 이 seed다(0이면 1 — UE `:3182`). 그래야 `PerInstanceRandom`이 에디터와 게임에서 같다.

구멍(9.3절 구멍 weight)인 칸에는 놓지 않는다. UE는 놓는다: 구멍 위에 풀이 떠 보인다. 머티리얼에서 weight를 빼는 것을 사람이 기억하지 않아도 되게 한다(TND28). 구멍 칸은 충돌과 같은 규칙이다: 칸 왼쪽 위 정점의 구멍 weight > 170(4.1절). map의 구멍 칸 평면으로 보고, 놓을 점이 든 칸이 구멍이면 버린다. weight 평면은 건드리지 않는다. 정점 weight를 0으로 누르면 bilinear 때문에 구멍 밖 이웃 칸까지 성겨진다.

#### 6.8.4 수명(`TerrainGrassSystem`)

`TerrainWorldSubsystem`이 하나를 갖고 Tick마다 돌린다. 렌더가 없는 World는 만들지 않고 바뀐 component도 적어 두지 않는다. 렌더가 (다시) 붙으면 색인 전체를 한 번 읽는다.

**카메라.** 지난 프레임에 그린 view의 위치를 쓴다(UE `ViewLocationsRenderedLastFrame`). Rocks World에는 이 값이 없으므로 `World::ViewLocations()`를 더한다. `RenderSceneSubsystem`이 프레임을 만들 때 채운다(반사 capture와 썸네일 view는 넣지 않는다). 게임과 에디터 viewport가 같은 길이다. view가 없으면 아무것도 만들거나 버리지 않는다.

**에디터.** 편집 World도 `UpdateEditorFrame`에서 subsystem을 Tick한다(`WorldSubsystem::TickInEditor()`, EngineRuntime 16.9절). `TerrainWorldSubsystem`이 켠다. 놓을 것이나 도는 작업이 남았으면 `WantsEditorFrame()`이 참이라 화면이 가만히 있어도 다 놓일 때까지 프레임이 돈다. 편집 World도 작업 스레드를 갖는다(셸이 만든다 — [RocksStrata 24장](../RocksStrata/24-LevelOutliner.ko.md) 세부 15).

**항목.** 구역의 묶음 하나는 (component, grass 이름, variety 번호)다. 종류를 읽는 동안에는 있던 것을 둔다. 종류를 읽지 못하면 지우고, `terrain.grass.flush`까지 다시 읽지 않는다. Halton 배치의 시작 번호는 같은 종류 안의 앞 Halton variety 후보 수를 더한 값이다.

**Tick 한 번.**
1. component마다 가장 먼 끝 거리로 먼저 거른다. 놓은 것도 도는 작업도 없는 component의 상자가 유지 거리 밖이면 구역을 보지 않는다. 그 뒤 component → 이름 → variety → 구역 순서로 본다.
2. 필요 거리 = 끝 거리 × `cull_distance_scale`. 구역 상자까지 거리가 필요 거리 × `guard_band_multiplier` 안이면 만들고, `guard_band_discard_multiplier` 안이면 유지한다.
3. 만들 것은 빈 구역부터 가까운 순으로 프레임당 `max_create_per_frame`개, 동시에 `max_async_tasks`개다. `TerrainGrassSystem::SetPrioritized(true)`인 동안에는 4배다(UE `SetGrassCreationPrioritized`). 에디터의 지형 모드가 켠다(6.8.2절 "우선 모드"). 작업 스레드가 없는 World는 그 자리에서 계산하고(그때는 다시 놓는 것도 `max_create_per_frame`에 센다), 대기열이 찼으면 다음 Tick에 다시 넣는다. 구역 하나에 도는 작업은 늘 하나다. 작업이 도는 동안 입력이 또 바뀌어도 새로 만들지 않는다.
4. 작업이 끝나면 게임 스레드가 프레임당 하나씩(우선할 때는 넷) 받아 컴포넌트에 넣는다. 받을 때 구역이 이미 없어졌거나 구역 수가 달라졌으면 결과를 버린다. 그사이 입력만 바뀌었으면 결과를 넣고 새 입력으로 다시 놓는다. 넣는 결과는 화면에 있던 것보다 늘 새것이다. 버리면 입력이 프레임마다 바뀌는 동안(움직이는 제외 상자, 칠하기) 화면이 멈춘다.
5. 유지 거리 밖에 `min_time_to_keep`초와 `min_frames_to_keep` 프레임이 모두 지난 것을 프레임당 하나씩 지운다.

**다시 만들기.** 제외 상자, grass map(높이, weight, 구멍), type 상태 해시, `density_scale`, `max_instances_per_component`, 지형 scale이 바뀌면 그 항목만 다시 계산한다. `cull_distance_scale`만 바뀌면 배치는 그대로이고 거리 값만 고친다. 새 결과를 넣을 때까지 앞의 인스턴스를 그대로 둔다. 구역 수 S가 달라지면 앞뒤 구역이 하나씩 짝지어지지 않는다. 그때는 (component, 이름, variety) 단위로 바꾼다: 필요 거리 안의 새 구역이 모두 준비된 프레임에 앞의 구역을 한꺼번에 지운다. component 크기가 바뀌면(resize) component가 새것이므로 새로 만든다.

**장치 상한.** `max_instances_per_component`는 `RenderSceneSubsystem::MaxSceneInstances()` ÷ 4를 넘지 않게 자른다(`TerrainGrassConsoleValues::LimitedTo`). 장치 한도에서 나온 값이다. 작은 장치(5,461행)에서도 구역이 잘게 나뉘어 들어간다. 렌더러 설정으로 상한을 더 낮춘 프로젝트는 이 콘솔 값도 함께 낮춘다. 컴포넌트를 새로 만들지 않고 `SetInstances`로 바꾸므로 깜빡임이 없다.

**컴포넌트.** `GrassInstancedStaticMeshComponent`(ISM 상속, `Terrain` 모듈)다. 지형 Actor(`Terrain`과 region)마다 하나인 `TerrainGrassActor`가 갖는다. 이 Actor는 같은 Level에 만든 임시 Actor다(`SpawnParams::transient`, EngineRuntime 17.3절): 저장하지 않고, 저장 목록과 Outliner(`IsListedInOutliner()` 거짓)에 나오지 않으며, 게임에서 숨기기와 holdout은 지형 Actor를 따른다. region이 내려가면 함께 없어진다. root는 지형의 위치와 회전이고 scale은 1이다. 지형 root가 Movable이면 grass의 root와 컴포넌트도 Movable이라 게임 중에 지형을 따라간다. 아니면 Static이다. 이동성이 바뀌면 grass Actor를 다시 만든다. UE는 컴포넌트를 proxy에 바로 붙인다. Rocks에서 그러면 지형 Actor의 삭제 undo, Inspector의 컴포넌트 트리, 저장에 grass가 섞인다. 충돌과 내비게이션이 없다. 고르지 못한다(`SetSelectable(false)` — UE `bSelectable`). picking이 grass를 지나쳐 뒤의 지형을 고른다. 인스턴스 0개인 결과는 컴포넌트를 만들지 않고 "비었음"으로 기억한다.

**제외 상자.** `TerrainWorldSubsystem::Grass()`의 `SetExclusionBox(owner, box)`, `RemoveExclusionBox(owner)`, `ClearExclusionBoxes()`. 소유자마다 하나이고, 소유자가 사라지면 상자도 사라진다. 상자는 world 축이고 판정도 인스턴스의 world 위치로 한다(회전한 지형도 같다). 상자가 닿는 구역만 다시 만든다. 작업 스레드가 있으면 프레임당 생성 수 상한을 받지 않는다. 상자가 닿은 구역은 지형이 움직여도 다시 만든다.

**끄기.** `Terrain::SetGrassEnabled(false)`와 `terrain.grass.enable 0`은 있는 것을 모두 지우고 돌고 있는 작업의 결과를 버린다.

**편집 중인 종류(TND33).** 저장하지 않은 값이 바로 보인다. World가 종류를 읽을 때 `TerrainGrassTypeSource`에 먼저 묻고, 열려 있지 않으면 저장된 에셋을 싣는다. 에디터는 `TerrainEditorGrassTypes`(열린 패키지의 대표 에셋을 답한다. World의 프레임 안에서 불리므로 패키지 집합의 `ObjectAccessScope`를 연다)를 `TerrainGrassSystem::SetTypeSource`로 단다. 편집 World 서비스가 패키지 바뀜 통지마다 `TypesChanged(ids)`를 부르고(빈 목록은 "모름"이라 모두), 시스템은 다음 Tick에 그 종류만 다시 읽는다. 통지받은 종류가 닫혀 있으면 저장된 에셋을 다시 싣고(저장하지 않고 닫기, 다시 읽기, 삭제), 다 읽을 때까지 앞의 값을 둔다. 읽은 값이 앞과 같으면 다시 놓지 않는다. 지운 종류는 읽지 못하므로 grass도 없어진다. `terrain.grass.flush` 뒤에도 열린 값이 남는다.

**CVar.** 6.6절 목록에 `terrain.grass.map.max_rendering`(3 — TN11d1)을 더한다. 명령 `terrain.grass.flush`는 모든 World의 grass를 지우고 다시 만든다. 명령 `terrain.grass.map.rebuild`(TN11e2, 에디터 데이터 빌드)는 열린 레벨의 grass map을 낡지 않은 것까지 모두 다시 만든다: 텍스처처럼 생성 키가 따르지 않는 것을 고쳤을 때 쓴다. 실패한 component도 다시 한다.

#### 6.8.5 에디터

- Content Browser의 Terrain 묶음에 "Terrain Grass Type". 편집은 공용 에셋 상세 창이다.
- 지형 Inspector의 Grass 묶음: Grass Type Overrides.
- Build 메뉴의 "Terrain" 묶음에 "Build Grass Maps"(UE `LevelEditorToolBar.cpp:785`의 "Landscape" 묶음과 "Build Landscape"의 자리). 남은 병합을 끝내고, 낡은 map을 진행 창과 함께 끝까지 만들고, 저장하지 않은 새 map이 있으면 레벨을 dirty로 만든다. 툴팁이 낡은 map의 수를 보인다.
  - 끄는 경우와 툴팁: 열린 레벨 없음, Tryout 중, 읽기 전용 레벨, 그릴 수 없음(레벨을 viewport에 보여야 한다), 저장하지 않았거나 읽을 수 없는 머티리얼만 남음, 낡은 map 없음. 아직 견주지 않은 component가 있으면 낡은 수를 몰라도 켜 두고, 툴팁에는 수를 쓰지 않는다.
  - 끝까지 만들지 못했고 취소한 것도 아니면, component마다 까닭을 로그에 Warning으로 남기고(16개까지) "Show Log" 링크가 있는 알림을 띄운다.
- 상태는 지형 패널이 아니라 진행 표시로만 보인다: `Building grass maps ({Remaining} left)`. 상태 표시줄의 배경 작업이고 취소할 수 없다. 짧은 일은 상태 표시줄의 지연(3초) 때문에 보이지 않는다.

#### 6.8.6 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| TN11a | `TerrainGrassType`, 노드 필드와 그 교환, 재정의, 검사 문구 | — |
| TN11b | `TerrainGrassMap` 형식과 저장, 생성 키, 배치 계산(2026-12-25 구현, 미빌드) | TN11a, CM6a4a(`InstancedStaticMeshInstances`) |
| TN11c | 수명, 컴포넌트, 제외 상자, CVar, `World::ViewLocations`(2026-12-25 구현, 미빌드). c1은 World 기반(편집 World의 Tick, 임시 Actor, `ViewLocations`), c2–c4는 종류 읽기, 배치와 교체, 시험이다. 장치 상한과 picking 제외는 2026-12-26에 넣었다. 우선 모드 연결은 TN11d2다 | TN11b |
| TN11e1 | 머티리얼 해시와 이름 읽기, 종류 테이블 저장, 쿠킹, `TerrainGrassTypeCookProcessor` | TN11c, TN12a2 |
| TN11d1 | `TerrainGrassBuilder`(그리기 요청은 interface 뒤에 둔다): 견주기, 가까운 순서, 멈춤, 다시 시도, 저장 전 완성 | TN11e1 |
| TN11e2 | `terrain-grass` 명령, 에디터 화면(6.8.5절)(2026-12-25 구현, 미빌드) | TN11d1 |
| TN11d2 | TNR10 연결(`TerrainSceneGrassRenderer`, `ShellSceneRendering::Advance`), 창 없는 명령의 장면(RocksStrata 55.3.1절), 우선 모드 연결, "nothing reads" Warning 지우기(2026-12-26 구현, 미빌드) | TN11d1, TNR10, `render-fu13` |

TN11f는 `ULandscapeGrassType` 교환이다(2026-12-25 구현, 미빌드): UE 추출과 Rocks 임포터이고 선행은 TN11a다. 설계는 [UnrealExchange 24장](../UnrealExchange/24-GrassType.ko.md)이다.

TN11d2 앞의 단계는 렌더러를 기다리지 않는다. 시험은 손으로 만든 grass map을 쓴다. 화면에 나오는 것은 RSI2 뒤다.

#### 6.8.7 시험

1. 배치: UE 식의 참조 계산과 개수·위치 규칙 대조(격자, Halton, 하위 구역 나눔), 같은 입력 두 번과 여러 스레드에서 돌린 결과의 일치, 칠한 뒤 남은 풀이 그대로임, 이웃 구역 사이 겹침과 틈 없음, 기울어진 면에서 높이와 법선, 구멍 칸과 제외 상자(회전한 지형 포함) 안 0개, 구멍 이웃 칸의 수가 구멍이 없을 때와 같음, weight 범위 경계, 끝 거리 0인 variety 0개, Halton 결과가 만든 순서와 카메라 길에 무관함, 연속 64개의 상자가 구역의 1/8보다 작음(4096개 이상).
2. map: 형식 왕복, 잘린 byte 거부, 0 평면 제거, 세 상태 구별. 키가 높이, 법선, weight, 머티리얼 해시마다 바뀌고 모두 0인 layer에는 바뀌지 않음. 자리는 키가 아니라 자리의 해시만 바꿈. 머티리얼 해시가 파라미터 값, 부모, 루트 속성, 함수 그래프, 덮은 layer마다 바뀌고 노드 배치에는 바뀌지 않음.
3. 수명: 다가가면 생기고 멀어져도 시간과 프레임이 지날 때까지 남음, 프레임당 상한, 늦게 온 결과 버리기, S가 바뀔 때 겹침과 빈틈이 없는 교체, 거리 배율만 바뀌면 배치 작업 0개, region 내림, 끄기, 다시 만드는 동안 앞 것이 남음, view가 없으면 그대로. 시간은 시험이 준다. 연 종류의 저장하지 않은 값이 보이고, 닫으면 저장된 값으로 돌아감. 저장한 뒤 닫은 종류는 저장한 값이고, 지운 종류의 grass는 없어짐.
4. 에디터: 편집 → 새 map → 인스턴스, stroke 중 멈춤, 저장 전 완성과 취소, 다시 열면 GPU 요청 0개, undo, 요청과 그리기 사이의 편집(옛 값이 새 키로 저장되지 않음), 자동 저장, 그리는 사이에 내려간 region, 숨긴 Actor마다 한 번 묻기, 병합이 남은 지형은 남은 일이 아님, 머티리얼만 바뀐 레벨의 dirty, 메뉴의 켜짐과 툴팁, 끄는 까닭마다의 툴팁, 배경 작업의 시작과 끝, Tryout 동안의 멈춤, 취소한 뒤의 수, 편집 중에 온 다시 만들기, 명령의 인자·저장·할 일 없음·일부 실패·머티리얼 대기·읽기 전용.
5. 쿠킹: 낡은 키와 없는 map의 Error, grass 출력이 없는 머티리얼, 서버 profile, 누른 map의 왕복과 손상된 byte, 증분 재쿠킹(함수 하나만 고친 때 포함), 쿠킹한 게임의 map이 에디터와 같음, 품은 레벨의 옮긴 지형, 종류 에셋과 메시가 대상에 듦(서버는 메시가 빠짐).
6. 화면: 산맥 장면의 풀 layer에 풀을, 자갈 layer에 돌을 놓은 그림. 거리 fade, 그림자, 구멍 둘레를 직접 본다.
   - `TestContentTerrain/Sources/Terrain/check_grass_level.sh`가 레벨을 저장하고(`M_TerrainMountainGrass`), `terrain-grass`로 grass map을 만들고, 쿠킹해 세 시점을 풀이 있는 채로와 `terrain.grass.enable=false`로 찍는다. 돌과 땅 사이를 메우는 contact shadow가 Deferred에만 있으므로 Deferred로 찍는다. 저장, 명령, 쿠킹, 쿠킹한 게임까지 사용자가 밟는 길 그대로다.
   - 지면 시점의 두 그림이 거의 같으면 풀이 나오지 않은 것이다. 스크립트 머리에 적은 `compare_views.py` 명령이 그때 실패한다. 모양은 사람이 볼 그림을 남긴다. 처음 본 그림에서 지면 시점의 평균 차이는 9.7이고 한도는 2다.
   - 해의 그림자는 첫 cascade가 발밑 30 m쯤을 덮게 둔다(`ShowcaseSunShadow`). 그림자 거리 5 km를 기본 배분으로 나누면 텍셀이 10 cm를 넘는다. 그러면 돌의 그림자가 사라져 돌이 떠 보인다.
   - grass 출력이 있는 머티리얼을 쓰는 레벨은 grass map이 없으면 쿠킹되지 않는다. 그래서 다른 장면이 쓰는 `M_TerrainMountain`은 그대로 두고 따로 만든다.
   - 풀과 돌은 `make_terrain.py`가 만든 메시다. 사라지는 거리에서 `PerInstanceFadeAmount`만큼 뿌리 쪽으로 줄어드므로 불투명 머티리얼로 사라진다.

#### 6.8.8 미리 심기(`TerrainGrassHold`, 개정 314 — TN11g1·TN11g2 구현, 빌드와 화면 확인 전)

카메라가 순간에 다른 곳으로 옮겨 가는 컷 전에, 그 자리의 풀을 심어 두는 핸들이다. 풀은 지난 프레임에 그린 카메라 둘레에만 프레임당 한 구역씩 심으므로(6.8.4절), 컷 직후에는 땅이 드러난다. 실제 예: 항모 데모의 꽃밭 컷은 처음 0.2초쯤 땅이 갈색이고 0.8초쯤 뒤에 다 찬다(30 fps, 화면으로 확인).

UE는 `ULandscapeSubsystem::RegenerateGrass(…, InOptionalCameraLocations)`로 다음 위치를 넘긴다(`LandscapeSubsystem.cpp:613`). 부른 때 한 번만 도는 함수라, 동기가 아니면 다 찰 때까지 되풀이해 불러야 하고 다 찼는지 묻는 길이 없다. Rocks는 쥐는 동안 이어지는 핸들로 한다(TND74). 모양과 상태 이름은 머티리얼 미리 쥐기(MaterialHold, 브랜치 `feature/material-hold`)의 `RenderMaterialHold`와 맞춘다. 뜻을 견준 것은 아래 "MaterialHold와 함께"다.

```cpp
// 컷 몇 초 전
auto held = terrains->Grass().HoldAround(nextCamera);
if (!held) { return held.Error(); }
flowers_ = Move(held.Value());

// 컷 직전(선택): 아직이면 컷을 미룬다. 미루는 데는 게임이 상한을 둔다.
if (!flowers_.IsSettled() && waited < MaxWait) { return; }

// 컷 뒤, 새 자리에서 한 프레임 이상 그린 다음
flowers_.Reset();
```

**핸들.** `Result<TerrainGrassHold> TerrainGrassSystem::HoldAround(const Vec3d& viewLocation)`. 이동만 되고, 사라지거나 `Reset`하면 놓는다. 함수는 `IsValid`, `State`, `IsSettled`, `Error`, `Reset`이다. 위치 하나에 핸들 하나이고 여럿을 함께 쥘 수 있다. 움직이는 카메라면 길의 몇 자리를 쥔다. 오류: 유한하지 않은 위치 `InvalidArgument`, World에 붙기 전이나 끝난 뒤 `NotReady`, 할당 실패. 게임 스레드 전용이다. 핸들은 시스템의 목록을 약하게 가리키고, 목록에서 지워도 밀리지 않는 고유 번호를 갖는다. `NoRenderer`는 Tick이 돈 적 없는 World(서버)에서도 바로 나온다.

| 상태 | 뜻 |
|---|---|
| `Empty` | 쥔 것이 없다. World가 끝난 핸들도 이것이다 |
| `NoRenderer` | 그리지 않는 World다(서버). 기다림이 아니다. 렌더 연결이 붙으면 `Loading`이 된다 |
| `Loading` | 심거나 메시를 준비하는 중이다. 쥔 뒤 첫 Tick까지도 이것이다 |
| `Ready` | 마지막 Tick에 본 대로면, 카메라를 그 자리로 옮긴 프레임에 풀이 보인다. 더 기다려도 나아질 것이 없다 |

`Failed`는 두지 않는다. 구역 하나나 종류 하나의 실패가 나머지를 막지 않으므로, 할 수 있는 것을 다 하면 `Ready`이고 빠진 것은 `Error()`가 알린다. `IsSettled()`는 `Loading`이 아니라는 뜻이고 기다리는 쪽은 이것을 본다.

**심기.** 쥔 자리는 카메라의 목록(`TerrainGrassFrame::views`)에 섞지 않고 따로 둔다(`holdViews`). 거리도 따로 잰다. 위치는 world 값이고 Tick마다 지형 공간으로 바꾸므로 지형이 움직여도 맞다.
- 만드는 거리와 유지 거리의 규칙은 카메라와 같다. 둘 가운데 하나라도 필요하면 만들고 유지한다. 쥔 동안에는 지우지 않고, 놓은 때부터 `min_time_to_keep`과 `min_frames_to_keep`을 센다. 놓기 전에 새 자리를 한 프레임 그리면 끊기지 않는다.
- **몫을 따로 준다(TND75).** 카메라 몫을 먼저 쥔 것이 없을 때와 똑같이 돈다: 빈 구역 먼저, 그 안에서 카메라까지의 거리순, 프레임당 `max_create_per_frame`개 시작, 동시에 `max_async_tasks`개, 결과는 하나씩. 그다음 쥔 몫을 같은 상한으로 따로 돈다: 쥔 자리가 필요한 **모든** 구역 가운데 아직 시작하지 않은 것을 빈 구역부터 쥔 자리까지의 거리순으로 한다. 카메라도 필요한 구역이라고 빼지 않는다. 빼면 카메라 쪽 줄의 맨 뒤에서 차례가 오지 않을 수 있다. 한쪽이 상한에 닿아도 다른 쪽은 돈다. 핸들이 여럿이어도 쥔 몫은 하나다.
- **빈 구역이 먼저다.** 앞의 풀이 보이는 구역을 다시 놓는 것은 빈 구역을 모두 시작한 뒤다. 거리만 보면, 매 프레임 움직이는 제외 상자가 닿은 가까운 구역들이 동시 작업 수를 다 차지해 먼 빈 구역의 차례가 오지 않는다. 빈 구역은 놓으면 줄어들므로 다시 놓기의 차례는 온다.
- 작업은 시작한 몫을 끝까지 갖는다(`TerrainGrassJob`에 적는다). 그 사이에 필요한 쪽이 바뀌거나 구역이 없어져도 동시 수와 받기를 그 몫에 센다.
- 한 줄에 세우는 방법은 쓰지 않는다. 쥔 자리의 가까운 구역이 먼저라 빠르게 움직이는 카메라 앞에 빈 곳이 생긴다. 카메라가 보는 것을 늘 앞세우면 그 카메라가 움직이는 동안 쥔 자리가 굶는다. 대가로 쥔 동안에는 프레임마다 구역 하나를 더 넣는다(시험 11이 잰다).
- 아직 한 번도 그리지 않은 World에서도 쥔 자리는 심는다. 그때 지우지는 않는다.
- 쥔 것이 있으면 `tick_interval`을 무시하고 매 Tick 돈다. 답이 늦거나, 놓은 직후 오래된 것으로 보고 지우는 일을 막는다.
- 편집 World: `Loading`인 핸들이 있거나 핸들이 새로 생겼으면 `HasPendingWork()`가 참이다. 화면이 쉬는 동안에도 끝까지 간다.

**묶음 교체의 결함을 함께 고친다.** 구역 수나 종류가 바뀌면 새 구역을 숨긴 채 놓고 다 놓인 프레임에 바꾼다. 전에는 "다 놓였다"가 최신 제외 상자까지 맞아야 참이라, 상자가 매 프레임 움직이면 영영 바뀌지 않았다. 나눈 뒤 한 번이라도 놓았으면(`placedRevision != 0`) 다 놓인 것으로 본다. 그 뒤의 다시 놓기는 보통 때처럼 뒤따른다. 카메라가 있으면 카메라가 필요한 구역만 센다. 쥔 자리의 구역 때문에 지금 화면의 교체가 늦어지지 않는다. 그때 아직 놓이지 않은 쥔 구역은 보이는 채로 놓인다.

**판정(TND76).** 도는 Tick의 끝에서 핸들마다 본다. 쥔 위치에서 `endCullDistance` 안의 구역만 센다. 그 밖의 여유 띠(`guard_band_multiplier`)는 심되 기다리지 않는다. 구역은 아래를 모두 채우면 끝난 것이다.
1. 한 번이라도 놓았거나, 마지막 시도가 실패했다. 비었음도 놓은 것이다. 입력이 바뀌어 다시 놓는 중이면 앞의 것이 보이므로 기다리지 않는다.
2. 그 묶음이 앞 구역을 대신하려고 숨어 있지 않다. 숨어 있어도, 교체가 기다리는 구역이 모두 실패한 것뿐이면 그 오류로 끝난 것이다.
3. 컴포넌트가 있으면 렌더 장면이 그것을 남김없이 그리거나(`Drawn`이고 `lodsPending`이 아님), 올 것이 없다고 정했다(아래 "메시"). 장면에 들 컴포넌트가 아니면(`WantsRenderScenePrimitive`가 거짓 — 숨긴 지형) 묻지 않는다. 들어야 하는데 id가 없고 다시 만들기로 한 것도 아니면 만들지 못한 것이므로 `DependencyFailed`로 끝난다.

셀 것을 다 알 수 없으면 `Loading`이다: 그 지형이 쓰는 grass 종류를 읽는 중(거리를 모른다), 다시 읽을 component가 남음, 묶음을 아직 입력에 맞추지 않음(하다가 실패한 것은 아래 표). 다 아는데 셀 것이 없으면(풀이 없는 자리, 끈 풀) `Ready`다.

**오류.** 아래는 끝난 것으로 보고 `Error()`로 알린다. 구역마다 놓기의 마지막 오류(`error`)와 이번 Tick에 시작하지 못한 까닭(`startError`)을 따로 적는다. 할당 실패로 작업을 시작하지 못하면 그 Tick에 시도하지 못한 나머지 후보에도 같은 `startError`를 적는다. `startError`는 Tick마다 새로 정한다. 다시 시작할 수 있게 되면 차례를 기다리는 구역은 오류가 아니라 `Loading`이다. 놓기의 오류는 작업을 다시 시작해도 지우지 않는다. 되풀이해 실패하는 구역이 영영 `Loading`이 되기 때문이다. 유지 거리 밖으로 떠났다가 돌아온 빈 구역은 옛 오류를 버린다.

| 일 | `Error()` | 그 뒤 |
|---|---|---|
| 놓기, 작업 시작, 묶음이나 지형 frame 맞추기가 실패했다 | 그 오류 | `OutOfMemory`·`NotReady`·취소는 Tick마다 다시 한다. 그 밖에는 입력이 바뀔 때까지 두고, 성공하면 오류가 없어진다 |
| 종류를 읽지 못했다 | `DependencyFailed` | `terrain.grass.flush`나 종류가 바뀌었다는 통지까지 다시 읽지 않는다. 다시 읽는 동안은 `Loading`이다 |
| 메시나 머티리얼이 실패했다 | `DependencyFailed` | 고쳐 저장하면 다시 준비한다 |

스케줄러가 찬 것(`CapacityExceeded`)은 실패가 아니라 기다림이다. 창을 최소화해 프레임을 그리지 않는 동안에는 메시가 끝나지 않으므로 `Loading`으로 남는다. 그래서 미루는 쪽이 상한을 둔다.

**숨긴 지형.** 숨긴 지형에도 풀은 심는다. 게임에서는 grass Actor도 함께 숨어 렌더 장면에 들지 않으므로, 메시 에셋은 읽지만 GPU에는 올리지 않는다. 숨긴 지형은 놓기까지만 보고 메시(3)는 묻지 않는다. 물으면 숨긴 채로 두는 지형 때문에 영영 끝나지 않는다. 지형을 보이면 다음 Tick에 `Loading`으로 돌아가 메시를 마저 준비한다. 그러므로 **지형을 보인 뒤 Tick이 한 번 지난 다음부터** `IsSettled()`를 믿는다. 보인 프레임에 물으면 앞 Tick의 답이다. 이 말을 공개 주석과 예제에 적는다. `terrain.grass.flush`와 종류 편집도 같다.

**메시(TND77).** 풀 메시와 머티리얼은 그것을 쓰는 첫 컴포넌트가 생긴 뒤에 읽는다. 놓은 것만 보고 `Ready`라 하면 컷에서 비어 보인다. 렌더 장면이 컴포넌트를 그리는지는 지금 밖에서 물을 수 없으므로 `RenderSceneSubsystem`에 묻는 함수를 하나 더한다(Rendering과 합의).

```cpp
// WorldIntegration/Rendering/RenderPrimitiveReadiness.h
RenderPrimitiveReadiness RenderSceneSubsystem::PrimitiveReadiness(RenderPrimitiveId primitive) const noexcept;
```

컴포넌트의 id는 `MeshComponent::RenderPrimitiveSlot()`으로 만든다. null과 지운 id는 `NotInScene`이다.

| `state` | 뜻 |
|---|---|
| `NotInScene` | 숨었거나 아직 넣지 않았다 |
| `Waiting` | 메시, 머티리얼, 셰이더, 렌더러의 받아들임 가운데 하나를 기다린다 |
| `Drawn` | 지금 그릴 수 있다. 다시 시작하거나 바꾸는 중이어도 앞 모습이 보이면 이것이다 |
| `Unavailable` | 더 올 것이 없다. 메시가 없거나 비었으면 `error`가 `None`이고, 실패했으면 까닭이 있다 |

| 함께 주는 값 | 뜻 |
|---|---|
| `error` | 컴포넌트가 바라는 모습을 준비하지 못한 까닭. `Drawn`이어도 앞 모습으로 그리는 중이거나 LOD 목록이 모자라면 있다 |
| `usesDefaultMaterial` | 준비하지 못한 머티리얼 자리를 엔진 기본 머티리얼로 그린다. 원래 머티리얼이 없는 자리는 세지 않는다 |
| `lodsPending` | 인스턴스 묶음이 준비된 LOD만으로 그리고 있고 나머지가 오는 중이다 |
| `overridesPending` | Polyte 메시가 대신 쓸 머티리얼([Polyte](../Polyte/README.ko.md) 12장)을 기다리며 원래 머티리얼이나 앞의 대체로 그린다(개정 316) |

- 렌더러가 추가를 받아들인 것(`Primitive::addSent`)만으로는 `Drawn`이 아니다. 새 컴포넌트는 메시 버퍼가 올라가는 중에도, 셰이더를 컴파일하는 중에도 보내지고 그동안 그리기를 건너뛰거나 기본 머티리얼로 그린다. 메시가 `MeshRenderState::Ready`이고 머티리얼의 셰이더가 `Waiting`이 아니어야 한다. 앞 모습도 같은 규칙으로 본다: 보냈지만 아직 올라가는 중인 앞 모습은 화면에 없다.
- 구운 조명이 바뀌어 새 id를 받은 것(`relit`)은 `addSent`가 거짓이어도 옛 id의 모습이 화면에 있다.
- 받아들인 뒤 버퍼가 실패한 것도 `Unavailable`이다. 메시를 잡지 못해 매 프레임 다시 하는 것(할당, id 한도)도 오류와 함께 `Unavailable`로 답하고, 나중에 되면 `Drawn`이 되고 오류가 없어진다. 그래서 프리미티브에 마지막 준비의 오류를 적는 필드를 더한다. `stalled`는 없음과 실패를 가르지 못한다.
- 셰이더를 공급자가 만들지 못했거나(`ProviderFailed`) 모르거나(`ProviderUnknown`) 쿠킹에 없는 것(`NoArtifact`)은 기다리지 않는다. 기본 머티리얼로 그리므로 `usesDefaultMaterial`이다.
- 인스턴스 묶음은 첫 LOD만 준비되면 보내고 나머지는 준비되는 대로 더 보낸다. 다 보낼 때까지 `lodsPending`이고, 풀을 쥔 핸들은 이것도 기다린다. 목록을 만들지 못했으면 기다림이 아니라 `error`다. 실패해서 목록에서 빠진 LOD는 캐시가 Warning을 남기고, 나머지로 그리므로 기다리지 않는다.
- Polyte 대체 머티리얼은 물체보다 늦게 와도 되고, 오면 모습이 바뀐다. 컷 뒤에 바뀌지 않도록 렌더러가 대체를 받아들일 때까지 `overridesPending`이다. 대체를 읽지 못했거나 고르다가 메모리가 모자랐으면 원래 머티리얼로 그리므로 기다리지 않고 `error`가 `DependencyFailed`다. 대체의 셰이더를 만들지 못했으면 `usesDefaultMaterial`이다.
- 실행 중 만든 메시(`SceneMesh`)는 버퍼를 올리는 일이 추가를 실은 packet보다 먼저 끝나므로, 받아들여지면 `Drawn`이다. 장치가 그 버퍼를 만들지 못한 것은 게임 쪽이 모른다(업로드 작업이 오류를 남긴다). 입자 행은 받아들여지면 `Drawn`이고 묶음의 머티리얼은 보지 않는다(`ParticleMaterialOf`로 묻는다). 이 둘을 공개 주석에 적는다.

**MaterialHold와 함께.** 한 컷에서 둘을 함께 기다릴 수 있다. 둘 다 `IsSettled()`가 참이면 컷한다.

| 견줄 것 | `TerrainGrassHold` | `RenderMaterialHold` |
|---|---|---|
| `Empty`·`NoRenderer`·`Loading` | 같다 | 같다 |
| `Ready` | 옮긴 프레임에 풀이 보인다 | 지정한 프레임에 그 머티리얼로 그린다 |
| 셰이더, 렌더러의 받아들임, Polyte 대체 머티리얼 | 기다린다 | 기다린다 |
| 실패 | `Ready`이고 `Error()`가 있다. 일부가 실패해도 나머지 풀은 보인다 | 머티리얼을 쓸 수 없으면 `Failed`, 텍스처나 대체만 실패하면 `Ready`이고 `Error()`가 있다 |
| 텍스처의 큰 mip | 기다리지 않는다 | 모두 올리고 쥔 동안 남긴다 |
| 답이 바뀌는 때 | World Tick의 끝 | 장면 프레임을 만들 때 |

- 풀의 텍스처까지 선명해야 하면 풀 머티리얼을 `HoldMaterial`로 함께 쥔다.
- `State() == Ready`로 견주지 않는다. 실패했을 때 두 핸들의 상태가 다르다.
- `RenderPrimitiveReadiness`는 장면에 든 물체 하나의 답이다. `RenderMaterialHold`는 물체가 생기기 전의 머티리얼을 보므로 이 타입을 쓰지 않는다. 셰이더 판정(`JudgeMaterialShaderReadiness`)은 둘이 같은 함수를 쓴다.

**약속하지 않는 것.**
- 파이프라인: 처음 그리는 프레임은 드라이버 컴파일로 길어질 수 있다. 다른 곳에서 같은 조합을 이미 그렸으면 없다.
- 텍스처의 큰 mip: 쥔 자리는 화면에서 멀어 작은 mip만 올라와 있을 수 있다. 머티리얼을 `HoldMaterial`로 함께 쥐면 모든 mip이 올라온다.
- 읽지 않은 region과 만드는 중인 grass map(에디터): 시스템은 아직 오지 않은 것을 모르므로 그동안에도 `Ready`일 수 있다. 스트리밍하는 레벨이면 그 자리의 지형을 먼저 읽는다.
- `render.view_distance_scale`이 1보다 클 때 늘어난 거리의 풀: 심는 거리는 지금도 이 값을 보지 않는다. 1.3(여유 띠)까지는 심지만 기다리지 않고, 그 밖은 심지 않는다.
- **인스턴스 한도**(`render.gpu_scene.max_instances`와 장치 상한): 쥔 풀도 한도를 쓴다. 넘으면 렌더러가 Error를 남기고 그 묶음은 자리가 날 때까지 그리지 않는다. 한도 안에서 버퍼를 늘리는 몇 프레임도 그리지 않는데 이때는 Error가 없다. 렌더러 안의 일이라 핸들은 모르고 `Ready`가 된다. 기다림에 빠지지는 않는다. 오래 쥐지 말고 필요한 구간 직전에 쥐도록 공개 주석에 적는다.

**넣지 않는 것.** 끝까지 멈춰 기다리는 동기 심기(UE `bInForceSync`)는 쓰는 곳이 생기면 더한다.

**시험(TN11g).**
1. 쥐면 카메라가 먼 채로 그 자리에 심기고 `Loading` → `Ready`가 된다. 쥔 직후의 답은 `Loading`이다. 카메라를 옮긴 Tick에 새로 시작하는, 끝 거리 안의 작업이 0개다. 쥐지 않으면 0개가 아니다(견줌).
2. 카메라와 쥔 자리에 모두 빈 곳이 있을 때 카메라 몫이 시작하는 차례와 수가 쥐지 않았을 때와 같다. 쥔 자리가 카메라 앞에 겹칠 때, 핸들이 둘일 때, 작업 스레드가 없을 때도 본다. 카메라가 계속 움직여도 쥔 자리가 끝난다.
3. 쥔 동안 시간과 프레임이 지나도 남고, 놓으면 그때부터 세어 지운다. 두 핸들이 겹치면 둘 다 놓아야 지운다. `tick_interval`이 커도 같다.
4. 매 프레임 움직이는 제외 상자가 닿아도 `Ready`가 된다. 구역 교체 중이어도 교체가 끝난다(핸들이 없을 때도 — 지금의 결함). 동시 작업이 하나일 때와 작업 스레드가 없을 때도 본다. 쥔 자리가 있어도 카메라 쪽 교체는 늦어지지 않는다.
5. 놓기, 작업 시작, 묶음 맞추기, 종류 읽기, 메시, 머티리얼의 실패마다 끝나고 `Error()`가 맞다. 고치면 오류가 없어진다. 놓지 못한 채 떠났던 자리를 다시 쥐면 옛 오류가 보이지 않는다.
6. 숨긴 지형만 있으면 놓은 뒤 `Ready`, 보이면 다음 Tick에 `Loading`을 거쳐 `Ready`다. 숨긴 지형과 보이는 지형이 겹친 자리도 본다.
7. 풀이 없는 자리, 끈 풀, 종류를 읽는 중, `terrain.grass.flush`, 회전하고 scale이 있고 움직이는 지형.
8. 아직 그리지 않은 World에서 심고 지우지 않는다. 서버는 `NoRenderer`, 연결이 붙으면 이어진다. 편집 World가 쉬는 동안에도 끝난다.
9. World가 먼저 끝난 핸들(작업이 도는 중), 이동, 자기 자신에 이동, 쥔 핸들에 덮어쓰기, 먼저 만든 핸들부터 놓기, 유한하지 않은 위치.
10. 컷: 카메라가 먼 채로 쥐고 기다렸다가 옮기면 그 첫 프레임에 렌더러로 더 보낼 인스턴스가 없고 풀이 장면에 있다. 쥐지 않으면 그 프레임에 풀이 없다. 놓으면 프레임에 시작하는 구역이 다시 하나이고, 유지 시간 뒤에 메모리가 돌아오며 되풀이해도 쌓이지 않는다.
11. 화면: 항모 데모의 꽃밭 컷(Showcase가 확인)에서 첫 프레임부터 풀이 있다. 쥔 동안 1060의 프레임 시간을 쥐지 않았을 때와 견준다.
12. 묻는 함수(TN11g1): 메시가 올라가는 중과 셰이더를 기다리는 중은 `Waiting`, 추가한 뒤 버퍼가 실패하면 `Unavailable`, 빈 메시는 오류 없는 `Unavailable`, 다시 시작·조명 교체·LOD 교체 중에는 앞 모습이 보이면 `Drawn`. 앞 모습도 올라가는 중이면 `Waiting`. 묶음의 첫 LOD만 준비되면 `lodsPending`. Polyte 대체 머티리얼을 기다리면 `overridesPending`, 읽지 못하면 오류. 메시를 잡지 못했다가 되면 오류가 없어진다. 만들지 못한 셰이더, 실행 중 메시, 입자 행, null·지운 id.

| 단계 | 내용 | 선행 |
|---|---|---|
| TN11g1 | `RenderSceneSubsystem::PrimitiveReadiness`와 시험 12 | 구현(빌드 전), Rendering 리뷰 통과 |
| TN11g2 | `TerrainGrassHold`, 몫 나누기, 판정, 묶음 교체 고침, 시험 1–10 | TN11g1. 구현(빌드 전) |
| TN11g3 | 항모 데모 적용과 화면 확인(Showcase) | TN11g2 |
