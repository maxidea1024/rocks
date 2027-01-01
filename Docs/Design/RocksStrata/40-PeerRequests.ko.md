## 40. 다른 세션 요청(편집 World subsystem·native 부가 byte)

상태: 개정 50(2026-12-28 — `TransactionHistory::HasOpenEdit`, 40.16절 1). 개정 49(2026-12-28 — 가상 텍스처 VT7a: 열린 World의 실행 취소 기록 `OpenHistory`, 40.19절 1). 개정 48(2026-12-25 — 지형 TN11e2: 편집 World 서비스의 `suspended`, 40.19절 3). 개정 47(2026-12-24 — 지형 TN12b1: 기록 Spawn과 Component 추가를 목록으로, 40.15절 8). 개정 46(2026-12-24 — 지형 TN10a3: Interactive 시작 값이 강한 참조 필드도 담는다, 40.9절 4). 개정 45(2026-12-24 — 기능 모듈의 명령은 55장, 40.14절 2). 개정 44(2026-12-17 — WSP1 세부를 41장으로, 40.4절 WSP1 행). 개정 43(2026-12-17 — Sparks EI6f3b2가 셸 원천 함수 `ShellTagSources`를 SparksDictionaryExport `SparksConfigSources`로 옮긴 사실, 40.12절 2). 개정 42(2026-12-17 — TRP1a 리뷰 반영 40.20절 1·3: `PrepareTryoutLevel`도 binder를 받음(LevelPackage 3.7절 LP8b — 개정 17), 주 예약은 prepared가 주 Level일 때만, 쿠킹 본문 검사 위반은 CorruptData, 동등성 시험은 같은 본문을 한 번에 편입한 World와 견줌). 개정 41(2026-12-16 — Ignis WTR2 세부 40.20절: Tryout 본문 prepare·편입 나눔 `PrepareTryoutLevel`·`AdoptPreparedTryoutLevel`(TRP1a — Strata), TryoutSession의 `MapDesc` prepare·populate 연결은 Ignis WT3(TRP1b)). 개정 40(2026-12-16 — WA2 리뷰 반영 40.19절 2·4·5: 패키지 닫기 알림은 늘 모았다가 다음 바깥 호출에서 전달(닫는 중 다시 열지 않게), Add 실패도 모은 알림을 전달, 알림 고리 상한 `MaxNoticeRounds`, 목록 복사 실패의 한계, 콜백 안 레벨 저장 Fatal). 개정 39(2026-12-16 — 지형 TNR23 2·3과 집합 읽기 접근, 단계 WA2, 세부 40.19절: `EditorWorldServices::AssetPackages`, 패키지 변경 알림 `packagesChanged`·`NotifyPackagesChanged`·`EditorWorldAssetNotices`, 프레임 처리 `tick`·`Tick`, `Finalized` 통지에 패키지 목록). 개정 38(2026-12-16 — WA1 리뷰 반영 40.18절 4·5: 레벨 열기가 실패하면 그 열기 중 연 패키지도 닫힌다, 시험은 자리마다 닫은 패키지를 새로 열고 레벨이 아닌 에셋을 연다, 없는 id는 진단 None). 개정 37(2026-12-16 — 지형 TNR23 접수, 단계 WA1, 세부 40.18절: 편집 World 서비스의 에셋 열기 `EditorWorldServices::OpenAsset`, ended 안 Busy, 연 패키지는 집합이 쥔다). 개정 36(2026-12-16 — PS1 리뷰 반영 40.17절 1·2·4: hook 뒤 재검사는 hook 전 상태와 견줌, 서비스 콜백 안 저장 Fatal, 구간 Busy 조건에 객체 교체·열린 편집, 구간 안에서 연 편집이 남으면 Fatal, 구간보다 먼저 끝나는 기록부 Fatal, 시험 보강). 개정 35(2026-12-16 — PS1 구현 맞춤 40.17절 2·4: 구간 안에서는 `CheckIdle`도 거짓, 시험 목록 정리). 개정 34(2026-12-16 — EW1 리뷰 반영 40.16절 4·5: 목록 소멸 때 남은 등록은 Fatal, started 동안 세션은 열리는 중, 놓는 길에 `ClosePackage`, 시험 보강). 개정 33(2026-12-16 — 지형 TNR18 접수, 단계 PS1, 세부 40.17절: 서비스 저장 전 함수 `saving`, 기록 없는 편집 구간 `UnrecordedEditScope`, `HasPackageTracker()`). 개정 32(2026-12-16 — Ignis WTR1·WTR2 접수, 단계 WSP1·TRP1 — 세부는 착수 때). 개정 31(2026-12-16 — TC1 리뷰 반영 40.16절 1·5: 통지가 남긴 열린 편집·준비 구간·배타 상호작용도 Fatal, 확보 자리는 통지 전에 비움, Cancel은 id 검사 뒤 Busy, 열린 Interactive 편집 중 값 편집 규칙, 시험 보강). 개정 30(2026-12-16 — 지형 TNR21 접수, 단계 TC1·EW1, 세부 40.16절: Transaction 닫기 직전 통지 `TransactionClosingListener`, `TransactionHistory::Limits()`, 편집 World 서비스 목록 `EditorWorldServices`). 개정 29(2026-12-16 — DS1 리뷰 반영 40.15절: 위반 편집의 패키지도 바뀜 알림, 준비 구간에선 Undo 출처 편집도 위반, 확보한 기록 자리 경로도 Busy, 미룬 비우기는 진입점 끝, 시험 보강). 개정 28(2026-12-16 — DS1 세부 40.15절: 준비 단계가 있는 기록 Spawn `SpawnActorRecorded(…, SpawnPrepare)`, 준비 구간의 기록 진입 Busy). 개정 27(2026-12-16 — Localization LZ5a2d2b·지형 TNR22 접수, TS1 세부 40.14절: Strata 명령 모드 `--run=text-sync`). 개정 26(2026-12-16 — RM1 교차검증 반영: 15장 개정 8·18장 개정 20·ChangeNotification 개정 25, ended 처리와 셸 순서는 Sparks 32.102·32.106 S2에 알림). 개정 25(2026-12-16 — RM1 세부: 15장 15.13절·18장 18.4절·ChangeNotification CN-D32). 개정 24(2026-12-16 — SO1 리뷰 반영, 40.13절 5: 준비 때 lost를 정하지 않음, 자리 검사, 기록 없는 삭제의 바깥 참조 거부). 개정 23(2026-12-16 — SO1 세부, 40.13절: 일반 하위 객체 기록 생성·삭제, 있음 고정). 개정 22(2026-12-16 — LevelPackage TNR13a: 용도 `LevelSave`와 노드 하나용 함수, 40.8절 1). 개정 21(2026-12-16 — SN1b 리뷰 반영: `tagFiles`도 원천, 셸 시작 뒤 C++ 태그 한계, 시험 목록, 40.12절). 개정 20(2026-12-16 — SN1b 구현 세부: 결합 확인 `IsNativeTagsBound`, 원천 함수 `ShellTagSources`, 실패 알림 시점, 40.12절). 개정 19(2026-12-16 — 지형 TNR20 접수: 일반 하위 객체 기록 생성·삭제, 단계 SO1, 40.1절·40.4절). 개정 18(2026-12-16 — SN1a 리뷰 반영: 바깥 pool은 열린 pool·한도 없음을 검사, `HostSettingsOptions::names` 한도, 셸 pool 한도, 시험 범위 정정, 40.12절). 개정 17(2026-12-16 — SN1 세부, 40.12절: 공용 이름 pool·셸 태그 사전, SN1a·SN1b). 개정 16(2026-12-16 — 지형 TNR19 접수: EQ1 `EditQuery::origin`, 40.11절. Sparks 32.103 몫을 RM1·SN1 행에 더함. TNR17은 지형이 쓰지 않게 됨 — EF1은 범용 기반으로 남김). 개정 15(2026-12-16 — OS1 리뷰 반영: Shutdown 실패 원인 Fatal, 끝 hook 재진입 Fatal, Add 포인터 형, 시험 보강, 40.10절). 개정 14(2026-12-16 — Sparks f3-D3: 편집 World 끝 hook `EditorLevelSessionConfig::worldEnded`, 40.10절). 개정 13(2026-12-16 — OS1 세부, 40.10절). 개정 12(2026-12-16 — Sparks EI6f3 요청 접수: OS1·RM1 단계, 40.1절·40.4절). 개정 11(2026-12-16 — EF1 리뷰 반영: Interactive kind 계약, 관찰자 사실, Busy 범위, 시험 보강, 40.9절). 개정 10(2026-12-16 — EF1 세부, 40.9절). 개정 9(2026-12-16 — NP2 리뷰 반영: 노드는 Tryout에 실리는 본문 노드에서 고름, 이름 경로 되찾기 확인, 40.8절). 개정 8(2026-12-16 — NP2 세부, 40.8절). 개정 7(2026-12-16 — NP1 리뷰 반영: 짝은 같은 클래스 선언, 되살리기는 등록 전에 읽음, native 실패는 구조 실패와 따로). 개정 6(2026-12-16 — NP1 세부, 40.6절). 개정 5(2026-12-16 — WS1 리뷰 반영: ComponentAssetLoader·BodyMaterialResolver 기본 판정, 40.2절 순서, 공용 pool 후속 SN1. 지형 TNR17 접수, 단계 EF1). 개정 4(2026-12-16 — WS1 구현: Audio는 둘 다, BodyMaterialResolver는 게임 전용, 호스트 폐포 사실, 편집 World 이름 pool). 개정 3(2026-12-15 — WS1 세부, STD221). 개정 2(2026-12-15 — 지형 답: 시작 묶음 요구). 개정 1(2026-12-15 — 지형 TNR14·TNR15 접수, 방향과 단계만. 세부는 단계 착수 때 이 장에 먼저 적는다).

### 40.1 받은 요청

| 번호 | 보낸 쪽 | 내용 | 필요한 때 |
|---|---|---|---|
| TNR14 | 지형([Terrain](../Terrain/README.ko.md) 10.3절, 지형 개정 16) | 편집 World도 모듈 World subsystem catalog의 subsystem을 만든다. 제공하는 쪽이 World 종류(편집만·게임만·둘 다)를 고른다. 지형은 편집 World Tick에 기대지 않는다(37.7절 2 시계 고정 그대로) | 지형 TN6(편집 모드) 전 |
| TNR15 | 지형(같은 절) | 리플렉션 밖 native 데이터(지형 `TerrainComponentEditData` — 높이·weight 평면)를 가진 component가 구조 스냅샷·복제 때 부가 byte를 직접 쓰고 읽는 hook. byte 형식은 제공하는 쪽이 정한다(지형 2.3절 판 1). 그 전까지 지형은 Terrain component·Actor의 삭제·복제를 막고 이유를 보인다 | 지형 TN2f 전 |
| TNR17 | 지형([Terrain](../Terrain/README.ko.md) 10장 TNR17·2.2절 TN2b2b, 지형 개정 21) | **편집 동반 필드.** 형의 AfterEdit가 편집 항목 말고 다른 최상위 필드도 쓰면(지형 `TerrainRegion` 덮어쓰기 표지 `overriddenSharedProperties` — UE `ALandscapeStreamingProxy::PostEditChangeProperty`) 그 필드도 같은 기록에 들어가 undo가 함께 되돌려야 한다. UE는 `Modify`가 객체 전체를 기록한다. Rocks `TransactionHistory::RecordBefore`는 `EditBatch` 항목의 최상위 필드만 기록하고, hook 안에서 다시 `EditObjects`를 부르는 길은 Interactive 편집 중 Busy다. 요청 모양(정하는 것은 이쪽): 타입 hook(에디터 데이터 빌드만, `requires`로 감지)이 편집 항목마다 함께 쓰는 FieldId를 알리고, `EditObjects`·`EditField`·`InteractiveEdit::Begin`이 관찰자 `OnBeforeEdit` 전에 객체마다 모아 `EditBatch`에 싣고, `TransactionHistory`가 같은 첫 기록 규칙으로 기록·undo(되쓰기, `AfterUndo` fields 포함)한다 | 지형 TN2b2b 전(급하지 않음) — 지형 개정 36에서 명시 토글(`SetTerrainSharedPropertyOverride`, UE `SetSharedPropertyOverride`)로 바꿔 지형은 쓰지 않는다. EF1은 범용 기반으로 남는다 |
| TNR19 | 지형([Terrain](../Terrain/README.ko.md) 10장 TNR19·2.2절 TN2b2b2, 지형 개정 36) | **편집 가능 판정의 출처.** `EditObjects`의 (1)단계(`FindRefusedTarget`)가 origin과 무관하게 `CanEdit`을 불러, region이 상속·표지 없는 필드를 `CanEdit`로 잠그면 주인 → region 복사(origin Propagation — UE `CopyProperty`는 `CanEditChange`를 거치지 않는다)도 Unsupported다. 요청: `EditQuery`에 `EditOrigin` 칸(권장) 또는 Propagation이면 `CanEdit` 생략 | 지형 TN2b2b2 전 |
| TNR20 | 지형([Terrain](../Terrain/README.ko.md) 10장 TNR20·TN2d2a3, 2026-12-16) | **일반 하위 객체(Actor·Component가 아닌 Inner)의 기록 생성·삭제.** 지형 edit layer(`TerrainEditLayer`)는 `Terrain` Actor의 Inner이고 주인 `editLayers`(`ObjectRefArray`)가 가리킨다. 지금은 `NewObject` 뒤 `PathInsertElement`로 넣고 `PathRemoveElement`로 빼기만 해서, 목록에서 빠졌지만 기록의 고정(A2)으로 살아 있는 layer를 레벨 저장(`LevelSaveChecks` `CollectInners`)이 모아 저장하고 다시 열면 고아로 돌아온다(Create undo 뒤 redo 기록이 쥔 layer도 같다 — UE는 참조로 닿는 객체만 export). 요청 모양: `NewSubobjectRecorded(history, world, outer, type, name)`(outer는 이 World Actor나 그 Inner, undo는 없애고 redo는 같은 handle·이름으로 되살림), `DestroySubobjectsRecorded(history, world, objects)`(스냅샷 뒤 파괴, undo는 같은 handle·이름·Outer, NP1 부가 byte 포함, 남은 참조 끊기는 `DestroyActorsRecorded`와 같게), Component·Actor는 거부해도 된다, 같은 Transaction 값 기록 고정은 17.11절 규칙. 지형 `TerrainTools`는 sink interface로 부르고 에디터 sink(TerrainEditor TN2d4)가 이 진입점을 쓴다 | 지형 TN2d2a3(Create·Delete) 전 — Reorder·속성·Show Only/All은 먼저 간다 |
| SPK-EI6f3 | Sparks(ScriptRuntime 35-EI6f f-D6, 2026-12-16) | 편집 World의 Sparks: 편집 World session 입구(`EditorLevelSessionConfig::outerSubsystems`), reload 뒤 거래 기록 remap(UE `UTransBuffer::OnObjectsReinstanced`), 선택 remap(R3 재생성은 handle이 바뀌는 pairs·ended, R2 제자리 교체는 handle이 같고 형 revision만 바뀌는 revisedTypes), 배치 목록·Inspector·레벨 저장 경로 질문. 답: 배치 목록(PlacementCatalog All)·Inspector(스키마·EditorMetadata)·레벨 저장(LevelAssets 그대로)은 새 입구가 없다. reload 적용 시점은 `TransactionHistory::CheckIdle()`이 성공할 때다. 원천 형이 없는 Actor 처리는 LevelAssets 스펙 몫이다(Sparks가 따로 요청). 셸은 첫 레벨 열기 전에 Sparks 편집 session을 시작한다(40.2절 5와 같은 규칙). | EI6f3 구현 때(OS1·RM1) |
| LZ5a2d2b | Localization([Localization](../Localization/07-TranslationFiles/07.03-TextSync.ko.md) 7.3절 "LZ5a2d2a 구현 규칙"의 "호스트"·11장 LZ5a2d2b, 2026-12-16) | **text-sync의 메타데이터 호스트.** `RunTextSyncCommand(TextSyncCommandContext{types}, …)`는 모든 리플렉션 모듈(엔진·엔진 플러그인·프로젝트·프로젝트 플러그인)을 시작하고 타입 등록기를 붙인 등록부가 있어야 표시 이름·도움말·범주를 `en/Meta/<모듈>.json5`로 맞춘다. RocksCommandlet은 Monolithic Program이라 Editor·프로젝트 모듈을 싣지 못한다. 요청: Strata 명령 모드(UE `UnrealEditor-Cmd -run=GatherText` 대응) — 창·셸 없이 모듈을 시작하고 등록기를 붙여 명령을 부른다. 빠지면 명령이 "type '…' of module … is not registered"로 끝나므로 Strata 빌드에 없는 리플렉션 모듈 12개도 싣는다 | 급하지 않음 |
| TNR22 | 지형([Terrain](../Terrain/08-EditorTools.ko.md) 8.5절 TN2d3·10장 TNR22, 2026-12-16) | **준비 단계가 있는 기록 Spawn.** 새 지형 만들기(UE `OnCreateButtonClicked` → `SpawnActor` → `ALandscapeProxy::Import`)는 지형 등록 hook이 FinishSpawning 때 한 번이라 guid·크기·Component·편집 원천·기본 layer 하위 객체를 그 전에 채워야 한다. 요청: `SpawnActorDeferred` → prepare(World&, actor) → `FinishSpawning`을 한 생성 기록으로. prepare가 만든 Component와 Actor를 outer로 둔 일반 하위 객체도 부분 트리에 들어 redo가 같은 handle로 되살리고(prepare가 쓴 Actor 필드·NP1 부가 byte 포함), prepare·FinishSpawning이 실패하면 Actor와 그 하위 객체를 끝내고 기록을 남기지 않는다 | 지형 TN2d4 전 |
| TNR21 | 지형([Terrain](../Terrain/10-StagesRequests.ko.md) 10장 TNR21·5.7절 "TN2d4 세부", 2026-12-16) | **(1) Transaction 닫기 직전 통지.** End가 깊이 1 → 0으로 닫기 직전(확정 전)에 구독자를 부르고, 그 안의 `EditObjects`·`RecordStructural`은 같은 Transaction에 기록된다. Cancel은 부르지 않는다(UE `ETransactionStateEventType::PreTransactionFinalized` — `UTransBuffer::End`가 ActiveCount 1일 때 줄이기 전에 알린다). 이유: 다른 편집기(Inspector의 edit layer 보임·alpha)가 연 Transaction에서 타입 hook이 예약한 지형 병합을 닫기 전에 처리해야 병합 쓰기(`EditObjects` — weightmapLayerAllocations·cachedLocalBox·mipToMipMaxDeltas)가 Transaction 밖 Warning 없이 같은 undo에 든다. **(2)** `TransactionHistory::Limits()` 읽기(에디터 sink가 `maxSnapshotBytes`를 기록 예산으로 — 큰 Clear·Delete 앞 Warning). **(3) 편집 World 서비스 자리.** Editor 모듈이 시작·끝 함수 짝을 등록하고 셸이 편집 World를 연 뒤 `World&`·`TransactionHistory&`로 시작, 그 World가 끝날 때 끝을 부른다(지형 병합 처리기는 편집 모드가 아니어도 undo·redo·cancel·Inspector 병합을 돈다). catalog subsystem은 기록부에 닿지 못하고 `EditorWorldEndHook`은 한 칸(Sparks)이며 `EditorLevelSessionListener`는 모듈 API(`EditorShell`)에 없다 | (2)는 지형 TN2d4a2 전, (1)·(3)은 TN2d4c 전 |
| TNR18 | 지형([Terrain](../Terrain/05-EditLayers.ko.md) 5.7절 "TN2d5 세부"·10장 TNR18, 지형 개정 59 1280b4c42, 2026-12-16) | **(1) 저장 전 hook.** `WorldDocument::SaveLevel`·자동 저장 사본 `WriteLevelCopy`가 idle 검사 뒤 패키지를 쓰기 전에 그 편집 World의 서비스를 부른다(EW1 선택 함수, 실패 반환 없음 — UE `ALandscapeProxy::PreSave`는 저장을 막지 않는다). 지형은 앞 처리 실패로 남은 병합 예약을 여기서 처리한다. **(2) 기록 없는 편집 구간.** 열린 Transaction이 없을 때만 열리고, 그 안의 Transaction 밖 편집은 Warning 없이 패키지 dirty만 두며, 닫을 때 바뀐 것이 있으면 `NoteUnrecorded`를 한 번 부른다(UE처럼 병합 결과를 기록 없이 쓴다 — "Update Terrain" Transaction은 redo를 버리고 따로 undo하면 원천과 병합 결과가 어긋난다). **(3)** `TransactionHistory::HasPackageTracker()`(추적기가 없으면 `MarkPackages`가 아무것도 하지 않아 지형이 resave 목록을 비우지 않는다) | 지형 TN2d5 전(TN2d4c 뒤 — 급하지 않음) |
| WTR1 | Ignis([WorldSettings](../WorldSettings/05-Editor.ko.md) 5장·6.5절, 개정 2 999d28b0e, 2026-12-16) | **World Settings 패널(UE 탭 그대로).** 이름 칸 숨김·열 너비 0.5, 유효 WorldSettings 표시, `OnWorldSettingsChanged`로 대상 교체. 여는 길 셋: Window 목록, Settings 툴바 "World Settings", 아웃라이너 맨 위 **World 줄**(새로 만듦 — 24장에 없다, 두 번 누르기·문맥 메뉴). 아웃라이너는 WorldSettings Actor를 숨기고 선택 불가, 삭제·교체 거부 문구 "Can't delete or replace a level's world settings.". World Override 메뉴("Set Override Director Class")는 WT3의 `directorOverride` 필드 뒤. 뷰포트 책갈피(Ctrl+0–9)는 뷰포트 책갈피 단계 몫 | Ignis WT4(WT1 World·WT2 LevelAssets 뒤) — 급하지 않음 |
| WTR2 | Ignis([WorldSettings](../WorldSettings/04-SaveLoadStart.ko.md) 4.4절 8, 2026-12-16) | **Tryout prepare·populate 나눔.** `TryoutSession`의 `PopulateTryoutWorld`를 prepare(복제 본문 Commit → `PreparedLevel`)와 populate(`AdoptPreparedLevel`로 주 Level 편입)로 나눈다 — 맵 WorldSettings의 Director override를 Director 생성 전에 읽기 위해. `PreparedLevel`·`AdoptPreparedLevel`은 Ignis WT2가 만든다 | Ignis WT3 — 급하지 않음 |
| TNR23 | 지형([Terrain](../Terrain/10-StagesRequests.ko.md) 10장 TNR23, 지형 개정 61, 2026-12-16) | **편집 World 서비스 안의 에셋 열기.** 지형 병합 처리기(TN2d4c3)가 칠 layer info(soft 참조 `TerrainLayerInfo` 에셋)를 열어 섞기 값을 읽는다(UE `TSoftObjectPtr<ULandscapeLayerInfoObject>::LoadSynchronous` 자리). 지금 에셋 세션·패키지 집합은 패널·메뉴 문맥으로만 넘어간다. 확인 요청: 닫기 직전 통지·기록부 구독자·기록 없는 편집 구간 안에서 열어도 되는지, 연 패키지의 수명 | 지형 TN2d4c3 전(급하지 않음) |

