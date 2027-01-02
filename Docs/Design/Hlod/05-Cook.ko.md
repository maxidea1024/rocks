# 5. 쿠킹

## 5.1 흐름

> **HLOD는 주 본문과 보통 셀을 한 byte도 바꾸지 않는다.** 구운 레벨과 굽지 않은 레벨의 보통 셀은 번호, 본문, 에셋이 모두 같다. HLOD는 셀 표의 뒤에만 붙는다.

전용 서버는 HLOD를 쿠킹하지 않고 클라이언트는 한다. 둘이 같은 레벨이라고 판정하려면(5.6절) 이 불변식이 있어야 한다.

스트리밍 레벨의 쿠킹(`LevelCookProcessor`)은 지금 레벨 인스턴스를 합치고(`EmbedLevelInstances`) 셀을 나눈다(`SplitLevelForStreaming`). HLOD는 그 뒤에 이어진다.

1. 보통 행으로 셀을 나눈다. 지금과 같다.
2. 대상이 서버면(프로필의 `graphicsBackends`가 비어 있음) 여기서 끝이다. 레벨에 `hlodData`가 없거나, 그 자료가 확정한 적 없는 것(`publishId`가 비어 있음)이어도 끝이다. 가리키는 id가 이 레벨의 자료(2.4절)가 아니면 열지 않고 Warning을 남기고 끝낸다(5.4절).
3. 셀마다 id를 만든다(5.2절).
4. `LevelHlodData`를 연다.
5. HLOD 레벨의 본문을 임시 Registry에 푼다. 바깥 레벨에 합치지 않고 따로 둔다. 그 레벨에는 `WorldSettings` 하나와, `LevelHlodData`의 Actor 표와 entity가 하나씩 맞는 Actor만 있어야 한다. 배치와 Level Script가 있거나 짝이 맞지 않으면 `CorruptData`다. 쿠킹은 `Hlod` 모듈에 기대지 않으므로 타입이 아니라 이 표로 본다.
6. 단계 0부터, 소스 셀이 있는 `HlodActor`만 남기고, `HlodActorRecord`의 소스 상자와 월드 층으로 만든 행을 HLOD 격자로 나눈다. 새 셀에도 id를 만든다. 다음 단계가 그 id를 본다.
7. HLOD 레벨의 Actor를 새 셀로 나눠(`SplitLevelForCells`) 셀 목록 뒤에 단계 순으로 잇는다. `WorldSettings`와 뺀 Actor는 HLOD 레벨에 남아 함께 버린다. 바깥 레벨은 건드리지 않으므로 위의 불변식이 저절로 지켜진다. `hlod`는 참이고, 셀에 든 Actor마다 소스 셀의 번호를 적는다(5.3절).
8. HLOD 셀의 본문이 다른 레벨의 entity를 가리키면 `CorruptData`다. 그런 행(`entityLevels`)은 콘텐츠 해시에 들어가므로, 조용히 두면 클라이언트와 서버의 해시가 갈려 접속이 막힌다(5.6절).

단계마다 나누기를 따로 부르는 것은 다음 단계의 소스 셀이 앞 단계의 셀이기 때문이다. `HlodActor`는 서로 참조하지 않고 한 격자에는 한 단계만 들어(2.2절), 따로 나눠도 함께 나눈 것과 결과가 같다.

6과 7의 나누기는 `WorldStreamingEditor`의 `PlanHlodCells`다. 보통 셀의 id 목록과 `LevelHlodData`의 격자·Actor 표를 받아, 이을 셀(id, 단계, 자리, 든 Actor, Actor마다의 소스 셀 번호)과 소스가 없어 뺀 Actor를 낸다. 로그도 파일도 쓰지 않는 순수 함수이고, 굽기와 Tryout도 이것을 쓴다. 격자마다 보통 나누기(`BuildStreamingPartition`)를 한 번 부른다.

공간 로드가 아닌 HLOD 격자의 `HlodActor`는 그 격자의 위치 없는 셀(`_NonSpatial`)에 든다. 월드 층이 없어도 그렇다. 보통 나누기는 층도 위치도 없는 Actor를 주 본문에 두지만, HLOD를 거기에 두면 위의 불변식이 깨진다. 층이 없는 셀은 늘 켜지므로(`StreamingCellLayerTarget`) 뜻은 주 본문에 둔 것과 같다.

## 5.2 셀 id

굽기와 쿠킹은 서로 다른 때에 같은 셀을 알아봐야 한다. 그때 쓰는 이름이 셀 id다.

