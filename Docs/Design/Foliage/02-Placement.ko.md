# 2. 배치

[목차](README.ko.md)

## 2.1 식생 타입

`FoliageType`은 에셋이다. 필드, 기본값, 범위는 UE `UFoliageType`(`FR/Public/FoliageType.h`, 생성자는 `FR/Private/InstancedFoliage.cpp`)과 같다. 길이는 cm다.

| 묶음 | 필드(기본값) |
|---|---|
| 칠하기 | `density`(100, 10 m × 10 m당 수, 0–10000), `radius`(0, 다른 인스턴스와의 최소 거리), 하나씩 놓을 때의 반지름, `scaling`(Uniform·Free·LockXY·LockXZ·LockYZ), `scaleX`·`scaleY`·`scaleZ`(1–1) |
| 놓기 | `zOffset`(0–0), `alignToNormal`(켬), `averageNormal`(끔), `averageNormalSingleComponent`(켬), `averageNormalSampleCount`(10), `alignMaxAngle`(0), `randomYaw`(켬), `randomPitchAngle`(0) |
| 놓을 수 있는 곳 | `groundSlopeAngle`(0–45도), `height`(−262144–262144), `terrainLayers`, `minimumLayerWeight`(0.5), `exclusionTerrainLayers`, `minimumExclusionLayerWeight`(0), `collisionWithWorld`(끔), `collisionScale`(0.9, 0.9, 0.9), 정점 색 마스크 |
| 그리기 | `mobility`(Static), `cullDistance`(0–0), 그림자, 라이트맵, 거리장, 데칼, 조명 채널, custom depth, WPO 거리, 가상 텍스처, 반투명 순서 |
| 물리 | `bodySettings`(NoCollision), `customNavigableGeometry` |
| 품질 | `enableDensityScaling`(끔), `enableCullDistanceScaling`(끔), `enableDiscardOnLoad`(끔) |
| 절차 배치 | 2.5절 |
| 다시 적용 | 항목마다의 `reapply…`와 `densityAdjustmentFactor`(1) |

- 렌더러가 아직 읽지 않는 필드는 저장하지 않는다. 구현할 때 하나씩 확인해 빼는 것과 까닭을 이 표에 적는다(지형 6.8.1절과 같은 규칙). FL1의 필드와 뺀 것은 8.3절이다. 칠하기와 놓기의 필드는 FL2(9.3절)에서, 절차 배치의 필드와 밀도 감쇠 곡선은 FL5에서 더한다.
- 에셋을 고치면 이미 놓은 인스턴스의 그리기 설정은 바로 바뀐다. 자리와 크기는 "다시 적용"을 해야 바뀐다.
- `FoliageTypeSkinnedMesh`는 메시와 `poseSource`(`SkinnedInstancePoseSource`)를 가진다. 메시를 끌어다 타입을 만들 때, 그 메시를 가리키는 자세 에셋이 하나뿐이면 채워 준다. 비면 바인드 자세로 서 있다.
- `FoliageTypeActor`는 액터 클래스를 놓는다. 정적 메시로 바꿔 묶는 UE의 `bStaticMeshOnly`도 넣는다.

## 2.2 저장

식생은 레벨에 격자 칸마다 `FoliageCellActor` 하나로 저장된다. 월드 스트리밍이 액터 단위로 셀에 나누므로(`LevelCellSplit.h`), 레벨에 하나만 두면 스트리밍되지 않는다. 스트리밍을 쓰지 않는 레벨도 똑같이 나눈다(8.4절).

칸의 크기는 플러그인의 프로젝트 설정 `FoliageSettings::gridSize`(12800 cm)다. Rocks 스트리밍 셀의 기본 크기와 같다. UE의 기본은 25600이고 월드 설정에 있다(`InstancedFoliageGridSize`). 셀보다 큰 칸은 한 단계 위 셀에 들어가 더 넓게 올라온다. 엔진의 월드 설정에는 플러그인의 값을 넣을 수 없어 프로젝트 설정에 둔다. 칸 액터가 만들 때의 크기를 적어 두므로 설정을 바꿔도 이미 있는 칸은 그대로다. 저장 형식, 표시, 쿠킹의 세부는 [8장](08-Fl1Details.ko.md)이다.

**편집 자료**는 칸 액터의 데이터로 `LevelAsset::componentData`에 저장한다([레벨 패키지 7장](../LevelPackage/07-ComponentData.ko.md), 지형과 같은 길). 리플렉션 배열로 두면 붓질 한 번마다 배열 전체가 되돌리기에 기록되고(최상위 필드 단위), 배열 하나의 한도 65,536개에 걸린다.

| 인스턴스마다의 자료 | 게임에 실림 |
|---|---|
| 자리, 회전, 크기 | 실린다(쿠킹 결과) |
| 밀도 순위(1 byte) | `enableDensityScaling`인 타입만 |
| 식생 번호(칸 안에서 겹치지 않고 저장되는 번호), `zOffset`, 깃발, 바닥 번호, 만든 볼륨의 번호(FL5) | 편집기만 |

