# 5. 쿠킹

## 5.1 흐름

스트리밍 레벨의 쿠킹(`LevelCookProcessor`)은 지금 레벨 인스턴스를 합치고(`EmbedLevelInstances`) 셀을 나눈다(`SplitLevelForStreaming`). HLOD는 그 뒤에 이어진다.

1. 보통 행으로 셀을 나눈다. 지금과 같다.
2. 셀마다 id를 만든다(5.2절).
3. `LevelHlodData`를 연다. 레벨이 가리키지 않으면 여기서 끝이다.
4. HLOD 레벨의 본문을 임시 Registry에 풀고, `HlodActor`와 그 Component 자료를 바깥 레벨로 옮긴다. entity id는 그대로다. `HlodActor`는 다른 Actor를 참조하지 않고 Level Script도 배치도 없어서, 레벨 인스턴스를 합칠 때처럼 id를 다시 유도할 필요가 없다. 그렇지 않은 본문이면 `CorruptData`다.
5. 단계 0부터, 소스 셀이 있는 `HlodActor`만 남기고, `HlodActorRecord`의 소스 상자와 월드 층으로 만든 행을 HLOD 격자로 나눈다. 새 셀에도 id를 만든다. 다음 단계가 그 id를 본다.
6. 새 셀을 셀 표 뒤에 잇는다. `hlod`는 참이다.

단계마다 나누기를 따로 부르는 것은 다음 단계의 소스 셀이 앞 단계의 셀이기 때문이다. `HlodActor`는 서로 참조하지 않고 격자도 겹치지 않아, 따로 나눠도 함께 나눈 것과 결과가 같다.

공간 로드가 아닌 HLOD 격자의 `HlodActor`는 월드 층이 없으면 주 본문에, 있으면 위치 없는 셀에 든다. 지금 나누기의 규칙 그대로다.

## 5.2 셀 id

```
셀 id = DeriveGuid(StreamingCellDomain, hash(
    격자 이름, cellSize, origin, is2D, 공간 여부, 단계, x, y, z, 월드 층 에셋 id들(정렬)))
```

- 셀 번호는 셀이 하나만 생기거나 없어져도 밀리고, 이름의 층 번호는 설정의 층 순서를 바꾸면 달라진다. 그래서 둘 다 쓰지 않는다.
- 격자의 크기나 원점이 바뀌면 같은 칸 번호가 다른 땅이므로 id도 달라진다.
- `StreamingCellRecord::id`와 `StreamingCellInfo::id`로 모든 스트리밍 레벨에 둔다. 만드는 함수는 `LevelStreamingSplit`에 하나고 굽기와 쿠킹과 Tryout이 함께 쓴다.

## 5.3 쿠킹한 레벨의 격자

런타임은 지금 셀의 격자 번호로 `WorldStreamingSettings`의 격자를 찾는다. HLOD 격자는 설정에 없을 수 있으므로(자동 격자) 쿠킹이 쓴 격자를 레벨에 적는다.

- `LevelAsset::hlodStreamingGrids`(ReadOnly, `Array<StreamingGrid>`): `LevelHlodData::grids` 가운데 셀이 하나라도 있는 것. 격자 번호는 `GridCount() + i`다.
- `StreamingCellSource`에 `MakeHlodGrids`를 더하고 `StreamingCellIndex::Build`는 설정의 격자 뒤에 그것을 잇는다.
- 셀 격자는 굽던 때의 값이다. 굽고 나서 레벨 설정의 HLOD 격자를 고치면 다시 구울 때까지 옛 값이 쓰이고, 낡음 경고가 나온다.

스트리밍 소스의 `targetGrids`는 격자 이름을 그대로 견준다. `Main`만 고른 소스는 `Main:Hlod0`을 읽지 않는다. UE와 같다(`WorldPartitionStreamingSource.h:167`). 미리 읽기용 소스가 먼 대신까지 읽지 않아 알맞다.

`StreamingCellRecord`의 이미 있는 칸은 다음 값이다: `hlod` 참, `blockOnSlowStreaming` 거짓, `clientOnlyVisible` 참, `navigationData` 비움, `baseNavigation` 참, `lightingPart`·`lightingVolume` 비움. 볼륨 라이트맵 벽돌과 navigation 묶음은 보통 셀에만 놓는다.

## 5.4 낡은 결과

쿠킹은 HLOD를 굽지 않는다. 대신 어긋남을 알린다.

| 상태 | 알아내는 법 | 하는 일 |
|---|---|---|
| 소스 셀이 없어짐 | 5.1절 5 | 그 `HlodActor`를 뺀다. Warning |
| 구운 뒤 생긴 셀 | `cells`에 없는 공간 셀 | 대신이 없는 채 쿠킹한다. Warning |
| 셀의 Actor가 오감 | `HlodCellRecord::rows`가 지금 행의 해시와 다름 | 결과를 그대로 쓴다. Warning |
| 메시나 머티리얼의 내용만 바뀜 | 알아내지 않음(모든 에셋을 읽어야 함) | `bake-hlod --check`가 찾는다 |
| 자료나 HLOD 레벨이 손상됨, 가리킨 파일이 없음 | 열기 실패 | 쿠킹 실패. Error |

Warning은 셀마다 내지 않고 레벨마다 한 줄에 수와 앞의 세 이름을 적는다. 쿠킹 설정 `failOnStaleHlod`(기본 거짓)를 켜면 Warning 대신 실패한다. 내보낼 판을 만들 때 쓴다.

레벨에 HLOD 층을 쓰는 Actor가 있는데 한 번도 굽지 않았으면 Info 한 줄이다. 작업 중인 레벨에서 흔한 일이라 경고로 두지 않는다.

## 5.5 쿠킹 키와 대상

- 레벨 쿠킹 키에 `LevelHlodData`와 HLOD 레벨의 패키지 지문을 넣는다. 다시 구우면 레벨이 다시 쿠킹된다. 안쪽 레벨의 지문을 넣는 길(3.8절 7)을 함께 쓴다.
- `LevelHlodData`와 HLOD 레벨 자체는 쿠킹 대상이 아니다. 레벨 처리기가 `hlodData`의 간선을 "따라가지 않음"으로 판정한다.
- HLOD Actor의 메시·텍스처·머티리얼은 셀의 `assets`로 들어가 보통 셀처럼 쿠킹된다. 빠진 `HlodActor`의 에셋은 아무도 가리키지 않아 나가지 않는다.
- 전용 서버 타깃의 쿠킹은 5.1절 3 이후를 하지 않는다. 셀도 에셋도 없다. 서버와 클라이언트의 보통 셀 번호와 id는 같다. HLOD 셀이 늘 표의 뒤에 있기 때문이다.
