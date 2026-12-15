## 40. 다른 세션 요청(편집 World subsystem·native 부가 byte)

상태: 개정 10(2026-12-16 — EF1 세부, 40.9절). 개정 9(2026-12-16 — NP2 리뷰 반영: 노드는 Tryout에 실리는 본문 노드에서 고름, 이름 경로 되찾기 확인, 40.8절). 개정 8(2026-12-16 — NP2 세부, 40.8절). 개정 7(2026-12-16 — NP1 리뷰 반영: 짝은 같은 클래스 선언, 되살리기는 등록 전에 읽음, native 실패는 구조 실패와 따로). 개정 6(2026-12-16 — NP1 세부, 40.6절). 개정 5(2026-12-16 — WS1 리뷰 반영: ComponentAssetLoader·BodyMaterialResolver 기본 판정, 40.2절 순서, 공용 pool 후속 SN1. 지형 TNR17 접수, 단계 EF1). 개정 4(2026-12-16 — WS1 구현: Audio는 둘 다, BodyMaterialResolver는 게임 전용, 호스트 폐포 사실, 편집 World 이름 pool). 개정 3(2026-12-15 — WS1 세부, STD221). 개정 2(2026-12-15 — 지형 답: 시작 묶음 요구). 개정 1(2026-12-15 — 지형 TNR14·TNR15 접수, 방향과 단계만. 세부는 단계 착수 때 이 장에 먼저 적는다).

### 40.1 받은 요청

| 번호 | 보낸 쪽 | 내용 | 필요한 때 |
|---|---|---|---|
| TNR14 | 지형([Terrain](../Terrain/README.ko.md) 10.3절, 지형 개정 16) | 편집 World도 모듈 World subsystem catalog의 subsystem을 만든다. 제공하는 쪽이 World 종류(편집만·게임만·둘 다)를 고른다. 지형은 편집 World Tick에 기대지 않는다(37.7절 2 시계 고정 그대로) | 지형 TN6(편집 모드) 전 |
| TNR15 | 지형(같은 절) | 리플렉션 밖 native 데이터(지형 `TerrainComponentEditData` — 높이·weight 평면)를 가진 component가 구조 스냅샷·복제 때 부가 byte를 직접 쓰고 읽는 hook. byte 형식은 제공하는 쪽이 정한다(지형 2.3절 판 1). 그 전까지 지형은 Terrain component·Actor의 삭제·복제를 막고 이유를 보인다 | 지형 TN2f 전 |
| TNR17 | 지형([Terrain](../Terrain/README.ko.md) 10장 TNR17·2.2절 TN2b2b, 지형 개정 21) | **편집 동반 필드.** 형의 AfterEdit가 편집 항목 말고 다른 최상위 필드도 쓰면(지형 `TerrainRegion` 덮어쓰기 표지 `overriddenSharedProperties` — UE `ALandscapeStreamingProxy::PostEditChangeProperty`) 그 필드도 같은 기록에 들어가 undo가 함께 되돌려야 한다. UE는 `Modify`가 객체 전체를 기록한다. Rocks `TransactionHistory::RecordBefore`는 `EditBatch` 항목의 최상위 필드만 기록하고, hook 안에서 다시 `EditObjects`를 부르는 길은 Interactive 편집 중 Busy다. 요청 모양(정하는 것은 이쪽): 타입 hook(에디터 데이터 빌드만, `requires`로 감지)이 편집 항목마다 함께 쓰는 FieldId를 알리고, `EditObjects`·`EditField`·`InteractiveEdit::Begin`이 관찰자 `OnBeforeEdit` 전에 객체마다 모아 `EditBatch`에 싣고, `TransactionHistory`가 같은 첫 기록 규칙으로 기록·undo(되쓰기, `AfterUndo` fields 포함)한다 | 지형 TN2b2b 전(급하지 않음) |

### 40.2 확인한 사실

