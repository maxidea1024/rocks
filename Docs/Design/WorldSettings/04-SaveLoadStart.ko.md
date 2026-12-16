# WorldSettings — 4. 저장·열기·시작

[목차](README.ko.md)

## 4.1 새 레벨

- `LevelAssetsEditor::NewLevelAsset`(빈 Level 인코딩 — 레벨 패키지 3장 LP3c)과 편집기 새 레벨(Strata File > New Level)이 만드는 Level은 설정 클래스(2.6절)의 WorldSettings 하나를 `actors` 0번에 갖는다. 기본값 그대로다. UE `InitializeNewWorld`와 같다. `NewLevelAsset`은 설정 클래스 TypeId(마지막 인자 `worldSettingsType` — 비면 `WorldSettings`, `WorldDesc::worldSettingsType`과 같은 규칙)와 그것을 아는 TypeRegistry를 받는다(2.6절). 파생 아님·추상·등록 안 됨은 `InvalidArgument`다. 편집 World의 `World::CreateLevel`도 같다(2.3절).
- World 없는 임시 Registry의 편입 전 Level에 만드는 길은 World 정적 함수 `World::AddNewLevelWorldSettings(registry, access, level, worldSettingsType) → Result<ObjectHandle>`다(Level·Actor 비공개 필드를 쓰므로 World 멤버 — 생성 문맥으로 Actor와 선언 subobject를 만들고, 새 Entity Guid·label `WorldSettings`를 둔 뒤 `actors` 0번에 끼운다. Level이 이미 WorldSettings를 가지면 `AlreadyExists`).
- 편집기 설정: `EditorAssetSessionConfig::worldSettingsType`(새 레벨)과 `EditorLevelSessionConfig::worldSettingsType`(편집 World의 `WorldDesc::worldSettingsType` — 수리·`CreateLevel`의 클래스)이다. 비면 `WorldSettings`다. 셸이 프로젝트 설정 클래스를 풀어 둘에 넣는 일은 WT4(요청 WTR1)다.
- 새 레벨·`CreateLevel`의 WorldSettings 생성은 트랜잭션 밖이다(undo로 지울 수 없다 — 2.5절 표).
- label은 `WorldSettings`, Entity Guid는 다른 Actor와 같은 규칙으로 새로 만든다(WorldEditing 2.3절). UE가 이름을 클래스 이름으로 고정하는 것(복제 이름 맞춤)은 Rocks에서 Entity ID가 맡는다(4.7절).

## 4.2 저장 검사

- `ValidateLevelForSave`(레벨 패키지 6.4절)에 규칙 하나를 더한다: Level은 WorldSettings를 정확히 하나 가지며 그것이 `actors` 0번이다. 검사 자리마다 결과:
  - 저장(`SaveLevel`)·쿠킹(쿠커): `InvalidArgument`(진단: Level 이름, 찾은 수, 0번 형). 편집기에서는 편집 수리(2.5절)와 `CreateLevel`이 늘 이 상태를 만들므로 이 오류는 수리를 거치지 않은 길(도구가 만든 본문 등)의 버그를 잡는다.
  - 쿠킹 본문 로드(`CookedLoad` — `AdoptLevelBody`가 Commit 뒤·편입 전에 돌린다): 위반마다 Error 뒤 `CorruptData`(기존 규칙 그대로 — 쿠커가 막았으므로 생기면 손상이다). 게임은 수리하지 않는다(2.5절). 게임에 등록되지 않은 설정 클래스(쿠킹과 런타임의 타입 집합이 어긋남)는 모르는 타입 건너뛰기(레벨 패키지 LP9)로 그 Actor가 빠져 `MissingWorldSettings` → `CorruptData`다 — 조용히 기본 WorldSettings로 바꿔 열지 않는다(의도한 동작).
  - Tryout 복제 검사(`TryoutLevelCopy`): `InvalidArgument`(기존 규칙 그대로 — 편집 레벨이 이미 수리됐으므로 생기면 버그다).
- 저장은 `actors` 순서를 값으로 지키므로(레벨 패키지 2.3절) 0번 규칙으로 같은 값이면 같은 byte다.