### 40.2 확인한 사실

1. 편집 World는 `EditorLevelSession`(EditorBackend `WorldEditing/EditorLevelSession.cpp`)이 `WorldDesc::subsystems` 없이 `WorldKind::Editor`로 만든다. catalog를 모으는 곳은 `GameInstance.cpp` `BuildSubsystemLists`(`GameInstanceConfig::moduleSubsystems`)뿐이다.
2. `WorldSubsystemCatalog`는 World 모듈이 호스트 서비스로 올리고 엔진 모듈이 `SubsystemCatalogOffer`로 자기 형을 올린다. 셸에서는 엔진 묶음(`StartEngineGroup` — Tryout 첫 Play, STD175)이 늦게 시작하므로 편집 World를 열 때 엔진 묶음 모듈의 형이 catalog에 아직 없을 수 있다.
3. `SubsystemType::shouldCreate(owner)`가 이미 있고, 없으면 소유자 기본 판정(`defaultShouldCreate`)이다. World는 `Kind()`를 준다.
4. UE 5.8 `UWorldSubsystem::DoesSupportWorldType` 기본은 Game·Editor·PIE 모두 참이다(`WorldSubsystem.cpp`). 하위 형이 덮어 게임 전용·편집 전용을 고른다.
5. 지형 답(2026-12-15): Terrain 런타임 모듈은 Navigation처럼 엔진 모듈이고 `TerrainWorldSubsystem`(지형 TN2c)을 `SubsystemCatalogOffer`로 올린다. 편집 World에는 레벨을 열 때부터 Terrain Actor가 있고 등록·이웃 찾기·높이 질의가 이 subsystem을 쓰므로, 형이 레벨 열기 전에 catalog에 있어야 한다(Tryout 첫 Play는 늦다). Editor 모듈 `TerrainEditor`(지형 TN2d — merge flush·저장·열기 hook)도 편집 World를 열기 전에 시작해야 한다. 판정은 기본(게임·편집 모두)이다.
6. 구조 삭제 undo(17장 STD17·17.11절 `DestroyComponentsRecorded`)는 리플렉션 직렬화 스냅샷이다. Actor 복제·복사·붙여넣기 명령은 아직 없다(36.1절). Tryout World 복제는 `EncodeLevelForTryout`(레벨 패키지 byte)이다.
7. (개정 3 — 2를 고친다) 엔진 묶음은 셸보다 먼저 선다: RocksStrata `Main.cpp`가 셸 모듈을 적재하기 전에 `StandaloneShaderHost`(UI 셰이더 호스트)를 만들고, 그 생성자가 `StartEngineGroup`(= `StartPhase(PostDefault)` — Default 단계까지의 Editor 모듈도 함께)을 부른다. 셸 시작 뒤 `StartEngineGroup` 측정은 0.003ms(이미 선 묶음의 사용자 수만 오름)였다. 그래서 첫 레벨 열기 전에 엔진 모듈(Terrain 포함)과 Default 단계 Editor 모듈(TerrainEditor)이 이미 서 있고, catalog에 그 형이 있다 — UE 에디터도 시작 때 엔진 모듈을 모두 적재한다. 시작 묶음을 옮길 일이 없다.
8. (개정 3) 지금 catalog 형 12개 중 다섯은 자기 판정이 있다: `NavigationWorldSubsystem`(Game·Tryout·Editor — 편집은 Dynamic 생성), `PhysicsWorldSubsystem`(Inactive 밖 — 편집은 step 없음), `PrefabSubsystem`(Game·Tryout·Editor), `AiSystem`·`AiPerceptionSystem`(Game·Tryout·Preview — UE `UWorld::CreateAISystem`). 판정 없는 것: `LineBatchSubsystem`·`AvoidanceManager`(World), `LevelLoader`(LevelAssets — 쿠킹 레벨 런타임 로더), `ComponentAssetLoader`(EngineAssets — 컴포넌트 에셋 lease), `AudioWorldSubsystem`(EngineAudio — 재생), `RenderSceneSubsystem`·`BodyMaterialResolverSubsystem`(WorldIntegration — 후자는 `ComponentAssetLoader` 필수 의존). 모두 엔진 Subsystem이 없어도 Initialize가 성공한다(없으면 연결하지 않음).
9. (개정 3 — WS1 전 사실, 지금은 STD221로 셸 설정 문맥을 쓴다) 편집 World는 설정 문맥 없이 만들었다(`WorldDesc::settings` null) — Navigation·Physics·Avoidance가 프로젝트 설정 대신 기본값을 읽는다. 셸 설정 문맥(`EditorShellArgs::settings`)은 셸이 끝날 때까지 산다.
10. (개정 4 — 7을 좁힌다) catalog에 형을 올리는 것은 **RocksStrata 호스트 폐포 안에서 시작한 모듈**뿐이다. 지금 폐포(의존으로 닿는 모듈)에는 Navigation·Physics·LevelAssets·EngineAssets·Prefab·World가 있고 WorldIntegration·Ai·EngineAudio는 없다(self-test 측정 — 편집 World 생략 목록이 `ComponentAssetLoader`·`LevelLoader`·`Prefab`뿐). WorldIntegration은 ST9b가 onRequest로 적재한다(37장 37.2절 — 그때 `RenderSceneSubsystem`이 catalog로 편집 World에 들어온다. STD194의 "셸이 subsystem 목록을 준다"는 이 catalog 경로가 맡는다. 같은 결정의 `outerSubsystems`(`RenderSceneEngineSubsystem` 연결)는 WS1이 더하지 않았다 — ST9b3이 `EditorLevelSessionConfig`에 더한다). Ai·EngineAudio를 셸에 들이는 것은 이 장 범위 밖이다(Tryout 게임 기능이 필요할 때 그 단계가 정한다).
11. (개정 4) 편집 World 객체 Registry에 이름 pool이 없었다(`WorldDesc::objects.names` null — `Engine::CreateWorld`는 엔진 pool을 넣는다). catalog로 Navigation이 편집 World에 들어오자 "The world object registry has no name pool" Warning이 레벨을 열 때마다 났다(area를 이름으로 찾지 못함). 셸 설정 문맥은 다른 pool이라 그 대신 "different name pool" Warning(area 이름을 World pool에 다시 넣음)이 레벨을 열 때마다 나는데, Tryout·게임 World와 같은 기존 동작이다. 정상 경로의 Warning이므로 후속 SN1(40.4절 — 호스트 설정 문맥과 에셋 타입 세션이 pool 하나를 나눈다)로 없앤다.

### 40.3 결정(권장안)

| 번호 | 결정 |
|---|---|
| STD219 | **편집 World도 catalog로 subsystem을 만든다(UE `DoesSupportWorldType`).** World 종류 판정은 기존 `shouldCreate(owner)`로 한다. 기본(판정 없음)은 UE처럼 게임·편집 모두 만든다. 게임에서만 도는 형(Gameplay·Ai 등)은 World 쪽 공용 판정 함수(`WorldSubsystemGameOnly`·`WorldSubsystemEditorOnly`)를 준다. 기본이 바뀌므로 WS1이 지금 catalog의 모든 형을 하나씩 보고 게임 전용을 표시한다. 편집 World는 Tick하지 않으므로(LP-W9) subsystem도 Tick 없이 등록·상태만 쓴다. |
| STD221 | **편집 World는 셸 설정 문맥을 쓴다(개정 3).** `EditorLevelSessionConfig::settings`로 받아 `WorldDesc::settings`에 넣는다 — Navigation·Physics·Avoidance 등이 게임과 같은 프로젝트 설정으로 편집 World에서 돈다(UE 편집 World도 프로젝트 설정·CVar를 같이 쓴다). World가 Global의 자식 CVar 범위를 만들고 닫을 때 파괴한다(셸 문맥이 편집 세션보다 오래 산다). 없으면(시험 셸) 기본값이다. |
| STD220 | **native 부가 byte는 형별 hook 표다.** 형이 `write(const Object&, 바이트 쓰기)`·`read(Object&, 바이트 보기)`를 등록하고, 스냅샷·복제가 리플렉션 byte 뒤에 형 이름·길이와 함께 붙인다. 형식과 판 번호는 제공하는 쪽 것이다. 읽기 실패는 `CorruptData`와 Error이고 그 복원은 실패한다(조용히 빈 데이터로 두지 않는다). |

### 40.4 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| WS1 | 편집 World subsystem(STD219·STD221): 세부는 40.5절(개정 3 — 시작 묶음은 이미 셸 앞, 40.2절 7) | EditorBackend 시험(catalog 형이 편집 World에 생김·게임 전용은 생략·생략 이유·설정 문맥), World 시험(공용 판정), self-test, Tryout 회귀 |
| NP1 | native 부가 byte hook 표(STD220)와 구조 삭제 undo 스냅샷: 세부는 40.6절(개정 6) | 시험 fixture 형으로 삭제 → undo 왕복이 부가 byte 그대로, 읽기 실패 `CorruptData` |
| NP2 | Tryout World 복제(`EncodeLevelForTryout`)의 부가 byte: 세부는 40.8절(개정 8 — TNR13 bulk를 기다리지 않는다, 저장하지 않은 편집도 가야 한다) | Tryout 복제 왕복·등록 전 읽기·EditorOnly 제외·읽기 실패 |
| NP3 | Actor 복제([59장](59-ActorDuplicate.ko.md))·복사·붙여넣기가 같은 hook을 부른다 | 그 명령의 시험에 같이 |
| EF1 | 편집 동반 필드(TNR17): 세부는 40.9절(개정 10 — ChangeNotification CN-D31·15장 개정 6과 함께. CU5 담당 세션은 몫을 끝냈고 기록·undo가 EditorBackend 소관이라 Strata가 맡는다) | 동반 필드를 hook이 쓰는 편집 → undo가 둘 다 되돌림(`AfterUndo` fields 포함), Interactive(drag) 경로도 같음 |
| SN1 | 공용 이름 pool(40.2절 11): 호스트 설정 문맥(`HostSettings`)과 셸 에셋 타입 세션이 이름 pool 하나를 나눈다 — 편집 World의 Navigation "different name pool" Warning을 없앤다(Tryout·게임 World 쪽은 엔진 pool과 설정 pool의 같은 문제라 함께 본다). Sparks S2 불변식(개정 16 — 모든 레벨 편집 World는 셸 TypeRegistry 하나·셸 태그 사전 하나, `ScriptSession::Rebind` 전제)도 확인·시험한다. 세부는 40.12절(개정 17 — SN1a pool, SN1b 태그 사전) | 셸 편집 World 열기에 그 Warning 없음(self-test 로그), 설정 Name과 World Name 직접 비교 |

| OS1 | `EditorLevelSessionConfig::outerSubsystems`(선택 — `OuterSubsystemLookup`, Open마다 WorldDesc로 넘김 — 37장 ST9b3이 쓰려던 칸을 앞당김)와 셸 표 `ShellOuterSubsystems`, 편집 World 끝 hook `EditorLevelSessionConfig::worldEnded`(Sparks f3-D3 — Engine `OnWorldDestroyed` 자리): Sparks EI6f3 편집 session 입구, 세부는 40.10절(개정 13·14) | EditorBackend 시험(창 lookup이 편집 World의 바깥 subsystem 조회에 보임·없으면 빈 창, 끝 hook이 닫기·바꿔 열기·열기 실패·세션 소멸에 World마다 한 번) |
| EQ1 | 편집 가능 판정의 출처(TNR19): `EditQuery::origin`, 세부는 40.11절(개정 16 — ChangeNotification 개정 22 CN-D17·CN-D19, 18장 18.6·18.7절) | FoundationTests(origin별 판정·Interactive Begin·`CanEditTargets` 인자), EditorTests(명령 검증이 머리 출처로 묻는다) |
| SO1 | 일반 하위 객체 기록 생성·삭제(TNR20): `NewSubobjectRecorded`·`DestroySubobjectsRecorded`(StructuralEdits — 17장 구조 기록의 Inner 판, Actor·Component는 기존 진입점으로 보내고 거부), 세부는 40.13절(개정 23 — 17장은 17.9절 진입점 표에 한 줄) | EditorTests(생성 undo·redo 같은 handle·이름, 삭제 undo 같은 Outer·부가 byte, undo된 생성·삭제된 객체가 레벨 저장 `CollectInners`에 없음, 같은 Transaction 값 기록 고정, Actor·Component 거부) |
| RM1 | reload remap(Sparks EI6f3): `TransactionHistory::RemapObjects(pairs, ended, revisedTypes)`(SubtreeRecord hold·pin 포함 handle 교체, revisedTypes 형의 값 기록은 FieldId로 새 배치에 다시 붙임·없어진 필드는 버리고 수를 결과로, ended 객체는 기록별 처리 — 값 대상은 빼고 참조·weak는 null, 되살리거나 다시 이을 루트가 ended일 때만 비움(개정 26)), Sparks 32.103 몫(개정 16 — 교체 구간 scope: 열린 동안 선택·기록부의 파괴 반응을 미루고 Remap이 pairs로 다시 잇고 ended만 떨굼, 레벨 저장 중 재진입은 없음(모달 프레임은 셸 일을 돌리지 않는다 — 개정 26), f3-D9: 세션이 World Shutdown 전에 그 World 객체를 가리키는 기록부 항목·pin·선택을 놓음)와 `SelectionSet::Remap(pairs, ended, revisedTypes)`(`SelectionCause::Reinstanced` 통지 한 번 — handle이 같아도 선택한 객체 형이 revisedTypes에 들면 낸다, Inspector는 선택 통지로 다시 짓는다): 세부는 [15장](15-Transactions.ko.md) 15.13절(구조 단계 계약 포함 — 17장은 500줄 한도)·[18장](18-SelectionAndCommands/18.04-SelectionSet.ko.md) 18.4절·ChangeNotification CN-D32(개정 25 — RM1a 코어·교체 구간·문서 Bump 미루기, RM1b Remap·시험. 셸 순서는 15.13절 2 — `NotifyFrameEnd`가 Remap 앞, 개정 26). f3-D9(World 끝 전 놓기)는 이미 맞다(레벨 세션이 문서를 먼저 부순다 — 시험으로 지킨다) | EditorTests(remap 뒤 undo·redo, 없어진 필드 수, ended Reset, 선택 통지) |
| TS1 | Strata 명령 모드 `--run=text-sync`(LZ5a2d2b): 세부는 40.14절(개정 27) | Strata Development로 Localization이 준 작은 저장소 입력(성공·`--check`·없는 타입)과 실제 저장소 `--check` 실행, 평소 Strata self-test 회귀 |
| DS1 | 준비 단계가 있는 기록 Spawn(TNR22): `SpawnActorRecorded(history, world, type, params, SpawnPrepare)`, 세부는 40.15절(개정 28 — 17장은 500줄 한도라 이 장에 둔다) | EditorTests(40.15절 7의 목록) |
| TC1 | Transaction 닫기 직전 통지·한도 읽기(TNR21 (1)·(2)): `TransactionClosingListener`, `TransactionHistory::AddClosingListener`·`RemoveClosingListener`·`Limits()`, 준비 구간 End·Cancel Busy(DS1 리뷰 남은 것), 세부는 40.16절 1–3(개정 30) | EditorTests(40.16절 5의 TC1 목록) |
| EW1 | 편집 World 서비스 목록(TNR21 (3)): `EditorWorldServices`·`EditorWorldService`·`EditorWorldServiceToken`(EditorBackend), `EditorLevelSessionConfig::worldServices`, `EditorShell::WorldServices()`, 세부는 40.16절 4(개정 30) | EditorTests(40.16절 5의 EW1 목록), self-test 회귀 |
| PS1 | 저장 전 서비스·기록 없는 편집 구간(TNR18): `EditorWorldService::saving`·`WorldDocument::SetSaveHook`, `TransactionHistory::BeginUnrecorded`·`UnrecordedEditScope`·`HasPackageTracker()`, 세부는 40.17절(개정 33) | EditorTests(40.17절 4의 목록) |
| WA1 | 편집 World 서비스의 에셋 열기(TNR23): `EditorWorldServices::OpenAsset`(id·논리 경로), `StartWorld`가 에셋 세션을 받음, 세부는 40.18절(개정 37) | EditorTests(40.18절 5의 목록) |
| WA2 | TNR23 나머지: 집합 읽기 접근 `AssetPackages`, 패키지 변경 알림(`packagesChanged`·`NotifyPackagesChanged`·`EditorWorldAssetNotices` — 에셋 기록부·패키지 닫기에서), 프레임 처리 `tick`(셸 프레임 갱신, Tryout 중 제외), `Finalized` 통지의 패키지 목록, 세부는 40.19절(개정 39) | EditorTests(40.19절 5의 목록) |
| WSP1 | World Settings 패널·여는 길 셋·아웃라이너 World 줄·WorldSettings 숨김·선택 불가·삭제·교체 거부(WTR1). World Override 메뉴는 WSP1b(WT3 `directorOverride` 뒤). 세부는 [41장](41-WorldSettingsPanel.ko.md)(개정 44 — 이 장이 500줄 한도에 가까워 장을 따로 둔다. 41장 단계 WSP1a 패널·WSP1b World 줄·WSP1c 선택·삭제·후보·WSP1d World Override — 40장의 WSP1b는 41장 WSP1d다) | self-test·화면 확인(스냅샷), EditorTests(아웃라이너 숨김·선택·삭제 거부) |
| TRP1 | Tryout prepare·populate 나눔(WTR2, 세부 40.20절). TRP1a(Strata): LevelAssetsEditor `PrepareTryoutLevel`·`AdoptPreparedTryoutLevel`. TRP1b(Ignis WT3 — `MapDesc::prepare`와 같은 커밋): TryoutSession이 `MapDesc` prepare·populate로 잇는다 | TRP1a: LevelAssetsEditor 시험(나눈 결과가 한 번에 한 것과 같음·버린 준비·예약 중 유효 WorldSettings). TRP1b: Tryout 회귀·Director override 시험 |

순서: ES4b 뒤 WS1 → NP1 → NP2 → EF1 → OS1 → EQ1 → SN1 → SO1 → RM1(EQ1은 지형 TN2b2b2가 기다려 SN1 앞으로 당겼다 — 개정 16. SO1은 지형 TN2d2a3이 기다리고 Sparks는 EI6f3a 단계라 아직 RM1을 기다리지 않아 RM1 앞에 둔다 — 개정 19). NP3은 복제 명령 단계와 같이 간다. 지형 쪽이 먼저 필요하면(TN2b2b·TN2f·TN6 착수) 그 단계를 앞으로 당긴다. RM1 뒤 TS1 → DS1(개정 27 — 받은 순서. 둘 다 급하지 않다). DS1 뒤 TC1 → EW1(개정 30 — 지형 TN2d4a2가 `Limits()`를 먼저 기다린다). EW1 뒤 PS1(개정 33 — 지형 TN2d5가 기다리지만 급하지 않다). PS1 뒤 WA1(개정 37 — 지형 TN2d4c3이 기다린다. WSP1·TRP1은 Ignis 단계를 기다리므로 먼저 한다). WSP1은 Ignis WT1·WT2가 push된 뒤, TRP1은 WT2의 `PreparedLevel`·`AdoptPreparedLevel`이 생긴 뒤(개정 32 — Ignis가 알린다).

### 40.5 WS1 세부(개정 3)

1. **공용 판정(World).** `World/World.h`의 `WorldSubsystemType` 옆에 `ROCKS_WORLD_API bool WorldSubsystemGameOnly(const void* owner) noexcept`(Game·Tryout — UE `IsGameWorld`)와 `WorldSubsystemEditorOnly`(Editor)를 둔다. `SubsystemShouldCreate`와 같은 꼴이라 `type.shouldCreate`에 그대로 넣는다. 판정이 없으면 지금처럼 World 기본(Game·Editor·Tryout — UE `DoesSupportWorldType` 기본)이다.
2. **기존 형 표시(40.2절 8).** 자기 판정이 있는 다섯은 그대로 둔다. 판정 없는 형:
   - 게임 전용(`WorldSubsystemGameOnly`): `LevelLoader`(편집 World의 레벨은 `EditorLevelSession`이 원천 패키지로 연다 — 쿠킹 레벨 런타임 로더는 게임 몫).
   - 둘 다(기본): `ComponentAssetLoader`(개정 5 — EngineRuntime 33장 계약대로 모든 World 종류. 편집 World 컴포넌트도 `GetSubsystem<ComponentAssetLoader>`로 메시·머티리얼을 읽고, ST9b4가 viewport `AssetManager`를 `BindManager`한다. 묶이지 않은 loader의 요청은 Unsupported라 그 전에도 해가 없다), `BodyMaterialResolverSubsystem`(개정 5 — 필수 의존 `ComponentAssetLoader`가 편집 World에도 있으므로 기본 판정. WorldIntegration이 셸 폐포에 들어올 때 함께 생긴다), `AudioWorldSubsystem`(오디오 설계가 편집 World 재생을 시험한다 — `AudioWorldTests` 편집 World scene 해제, UE 편집 World도 audio device를 쓴다. 셸에는 `AudioEngineSubsystem`이 없어 scene 없이 무동작), `LineBatchSubsystem`(편집 World 디버그 선 — UE 편집 World에도 line batcher가 있다), `AvoidanceManager`(UE는 World마다 만든다 — Tick이 없으면 상태만), `RenderSceneSubsystem`(편집 viewport 장면 — ST9b가 쓴다, 엔진 연결이 없으면 광원·시각화 handle이 null).