1. 편집 World는 `EditorLevelSession`(EditorBackend `WorldEditing/EditorLevelSession.cpp`)이 `WorldDesc::subsystems` 없이 `WorldKind::Editor`로 만든다. catalog를 모으는 곳은 `GameInstance.cpp` `BuildSubsystemLists`(`GameInstanceConfig::moduleSubsystems`)뿐이다.
2. `WorldSubsystemCatalog`는 World 모듈이 호스트 서비스로 올리고 엔진 모듈이 `SubsystemCatalogOffer`로 자기 형을 올린다. 셸에서는 엔진 묶음(`StartEngineGroup` — Tryout 첫 Play, STD175)이 늦게 시작하므로 편집 World를 열 때 엔진 묶음 모듈의 형이 catalog에 아직 없을 수 있다.
3. `SubsystemType::shouldCreate(owner)`가 이미 있고, 없으면 소유자 기본 판정(`defaultShouldCreate`)이다. World는 `Kind()`를 준다.
4. UE 5.8 `UWorldSubsystem::DoesSupportWorldType` 기본은 Game·Editor·PIE 모두 참이다(`WorldSubsystem.cpp`). 하위 형이 덮어 게임 전용·편집 전용을 고른다.
5. 지형 답(2026-12-15): Terrain 런타임 모듈은 Navigation처럼 엔진 모듈이고 `TerrainWorldSubsystem`(지형 TN2c)을 `SubsystemCatalogOffer`로 올린다. 편집 World에는 레벨을 열 때부터 Terrain Actor가 있고 등록·이웃 찾기·높이 질의가 이 subsystem을 쓰므로, 형이 레벨 열기 전에 catalog에 있어야 한다(Tryout 첫 Play는 늦다). Editor 모듈 `TerrainEditor`(지형 TN2d — merge flush·저장·열기 hook)도 편집 World를 열기 전에 시작해야 한다. 판정은 기본(게임·편집 모두)이다.
6. 구조 삭제 undo(17장 STD17·17.11절 `DestroyComponentsRecorded`)는 리플렉션 직렬화 스냅샷이다. Actor 복제·복사·붙여넣기 명령은 아직 없다(36.1절). Tryout World 복제는 `EncodeLevelForTryout`(레벨 패키지 byte)이다.
7. (개정 3 — 2를 고친다) 엔진 묶음은 셸보다 먼저 선다: RocksStrata `Main.cpp`가 셸 모듈을 적재하기 전에 `StandaloneShaderHost`(UI 셰이더 호스트)를 만들고, 그 생성자가 `StartEngineGroup`(= `StartPhase(PostDefault)` — Default 단계까지의 Editor 모듈도 함께)을 부른다. 셸 시작 뒤 `StartEngineGroup` 측정은 0.003ms(이미 선 묶음의 사용자 수만 오름)였다. 그래서 첫 레벨 열기 전에 엔진 모듈(Terrain 포함)과 Default 단계 Editor 모듈(TerrainEditor)이 이미 서 있고, catalog에 그 형이 있다 — UE 에디터도 시작 때 엔진 모듈을 모두 적재한다. 시작 묶음을 옮길 일이 없다.
8. (개정 3) 지금 catalog 형 12개 중 다섯은 자기 판정이 있다: `NavigationWorldSubsystem`(Game·Tryout·Editor — 편집은 Dynamic 생성), `PhysicsWorldSubsystem`(Inactive 밖 — 편집은 step 없음), `PrefabSubsystem`(Game), `AiSystem`·`AiPerceptionSystem`(Game·Tryout·Preview — UE `UWorld::CreateAISystem`). 판정 없는 것: `LineBatchSubsystem`·`AvoidanceManager`(World), `LevelLoader`(LevelAssets — 쿠킹 레벨 런타임 로더), `ComponentAssetLoader`(EngineAssets — 컴포넌트 에셋 lease), `AudioWorldSubsystem`(EngineAudio — 재생), `RenderSceneSubsystem`·`BodyMaterialResolverSubsystem`(WorldIntegration — 후자는 `ComponentAssetLoader` 필수 의존). 모두 엔진 Subsystem이 없어도 Initialize가 성공한다(없으면 연결하지 않음).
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
| NP3 | Actor 복제·복사·붙여넣기 명령이 생길 때 같은 hook을 부른다 | 그 명령의 시험에 같이 |
| EF1 | 편집 동반 필드(TNR17): 세부는 40.9절(개정 10 — ChangeNotification CN-D31·15장 개정 6과 함께. CU5 담당 세션은 몫을 끝냈고 기록·undo가 EditorBackend 소관이라 Strata가 맡는다) | 동반 필드를 hook이 쓰는 편집 → undo가 둘 다 되돌림(`AfterUndo` fields 포함), Interactive(drag) 경로도 같음 |
| SN1 | 공용 이름 pool(40.2절 11): 호스트 설정 문맥(`HostSettings`)과 셸 에셋 타입 세션이 이름 pool 하나를 나눈다 — 편집 World의 Navigation "different name pool" Warning을 없앤다(Tryout·게임 World 쪽은 엔진 pool과 설정 pool의 같은 문제라 함께 본다). 세부는 착수 때 | 셸 편집 World 열기에 그 Warning 없음(self-test 로그), 설정 Name과 World Name 직접 비교 |

