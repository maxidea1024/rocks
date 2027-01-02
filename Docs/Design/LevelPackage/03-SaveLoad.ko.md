# 레벨 패키지 — 3. 저장·열기·로드

[목차](README.ko.md)

본문 인코딩·해석은 런타임 모듈 `LevelAssets`의 `LevelBody`가 맡는다(편집기·쿠커·게임이 같은 함수를 쓴다). 편집기 쪽 저장·열기는 Developer 모듈 `LevelAssetsEditor`(EditorPackageSet·LevelAssets에 의존)가 맡고 Strata가 부른다.

## 3.1 본문 API(`LevelAssets/LevelBody.h`)

```cpp
// 구성은 World의 LevelSaveConfig(Editor·Cooked)를 그대로 쓴다(6.2절).

struct LevelBodyEncodeResult {
    Array<uint8> bytes;                       // graph v2(2.3절)
    Array<WorldBodyType> types;               // TypeId 정렬(2.5절)
    Array<WorldBodySubobject> subobjects;     // (owner, subobject) 정렬(2.5절)
    Array<WorldBodySoftUse> softUses;         // 본문 Soft 값과 쓰임 표지(EditorOnly·LazyLoad·Required), 정렬·합침(2.4절)
    Array<Guid> crossLevelEntities;           // 다른 Level을 가리키는 SoftEntityId 값의 entity(4.4절)
    uint32 objectCount = 0;
    uint32 actorCount = 0;
};

// level(노드 1)을 config 구성으로 인코딩한다. 나머지 노드는 graph Include 발견이다(6.2절 — 먼저 6.4절
// 검증을 통과해야 한다). Cooked는 Strip한 임시 Registry의 Level만 받는다.
Result<LevelBodyEncodeResult> EncodeLevelBody(Allocator&, ObjectRegistry& worldObjects, TypeRegistry&,
                                              const ObjectAccessContext&, ObjectHandle level,
                                              LevelSaveConfig, AssetDiagnosticSink&) noexcept;

// 해석은 세 단계다(graph Stage 스레드 규칙 — ObjectGraph.h:471-480·497).
// 1. 소유 스레드: Stage를 만들고 표 크기·bodyTypes·bodySubobjects를 대조한다.
Result<WorldBodyStage> BeginLevelBody(Allocator&, ObjectRegistry& target, TypeRegistry&,
                                      const ObjectAccessContext&, Span<const uint8> bytes,
                                      const WorldBodyTables&, const WorldBodyLoadOptions&) noexcept;
// 2. 어느 스레드: graph Validate(byte·Record·마이그레이션·Soft 수집).
Result<void> ValidateWorldBody(WorldBodyStage&) noexcept;
// 3. 소유 스레드: CreateObjects(생성 문맥 — 허가가 만든 문맥, 6.7절) → ApplyFields → CheckRequired →
//    prepare(Commit 전 — 클러스터 가입 World::JoinLevelCluster, 6.9절) → Commit → BindEvents. 결과는 Level 루트다.
Result<RootRef<Object>> CommitLevelBody(WorldBodyStage&, ConstructionContext&,
                                        const WorldBodyPrepare& prepare) noexcept;
```

- `WorldBodyLoadOptions`: 구성(Editor·Cooked — 2.5절 판정), 진단 sink, 한도(`LevelGraphLimits` — 2.6절), `keepUnresolvedEventBindings`(편집기 true — 바인딩 대상이 아직 없어도 보존, 게임 false — `ObjectGraph.h:346-349`), migrate 콜백(아래).
- **LP2b 구현에서 정한 점**(2026-12-04): 타입 표는 인코딩한 본문 byte에서 만든다 — `DescribeLevelBody(allocator, registry, types, access, bytes, ClassDefaultsConfiguration, WorldBodyDescription&)`가 graph Validate로 노드를 읽고(`ObjectGraphStage::NodeCount`·`NodeSummary` — 노드 타입·Outer·선언 subobject·Record 버전, 새 접근자) 지문을 조회한다. 저장·쿠커가 같은 함수로 표를 쓰고 로더는 같은 노드 요약으로 대조하므로 규칙이 한 벌이다. 해석 단계의 버전·손상 판정은 `ErrorCode`(CorruptData·Unsupported·NotFound)와 옵션 `WorldBodyLoadOptions::diagnostic`의 에셋 진단 코드(CorruptPackage·UnsupportedVersion·NewerVersion)로 돌려준다. 구성은 `ClassDefaultsConfiguration`(Editor·Cooked)이고, World의 `LevelSaveConfig`는 `EncodeLevelBody`(LP2c — World 검증·Strip 뒤)에서 이것으로 옮긴다. 모듈 `LevelAssets`(시험 그룹은 ReflectionTestFixtures의 선언 subobject 소유 객체로 본문을 만든다 — `LevelBody_` 시험 5개).
- **LP2c 구현**(2026-12-04): `EncodeLevelBody(allocator, objects, types, access, level, LevelSaveConfig, LevelBodyEncodeResult& out)` — graph Include·NodeTable·Level 한도, Editor·Cooked 기준 차이(Cooked는 EditorOnly 필드 제외·EditorOnly 클래스 Exclude), Required 거부. 결과는 본문 byte, `description`(DescribeLevelBody와 같은 표), `softUses`(`WorldBodySoftUse` — 값과 plain·lazy·editorOnly·required 표지, (asset, 경로) 정렬로 합침), `crossLevelEntities`(SoftEntityId 값 가운데 이 본문 Actor의 entityGuid가 아닌 것 — 저장 hook `SubstituteStruct`로 모은다), `actorCount`. 분류(2.4절)는 저장 단계(LP3)가 색인으로 한다.
- **클래스 마이그레이션**: 클래스는 `RuntimeTypeOps::migrate`(생성 코드가 `static Migrate`를 싣는다)로 옛 스키마 버전을 올린다([prefab](../Prefab/27-Pf7g0ClassMigrate.ko.md) 16.35절 PF7g0). graph 로드가 노드 타입의 것을 기본으로 찾으므로 `LevelBody`와 패키지 로더는 콜백을 넘기지 않는다. 본문 표 판정(`CheckWorldBodyTables`)은 Editor에서 낮은 버전 행의 타입에 등록 migrate가 있을 때만 통과시킨다. Cooked는 현재 버전만 받는다(다시 쿠킹). native 파생 노드(3.6절)는 등록이 가장 가까운 리플렉션 조상의 것을 물려준다. 등록 migrate가 없는 낮은 버전 노드는 `Unsupported`다(2.5절).
- 생성 키는 Stage가 쓰는 `ConstructionContext`에 둔다(3.5절). `ObjectGraphLoadOptions`에는 Validate 사전 판정과 편의 API `LoadObjectGraph`용으로만 둔다.
- 임시 Registry(쿠커·복제·새 레벨 팩토리)는 Name 값을 담으려면 `RegistryOptions::names` pool이 있어야 한다(없으면 CreateObjects `Unsupported`).
- 인코딩 오류: 외부 참조 `InvalidArgument`(2.3절), 한도 `CapacityExceeded`, 저장할 수 없는 타입(3.6절 밖 — 손 함수표 등) `Unsupported`와 그 타입 진단. 해석 오류: byte·표 불일치 `CorruptPackage`, 버전 축은 2.5절, 모르는 노드 타입 `NotFound`(2.5절).
- 결정성: 같은 nodes·같은 값이면 같은 byte다(쿠킹 결정성과 편집기 dirty 판정이 기댄다). 시험이 같은 World를 두 번 인코딩하고, 다른 프로세스·다른 타입 등록 순서에서도 byte를 비교한다.

## 3.2 편집기 저장·열기

**새 레벨**: `asset-new --type LevelAsset`의 팩토리는 정책 없는 임시 Registry에 빈 Level 하나와 그 `actors` 0번의 WorldSettings 하나를 만들어 인코딩한 본문을 둔다(WorldSettings 4.1절 — 클래스는 `NewLevelAsset`의 `worldSettingsType` 인자, 비면 `WorldSettings`. 그 아래 선언 subobject도 함께 — 노드는 Level·WorldSettings·그 subobject). 편집기 "새 레벨"도 같은 팩토리다(`EditorAssetSessionConfig::worldSettingsType`).