3. **catalog 찾기 자리.** `EditorLevelSessionConfig`에 `const WorldSubsystemCatalog* subsystemCatalog`(선택)와 `config::ConfigContext* settings`(선택 — STD221), `NamePool* names`(선택 — 개정 4, 40.2절 11: 편집 World 객체 Registry 이름 pool, 셸은 에셋 타입 세션 pool — 에셋 세션과 같다)를 더한다. `Open`이 World를 만들 때마다 catalog를 세션 소유 배열(`Array<WorldSubsystemType>`)에 `Collect`해 `WorldDesc::subsystems`로 넘긴다(World는 `Initialize` 동안만 읽는다 — 세션 멤버로 두는 것은 `Open`마다 할당을 재사용하려는 것이고, `Open`·`Close` 때 비운다). `Collect` 실패는 그 오류로 열기 실패다. catalog가 없으면 세션마다 처음 한 번 Info("The editor World opens without module subsystems: there is no subsystem catalog") 뒤 subsystem 없이 연다(시험 셸·도구). 열기 뒤 생략한 형은 Info 한 줄로 이름과 이유를 남긴다(`World::SkippedSubsystems` — 진단).
4. **셸.** `ShellLevels` 생성자가 `WorldSubsystemCatalog*`(호스트 서비스 `ModuleLoader::Services().Find<WorldSubsystemCatalog>()`)와 셸 설정 문맥을 받아 세션 설정에 넣는다. 엔진 묶음은 Main에서 이미 섰으므로(40.2절 7) 첫 레벨 열기 때 catalog에 엔진 모듈 형이 다 있다. 프로젝트 게임 모듈의 형도 엔진 묶음과 함께 선다(30.4절 6).
5. **Tick·수명.** 편집 World는 Tick하지 않는다(LP-W9) — subsystem은 Initialize·등록 알림·질의만 쓴다. 모듈이 catalog에서 형을 뗄 때(엔진 묶음 종료) 편집 World가 이미 닫혀 있어야 한다 — 셸이 끝난 뒤 Main이 셰이더 호스트를 내린다.
6. **시험.**
   - World: `WorldSubsystemGameOnly`·`EditorOnly`가 종류별로 참·거짓.
   - EditorBackend: fixture catalog(판정 없음·게임 전용·편집 전용 셋, 게임 전용에 필수 의존하는 넷째)로 연 편집 World에 판정 없음·편집 전용이 있고 게임 전용은 `NotWanted`, 넷째는 `MissingDependency`. 설정 문맥을 주면 `World::Settings()`가 그것, `names`를 주면 `World::Objects().Names()`가 그것. catalog 없음은 Info 한 번과 subsystem 없음. 다시 `Open`해도 같은 목록(배열 재사용).
   - self-test: 셸 편집 World(New Level 만들기 검사가 연 레벨)에 `NavigationWorldSubsystem`·`PhysicsWorldSubsystem`이 있고(World 연결점 — 내비게이션·물리 장면이 섰다) `ComponentAssetLoader`가 있고 `LevelLoader`·`Prefab`이 `NotWanted` 생략 목록에 있으며 `Settings()`가 셸 문맥, 이름 pool이 셸 에셋 pool. `RenderSceneSubsystem`은 ST9b가 WorldIntegration을 적재할 때 이 검사에 더한다(40.2절 10).
   - 회귀: Tryout 시험·self-test(Tryout World는 게임 전용 형을 그대로 만든다), 게임 World(GameInstance) 시험.

### 40.6 NP1 세부(개정 6)

UE 근거: `FTransaction::FObjectRecord`는 객체를 `Serialize`로 통째로 기록하므로 `ULandscapeComponent`의 편집 원천(리플렉션 밖 데이터 포함 — `Serialize`가 직접 쓴다)이 삭제 undo·복제에 함께 실린다. Rocks 스냅샷은 리플렉션 graph(`SaveObjectGraphSet`)라 리플렉션 밖 데이터를 형이 직접 써야 한다(STD220).

1. **타입 hook(ChangeNotification CN-D30 — 편집 hook 묶음).** 클래스가 `Result<void> WriteNativeEditData(NativeEditDataWriter&) const noexcept`와 `Result<void> ReadNativeEditData(NativeEditDataReader&) noexcept`를 둘 다 선언하면 생성 코드가 감지해 `RuntimeTypeOps::editHooks`의 새 칸 `writeNativeEditData`·`readNativeEditData`에 싣는다(에디터 데이터 빌드만 — CN-D26, 감지·모양 검사는 CN-D17·CN-D27과 같은 방식, 어긋난 모양은 RMC2906). 매개변수 형식 `NativeEditDataWriter`·`NativeEditDataReader`(ObjectRuntime `Object/NativeEditData.h` — 늘 컴파일)가 편집 전용이라 이름이 같은 다른 함수는 hook이 아니다.
   - **짝:** 둘 중 하나만 보이거나, 둘이 보이지만 선언한 클래스가 다르면(파생이 한쪽만 다시 선언 — 개정 7) 생성 코드가 RMC2906 문구로 거부한다. 이름 가림도 같다: 파생이 다른 매개변수의 같은 이름 함수로 기반 hook 한쪽을 가려 짝이 깨지면 거부한다(가리는 함수 자체는 hook이 아니지만 짝을 깨므로 — 둘 다 가리면 오류 없이 짝이 없는 형이다). 등록은 클래스 자신의 짝을 보고 하나만 있으면 InvalidArgument다(손 함수표 — 등록 오류는 부르는 쪽이 알린다). 둘 다 없으면 기반의 짝을 함께 물려받는다(한쪽만 물려받지 않는다 — 기반 형식과 파생 형식이 섞이지 않게).
   - **writer:** `Write(Span<const uint8>)`·`Reserve(usize)`(크기 합이 넘치면 CapacityExceeded)·`Size()`. 끝에 붙이기만 한다. 형식과 판 번호는 형이 정해 자기 byte 안에 둔다(지형 2.3절 판 1).
   - **reader:** `Bytes()`(그 형이 쓴 byte 전체). 읽기 실패는 형이 고른 오류(손상이면 `CorruptData`)이고, 실패한 객체의 native 상태는 형이 정한 빈 상태로 둔다 — 부르는 쪽이 Error 로그를 남기고 실패를 돌려주므로 조용한 빈 데이터가 아니다.
   - hook은 객체 소유 스레드·접근 문맥에서 부른다(`ObjectAccessScope`). hook 안에서 Registry 구조(만들기·파괴)를 바꾸지 않는다.
   - **읽는 때(개정 7):** 구조 되살리기에서는 객체를 로드한 뒤·World 편입(등록·FinishSpawning) 전에 read hook을 부른다(UE 순서 — `UActorComponent::PreEditUndo`가 등록을 풀고 `FTransaction`이 `Serialize`로 되돌린 뒤 `PostEditUndo`가 다시 등록한다, `ActorComponent.cpp`). 그래서 등록이 만드는 파생 상태(렌더 proxy·물리 형상)는 되읽은 데이터로 만들어진다. read hook은 자기 데이터만 되돌리고 World·등록 상태를 가정하지 않는다.
2. **블록(ObjectRuntime, 에디터 데이터 빌드).** 노드 목록 하나에 대한 부가 byte 블록이다.
   - `AppendNativeEditData(registry, access, nodes, out)`: 노드 순서대로 write hook이 있는 객체마다 레코드를 `out` 끝에 붙인다. hook 있는 노드가 없으면 아무것도 붙이지 않는다(빈 블록 = byte 0). 오류: 타입 조회·Resolve의 오류(StaleHandle·Destroyed 등), hook 오류(형 이름·객체 handle과 Error 로그), 노드 색인·형 이름 길이·데이터 길이가 `uint32`를 넘음 CapacityExceeded(Error 로그), 할당 실패. 실패하면 `out`은 호출 전 크기로 되돌린다.
   - `ApplyNativeEditData(registry, access, nodes, block)`: 빈 블록은 성공이다. 레코드마다 `nodes[index]`의 read hook을 부른다. 형식 오류(판·길이 잘림·남는 byte·노드 색인이 앞 레코드보다 크지 않음 — Append는 늘 올라가게 쓴다, 개정 7)·색인이 범위 밖·지금 형 이름이 기록과 다름·read hook 없음은 `CorruptData`와 Error 로그다. 타입 조회·Resolve의 오류와 hook 실패는 Error 로그와 그 오류다. 레코드가 잘리면 그 앞 레코드는 읽었고 거기서 멈춘다. 한 레코드가 실패해도 나머지 레코드를 계속 읽고 첫 오류를 돌려준다(다른 객체의 데이터는 살린다). 블록 머리가 깨졌으면 아무것도 읽지 않는다.
   - **형식 판 1(little-endian, 메모리·같은 프로세스 전용 — 파일로 쓰지 않는다):** `uint32 판(1)`, `uint32 레코드 수`, 레코드마다 `uint32 노드 색인`, `uint32 형 이름 길이` + 형 이름(UTF-8 — `TypeSchema::name`), `uint32 데이터 길이` + 데이터. 형 이름은 되살린 객체가 같은 형인지 대조한다.
3. **구조 스냅샷(EditorBackend `SubtreeRecord`, 17장 17.5절).** `Snapshot`이 리플렉션 graph 뒤에 `AppendNativeEditData(entry.nodes)`로 항목의 `nativeData`를 채운다(실패는 스냅샷 실패 — 삭제는 아무것도 지우지 않고 끊기를 되돌린다, 17.3절). `RestoreAll`은 `World::RestoreActor`·`RestoreComponent`에 로드 뒤 콜백(`WorldRestoreLoaded` — 개정 7, 편입 전)을 넘겨 그 안에서 `ApplyNativeEditData(entry.nodes, nativeData)`를 부른다(1의 읽는 때). 실패하면 Error("Native edit data of {Kind} #{Slot} could not be restored ({Error})")를 남기고 되살리기는 계속한다 — 항목은 되살아나고 hold를 놓으며(객체는 있고 native 상태만 형이 정한 빈 상태) 구조 실패가 아니다(개정 7 — 구조 실패로 세면 Cancel이 이미 되돌린 Transaction을 닫힌 채 남긴다). 단계는 마지막 적용의 native 실패 수와 첫 오류를 `StructuralStep::LastNativeData()`로 내고, TransactionHistory가 `TransactionOutcome::nativeDataFailed`·`nativeDataError`에 더하며, EditCommands undo·redo는 그 오류로 Failed를 알린다(구조 실패가 없을 때). `SnapshotBytes`에 `nativeData` 크기를 더한다. 생성 기록(Spawn)의 undo 쪽 스냅샷도 같은 길이다.
4. **시험.**
   - ObjectRuntime(FoundationTests — fixture `ReflectionTestFixtures/NativeEditFixture.h`의 hook 있는 형): 왕복(hook 있는 형·없는 형 섞인 노드 — 레코드는 hook 있는 것만), 빈 블록, 손상(판·잘림 — 둘째 레코드가 잘리면 첫째는 읽음·남는 byte·색인 범위·색인 중복·형 이름 다름·read hook 없음 → `CorruptData`), writer `Reserve` 넘침 CapacityExceeded, hook 쓰기 실패(`out` 크기 그대로)·읽기 실패(나머지 레코드는 읽음·첫 오류), 상속(파생 함수표 짝이 비면 기반 짝을 물려받음 — 생성 코드는 모든 `GeneratedType`이 friend라 파생도 기반 private 짝을 찾아 채우므로 손 함수표로 본다), 손 함수표 짝 하나 InvalidArgument.
   - meta(ToolTests `Meta.EditHooks`): 두 hook 감지·두 빌드 조합 컴파일, 모양 어긋남·짝 하나·파생이 한쪽만 다시 선언·이름 가림으로 짝이 깨짐 RMC2906 거부.
   - EditorBackend(EditorTests — fixture `WorldTestFixtures`의 native 데이터 component): Actor 삭제 → undo → redo → undo, Component 삭제 → undo에서 native byte 그대로, 읽기 실패 형은 undo 결과(`TransactionOutcome`)가 구조 실패 0·`nativeDataFailed` 1·`nativeDataError` `CorruptData`이고 Error 로그(항목·블록), 객체는 되살아나고 native 상태만 빈 상태, Cancel이면 Transaction이 남지 않음(개정 7). 쓰기 실패 형은 Actor·Component 삭제가 실패하고 아무것도 지우지 않음. read hook이 등록 전에 불림(fixture가 hook 때 등록 상태를 기록). Spawn 기록 undo·redo 왕복. `SnapshotBytes`가 payload 차이만큼 늘어남.

### 40.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-15 | 지형 TNR14·TNR15 접수: 사실, STD219·STD220, WS1·NP1–NP3 |
| 2 | 2026-12-15 | 지형 답: Terrain·TerrainEditor는 첫 레벨 열기 전 시작(40.2절 5), WS1 시작 묶음 선택 |
| 3 | 2026-12-15 | WS1 세부(40.5절): 엔진 묶음은 Main의 셰이더 호스트가 셸 앞에서 세움(40.2절 7 — 측정, 묶음 옮김 없음), 기존 형 판정 조사(40.2절 8)와 표시, STD221 편집 World 설정 문맥, catalog 찾기 자리·셸 연결·시험 |
| 4 | 2026-12-16 | WS1 구현 중 정정(40.5절 2·3·6): `AudioWorldSubsystem`은 둘 다(오디오 시험이 편집 World 재생을 본다), `BodyMaterialResolverSubsystem`은 게임 전용(편집 World마다 의존 누락 Warning을 막는다), 호스트 폐포 사실(40.2절 10 — RenderScene은 ST9b), 편집 World 이름 pool(40.2절 11 — `EditorLevelSessionConfig::names`), self-test 항목 |
| 5 | 2026-12-16 | WS1 리뷰 반영: `ComponentAssetLoader`·`BodyMaterialResolverSubsystem`은 기본 판정(EngineRuntime 33장 계약 — 편집 World 컴포넌트 에셋 읽기, ST9b4), 40.2절 9를 WS1 전 사실로 표시·순서, ST9b3 `outerSubsystems` 메모, 배열 수명 문구, 후속 SN1(공용 이름 pool). 지형 TNR17(편집 동반 필드) 접수, 단계 EF1(NP2 뒤) |
| 6 | 2026-12-16 | NP1 세부(40.6절): 타입 hook 짝 `WriteNativeEditData`·`ReadNativeEditData`(ChangeNotification CN-D30), ObjectRuntime 블록 `AppendNativeEditData`·`ApplyNativeEditData`(형식 판 1), `SubtreeRecord` 스냅샷·되살리기, 시험. 개정 이력은 40.7절로 |
| 8 | 2026-12-16 | NP2 세부(40.8절): writer·reader 용도(`NativeEditDataPurpose` Undo·Tryout·Duplicate), 공용 판정 `HasNativeEditData`·`IsUnderEditorOnlyClass`, Apply null 노드 NotFound, Tryout 본문 `nativeData`·`nativeNodes`(EntityRef), 본문 Actor만(배치 펼친 Actor 제외), `AdoptLevelBody` 편입 전 콜백 `LevelBodyLoaded`, `TryoutLevelAdoption::nativeDataError`, 시험 |
| 9 | 2026-12-16 | NP2 리뷰 반영(40.8절): 노드는 Tryout에 실리는 본문 노드에서 고름(편집 본문 노드 `LevelBodyEncodeResult::nodes`·`WorldBodyEncodeResult::nodes`에서 후보, hook 객체가 있을 때만 Tryout과 같은 다시 쓰기로 실리는지 확인 — `LevelRecodeNodeCheck`, 노드 찾기 공용 `BuildLevelEntityTable`·`FindLevelEntityNode`), `World::MakeEntityRef` 다단 경로 이름이 이어 붙던 버그 수정(되찾기 확인이 잡음), 이름 경로가 노드로 돌아오는지 확인(지금 이름 규칙으로는 늘 돌아옴 — 바뀌면 InvalidArgument), 판정 오류 로그에 노드, `nativeDataNodes`는 본문 노드 수, 시험 보강 |
| 7 | 2026-12-16 | NP1 리뷰 반영(40.6절): 짝은 같은 클래스가 선언(파생 한쪽 다시 선언·이름 가림으로 짝이 깨지면 RMC2906), read hook은 되살리기에서 등록 전(`WorldRestoreLoaded`), native 실패는 구조 실패와 따로(`LastNativeData`·`nativeDataFailed`), 블록 색인은 늘 올라감·`Reserve` 넘침, 오류 목록 보강, 시험 추가 |
| 10 | 2026-12-16 | EF1 세부(40.9절): 타입 hook `CollectEditCompanions(EditCompanions&)`(CN-D31), 편집 진입점 (1b) 모으기·검사, `EditBatch::companions`, Interactive 시작 값·Cancel 되쓰기, Transaction 첫 기록 규칙 기록(15장 개정 6), 시험 |
| 11 | 2026-12-16 | EF1 리뷰 반영(40.9절): hook은 kind로 거르지 않음(Interactive는 Begin 한 번), 관찰자 사실 정정(`AssetEditing`은 동반 필드를 override로 기록하지 않음), 강한 참조 동반 필드 원인 로그, Busy는 Begin hook보다 먼저, fixture 파일, 시험 보강(재번호·다중 객체 Cancel·부분 철회), UE 경로 |
| 12 | 2026-12-16 | Sparks EI6f3 요청 접수(40.1절): OS1(`outerSubsystems` 칸)·RM1(거래 기록·선택 remap, revisedTypes) 단계, 순서 EF1 → OS1 → SN1 → RM1 |
| 13 | 2026-12-16 | OS1 세부(40.10절): 세션 설정 칸, 셸 표 `ShellOuterSubsystems`(키 → 바깥 subsystem, Render·Sparks가 함께 쓰는 창 하나), 시험 |
| 28 | 2026-12-16 | DS1 세부(40.15절): `SpawnPrepare`·`SpawnActorRecorded` prepare 겹침(지연 Spawn → prepare → FinishSpawning → 생성 기록 하나), prepare가 만든 Component·일반 하위 객체는 부분 트리, 실패면 Actor째 끝내고 기록 없음, 기록부 준비 구간(`BeginSpawnPrepare`·`EndSpawnPrepare` — 기록 진입 Busy, 값 편집 관찰은 위반 표시) |
| 29 | 2026-12-16 | DS1 리뷰 반영(40.15절 3·4·7): 위반 편집 객체의 패키지를 기록 없는 변경으로 모음(`MarkPackages` — 바뀜 알림·열린 Transaction의 기록 밖 변경), 준비 구간의 Undo 출처 편집(기록부 밖 코어 적용)도 위반, 확보한 기록 자리를 쓰는 `RecordStructural`도 Busy, 미룬 비우기는 `EndSpawnPrepare`가 아니라 진입점이 끝날 때(`ResetIfRequested` 공개), FinishSpawning 실패 로그 따로, 시험 보강 |
| 30 | 2026-12-16 | 지형 TNR21 접수(40.1절), 단계 TC1·EW1(40.4절), 세부 40.16절: 닫기 직전 통지 `TransactionClosingListener`(End 깊이 1 → 0 확정 전, 같은 Transaction에 기록, 그 안 Begin은 중첩·같은 Transaction End·Cancel은 Busy, Cancel·빈 닫기 경로 규칙), `Limits()`, 준비 구간 End·Cancel Busy, 편집 World 서비스 목록 `EditorWorldServices`(등록 순 시작·역순 끝, 열린 World에 늦게 단 것은 바로 시작, 시작 실패는 열기 실패, 끝은 문서·기록부가 살아 있을 때) |
| 31 | 2026-12-16 | TC1 리뷰 반영(40.16절 1·5): 통지가 열고 돌아온 Interactive 편집·준비 구간·배타 상호작용도 중첩 Transaction처럼 Fatal, 확보한 기록 자리(`ReserveStructural`)는 통지 전에 비움(통지 안 `RecordStructural`이 진입 검사를 건너뛰지 않게), `Cancel`의 통지 중·준비 구간 Busy는 id 검사 뒤(이미 취소된 id는 성공 무동작 — End와 같게), 열린 Interactive 편집 중 통지 안 값 편집 규칙, 시험 보강 |
| 32 | 2026-12-16 | Ignis WTR1(World Settings 패널·아웃라이너 World 줄)·WTR2(Tryout prepare·populate 나눔) 접수(40.1절), 단계 WSP1·WSP1b·TRP1(40.4절 — 세부는 착수 때, Ignis WT 단계 뒤) |
| 33 | 2026-12-16 | 지형 TNR18 접수(40.1절), 단계 PS1(40.4절), 세부 40.17절: 서비스 저장 전 함수 `saving`(문서 저장·자동 저장 사본, idle 검사 뒤 쓰기 전, 돌아온 뒤 기록부·drag 재검사는 Fatal, World 미정착은 Busy), 기록 없는 편집 구간 `UnrecordedEditScope`(열린 Transaction 없을 때만, Warning 없이 dirty, 구간 안 `NoteUnrecorded`는 닫을 때 한 번), `HasPackageTracker()` |
| 34 | 2026-12-16 | EW1 리뷰 반영(40.16절 4·5): 목록이 끝날 때 남은 등록은 Error가 아니라 Fatal(남은 토큰이 나중에 부서진 목록에 닿는다), started가 불리는 동안 세션은 열리는 중(인자만 쓴다), 놓는 길 목록에 `ClosePackage`, 시험 보강(구독 떼기·늦은 Add의 기록부·ended와 늦은 started 안 Add Busy·끝이 `worldEnded` hook 앞) |
| 35 | 2026-12-16 | PS1 구현 맞춤(40.17절 2·4): 기록 없는 편집 구간이 열린 동안 `CheckIdle`도 거짓(저장·자동 저장이 구간 중간 상태를 쓰지 않는다 — `Availability` 사유 "An unrecorded edit is in progress"), 시험 목록에 늦게 단 서비스 시작 실패·World 없는 `NotifySaving` |
| 36 | 2026-12-16 | PS1 리뷰 반영(40.17절 1·2·4): 저장 전 hook 뒤 재검사는 hook 전 상태와 견준다(idle이던 것이 아니게 됨·열린 Interactive 편집 수·drag 수가 늚·배타 상호작용이 새로 열림이면 Fatal — `CheckIdle`은 열린 편집·배타 상호작용을 보지 않는다), 서비스 콜백(started·ended) 안 저장은 Fatal, `BeginUnrecorded`는 객체 교체 구간·열린 Interactive 편집도 Busy, 구간 안에서 연 Interactive 편집이 닫을 때 남으면 Fatal, 구간이 열린 채 기록부가 끝나면 Fatal, 시험 보강 |
| 37 | 2026-12-16 | 지형 TNR23 접수(40.1절), 단계 WA1(40.4절), 세부 40.18절: `EditorWorldServices::OpenAsset`(에셋 세션 패키지 집합의 `Open`을 넘긴다 — World 없음 NotReady, ended 안 Busy), `StartWorld(world, history, assets)`, 콜백·구독자·기록 없는 편집 구간 안 열기 허용(집합 Registry는 World Registry와 따로이고 기록부 관찰자는 World Registry에만 걸린다), 연 패키지는 집합이 쥔다(서비스는 놓지 않는다 — handle은 세대 검사) |
| 38 | 2026-12-16 | WA1 리뷰 반영(40.18절 4·5): 레벨 열기 실패의 `CloseOpened`가 started 안에서 연 패키지도 닫는다, 시험은 자리마다 닫은 패키지를 새로 열고(인스턴스 만들기 경로) undo·redo 수·`CheckIdle`을 보며 레벨이 아닌 에셋을 연다, 없는 id의 진단은 None, 닫는 주체는 집합 `Close` |
| 39 | 2026-12-16 | 지형 TNR23 2·3과 1의 읽기 접근, 단계 WA2(40.4절), 세부 40.19절: `EditorWorldServices::AssetPackages`(World 없음·ended 안 null), 서비스 `packagesChanged`와 `NotifyPackagesChanged`(빈 목록은 모름, 콜백 안이면 바깥 호출이 끝난 뒤 전달), 원천 `EditorWorldAssetNotices`(에셋 기록부 통지·`OnPackagesClosed`), 서비스 `tick`과 `Tick`(셸 프레임 갱신, Tryout 세션 중 부르지 않음 — UE `LandscapeSubsystem`), `TransactionHistory`의 `Finalized` 통지가 패키지 목록을 싣는다 |
| 43 | 2026-12-17 | Sparks EI6f3b2가 셸 원천 함수 `ShellTagSources`를 SparksDictionaryExport `SparksConfigSources`(`CollectSparksConfigDirectories`·`AddSparksTagSources`·`BuildSparksTagDictionary`)로 옮긴 사실(40.12절 2) |
| 44 | 2026-12-17 | WSP1 세부를 41장(World Settings 패널·아웃라이너 World 줄)으로 — 단계 WSP1a–WSP1d(40.4절 WSP1 행) |
| 45 | 2026-12-24 | 기능 모듈의 명령은 55장(SC1), 40.14절 2의 명령 테이블 |
| 47 | 2026-12-24 | 지형 TN12b1: `SpawnActorsRecorded`·`AddComponentsRecorded`(여럿을 단계 하나로), 40.15절 8 |
| 48 | 2026-12-25 | 지형 TN11e2: 편집 World 서비스의 `suspended`와 `EditorWorldServices::Suspend`(40.19절 3) — Tryout이 `Tick`을 멈출 때 진행 표시와 프레임 요구를 거둔다 |
| 50 | 2026-12-28 | `TransactionHistory::HasOpenEdit`(40.16절 1 — 닫기 직전 구독자가 자기 객체의 편집만 고른다, InputActions 9.6절) |
| 49 | 2026-12-28 | 가상 텍스처 VT7a: `EditorWorldServices::OpenHistory`(40.19절 1). World마다 할 일이 없어 서비스를 등록하지 않는 모듈의 버튼이 쓴다 |
| 41 | 2026-12-16 | Ignis WTR2 세부(40.20절): Tryout 본문 prepare `PrepareTryoutLevel`·편입 `AdoptPreparedTryoutLevel`(TRP1a), TryoutSession 연결은 Ignis WT3(TRP1b) |
| 40 | 2026-12-16 | WA2 리뷰 반영(40.19절 2·4·5): 패키지 닫기 알림 `NotifyPackagesClosed`는 늘 모았다가 다음 바깥 호출에서 전달(집합 `Close` 도중 다시 열기가 삭제·`Reload`를 깨지 않게), Add 실패 경로도 모은 알림을 전달, 알림 고리 상한 `MaxNoticeRounds`, 값만 바꾼 통지의 목록 복사 실패 한계, 콜백 안 `Tick`·레벨 저장 Fatal, 시험 보강 |
| 27 | 2026-12-16 | Localization LZ5a2d2b·지형 TNR22 접수(40.1절), 단계 TS1·DS1(40.4절 — RM1 뒤 받은 순서), TS1 세부(40.14절): Strata 명령 모드 `--run=text-sync`(셸 없이 리플렉션 모듈 시작·등록기 → `RunTextSyncCommand`, 프로젝트면 호스트가 `--project` 붙임, 종료 코드), 빠진 리플렉션 모듈 11개 `DynamicModules`·UnrealExchange 플러그인 켬 |
| 26 | 2026-12-16 | RM1 교차검증 반영(15장 개정 8·18장 개정 20·ChangeNotification 개정 25): 다시 묶기는 같은 값 형 레코드만, 상자 안 weak 교체, ended 기록별 처리, 있음 고정 다시 잡기, 셸 순서 `NotifyFrameEnd` → Remap, `HoldBusy` 뺌 |
| 25 | 2026-12-16 | RM1 세부(15장 개정 7 15.13절·18장 개정 19 18.4절·ChangeNotification 개정 24 CN-D32): `ObjectReplaceScope` 교체 구간, `TransactionHistory::RemapObjects`(handle 교체·FieldId 다시 묶기·ended면 비움), `StructuralStep::RemapObjects`, `SelectionSet::Remap`·`SelectionCause::Reinstanced`, 저장 중 `HoldBusy`, 나눔 RM1a·RM1b |
| 24 | 2026-12-16 | SO1 리뷰 반영(40.13절 5): 구조 기록 준비(`Prepare`)는 루트가 없어도 lost로 정하지 않고 쓰기 직전에 다시 본다(한 Transaction에서 만들고 지운 Actor·Component·하위 객체의 undo·redo), 하위 객체의 자리 검사(`CheckSubobjectPlace` — 파괴 대기 Component 포함)를 있음 고정·되살리기·lost 판정이 함께 쓴다, 있음 고정 실패는 생성 실패, 생성이 선언 subobject도 만든다, 기록 없는 삭제는 바깥 강한 참조가 있으면 Unsupported·Discard 실패는 Error 로그, 기록 없는 Actor·Component·하위 객체 삭제 뒤 고정 다시 잡기 |
| 23 | 2026-12-16 | SO1 세부(40.13절): `NewSubobjectRecorded`·`DestroySubobjectsRecorded`, `SubtreeRecord::Roots::Subobject`(Discard·`LoadObjectGraph` 되살리기 — World API 더하지 않음), 있음 고정(만들 때·되살릴 때 `RootRef`, 덮는 단계 뒤 지금 상태에 맞춤), 시험 목록. 17장 개정 23 |
| 22 | 2026-12-16 | LevelPackage TNR13a(40.8절 1): 용도 `LevelSave`(레벨 패키지 저장·열기 — 디스크 byte라 형이 판 번호를 둔다), 노드 하나용 `WriteNodeNativeEditData`·`ReadNodeNativeEditData` |
| 21 | 2026-12-16 | SN1b 리뷰 반영(40.12절): `tagFiles`도 바깥 사전과 함께면 InvalidArgument, 셸 시작 뒤 C++ 선언 한계, 시험 목록을 실제 구현에 맞춤 |
| 20 | 2026-12-16 | SN1b 구현 세부(40.12절): 결합하지 않은 `sharedTags`는 InvalidArgument(`IsNativeTagsBound`), 셸 원천 함수 `ShellTagSources`(Sparks 사전과 공용), 실패 알림은 알림 목록이 붙은 뒤 |
| 19 | 2026-12-16 | 지형 TNR20 접수(40.1절): 일반 하위 객체 기록 생성·삭제, 단계 SO1(40.4절 — SN1 뒤·RM1 앞) |
| 18 | 2026-12-16 | SN1a 리뷰 반영(40.12절): 바깥 pool 계약 검사(닫힌 pool·한도는 InvalidArgument — HostSettings·Engine·AssetTypeSession), `HostSettingsOptions::names`, Strata 셸 pool 한도(1,048,576 entry·64 MiB — Play를 되풀이해도 회수하지 않는다), 6항 시험을 실제 구현에 맞춤(TryoutSession 연결 시험, self-test 포인터·Warning 0) |
| 17 | 2026-12-16 | SN1 세부(40.12절): `HostSettings` 바깥 pool, `EngineConfig::sharedNames`·`sharedTags`, `AssetTypeSession` 바깥 pool, 셸 pool 하나(호스트 설정 pool), 셸 태그 사전 `ShellTags`(편집 World·Tryout Engine), 단계 SN1a·SN1b |
| 16 | 2026-12-16 | 지형 TNR19 접수(40.1절)·EQ1 세부(40.11절): `EditQuery::origin`, 편집 진입점은 요청 origin, `CanEditTargets`·명령 검증 `CheckField`는 origin 인자. TNR17 상태(지형이 안 씀). Sparks 32.103 몫을 RM1(교체 구간·CheckIdle 저장 Busy·f3-D9)·SN1(S2 불변식) 행에 더함 |
| 15 | 2026-12-16 | OS1 리뷰 반영(40.10절 5·6): Shutdown 실패는 원인과 함께 Fatal(Engine CreateWorld 실패 정리와 같다), 끝 hook 안의 Open·Close·ClosePackage는 Fatal, `ShellOuterSubsystems::Add`는 key의 typed 조회 형 포인터, 시험(Initialize 실패 열기·subsystem Initialize가 창을 봄·길마다 Destroyed) |
| 14 | 2026-12-16 | Sparks f3-D3(ScriptRuntime 32.102절) 접수: 편집 World 끝 hook `EditorLevelSessionConfig::worldEnded`(Shutdown 성공 뒤·소멸 전, 열기 실패 World 포함), `ShellLevels` 인자, 시험(40.10절 5·6) |