순서: ES4b 뒤 WS1 → NP1 → NP2 → EF1 → SN1. NP3은 복제 명령 단계와 같이 간다. 지형 쪽이 먼저 필요하면(TN2b2b·TN2f·TN6 착수) 그 단계를 앞으로 당긴다.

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

### 40.8 NP2 세부(개정 8)

UE 근거: PIE World는 `UEditorEngine::CreatePIEWorldByDuplication`이 편집 World 패키지를 `StaticDuplicateObject`(`PPF_DuplicateForPIE`)로 복제해 만든다. 객체 `Serialize`가 리플렉션 밖 데이터도 쓰므로 `ULandscapeComponent` 편집 원천이 따라가고, 컴포넌트 등록(`UWorld::InitializeActorsForPlay` → `RegisterAllComponents`)은 복제가 끝난 뒤다. Rocks Tryout 복제는 리플렉션 본문(편집 구성 본문 → 쿠킹 다시 쓰기 — 35장 STD176)이라 native 데이터를 따로 싣는다. 지형 TNR13(레벨 패키지 bulk)을 기다리지 않는다: 그 길은 디스크 패키지이고 Tryout 본문(`EncodeLevelBody`)에는 bulk가 없다. TNR13 뒤에도 저장하지 않은 편집은 이 길로만 Tryout에 간다.

1. **용도(ObjectRuntime `Object/NativeEditData.h`).** `enum class NativeEditDataPurpose : uint8 { Undo, Tryout, Duplicate }`(UE `PPF_DuplicateForPIE`·`PPF_Duplicate` 대응). `NativeEditDataWriter(out, purpose)`·`NativeEditDataReader(bytes, purpose)`가 싣고 hook은 `Purpose()`로 본다. `AppendNativeEditData`·`ApplyNativeEditData`는 마지막 인자 `purpose`(기본 `Undo` — 구조 스냅샷 NP1)를 받아 넘긴다. 형은 용도마다 다른 byte를 써도 되지만 같은 용도의 write·read가 짝이다(블록은 용도를 적지 않는다 — 쓰는 쪽과 읽는 쪽이 같은 용도를 넘긴다). Duplicate는 NP3(복제·붙여넣기)의 몫이다.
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

UE 근거: `UObject::Modify`(`Runtime/CoreUObject/Private/UObject/Obj.cpp`)가 `GUndo->SaveObject`로 객체 전체를 기록한다(`Editor/UnrealEd/Private/EditorTransaction.cpp` `FTransaction::SaveObject` — 객체의 첫 `Modify`만). 그래서 `PostEditChangeProperty`가 편집 속성 말고 다른 속성(지형 `ALandscapeStreamingProxy`의 덮어쓰기 표지)을 써도 undo가 함께 되돌린다. Rocks Transaction은 편집 항목의 최상위 필드만 기록하고(15장 15.4절 — ChangeNotification CN-D28 (b)) hook 안에서 다시 부른 `EditObjects`는 Interactive 편집 중 Busy라, 형이 함께 쓰는 필드를 편집 전에 알리게 한다(TNR17).