## 4.3 편집 열기·게임 로드·Tryout

| 길 | 주 Level | 수리(2.5절) | 그 밖 |
| --- | --- | --- | --- |
| 편집기 `OpenLevel`(LP3) | 참 | 함(`LevelBodyAdoptChecks::repairWorldSettings` — 편입 전) — 고쳤으면(`created`·`removed`·`replacedClass`) Warning과 레벨 dirty. `movedToFront`만이면 dirty만(저장 byte가 바뀐다). 편집 열기 손실 금지 규칙(레벨 패키지 6장)과 다르다: 수리는 내용을 잃지 않고 고쳐 다시 저장하라는 것이고, UE도 고쳐서 연다 | 클래스 교체에서 버린 필드가 있으면(`droppedFields > 0`) 읽기 전용으로 연다(값을 잃은 채 저장되지 않게). Warning에 두 길(설정 클래스를 되돌림·읽기 전용을 풀고 그대로 저장)을 적는다 |
| 런타임 `LevelLoader`(LP5) | `LevelLoadOptions::main`(맵이면 참 — 4.4절, 레벨 인스턴스·스트리밍이면 거짓) | 안 함 — 쿠킹 검사가 위반을 `CorruptData`로 막는다(4.2절, UE 쿠킹 게임도 수리하지 않는다) | — |
| Tryout 복제(`AdoptTryoutLevel`) | 참 | 안 함 — 복제 검사가 `InvalidArgument`로 막는다(4.2절. 편집 레벨은 열 때 이미 수리됐다) | 복제 본문에 편집 WorldSettings 값이 그대로 실린다(UE PIE 복제와 같다) |
| 시험·도구의 `AdoptLevel` | 호출자가 정함 | 안 함(편집 World 시험은 `RepairLevelWorldSettings`를 직접 부를 수 있다) | 비주 Level은 WorldSettings가 없어도 된다(2.3절) |

## 4.4 맵 열기 순서(Director 선택)

UE `LoadMap`은 맵 패키지 읽기(동기) → `InitWorld`(편집기 빌드면 수리) → `SetGameMode`(WorldSettings `DefaultGameMode`) → `InitializeActorsForPlay`(배치 Actor 초기화) 순서다. GameMode는 배치 Actor 초기화 전에 만들어지고, 그때 맵 WorldSettings는 "읽혔지만 초기화 전"이다. Rocks `OpenWorldNow`는 Director(21.2절 6단계) 뒤 populate(7단계)가 맵을 읽고 편입까지 한 번에 하므로 Director가 맵 WorldSettings를 볼 수 없다(1.3절). 이렇게 바꾼다(WTD4):

1. **`PreparedLevel`**(LevelAssets, move-only): Commit했고 검사를 마친 편입 전 본문 하나를 소유한다 — Level root(`RootRef<Object>`), 편입 옵션(`LevelAdoptOptions` — `keepAlive` lease·`clustered`·`levelAsset`·`main`, navigation byte는 `PreparedLevel`이 쥔 사본을 가리킨다), 검사 구성(`LevelBodyAdoptChecks`), 수리 결과(`LevelWorldSettingsRepair`). 본문 stage는 쥐지 않는다(Commit 뒤에는 배치 펼치기·`ApplyLevelExpandedReferences`가 Level 레코드의 값만 쓴다 — 개정 5에서 코드로 확인). 쿠킹 componentData는 prepare 안 콜백에서 이미 적용했다. `Level()`로 handle을 내준다. 소멸하면(편입하지 않고) 자기 Level에 걸린 주 예약을 풀고(`World::ReservedMainLevel()`이 그 Level이면 `ReleaseMainLevelReservation` — 회수될 Level의 WorldSettings가 유효 것으로 남지 않게), root·lease를 놓고 객체는 GC가 회수한다. 이동 대입도 먼저 쥔 것을 같은 꼴로 놓는다. World 생성 허가는 쥐지 않는다(prepare가 Commit 뒤 놓는다 — World `Shutdown`이 Busy가 되지 않게). World 파괴 전에 놓아야 한다(Level root가 World registry를 가리킨다).
   - `PrepareLevelBody(allocator, world, stage, options, checks, loaded) → Result<PreparedLevel>`: 지금 `AdoptLevelBody`의 앞 절반(허가 → `JoinLevelCluster` → `CommitLevelBody` → 쿠킹 검사 → 편집 수리 → 허가 놓기 → `loaded` 콜백 — 콜백은 지금처럼 허가 밖이다).
   - `AdoptPreparedLevel(world, PreparedLevel&&) → Result<LevelAdoption>`: 뒤 절반(`World::AdoptLevel` → 배치 펼치기 → 참조 되살리기). `AdoptLevelBody`는 두 함수를 잇달아 부르는 것이 된다(동작 같음).
   - 쿠킹 맵은 `LevelLoader::PrepareLevelNow(levelRef, LevelLoadOptions) → Result<PreparedLevel>`로 같은 단계(에셋 준비 → 본문 읽기 → 해석 → 검증 → componentData 적용)를 호출 스레드에서 끝까지 돌린다(UE `LoadMap`이 맵 패키지를 동기로 읽는 것과 같다 — 비동기 `RequestLevel`과 같은 단계 함수를 쓴다). `LevelLoadOptions::main`을 더한다.