```
셀 id = DeriveGuid(StreamingCellDomain, hash(
    격자 이름, cellSize, origin, is2D, 공간 여부, HLOD 단계(보통 셀은 255),
    칸 높이(hierarchyLevel), x, y, z, 월드 층 에셋 id들(정렬)))
```

- 셀 번호는 셀이 하나만 생기거나 없어져도 밀리고, 이름의 층 번호는 설정의 층 순서를 바꾸면 달라진다. 그래서 둘 다 쓰지 않는다.
- 격자의 크기나 원점이 바뀌면 같은 칸 번호가 다른 땅이므로 id도 달라진다.
- 칸 높이를 빼면 `L0_X1_Y0`과 `L1_X1_Y0`이 같은 id가 된다.
- 엔진의 이름은 대소문자를 가리지 않고, 표시되는 표기는 그 실행에서 먼저 등록한 것이다. 그래서 격자 이름은 ASCII 소문자로 접어 넣는다. 비운 주 격자 이름은 `Main`이다. 원점의 −0은 0으로 본다.
- 만드는 함수는 `WorldStreamingEditor`의 `StreamingCellId` 하나고 굽기와 쿠킹과 Tryout이 함께 쓴다. 나누기의 결과만 읽는 순수 함수라 레벨 쿠킹의 내부(`LevelStreamingSplit`)가 아니라 여기에 둔다.
- **런타임은 셀 id를 모른다.** 쿠킹이 id를 셀 번호로 바꿔 적는다. 셀 표와 번호가 한 패키지에 들어 어긋날 수 없고, 런타임이 찾을 표도 필요 없다.

## 5.3 쿠킹한 레벨의 칸

**소스 표.** HLOD 셀의 `StreamingCellRecord::hlodSources`(entity 순)에 `{ Guid actor; uint32 sourceCell; }`을 적는다. HLOD 셀 하나에는 소스 셀이 다른 `HlodActor`가 여럿 들기 때문에 셀이 아니라 Actor마다 적는다. 셀 기록에 두는 것은 HLOD 셀을 읽기 전에도 "이 셀을 대신할 것이 있는가"를 알기 위해서다(6.4절). `StreamingCellInfo`에는 `hlod`와 `hlodSources`를 더한다.

**격자.** 런타임은 지금 셀의 격자 번호로 `WorldStreamingSettings`의 격자를 찾는다. HLOD 격자는 설정에 없을 수 있으므로(자동 격자) 쿠킹이 쓴 격자를 레벨에 적는다.

- `LevelAsset::hlodStreamingGrids`(ReadOnly, `Array<StreamingGrid>`): `LevelHlodData::grids` 가운데 셀이 하나라도 있는 것. 격자 번호는 `GridCount() + i`다.
- `StreamingCellSource`에 `MakeHlodGrids`를 더하고 `StreamingCellIndex::Build`는 설정의 격자 뒤에 그것을 잇는다.
- 셀 격자는 굽던 때의 값이다. 굽고 나서 레벨 설정의 HLOD 격자를 고치면 다시 구울 때까지 옛 값이 쓰인다. 쿠킹이 설정으로 격자를 다시 정해 보아 다르면 낡음 경고를 낸다. 소스 격자의 `loadingRange`도 굽던 때의 값(`HlodGridRecord::sourceLoadingRange`)과 견준다. 사용자 격자에서는 이것이 바뀌어도 HLOD 격자의 값이 그대로라 따로 보아야 한다.

스트리밍 소스의 `targetGrids`는 격자 이름을 그대로 견준다. `Main`만 고른 소스는 `Main:Hlod0`을 읽지 않는다. UE와 같다(`WorldPartitionStreamingSource.h:167`). 미리 읽기용 소스가 먼 대신까지 읽지 않아 알맞다.

`StreamingCellRecord`의 이미 있는 칸은 다음 값이다: `hlod` 참, `blockOnSlowStreaming` 거짓, `clientOnlyVisible` 참, `navigationData` 비움, `baseNavigation` 참, `lightingPart`·`lightingVolume` 비움. 볼륨 라이트맵 벽돌과 navigation 묶음은 보통 셀에만 놓는다.

## 5.4 낡은 결과

쿠킹은 HLOD를 굽지 않는다. 대신 어긋남을 알린다.