1. **타입 hook(ChangeNotification CN-D31).** `Result<void> CollectEditCompanions(EditCompanions& out) const noexcept`. 매개변수 형식 `EditCompanions`(ObjectRuntime `Object/EditChange.h` — 형식은 모든 빌드, 감지·호출은 에디터 데이터 빌드)는 입력 `Change()`(그 편집 항목의 `EditChange` — 같은 편집의 `BeforeEdit`가 받는 값과 같다: object·memberField·path·pathIndex·kind·origin·objectIndex·batchSize, write 이하 칸은 뜻이 없다)와 `Result<void> Add(Guid field)`(함께 쓰는 최상위 FieldId를 더한다 — 할당 실패 OutOfMemory)를 준다. 감지·모양 검사·상속은 CN-D17·CN-D27과 같다(RMC2906, `RuntimeTypeOps::editHooks`의 새 칸 `collectEditCompanions`, 빈 칸은 기반 레코드에서 물려받는다). hook은 알리기만 한다(const — 편집·Registry 구조 변경을 하지 않는다). 무엇을 알릴지는 형이 정한다 — origin·kind로 거른다(지형: 덮어쓰기 가능 필드를 origin User·Tool이 바꾸면 `overriddenSharedProperties`).
2. **모으기(`EditObjects`·`EditField`·`InteractiveEdit::Begin` — CN-D19 새 단계 (1b)).** (0) 같은 값 제외·(1) `CanEdit` 뒤, (2) 관찰자 `OnBeforeEdit` 전에 객체마다 항목 순서로 hook을 부른다(hook 없는 형은 건너뛴다). 객체마다 모은 필드는:
   - 그 객체 형의 최상위 필드여야 한다(스키마 — 기반 필드 포함). 아니면 InvalidArgument와 Error("Edit companions of {Type} name field {Field}, which is not a top-level field of the type")다.
   - 같은 객체 안의 중복과, 이번 편집 항목의 최상위 필드(이미 기록된다)는 뺀다.
   - hook 오류는 그 오류와 Error 로그(형 이름·객체 slot)다.
   - 실패하면 편집은 아무것도 하지 않는다(관찰자·`BeforeEdit`를 부르지 않는다 — `CanEdit` 거부와 같은 자리, 반환은 Failure).
   `ApplyUndo`(origin Undo — 기록 그대로 되쓴다)는 모으지 않는다.
3. **싣기.** `EditBatch::companions`(`Span<const EditCompanion>`, `struct EditCompanion { uint32 objectIndex; Guid field; }` — objectIndex는 `batch.objects` 색인, objectIndex 순, 객체 안은 처음 알린 순)다. 그 편집의 Before·After·Cancelled batch가 모두 같은 목록이고(Interactive는 Begin부터 Commit·Cancel까지), `OnUndoApplied` batch는 비어 있다. 관찰자는 쓰지 않아도 된다(지금 편집 관찰자는 `TransactionRecorder`뿐이다).
4. **Interactive.** Begin이 한 번 모은다(Update·Commit은 다시 모으지 않는다 — drag 동안 집합이 고정이다, UE도 drag 시작의 `Modify` 한 번이 기록이다). 객체마다 항목 최상위 필드와 그 객체의 동반 필드의 시작 값(메모리 값)을 상자로 둔다(강한 참조를 담은 동반 필드는 항목 필드처럼 Unsupported). Cancel은 그 객체의 항목 필드와 동반 필드를 한 묶음으로 되쓴다(원자 — `ApplyUndo`와 같은 되쓰기).
5. **기록(EditorBackend `TransactionHistory` — 15장 15.4절 개정 6).** `RecordBefore`가 객체마다 항목 필드 다음에 그 객체의 동반 필드를 같은 첫 기록 규칙·같은 기록 방식(값 상자, 강한 참조는 참조 기록, 실패는 "기록 불완전")으로 기록한다. `ResolveAfter`의 "이번 편집이 쓴 칸"에 그 객체의 동반 필드를 넣는다(재진입 같은 칸 규칙도 같다). 철회(`WithdrawEdit`·쓰지 못한 객체)는 편집 번호로 하므로 그대로 된다. undo·redo는 대상 필드를 되쓰므로 동반 필드도 되쓰고 `AfterUndo`·`OnUndoApplied`의 fields에 들어간다.
6. **시험.**
   - ObjectRuntime(FoundationTests — fixture `ReflectionTestFixtures/EditFixture.h`의 새 형 `EditCompanionTarget`: `value`를 origin User·Tool이 바꾸면 `marker`를 알리고 AfterEdit가 쓰인 편집마다 marker를 올린다, hook 실패·최상위 필드 아님 모드): `EditField`의 Before·After batch에 companions, origin Propagation이면 없음, 항목에 marker가 있으면 빠짐·중복 빠짐, hook 오류는 편집 실패·관찰자 호출 0·값 그대로, 최상위 필드 아님 InvalidArgument·Error 로그, 파생 형이 hook을 물려받음, Interactive Begin batch에 companions·Cancel이 marker를 시작 값으로 되돌림.
   - meta(ToolTests `Meta.EditHooks`): hook 감지·두 빌드 조합 컴파일, 모양 어긋남 RMC2906.
   - EditorBackend(EditorTests): Transaction 안 `EditField` → undo가 value·marker 둘 다 되돌리고 `AfterUndo` fields에 marker → redo, drag Begin·Update·Commit → undo가 둘 다, drag Cancel → marker 시작 값·기록 없음, 한 Transaction의 두 편집 → marker는 첫 값 하나만 기록, 쓰지 못한 객체(NotWritten)의 동반 기록 철회.