2. `MapDesc`에 `prepare`(함수 포인터 + context, `Result<PreparedLevel>(World&, void*)`)를 더한다. populate는 prepare가 돌려준 `PreparedLevel`을 받아(`MapDesc::populate`의 새 인자 `PreparedLevel*` — prepare가 없으면 null) `AdoptPreparedLevel`로 주 Level 편입한다. prepare가 비었거나 주 편입이 아닌 것을 돌려주면, populate가 편입을 빠뜨리면(성공 뒤에도 prepared가 차 있거나 그 Level이 주 Level이 아님), prepare만 있고 populate가 없으면 `InvalidArgument`로 열기가 실패한다(Error 한 줄 — `OpenWorldNow`가 대신 편입하지 않는다. Tryout처럼 편입 앞뒤에 자기 일을 하는 populate가 있어 편입은 populate 몫이다 — 엔진 런타임 18.5절).
3. `OpenWorldNow` 순서: World 생성·Initialize(5단계) → **prepare → `ReserveMainLevel(prepared.Level())`** → Director 선택·spawn(6단계) → populate 편입(7단계) → Login(8–9) → BeginPlay(10).
4. **Director 클래스 우선순위**(UE `GameInstance.cpp:1525–1603` — 엔진 런타임 19.1·19.3절을 함께 고친다, 6.5절):
   1. 여는 쪽 지정: `MapDesc::directorType`(코드가 여는 맵의 지정 — UE URL `?Game=`과 같은 자리로 맵 값을 덮는다). URL `?Game=` 별칭은 19.3절대로 후속이고 생기면 이 자리다.
   2. 유효 WorldSettings `directorOverride`(UE `DefaultGameMode` — 맵 값).
   3. 맵 접두 별칭(후속 — 19.3절): 앞 둘이 비었을 때만.
   4. 프로젝트 기본(`defaultDirectorType` — 시작 때 `MapsSettings`에서 해석, 전용 서버면 `globalDefaultServerDirector`가 차 있으면 그것 — 40장).
   5. 모두 비면 `GameDirector`. 이때는 GameInstance `OverrideDirectorType`을 부르지 않는다(UE `:1594–1603` — raw `AGameModeBase`로 떨어진 경우에는 `OverrideGameModeClass`를 부르지 않는다). 1–4에서 정했으면 부른다.
   - 고른 형이 `GameDirector` 파생이 아니면 Error 한 줄 뒤 맵 열기 실패 `InvalidArgument`(지금 `SpawnDirector`·ERD134와 같은 코드. 조용히 다음 순위로 내려가지 않는다 — WTD7. UE는 `TSubclassOf`가 형을 보장한다).