| 상태 | 알아내는 법 | 하는 일 |
|---|---|---|
| 소스 셀이 없어짐 | 5.1절 6 | 그 `HlodActor`를 뺀다. Warning. 그대로 두면 숨길 때가 없어 늘 보인다 |
| 구운 뒤 생긴 셀 | Actor 행이 있는 공간 셀인데 `cells`에 없음 | 대신이 없는 채 쿠킹한다. Warning |
| 셀의 Actor가 오감 | `HlodCellRecord::rows`가 지금 행의 해시와 다름 | 결과를 그대로 쓴다. Warning |
| 격자 설정이 바뀜 | 5.3절 | 결과를 그대로 쓴다. Warning |
| 다른 레벨의 자료를 가리킴(그 파일이 없을 때도) | 가리키는 id가 2.4절의 것이 아님 | 쓰지 않는다. Warning |
| 상자가 그대로인 변경 | 알아내지 않음 | `bake-hlod --check`가 찾는다 |
| 자료나 HLOD 레벨이 손상됨, 가리킨 파일이 없음 | 열기 실패 | 쿠킹 실패. Error |

- "상자가 그대로인 변경"은 메시나 머티리얼의 내용, 머티리얼 덮어쓰기, `hlodLayer`와 `includeInHlod`, 층 에셋의 값이다. 쿠킹이 이것을 알려면 모든 에셋을 읽거나, 저장할 때 적는 Actor 기술자에 HLOD 열을 더해야 한다. 더하지 않는다(HLD15): 소스인지는 플러그인이 등록한 변환에 달려 있어 저장할 때의 답이 쿠킹할 때와 다를 수 있고, 열을 더하면 모든 레벨을 다시 저장해야 한다.
- 조명이나 navigation 자료만 들고 Actor가 없는 셀은 견주지 않는다. 쿠킹이 그런 셀을 만들지만 굽기는 그 셀을 모른다.
- Warning은 셀마다 내지 않고 레벨마다 한 줄에 수와 앞의 세 이름을 적는다. 쿠킹 설정 `failOnStaleHlod`(기본 거짓)를 켜면 Warning 대신 실패한다. 내보낼 판을 만들 때 쓴다.
- 낡음은 레벨을 쿠킹할 때만 본다. 앞 쿠킹의 결과를 그대로 쓰는 레벨은 보지 않으므로 이 설정을 레벨의 쿠킹 키에 넣는다(5.5절). 넣지 않으면 Warning으로 한 번 쿠킹한 뒤 설정을 켜도 낡은 레벨이 그대로 나간다.
- 경고와 `failOnStaleHlod`의 실패는 진단 `HlodOutOfDate` 하나다. 다른 레벨의 자료를 가리키는 것도 그렇다. `neverCook`으로 뺀 결과는 낡은 것이 아니므로 `NeverCookReferenced` 경고이고 실패하지 않는다.
- HLOD 레벨만 뺐는지도 레벨의 쿠킹 키에 든다. 쿠커가 거쳐 간 에셋의 제외된 Soft 의존까지 적는다(AssetSystem 10.2절).
- 소스 셀이 없어져 뺀 Actor만 쓰던 파생 에셋은 싣지 않는다. 주 레벨의 참조로 옮기면 늘 로드되기 때문이다.
- 셀 행의 해시(`HashHlodSourceRows`)와 격자 정하기(`PlanHlodGrids`)는 `WorldStreamingEditor`의 순수 함수다. 굽기와 쿠킹이 같은 함수를 불러야 비교가 맞는다. 쿠킹은 Actor 표의 (소스 격자, 단계, 층)으로 격자를 다시 정해 본다.
- 레벨에 `defaultHlodLayer`가 있는데 한 번도 굽지 않았으면 Info 한 줄이다. 작업 중인 레벨에서 흔한 일이라 경고로 두지 않는다.

## 5.5 쿠킹 키와 대상

- 레벨 쿠킹 키에 `LevelHlodData`와 HLOD 레벨의 패키지 지문을 넣는다. 다시 구우면 레벨이 다시 쿠킹된다. 안쪽 레벨의 지문을 넣는 길([월드 스트리밍](../WorldStreaming/03-Cook.ko.md) 3.8절 7)을 함께 쓴다.
- `hlodData`가 있는 레벨(태그 `Hlod.LevelData`)의 키에는 `failOnStaleHlod`도 넣는다. 처리기가 `WriteSettingsKey`에서 쓴다. 머티리얼 처리기가 렌더 경로를 넣는 길과 같다. HLOD가 없는 레벨의 키는 그대로다.
- 무엇을 쿠킹할지는 쿠킹을 시작하기 전에 에셋 색인의 간선만 보고 정해진다. 그래서 간선마다 규칙(`CookDependencyRule`)을 정한다. 자료와 HLOD 레벨은 거쳐 가기만 하고(자기 패키지는 만들지 않는다) 그 너머의 메시·텍스처·머티리얼이 대상이 된다. 스트리밍 레벨의 조명 자료가 쓰는 길과 같다.