### 40.8 NP2 세부(개정 8)

UE 근거: PIE World는 `UEditorEngine::CreatePIEWorldByDuplication`이 편집 World 패키지를 `StaticDuplicateObject`(`PPF_DuplicateForPIE`)로 복제해 만든다. 객체 `Serialize`가 리플렉션 밖 데이터도 쓰므로 `ULandscapeComponent` 편집 원천이 따라가고, 컴포넌트 등록(`UWorld::InitializeActorsForPlay` → `RegisterAllComponents`)은 복제가 끝난 뒤다. Rocks Tryout 복제는 리플렉션 본문(편집 구성 본문 → 쿠킹 다시 쓰기 — 35장 STD176)이라 native 데이터를 따로 싣는다. 지형 TNR13(레벨 패키지 bulk)을 기다리지 않는다: 그 길은 디스크 패키지이고 Tryout 본문(`EncodeLevelBody`)에는 bulk가 없다. TNR13 뒤에도 저장하지 않은 편집은 이 길로만 Tryout에 간다.

1. **용도(ObjectRuntime `Object/NativeEditData.h`).** `enum class NativeEditDataPurpose : uint8 { Undo, Tryout, Duplicate, LevelSave }`(UE `PPF_DuplicateForPIE`·`PPF_Duplicate` 대응, LevelSave는 레벨 패키지 저장·열기 — [LevelPackage 7.3절](../LevelPackage/07-ComponentData.ko.md), byte가 디스크에 남아 형이 판 번호를 둔다). 노드 하나용 `WriteNodeNativeEditData`·`ReadNodeNativeEditData`도 같은 헤더다(블록 함수가 이 둘을 쓴다). `NativeEditDataWriter(out, purpose)`·`NativeEditDataReader(bytes, purpose)`가 싣고 hook은 `Purpose()`로 본다. `AppendNativeEditData`·`ApplyNativeEditData`는 마지막 인자 `purpose`(기본 `Undo` — 구조 스냅샷 NP1)를 받아 넘긴다. 형은 용도마다 다른 byte를 써도 되지만 같은 용도의 write·read가 짝이다(블록은 용도를 적지 않는다 — 쓰는 쪽과 읽는 쪽이 같은 용도를 넘긴다). Duplicate는 NP3(복제·붙여넣기)의 몫이다.
2. **노드 목록 공용 판정.**
   - ObjectRuntime `Result<bool> HasNativeEditData(registry, access, node)`: 그 객체의 형에 write hook이 있는지다(에디터 데이터 빌드가 아니면 늘 거짓). 오류: Resolve·타입 조회의 오류.
   - World `World/LevelStrip.h` `Result<bool> IsUnderEditorOnlyClass(registry, access, node)`: 자신이나 Outer 사슬에 EditorOnly 클래스 객체가 있는지다(쿠킹 Strip과 같은 규칙 — LevelStrip 안의 판정을 공개로 옮긴다). 오류: 객체 접근 오류.
   - `ApplyNativeEditData`는 null 노드를 가리키는 레코드를 `NotFound`와 Error로 건너뛴다(복제 쪽이 노드를 찾지 못했다 — 형 대조보다 먼저).
3. **본문(`LevelAssetsEditor/TryoutLevelCopy.h` `TryoutLevelBody`).** 새 칸 `nativeData`(블록 판 1 — 용도 Tryout)와 `nativeNodes`(`Array<EntityRef>` — 블록 노드 목록, 레코드 색인이 가리킨다). 둘 다 값이다(Registry에 묶이지 않는다 — 본문을 다른 스레드로 옮겨도 된다).
4. **쓰기(`EncodeLevelForTryout`).** 노드는 Tryout World에 실제로 실리는 객체여야 한다(개정 9 — Outer로 고르면 본문에 없는 객체가 섞여 Tryout을 시작할 때마다 NotFound가 난다). 본문은 graph Include 발견(참조로 닿는 객체·Outer 조상 먼저)이고 저장 불가 객체(Transient·Deprecated 클래스·Runtime 출처 — graph `UnsaveablePolicy::Exclude`)를 빼며, Tryout 다시 쓰기(쿠킹 구성)는 EditorOnly 클래스 객체를 빼고 EditorOnly 필드를 따라가지 않는다. 그래서:
   - 본문 인코딩 결과의 노드 목록(`LevelBodyEncodeResult::nodes` — `WorldBodyEncodeResult::nodes`, graph 저장 노드 handle, local ID − 1 순, 개정 9에서 더함)에 write hook이 있고(`HasNativeEditData`) `IsUnderEditorOnlyClass`가 거짓인 객체가 없으면 블록·노드를 비운다(대부분의 레벨 — 더 하는 일이 없다).
   - 있으면 그 후보(본문 노드 순서)의 이름 경로를 만들고(아래), 편집 구성 본문을 Tryout과 같은 다시 쓰기(`level_detail::RecodeLevelBodyCooked` — 임시 Registry 해석·EditorOnly Strip·쿠킹 구성 인코딩, 문맥 값은 Tryout과 다른 것)로 한 번 돌려 후보마다 쿠킹 본문에 실리는지 본다(`LevelRecodeNodeCheck{nodes, carried}` — 임시 Registry에서 이름 경로로 찾아 쿠킹 본문 노드에 있으면 1, 없으면 0. 편집 구성 본문에서 경로가 풀리지 않으면 InvalidArgument·Error 로그). 실리는 후보만 노드다. 쿠킹 구성 인코딩을 편집 World에 바로 돌리지 않는 것은 그 인코딩이 Strip한 Registry만 받기 때문이다(`EncodeLevelBody` 계약 — Strip 전 편집 World는 InvalidArgument). Outer만 있고 리플렉션 참조로 닿지 않는 Inner, 저장 불가 객체(편집 본문에 없다 — 후보가 아니다), EditorOnly 필드로만 닿는 Inner(다시 쓰기가 뺀다 — 수를 Info 로그로 남긴다), EditorOnly 클래스 아래 객체는 노드가 아니다(Tryout에 없는 객체라 실을 곳이 없다). 다시 쓰기는 hook 객체가 있는 레벨만 한 번 더 한다(Tryout 시작 비용 — 대부분의 레벨은 0).
   - 배치로 펼친 Actor(`Level::SpawnedActors()`)는 본문 graph에 없고 Tryout이 배치 기록으로 다시 펼치므로 노드가 아니다(저장·불러오기와 같다 — 배치 노드의 native 데이터는 배치 기록이 싣지 않는다, Prefab 후속).
   - 노드마다 `World::MakeEntityRef(allocator, node, level)`(같은 레벨 값 entityGuid와 Actor 아래 이름 경로 — WE-D19)을 만들고, 편집 World에서 `World::Resolve(ref, level)`이 같은 노드로 돌아오는지 본다(개정 9 — 이 확인이 `MakeEntityRef`가 조각 이름 버퍼를 비우지 않아 다단 경로의 이름이 이어 붙던 버그를 잡았고 같은 개정에서 고쳤다). 지금 Registry 이름 규칙으로는 늘 돌아온다 — Outer가 있는 객체는 이름이 있고(빈 이름 대표 자식은 outermost Outer 아래만이라 Actor 아래에 없다), `ValidateNameComponent`가 구분자 `.`을 거부한다. 이 확인은 경로·이름 규칙이 바뀌어도 다른 객체에 조용히 읽히지 않게 하는 검사이고, 돌아오지 않으면 InvalidArgument다. 블록은 `AppendNativeEditData(..., Tryout)`다.
   - 오류(Encode 실패 — Tryout 시작 실패, `out`은 빈 본문): 판정·노드 확인 다시 쓰기·`MakeEntityRef`의 오류, 이름 경로가 노드로 돌아오지 않음 InvalidArgument(모두 노드 slot과 함께 Error 로그), `AppendNativeEditData`의 오류(hook 실패 등). 조용히 노드를 빼지 않는다.
5. **편입 전 콜백(LevelAssets `LevelAssets/LevelAdopt.h`).** `struct LevelBodyLoaded { void (*function)(void* user, ObjectHandle level) noexcept; void* user; }`를 `AdoptLevelBody`의 마지막 인자(기본 비움)로 받는다. Commit·쿠킹 본문 검사 뒤·`World::AdoptLevel`(장부·등록·FinishSpawning) 전에 한 번 부른다(NP1 읽는 때와 같다 — 40.6절 1). 실패를 돌려주지 않는다 — 콜백이 자기 실패를 기록한다. 콜백 안에서 World 구조(Spawn·파괴·부착)를 바꾸지 않는다. Commit·검사가 실패하면 부르지 않는다.
6. **읽기(`AdoptTryoutLevel`).** `nativeNodes`가 있으면 `LevelBodyLoaded`를 넘긴다. 콜백은:
   - Level의 `Actors()`에서 entityGuid(`Actor::GetEntityGuid` — 같은 레벨 값) 표를 만들고, `nativeNodes`마다 Actor를 찾아 subPath를 Registry `FindChild`로 이름마다 내려간다(World 장부 전이라 `World::Resolve`를 쓰지 않는다 — 4의 노드 확인과 같은 `level_detail::BuildLevelEntityTable`·`FindLevelEntityNode`).
   - 찾지 못한 노드는 Error("Native edit data node {Index} ({Entity} {Path}) is not in the tryout level")이고 null로 둔다(2 — Apply가 그 레코드를 NotFound로 건너뛴다).
   - `ApplyNativeEditData(..., Tryout)`를 부른다.
   - 결과는 `TryoutLevelAdoption::nativeDataError`(첫 오류 — None이면 모두 읽음)와 `nativeDataNodes`(본문의 노드 수 — `nativeNodes` 수, 찾지 못하거나 읽기에 실패한 노드도 센다)다. 4의 고르기로 노드는 Tryout 본문에 있으므로 찾지 못함은 어긋남이다(Error). native 실패는 편입 실패가 아니다(NP1과 같다 — 객체는 있고 native 상태만 형이 정한 빈 상태, 원인은 Error 로그). Tryout 세션은 결과를 그대로 둔다(로그가 알린다).
7. **시험.**
   - ObjectRuntime(FoundationTests): writer·reader `Purpose()`가 넘긴 용도(Append·Apply 기본 Undo), null 노드 레코드 NotFound(뒤 레코드는 읽음), `HasNativeEditData`(hook 있는 형·없는 형·파생 물려받음).
   - World(EngineTests): `IsUnderEditorOnlyClass`(자신·Outer가 EditorOnly·아님).
   - LevelAssets(EngineTests): `LevelBodyLoaded`가 Commit 뒤 한 번, 그때 Level은 아직 편입 전(`IsAdopted` 거짓)이고 handle이 넘어옴, 허가·Commit(Validate 전 stage)이 실패하면 불리지 않음(쿠킹 본문 검사 실패는 시험하지 않는다 — `CookedLoad`는 지금 늘 성공이다, LD5는 LevelScript 단계), 편입이 AlreadyExists로 실패해도 콜백은 그 전에 불림(개정 9). `LevelBodyEncodeResult::nodes`가 graph 노드 수와 같고 첫 노드가 Level.
   - LevelAssetsEditor(`TryoutLevelCopyTests`): native payload component(`WorldTestFixtures` `NativePayloadComponent` — hook 때 용도·등록 상태를 기록)를 단 Actor·Inner가 있는 편집 레벨을 Tryout World에 복제하면 payload 그대로, read hook은 등록 전·용도 Tryout. EditorOnly Actor 안과 EditorOnly Component 아래의 hook 객체는 노드에 없음(EditorOnly Actor의 entityGuid가 `nativeNodes`에 없음). 읽기 실패 형(poison)은 편입 성공·`nativeDataError` CorruptData·payload 빈 상태. 쓰기 실패 형은 Encode 실패. native 노드가 없으면 블록·노드가 비고 콜백을 넘기지 않음. 개정 9: hook 있는 Actor 자신(빈 경로)·Component 아래 이름 있는 Inner(다단 경로 — Component 이름 `.` Inner 이름 그대로)가 본문 노드 순서로 실리고 payload 그대로, Outer만 있는 Inner·EditorOnly 필드로만 닿는 Inner는 노드가 아님, 본문의 노드 경로를 바꾸면 그 노드만 NotFound·Error 로그이고 다른 노드는 읽힘. 배치로 펼친 Actor 제외는 본문 graph가 펼친 Actor를 담지 않는 것(`EncodeLevelBody` — Level `spawnedActors`는 Transient 필드라 graph가 따라가지 않는다)에 기대며 따로 시험하지 않는다(Prefab 배치 fixture가 이 시험 모듈에 없다 — 배치 native 데이터 후속 때 함께).
   - 회귀: Tryout 세션 시험·self-test Tryout.

### 40.9 EF1 세부(개정 10)

UE 근거: `UObject::Modify`(`Runtime/CoreUObject/Private/UObject/Obj.cpp`)가 `SaveToTransactionBuffer`(`UObjectGlobals.cpp`)를 거쳐 `GUndo->SaveObject`로 객체 전체를 기록한다(`Editor/UnrealEd/Private/EditorTransaction.cpp` `FTransaction::SaveObject` — 객체의 첫 `Modify`만). 그래서 `PostEditChangeProperty`가 편집 속성 말고 다른 속성(지형 `ALandscapeStreamingProxy`의 덮어쓰기 표지)을 써도 undo가 함께 되돌린다. Rocks Transaction은 편집 항목의 최상위 필드만 기록하고(15장 15.4절 — ChangeNotification CN-D28 (b)) hook 안에서 다시 부른 `EditObjects`는 Interactive 편집 중 Busy라, 형이 함께 쓰는 필드를 편집 전에 알리게 한다(TNR17).

1. **타입 hook(ChangeNotification CN-D31).** `Result<void> CollectEditCompanions(EditCompanions& out) const noexcept`. 매개변수 형식 `EditCompanions`(ObjectRuntime `Object/EditChange.h` — 형식은 모든 빌드, 감지·호출은 에디터 데이터 빌드)는 입력 `Change()`(그 편집 항목의 `EditChange` — 같은 편집의 `BeforeEdit`가 받는 값과 같다: object·memberField·path·pathIndex·kind·origin·objectIndex·batchSize, write 이하 칸은 뜻이 없다)와 `Result<void> Add(Guid field)`(함께 쓰는 최상위 FieldId를 더한다 — 할당 실패 OutOfMemory)를 준다. 감지·모양 검사·상속은 CN-D17·CN-D27과 같다(RMC2906, `RuntimeTypeOps::editHooks`의 새 칸 `collectEditCompanions`, 빈 칸은 기반 레코드에서 물려받는다). hook은 알리기만 한다(const — 편집·Registry 구조 변경을 하지 않는다). 무엇을 알릴지는 형이 정한다 — origin으로 거른다(지형: 덮어쓰기 가능 필드를 origin User·Tool이 바꾸면 `overriddenSharedProperties`). kind로 거르지 않는다(개정 11): Interactive 편집은 Begin에서 kind Interactive로 한 번만 묻고, 그 뒤 Update·Commit의 `AfterEdit`가 쓸 필드도 그 답으로 기록한다 — Committed일 때만 알리면 drag가 쓴 동반 필드가 기록되지 않는다.
2. **모으기(`EditObjects`·`EditField`·`InteractiveEdit::Begin` — CN-D19 새 단계 (1b)).** (0) 같은 값 제외·(1) `CanEdit` 뒤, (2) 관찰자 `OnBeforeEdit` 전에 객체마다 항목 순서로 hook을 부른다(hook 없는 형은 건너뛴다). 객체마다 모은 필드는:
   - 그 객체 형의 최상위 필드여야 한다(스키마 — 기반 필드 포함). 아니면 InvalidArgument와 Error("Edit companions of {Type} name field {Field}, which is not a top-level field of the type")다.
   - 같은 객체 안의 중복과, 이번 편집 항목의 최상위 필드(이미 기록된다)는 뺀다.
   - hook 오류는 그 오류와 Error 로그(형 이름·객체 slot)다.
   - 실패하면 편집은 아무것도 하지 않는다(관찰자·`BeforeEdit`를 부르지 않는다 — `CanEdit` 거부와 같은 자리, 반환은 Failure).
   `ApplyUndo`(origin Undo — 기록 그대로 되쓴다)는 모으지 않는다.