5. 예약 동안 유효 WorldSettings는 맵의 것이다(2.4절). Director `InitGame`·GameState·Director `OnAwake`가 WorldSettings를 읽으면 맵 값을 본다(UE와 같다).
6. prepare가 없는 `MapDesc`(Sandbox 손 populate·시험)는 지금 순서 그대로이고 유효 WorldSettings는 persistent Level의 것이다. populate가 레벨을 `main = true`로 편입하면 그때부터 그 레벨의 것이다(Director override는 늦어 쓰이지 않는다 — prepare를 쓰라는 Warning 한 줄: `MapDesc <이름> adopted a main level without prepare; its directorOverride was not used`. Director를 만들지 않은 World·Client, 여는 쪽 지정 `directorType`이 있는 맵, override가 null이면 내지 않는다).
7. 실패 정리 순서:
   - prepare 실패: `PrepareLevelBody`·`PrepareLevelNow`가 이미 만든 것을 놓고(허가는 그 안에서 놓는다) `Prepare` 단계 실패로 World를 정리한다(지금 populate 실패와 같다).
   - Director 실패·populate 실패: (1) `ReleaseMainLevelReservation`(`PreparedLevel` 소멸이 자기 예약을 풀므로 생략해도 같다) → (2) `PreparedLevel` 소멸(root·lease 놓기 — 편입 전 객체는 GC가 회수) → (3) 지금 실패 경로대로 Director·World 정리(`DestroyWorld`). 허가는 prepare가 이미 놓았으므로 `Shutdown`이 Busy가 되지 않는다.
8. Tryout(`TryoutSession`)은 prepare = 복제 본문 준비(`PrepareTryoutLevel` — `PreparedLevel`), populate = 편입(`AdoptPreparedTryoutLevel`)으로 나눈다(요청 WTR2 — Strata 40.20절 TRP1). prepare는 본문이 편집 World의 주 Level일 때(`TryoutLevelBody::main`)만 단다 — 맵 열기는 prepare가 주 Level을 주어야 하고, 주가 아닌 본문은 populate가 바로 편입한다(`AdoptTryoutLevel` — 유효 WorldSettings가 바뀌지 않아 override도 쓰지 않는다). 게임 실행 파일의 기본 맵 populate(엔진 런타임 40장 — 아직 없음)도 `PrepareLevelNow`·`AdoptPreparedLevel`로 만든다.

## 4.5 하위 레벨·레벨 인스턴스

- 하위 레벨을 편입해도 유효 WorldSettings는 바뀌지 않는다. 그 레벨의 WorldSettings는 편집 World면 열 때 수리를 받고(저장 일관성 — 2.5절), 등록되지만 소비자는 보지 않는다.
- 편집기에서 하위 레벨을 "현재 레벨"로 편집하는 기능(UE Levels 창)이 생기면, World Settings 패널은 여전히 유효(주 Level)의 것을 보인다(UE `GetWorld()->GetWorldSettings()`와 같다).

## 4.6 쿠킹

- WorldSettings는 다른 Actor처럼 본문에 실린다. EditorOnly 필드(`lightBakeSettings` 등)는 쿠킹 구성 레코드에서 빠진다(레벨 패키지 2.3·6.4절의 기존 규칙). 쿠커가 4.2절 검사로 위반 본문을 막고, 로드는 `CookedLoad` 검사로 다시 본다.
- 서버 프로필도 같다(WorldSettings는 서버에 필요한 값 — Director·중력·KillZ — 을 갖는다).

## 4.7 네트워크

- UE WorldSettings는 복제되고 늘 관련 있다(`bReplicates`·`bAlwaysRelevant`). 복제 필드는 transient 상태(배율·현재 중력·pause 주체)와 Nanite 설정이다(1.2절).
- Rocks: 그 상태를 가진 시스템(3.2절 "상태" 행)이 각자 복제한다. WorldSettings Actor 자체의 복제 여부와 Entity ID로 서버·클라이언트 짝을 맞추는 규칙은 Networking 문서가 정한다(요청 WTR4 — 6.5절). 그 전까지 클라이언트·서버는 같은 레벨 패키지를 읽으므로 저장 값은 같다.