- **식생 번호**를 따로 두는 까닭: 인스턴스 컴포넌트의 안정 번호는 실행 중에만 살아 있고, 다시 채우거나 되돌리면 모두 무효다(엔진 런타임 43.11절). 고르기, 되돌리기, 밀도 순위는 저장되는 식생 번호를 쓴다.
- **바닥 참조**를 기억하는 까닭: 바위를 옮기면 그 위의 풀도 따라 옮긴다(UE `FFoliageInstanceBaseCache`). 레벨 본문은 다른 레벨의 객체를 `SoftEntityId`로만 가리킬 수 있으므로(레벨 패키지 2장) `SoftEntityId`와 컴포넌트 경로와 마지막 변환으로 적는다. 바닥, 볼륨, 액터 식생의 액터는 리플렉션 표에 두고 인스턴스는 그 번호만 적는다. 레벨을 복제할 때 리플렉션 필드의 번호만 바뀌고 인스턴스 자료의 byte는 그대로 옮겨지기 때문이다. 편집기에만 있으므로 스트리밍이 바닥과 식생을 한 묶음으로 만들지 않는다.
- **컴포넌트**는 저장하지 않고 편집 자료나 쿠킹 결과로 채운다. 타입마다 하나 이상이고, 65,536개나 `65,536 ÷ 인스턴스의 custom data 수`를 넘으면 나눈다. 장면 전체의 한도는 2,097,152개다(`GpuScene.h`). 넘을 것 같으면 쿠킹이 레벨의 합을 알린다.
- **순서.** 쿠킹이 Morton 순서로 정렬해 가까운 인스턴스를 붙인다. 편집하는 동안에는 순서를 바꾸지 않는다.
- **되돌리기**는 바뀐 인스턴스만 담은 전용 단계(`StructuralStep`)다. 지형의 `TerrainRectChangeStep`과 같은 방식이다.

실행 중에는 밀도 배율 CVar `foliage.density_scale`이 `enableDensityScaling`인 타입의 인스턴스를 줄인다. 어느 것을 남길지는 밀도 순위로 정한다. 순위는 식생 번호의 해시라, 나무 하나를 지워도 다른 나무가 나타나거나 사라지지 않고 편집기와 게임이 같은 모양이다. 충돌이 있는 식생에 이 값을 켜면 전용 서버와 클라이언트의 충돌이 달라진다. 그래서 충돌이 켜졌거나 길찾기에 늘 드는 타입에는 적용하지 않는다(8.7절).

## 2.3 칠하기

구현할 수 있게 푼 것은 [9장](09-Fl2Details.ko.md)이다.

붓 하나가 한 번 찍힐 때(`FE/Private/FoliageEdMode.cpp`):

1. 원하는 수 = `붓 넓이 × density × 칠하기 밀도 ÷ 1,000,000`(cm²). 1을 넘으면 반올림하고, 1 이하면 그 확률로 하나를 놓는다.
2. 붓 안에 **지금** 있는 수를 센다. 원하는 수보다 적을 때만 이어 간다.
3. 원하는 수만큼 후보를 뽑아 붓이 닿은 면의 법선 방향으로 광선을 쏜다. 필터(지형, 정적 메시, 식생, 반투명)에 맞는 면만 받는다. UE의 BSP 필터는 Rocks에 BSP가 없어 뺀다.
4. 높이, 기울기, `radius`, 정점 색, 지형 layer 순서로 거른다.
5. 남은 후보를 layer 가중치에 따라 열 묶음으로 나눈다. 묶음마다 `가중치 × (통과한 수 − 있는 수) × 펜 압력`만큼 놓는다. layer를 고르지 않은 타입은 한 묶음이다. 그래서 놓을 수 없는 땅이 섞인 붓도 밀도를 넘지 않는다.
6. 크기와 회전을 뽑고, 법선에 맞춰 세우고, `zOffset`만큼 옮긴다. `collisionWithWorld`이면 겹치는지 본다.

지우기는 붓 안의 수가 `지우기 밀도`에 맞을 때까지 무작위로 뺀다. 다시 적용(Reapply)은 켠 항목만 다시 계산한다. 이 둘 가운데 다시 적용만 획을 시작할 때의 인스턴스를 기억해, 한 획에서 같은 것을 두 번 고치지 않는다.

채우기(Fill)는 고른 메시의 LOD0 삼각형마다 넓이로 수를 정한다. 충돌이 없어도 된다. UE는 소수를 늘 올려, 삼각형이 잘게 나뉜 메시일수록 밀도를 크게 넘는다. Rocks는 소수를 확률로 올린다.

광선은 물리 질의다. 충돌이 없는 메시에는 칠할 수 없다(UE와 같다). 그런 메시 위에서는 편집기가 까닭을 보인다(6.1절).

칠하기의 난수는 매번 다르다(UE와 같다). 결과를 저장하므로 다시 만들 일이 없다. 시험은 난수를 넘겨받는 함수로 한다.

## 2.4 지형과 바닥이 바뀔 때