3. **싣기.** `EditBatch::companions`(`Span<const EditCompanion>`, `struct EditCompanion { uint32 objectIndex; Guid field; }` — objectIndex는 `batch.objects` 색인, objectIndex 순, 객체 안은 처음 알린 순)다. 그 편집의 Before·After·Cancelled batch가 모두 같은 목록이고(Interactive는 Begin부터 Commit·Cancel까지), `OnUndoApplied` batch는 비어 있다. 관찰자는 쓰지 않아도 된다(개정 11 정정 — 편집 관찰자는 `TransactionRecorder`(기록), `EditDocument`(문서 dirty — 같은 객체라 그대로), `AssetEditing`(override 기록)이다. `AssetEditing`은 항목 경로만 override로 기록하고 동반 필드는 기록하지 않는다: 동반 필드는 형이 쓴 파생 값이라 기본값과 다르면 저장되고 같으면 기본값을 따른다 — UE도 `PostEditChangeProperty`의 부수 쓰기를 사용자 override로 표시하지 않는다).
4. **Interactive.** Begin이 한 번 모은다(Update·Commit은 다시 모으지 않는다 — drag 동안 집합이 고정이다, UE도 drag 시작의 `Modify` 한 번이 기록이다). 객체마다 항목 최상위 필드와 그 객체의 동반 필드의 시작 값(메모리 값)을 상자로 둔다(강한 참조를 담은 필드는 항목이든 동반이든 참조 기록으로 둔다 — 개정 46, ChangeNotification 개정 30). Cancel은 그 객체의 항목 필드와 동반 필드를 한 묶음으로 되쓴다(원자 — `ApplyUndo`와 같은 되쓰기). 참조 기록도 담지 못하는 모양의 동반 필드는 Unsupported이고, 형이 고른 것이라 원인 Error 로그를 남긴다(개정 11). 진행 중 표시(Busy)는 Begin의 `CanEdit`·동반 필드 hook보다 먼저 올린다(개정 11 — hook 안의 다른 편집도 Busy).
5. **기록(EditorBackend `TransactionHistory` — 15장 15.4절 개정 6).** `RecordBefore`가 객체마다 항목 필드 다음에 그 객체의 동반 필드를 같은 첫 기록 규칙·같은 기록 방식(값 상자, 강한 참조는 참조 기록, 실패는 "기록 불완전")으로 기록한다. `ResolveAfter`의 "이번 편집이 쓴 칸"에 그 객체의 동반 필드를 넣는다(재진입 같은 칸 규칙도 같다). 철회(`WithdrawEdit`·쓰지 못한 객체)는 편집 번호로 하므로 그대로 된다. undo·redo는 대상 필드를 되쓰므로 동반 필드도 되쓰고 `AfterUndo`·`OnUndoApplied`의 fields에 들어간다.
6. **시험.**
   - ObjectRuntime(FoundationTests — fixture `ReflectionTestFixtures/EditCompanionFixture.h`(개정 11 — 클래스당 파일)의 형 `EditCompanionTarget`: `value`를 origin User·Tool이 바꾸면 `marker`를 알리고 AfterEdit가 쓰인 편집마다 marker를 올린다, hook 실패·최상위 필드 아님 모드): `EditField`의 Before·After batch에 companions, origin Propagation이면 없음, 항목에 marker가 있으면 빠짐·중복 빠짐, hook 오류는 편집 실패·관찰자 호출 0·값 그대로, 최상위 필드 아님 InvalidArgument·Error 로그, 파생 형이 hook을 물려받음, Interactive Begin batch에 companions·Cancel이 marker를 시작 값으로 되돌림, 같은 값으로 빠진 객체 뒤 objectIndex 재번호, 객체마다 상자 폭이 다른 다중 객체 Cancel(개정 11), 강한 참조 동반 필드의 Cancel이 참조를 시작 대상으로 되돌림(개정 46).
   - meta(ToolTests `Meta.EditHooks`): hook 감지·두 빌드 조합 컴파일, 모양 어긋남 RMC2906.
   - EditorBackend(EditorTests): Transaction 안 `EditField` → undo가 value·marker 둘 다 되돌리고 `AfterUndo` fields에 marker → redo, drag Begin·Update·Commit → undo가 둘 다, drag Cancel → marker 시작 값·기록 없음, 한 Transaction의 두 편집 → marker는 첫 값 하나만 기록, 쓰지 못한 객체(NotWritten)의 동반 기록 철회, 두 객체 중 하나만 쓰지 못한 편집(그 객체 기록만 철회 — 개정 11).

### 40.10 OS1 세부(개정 13)

UE 근거: 에디터 World의 `UWorldSubsystem`은 `GEditor`·`GEngine`의 subsystem을 전역으로 찾는다(`GEditor->GetEditorSubsystem<T>()`). Rocks는 World가 `WorldDesc::outerSubsystems` 창 하나로만 바깥을 찾는다(World 16.3절 — 전역 없음). 편집 World의 바깥은 셸이므로 셸이 창을 만든다.

1. **세션 설정(EditorBackend).** `EditorLevelSessionConfig::outerSubsystems`(선택 — `OuterSubsystemLookup`, 기본은 빈 창 → 바깥 조회가 언제나 nullptr). `EditorLevelSession::Open`이 만드는 편집 World의 `WorldDesc::outerSubsystems`로 그대로 넘긴다. 창의 context와 그 뒤 subsystem은 세션보다 오래 산다(World 계약 — Shutdown 끝까지).
2. **셸 표(EditorFramework private `Shell/ShellOuterSubsystems`).** 편집 World의 바깥 subsystem을 키(`SubsystemKey`)로 담는 표다. `Add(key, subsystem)`(빈 키·null은 InvalidArgument, 같은 키는 AlreadyExists, 할당 실패), `Remove(key)`(없으면 아무것도 하지 않는다), `Find(key)`, `Lookup()`(이 표를 context로 하는 창 — 표에 없으면 nullptr)다. 창 하나를 Render(37장 STD194 `RenderSceneEngineSubsystem`, ST9b3)와 Sparks(EI6f3 편집 ScriptSession)가 함께 쓴다. UI 스레드 전용이다.
3. **셸 배선.** `RunWindows`가 표를 `ShellLevels`보다 먼저 만들고(나중에 부서진다) `ShellLevels`가 세션 설정에 `Lookup()`을 넣는다. 표에 넣는 쪽(Sparks `ShellSparksEditScripts`·ST9b3 장면 연결)은 첫 레벨 열기 전에 넣어야 그 World의 subsystem Initialize가 본다(40.2절 5와 같은 규칙 — 늦게 넣은 것은 다음 조회부터 보이지만 이미 Initialize한 subsystem은 다시 찾지 않는다). 지울 때는 그 subsystem을 쓰는 레벨을 먼저 닫는다.
4. **시험.** EditorBackend(`EditorLevelSessionTests`): 창을 준 세션의 편집 World `FindOuterSubsystem`이 그 subsystem, 없는 키 nullptr, 창 없는 세션은 nullptr. EditorFramework(`ShellOuterSubsystemsTests`): Add·Find·Remove, 같은 키 AlreadyExists·빈 키·null InvalidArgument, `Lookup()` 창이 표를 읽음(뒤에 넣은 것도 보임).
5. **편집 World 끝 hook(개정 14, Sparks f3-D3).** 바깥 subsystem은 World subsystem이 아니어서 World의 Deinitialize를 받지 못한다. Tryout World는 Engine `EngineClient·EngineSubsystem::OnWorldDestroyed`(Engine 18.6절 — UE `FWorldDelegates::OnPreWorldFinishDestroy`)가 그 자리를 주지만 편집 World는 Engine 밖에서 세션이 만든다. 그래서 세션 설정에 같은 자리를 둔다.
   - `EditorWorldEndHook{ended(context, World&), context}`(EditorBackend 공개, `EditorLevelSession.h`)와 `EditorLevelSessionConfig::worldEnded`(선택 — 비면 부르지 않는다).
   - 세션이 편집 World를 놓는 모든 길(Close·ClosePackage·다른 레벨 Open 앞의 닫기·세션 소멸·Open 실패 정리)이 `World::Shutdown()`을 직접 부르고, 성공하면 `ended`를 한 번 부른 뒤 World를 소멸한다. Engine처럼 생성·Initialize가 끝나지 않은 World(Open 실패)에도 온다 — Initialize 중 바깥 subsystem에 묶였을 수 있다. Shutdown이 실패하면(외부 Borrow·RootRef·생성 허가·hook 안 호출, GC 오류) hook 없이 원인과 함께 Fatal이다(개정 15 — Engine CreateWorld 실패 정리와 같다. 세션은 World를 미뤄 다시 놓을 표가 없다).
   - hook 안에서 World는 정리를 마쳤지만 저장소는 살아 있다(포인터 비교·묶음 해제용). hook 안에서 세션의 Open·Close·ClosePackage를 부르면 Fatal이다(개정 15 — 열기·닫기 재진입은 hook을 받는 World를 소멸시킨다. Engine이 정리 hook 안의 DestroyWorld를 미루는 것과 같은 자리).
   - 셸: `ShellLevels` 생성자가 `worldEnded`를 `outerSubsystems` 다음 인자로 받아 세션 설정에 넣는다. 지금은 빈 hook이고, Sparks EI6f3b가 `ShellSparksEditScripts`를 `ShellOuterSubsystems` 뒤·`ShellLevels` 앞에 만들어(세션보다 오래 산다) 그 hook을 넘긴다. hook 받는 쪽이 둘이 되면 셸이 나눠 주는 표를 그때 만든다.
6. **끝 hook 시험.** EditorBackend(`EditorLevelSessionTests`): Close·ClosePackage·다른 레벨 Open·세션 소멸에서 World마다 한 번(받은 World가 닫힌 그 World), 호출마다 hook 안 World 상태가 `WorldState::Destroyed`, Open 실패(없는 id — 레벨 읽기 실패, World subsystem Initialize 실패 — Created에서 Shutdown)에도 한 번, hook 없는 세션은 그대로 닫힘. 4항 보강(개정 15): catalog World subsystem이 Initialize 안에서 창을 본다.

### 40.11 EQ1 세부(개정 16)

UE 근거: `UObject::CanEditChange(const FProperty*)`(`Runtime/CoreUObject/Private/UObject/Obj.cpp`)는 Details 행 잠금과 `FPropertyNode::IsEditConst`만 묻는다. 코드의 속성 복사(`ALandscapeProxy::CopySharedProperties`의 `CopyProperty` 등)는 묻지 않는다. Rocks는 모든 편집이 `EditObjects`를 거치고 (1)단계에서 늘 `CanEdit`을 부르므로(CN-D19), 형이 출처를 보고 답할 수 있게 질문에 출처를 싣는다. "Propagation이면 `CanEdit` 생략"은 택하지 않는다 — 출처마다 다른 규칙을 형 hook 한 곳에서 보이게 하고, 생략 규칙을 진입점에 숨기지 않으려는 것이다(UE 동작은 형이 Propagation에 참을 내면 같다).

1. **형식(ObjectRuntime `Object/EditChange.h`).** `EditQuery{memberField, path, origin}` — `origin`(`EditOrigin`, 기본 `User`)은 이 편집의 출처다. 형 hook `bool CanEdit(const EditQuery&) const noexcept`의 모양은 그대로다(RMC2906 그대로, 생성 코드 바뀜 없음).
2. **편집 진입점.** `EditObjects`·`EditField`·`InteractiveEdit::Begin`의 (1)단계는 요청의 origin을 질문에 넣는다. undo·redo 적용은 (1)단계가 없다(그대로).
3. **질의 함수.** `CanEditTargets(registry, access, objects, path, origin = EditOrigin::User)` — Inspector 행 잠금 질문은 User다. 명령 계층 검증 `CheckField`(EditorBackend `Commands/CommandValidation`)는 `ToEditOrigin(header.origin)`(User → User, Script·Remote → Tool)을 넘긴다 — 쓰기 전 검증과 코어 진입점이 같은 출처로 묻는다(18.6절 — 같은 거부가 쓰기 전 검증에서 걸린다).
4. **형 쪽 예.** 지형 region: `CanEdit`이 `query.origin`이 User·Tool일 때만 상속·표지 없는 필드를 잠그고, Propagation(주인 → region 복사)은 참이다.
5. **시험.** FoundationTests(`EditObjectsTests` — fixture `EditTarget`의 `CanEdit`이 origin을 기록): `EditObjects`·`EditField`·`InteractiveEdit::Begin`이 요청 origin으로 묻는다, origin으로 잠그는 형은 User 편집 Unsupported·Propagation 편집 성공, `CanEditTargets` 기본 User·인자 origin. EditorTests: 명령 검증이 머리 출처(User·Script)로 묻는다(`CommandProbeComponent` — 기존 locked 판정은 그대로).

### 40.12 SN1 세부(개정 17)

UE 근거: FName 표는 프로세스에 하나다(`FNamePool` 전역 — 에디터·PIE·설정이 같은 표). 게임플레이 태그 관리자도 하나다(`UGameplayTagsManager` 전역 — 에디터 World·PIE World가 같은 태그 번호). Rocks는 전역 대신 소유자가 빌려 주는 하나를 쓴다(EngineRuntime 31.2절·TagDictionary 7절 — 버린 대안 "World마다 pool"과 같은 이유).

지금 사실:
- 셸 프로세스에 이름 pool이 셋이다: 호스트 설정(`HostSettings::names_` — 셸 설정 문맥 `ConfigContext::Names()`), 셸 에셋 타입 세션(`AssetTypeSession::names_` — 에셋 객체·편집 World, 40.5절 3), Tryout Engine(`Engine::names_`)과 Tryout 설정(`ShellTryoutSettings`의 두 번째 `HostSettings`). 편집 World·Tryout World의 Navigation이 설정 pool ≠ World pool로 "different name pool" Warning을 낸다(40.2절 11).
- 편집 World에는 태그 사전이 없다(`WorldDesc::tags` null — `World::Tags()` nullptr). Tryout Engine은 자기 사전을 빌드하고(`EngineConfig::tagDirectories` 비어 C++ 선언만) C++ 태그 번호를 결합한다. 사전 번호는 이름 순 1부터라(TDD5) 원천이 다른 사전 둘은 같은 C++ 태그에 다른 번호를 줄 수 있고, 그러면 나중 결합이 실패한다(TagDictionary 7절) — 셸이 프로젝트 태그로 사전을 결합하면 Tryout Engine이 초기화에 실패할 수 있다. 그래서 둘은 사전 하나를 나눠야 한다.

**SN1a — 이름 pool 하나**
1. **`HostSettings`(HostConfig).** 생성자 `HostSettings(Allocator&, NamePool* sharedNames = nullptr)`: 있으면 자기 pool 대신 그것을 설정 Registry와 문맥에 쓴다(빌림 — 이 객체보다 오래 살고 이미 `Initialize`된 pool, 닫지 않는다). 없으면 지금처럼 자기 pool이고 한도는 `HostSettingsOptions::names`다(개정 18). 바깥 pool이 닫혔거나(`Stats().accepting` 거짓) 한도를 함께 주면 `Initialize`가 Error 뒤 InvalidArgument다(계약 위반은 크게 — Engine·`AssetTypeSession`도 같다, 개정 18).
2. **`EngineConfig::sharedNames`(Engine).** `NamePool*`(선택, 빌림 — Engine보다 오래 살고 `Initialize`된 pool). 있으면 `Engine::Initialize`가 pool을 만들지 않고 `Engine::Names()`·엔진 Registry·`CreateWorld` 기본 pool이 그것이며 `Shutdown`이 닫지 않는다(엔진 Registry·World는 그 전에 다 닫는다 — 남은 lease 검사는 pool 소유자 몫). 한도 `EngineConfig::names`는 쓰지 않는다(소유자가 정했다 — 기본값이 아니면 InvalidArgument, 조용히 무시하지 않는다). EngineRuntime 31.2절에 같은 내용을 더한다.
3. **`AssetTypeSession`(AssetDatabase).** 생성자 끝 인자 `NamePool* sharedNames = nullptr`: 있으면 자기 pool 대신 그것(빌림, `Names()`가 그것, 닫지 않는다). 에셋 명령(AssetCommandlets)은 지금처럼 자기 pool이다.
4. **셸 배선.** 셸 pool은 호스트 설정 pool 하나다(`args.settings->Names()` — 호스트가 셸보다 먼저 만들고 나중에 부순다). `ShellAssets`의 타입 세션, 편집 World(40.5절 3 그대로 — 타입 세션 pool), Tryout 설정 `HostSettings`(`sharedNames`), Tryout Engine(`TryoutStartArgs` → `EngineConfig::sharedNames`)이 그것을 쓴다. 설정 문맥이 없는 셸(시험 호스트)은 타입 세션 pool을 Tryout에 넘긴다(Tryout 설정이 있으면 그것도). 그래서 셸 프로세스의 Name 값은 편집·Tryout·설정 사이에 그대로 옮겨진다. 셸 pool 한도는 Strata 설정 부팅이 준다(1,048,576 entry·64 MiB — 엔진 기본의 16배·4배, 개정 18). 전에는 Tryout Engine pool이 세션마다 닫혀 회수됐지만 이제 Play를 되풀이해도 entry가 셸 끝까지 남는다(UE FName 표와 같다 — 한도에 닿으면 새 intern이 `CapacityExceeded`).
5. **게임 호스트.** `HostSettings`와 Engine을 함께 세우는 호스트(Sandbox `EngineHost`)도 `EngineConfig::sharedNames = settings.Context().Names()`로 같은 Warning을 없앤다 — 그 호스트 담당(렌더)에 알리고 그쪽이 정한다(이 단계는 셸·Tryout만 고친다).
6. **시험(개정 18 — 실제 구현).** FoundationTests(HostConfig): 바깥 pool을 준 `HostSettings`의 문맥 `Names()`가 그 pool, 닫지 않음, 한도와 함께 주면 InvalidArgument. EngineTests: `sharedNames` Engine의 `Names()`·World pool이 그것, Shutdown 뒤에도 pool이 열려 있음, 한도와 함께·닫힌 pool이면 InvalidArgument. AssetDatabase(EngineTests): 바깥 pool 타입 세션, 닫힌 pool InvalidArgument. EditorTests(`TryoutSession`): `TryoutStartArgs::names`가 Engine `Names()`. self-test: 편집 World pool = 셸 설정 pool, Tryout Engine = Tryout 설정 = 셸 설정 pool(포인터 — Navigation은 같은 pool이면 다시 넣지 않는다), 로그에 "different name pool" Warning 0건(개정 18 확인).

**SN1b — 셸 태그 사전 하나(Sparks S2)**
1. **`EngineConfig::sharedTags`(Engine).** `const tags::TagDictionary*`(선택, 빌림 — Engine보다 오래 살고 C++ 태그 결합(`BindNativeTags`)을 마친 사전). 있으면 `Engine::Initialize`가 사전을 빌드·결합하지 않고 `Engine::Tags()`·`CreateWorld` 기본 사전이 그것이며 `Shutdown`이 결합을 풀지 않는다. `tagDirectories`·`tagFiles`와 함께 주면 InvalidArgument(원천이 둘이다 — 조용히 고르지 않는다, 개정 21 `tagFiles`). 결합하지 않은 사전도 Error 뒤 InvalidArgument다(개정 20 — Tags `IsNativeTagsBound(dictionary)`로 본다. Engine이 대신 결합하면 누가 풀지가 흐려진다). 두 검사는 이름 pool 검사와 같이 단계 시작 전에 한다. TagDictionary 7절에 더한다.
2. **셸 사전 `ShellTags`(EditorFramework private).** 셸 시작 때 한 번, Sparks 사전 내보내기(`ShellSparksDictionary`, 34장 STD170)와 같은 원천 — 등록된 C++ 선언과 엔진·프로젝트 `Config/Tags` — 으로 빌드하고 결합한다(원천 읽기·빌드는 두 쪽이 같은 함수를 쓴다 — 개정 20, 개정 43에서 Sparks EI6f3b2가 옮김: SparksDictionaryExport `SparksConfigSources.h`의 `CollectSparksConfigDirectories`(엔진 Config 다음 프로젝트 Config, 같으면 하나)·`AddSparksTagSources`(C++ 선언 + 폴더마다 `Tags`)·`BuildSparksTagDictionary`). 빌드는 에셋 재료 바로 뒤·레벨 재료 앞이고, 실패 알림은 셸 알림 목록이 창에 붙은 뒤(`ShellAssetSource::Start` 자리) `ShellTags::NotifyIfFailed`로 띄운다(개정 20 — 그 전 알림은 보이지 않는다). 빌드·결합 실패는 원인 Error 로그와 알림이고 사전 없이 계속한다(편집 World `Tags()` nullptr — Sparks 태그 리터럴이 그 World에서 거부된다. 셸을 멈추지 않는 것은 깨진 원천 파일을 고칠 편집기가 떠 있어야 해서다). 원천이 바뀌어도 다시 빌드하지 않는다(실행 중 재빌드는 TagDictionary TDD6 — Sparks EI6 reload 몫, Sparks 사전 파일은 따로 다시 쓴다). 그래서 셸 시작 뒤 등록되는 C++ 선언(나중 모듈 적재·핫 리로드)은 결합 상태의 등록이라 번호 0과 Error 로그이고 Tryout 사전에도 없다 — 전에는 Tryout Engine이 Play마다 빌드해 담았다(개정 21. 지금은 모든 모듈을 셸 앞에서 적재하고 실행 중 적재는 TDD6과 같이 본다). 셸 끝에 결합을 풀고 버린다(모든 편집 World·Tryout보다 나중).
3. **연결.** `EditorLevelSessionConfig::tags`(선택 — 비면 사전 없는 편집 World, Open마다 `WorldDesc::tags`) ← `ShellLevels` 인자 ← `ShellTags`. Tryout은 `TryoutStartArgs::tags` → `EngineConfig::sharedTags`. 그래서 편집 World와 Tryout World가 같은 사전(같은 번호)이고, 모든 레벨 편집 World는 셸 TypeRegistry 하나(`ShellAssets::Types()`)와 이 사전 하나를 쓴다(Sparks S2 — `ScriptSession::Rebind` 전제).
4. **시험(개정 21 — 실제 구현).** TagsTests(`Tags_NativeTagsBind`): `IsNativeTagsBound` 결합 전후. EngineTests(`Engine_SharedTagDictionaryIsBorrowed`): `sharedTags` Engine의 `Tags()`·World 사전이 그것, 결합을 풀지 않음, 결합하지 않은 사전·`tagDirectories`·`tagFiles`와 함께면 Error 뒤 InvalidArgument. EditorTests(`EditorLevelSession_TagDictionaryReachesTheWorld`): 사전을 준 세션의 편집 World `Tags()`가 그것(다른 레벨로 다시 열어도 같음), 없으면 nullptr. EditorTests(`TryoutSession_BorrowsShellTagDictionary`): `TryoutStartArgs::tags`가 Engine·Tryout World 사전이고 세션 뒤에도 결합이 남음. EditorFramework(`ShellTags_*`): 엔진·프로젝트 원천 태그와 시험 C++ 선언(번호 결합)을 담고 Sparks 사전 글자에 같은 태그, 같은 원천 함수로 다시 빌드한 사전과 같은 내용 해시, 원천 오류·결합 실패(번호가 다른 사전이 먼저 결합)면 사전 없음·Error. self-test: 셸 편집 World에 사전이 있고 Tryout Engine·Tryout World의 사전이 편집 World 것과 같음.

