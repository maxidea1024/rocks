# 2. 물 바디

[목차](README.ko.md)

## 2.1 구성

물 하나는 `WaterBodyActor`이고, 액터는 `WaterBodyComponent` 하나와 `WaterSplineComponent` 하나를 가진다. 종류는 컴포넌트의 파생 타입이다.

| 종류 | spline | 수면 | 충돌 | UE |
|---|---|---|---|---|
| 강 `WaterBodyRiverComponent` | 가운데 선, 열림 | 점마다 높이가 다름, 유속이 있음 | 구간마다 볼록 메시 | `WaterBodyRiverComponent.cpp` |
| 호수 `WaterBodyLakeComponent` | 윤곽, 닫힘 | 평평함 | 윤곽을 나눈 볼록 기둥들 | `WaterBodyLakeComponent.cpp` |
| 바다 `WaterBodyOceanComponent` | 해안선(바다는 그 바깥), 닫힘 | 평평함, 구역을 채움 | 제외 볼륨을 뺀 상자 여럿 | `WaterBodyOceanComponent.cpp` |
| 사용자 메시 `WaterBodyCustomComponent` | 점 하나 | 준 메시의 윗면 | 준 메시 | `WaterBodyCustomComponent.cpp` |

평평한 바디는 모든 점의 Z를 컴포넌트에 맞춘다. 점을 위아래로 끌어도 수면은 기울지 않는다.

## 2.2 필드

UE의 `UWaterBodyComponent`와 같은 기본값이다.

| 필드 | 기본 | 뜻 |
|---|---|---|
| `waves` | 없음 | `WaterWavesAsset`이나 안에 든 파도(3장). 강은 쓰지 않는다 |
| `targetWaveMaskDepth` | 2048 cm | 이 깊이보다 얕으면 파도가 준다(3.3절) |
| `maxWaveHeightOffset` | 0 | 최대 파고에 더하는 값. 타일과 충돌의 범위, 수중 판정이 모두 쓴다. 머티리얼이 파도 말고도 수면을 올릴 때 준다 |
| `fixedWaterDepth` | 512 cm | 첫 점의 깊이가 0일 때 머티리얼에 주는 고정 깊이 |
| `underwaterPostProcess` | 켜짐, `priority` 0, `blendRadius` 100, `blendWeight` 1, 후처리 설정 | 수중 화면(6.5절). 머티리얼 말고 노출과 색 보정도 바꿀 수 있다 |
| `waterMaterial`, `hlodMaterial`, `staticMeshMaterial`, `underwaterMaterial`, `infoMaterial` | 편집기 설정에서 복사 | 쓰는 자리마다의 머티리얼(5장) |
| `affectsTerrain` | 참(사용자 메시는 거짓) | 지형을 파는지(7장). 사용자 메시는 켜도 파지 않는다 |
| `curveSettings`, `heightmapSettings`, `layerWeights` | 7.3절 | 지형을 파는 모양 |
| `shapeDilation` | 4096 cm | 물 정보 텍스처에 물가 밖까지 그리는 폭(4.3절) |
| `collisionHeightOffset` | 0 | 충돌 윗면을 올리는 양 |
| `overlapMaterialPriority` | 0 (−8192–8191) | 겹친 곳에서 이기는 차례 |
| `islands`, `exclusionVolumes` | 비었음 | 자동으로 모은 목록. 저장하지 않는다 |
| `zoneOverride` | 없음 | 속할 구역을 직접 정함 |
| `waterMeshOverride` | 없음 | 타일 대신 그릴 메시 |
| `alwaysGenerateMeshTiles` | 거짓 | 재정의 메시가 있어도 타일을 만듦 |
| `staticMeshSettings` | 꺼짐 | 타일 대신 정적 메시로 그림(2.8절) |
| `navArea` | 없음 | 내비게이션 영역(2.7절) |
| `bakedSimulation`, `useBakedSimulationForQueries` | 없음, 참 | 구운 얕은 물(9.3절) |