**LP3c 구현**(2026-12-04): Developer 모듈 `LevelAssetsEditor` — `RegisterLevelAssetHooks`(값 본문 표지 + 태그 `Level.Objects`·`Level.Actors`), `ClassifyWorldBodyReferences(LevelReferenceRules())`(2.4절 표 — 레벨 대상은 Hard가 되지 않음, 없는 대상 Missing 경고·Required면 MissingDependency), `NewLevelAsset`(정책 없는 임시 Registry의 빈 Level을 인코딩 → `Create`·`StageBulk`·`WriteSaveFields`). **LP3d 구현**(2026-12-04 — LP3w 1차 뒤): `LevelAssetsEditor/LevelEditing.h` `SaveLevel(allocator, set, lock, world, level, asset)`·`OpenLevel(allocator, set, world, asset)`.
  - 저장: Editor 인코딩 → 의존 분류(Hard·EditorOnly는 집합에서 연 객체 — 읽혀 있지 않으면 연다, Soft는 값, 색인에 없는 대상은 경고와 `missingReferences`) → `entityLevels`(`FindActorByEntityId` → `GetActorLevel` → `GetLevelAsset`, 상주하지 않으면 이전 행, 둘 다 없으면 경고와 `unresolvedEntityLevels` — LP6 채우기) → `StageBulk`·`WriteSaveFields`(값은 사본을 먼저 만들고 넣는다) → `Save`.
  - **LP3e 구현**(2026-12-04 — LP3w 나머지 be4741a57 뒤): 인코딩 앞에 1단계 `World::IsSettled`(거짓이면 Warning과 `Busy` — 저장은 World를 바꾸지 않는다, 편집기가 `Settle` 뒤 다시 부른다)와 2단계 `ValidateLevelForSave(EditorSave)`(위반이면 위반마다 Error 로그, 진단 = 첫 위반의 같은 이름 `AssetDiagnosticCode`(`LevelAssets/LevelDiagnostics.h` `LevelDiagnosticAssetCode`), detail = 위반 수, `InvalidArgument`)를 둔다. 거부한 저장은 패키지를 바꾸지 않는다(dirty 아님). 편입(`AdoptLevelBody` — 열기·로더 공용)은 Commit 전 prepare에서 `World::JoinLevelCluster`(건너뛴 노드 null 자리는 뺀다)를 불러 결과를 `LevelAdoptOptions::clustered`로 넘긴다(6.9절). 시험 `LevelEditing_SaveChecksSettleAndViolations`(파괴 대기 Busy → 정리 뒤 저장, CrossLevelReference·EditorOnlyRoot 거부와 dirty 아님).
  - 열기: 패키지 bulk 저장소에서 본문을 읽어 Editor 구성(미해결 이벤트 바인딩 보존, `skipUnknownTypes`)으로 해석하고 `LevelAdoptOptions{levelAsset}`로 편입한다. 새 스키마 읽기 전용·건너뛴 객체·`droppedEntries`·`failedActors` 가운데 하나라도 있으면 Warning과 함께 `EditorPackageSet::MarkReadOnly`(새 API — 저장 거부, 다시 열기로 풀린다)로 패키지를 읽기 전용으로 둔다(6.6절 LP-W9). 편집 World 모드의 나머지(LP3w)는 World 몫이다.

**PF2a**(2026-12-07 — Docs/Design/Prefab 11.2절): 본문 표·해석 단계·codec은 Runtime 모듈 `WorldBody`로, 의존 분류·대상 열기·참조 배열 바꾸기는 Developer 모듈 `WorldBodyEditor`(`ClassifyWorldBodyReferences`·`ClassifyWorldBodyDependencies`·`ReplaceReferenceArray`·`RestoreReferenceArray`)로 옮겼다. 다른 레벨을 Soft로 두는 규칙은 hook의 값 본문 표지가 아니라 `LevelReferenceRules()`(Soft로 둘 대표 타입 = `LevelAsset`)다 — 프리팹이 값 본문 표지를 등록해도 레벨이 쓰는 프리팹은 Hard로 남는다.

**저장**(`LevelAssetsEditor::SaveLevel(world, level, asset)`):

1. 안전 지점: Tick 밖이고 World에 대기 중인 파괴·미룬 편집 효과가 없어야 한다(엔진 런타임 4.6절 — 정리 전이면 파괴 대기 Actor가 함께 저장된다). 그 조회·정리 API는 World 몫이다(6장 — 지금 `FlushDestroys`는 private). 대기가 있으면 `Busy`이고, 편집기가 먼저 정리한 뒤 다시 부른다.
2. 레벨 저장 검증(6장이 부르는 규칙 — LevelScript LD5·LD6·LD17, Prefab D22, EditorOnly 부착 규칙, 진단 이름은 AS 4.6절). 실패하면 저장하지 않고 `InvalidArgument`와 진단이다.
3. 본문 노드: Level 하나에서 graph Include 발견(6.2절, 구성 Editor).
4. `EncodeLevelBody`(Editor).
5. 의존 표: `softUses`를 2.4절 순서대로 나눈다. Hard·EditorOnly 대상은 `EditorPackageSet`에서 handle을 만들고(읽혀 있지 않으면 읽는다), Soft 대상은 AssetIndex로 존재·대표 타입만 본다. `crossLevelEntities`로 `entityLevels`를 만든다(4.4절).
6. `LevelAsset`을 바꾼다 — 새 EditorPackageSet API(LP3):
   - `StageBulk(AssetId, Array<uint8>&& raw) → Result<BulkDataRef>`: 다음 저장에 쓸 bulk를 패키지 bulk 저장소에 더한다(rebuild hook sink의 `AddBulk`와 같은 저장소).
   - `WriteSaveFields(AssetId, 쓰기 함수)`: ReadOnly 필드를 이 단계가 직접 쓰고 패키지를 dirty로 표시한다. 편집 Transaction에 기록하지 않는다(저장 산출물이다 — 레벨 편집 undo는 World 쪽 Transaction이다).
   - LP3b 구현(2026-12-04): `StageBulk`는 열린 패키지 bulk 저장소의 `AddUnsaved`이고 dirty를 켜지 않는다. `WriteSaveFields(id, write, user)`의 write는 `(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle 대표 에셋, void*)`를 받아 값은 `ResolveForWrite`, 참조 필드는 Registry 참조 API로 쓰고, 성공하면 dirty다(실패면 dirty 아님).
   - `assetReferences`·`editorAssetReferences`는 이미 찾은 handle만 담으므로 미해결 import가 생기지 않는다. 저장 단계의 `dropUnresolved`(EditorPackageSet.h:349-350)가 지울 항목이 없다.
7. 패키지 저장(AS 5.5절). 태그 hook이 `Level.Objects`·`Level.Actors`를 낸다.

- 편집 World의 변경이 `LevelAsset` 패키지를 dirty로 만드는 일(편집 Transaction → 패키지 dirty)은 Strata 몫이다(ST9a).
- 저장은 편집 World 객체의 값을 바꾸지 않는다(본문은 사본이다).

**인스턴스로 열기**(`OpenLevelInstance(world, asset, {transform, instance})`, 개정 28): 도구가 레벨 안의 레벨 인스턴스를 펼쳐 읽기만 할 때 쓴다([Prefab 16.43.2절](../Prefab/35-Pf9cMeshBatch.ko.md) MB5). 아래 열기와 같은 단계를 밟되, 레벨 Transform과 인스턴스 Guid를 편입에 넘기고, 주 Level이 되지 않으며, WorldSettings를 수리하지 않고, 패키지를 읽기 전용이나 dirty로 바꾸지 않는다. 내용이 온전하지 않으면 결과와 Warning으로 알린다.

**주인 없이 열기**(`OpenLevelDetached(world, asset)`, 개정 36): 레벨의 내용을 이어받아 **다른 에셋에 저장**할 도구가 쓴다(HLOD 굽기가 앞 HLOD 레벨에서 바뀐 Actor만 갈아 끼워 새 에셋으로 저장한다, Hlod 3.6절). 인스턴스로 열기와 같되 Entity ID를 바꾸지 않고, 편입한 Level에 레벨 에셋과 조명 자료를 적지 않는다(`World::GetLevelAsset`이 빈 값). 저장은 패키지 없는 Level만 다른 에셋에 받으므로(아래 저장 1) 그대로 `SaveLevel`에 새 에셋을 준다. 원본 패키지는 고치지 않는다. 온전하지 않게 열린 것을 저장하면 내용을 잃으므로, 부르는 쪽이 결과의 `readOnly`를 보고 그만둔다.

**열기**(`LevelAssetsEditor::OpenLevel(world, asset)`):