순서: SN1a → SN1b(각각 스펙 → 구현 → 리뷰 → push). Engine·HostConfig·AssetDatabase 공개 API 변경은 push 뒤 engine-runtime·에셋 세션에 알린다.

### 40.13 SO1 세부(개정 23)

UE 근거: `ALandscape::CreateLayer`(`Runtime/Landscape/Private/LandscapeEditLayers.cpp`)는 `Modify()` 뒤 `NewObject<ULandscapeEditLayerBase>(this, EditLayerClass, MakeUniqueObjectName(…), RF_Transactional)`로 만들어 목록에 넣고, `ALandscape::DeleteLayer`는 `Modify()` 뒤 목록에서 뺄 뿐이다. 뺀 객체는 참조로 닿지 않아 저장되지 않고(export는 참조로 닿는 객체만), undo는 트랜잭션 버퍼가 기록한 객체를 쥔 채(`FTransaction::AddReferencedObjects`) 목록을 되돌린다. Rocks World Registry는 Outer가 Inner를 살리지 않고(ObjectFoundations 1.7절 — outer → inner 간선은 패키지 정책 Registry만) 레벨 저장은 살아 있는 Inner를 모두 모은다(`LevelSaveChecks` `CollectInners`). 그래서 목록에서 빼기만 하면 기록 고정(A2)으로 산 객체가 저장된다(TNR20). Rocks는 Actor·Component처럼 구조 기록으로 지우고(Discard — 이름 색인·자식 고리에서 바로 빠진다) 같은 handle로 되살린다(17.3절·17.7절).

지금 사실:
- 일반 하위 객체는 World 장부 밖이다(Registry `NewObject(outer, name)` — World API가 필요한 형은 Actor·Component·Level). World의 되살릴 수 있는 파괴·되살리기(`DestroyActor(actor, hold)`·`DestroyComponent(component, hold)`·`RestoreActor`·`RestoreComponent`)는 장부 형만 받는다.
- `SubtreeRecord`의 "있음" 쪽 루트는 World 장부가 살린다(17.11절 리뷰 — "있음 동안은 살아 있는 객체다"). 덮인 handle은 값 기록 고정(A2)·import 고정에서 빠진다(`IsCovered`). 일반 하위 객체는 장부가 없어 기록이 쥐지 않으면 다시 잇기 전 회수에 사라진다: 같은 적용 안 뒤 구조 단계의 회수(`Finish` — undo는 역순이라 되살린 단계와 다시 잇는 값 단계 사이에 다른 삭제 단계가 올 수 있다), 기록 뒤 값 편집으로 목록에서 뺀 동안(그 값 기록의 A2 고정은 덮개라 빠진다).

1. **진입점(`StructuralEdits.h`).**
   - `Result<ObjectHandle> NewSubobjectRecorded(TransactionHistory&, World&, ObjectHandle outer, TypeId type, StringView name)`(+ `template <class T>`). `world.Objects().NewObject(outer, name)`로 만들고 생성을 기록한다(undo는 없애고 redo는 같은 handle·이름·Outer로 되살린다). 이름은 호출자가 정한다(UE `MakeUniqueObjectName`도 호출자 몫) — 빈 이름 InvalidArgument, 이미 쓰는 이름 AlreadyExists(NewObject의 오류).
   - `Result<void> DestroySubobjectsRecorded(TransactionHistory&, World&, Span<const ObjectHandle> objects)`. `DestroyActorsRecorded`와 같은 순서(끊기 → 기록 자리 확보 → 기록 만들기 → 모두 스냅샷 → 모두 없애기 → 기록·회수)이고 부착 단계가 없다. undo는 같은 handle·이름·Outer로 되살리고 부가 byte(NP1)를 읽는다.
   - 공통 검사(17.9절 공통 규칙 다음): outer(삭제는 각 객체)가 이 World Registry의 살아 있는 객체이고(아니면 그 조회 오류) Outer 사슬(자신 포함)이 파괴 대기 아닌 이 World Actor에 닿는다(아니면 InvalidArgument — Level 바로 아래 등). 형(삭제는 부분 트리의 모든 노드)이 Actor·Component·Level이거나 그 파생이면 Unsupported + Warning(기존 진입점 `SpawnActorRecorded`·`AddComponentRecorded`·`Destroy…Recorded`로). 삭제는 선언 subobject(`ObjectOrigin::ClassSubobject`)도 Unsupported + Warning(형 생성자가 만든 것 — UE도 default subobject를 지우지 않는다), 빈 목록·중복·한 루트가 다른 루트의 부분 트리 안이면 InvalidArgument, 회수할 수 없는 때(Borrow·생성 중) Busy(`CheckCollectSafepoint`). 실패하면 아무것도 바꾸지 않는다.
   - 열린 Transaction이 없으면 기록 없이 만들거나 Discard하고 Warning·`NoteUnrecorded`(15.4절). 기록 없는 생성은 쥐는 것이 없다 — 호출자가 곧바로 잇는다.
   - 기록 실패(자리 확보 뒤 hook이 Transaction을 닫음 등 — Spawn과 같다): 만든 객체를 Discard하고 Warning·`NoteUnrecorded`, 그 오류. 삭제 쪽은 `DeleteRecorded` 그대로(되살리고 끊기를 되돌린다).
   - 쓰는 순서(권장, UE와 같다): 생성은 `NewSubobjectRecorded` 뒤 같은 Transaction에서 주인 목록에 넣는다(`PathInsertElement` 등). 삭제는 목록에서 뺀 뒤 `DestroySubobjectsRecorded`다 — 남은 강한 참조는 끊기가 null로 기록하므로(`ObjectRefArray` 원소는 null로 남는다) 빼기를 먼저 한다.
2. **기록(`SubtreeRecord::Roots::Subobject`).** 항목 owner는 Outer(지운 뒤에도 사는 쪽 — 19.3절 패키지 기준도 그것)이고 위치는 없다(순서는 Registry 이름 순 — `CollectInners`). 없애기는 `HoldSlots(CollectSubtree(root))` 뒤 `ObjectRegistry::Discard(root)`다(이름 색인·자식 고리에서 즉시 빠진다 — 레벨 저장 `CollectInners`에 없다). 회수는 `Finish`의 동기 Collect 그대로다. 되살리기는 `LoadObjectGraph`(`baseOuter` = owner, `revive` = hold, WorldOnly 생성 키 없음 — 장부 형 노드는 로드가 거부한다) 뒤 노드 1이 hold에 있고 Outer가 owner이고 장부 형이 아닌지 보고(아니면 로드한 것을 Discard하고 InvalidArgument), 부가 byte를 읽는다(40.6절 3 — 실패는 `LastNativeData`로 센다). World API는 더하지 않는다 — 장부 밖 객체라 Registry·직렬화 API로 충분하고, 진입 검사(`CheckSettle`·`CheckCollectSafepoint`)는 진입점과 `CheckApply`가 이미 한다. 실패 뒤 같은 owner의 뒤 항목 건너뛰기(위치 색인 보호)는 Actor·Component만이다. 기록 밖에서 사라진 루트(살아 있지 않음)는 지금처럼 lost Warning 뒤 건너뛴다.
3. **있음 고정.** Subobject 기록은 "있음" 쪽 항목마다 루트 `RootRef`를 쥔다(만들 때·되살릴 때 — UE 트랜잭션 버퍼가 기록한 객체를 쥐는 것과 같은 몫). 그래서 같은 적용 안 다른 단계의 회수에도, 기록 뒤 값 편집으로 목록에서 뺀 동안에도 같은 handle로 산다(뺀 채 남은 객체가 저장되는 것은 호출자가 삭제 진입점을 쓰지 않은 것이다). 규칙:
   - 자기 없애기는 Discard 뒤 그 항목 고정을 놓는다(`Finish` 회수가 막히지 않게).
   - 다른 단계가 덮는 루트는 그 단계를 더할 때와 그 단계가 바꾼 적용 뒤(`ReleaseCoveredPins(covering)` — 기록부가 이미 부르는 자리) 지금 상태에 맞춘다: 살아 있지 않으면(Discard됨) 놓고, 살아 있는데 쥐지 않았으면 다시 쥔다(다른 기록이 되살린 뒤 — 예: Actor 삭제 undo가 하위 객체째 되살림).
   - `RefreshPins`(떼어 둔 기록을 버릴 때·Cancel 뒤)도 "있음" 항목의 살아 있는 루트를 다시 쥔다.
   - 기록을 버리면(redo 버림·예산·Reset) 고정도 풀린다 — 잇지 않은 객체는 다음 회수에 사라진다(UE 버퍼 Reset과 같다).
   - 값 기록 고정(A2)은 지금처럼 덮인 handle을 쥐지 않는다(17.11절 그대로).
4. **시험(EditorTests — fixture: 하위 객체 목록(`ObjectRefArray`)을 가진 Actor 형, 일반 하위 객체 형, 부가 byte hook이 있는 하위 객체 형).**
   - 생성: undo 뒤 이름·handle이 Registry에 없음(`FindChild`·`CollectInners`), redo 뒤 같은 handle·이름·Outer, 같은 Transaction 목록 넣기와 함께 왕복.
   - 삭제: 목록 빼기 + 삭제 → `CollectInners`에 없음·이름 재사용 가능, undo 뒤 같은 handle·Outer·필드 값·부가 byte·목록, redo 뒤 다시 없음.
   - 있음 고정: 생성·넣기 Transaction 뒤 다른 Transaction의 목록 빼기(삭제 아님) → Collect 뒤에도 살고 undo가 같은 handle을 되넣음.
   - 같은 적용 안 회수: 한 Transaction에 [목록 빼기·A 삭제, B 생성·넣기] → undo(B 없앰·회수 뒤 A 되살림 순서와 그 반대 순서 둘 다)가 A를 목록에 되돌림.
   - Actor 삭제 undo가 하위 객체째 되살린 뒤 목록 빼기 → Collect 뒤에도 삶(다시 쥠).
   - 거부: Actor·Component·Level 형 생성, 장부 형 노드가 낀 삭제, 선언 subobject, Actor에 닿지 않는 Outer, 빈 이름·이미 쓰는 이름·빈 목록·중복·중첩 루트 — Registry·기록부가 그대로.
   - 열린 Transaction 없음: Warning·기록 없음·revision 오름.

5. **리뷰 반영(개정 24).**
   - **준비 때 lost를 정하지 않는다(Actor·Component 포함).** 기록부 적용은 모든 구조 단계의 `Prepare` 뒤 단계마다 `Apply`다. 한 Transaction에서 만들고 지우면 undo의 `Prepare` 때 생성 기록의 루트는 아직 삭제 기록이 쥐고 있어(뒤 단계가 먼저 되살린다) 살아 있지 않다. 그때 lost로 정하면 생성 기록이 영구히 건너뛰어 전체 undo 뒤에도 객체가 남는다(하위 객체는 레벨 저장에 실린다). 그래서 `Prepare`의 Describe는 없는 루트를 노드 없이 두고, lost·Warning은 쓰기 직전(`Detach`의 Describe)과 기록 때만 정한다. 통지 목록 확보는 "Prepare 때 있었거나 앞 단계가 되살린 노드"를 이미 셈에 넣는다(17.11절 c2 리뷰).
   - **자리 검사 하나.** 하위 객체의 자리(`CheckSubobjectPlace` — 루트부터 Outer 사슬의 객체가 살아 있고 사슬의 Component·Actor가 파괴 대기가 아님)를 진입점 검사·있음 고정·lost 판정·되살리기 앞이 함께 쓴다. 기록 없이 지운 Actor 아래 하위 객체는 고정을 놓아 Actor와 함께 회수되고(고정이 Actor 저장소를 붙잡지 않는다), 자리가 없어진 owner 아래로는 되살리지 않는다(그 오류 — Warning 뒤 항목 실패).
   - **선언 subobject도 만든다.** `NewSubobjectRecorded`는 `ConstructionContext`로 만들고 `CreateDeclaredSubobjects`로 형이 선언한 subobject를 같은 생성에서 만든다(UE `NewObject`가 생성자에서 `CreateDefaultSubobject`를 부르는 것과 같다 — SpawnActor·graph 복원과 같은 경로). Registry `NewObject`만으로는 선언 subobject 소유 필드가 비어 형이 깨진다.
   - **있음 고정 실패는 생성 실패다.** 기록·준비의 Describe가 고정을 쥐지 못하면 그 오류이고(`NewSubobjectRecorded`는 기록 실패 경로로 만든 것을 Discard한다), 고정 다시 잡기(`ReleaseCoveredPins`·`RefreshPins`)의 실패만 Warning이다.
   - **기록 없는 삭제.** 끊기를 기록할 수 없으므로 부분 트리 밖에서 그 안을 강한 참조로 가리키는 객체가 있으면 Warning과 Unsupported다(아무것도 지우지 않는다 — Transaction을 열고 지우면 끊기가 기록된다). Discard가 중간에 실패하면 지운 수와 함께 Error 로그다. 기록 없는 Actor·Component·하위 객체 삭제 뒤 기록부 전체 고정을 다시 잡는다(`RefreshAllPins`).
   - 시험 더함: 한 Transaction에서 만들고 지우기(하위 객체·Actor — undo·redo 두 번), 선언 subobject를 가진 하위 객체(`reflection_fixture::SubobjectOwner`)의 생성 undo·redo와 선언 subobject 삭제 거부, 기록 없는 삭제의 바깥 참조 거부, 기록 Reset 뒤 잇지 않은 하위 객체 회수, 기록 없는 Actor 삭제 뒤 아래 하위 객체 회수, 지운 이름 다시 쓰기.

순서: 스펙 → 구현 → 리뷰 → push → 지형에 commit 알림(TN2d2a3이 기다린다).

### 40.14 TS1 세부(개정 27)

Localization LZ5a2d2b(40.1절)의 호스트다. UE는 `UnrealEditor-Cmd -run=GatherText`로 에디터 실행 파일이 창 없이 commandlet을 돌리고(`FEngineLoop::PreInit`이 `-run=`을 보고 `IsRunningCommandlet`), 메타데이터 문구는 적재한 모듈의 리플렉션에서 모은다. Rocks도 Strata 실행 파일에 명령 모드를 둔다(전용 실행 파일은 Launch가 프로젝트 모듈을 호스트 이름별 빌드로만 붙이므로 프로젝트를 그 실행 파일용으로 따로 빌드해야 한다 — 그래서 고르지 않는다).

1. **진입.** `RocksStrata [프로젝트] --run=<명령> [명령 인자]`. `Run`이 맨 앞에서 `--run=`을 보고 명령 모드로 갈린다 — 로그 고리·설정 문맥·현지화 서비스·시작 화면·그래픽 backend·셰이더 호스트·셸을 만들지 않는다. `Configure`는 `--run=`이 있으면 시스템 오류 대화상자를 끈다(사람 없는 실행). 38장 SL4 옵션 표 검사(STD209)보다 먼저 갈린다(crash helper 모드와 같다 — 명령 인자는 그 명령이 검사한다).
2. **명령 테이블.** 호스트에 든 명령은 `text-sync` 하나다. 그 밖의 이름은 기능 모듈이 등록한 명령에서 찾는다([55장](55-ShellCommandlets.ko.md) — 1과 3–4의 "만들지 않는다"는 호스트에 든 명령의 것이다). `--run=`이 둘 이상이거나 값이 비었거나 모르는 명령이면 Error(`Unknown command '{Name}' for --run=; the commands are: text-sync` 등)와 종료 코드 2다(text-sync 사용법 오류와 같은 값).
3. **인자.** `--run=…`과 위치 인자(Launch가 푼 프로젝트)를 뺀 나머지를 그 순서로 명령에 넘긴다. Launch가 연 프로젝트가 있으면(`context.Project().directory`가 비지 않음) 호스트가 `--project=<그 폴더>`를 끝에 붙이고, 사용자가 `--project=`를 따로 주면(프로젝트를 열었든 아니든) Error와 종료 코드 2다(프로젝트는 위치 인자로만 받는다 — 그래야 그 모듈이 실린다). 명령은 `--project` 루트의 모듈만 걷으므로 실린 프로젝트 모듈과 걷는 폴더가 같아야 한다. 프로젝트 게임 모듈 붙이기가 실패했으면(`ProjectModulesState::Failed`) 명령을 부르기 전에 Error와 종료 코드 1이다(그 모듈의 타입이 등록되지 않는다).
4. **등록부.** 명령 모드가 `TypeRegistry`와 `ModuleTypeRegistrations`를 만들고 `AttachTypeRegistrar`로 붙인다(이미 시작한 모듈을 몰아서 등록). 그다음 모듈 표를 표 순서(의존 순서)로 돌며 진입 기술에 `registerTypes`가 있는 행(리플렉션 모듈 — 엔진·엔진 플러그인·붙인 프로젝트·프로젝트 플러그인)을 `Load`한다(시작 직전에 등록된다). 실패하면 Error(`The reflection module {Module} could not start: {Failed} at {Stage}: {Message}`)와 종료 코드 1이다. 명령이 끝나면 등록기를 떼고 등록부를 닫는다. 시작한 모듈은 Launch의 끝 정리가 내린다.
5. **출력.** `CommandletOutput`의 Output은 표준 출력, Error는 표준 오류다(`platform::WriteStandardStream`). 쓰기 실패는 명령이 Result 실패로 돌려준다. 도구 로그(Strata 설명 `ToolLogging::Stderr`)도 표준 오류로 가므로 명령 모드의 표준 오류에는 모듈 시작 로그가 섞일 수 있다 — 판정은 종료 코드·표준 출력·쓴 파일로 한다.
6. **종료 코드.** 명령 Result가 성공이면 그 값(0 성공 — 경고만 있어도, 1 실패·`--check`의 바뀜, 2 사용법)이다. Result 실패(출력 실패·호스트 계약 위반)는 Error(`The command {Name} failed ({Error})`)와 1이다.
7. **빌드.** `RocksStrata.Build.cs`에 `LocalizationTools`·`ObjectRuntime`을 링크한다. 지금 Strata 폐포에 없던 엔진 런타임 리플렉션 모듈(Ai·EngineAudio·Plume·PlumeSchema·ScriptRuntime·ScriptWorld·StaticLighting·Terrain·UiScreens·UiWidget·UiWorld·WorldIntegration — StaticLighting은 2026-12-18 Ignis IG1a, NetGame은 2026-12-23, EnginePlume은 2026-12-24에 더했고, GameplayStateTree·WorldStreaming·SmartObjects·GameFeatures·Abilities 등은 2026-12-23부터 컴포넌트를 레벨에 놓으려고 더했다)을 `DynamicModules`에 넣고, 평소 실행도 셸 뒤·기능 모듈 앞에 이 모듈들을 시작한다(`StrataRuntimeModules` — UE 에디터가 엔진 런타임 모듈을 시작 때 싣는 것과 같다. 실패는 Error와 종료 코드 25). 싣기만 하고 시작하지 않으면 그 모듈의 설정 절(예 `Engine.Ai`)은 등록되는데 타입이 없어 설정 화면이 "not registered" Warning을 낸다. 기본 꺼짐 엔진 플러그인 UnrealExchange는 Strata 타깃 `Plugins`로 켠다(UE 에디터처럼 에디터는 엔진 가져오기 플러그인을 싣는다). 리플렉션 모듈이 있는 기본 꺼짐 견본 플러그인도 같은 까닭으로 켠다(2026-12-24 — 새 리플렉션 모듈을 더하는 사람은 이 목록에도 넣어야 text-sync가 돈다). 공유 라이브러리로 처음 링크된 AnimationRuntime의 friend 선언 세 개(`BuildClipBinding`·`BuildPoseSkeleton`·`BuildRequiredBones`)에 export 매크로를 붙였다(`-Winconsistent-dllimport`).
8. **시험.** Strata 실행 파일 명령 모드라 프로세스 시험이다. Strata Development 빌드로 직접 돌린 결과(2026-12-16):
   - Localization이 준 작은 저장소(임시 폴더 `Engine/`, `Core/Source/Runtime/Alpha/Alpha.Build.cs`·`Alpha.rocksids.json` — Tags의 `rocks::tags::TagMatchType`) `--root=<임시> --date=2026-12-16`: 종료 0, 표준 출력 `wrote Engine/Content/Localization/en/Meta/Alpha.json5`와 `text-sync: 1 modules, 0 texts, 3 metadata texts, 1 written, 0 removed`, 파일은 생성 주석·`"domain": "Alpha"`.
   - 같은 인자에 `--check`: 종료 0, `0 written`.
   - 없는 타입 id: 종료 1, 표준 오류 `type 'rocks::tags::Missing' of module Alpha is not registered; …`, 파일 없음.
   - 명령 모드 거부: 모르는 명령·`--run=` 둘·빈 값·`--project=` 직접 지정은 종료 2(호스트), 모르는 명령 인자는 text-sync의 사용법 오류 2.
   - 실제 저장소 `--check`: 178 모듈·1186 문구·9923 메타데이터 문구, "not registered" 없음(모든 리플렉션 모듈 타입 등록), 바뀔 Meta 파일 49개라 종료 1(엔진 en/Meta 생성은 Localization LZ5a2d3 몫).
   - 평소 Strata `--self-test`: Warning·Error 집합이 바꾸기 전 빌드와 같다. 두 빌드 모두 이 기계에서 셸 프레임을 그리지 못한 캡처 세 항목(asset 창 캡처·닫기, Save Content 확인 캡처 — "The shell drew no frame")으로 종료 9라 회귀가 아니다.

### 40.15 DS1 세부(개정 28·29)

지형 TNR22(40.1절)의 진입점이다. UE 새 지형 만들기는 `SpawnActor<ALandscape>` 뒤 `Import`로 채우지만 Rocks 지형 등록 hook은 FinishSpawning 때 한 번이라(지형 8.5절), 지연 Spawn(UE `SpawnActorDeferred` → 설정 → `FinishSpawning`)과 같은 순서를 기록 진입점 하나로 묶는다.