- 바다: `collisionExtents` (50000, 50000, 10000) cm, `oceanExtents` 51200×51200 cm, `centerOnWaterZone` 참, `heightOffset` 0(실행 중에 `SetFloodHeight`로 바꾼다. 0보다 작아지지 않는다).
- 강: `lakeTransitionMaterial`, `oceanTransitionMaterial`.

## 2.3 spline의 점마다의 값

`WaterSplinePointData`는 점마다 넷을 가진다. 새 점의 기본값은 깊이 150 cm, 폭 2048 cm, 유속 128 cm/s, 소리 세기 1이다.

- UE는 `USplineMetadata` 파생 객체로 붙인다. Rocks의 `SplineComponent`에는 점마다의 값을 붙이는 자리가 없고, 점을 넣고 맞추는 함수는 위치, 회전, 크기 세 곡선만 다룬다. 엔진에 `SplinePointChannels`를 더한다(WE9): **`SplineComponent` 자신의 필드**이고, 이름이 붙은 값의 열(`InterpCurve<float>`) 여럿이다. 점을 넣고, 지우고, 나누고, 늘일 때 열의 길이와 key를 함께 맞춘다. 점을 나누면 양쪽 값을 보간한다.
- 열을 물 바디 컴포넌트에 두면 안 된다. 편집의 동반 필드는 같은 객체의 필드만 더할 수 있어(`EditChange.h`), 점을 지우고 되돌릴 때 열이 돌아오지 않는다.
- 열은 spline과 함께 저장한다. 점의 수와 열의 길이가 다르면 읽을 때 오류로 알리고 마지막 값으로 채운다.
- 폭과 깊이는 0보다 작아지지 않게, 유속은 부호 그대로 둔다(음수면 거꾸로 흐른다).

## 2.4 구역 고르기

바디는 구역(`WaterZone`) 하나에 속한다. `zoneOverride`가 있으면 그것이고, 없으면 겹치는 구역 가운데 **같은 레벨의 것**, 다음으로 `overlapPriority`가 큰 것을 고른다. 그래도 같으면 **고정 차례**가 앞선 것을 고른다(UE는 찾은 차례라 실행마다 달라질 수 있다).

고정 차례는 월드 전체에서 유일한 Entity ID, 같으면 컴포넌트 경로의 순서다. `SoftEntityId`는 필드 주인의 레벨을 기준으로 한 값이라 같은 레벨의 인스턴스 둘에서 같을 수 있어 쓰지 않는다. 이 문서에서 차례를 정하는 곳은 모두 이것을 쓴다.

쿠킹한 레벨은 편집기에서 고른 구역의 참조만 쓰고 다시 고르지 않는다. 월드 스트리밍에서 구역과 바디는 다른 셀에 있을 수 있다. 바디가 먼저 오면 구역을 기다리고, 구역이 오면 `WaterWorldSubsystem`이 둘을 잇는다.

- 바디는 구역을 `SoftEntityId`로 가리킨다. 강한 참조로 가리키면 쿠킹의 묶음 규칙이 바디를 모두 구역과 함께 늘 로드하게 만든다(월드 스트리밍 4.8절).
- 구역은 늘 로드한다(UE와 같다). 바다도 기본이 그렇다.
- 레벨 인스턴스와 프리팹 안의 `zoneOverride`는 인스턴스마다 자기 안의 구역으로 다시 잇는다.
- 구역은 늘 월드 축에 나란하다. 회전한 레벨 인스턴스 안에 있으면 회전한 상자를 감싸는 상자를 쓴다. UE는 회전을 무시해 범위가 어긋난다.

## 2.5 바뀔 때의 차례

바디나 spline이 바뀌면 아래 차례로 한 번에 맞춘다(UE `OnWaterBodyChanged`). 한 프레임에 여러 번 바뀌면 프레임 끝에 한 번만 한다.

1. 평평한 바디의 점 Z를 맞춘다.
2. 겹치는 섬과 제외 볼륨, 구역을 다시 모은다.
3. 윤곽 메시(2.6절)와 충돌(2.7절)을 만든다.
4. 내비게이션에 알린다.
5. 바뀐 범위와 함께 구역에 "타일"과 "정보 텍스처"를 다시 만들라고 표시한다(4장).
6. 지형을 파는 바디면 지형에 바뀐 범위를 알린다(7장).