1. `EditorPackageSet`으로 `LevelAsset` 패키지를 연다(Hard·EditorOnly 의존이 함께 읽힌다).
2. 패키지 bulk 저장소에서 본문 byte를 읽는다.
3. `BeginLevelBody`(Editor) → `ValidateWorldBody` → `CommitLevelBody`(World가 준 생성 허가의 문맥 — 3.5절).
4. `World::AdoptLevel(root, LevelAdoptOptions{levelAsset, clustered, keepAlive})`(편집 World 모드 — 게임 hook 없음, Prefab D18, 6.6절). 인스턴스 Guid는 없다(단독 편입). World의 Level 레코드가 레벨 패키지 AssetId를 기억한다(4.4절 — `GetLevelAsset`). `failedActors`·`droppedEntries`가 0이 아니면 조용히 잃지 않는다(6.6절): 편집기 열기는 Warning과 함께 패키지를 읽기 전용으로 둔다(`MarkReadOnly` — 저장 거부, 다시 열기로 풀린다). 이미 편입한 Level을 되돌리는 실패보다 내용을 보여 주되 저장을 막는 쪽을 골랐다(LP3d).
5. 버전 축이 읽기 전용을 고르면(2.5절) 열기는 되고 저장은 `NewerVersion`으로 거부한다. 편집기가 읽기 전용 표시를 한다(Strata).

## 3.3 런타임 로드 — `LevelLoader`

게임은 쿠킹 패키지만 읽는다. `LevelLoader`는 `LevelAssets` 모듈에 있고 EngineAssets Subsystem의 `AssetManager`를 쓴다.

```cpp
struct LevelLoadOptions {
    Guid levelInstanceGuid{};          // 비면 단독 편입(WE-D15)
    LoadPriority priority = LoadPriority::Normal;
    bool main = false;                 // 주 Level로 편입(WorldSettings 2.4절 — 맵 열기, WT2)
};

// level을 읽어 world에 편입한다. callback은 Game lane에서 정확히 한 번 온다.
Result<LevelLoadTicket> LevelLoader::RequestLevel(World& world, const SoftObjectRef<LevelAsset>& level,
                                                  const LevelLoadOptions&,
                                                  Function<void(Result<LoadedLevel>)>&& callback) noexcept;
```

1. **에셋**: `AssetManager::RequestAsset`으로 `LevelAsset`을 요청한다. Hard 의존(`assetReferences`)이 먼저 상주한다(AS 11절). 결과는 lease다.
2. **본문 읽기**(3.4절): sidecar면 `OpenStreamedBulk`로 임시 버퍼에 한 번 읽는다. 패키지 안 bulk면 Game 스레드에서 `Package::BulkBytes`의 span을 얻는다(Package 객체 접근은 Game 전용 — `Package.h:67`). span의 byte는 lease를 쥔 동안 바뀌지 않으므로 4단계 worker가 읽어도 된다(로더가 lease를 Validate 끝까지 쥔다).
3. **해석 시작**(Game lane): `BeginLevelBody`(Cooked) — 표 대조, `bodyTypes` 불일치면 `UnsupportedVersion`(다시 쿠킹).
4. **검증**(worker lane): `ValidateWorldBody`. 처음 보는 PropertyBag 배치를 만나면 다시 검증한다.
   - 까닭: 묶음 배치는 TypeRegistry를 만든 스레드만 등록할 수 있다. worker 검증은 등록되지 않은 배치에서 `WrongThread`로 멈춘다. 처음에는 이것이 레벨 요청 전체의 실패였다(2027-01-02에 고침).
   - 순서: worker가 `CollectGraphPropertyBags`로 본문의 배치 서술을 한 번에 모은다 → Game 스레드가 모두 등록해 lease를 쥔다 → worker가 처음부터 다시 검증한다. 모든 배치가 이미 등록된 레벨과 묶음이 없는 레벨에는 비용이 없다.
   - 등록할 수 없는 배치(가리키는 형식이 없음)가 남아 다시 멈추면 Game 스레드에서 검증한다. 그래서 오류와 모르는 타입 규칙이 동기 로드와 같다. 검증은 많아야 세 번이다.
   - lease는 준비가 끝나거나 요청이 취소·실패·종료로 사라질 때 놓는다. 그 뒤에는 편입한 객체의 묶음이 배치를 쥔다.
   - 시험: `LevelPropertyBagLoad_*`(주 레벨과 셀, 취소, World 종료, 없는 형식), `PropertyBagGraph_CollectsLayoutsForOffThreadValidate`.
5. **생성·편입**(Game lane, 한 번에): World에서 생성 허가를 받아(3.5절 — 허가는 이 단계 안에서만 쥔다) `CommitLevelBody`(prepare = 클러스터 가입) → 6장 cooked 검증(LD5·WorldSettings) → (편집 열기면 WorldSettings 수리 — `LevelBodyAdoptChecks::repairWorldSettings`, WorldSettings 4.3절) → 허가 놓기 → 편입 전 콜백 → `World::AdoptLevel(root, LevelAdoptOptions{levelInstanceGuid, levelAsset, clustered, keepAlive, main})`. 버퍼를 놓는다. 앞 절반(허가부터 콜백까지)은 `PrepareLevelBody`, 뒤 절반은 `AdoptPreparedLevel`이고 `AdoptLevelBody`는 둘을 잇달아 부른다(WorldSettings 4.4절 — WT2).
6. **결과** `LoadedLevel`: Level handle을 쥔다(move-only). `LevelAsset` lease는 `LevelKeepAlive` 파생에 넣어 편입 옵션으로 Level 레코드에 단다 — World가 소속 Actor를 모두 정리한 뒤 소멸시킨다(6.8절, 회수 통지 없음). `UnloadLevel(LoadedLevel&&)`은 `World::DestroyLevel`만 부른다. 로더는 World Subsystem이라 World 종료 때 남은 티켓을 끝낸다(6.7절).