- 지형을 고치면 바뀐 곳의 인스턴스를 새 높이에 붙인다. 지형의 `TerrainWorldSubsystem::OnHeightsChanged()`를 받는다(지형 6.7절). 바뀐 곳은 지형 정점 좌표의 사각형 여럿이고, 사방으로 한 칸을 넓혀 찾는다. 그 지형을 바닥으로 삼은 인스턴스만 고친다.
- 하는 일은 알림의 종류에 따라 다르다.

| 종류 | 붙일 곳이 있을 때 | 붙일 곳이 없을 때(구멍) |
|---|---|---|
| `Edited` | 새 높이로 옮긴다 | 지운다. 지형과 같은 Transaction이라 되돌리기 한 번으로 함께 돌아온다 |
| `Restored` | 옮기지 않는다. 인스턴스도 이미 돌아왔다. 검색 구조와 그리는 데이터만 새로 한다 | 왼쪽과 같다 |
| `Unrecorded` | 새 높이로 옮기고 패키지를 고친 것으로 표시한다 | 지우지 않고 그대로 두며, 수를 로그로 알린다. 되돌릴 수 없는 때에 손으로 심은 것을 없애지 않기 위해서다 |

- 바닥 액터를 옮기면 그 위의 인스턴스가 같은 변환으로 따라간다. 칸을 넘으면 다른 칸 액터로 옮긴다. 지형을 옮기거나 돌린 것도 `OnHeightsChanged`가 아니라 여기서 다룬다.
- 바닥 액터를 지우면 그 위의 인스턴스도 같은 Transaction에서 지운다. 지형 전체를 지운 것도 같다. 레벨을 닫아 바닥이 내려간 것은 지운 것이 아니므로 아무것도 하지 않는다.

## 2.5 절차 배치

구현할 수 있게 푼 것은 [13장](13-Fl5Details.ko.md)이다.

`FoliageSpawner`(타입 목록, `randomSeed` 42, `tileSize` 10000, `numUniqueTiles` 10)와 `FoliageVolume`으로 숲을 채운다.

모의는 정사각형 타일에서 식물이 퍼지는 것을 흉내 낸다(`FR/Private/ProceduralFoliageTile.cpp`).

1. 첫 단계: 타입마다 `initialSeedDensity`로 씨앗을 뿌린다.
2. 다음 단계마다: 나이를 먹이고, 단계가 남은 식물이 모두 `seedsPerStep`개의 씨앗을 `averageSpreadDistance` ± `spreadVariance`에 떨어뜨린다.
3. 겹치면 진 쪽을 없앤다. `collisionRadius`가 겹치거나, `shadeRadius` 안의 그늘에서 못 자라는 타입이면 진다. 누가 이기는지는 `overlapPriority`와 나이가 정한다.
4. 그늘에서 싹트는 타입은 그 뒤에 따로 돈다.
5. 서로 다른 타일 몇 장을 섞어 볼륨을 덮고, 타일 밖으로 퍼져 나온 식물까지 합쳐 센 것부터 살린다.
6. 결과 자리마다 땅으로 광선을 쏘고 2.3절 4단계로 거른다. `radius`는 보지 않는다. 모의가 이미 간격을 정했기 때문이다. 크기는 나이에서, 회전과 `zOffset`은 식물마다의 난수에서 얻는다.

처음 씨앗의 흔들림(`maxInitialSeedOffset`), 타입마다의 `distributionSeed`, 볼륨의 면 종류 필터도 넣는다. UE의 `TileOverlap`은 두지 않는다(13.4절).

UE는 `zOffset`의 난수를 자리로 만들려 하지만 자리를 넣기 전에 읽는다(`InstancedFoliage.cpp`에서 5519행이 읽고 5523행이 넣는다). 그래서 모든 인스턴스가 같은 값을 얻는다. 옮기지 않고 고친다.

**UE와 다른 점(FLD5).** UE는 겹침을 푸는 차례가 `TSet`의 순회 차례라, 엔진의 자료 구조가 바뀌면 결과가 달라질 수 있다고 주석에 적었다(`HandleOverlaps`). Rocks는 인스턴스를 만든 차례의 번호로 돈다. 같은 seed는 언제나, 어느 플랫폼에서나 같은 숲이다.

다시 뿌리면 그 볼륨이 만든 인스턴스 가운데 달라진 것만 바꾼다. 손으로 칠한 것은 그대로다. 만든 볼륨의 번호로 구별한다(2.2절).

## 2.6 닿으면 휘는 식생

`InteractiveFoliageActor`는 정적 메시 하나가 스프링처럼 휜다. 캐릭터가 캡슐에 닿거나 피해를 주면 힘을 받고, 강성(10), 제곱 강성(0.3), 감쇠(2)로 돌아온다. 값은 UE `AInteractiveFoliageActor`의 생성자와 같다. 휜 정도를 custom primitive data로 머티리얼에 넘겨 WPO로 그린다. 세부는 [14장](14-Fl6Details.ko.md)이다.

액터마다 Tick이 하나라 수십 그루까지 쓰는 기능이다. 숲 전체가 캐릭터에 반응하는 것은 UE의 이 기능들에도 없어 이 문서에 넣지 않는다.