- UE는 제외 볼륨을 빼고 한 번, 넣고 또 한 번 만든다. 첫 결과로 겹침을 찾기 때문이다. Rocks는 겹침을 윤곽과 상자로 바로 계산하므로 한 번만 만든다.
- 게임에서는 `movable`인 바디만 바뀐 것을 따라간다. 나머지는 쿠킹한 메시와 충돌을 쓴다.
- 편집기에서 끌고 있는 동안에는 1–3번만 하고, 놓을 때 나머지를 한다. UE의 `bUpdateWaterMeshDuringInteractiveChanges`와 같은 설정으로 끌면서도 타일을 맞추게 할 수 있다.

## 2.6 윤곽 메시

물 정보 텍스처(4.3절), 정적 메시, HLOD, 충돌이 쓰는 메시다. 계산은 `Water` 모듈의 순수 함수이고 World를 보지 않는다. 쿠킹과 시험이 같은 함수를 부른다.

- **강**: spline을 오차 5 cm로 꺾은선으로 만들고, 점마다 좌우 정점 둘을 폭의 반만큼 벌려 띠로 잇는다. 정점 색에 유속(방향 × 크기)을 담는다. 둘레에 `shapeDilation`만큼 넓힌 띠와 양 끝의 마개를 따로 만든다. 점이 둘보다 적으면 메시가 없다.
- **호수**: 윤곽을 오차 10 cm로 꺾은선으로 만들고, 제약 Delaunay로 삼각형을 만든다. 섬은 구멍을 내지 않는다(2.10절). 넓힌 윤곽은 `shapeDilation`의 반만큼 바깥으로 민 것이다. 점이 셋보다 적으면 메시가 없다.
- **바다**: 해안선 둘레를 사각형에서 뺀 삼각화와, `oceanExtents`까지 채우는 바깥 사각형 여덟이다.
- 굽은 강의 안쪽에서 좌우 띠가 겹치면 UE는 겹친 채 둔다. 정보 텍스처에서는 깊이 시험이 하나를 고르므로 문제가 없고, 정적 메시에서는 겹친 삼각형이 보인다. 정적 메시와 HLOD를 만들 때만 겹친 안쪽 정점을 모은다.

## 2.7 충돌과 내비게이션

물의 충돌은 **질의와 겹침에만** 쓴다. 프로필은 엔진 설정에 있는 `WaterBodyCollision`(`QueryOnly`)이다. UE의 `Buoyancy` 플러그인은 물을 강체의 상대로 두고 접촉 계산을 끄지만, Rocks에는 그 콜백이 없고 부력은 겹침 질의로 계산하므로(8.3절) 필요하지 않다.

| 종류 | 모양 |
|---|---|
| 강 | 점과 점 사이마다 볼록 메시 하나. 윗면은 수면, 아랫면은 수면 − 깊이. 구운 얕은 물이 있으면 윗면을 그 구간의 가장 높은 수면까지 올린다 |
| 호수 | 윤곽을 삼각형으로 나눈 뒤 합친 볼록 기둥들(UE와 같다) |
| 바다 | `collisionExtents` 상자에서 제외 볼륨을 뺀 상자들. 서로 10 cm 겹친다 |
| 사용자 메시 | 준 메시의 단순(볼록) 충돌. 삼각형 충돌만 있으면 겹침 질의가 뜨는 물체를 찾지 못하므로 Map Check가 알린다 |

- 파도의 마루는 이 모양보다 높이 솟는다. 모양은 그대로 두고, 부력과 물에 들어갔는지를 찾는 질의가 그 바디의 최대 파고만큼 위로 넓혀 묻는다.
- 조각의 이름은 번호로 정해 늘 같다. 네트워크에서 가리킬 수 있어야 하기 때문이다.
- `navArea`가 있으면 충돌 모양에 그 영역을 입힌다. 없으면 내비게이션에 영향을 주지 않는다. UE의 `bFillCollisionUnderneathForNavmesh`(물 아래를 채워 물밑으로 길이 나지 않게 함)도 둔다.