- **LP5a 구현**(2026-12-04): 5단계의 핵심 `AdoptLevelBody(allocator, world, stage, levelInstanceGuid)`(`LevelAssets/LevelAdopt.h`) — 생성 허가(`BeginExternalCreation`·`CreateContext`)로 `CommitLevelBody`를 하고 허가를 놓은 뒤 `World::AdoptLevel`. LP3w의 편입 옵션(`LevelAdoptOptions` — 레벨 AssetId·클러스터·keepAlive)과 cooked LD5 재검사가 생기면 이 함수가 그것을 넘긴다. 에셋 요청·본문 읽기·Subsystem(`LevelLoaderSubsystem`)은 LP4 쿠킹 뒤 LP5b다.
- **LP5b 구현 결정**(2026-12-04 — 위 의사 코드의 실제 모양):
  - `LevelLoader`는 `LevelAssets` 모듈의 World Subsystem이다(`LevelLoader::Type()` — `ComponentAssetLoader`와 같은 꼴). 초기화 때 엔진 Subsystem `EngineAssetsSubsystem`이 있으면 그 `AssetManager`에 묶고, 없으면 호스트가 `BindManager`로 묶는다(도구·시험). 진행은 tickable Subsystem의 `OnTick`(LateUpdate 시작 — 에셋 Pump는 프레임 시작)이 한다. 한 틱에 끝난 단계는 다음 단계로 이어 간다. 다만 편입(`PrepareLevelBody`·`AdoptPreparedLevel`)은 World Tick 안이면 엔진 단계 `LevelStreaming`(엔진 런타임 15.4절 ERD169 — PreRender 끝, UE `UpdateLevelStreaming` 자리)에서 한다: `OnTick`에서 검증까지 끝난 요청은 편입 대기로 남고, `Initialize`가 등록한 그 자리 콜백이 `Advance`로 편입한다(callback도 거기서 온다). Tick 밖의 `Advance`(틱 없는 도구·시험)는 지금처럼 바로 편입한다. 미룬 요청 수는 `LevelLoaderStats::deferredAdoptions`(요청마다 한 번)에 센다. `OnTick`에서 실패한 요청의 callback도 그 자리에서 온다(`deferredFailures` — WorldStreaming 4.3.1절). 미룬 동안의 티켓 해제는 취소(callback 없음)이고, 자리가 비어 편입하지 못한 채 World가 끝나면 `ShuttingDown` callback 한 번이다. 개정 24(2026-12-19): 전에는 `OnTick`에서 바로 편입해 World Tick 안이면 늘 `Busy`였다(Prefab PF9b 시험에서 발견).
  - `RequestLevel(const SoftObjectRef<LevelAsset>&, const LevelLoadOptions&, LevelLoadCallback&&) → Result<LevelLoadTicket>`(World는 Subsystem의 World). 객체 경로가 있는 값은 `InvalidArgument`(레벨은 대표 에셋), 묶인 manager 없음 `Unsupported`, World 종료 뒤 `ShuttingDown`.
  - callback은 Game에서 정확히 한 번이다(성공 `LoadedLevel`, 실패 그 단계의 오류). 다만 결과 전에 티켓을 놓으면 취소이고 callback은 오지 않는다(`ComponentAssetLoader::Release`와 같다 — 취소한 쪽은 결과를 기다리지 않는다).
  - 단계: 에셋(`RequestAsset` + `OnReady`) → 본문 읽기(`OpenStreamedBulk` 한 번 Read — worker callback은 완료 표지만 세우고 Game `OnTick`이 본다. 패키지 안 본문이면 `OpenStreamedBulk`가 `Unsupported`라 `Package::BulkBytes` span — lease가 쥔다) → 해석 시작(`DecodeWorldBodyBytes` + `BeginLevelBody(Cooked)` — world.Objects()) → 검증(`World::GcScheduler()`가 있으면 그 worker에 `ValidateWorldBody`를 제출, 없으면 `OnTick` 안에서 — 호스트 구성이지 실패 대체가 아니다) → 편입(`AdoptLevelBody`).
  - `LoadedLevel`(move-only)은 Level handle과 수만 쥔다. lease는 `LevelKeepAlive` 파생에 담아 `LevelAdoptOptions{levelInstanceGuid, levelAsset, keepAlive}`로 World Level 레코드에 맡긴다(6.8절 — 소속 Actor가 모두 정리되고 레코드를 지운 뒤 놓인다, 편입이 실패하면 옵션에 남아 로더가 놓는다). `UnloadLevel(LoadedLevel&&)`은 `World::DestroyLevel`만 부른다(LP3w 1차 뒤, 2026-12-04).
  - 취소 창: 에셋 대기(LoadTicket을 놓는다 — 요청 회수), 본문 읽기(`BulkReadHandle::Cancel` — callback이 돌아온 뒤 버퍼를 놓는다), 검증(worker가 끝난 뒤 Stage를 놓는다). 항목은 걸린 비동기 일이 끝나야 지운다.
  - 종료(`Deinitialize`): 취소되지 않은 항목은 `ShuttingDown` callback을 받고, 걸린 읽기는 취소한 뒤 callback 완료를, 걸린 검증은 worker 완료를 기다린다(그 뒤 버퍼·Stage를 놓는다).
  - 리뷰 반영(LP5d, 2026-12-04): worker 쪽이 마지막으로 건드리는 것은 atomic 하나다 — 읽기 callback은 결과 → event 알림 → `done`(Release) 순서이고 Game은 `done`만 보며(그 뒤 요청을 지워도 된다), 종료는 event로 잠든 뒤 `done`까지 기다린다. 검증은 완료 표지 없이 task 끝 상태로 판정한다(Failed면 그 오류, body 없이 Cancelled면 `Cancelled` 실패 — 스케줄러 취소에도 callback이 정확히 한 번 온다). Subsystem allocator(World allocator)는 worker 검증이 함께 쓰므로 동시 사용을 지원해야 한다.
  - 측정(LP5c, 2026-12-04): 동기 단계는 CPU 구간 `LevelLoad.Begin`(풀기·해석 시작)·`LevelLoad.Validate`(worker 또는 inline)·`LevelLoad.Adopt`, 프레임을 걸치는 대기는 끝날 때 표지 — `LevelLoad <serial> asset resident <us>`(요청부터 상주까지, Hard 의존 포함), `body read <bytes> <us>`, `adopted <actors> total <us>`.
  - 동기 준비(WT2, 2026-12-16 — WorldSettings 4.4절 1): `LevelLoader::PrepareLevelNow(levelRef, LevelLoadOptions) → Result<PreparedLevel>`는 같은 단계 함수를 호출 스레드에서 끝까지 돌린다 — `AssetManager::LoadBlocking` → 본문·navigation·componentData 행 읽기를 건 뒤 완료 표지(`ReadMark`)를 기다림 → 해석 시작 → 검증(inline — worker에 내지 않는다) → 5단계 앞 절반(`PrepareLevelBody` — 쿠킹 검사·componentData 적용). 편입은 호출자가 `AdoptPreparedLevel`로 한다(맵 열기가 편입 전에 주 Level을 예약하고 Director를 만든다 — UE `LoadMap`이 맵 패키지를 동기로 읽는 것과 같다). 요청은 로더 목록 밖에서 그 호출 안에만 살아 `Advance`·취소·종료가 보지 않는다. 그래서 어느 단계에서 실패해 돌아가든 반환 전에 걸린 읽기(본문·navigation·행)를 취소하고 완료 callback까지 기다린다(종료 `Deinitialize`와 같은 정리 — 끝나지 않은 읽기 손잡이·표지를 요청과 함께 놓지 않는다). lease는 `PreparedLevel`의 keepAlive가, navigation byte는 그 byte를 쥔 buffer를 `PreparedLevel`로 옮겨 쥔다(패키지 안 bulk면 lease가 쥔다). 비동기 `RequestLevel`의 5단계도 같은 준비 함수 뒤 `AdoptPreparedLevel`이다. 실패는 그 단계의 오류를 돌려주고 Error 로그를 남긴다(`LoadBlocking`의 프레임 실행 중 `WrongContext` 포함). 통계 `requests`·`loaded`는 두 경로를 함께 세고(동기의 `loaded`는 준비 성공), 배치·고아 수는 편입한 쪽(`LevelAdoption`)이 준다. `LevelLoadOptions::main`은 두 경로 모두 `LevelAdoptOptions::main`으로 간다. 측정 구간은 `LevelLoad.PrepareNow`와 표지 `prepared total <us>`다.
  - 편입 없는 준비와 스트리밍 셀(WS4, 2026-12-22 — [월드 스트리밍](../WorldStreaming/04-Runtime.ko.md) 4.3절): `RequestPreparedLevel`은 `RequestLevel`에서 편입만 뺀 비동기 요청이다. 두 함수는 같은 상태 기계를 쓰고, 검증이 끝난 요청을 준비하는 길도 하나다(`RequestLevel`은 준비 결과를 그 자리에서 편입한다). `LevelLoadOptions::streamingCell`을 주면 주 본문 대신 셀 본문을 읽으며, 본문을 읽기 전에 셀 `assets`를 모두 상주시킨다(단계 `WaitingCellAssets`). `FinishRequest`(그 자리에서 끝내기)·`SetPriority`·`SetPrepareBudget`·`SetStreamingDriver`도 거기에 적는다.
- **레벨 조명 자료**(개정 20, Ignis 14.6.7절 IG1b): 단독 편입(`levelInstanceGuid` 빈 값)이면 `LevelAsset` 상주 뒤(본문 읽기를 걸 때) `lightingData`를 `LevelLightingData` 형으로 요청하고, 검증이 끝난 뒤 편입 전에 그 준비를 기다린다(동기 `PrepareLevelNow`는 `LoadBlocking`). 성공하면 lease를 `LevelKeepAlive`에 함께 넣고 `LevelAdoptOptions::lightingData`에 id를 둔다. 요청·로드·형 대조가 실패하면 Warning("Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level is drawn unbuilt") 뒤 id를 비워 자료 없이 편입한다(레벨 적재는 실패하지 않는다). Level 인스턴스 편입은 요청하지 않고 비운다. 취소·실패는 조명 요청도 거둔다. 편집 열기(3.2절)는 id만 넘기고(로드는 조명 등록부), Tryout 편입은 편집 World의 `GetLevelLightingData`를 넘긴다. 편집 저장·사본 저장은 `lightingData`를 쓰지 않아 이전 값이 그대로 나간다. 쿠킹한 스트리밍 레벨은 `lightingData` 대신 `lightingPart`를 읽어 `LevelAdoptOptions::lightingPayload`로 넘긴다(Ignis 14.17.6절). `LevelLoader::SetLoadLighting(false)`이면 둘 다 읽지 않고 비운다.
- 같은 `LevelAsset`을 인스턴스 Guid를 달리해 여러 번 읽으면 lease를 나눠 쥔다(`DuplicateLease`). 본문은 편입마다 다시 읽는다(sidecar는 상주하지 않으므로).
- **레벨 Transform**: 1차는 없다(본문 좌표 그대로 편입). UE `AddToWorld`의 LevelTransform(`World.cpp:3666`)은 레벨 인스턴스·스트리밍과 함께 6장·CR22에서 정한다.
- **취소**: 티켓을 놓으면 실제로 기다리는 창에서 멈춘다 — 에셋 대기(요청을 거둔다), 본문 읽기(`BulkReadHandle` 취소), worker 검증(끝난 뒤 결과를 버리고 Stage를 놓는다). 5단계는 한 Game lane 작업이라 중간 취소가 없다. 편입 뒤에는 취소가 없다(결과로 온다).
- **종료**: World 파괴·엔진 종료 때 남은 티켓은 `ShuttingDown`으로 callback이 온다. 남은 생성 허가는 6장 규칙을 따른다.
- **실패**: 각 단계의 오류를 그대로 callback에 준다(진단 코드는 AS 4.6·19절). `AdoptLevel`의 Actor 하나 실패는 오류가 아니다(`failedActors` — 29.2절).
- **측정**(LP5): 단계마다(에셋 상주, 본문 읽기, 해석 시작, 검증, 생성·적용·편입) 시간과 byte를 Trace 구간으로 남긴다. 큰 레벨의 Game 스레드 구간이 길면 시간 분할을 스트리밍(CR22)과 함께 정한다(1.4절).