| 간선 | 규칙 |
|---|---|
| 스트리밍 레벨 → `hlodData`, 클라이언트 프로필 | `Through` |
| 스트리밍 레벨 → `hlodData`, 서버 프로필 | `Skip` |
| 스트리밍을 켜지 않은 레벨 → `hlodData`, 이 레벨의 것이 아닌 `hlodData` | `Skip` |
| `LevelHlodData` → `hlodLevel` | `Through` |
| `LevelHlodData` → 층, 월드 층, `assets` | `Skip` |
| HLOD 레벨 → 메시·머티리얼 | 보통 레벨의 규칙 그대로(Hard라서 대상) |

- **디렉터리 규칙.** 프로젝트가 `alwaysCook`에 `/Game/Maps/`처럼 디렉터리를 적으면 그 안의 모든 에셋이 간선과 무관하게 대상이 된다. HLOD의 결과도 그 안에 있다. 그대로면 자료와 HLOD 레벨이 패키지로 나가고, 서버 쿠킹에도 HLOD 레벨과 그 메시가 실린다. 지금 쿠커는 소유자의 간선이 `Skip`인 에셋을 이 규칙에서 뺀다. 셋을 더한다(R4, `IsRuleRootExcluded`).
  - 소유자의 간선이 `Through`인 에셋도 뺀다. HLOD 레벨의 소유자는 자료이므로 빠진다. 메시·텍스처·머티리얼은 자료의 `assets` 간선이 `Skip`이라 이미 빠지고, 클라이언트에서는 HLOD 레벨을 거친 간선으로 든다.
  - 처리기가 "이 에셋은 뿌리가 되지 않는다"고 답할 수 있게 한다. `LevelHlodData`와 `HlodLayerAsset`이 쓴다. 자료는 자기가 소유자이고 층은 사람이 만들어서 `ImportOwner` 간선이 없다.
  - 소유자가 **다른** 에셋이고, 그 소유자가 도구가 만든 것(색인의 `importRecord.generated`)인데, 소유자의 어느 간선도 이 에셋을 가리키지 않으면 뺀다. 자기가 소유자인 에셋(`LevelHlodData`, Ignis의 조명 자료)은 이 규칙을 보지 않는다. 실패하거나 멈춘 굽기가 남긴 에셋, 확정하지 못한 HLOD 레벨, 지우지 못한 옛 에셋이 그렇다. 빼지 않으면 클라이언트와 서버에 모두 실린다. 굽기가 빈 자료를 먼저 저장하므로(3.6절의 1) 굽기가 남긴 에셋에는 늘 소유자가 있다.
  - 소유자가 없거나 읽지 못했으면 빼지 않는다. 참조 기록에는 소유자의 id만 있어, 소유 메시를 지운 임포트 텍스처와 가릴 수 없다. 그런 텍스처는 게임이 쓸 수 있다. 에디터에서 폴더째 복사한 HLOD 결과도 소유자가 없어 함께 나간다. 아무 레벨도 쓰지 않는 사본이고, 사람이 지운다.
- 이 판정은 디렉터리만이 아니라 PrimaryAsset 규칙으로 닿은 뿌리에도 걸린다. 목표 크기의 자료는 간선이 약 240,000개라, 소유자마다 간선 표를 한 번만 만든다.
- 간선의 타입은 색인에서 알 수 없으므로 태그로 가린다. `LevelAsset`은 `Hlod.LevelData`, `LevelHlodData`는 `Hlod.HlodLevel`을 적는다.
- 대상이 먼저 정해지므로, 5.1절 6에서 뺀 `HlodActor`의 에셋도 다시 구울 때까지 함께 나간다. 쿠킹 보고에 그 수와 byte를 적는다.
- 서버 쿠킹에는 HLOD 셀도 에셋도 없다. 보통 셀의 번호는 클라이언트와 같다.

## 5.6 콘텐츠 해시

레벨의 콘텐츠 해시(`HashLevelContent`)는 접속할 때 서버와 클라이언트가 같은 레벨을 쓰는지 견주는 값이고, 쿠킹 대상이 달라도 같아야 한다([게임 네트워킹](../GameNetworking/05-Session.ko.md)). 지금은 모든 셀의 본문을 넣는다. `hlod` 셀은 서버에 없으므로 뺀다.

- 해시에 넣는 셀의 수도 `hlod`가 아닌 셀만 센다. 그래서 HLOD가 없는 레벨의 해시는 지금과 같고, 해시의 형식 번호를 올리지 않아도 된다.
- 클라이언트의 HLOD가 서버의 것보다 낡았거나 새것이어도 접속된다. HLOD는 그림일 뿐 게임의 상태가 아니다.