1. **API.** `struct SpawnPrepare { Result<void> (*function)(World& world, ObjectHandle actor, void* user) noexcept; void* user; };`와 `SpawnActorRecorded(history, world, type, params, const SpawnPrepare& prepare)`(템플릿 `SpawnActorRecorded<T>(history, world, params, prepare)`도). function이 null이면 InvalidArgument다(아무것도 바꾸지 않는다 — prepare 없는 Spawn은 기존 오버로드). prepare는 Constructed Actor(OnAwake 전, hook·Tick 없음)에 Component를 더하고(`World::AddComponent`), Actor를 outer로 둔 일반 하위 객체를 만들고(`NewObject`), 필드와 NP1 부가 데이터를 직접 쓴다.
2. **순서.** 공통 진입 검사(17.11절 — `EnterStructural`) → 열린 Transaction이면 기록 자리 확보(`ReserveStructural`) → `World::SpawnActorDeferred(type, params)` → 기록부 준비 구간을 열고(3) prepare → 준비 구간을 닫음 → `World::FinishSpawning(actor)` → 부분 트리 기록(`SubtreeRecord` Spawn·Actor 루트, `DescribePresent`)과 확정. 기록은 FinishSpawning 뒤 상태를 찍으므로 prepare가 만든 Component와 Actor 아래 일반 하위 객체(Outer 사슬이 Actor에 닿는 Inner — 40.13절 SO1의 부분 트리)가 모두 들어가고, undo는 그 부분 트리째 없애고 redo는 같은 handle·이름·Outer와 찍은 값(prepare가 쓴 필드·NP1 부가 byte — 40.6절)으로 되살린다. 열린 Transaction이 없으면 같은 순서로 기록 없이 만들고 Warning이다(기존 규칙).
3. **준비 구간.** `TransactionHistory::BeginSpawnPrepare`·`EndSpawnPrepare`(보통 진입점만 쓴다). 열린 동안 `CheckStructuralEntry`·`CheckCommandEntry`·`CheckIdle`·`Begin`·`BeginToken`·Undo·Redo·`Reset`·장벽·`DetachSelection`·`BeginObjectReplace`가 Busy다 — prepare 안의 기록 진입점(`SpawnActorRecorded`·`AddComponentRecorded`·`NewSubobjectRecorded` 등)과 명령은 Busy로 돌아온다(Transaction이 없어도 — NotFound보다 먼저 본다). 값 편집(`EditObjects`·`EditField`)은 관찰자가 거부할 수 없으므로(코어 `EditObserver`는 void) 기록부가 그 편집을 기록하지 않고 Error(`A recorded edit ran inside a spawn prepare; prepare writes the new actor's fields directly`)로 알리며 위반을 표시한다. 그 편집 객체의 패키지는 기록 없는 변경으로 모은다(`MarkPackages` — 실패 정리의 바뀜 알림에 그 패키지가 들어가고 열린 Transaction은 기록 밖 변경으로 표시된다. 개정 29). 출처가 Undo인 편집(기록부 밖 코어 적용 — 예 `ReplaceReferences`)도 준비 구간에서는 같은 위반이다(기록부의 Undo·Redo는 Busy라 이때 적용하는 것은 기록부 밖뿐이다 — 개정 29). 확보한 기록 자리를 쓰는 `RecordStructural`(먼저 `ReserveStructural`한 기록)도 준비 구간에서 Busy다(바깥 Spawn의 자리를 쓰지 않게 — 개정 29). `EndSpawnPrepare`는 위반이 있었으면 Busy다. 구간 동안 미룬 비우기(`RequestReset`)는 `EndSpawnPrepare`가 하지 않고 진입점이 기록·정리를 마친 뒤 한다(`ResetIfRequested` — FinishSpawning 전에 HistoryChanged를 받은 쪽이 Transaction을 열지 않게, 개정 29). 이미 열렸으면 `BeginSpawnPrepare`는 Busy, 열지 않은 구간 닫기는 Fatal이다(계약 위반).
4. **실패.** prepare가 실패하거나 준비 구간에 위반이 있으면 Actor를 파괴 요청하고(`World::DestroyActor` — 기록 삭제의 Actor 루트와 같은 경로라 Component와 Actor 아래 일반 하위 객체가 함께 끝난다, 시험이 회수 뒤 살아 있지 않음을 본다), 기록을 남기지 않고 바뀐 것으로 알린 뒤(`NoteUnrecorded` — prepare가 바깥 객체를 바꿨을 수 있다) prepare의 오류(위반은 Busy)를 돌려준다. FinishSpawning이 실패하면(World가 Actor를 정리 대기에 둔다) 같은 정리 뒤 그 오류다(Warning은 prepare 실패와 따로 — 개정 29). 기록 할당·확정 실패는 기존 규칙(Actor 파괴, Warning) 그대로다. 확보한 기록 자리는 guard가 돌려놓는다.
5. **열린 Transaction 밖.** 준비 구간 규칙(3)과 실패 정리(4)는 같다(Busy·정리는 기록 여부와 관계없다).
6. **바뀌지 않는 것.** prepare 없는 `SpawnActorRecorded`와 명령(`WorldCommands` Spawn)은 그대로다. prepare는 이 진입점이 부르는 동안만 쓰이고 기록은 prepare를 쥐지 않는다(redo는 prepare를 다시 부르지 않고 스냅샷으로 되살린다).
7. **시험(EditorTests).** prepare가 Component 하나·Actor outer 일반 하위 객체 하나·필드·NP1 부가 byte를 쓰는 Spawn을 기록 → undo로 모두 사라짐 → redo가 같은 handle·이름·Outer·값·부가 byte로 되살림. prepare 실패: 오류 전달, Actor·Component·하위 객체가 끝남, UndoCount 그대로, 바뀜 알림. FinishSpawning 실패(잘못된 Tick 설정): 같은 정리. prepare 안 `SpawnActorRecorded`·`AddComponentRecorded`·`NewSubobjectRecorded`·`Begin`은 Busy(Transaction 없이도). prepare 안 `EditField`는 기록되지 않고 Spawn이 Busy로 실패·정리. null function InvalidArgument. 열린 Transaction 밖 prepare Spawn은 Warning과 함께 만들어지고 기록 없음. 준비 구간 이중 열기 Busy. 개정 29 보강: 실패 두 경우는 Actor handle도 끝남, 위반 Spawn의 바뀜 알림, 다른 패키지 객체를 고친 위반은 그 패키지가 dirty이고 바뀜 알림 목록에 듦, 열린 Transaction 밖 위반도 Busy·정리·바뀜 알림, 준비 구간 안 Undo 출처 편집 위반, 확보한 자리의 `RecordStructural` Busy, 구간 동안 미룬 비우기는 Spawn이 끝난 뒤.
8. **여럿을 단계 하나로**(개정 47). 구조 단계는 undo할 때 전체 GC를 한 번 하고, 기록할 때 앞 단계의 고정을 모두 훑는다. 한 조작이 Actor나 Component를 수천 개 만들면 단계의 수가 곧 비용이다. `SpawnActorsRecorded(history, world, Span<const ActorSpawn>, Span<ObjectHandle>)`와 `AddComponentsRecorded(history, world, Span<const ComponentAdd>, Span<ObjectHandle>)`는 목록을 차례로 만들고(하나마다 2–4의 규칙), 모두 끝나면 `SubtreeRecord` 하나에 루트로 담는다. 하나라도 실패하면 앞에 만든 것도 파괴 요청하고 기록하지 않는다. `AddComponentsRecorded`는 루트가 없는 Actor를 받지 않는다(새 루트의 기록이 따로 필요하다). 시험: 셋을 만들고 undo와 redo, 둘째의 실패, 빈 목록과 크기 다름, 루트 없는 Actor.

### 40.16 TC1·EW1 세부(개정 30)

지형 TNR21(40.1절)이다. 지형 병합 처리기(TerrainEditor)가 편집 World마다 기록부를 구독하고, 남이 연 Transaction이 닫히기 전에 예약된 병합을 그 Transaction 안에서 쓴다.

1. **닫기 직전 통지(TC1).** `class TransactionClosingListener { virtual void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept = 0; }`(Transactions 폴더 파일 하나)와 `TransactionHistory::AddClosingListener(listener)`(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory)·`RemoveClosingListener(listener)`. `End(id)`가 깊이 1인 열린 Transaction을 닫을 때, 깊이를 줄이고 확정하기 전에 등록 순으로 부른다(UE `PreTransactionFinalized`). 규칙:
   - 부르는 동안 Transaction은 열려 있다(깊이 1, 같은 id). 그 안의 값 편집(`EditObjects`·`EditField`)과 구조 기록(`RecordStructural`·기록 진입점)은 그 Transaction에 기록된다. 그 안의 `Begin`은 중첩(깊이 2)이고 그 `End`는 깊이를 1로 되돌릴 뿐 통지를 다시 부르지 않는다(UE "It is still safe to temporarily open new transactions within the scope of this event"). 통지 안에서 연 중첩을 닫지 않고 돌아오면 Fatal이다(계약 위반 — 이 닫기가 확정할 수 없다). 통지가 열고 닫지 않은 Interactive 편집(Before 뒤 After 전)·준비 구간(`BeginSpawnPrepare`)·배타 상호작용(`BeginExclusiveInteraction`)도 같은 Fatal이다(개정 31 — 남기면 확정 뒤 기록 없는 쓰기나 영구 Busy가 된다).
   - 확보한 기록 자리(`ReserveStructural`)는 통지 전에 비운다(개정 31 — 남은 자리가 있으면 통지 안 `RecordStructural`이 진입 검사를 건너뛴다. 닫는 End는 확보한 진입점 밖이다).
   - 부르는 동안 같은 Transaction을 닫거나 취소하는 `End`(깊이 1에서)·`Cancel`은 Busy다(통지 중인 닫기를 다시 들어가지 않는다). 이미 취소된 id의 `End`·`Cancel`은 id 검사가 먼저라 기존 성공 무동작 그대로다(개정 31). Undo·Redo·Reset·장벽은 열린 Transaction이라 이미 Busy다.
   - 통지 뒤에 지금 End의 나머지(잠정 기록 버리기, 확정 기록이 없으면 버리고 Canceled, 있으면 Finalized)를 한다. 통지가 기록을 더했으면 빈 Transaction도 확정된다(UE와 같다).
   - `Cancel`과 바깥 범위가 이미 Cancel한 Transaction을 닫는 End(성공 무동작 경로)는 부르지 않는다. 깊이 2 이상의 End도 부르지 않는다.
   - 열린 Interactive 편집(Before와 After 사이)이 있으면 통지 안의 구조 진입은 기존 규칙대로 Busy다(17.11절 ST4c3b) — 통지는 그대로 부르고, 듣는 쪽이 오류를 다룬다. 통지 안 값 편집은 그대로 기록된다: 같은 (객체, 필드)를 그 drag가 이미 잠정 기록했으면 첫 기록 규칙으로 새 기록이 없고 확정 때 잠정 기록이 확정된다(undo는 drag 앞 값 — 개정 31). drag의 나머지 잠정 기록은 End가 기존 규칙(Warning)으로 버린다.
   - 구독 추가·제거는 `AddListener`와 같은 규칙이다: 통지 중 추가는 다음 닫기부터, 제거는 즉시(그 뒤 콜백을 받지 않는다).
   - 자기 객체의 편집에만 덧붙이려는 구독자는 `HasOpenEdit(object)`로 거른다(개정 45 — 기록부는 여러 문서가 나눠 쓴다). 열린 Transaction에 그 객체의 확정된 값 기록이 있을 때만 참이다. 구조 단계와 잠정 기록은 세지 않는다. 시험: `TransactionClosing_TellsEditedObjects`.
   - 준비 구간(40.15절 3) 안의 `End`·`Cancel`은 Busy다(prepare는 Begin을 할 수 없으므로 그때 닫을 것은 바깥 Spawn의 Transaction뿐이다 — DS1 리뷰가 남긴 것).
2. **한도 읽기(TC1).** `const TransactionLimits& TransactionHistory::Limits() const noexcept`(만들 때 받은 값 — 바뀌지 않는다).
3. **통지 뒤 문서.** 통지 안의 기록은 보통 기록처럼 `StepRecorded`를 알리고 문서 revision을 올린다(18.7절). 통지 자체는 `TransactionListener` 사건이 아니다(내용이 바뀌지 않았다).
4. **편집 World 서비스(EW1).** EditorBackend `WorldEditing/`:
   - `struct EditorWorldService { StringView name; Result<void> (*started)(void* context, World& world, TransactionHistory& history) noexcept; void (*ended)(void* context, World& world) noexcept; void* context; ModuleLease lease; }` — name은 로그용(복사), 둘 다 필수(null이면 InvalidArgument), lease는 등록한 모듈 코드를 항목이 남은 동안 보존한다(ShellExtensions와 같다).
   - `class EditorWorldServices` — `Result<EditorWorldServiceToken> Add(const EditorWorldService&)`, 토큰(`EditorWorldServiceToken`, 이동만)을 놓으면 뺀다. 세션 쪽 `Result<void> StartWorld(World&, TransactionHistory&)`·`void EndWorld()`. 시작은 등록 순, 끝은 시작한 것만 역순이다. 편집 World가 열려 있을 때 Add하면 그 World로 바로 시작하고(실패면 그 오류, 등록하지 않음), 열려 있을 때 토큰을 놓으면 바로 끝낸다(모듈 내리기·hot reload).
   - 시작 실패: `StartWorld`는 이미 시작한 것을 역순으로 끝낸 뒤 그 오류를 돌려주고(Error 로그 — 서비스 이름), 세션 `Open`은 그 오류로 실패해 정리한다(조용히 서비스 없이 열지 않는다 — 지형 병합이 빠진 편집은 undo 데이터를 어긋나게 한다).
   - 콜백 안의 `Add`는 Busy, 토큰 놓기는 Fatal이다(목록을 도는 중이다). 콜백 안에서 세션의 Open·Close·ClosePackage는 Fatal이다(끝 hook과 같은 규칙).
   - `EditorLevelSessionConfig::worldServices`(선택 — 없으면 부르지 않는다). `Open`은 문서를 시작·등록한 뒤, 세대를 올리고 알리기 전에 `StartWorld(world, document.History())`를 부른다. started가 불리는 동안 세션은 열리는 중이다(`IsOpen`은 참이지만 `LevelId`·dirty·세대는 아직 열기 전 값 — 서비스는 세션을 조회하지 말고 인자인 World·기록부만 쓴다, 개정 34). 놓는 모든 길(닫기·다른 레벨 열기 앞 닫기·`ClosePackage`·세션 소멸)에서 `Teardown` 맨 앞, 문서·기록부·World가 살아 있을 때 `EndWorld()`를 부른다(서비스가 기록부 구독을 뗄 수 있게 — `worldEnded` hook은 그 뒤 World Shutdown 다음 그대로다).
   - 셸: 모듈 수명 객체가 `EditorWorldServices` 하나를 쥐고 `EditorShell::WorldServices()`로 준다(기능 모듈 Startup이 등록, Shutdown이 토큰을 놓는다). `ShellLevels`가 세션 설정에 넣는다. 셸 모듈은 기능 모듈보다 오래 살므로 목록이 먼저 부서지지 않는다(소멸 때 남은 항목이 있으면 Fatal이다 — 모듈 계약 위반이고, 남은 토큰이 나중에 놓이면 부서진 목록에 닿는다, 개정 34).
   - `EditorWorldEndHook`(Sparks 한 칸)은 그대로 둔다. Sparks가 원하면 서비스로 옮길 수 있다.
5. **시험(EditorTests).** TC1: 닫기 직전 통지 안의 `EditField`·`AddComponentRecorded`가 같은 Transaction(UndoCount 1)에 들고 undo가 함께 되돌림, 빈 Transaction에 통지가 기록하면 확정, 통지 안 Begin/End 중첩은 통지를 다시 부르지 않음, 통지 안 End(같은 id)·Cancel Busy, Cancel·깊이 2 End·이미 취소된 닫기는 부르지 않음, 통지 중 제거는 즉시·추가는 다음부터, 준비 구간 안 End·Cancel Busy, `Limits()`가 만든 값. 개정 31 보강: 깊이 2 Cancel 뒤 바깥 End는 성공 무동작·통지 없음, 앞 구독자가 뒤 구독자를 제거하면 뒤는 불리지 않고 등록 순 유지, 열린 Interactive 편집 중 통지 안 `AddComponentRecorded` Busy, 통지 안 중첩 범위의 편집도 같은 Transaction·중첩 Cancel Busy, 통지 안 구조 기록의 `StepRecorded`, undo가 Spawn한 Actor도 없앰. EW1: 등록 순 시작·역순 끝(닫기·바꿔 열기·세션 소멸), 열린 World에 늦게 Add하면 바로 시작·토큰 놓기는 바로 끝, 시작 실패면 앞 서비스 끝·Open 실패·정리, 끝이 불릴 때 기록부가 살아 있음(구독 떼기), 콜백 안 Add Busy, null 함수 InvalidArgument. 개정 34 보강: started에서 단 닫기 직전 구독(`AddClosingListener`)을 ended에서 떼어 닫은 뒤의 Transaction에 불리지 않음, 늦은 Add의 started가 문서 기록부를 받음, ended·늦은 Add의 started 안 Add Busy, 끝(`EndWorld`)이 `worldEnded` hook보다 먼저.

### 40.17 PS1 세부(개정 33)

지형 TNR18(40.1절)이다. 지형 병합 처리기가 저장 직전에 남은 병합 예약을 처리하고, 병합 결과를 기록 없이 쓴다(UE `ALandscapeProxy::PreSave`·병합 쓰기는 Transaction 밖).

1. **저장 전 서비스 함수.**
   - `EditorWorldService`에 선택 칸 `void (*saving)(void* context, World& world, AssetId level, bool copy) noexcept = nullptr`을 더한다. 비면 부르지 않는다. `copy`는 자동 저장 사본(`WriteLevelCopy`)이면 참이다.
   - `EditorWorldServices::NotifySaving(AssetId level, bool copy)`: 열린 World에서 시작한(started 성공) 서비스의 `saving`을 등록 순서대로 부른다. 부르는 동안은 다른 콜백과 같다(`IsCalling` 참 — `Add` Busy, 토큰 놓기 Fatal, 세션 Open·Close·ClosePackage Fatal).
   - `WorldDocument`에 `struct WorldSaveHook { void (*saving)(void* context, World& world, AssetId level, bool copy) noexcept = nullptr; void* context = nullptr; }`와 `SetSaveHook(WorldSaveHook)`을 더한다. 세션은 문서를 만든 직후 설정의 `worldServices`가 있으면 그것을 부르는 hook을 건다(문서는 World 서비스를 모른다 — 다른 문서 사용자·시험은 hook 없이 그대로).
   - `SaveLevel`: 기존 검사(기록부 idle·drag 없음·World 정착·Level 찾기) 뒤 hook(level, false)을 부르고, 돌아오면 다시 검사한다. 기록부가 idle이 아니거나(열린 Transaction·Interactive 편집·준비 구간·배타 상호작용) drag가 열렸으면 Fatal이다(계약 위반 — 40.16절 1의 통지와 같은 처리, 남기면 저장한 내용과 열린 기록이 어긋난다). World가 정착하지 않았으면 기존 규칙대로 Busy다(hook이 World를 바꿨으면 스스로 `Settle`한다).
   - `WriteLevelCopy`: Level 찾기 뒤 같은 hook(id, true)과 같은 재검사다(호출자인 자동 저장이 이미 `AutosaveBlocked`로 idle을 봤다 — 재검사는 hook이 바꾼 것만 본다).
   - hook은 실패를 돌려주지 않는다. 저장을 막지 않고, 처리하지 못한 것은 서비스가 Error 로그로 남긴다. hook 안의 `SaveLevel`·`WriteLevelCopy`(같은 문서)는 Busy다(저장 중 재진입).
   - 재검사는 hook 전 상태와 견준다(개정 36): hook 전에 기록부가 idle이었는데 아니게 됐거나, 열린 Interactive 편집 수(`OpenEditCount`)나 이 문서의 drag 수가 늘었거나, 배타 상호작용이 새로 열렸으면 Fatal이다(`CheckIdle`은 열린 편집·배타 상호작용을 보지 않는다 — core `InteractiveEdit`를 직접 열고 돌아온 hook도 잡는다). 호출자가 처음부터 idle이 아니었던 것(자동 저장 사본의 호출자 계약 위반)은 hook 탓으로 돌리지 않는다.
   - 서비스 콜백(started·ended) 안에서 저장해 `NotifySaving`이 불리면 Fatal이다(개정 36 — 콜백 안 Open·Close·ClosePackage와 같다. 저장 전 단계를 건너뛴 저장은 디스크 내용과 병합 상태를 어긋나게 한다). 저장 전 함수 안의 저장은 문서가 먼저 Busy로 막는다.
2. **기록 없는 편집 구간.**
   - `Result<UnrecordedEditScope> TransactionHistory::BeginUnrecorded() noexcept`. 이동만 되는 구간 객체이고, 놓으면(`Reset`·소멸) 닫는다.
   - 열린 Transaction이 있거나, 적용 중(`IsApplying`)이거나, 준비 구간(40.15절)이거나, 이미 구간 안이거나, 객체 교체 구간(`BeginObjectReplace` — RM1)이거나, 열린 Interactive 편집(Before와 After 사이)이 있으면 Busy다(뒤 둘은 개정 36). 통지 안(예: `UndoApplied`·`RedoApplied`·`Canceled`·`Finalized` 구독자 — 적용이 끝나고 Transaction이 닫힌 뒤 알린다)에서는 열 수 있다.
   - 구간 안의 `Begin`·`Undo`·`Redo`·`Reset`은 Busy다(구간은 짧은 처리 하나다 — 그 사이 기록이 열리면 기록 없는 쓰기와 섞인다).
   - 구간 안에서 Transaction 밖 값 편집(`RecordBefore`)은 "outside a transaction" Warning 없이 패키지만 dirty로 둔다(`MarkPackages` — 지금 Transaction 밖 경로와 같다). Transaction 밖 구조 진입도 그 Warning 없이 기존처럼 패키지를 dirty로 둔다.
   - 구간 안의 `NoteUnrecorded`(구조 진입이 부른다)는 미루고, 구간을 닫을 때 그 안에서 값 편집·구조 진입·`NoteUnrecorded`가 하나라도 있었으면 `NoteUnrecorded`를 한 번 부른다(`Unrecorded` 통지 하나 — 모은 패키지를 싣는다). 아무것도 없었으면 통지가 없다.
   - undo·redo 목록은 그대로다(기록이 없다).
   - 구간 안에서 연 Interactive 편집은 구간을 닫기 전에 끝낸다. 닫을 때 열린 편집이 남았으면 Fatal이다(개정 36 — 남기면 그 편집의 뒤 쓰기가 구간 밖 기록 없는 쓰기가 된다).
   - 구간이 열린 채 기록부가 끝나면 Fatal이다(개정 36 — 구간 객체가 나중에 놓이면 부서진 기록부에 닿는다).
   - 구간이 열린 동안 `CheckIdle`은 거짓이고 `Availability`는 "An unrecorded edit is in progress"다(개정 35 — 저장·자동 저장·명령이 구간 중간 상태를 보지 않는다. 저장 전 함수 안에서 연 구간은 돌아오기 전에 닫아야 한다 — 남기면 1의 재검사가 Fatal이다).