## 3.4 본문 bulk의 배치

| 패키지 | 배치 | 로드 |
|---|---|---|
| 에디터 | 패키지 안 bulk, Zstd | 패키지 bulk 저장소(`FilePackageBulkStore`)가 읽기 때 푼다 |
| 쿠킹(클라이언트 프로필 — sidecar 생성) | sidecar(항목 codec None — AS 20절). 프로필 `bulkCodec`이 Zstd면 본문 자체가 Zstd frame(`bodyCodec` — 2.6절) | `OpenStreamedBulk`로 한 번 읽어 `DecodeWorldBodyBytes`로 풀고 버린다. 상주하지 않는다 |
| 쿠킹(서버 프로필 — sidecar 없음, AS 20절) | 패키지 안 bulk | `Package::BulkBytes`. `LevelAsset`이 상주하는 동안 본문 byte도 상주한다(전용 서버의 메모리 비용 — LP5에서 재서 문제면 서버 프로필에 본문 전용 sidecar를 연다). 본문 byte(최대 1 GiB)가 로더의 bulk raw byte 예산(AS 11절)을 지나야 하므로 서버 설정의 예산이 가장 큰 레벨 본문보다 커야 한다(넘으면 로드가 예산 오류 — 쿠커가 프로필 예산보다 큰 본문을 경고) |

## 3.5 World registry의 WorldOnly 생성 정책 — `worldOnlyCreationKey`

엔진 런타임 4.6절 "World registry의 외부 생성 거부(정책 자리)"를 채운다(LP-D6).

- **ObjectRuntime**: `RegistryPolicy`에 `const void* worldOnlyCreationKey = nullptr`를 더한다. null이 아니면 그 Registry에서 WorldOnly 타입(상속 플래그)을 만드는 모든 길이 같은 키를 함께 받아야 한다. 키가 없거나 다르면 `Unsupported`다(생성 오류 순서 6 — `rejectWorldOnly`와 같은 자리). WorldOnly가 아닌 타입은 키와 무관하다. `rejectWorldOnly`와 함께 켜면 생성 트랜잭션 시작(`BeginConstruction`)이 `InvalidArgument`다(Registry 생성자는 실패를 돌려주지 않는다 — `maxSlots` 0과 같은 자리).
  - 키를 받는 칸: `ConstructionContext(registry, access, key)`(Stage 2a·편의 복원이 이 트랜잭션을 쓴다), `NewObject`의 새 오버로드(마지막 인자), 편의 복원 `ObjectGraphLoadOptions::worldOnlyCreationKey`. graph 1단계(Validate)는 키를 판정하지 않는다 — 키는 파일이 아니라 호출 문맥의 속성이라 2a 사전 확인이 모든 노드를 트랜잭션 키로 본다(틀리면 `Unsupported`, 아무것도 만들지 않고 트랜잭션을 고정하지 않는다). 키는 비교만 하고 역참조하지 않는다. LP1에서 구현했다(2026-12-04).
- **World**: World registry를 키와 함께 만든다. World 내부 API(Spawn·AddComponent·CreateLevel)는 그 키를 쓴다. 바깥 로더와 World 밖 모듈(프리팹 spawn 포함)은 World가 발급하는 **생성 허가**가 만든 문맥을 쓴다 — `World::BeginExternalCreation() → WorldCreationPermit`(move-only, 6.7절). 허가가 살아 있는 동안 만든 WorldOnly 객체는 편입하거나 버려야 한다(장부 밖 객체 — 4.6절). 허가의 모양(발급 조건·남은 허가가 있는 채 종료할 때의 처리)과, 지금 World API 밖에서 World 타입을 만드는 내부 경로(Tryout 복제, ST4c 구조 복원, 붙여넣기·`ReissueEntityGuids`, 프리팹 spawn) 목록은 6장에서 World가 확정한다.
- 결과: 시험·도구가 World registry에 직접 `NewObject`로 Actor를 만들던 길은 허가를 받도록 바뀐다(장부 밖 규칙의 시험 — 4.6절 — 은 허가로 만든다).

## 3.6 native 파생 저장

`ROCKS_NATIVE_TYPE` 클래스(예: `Pawn` 파생 `Runner`, `NativeClass.h` 사용 예)는 "영속 상태를 더하지 않는 런타임 전용 파생"이다(`NativeClass.h:6-10`). 그래서 그 영속 배치는 리플렉션 조상 R의 배치와 같다. 이 계약을 그대로 저장 규칙으로 쓴다(LP-D7).

- `RegisterNativeClass<T>`는 리플렉션 조상 R이 있고 R이 `completeFieldLayout`이면 함수표에 새 칸 `ancestorFieldLayout = true`를 둔다. `completeFieldLayout`은 계속 false다(패키지 정책 Registry는 여전히 이 타입을 만들지 않는다 — 관찰자 계수가 기대는 선언이 아니다). 리플렉션 조상이 없는 native 클래스는 둘 다 false다.
- graph v2 저장·복원은 `completeFieldLayout || ancestorFieldLayout`인 노드 타입을 받는다(`GraphValues.cpp:40` `ValidateLayout`). 노드 Record의 schema는 노드 타입(T의 TypeId)이고 필드는 R의 필드다(등록이 이미 같은 ID로 담는다).
- **스키마 버전**: 지금 `RegisterNativeClass`는 `schema.version`을 두지 않아 기본값 1이다(`NativeClass.h:277-317`). LP1이 `schema.version = R의 version`으로 복사하게 바꾼다 — R 버전을 올리면 T 노드도 낮은 버전이 되어 R 노드와 같은 판정(지금은 `Unsupported`, 클래스 마이그레이션이 생기면 R의 것으로 마이그레이션 — 3.1절)을 받는다. 복사하지 않으면 T 노드는 R이 바뀌어도 버전 1로 남아 옛 배치를 조용히 새 배치로 읽는다. 시험이 R 버전을 올려 T 노드가 R 노드와 같은 판정을 받는지 본다.
- 클래스 기본값: native 타입은 기본값 레코드가 없다(`ClassDefaultsReason::IncompleteLayout` — `IsClassWithoutDefaults`). 노드 Record는 전체 값이다. native 생성자가 R 필드의 초기값을 바꿔도 저장 값이 그대로 돌아온다.
- 복원: T의 생성 함수로 만들고 R의 thunk로 필드를 적용한다. T가 더한 C++ 멤버(손 Trace가 방문하는 강한 간선 포함)는 저장하지 않고 생성자 값이다.
- GC 클러스터 가입은 `completeFieldLayout`을 요구한다(`ObjectRegistryClusters.cpp:792`). native Actor는 레벨 GC 클러스터에 들어가지 못한다(6장 GC 행).
- 에셋 Registry에는 여전히 만들 수 없다(패키지 정책 4단계).
- 시험(LP1): native Actor·Component 파생이 든 Level 저장 → 다시 읽기 → 편입에서 타입·R 필드 값·부착이 같고, 생성자가 바꾼 R 필드 값도 저장 값으로 돌아온다. R 버전을 올리면 T 노드가 R 노드와 같은 판정. 리플렉션 조상 없는 native 타입 노드와 손 함수표 타입은 여전히 `Unsupported`.

## 3.7 Sparks 클래스 Actor