## 2.8 정적 메시로 그리기

구역의 타일(4장)은 카메라 둘레에서 촘촘하지만 구역이 아주 크면 먼 물까지 담지 못한다. `staticMeshSettings`를 켜면 윤곽 메시를 에셋으로 만들어 바디가 직접 그린다. 편집기가 만들어 레벨 옆에 저장하고, 윤곽이 바뀌면 다시 만든다. 낡은 것은 Map Check가 알린다. 아주 큰 바디는 `sectionSize`(기본 8192 cm, 꺼짐)로 나눠 보이는 조각만 그린다.

게임은 `SetRiverWidthAt`, `SetRiverDepthAt`, `SetWaterVelocityAt`, `SetAudioIntensityAt`으로 점의 값을 바꿀 수 있다. `movable`인 바디만 메시와 충돌이 따라간다.

## 2.9 HLOD

`WaterTools`가 둘을 등록한다. 등록한 변환이 없는 컴포넌트는 HLOD의 소스가 되지 못하므로 둘 다 있어야 한다.

- **변환** `WaterHlodSourceConverter`(`HlodSourceConverter`): 물 바디를 `HlodSource`로 바꾼다. World를 읽는 것은 여기뿐이다. 2.8절의 정적 메시 에셋, `hlodMaterial`, 변환 행렬을 내고, `Builder()`로 아래 빌더의 이름을 답한다.
- **빌더** `WaterHlodBuilder`(`HlodBuilder`): 소스와 메시의 사실(`HlodMeshFacts`)만 받아 삼각형을 줄인다.

타일로 그리는 바디도 HLOD 층에 들면 편집기가 정적 메시 에셋을 함께 만든다.

줄이기의 허용 오차는 그 층이 보이기 시작하는 거리(`visibleDistance`)에서 1픽셀(1920×1080, 시야각 90도)이다. UE와 같다. key에는 변환, 메시의 내용 해시, `hlodMaterial`이 든다.

## 2.10 섬과 제외 볼륨

- **섬** `WaterBodyIsland`: 닫힌 spline이다. 지형을 섬 모양으로 올린다(7장). 물 메시에는 구멍을 내지 않고, 올라온 지형이 물을 가린다. UE와 같다. 지형이 없는 곳의 섬은 아무 일도 하지 않으므로 Map Check가 알린다.
- **제외 볼륨** `WaterExclusionVolume`: 안에서는 물이 없는 것으로 답한다(배의 선실, 물속 굴). `mode`는 "목록의 바디만 제외"와 "목록 말고 모두 제외" 둘이다. 수면을 그리는 것은 막지 않는다. UE와 같고, 수면이 선실에 보이는 것은 머티리얼의 마스크로 처리한다.

## 2.11 검사(Map Check)

| 메시지 | 뜻 | 함께 주는 조치 |
|---|---|---|
| `Water body has no water zone.` | 속한 구역이 없음 | 구역 만들기 |
| `Ocean does not fill its water zone.` | 바다가 구역보다 작음 | 바다를 구역에 맞춤 |
| `Water body static mesh is missing or out of date.` | 2.8절의 메시가 없거나 낡음 | 다시 만들기 |
| `Water body affects terrain, but there is no terrain under it.` | 파낼 지형이 없음 | — |
| `Collision profile '{name}' does not exist.` | 프로필이 설정에 없음 | 설정에 더하기 |
| `Water carving is out of date.` | 지형이 지금 물과 맞지 않음 | 다시 병합 |
| `Water zone floor is out of date.` | 구운 바닥(3.5절)이 지금 지형과 맞지 않음 | 다시 굽기 |
| `Water body needs simple collision.` | 사용자 메시에 단순 충돌이 없음 | — |
| `Water body has no surface mesh.` | 점이 모자라거나 윤곽이 잘못됨 | — |
| `Water spline crosses itself.` | 윤곽이 스스로 만남 | — |
| `Water zones with the same priority overlap.` | 고정 차례로 정해지고 있음 | — |