3. **추적기 확인.** `bool TransactionHistory::HasPackageTracker() const noexcept`(걸린 `PackageDirtyTracker`가 있는지).
4. **시험(EditorTests).** 저장 전 함수: 문서 저장·자동 저장 사본마다 등록 순으로 불리고 level·copy가 맞음, 비운 함수는 건너뜀, 시작하지 않은(늦은 Add의 시작 실패·열린 World 없는 `NotifySaving`) 서비스는 불리지 않음, hook 안의 기록 없는 편집이 저장된 패키지에 실림, hook이 World를 바꾸고 정착하지 않으면 Busy, hook 안 `Add` Busy·재진입 저장 Busy, 세션 없이 hook 없는 문서는 그대로. 구간: 열린 Transaction·적용 중·준비 구간·중첩 Busy, 통지 구독자 안에서 열림, 구간 안 Begin·Undo·Redo Busy, 값 편집 Warning 없음·패키지 dirty·닫을 때 `Unrecorded` 한 번(구조 진입 둘이어도 한 번), 빈 구간은 통지 없음, redo 목록 유지. `HasPackageTracker` 참·거짓. 개정 36 보강: 깨끗한 패키지에서 저장 전 함수가 구간 안 `EditField`로 쓴 값 — 저장 중 `Unrecorded` 통지 하나·저장 뒤 dirty 아님·다시 열면 값, 저장 전 함수 안 같은 문서의 `WriteLevelCopy`도 Busy, undo 적용 중(편집 관찰자 `OnUndoApplied` 안)·준비 구간 안 구간 열기 Busy. hook 없는 문서 저장은 기존 WorldDocument 레벨 시험이 덮는다. Fatal 경로(재검사·콜백 안 저장·남은 편집·기록부 먼저 끝남)는 시험하지 않는다.

### 40.18 WA1 세부(개정 37)

지형 TNR23(40.1절)이다. 지형 병합 처리기가 편집 World 서비스 안에서 칠 layer info 에셋을 열어 섞기 값을 읽는다. UE는 `TSoftObjectPtr::LoadSynchronous`(`Runtime/CoreUObject/Public/UObject/SoftObjectPtr.h`)가 `FSoftObjectPath::TryLoad`(`Private/UObject/SoftObjectPath.cpp`)로 패키지를 읽고, 읽은 객체는 참조·GC가 살린다. Rocks 에디터의 패키지는 에셋 세션의 `EditorPackageSet` 하나가 연다(22.3절 — 프로세스에 하나).

1. **길.** `EditorWorldServices`에 `Result<ObjectHandle> OpenAsset(AssetId id, Array<EditorWarning>* warnings = nullptr, AssetDiagnostic* failure = nullptr) noexcept`와 `OpenAsset(const LogicalPath& path, …)`을 더한다. 열린 World의 에셋 세션 `Packages().Open`을 그대로 부른다(이미 열렸으면 그 handle, 오류·경고·원본 재구성 hook도 `Open`과 같다). 서비스는 등록한 목록(`EditorShell::WorldServices()`)으로 부른다.
   - 요청의 안 1(`EditorShell`에 에셋 세션)은 고르지 않는다. 프로젝트가 없으면 null이고 프로젝트를 바꾸면 세션이 바뀌어 서비스가 수명을 따로 따져야 한다. 세션 전체(이름 바꾸기·삭제·복제)를 콜백 안에 열어 주게도 된다.
   - 안 2(콜백 인자)도 고르지 않는다. 닫기 직전 통지·기록부 구독자 같은 콜백 밖 자리에는 닿지 않고, started·saving 서명을 바꾼다.
   - 편집 World가 있는 동안에만 쓰는 좁은 길이라, 레벨 세션이 쥔 에셋 세션이 언제나 있다.
2. **에셋 세션 받기.** `StartWorld(World& world, TransactionHistory& history, EditorAssetSession& assets)`. 레벨 세션이 설정의 `assets`를 넘긴다(Open이 이미 그것을 필수로 검사한다). 목록은 started를 부르기 전에 쥐고 `EndWorld`가 끝나면 놓는다(시작 실패 정리도 같다).
3. **부를 수 있는 자리.**
   - 열린 World가 없으면(StartWorld 전·EndWorld 뒤) NotReady다.
   - ended 안(EndWorld·토큰 놓기·시작 실패 정리가 부르는 것)은 Busy다. ended는 에셋 세션 조작(삭제·이름 바꾸기가 거는 package closer → 레벨 세션 `ClosePackage`)이 집합의 표를 바꾸는 중에 불릴 수 있다.
   - 그 밖은 열 수 있다: started(늦은 Add 포함)·saving 안, 닫기 직전 통지(`TransactionClosingListener`), 기록부 구독자(`TransactionListener` — `UndoApplied` 등), 편집 관찰자(`OnUndoApplied` 포함), 기록 없는 편집 구간 안. 확인한 사실은 이렇다.
     - 패키지 집합의 객체 Registry는 편집 World의 객체 Registry와 따로다. 레벨 패키지는 집합에서 열고 `OpenLevel`이 World로 편입한다.
     - 기록부의 편집 관찰자 목록은 World Registry에만 걸린다(`TransactionHistory`가 `registry_.GetEditObservers()`로 확인). 그래서 `Open`의 인스턴스 만들기와 원본 재구성 hook이 하는 집합 쪽 편집은 World 기록부에 기록·dirty·열린 편집 세기를 남기지 않는다.
     - 저장 전 hook 뒤 재검사(40.17절 1)와 구간 규칙(40.17절 2)에도 닿지 않는다.
   - 게임 스레드 전용이다(목록·집합과 같다).
4. **연 패키지의 수명.**
   - 연 패키지는 집합이 쥔다. 참조 수가 없고, 프로젝트를 닫거나(에셋 세션 `Close`) 에셋 조작이 닫을 때까지(삭제·`ClosePackages`) 열린 채 남는다. UE에서 읽은 객체가 GC까지 남는 것과 같은 자리다.
   - 서비스가 놓을 것은 없다.
   - 레벨 열기가 실패하면(뒤 서비스의 started 실패 등) 레벨 세션이 그 열기 전에 없던 패키지를 닫는다(`CloseOpened`). 그래서 started 안에서 연 패키지도 닫히고, 원본 재구성 hook이 둔 dirty도 버려진다. 다음 World의 started에서 다시 연다.
   - handle은 세대를 검사한다. 패키지가 닫힌 뒤 `Resolve`는 실패하고, 다시 `OpenAsset`하면 없는 에셋이 NotFound다. 서비스는 해석한 포인터를 프레임 너머로 쥐지 않는다. id·경로나 handle을 쥐고 쓸 때마다 해석하며, 실패하면 다시 연다.
   - 여는 것만으로 패키지가 dirty가 되지는 않는다. 원본 재구성 hook이 고친 패키지는 집합이 dirty로 두지만 저장하지 않는다.
   - 연 패키지는 레벨 저장에 실리지 않는다.
   - World 객체의 soft 참조는 집합의 참조자 검사(`Close`의 ReferencedBy)에 들지 않는다. 그래서 에셋 삭제를 막지 않는다(UE soft 참조와 같다). 지운 뒤 열기는 NotFound이고, 처리기가 그 칠 layer를 건너뛰는지는 지형 몫이다.
5. **시험(EditorTests).**
   - World 없이 NotReady.
   - started 안에서 열기 성공.
   - 같은 에셋 두 번이면 같은 handle.
   - 논리 경로로 열기.
   - 없는 id면 NotFound(진단 None — 집합의 계약이다. 미리 다른 값을 둔 진단을 비우는지 본다).
   - saving 안, 닫기 직전 통지 안, 기록부 구독자(`UndoApplied`) 안, 기록 없는 편집 구간 안에서 열기 성공. 자리마다 직전에 집합이 그 패키지를 닫아 두어 새로 연다(이미 열린 handle 지름길이 아니라 인스턴스 만들기를 지난다 — 새 handle이 해석된다). 그 뒤 기록부 undo·redo 수와 `CheckIdle`이 그대로이고(닫기 직전 통지는 그 Transaction 하나만 늘어난다), 기록 없는 구간에서는 dirty와 Unrecorded 통지도 그대로다.
   - 여는 대상은 레벨이 아닌 에셋이다(layer info 자리).
   - ended 안 Busy(세션 닫기·토큰 놓기).
   - 집합이 패키지를 닫은 뒤(`EditorPackageSet::Close`) 옛 handle의 `Resolve`가 실패하고, 다시 열면 새 handle이다.

### 40.19 WA2 세부(개정 39)

지형 TNR23(40.1절) 2·3과 1의 남은 몫(연 handle을 읽는 길)이다. 지형 병합 처리기(TN2d4c3)가 layer info를 읽고, layer info가 바뀌면 그것을 쓰는 지형을 다시 병합하고, Transaction 밖에서 건 병합 예약을 프레임마다 처리한다.

UE 대응은 이렇다.

- layer info 값이 바뀌면 `ULandscapeLayerInfoObject`의 setter·`PostEditChangeProperty`가 `BroadcastOnLayerInfoObjectDataChanged`(`Runtime/Landscape/Private/LandscapeLayerInfoObject.cpp:53–209`, `bRequiresLandscapeUpdate`)로 알린다. 그 delegate를 `ALandscapeProxy::OnLayerInfoObjectDataChanged`(`Private/Landscape.cpp:3295`)가 받아 다시 병합한다.
- 병합 처리는 `ULandscapeSubsystem::Tick`이 지형마다 `ALandscape::TickLayers`를 부른다(`Private/LandscapeSubsystem.cpp:867–874`). 에디터이고 PIE가 아닐 때만 부른다(`!World->IsPlayInEditor() && GEditor->PlayWorld == nullptr`).

1. **집합 읽기 접근.** `EditorPackageSet* EditorWorldServices::AssetPackages() noexcept`를 더한다.
   - 열린 World의 에셋 세션 `Packages()`다. World가 없거나 ended 안이면 null이다(`OpenAsset`의 NotReady·Busy와 같은 자리).
   - 쓰임은 읽기다: `Find`, `Registry().Resolve(Access(), handle)`, 해석한 객체의 값 읽기.
   - 에셋 값 바꾸기는 에셋 편집 기록부(`AssetEditing`)를 거친다. 여기서 직접 쓰면 undo·dirty가 남지 않는다. 닫기·저장은 에셋 세션 몫이다. 서비스가 부르지 않는다.
   - 해석한 포인터의 수명은 40.18절 4와 같다(프레임 너머로 쥐지 않는다).
   - `OpenHistory()`는 열린 World의 실행 취소 기록이다. World가 없으면 null이다(개정 49).
2. **패키지 변경 알림.**
   - `EditorWorldService`에 선택 함수 `void (*packagesChanged)(void* context, World& world, Span<const AssetId> packages) noexcept`를 더한다(null이면 부르지 않는다).
   - `void EditorWorldServices::NotifyPackagesChanged(Span<const AssetId> packages) noexcept`가 시작한 서비스마다 등록 순서로 부른다.
     - 빈 목록은 "모름"이다. 받은 서비스는 자기가 쓰는 패키지가 모두 바뀌었다고 본다.
     - World가 없으면 할 일이 없다(알릴 서비스가 없다).
     - ended 안이면 버린다(그 World는 끝나는 중이다).
     - 서비스 콜백 안(started·saving·packagesChanged·tick, 그리고 그 안의 기록부 통지)에서 오면 모아 두었다가 가장 바깥 호출(StartWorld·Add — 실패해도·saving 전달·Tick·NotifyPackagesChanged)이 콜백을 다 부른 뒤 한 번에 전달한다. 같은 서비스가 자기 콜백 안에서 다시 불리지 않는다.
     - 전달이 다시 알림을 낳는 고리는 `MaxNoticeRounds`(16) 차례에서 끊는다. 남은 알림은 Error 로그와 함께 버린다(서비스 버그다).
     - 모으기 할당이 실패하면 "모름"으로 바꾼다(알림을 잃지 않는다). 모은 동안 ended로 넘어가면 버린다.
   - 패키지 닫기 알림은 `void NotifyPackagesClosed(Span<const AssetId> ids) noexcept`로 따로 받는다. 늘 모아 두었다가 다음 바깥 호출(보통 그 프레임이나 다음 프레임의 `Tick`)에서 전달한다. 닫기 통지는 집합 `Close`(삭제의 package closer·`Reload`·`ClosePackages`) 도중에 오므로, 거기서 서비스가 `OpenAsset`으로 다시 열면 삭제가 Busy로 실패하고 `Reload`의 다시 열기가 건너뛰어진다. World가 없거나 ended 안이면 버린다.
   - 원천은 `EditorWorldAssetNotices`(EditorBackend, 새 클래스·파일)다. `AssetEditing`의 기록부에 `TransactionListener`로, `AssetEditing`에 `AssetEditingListener`로 걸고 `EditorWorldServices`로 넘긴다.
     - `Finalized`·`UndoApplied`·`RedoApplied`·`Canceled`·`Unrecorded` 통지는 `packages`가 있으면 그 목록을 넘긴다.
     - `packages`가 비었어도 `contentChanged`가 참이면 "모름"으로 넘긴다(목록 복사 실패 — 기록부가 Warning을 남긴다).
     - 한계: 값만 바꾼 통지(`Finalized`·값 undo·redo — `contentChanged` 거짓)에서 목록 복사가 실패하면 빈 목록과 구별할 수 없어 넘기지 않는다(기록부 Warning이 남는다). 빈 목록을 늘 "모름"으로 넘기면 선택만 바꾼 Transaction마다 모든 지형을 다시 병합하게 된다.
     - 값만 바꾼 undo·redo는 `contentChanged`가 거짓이다(18.7절). 그래서 거르는 기준은 `packages`다.
     - `OnPackagesClosed(ids)`(닫기·다시 읽기·삭제)는 `NotifyPackagesClosed(ids)`로 넘긴다(위 — 다음 바깥 호출에서 전달).
     - 수명: `AssetEditing`·`EditorWorldServices`보다 먼저 부순다. 소멸자가 두 구독을 뗀다. 셸은 `ShellAssetEditing`이 시작한 뒤 만든다.
   - `TransactionHistory`의 `Finalized` 통지가 그 Transaction의 패키지 기록을 `packages`로 싣는다(지금은 비어 있다). `contentChanged`는 그대로 거짓이라 문서 revision 거르기(19.3절)는 바뀌지 않는다.
   - 범위 밖: 기록부를 거치지 않는 집합 변경(재임포트의 `RebuildOpened`·직접 `MarkDirty`)은 지금 알리지 않는다. layer info는 원본 파일이 없어 해당하지 않는다. 필요해지면 집합 쪽 변경 알림을 따로 더한다.
3. **프레임 처리.**
   - `EditorWorldService`에 선택 함수 `void (*tick)(void* context, World& world) noexcept`를 더한다.
   - `void EditorWorldServices::Tick() noexcept`가 시작한 서비스마다 등록 순서로 부른다. World가 없으면 할 일이 없다.
   - 셸은 프레임 갱신(`UiWindowSet::SetFrameUpdate` — 모달 프레임·live resize 바로 그리기에서는 불리지 않는다)에서 Tryout `Tick` 앞에 부른다. 그래서 Play를 시작하는 프레임에도 병합이 먼저 끝난다. Tryout 세션이 있으면 부르지 않는다(UE와 같다).
   - 셸은 Tryout 세션이 있는 프레임에 `EditorWorldServices::Suspend()`를 부른다(개정 48). `Tick`이 멈춘 뒤 첫 호출만 시작한 서비스의 선택 함수 `void (*suspended)(void* context, World& world) noexcept`를 등록 순서로 부른다. 서비스는 여기서 진행 표시나 "프레임이 더 필요함"을 거둔다. 다음 `Tick`이 다시 시작이라 따로 알리지 않는다. 콜백 규칙은 tick과 같다.
   - 열린 Interactive 편집(끌기) 중에도 부른다. 끌기 중 무엇을 할지는 서비스가 정한다(UE `TickLayers`도 끌기 중에 돈다).
   - 서비스 콜백 안에서 `Tick`을 부르면 Fatal이다(셸 프레임만 부른다).
4. **콜백 규칙.** packagesChanged·tick 안은 started·saving과 같다.
   - `Add`는 Busy, 토큰 놓기·`EndWorld`·`Tick`·레벨 저장(`NotifySaving` — 저장 전 단계를 건너뛴 저장)은 Fatal이다.
   - `OpenAsset`·`AssetPackages`를 쓸 수 있다.
   - World 기록부 연산은 기록부 규칙대로다(tick 안의 Transaction은 열고 닫는다).
   - 게임 스레드 전용이다.
5. **시험(EditorTests).**
   - `AssetPackages`: World 없이 null, started 안 그 세션의 집합, ended 안 null.
   - `NotifyPackagesChanged`: 시작한 서비스만 등록 순서로 목록을 받는다. World 없이는 아무도 받지 않는다. 빈 목록이 그대로 간다.
   - 콜백 안(packagesChanged·tick 안 알림)에서 온 알림은 그 콜백이 돌아온 뒤 전달된다. 순서 기록으로 확인한다.
   - 늦은 Add의 started가 알린 뒤 실패해도 그 알림이 Add가 돌아오기 전에 전달된다.
   - 자기에게 계속 알리는 서비스는 `MaxNoticeRounds` 차례 뒤 끊긴다(받은 수로 확인).
   - ended 안 알림은 버린다.
   - `Tick`: 시작한 서비스만 등록 순서로 받는다. World 없이는 부르지 않는다. tick 안 `OpenAsset`이 열린다. `Suspend`는 이어 불러도 한 번이고, `Tick` 뒤에는 다시 부른다.
   - `EditorWorldAssetNotices`:
     - 에셋 문서 값 편집(Transaction) → 그 패키지 id.
     - undo → 같은 id(값만 바꾼 undo).
     - redo → 같은 id.
     - 기록 없는 편집 구간의 값 편집(`Unrecorded`) → 같은 id.
     - `ClosePackage` → 바로 전달하지 않고 다음 `Tick`에서 그 id.
     - 소멸 뒤에는 알림이 없다.
   - `Finalized` 통지의 `packages`에 편집한 패키지가 있다(PackageDirtyTests).

### 40.20 TRP1 세부(개정 41·42)

Ignis WTR2(40.1절)다. 맵 열기가 Director 선택 전에 맵 WorldSettings를 보도록 WorldSettings 4.4절이 열기를 prepare(편입 전 본문 `PreparedLevel`)와 populate(편입)로 나눈다. Tryout도 같이 나눈다. UE PIE도 같은 순서다: 편집 World를 복제하고(`CreatePIEWorldByDuplication`, `GameInstance.cpp:332`) 그 WorldSettings로 GameMode를 고른 뒤(`SetGameMode`, `:498`) Actor를 초기화한다(`InitializeActorsForPlay`, `:529`).

1. **LevelAssetsEditor(TRP1a — Strata).** `AdoptTryoutLevel`의 앞 절반과 뒤 절반을 공개 함수 둘로 나눈다. `AdoptTryoutLevel`은 둘을 잇달아 부르는 것이 된다(동작·로그 같음).
   - `PrepareTryoutLevel(allocator, tryout, body, TryoutLevelAdoption& report, diagnostic) → Result<PreparedLevel>`: 다시 쓰기 → 해석·검증 → `PrepareLevelBody`(쿠킹 검사, native 편집 데이터 읽기 — 40.8절 6). report는 먼저 비우고 `removedActors`·`removedComponents`·`nativeDataNodes`·`nativeDataError`를 채운다(`adopted`는 비어 있다). 오류·로그는 지금 `AdoptTryoutLevel`의 편입 전 오류와 같다(쿠킹 본문 검사 위반은 CorruptData — 쿠커가 막았어야 하는 손상).
     - 스크립트 묶기(개정 42의 binder 인자는 없어졌다 — Tryout World의 TypeRegistry에 걸린 binder를 쓴다, ScriptRuntime 54.3절): 편집 본문 → Cooked 본문 다시 쓰기의 임시 Registry에 Bind·Release를 한 번씩 한다. Bind 실패는 Prepare 실패(진단 None, Release 없음, Level 없음)다. `AdoptPreparedTryoutLevel`은 다시 쓰기를 하지 않으므로 binder가 없다.
     - 주 예약은 prepared가 주 Level일 때만 한다(`prepared.IsMain()` — `body.main`을 따른다). 주가 아닌 Level을 예약하면 그 편입이 InvalidArgument다(WorldSettings 2.4절).
   - `AdoptPreparedTryoutLevel(tryout, PreparedLevel&& prepared, TryoutLevelAdoption& report) → Result<void>`: `AdoptPreparedLevel` 뒤 `report.adopted`를 채운다. 실패하면 지금과 같은 요약 Error 한 줄이고 report는 그대로다. prepared가 비었거나 다른 World의 것이면 InvalidArgument다(`AdoptPreparedLevel` 규칙).
   - 준비만 하고 버리면 Level은 편입되지 않고 주 예약도 풀린다(`PreparedLevel` 소멸 규칙). native 편집 데이터는 이미 읽었지만 객체와 함께 GC가 회수한다.
2. **TryoutSession(TRP1b — Ignis WT3).** `MapDesc::prepare`·populate의 새 인자와 같은 커밋으로 잇는다. prepare는 `PrepareTryoutLevel`(report는 세션의 `adoption_`), populate는 `AdoptPreparedTryoutLevel`이다. 시작 Info 로그와 진단(`diagnostic_`)은 그대로다. Director는 맵 WorldSettings의 `directorOverride`를 본다(4.4절 4).
3. **시험.**
   - TRP1a(`TryoutLevelCopyTests`):
     - 나눈 두 함수의 결과(Actor 수·뺀 EditorOnly 수·native 노드 수·native 첫 오류)가 같은 본문을 다른 Tryout World에 `AdoptTryoutLevel`로 편입한 결과와 같다(개정 42 — 상수가 아니라 직접 견줌). native 노드가 있는 레벨(40.8절 시험의 구성)과 읽기 실패 형도 견준다.
     - Prepare는 report의 모든 칸을 먼저 비운다(성공 경로에서도 `adopted`가 빈다).
     - 다른 Tryout World의 prepared 편입은 InvalidArgument이고 prepared는 그대로다(개정 42).
     - 준비 뒤 `ReserveMainLevel(prepared.Level())`이면 Tryout World의 유효 WorldSettings가 복제 본문의 것이다. 편입하면 그대로 주 Level의 것이다.
     - 준비한 것을 편입하지 않고 버리면 예약이 풀리고 Level이 없다. GC 뒤 Level handle이 풀리지 않는다.
     - Tryout World가 아니면 `PrepareTryoutLevel`이 InvalidArgument이고 report는 빈다. 빈 `PreparedLevel`의 편입은 InvalidArgument다.
   - TRP1b: Ignis WT3 시험(Tryout 회귀, Director override).