본문 코드가 쓰는 에셋(함수의 `Asset(...)` 리터럴)은 레벨에 저장하지 않는다. 쿠킹이 배치한 객체의 클래스에서 모아 레벨 패키지의 하드 의존에 더한다([Sparks 출시](../SparksRelease.ko.md) 4.1절).

LevelScript 파생과 게임 스크립트 Actor는 Sparks 클래스다(LevelScript 253행). Sparks 클래스는 에셋이 아니다. 프로그램(`Program.sparkprogram.json`과 모듈 `.sparkc` — ScriptRuntime 33장 e-D4)을 session이 적재할 때 TypeRegistry에 등록된다(개정 12 — 처음 설계의 "스크립트 에셋 Hard 참조"는 스크립트 에셋 형이 없어 거둔다. Sparks 세션과 맞춤).

- **의존 없음**: 레벨 저장은 Sparks 클래스 때문에 의존을 더하지 않는다. 등록은 레벨을 열기 전에 session이 끝낸다 — 게임은 ScriptGame 초기화(e-D6), 편집기는 셸 session(32장 f3-D2 — 목록이 없어도 빈 프로그램으로 선다).
- **등록이 없을 때**: 본문의 Sparks 클래스가 프로그램에 없으면(원천을 지움·목록 없음) 모르는 노드 타입이다 — LP9(2.5절): 게임 로더는 건너뛰고 Warning, 편집기 열기는 건너뛰고 읽기 전용(저장이 그 Actor를 조용히 지우지 않게 — 32장 f3-D7 정정·f3-D11과 같다).
- **쿠킹 등록**: 쿠킹 프로세스의 TypeRegistry에도 프로그램의 클래스가 등록되어 있어야 한다. commandlet이 그 TypeRegistry에 `ScriptTypeShare`를 만들고 프로젝트 프로그램을 `ScriptProgramHost`로 읽어 등록한다(편집 World와 같은 "등록만, 실행 없음" — f3-D3, Sparks 몫). 프로그램 읽기·링크가 실패하면 Sparks 클래스가 든 레벨만 쿠킹 실패(Error)이고 나머지는 계속한다. 등록되지 않은 Sparks 클래스 노드는 모르는 노드 타입이라 그 레벨 쿠킹 실패다(조용히 빼지 않는다 — 쿠킹 패키지에서 Actor가 사라지면 게임이 다르게 돈다). 등록한 session은 쿠킹이 끝날 때까지 산다(기본값 비교 읽기가 그 runtime의 캡처를 쓴다 — g2-D3).
- **지금 구조(개정 27 — ScriptRuntime [54장](../ScriptRuntime/54-EI11.ko.md))**: 묶는 interface는 `TemporaryRegistryBinder`(ObjectRuntime)이고 hook 표가 아니라 `TypeRegistry`에 하나 건다. 그래서 아래에 적은 `LevelScriptRegistryBinder`·hook 표 확장·`FindLevelScriptRegistryBinder`·`ScriptWorldRegistryBinder`와 Tryout 복사 함수의 binder 인자는 없어졌다. 임시 Registry를 만드는 쪽은 자기 TypeRegistry에 걸린 것으로 묶는다(`WorldBodyRegistryBinding`). 키 공급 `LevelScriptClassKeySource`는 레벨과 prefab이 함께 쓰는 `ScriptClassCookSource`(WorldBodyEditor)가 되었다. 묶는 차례와 실패 규칙은 아래와 같다.
- **임시 Registry**(쿠커·복제·새 레벨 팩토리): 본문을 임시 Registry에 실제로 만든다(`BeginLevelBody` → `CommitLevelBody`). Sparks 클래스 객체를 만들려면 그 Registry에 runtime이 묶여 있어야 한다(g2-D3 — 없으면 `WrongContext`, Registry 하나에 runtime 하나). 그래서 레벨 쪽에 interface `LevelScriptRegistryBinder`(`Bind(ObjectRegistry&)`·`Release(ObjectRegistry&)`)를 두고 Sparks 쪽이 구현해 건다(LevelAssets는 ScriptRuntime에 의존하지 않는다). 임시 Registry를 만든 직후·본문 해석 전에 Bind, 닫기 전에 Release(실패 경로 포함)이고, Bind·Release는 session 소유 스레드에서 부른다(쿠킹 실행기·편집기 게임 스레드). Release 전에 다음 Bind가 오면 `InvalidArgument`다. 구현은 Sparks 몫이다: 쿠커는 session runtime 하나를 레벨마다 옮기고(ReleaseWorld → BindRegistry), 편집기의 복제·팩토리는 셸 runtime이 편집 World에 묶여 있어 임시 Registry마다 같은 ScriptTypeShare에 합류한 짧은 runtime을 만들어 Release에서 놓는다(g2-D4 — 재등록 없음). binder가 없으면 Sparks 클래스 노드는 그 오류로 실패한다(조용히 빼지 않는다).
- **쿠킹 무효화**: 의존이 없으므로 프로그램이 바뀌어도 레벨 cookKey가 그대로면 낡은 쿠킹(필드 배치·기본값)이 남는다. 그래서 interface `LevelScriptClassKeySource`(`Result<bool> WriteClassKey(NuggetKeyWriter&, TypeId)` — Sparks 클래스면 그 클래스를 정의한 모듈과 그 모듈이 import로 닿는 모든 모듈(닫힘 — 기반 사슬과 다른 모듈의 Sparks struct 필드 형이 든다)의 `(경로, contentHash)`를 경로 순으로 쓰고 true, 아니면 false — ScriptTypeShare 모듈 항목의 값)를 두고, `LevelCookProcessor::WriteDerivedKey`가 색인 태그의 본문 형(`Level.BodyType`)마다 부른다. 프로그램 전체 해시는 쓰지 않는다(관계없는 원천을 고쳐도 모든 레벨이 다시 쿠킹된다). 공개 API는 Sparks가 만든다.
- 순서: 레벨 쪽 interface·연결은 LP8a(Sparks 구현 없이 — 시험 구현으로 시험)에서 먼저 하고, Sparks가 EI6f3b 상세와 함께 쿠킹 등록·binder·키 공급 구현을 정한 뒤(EI6f3b 바로 뒤) LP8b가 실제 Sparks 클래스로 끝단 시험을 한다.
- **세부(LP8a)**:
  - 헤더 `LevelAssetsEditor/LevelScriptHooks.h`: `LevelScriptRegistryBinder`(`Result<void> Bind(ObjectRegistry&) const`·`void Release(ObjectRegistry&) const` — 상태는 구현이 쥔다), `LevelScriptClassKeySource`(`Result<bool> WriteClassKey(NuggetKeyWriter&, TypeId) const`).
  - binder는 `LevelAsset` 형의 hook 표 확장으로 건다(`AssetTypeHookTable::Register(GeneratedType<LevelAsset>::Id(), {extension, LevelScriptRegistryBinderExtension})`). 쿠커(`CookContext::hooks`)·데이터 버리기 검사(`EditorPackageSet::Hooks()`)·복제 hook(`AssetTypeHookContext::table`)이 같은 표에서 찾는다(`FindLevelScriptRegistryBinder` — 표가 null이거나 확장이 없으면 null). Tryout 복사(`EncodeLevelForTryout`·`AdoptTryoutLevel`)는 hook 표를 받지 않으므로 LP8b에서 Strata 호출자와 함께 binder 인자를 더한다(그때까지 binder 없음).
  - LP8b Tryout 복사(개정 14 — Sparks와 맞춤, ScriptRuntime 32.124절 lp8-D3): 두 함수에 `const LevelScriptRegistryBinder* binder` 인자를 더한다(null이면 묶지 않음). 편집 쪽(`EncodeLevelForTryout`의 native 노드 확인 다시 쓰기)은 `ShellTryout`이 편집기 hook 표에서 찾은 binder(`FindLevelScriptRegistryBinder`)를 넘긴다. Tryout 쪽(`AdoptTryoutLevel`의 편입 다시 쓰기)의 임시 Registry는 Tryout Engine의 TypeRegistry를 쓰므로 그 Engine의 Sparks session이 묶어야 한다(g2-D2·f3-D8). 그 session은 Engine 초기화 뒤에 생기므로 셸이 넘기지 않고 `TryoutSession::PopulateTryoutWorld(World&)`가 Sparks 공개 찾기 함수(안: `FindScriptRegistryBinder(World&)` — ScriptGame 공개 헤더, session이 없으면 null)로 찾아 넘긴다. 이름·위치는 Sparks EI6f3b 상세에서 정한다.
  - LP8b 나눔(개정 16 — ScriptRuntime 32.128절 EI6f3b 상세를 따름): Tryout 쪽 binder는 찾기 함수가 아니라 값 객체 `ScriptWorldRegistryBinder`(Developer 모듈 `ScriptLevelHooks`, 생성자 `(Allocator&, World&)`, `Get()` — session이 없으면 null)다(binder 상태를 쥘 곳이 필요하다). 편집기 hook 표의 binder도 같은 클래스를 셸 session으로 만든 것이다(EI6f3b2).
    - **LP8b1**(지금 — 레벨 쪽만): 시그니처 `EncodeLevelForTryout(Allocator&, World& edit, ObjectHandle level, const LevelScriptRegistryBinder* binder, TryoutLevelBody& out)`·`AdoptTryoutLevel(Allocator&, World& tryout, const TryoutLevelBody& body, const LevelScriptRegistryBinder* binder, AssetDiagnosticCode* diagnostic)`(기본 인자 없음). binder는 그 함수가 만드는 임시 Registry에만 쓴다 — Encode는 native 노드 후보가 있을 때의 확인 다시 쓰기(후보가 없으면 임시 Registry가 없어 부르지 않는다), Adopt는 편집 본문 → Cooked 본문 다시 쓰기다. Adopt의 Tryout World 본문 읽기는 그 World Registry라 binder 몫이 아니다(그 World의 session이 이미 묶었다). Bind·Release 계약·실패 처리는 LP8a와 같다(Bind 실패는 그 함수 실패·진단 code None·Release 없음 — Encode면 본문이 빈다, Adopt면 Tryout World에 Level이 남지 않는다).
    - Tryout 편입 나눔(개정 17 — RocksStrata 40.20절 TRP1a): `AdoptTryoutLevel`은 `PrepareTryoutLevel(Allocator&, World& tryout, const TryoutLevelBody&, const LevelScriptRegistryBinder* binder, TryoutLevelAdoption& report, AssetDiagnosticCode*)` → `AdoptPreparedTryoutLevel(World&, PreparedLevel&&, TryoutLevelAdoption&)`와 같다. binder는 Prepare가 받는다(편집 본문 → Cooked 본문 다시 쓰기의 임시 Registry에 Bind·Release 한 번씩 — 계약·실패 처리는 위와 같고, Bind 실패면 Prepare 실패·진단 None·Level 없음). AdoptPrepared는 다시 쓰기를 하지 않으므로 binder가 없다. LP8b2 끝단 시험은 나뉜 API를 기준으로 쓴다.
    - 호출자: `ShellTryout`은 셸 에셋 세션의 hook 표(`ShellLevels::Hooks()` — 패키지 집합 설정의 표)에서 `FindLevelScriptRegistryBinder`로 찾아 넘긴다(binder를 걸기 전에는 null — 지금과 같다). `TryoutSession::PopulateTryoutWorld`는 null을 넘기고 EI6f3b2(Sparks)가 `ScriptWorldRegistryBinder`로 바꾼다. 시험 호출자(EditorBackend Tryout 시험 지원·TerrainTools Tryout 복사 시험·LevelAssetsEditor Tryout 복사 시험)는 null이다.
    - 시험(LP8b1, `TryoutLevelCopyTests.cpp` `TryoutLevelCopy_BindsScriptRegistries` — 시험 binder는 LP8a 시험과 한 파일 `RecordingLevelScriptBinder.h`로 옮겨 함께 쓴다): native 노드가 있는 레벨 Encode는 Bind·Release 한 번(편집 World Registry가 아닌 임시 Registry, Bind·Release 때 객체 0, 같은 Registry), native 노드가 없는 레벨 Encode는 부르지 않음, Adopt는 Bind·Release 한 번(Tryout World Registry가 아님)·편입 성공. Bind 실패: Encode는 그 오류·본문 빔·Release 없음, Adopt는 그 오류·진단 None·Level·Actor 없음·Release 없음. 오류를 지우면 다음 호출이 묶고 푼다.
    - LP8b1 시험은 binder가 받은 임시 Registry의 TypeRegistry도 본다(Encode는 편집 World의 것, Adopt는 Tryout Engine의 것). Sparks binder의 Bind는 자기 session의 TypeRegistry가 아닌 Registry를 거절한다(EI6f3b2 — 편집기 binder를 Adopt에 잘못 넘기는 실수를 막는다).
    - **LP8b2**(EI6f3b2 뒤): 실제 Sparks 클래스 끝단 시험(아래 시험(LP8) 목록)과 Tryout 복사 끝단(편집 World의 Sparks Actor → Tryout World 편입), 셸 Tryout 시작이 셸 hook 표의 편집기 binder로 Bind 한 번.
    - LP8b2 세부(개정 19 — 코드 변경 없음, 시험만. ScriptRuntime 32.129절 c-D4·c-D6이 넘긴 시험을 함께 한다):
      - 시험 프로그램: `Main.spark`의 `class Marker : Actor { @save var Score: int = 2; @edit var Gain: int = 5; var Seeded: int = 7; }`(Seeded는 attribute가 없어 Transient — 저장·복사되지 않고 초기값으로 돌아온다)와 관계없는 `Other.spark`의 `class Other : Actor { var Value: int = 1; }`. 모듈이 둘이라 클래스 모듈 키를 따로 볼 수 있다. 링크 거부 시험은 Marker와 액션 리터럴 클래스를 한 모듈에 둔 프로그램이다(쿠킹에는 액션 사전 원천이 없다 — 모듈째 거부).
      - 순서: 한 시험 안에서 저작 host(편집 World) → 쿠킹 재료(`ScriptCookScripts`) → 게임 host(게임 World)를 차례로 열고 닫는다. 셋 다 같은 TypeRegistry에 같은 클래스를 등록하므로 겹치면 안 된다(실제로는 편집기·asset-cook·게임이 다른 프로세스다). Tryout은 Engine마다 TypeRegistry가 따로라(g2-D2) 편집 host와 Tryout host가 함께 산다.
      - 시험 자리: EngineTests `ScriptLevelHooks/Tests`(LevelAssetsEditor와 Sparks 모듈을 둘 다 아는 Developer 모듈) — 장면 `ScriptLevelPackageScene.h`(에디터 패키지 집합·Sparks 레벨과 Sparks 없는 레벨·쿠킹 호출·게임 로드 World), 시험 `ScriptLevelPackageTests.cpp`(저장·쿠킹·로드·cookKey)와 `ScriptLevelTryoutTests.cpp`(Tryout 복사). EditorTests `ShellSparksEditScriptsTests.cpp`(셸 hook 표 binder — 그 파일의 셸 장면을 쓴다).
      - `ScriptLevelPackage_SaveCookLoad`: 저작 host에 묶인 편집 World에서 `OpenLevel`한 Sparks 레벨에 Marker를 두고 Score 11·Gain 13·Seeded 17로 바꿔 `SaveLevel` → 저작 host를 닫음 → `ScriptCookScripts::Start`(hook 표 binder)·`SetScriptClassKeySource(KeySource())`로 쿠킹 성공 → 재료를 없앰 → 게임 host를 바깥 계층(ScriptSession·ScriptProgramHost 키 — 게임 Engine의 `ScriptGameSubsystem`과 같다)으로 준 게임 World(`LevelLoader`·`ScriptWorldSubsystem`)가 쿠킹 레벨을 로드한다. Marker는 Score 11·Gain 13·Seeded 7, 건너뛴 객체·실패 Actor 0, Warning·Error 없음.
      - `ScriptLevelPackage_CookFailsWithoutScripts`: Sparks 레벨 쿠킹 실패 셋 — 재료 없음(클래스 미등록·binder 없음) `NotFound`(모르는 노드 타입 — LP-D16), 목록 없는 재료(binder는 있으나 host 없음 — 묶지 않은 성공, 키 공급 없음) `NotFound`와 재료 Error 하나, 등록은 있고 binder 없음(저작 host가 편집 World에 묶여 클래스가 등록된 채 hook 표에 binder 없이 쿠킹) `WrongContext`(g2-D3 — Sparks 객체 거절 Warning). 각 경우 Sparks 없는 레벨은 같은 처리기(목록 없는 경우는 같은 재료)로 쿠킹에 성공한다. 기록 수는 경우마다 따로 단언한다.
      - `ScriptCookScripts_LinkFailureFailsOnlySparksLevels`(Sparks c-D6 이관): 링크가 거부되는 프로그램으로 재료를 세우면 Sparks 레벨만 `NotFound`로 실패하고 Sparks 없는 레벨은 성공한다. 원인 Error는 재료가 한 번 남긴다(레벨마다 늘지 않는다 — 그 기록 수를 따로 세고, 쿠킹마다 느는 기록은 모르는 노드 형 Error 하나다). Sparks 레벨 진단 오류도 `NotFound`다.
      - `ScriptLevelPackage_LoadWithoutProgramSkips`(LP9): 쿠킹한 Sparks 레벨을 session 없는 게임 World(클래스 미등록)가 로드하면 성공이고 Marker가 없으며 건너뛴 객체가 1, Warning 둘(모르는 노드 형·건너뛴 객체 요약)이고 Error가 없다.
      - `ScriptLevelPackage_ClassModuleEntersCookKey`: Sparks 레벨 cookKey(`WriteDerivedKey` digest) — (Marker v1, Other v1) 프로그램 K1, 같은 프로그램 다시 K1, Other만 바꾼 프로그램 K1, Marker 모듈만 바꾼 프로그램(초기값 변경) K1과 다름, 재료 없이(키 공급 없음) K1과 다름. Sparks 없는 레벨 키는 모든 경우에 키 공급 없을 때와 같다.
      - `ScriptLevelTryout_CopiesSparksActor`: 편집 host에 묶인 편집 World의 레벨(Marker — Score 11·Gain 13·Seeded 17, native 편집 데이터 Component를 단 저장 fixture Actor 하나 — native 노드 확인 다시 쓰기가 임시 Registry를 만들게)에서 `EncodeLevelForTryout`: binder null이면 `WrongContext`·본문 빔, 셸 생성자 `ScriptWorldRegistryBinder(편집 host)`면 성공·native 노드 1·묶임 풀림·편집 World의 session 묶음 그대로(합류 host가 임시 Registry를 묶고 풀어도). Tryout TypeRegistry(편집과 다른 Registry, 같은 모듈 집합)의 Tryout host·Tryout World(`WorldKind::Tryout`, 바깥 계층 = 그 host)에서 `PrepareTryoutLevel`: binder null이면 `WrongContext`·진단 None·Level 없음, `ScriptWorldRegistryBinder(allocator, tryoutWorld).Get()`이면 성공(binder 풀림·Tryout World의 session 묶음 그대로) → `AdoptPreparedTryoutLevel` 뒤 Tryout World의 Marker가 Score 11·Gain 13·Seeded 7이고 native payload가 실린다.
      - EditorTests `ShellSparksEditScripts_LevelCopiesUseShellBinder`(셸 hook 표 binder — c-D4의 LP7 복제와 셸 Tryout 시작의 Encode): 셸 소유자가 세운 session이 레벨 World에 묶인 채, Marker와 native payload Actor를 둔 레벨을 저장하고 셸 에셋 세션 `Duplicate`가 성공한다(복제 hook 임시 Registry를 셸 binder가 묶음). `ShellTryout`과 같은 호출(`SyncLevelsForTryout` → `EncodeLevelForTryout(…, FindLevelScriptRegistryBinder(셸 hook 표), …)`)이 성공하고 binder가 풀려 있다. 두 사본 뒤에도 레벨 World의 session 묶음은 그대로이고 Warning·Error가 없다. binder null이면 `WrongContext`다(Sparks 객체 거절 Warning·native 확인·복사 실패 Error 둘). `ShellTryout` 객체 자체(창·Engine 묶음)는 이 시험에 세우지 않는다 — 그 호출 한 줄은 LP8b1이 넣었고, 셸 self-test 프로젝트에는 Sparks 프로그램이 없다.
      - 시험하지 않는 것: LevelScript 파생 키(LevelScript 단계 뒤), 에셋 리터럴 클래스 쿠킹(EI6f3b4 — ScriptRuntime 51장이 `ScriptCookScripts_AssetLiterals`로 본다), 패키징의 `--sparks-program` 전달(BuildTargets 후속 — ScriptRuntime 32.129절 후속 기록), 실제 Tryout Engine(`TryoutSession` — Engine TypeRegistry와 `ScriptGameSubsystem`이 프로그램을 여는 길은 EditorBackend `TryoutSession_RunsSparksProgram`이 보고, Tryout 쪽 binder 호출은 `PrepareTryoutWorld` 한 줄이다).
  - Bind는 임시 Registry를 만든 직후·본문 해석 전, Release는 임시 Registry `Shutdown` 뒤·소멸 전이다(객체가 모두 회수된 뒤 — SR-D2 종료 순서). Bind 실패는 그 작업의 실패(그 오류, 진단 code None, Error 로그)이고 Release를 부르지 않는다. `Shutdown`이 실패하면(객체가 남음) Release하지 않고 Error 로그다 — binder는 묶인 채 남아 다음 Bind가 거절된다(객체가 남은 채 runtime을 풀면 종료 순서가 깨진다). binder가 없으면 부르지 않는다(Sparks 클래스가 없으면 지금과 같다). 부를 때의 접근 범위는 정하지 않는다(구현이 scope를 연다). 묶인 구간 안에서는 다른 임시 Registry 본문 작업을 열지 않는다(배치·component 쿠커 계약).
  - 새 레벨 팩토리의 임시 Registry는 빈 Level만 만들어 Sparks 객체가 없으므로 binder를 쓰지 않는다.
  - prefab 임시 Registry(복제·쿠킹)와 prefab cookKey의 Sparks 클래스 입력은 레벨 범위 밖이다 — Prefab 단계에서 같은 꼴로 더한다(배치가 펼치는 prefab 안 Sparks 클래스는 레벨 `Level.BodyType`에 들지 않는다).
  - 키 공급은 처리기에 건다(`LevelCookProcessor::SetScriptClassKeySource(const LevelScriptClassKeySource*)` — `WriteDerivedKey`는 hook 표를 받지 않는다, 배치·component 쿠커 등록과 같은 자리). `WriteDerivedKey`는 component 쿠커 다음에 본문 형(`Level.BodyType` 태그 순)마다 형 자기 writer로 `WriteClassKey`를 부르고, 참인 형이 하나라도 있으면 `WriteList(수)`와 형마다 TypeId·그 writer의 digest를 쓴다. 참인 형이 없거나 공급이 없으면 아무것도 쓰지 않는다(Sparks 클래스가 없는 레벨의 키는 그대로 — 처리기 판은 올리지 않는다). 길이 표지 없이 빠질 수 있으므로 이 구간은 늘 키의 마지막이다. 공급 오류는 키 유도 실패다.
  - 시험 세부(`LevelScriptHookTests.cpp`): `LevelScriptHooks_BindsTemporaryRegistries`(세 사용처 Bind·Release 한 번씩, 객체 0, 같은 Registry, binder 떼면 안 부름), `_BindFailureFailsTheWork`(그 오류·진단 code None·Release 없음, 다시 걸면 다음 작업이 묶고 품), `_ReleasesAfterFailedWork`(Bind 뒤 쿠킹 실패 `Unsupported`에도 Release 한 번), `_ClassKeySourceEntersCookKey`(거짓인 형이 쓴 byte는 버림·참이면 다른 키·같은 byte면 같은 키·오류·떼면 원래 키). 시험하지 않은 것: 복제·검사의 Bind 뒤 실패 경로(같은 helper·같은 꼴 — 쿠킹이 대표), `Shutdown` 실패(임시 Registry에 고정을 남길 시험 길이 없다), Tryout 복사(LP8b).
  - 시험(LP8a — 시험 binder·키 공급): 쿠킹·복제·데이터 버리기 검사가 그 임시 Registry로 Bind 한 번·Release 한 번(Shutdown 뒤), Bind 실패는 그 작업 실패·Release 없음, binder 없으면 부르지 않음, 키 공급 출력이 바뀌면 cookKey가 바뀌고 거짓이면 키가 키 공급 없을 때와 같음, 키 공급 오류는 키 유도 실패.
- 시험(LP8): 편집 World에서 Sparks 클래스 Actor가 든 레벨 저장(`@edit`·`@save` 필드만) → 쿠킹(등록·Bind) → 게임 World 로드, 등록 없는 쿠킹 실패·binder 없는 쿠킹 실패, 등록 없는 로드 LP9, 클래스 모듈만 바꾸면 그 레벨 cookKey가 바뀌고 관계없는 모듈 변경은 바뀌지 않음, LevelScript 파생 클래스 모듈만 바꿔도 바뀜(LevelScript 단계 뒤 — `Level.BodyType`에 잡히는지 확인).
