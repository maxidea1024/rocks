# 레벨 패키지 — 7. Actor·Component 데이터(TNR13)

[목차](README.ko.md)

[Terrain](../Terrain/10-StagesRequests.ko.md) TNR13 요청(방식 (가) — `LevelAsset` 옆 표)이다. 2026-12-16에 설계했고 결정은 권장안이다(LP-D17–LP-D25, 5.1절). 설계 교차 검증 1회(필수 5·권장 12·사소 5)를 반영했다. TNR13a(형식과 에디터 저장·열기)는 구현 끝이다(7.8절).

## 7.1 문제

- 지형 component의 편집 원천(`TerrainComponentEditData` — Terrain 2.3절)과 쿠킹 결과(렌더 데이터·충돌·grass map — Terrain 2.4절·4장·6장)는 component마다 수 MiB다. 리플렉션 필드로 두면 본문 graph 값이 커지고(RMC2304·undo 비용 — Terrain TND6), Transaction 필드 상자가 통째로 기록한다.
- 본문 안 객체의 `BulkDataRef`는 쓸 수 없다. 패키지 writer는 패키지 객체(export) 리플렉션의 `BulkDataRef`만 돌며 다시 매기고 모은다(`WriterHooks::SubstituteStruct` — `PackageWriter.cpp`). 본문은 export가 아니라 `LevelAsset.body` 값이다(LP-D1). `LevelAsset` 필드 안 struct 배열의 `BulkDataRef`는 돈다(`StructFieldCodec`이 배열 원소 struct마다 부른다 — `ArrayGraphTests`).
- navigation 데이터는 이미 `LevelAsset` 필드(`navigationData` — Navigation 5.6절)로 이 문제를 풀었다. 레벨 하나에 bulk 하나다. 지형은 Actor·Component마다 bulk가 하나씩 필요하다.
- UE는 `ULandscapeComponent`가 하위 객체(heightmap·weightmap `UTexture2D`, 충돌 `ULandscapeHeightfieldCollisionComponent`의 bulk)로 맵 패키지 안에 export되어 이 문제가 없다(UE는 레벨 객체가 export다 — LP-D1에서 버린 길).

## 7.2 필드 — `LevelAsset::componentData`

```cpp
// Actor 아래 객체(Actor 자신 포함) 하나의 데이터다(7.2절 — (entity, subPath) byte 순·중복 없음).
ROCKS_STRUCT()
struct LevelComponentData {
    ROCKS_PROPERTY() Guid entity;               // 소유 Actor의 entityGuid(이 레벨 본문 값 — 같은 레벨 값)
    ROCKS_PROPERTY() String subPath;            // Actor 아래 객체 경로(WE-D6 — '.'로 이은 이름, 빈 값이면 Actor 자신)
    ROCKS_PROPERTY() Guid type;                 // 저장 때 그 노드의 TypeId(대조용)
    ROCKS_PROPERTY() BulkDataRef data;          // byte(에디터: native 편집 데이터, 쿠킹: 쿠킹 데이터)
    ROCKS_PROPERTY() WorldBodyCodec codec = WorldBodyCodec::None;
    ROCKS_PROPERTY() uint64 rawBytes = 0;       // codec이 Zstd면 푼 byte 수, None이면 0
    ROCKS_PROPERTY() ContentHash hash;          // 푼 byte의 BLAKE3(저장 재사용·쿠킹 키 입력)
    ROCKS_PROPERTY() Array<uint8> head;         // 푼 byte의 앞 64 byte 사본(에디터 행만)
};

// LevelAsset
ROCKS_PROPERTY(ReadOnly) Array<LevelComponentData> componentData;
```

- **식별**은 (같은 레벨 값 entityGuid, 객체 경로)다. 레벨 본문 노드의 영속 식별과 같다(6.1절 LP-W1·WE-D6). 노드 번호는 쓰지 않는다. 쿠킹 Strip이 EditorOnly 객체를 빼면 번호가 바뀐다.
  - 저장 키는 `World::MakeEntityRef(allocator, node, level)`이다. referrerLevel을 그 Level로 주므로 원래 `entityGuid`가 나온다. 구분자 `.`, 깊이 상한 `MaxEntityRefDepth`(16)다.
  - 찾기는 장부 없이 Registry만 본다. 열기(편입 전)·쿠킹(임시 Registry)·로드(편입 전) 세 곳이 같은 함수를 쓴다. `BuildLevelEntityTable`·`FindLevelEntityNode`는 `LevelAssets` 공개 헤더 `LevelAssets/LevelEntityLookup.h`에 있다(TNR13a — Developer private `LevelRecode.h`에서 옮김).
  - 찾기는 Level `actors`의 본문 `entityGuid` 값으로 한다. 레벨 인스턴스(`levelInstanceGuid`)로 편입하면 World Entity ID는 바뀌지만, 편입 전 Registry의 필드 값은 본문 값 그대로다.
- **정렬**은 (entity (high, low) — `GuidLess`, subPath byte) 순이다. 같은 키가 둘이면 저장은 `InvalidArgument`, 열기·로드는 `CorruptPackage`다.
  - 순서·찾기·형식 검사는 `LevelAssets/LevelComponentTable.h` 한 벌이다(`CompareLevelComponentKey`·`LevelComponentDataLess`·`FindLevelComponentData` 이분 탐색·`CheckLevelComponentDataTable`). 검사는 키 순·중복, 행 수 ≤ `MaxLevelObjects`, 알려진 codec, None codec의 `rawBytes` 0, 빈 `data`의 크기 0, 행 raw byte ≤ `MaxLevelBodyBytes`를 보고 첫 위반을 Error 로그와 `CorruptData`로 알린다(열기 진단 `CorruptPackage`).
- **패키지 종류**: 에디터 패키지와 쿠킹 패키지가 같은 필드를 쓰고, 뜻은 패키지 종류가 정한다(본문 `body`가 Editor·Cooked 구성을 패키지 종류로 가르는 것과 같다). 에디터 패키지 행은 native 편집 데이터(7.3절), 쿠킹 패키지 행은 쿠킹 데이터(7.4절)다.
- **배치·codec**은 본문과 같다(2.6절·3.4절).
  - 에디터 패키지는 패키지 안 bulk(Zstd, `codec` None)다.
  - 쿠킹 패키지는 sidecar다. 프로필 `bulkCodec`이 Zstd면 행 byte가 Zstd frame이다. 서버 프로필은 패키지 안이다.
  - 푸는 함수는 `DecodeWorldBodyBytes`다.
- **0 byte 행**은 빈 ref(`BulkDataRef{}`, `rawBytes` 0, `hash` = 빈 byte의 BLAKE3)다. navigation의 "데이터 없음"과 같은 꼴이다. bulk를 staging하지 않는다.
- **상한**: 행 수는 `MaxLevelObjects`다(본문 노드 수 상한 — 노드마다 행은 많아야 하나). 행 byte는 `MaxLevelBodyBytes`(1 GiB — 푼 크기)다. 넘으면 저장 `CapacityExceeded`, 열기·로드 `CorruptPackage`다.
- **`head`**(개정 32)는 푼 byte의 앞 `MaxHeadBytes`(64)다. 짧으면 전체다. 행이 많고 저마다 큰 레벨에서, 필요한 행을 bulk를 풀지 않고 고르려는 도구가 읽는다(지형의 Polyte 메시 생성기 — Terrain 16.3절). 저장이 늘 채우고 복제가 옮긴다. 앞에 저장한 행과 쿠킹 행은 비어 있고, 빈 것은 "모름"이다. 상한이나 푼 byte 수보다 길면 `CorruptData`다.
- **`hash`**는 저장 재사용과 쿠킹 키에만 쓴다. 열기·로드는 다시 계산해 대조하지 않는다. bulk 무결성은 패키지 bulk SHA-256과 sidecar 검사가 맡는다. GB 단위 지형에서 열기마다 해시 비용을 두 번 내지 않는다.
- 새 필드·struct는 `ids add --field`·`ids add --type`(RMC2100)으로 등록한다.

## 7.3 에디터 저장·열기 — native 편집 데이터

리플렉션 밖 편집 데이터는 이미 타입 hook 짝 `WriteNativeEditData`·`ReadNativeEditData`(`<Object/NativeEditData.h>` — ChangeNotification CN-D30, Strata 40.6절)로 구조 스냅샷·Tryout 복제·복제에 실린다. 레벨 저장도 같은 hook을 쓴다(LP-D18). 지형은 같은 byte 형식(`TerrainEditDataFormat`)을 그대로 쓴다.

### NativeEditData 변경(ObjectRuntime — TNR13a)

- 용도 값 `NativeEditDataPurpose::LevelSave`를 더한다. UE `ULandscapeComponent::Serialize`의 패키지 저장 몫이다.
  - 이 용도의 byte는 디스크에 남는다. Undo·Tryout·Duplicate는 같은 프로세스 안에서만 쓰인다. 그래서 형은 `LevelSave` byte 안에 자기 형식 판 번호를 둔다. `NativeEditData.h` 주석에도 그렇게 적는다.
  - 판이 이 코드보다 새로우면 `Unsupported`, 손상이면 `CorruptData`다.
- 노드 하나용 함수 둘을 더한다(에디터 데이터 빌드 전용 — 블록 함수 `AppendNativeEditData`·`ApplyNativeEditData`와 같은 자리).
  - `WriteNodeNativeEditData(registry, access, node, purpose, Array<uint8>& out)`
    - write hook이 쓴 byte를 out 끝에 붙인다.
    - hook이 없으면 `NotFound`.
    - hook 오류는 그 오류다(형 이름·handle과 Error 로그).
    - 실패하면 out을 호출 전 크기로 되돌린다.
  - `ReadNodeNativeEditData(registry, access, node, purpose, Span<const uint8> bytes)`
    - read hook을 부른다.
    - hook이 없으면 `NotFound`.
    - hook 오류는 그 오류다(형이 빈 상태로 둔다 — Error 로그).
  - 타입 조회·Resolve 오류는 그대로 돌려준다. 블록 함수는 이 두 함수를 쓰도록 바꾼다(규칙 한 벌).

### 저장(`SaveLevel` — `Prepare`의 인코딩·의존 표 뒤, `WriteSaveFields` 전)

1. 인코딩 결과 노드(`LevelBodyEncodeResult::nodes`)마다 `HasNativeEditData`를 본다.
   - hook 있는 노드는 소유 Actor가 있어야 한다(Actor 자신 포함 — Outer 사슬이 Actor에 닿음). 아니면 저장 `InvalidArgument`와 Error 로그(노드 타입·경로)다. Level 자신이나 Level 아래 Actor 아닌 객체의 데이터는 범위 밖이고, 조용히 빠지지 않는다.
2. hook 있는 노드마다 키를 만들고(7.2절) `WriteNodeNativeEditData(purpose LevelSave)`로 byte를 얻는다.
   - 0 byte도 행이다(편집 원천 없음도 그대로 옮긴다 — NativeEditData 규칙). 그래서 hook 있는 본문 노드는 늘 행이 있다.
3. byte의 BLAKE3가 이전 저장에서 같은 키 행의 `hash`와 같으면, 그 행의 `data`·`codec`·`rawBytes`를 그대로 둔다. 다시 staging하지 않으므로 writer가 저장 byte를 다시 압축하지 않고 옮긴다(AS 12.12절 재사용 — Terrain 2.3절 "바뀐 component만 다시 staging").
   - 다르거나 새 키면 `StageBulk`로 새 bulk를 둔다.
   - 이전 행 가운데 이번에 없는 키는 버린다.
4. 행 표는 `WriteSaveFields`가 다른 저장 필드와 함께 쓴다. 저장 산출물이라 Transaction에 기록하지 않는다.
   - 행 staging·`WriteSaveFields`가 실패하면 이번에 둔 본문·행·navigation bulk를 모두 `UnstageBulk`한다(필드는 그대로라 아무것도 그 bulk를 가리키지 않는다 — 실패한 저장마다 저장소가 쌓이지 않게).
   - 그 뒤 `Save`가 실패하면 필드가 이번 bulk를 가리키므로 그대로 둔다. 다음 저장이 3의 규칙으로 같은 byte의 행을 이어 쓰고, 가리키지 않게 된 bulk는 저장이 뺀다.

**배치 prefab이 펼친 객체**(Level `spawnedActors`의 Actor와 그 아래)는 본문 노드가 아니라 행이 없다. 그 객체의 native 편집 데이터는 레벨에 저장되지 않는다. 원형이 prefab 패키지에 있기 때문이다. 이것은 범위 밖이다(prefab 패키지의 같은 표는 Prefab 문서가 정할 때 — 지형은 prefab에 넣지 않는다). 그래서 native 편집 데이터가 있는 객체를 prefab으로 저장하거나 원형에 올리면 `Unsupported`·`PrefabUnsaveableNode`로 거절하고 객체마다 Error를 남긴다(`PrefabNativeEditData.cpp`, 식생 FL1b). hook이 0 byte를 쓰는 객체는 잃을 것이 없어 받는다.
- 저장은 hook 있는 펼친 객체마다 Warning 한 줄(Actor·노드 타입 — "편집 데이터는 저장되지 않는다")을 남기고 저장을 막지 않는다.

**오류**: hook 오류는 그 오류와 Error 로그(형 이름·Actor)이고 저장하지 않는다. 패키지는 dirty가 아니다(LP3e 거부 규칙과 같다). 0 byte로 바꾸지 않는다. 바꾸면 편집 원천을 조용히 잃는다.

**사본·자동 저장**(`SaveLevelCopy`): 행도 다른 저장 필드처럼 사본 쓰기 동안만 `LevelCopyFields`로 바꿔 쓰고 되돌린다. 이 사본을 위해 새로 staging한 행 bulk는 본문·navigation과 같이 `UnstageBulk`한다. 자동 저장마다 메모리가 쌓이지 않게 하기 위해서다. 이렇게 하지 않으면 사본에 이전 저장의 행이 실려 편집한 지형이 옛 값으로 남는다.

**지형 저장 전 hook**(남은 병합 끝내기 — Terrain TN2d5·TNR18)은 `SaveLevel`을 부르기 전에 끝나야 한다. 행 byte는 그 뒤의 편집 원천이다.

### 열기(`OpenLevel`)

1. `AdoptLevelBody` 전에 행 byte를 모두 읽어 둔다(패키지 bulk 저장소 `info->store` — 편입 뒤에는 `info`를 쓰지 않는다).
2. `LevelBodyLoaded` 콜백(Commit 뒤·`World::AdoptLevel` 전 — `LevelAdopt.h`)에서 행마다 노드를 찾고(7.2절 `FindLevelEntityNode`) `ReadNodeNativeEditData(purpose LevelSave)`를 부른다.
   - 편입 전이므로 등록 hook(지형 색인·질의)은 읽은 편집 원천을 본다(Strata 40.6절 3과 같은 순서).
   - 지형 열기 hook(`Validate`·`ReconcileSharedVertices` — Terrain TN2e)은 `OpenLevel`이 돌아온 뒤 건다.
3. 행 대조 실패는 조용히 넘기지 않는다. 열기는 계속하고, 실패마다 Warning(행 키·노드 타입·오류)을 남긴 뒤 `LevelOpenResult::failedComponentData`에 센다. 이 수가 0이 아니면 패키지를 읽기 전용으로 둔다(`readOnly` 공식에 더한다 — 3.2절 LP3d 규칙. 저장하면 그 데이터를 빈 상태로 덮어쓴다).
   - 노드 없음
   - 행 `type`과 노드 타입이 다름
   - 노드에 read hook 없음
   - bulk 읽기·풀기 실패
   - hook 실패(형이 빈 상태로 둔다 — 지형의 빠진·잘린 bulk `CorruptData`는 여기서 Warning과 읽기 전용으로 보이고, 원인 오류는 로그에 남는다)
4. 대조에서 빠지는 경우가 둘 있다.
   - **건너뛴 노드(LP9)**: Stage가 건너뛴 노드가 있을 때(`SkippedNodes()` > 0) 행 `type`이 등록되지 않았으면 그 노드는 건너뛰었다. 소유 Actor가 없으면 소유 Actor가 건너뛰어졌을 수 있다. 이런 행은 `failedComponentData`에 세지 않는다. 행을 버리지 않고 대조도 하지 않으며 Info 로그만 남긴다. 건너뛰기가 이미 읽기 전용을 고른다(`skippedObjects`).
     - 건너뛴 노드가 없는데 행 `type`이 등록되지 않았으면 그 행은 노드와 맞지 않는다. 3의 대조 실패다(Warning·읽기 전용 — 저장이 그 행을 조용히 지우지 않게).
   - **hook 있는 노드인데 행 없음**: Info 로그만 남긴다(읽기 전용 아님). hook을 부르지 않으므로 형의 생성 상태다. 기존 타입에 native hook을 새로 더하면 옛 레벨에는 행이 없다. 잃을 데이터가 없으니, 이것을 읽기 전용으로 두면 풀 길이 없는 함정이 된다.
5. **타입이 달라진 행의 복구**(PF1f 형 교체 등): 읽기 전용을 풀려면 그 행을 버려야 한다. Strata 화면 메뉴는 Strata 몫이다.
   - `FindMismatchedLevelComponentData(allocator, set, level, out, unchecked, failure)`(LevelAssetsEditor)는 본문을 정책 없는 임시 Registry에 해석해(모르는 타입 건너뜀) 3의 대조에 실패하는 행 키를 키 순으로 준다(실패마다 Warning). World를 바꾸지 않는다.
     - `unchecked`는 4의 건너뛴 노드 때문에 대조하지 못한 행 수다. 이 프로세스가 그 형을 등록하지 않았다는 뜻이다(형을 등록하는 호스트에서 다시 본다). 오류면 0이다.
   - `DropLevelComponentData(allocator, set, lock, level, keys, failure)`는 그 행을 버리고 패키지를 저장한다(버린 행마다 Warning, 버린 수를 돌려준다). 빈 keys·같은 키 둘 `InvalidArgument`, 읽기 전용으로 연 패키지 `Unsupported`(진단 `NewerVersion`), 없는 키 `NotFound`(Error 로그)는 아무것도 바꾸지 않는다. 행은 저장 산출물이라 편집 기록이 없다.
     - `OpenLevel`이 읽기 전용으로 둔 패키지는 같은 집합에서 레벨을 닫고 `EditorPackageSet::Close`한 뒤 부른다(찾기·버리기가 다시 연다). 그 뒤 레벨을 다시 연다.
     - 저장이 실패하면(외부 변경 등) 메모리 행과 dirty를 버리기 전으로 되돌리고(Warning) 저장 오류를 돌려준다. 되돌리지 못하면 Error 로그다(레벨을 다시 열어야 한다). 되돌리지 않으면 같은 집합의 다음 열기가 버린 행의 노드를 "행 없음"으로 보고 다음 저장이 그 데이터를 조용히 지운다.
   - 명령 `level-data-drop <level path|AssetId> (--mismatched | --entity=<Guid> --path=<subPath>)`(AssetCommandlets — 쓰기 잠금): `--mismatched`는 대조 실패 행을 모두 버리고 저장한다(없으면 저장하지 않는다). 버린 행마다 `<entity> '<path>'` 한 줄과 끝 줄 `dropped <수> rows`를 낸다.
     - `unchecked`가 0이 아니면 표준 오류에 `level-data-drop: <level>: warning UncheckedRows: <수> rows ...` 한 줄을 낸다(종료 코드는 그대로). 명령 호스트가 등록하지 않은 형의 행은 남는다.
- 키 정렬·중복·상한 위반은 `CorruptPackage`로 열기 실패다(형식 손상 — 다른 표 필드와 같다).

## 7.4 쿠킹 — component 데이터 쿠커

쿠킹 패키지는 편집 소스를 담지 않는다. 행마다 그 노드 타입의 쿠커가 에디터 byte에서 쿠킹 byte를 만든다(지형: 렌더 데이터·충돌·grass map — Terrain 9장).

```cpp
// Developer 모듈 LevelAssetsEditor — LevelPlacementCooker와 같은 꼴이다.
class LevelComponentDataCooker {
public:
    virtual ~LevelComponentDataCooker() = default;
    // 레벨 cookKey 유도 입력(색인만 — 쿠커 설정·판). LevelCookProcessor::WriteDerivedKey가 부른다.
    virtual Result<void> WriteLevelKey(NuggetKeyWriter&, const AssetIndexEntry& level,
                                       const AssetIndex&) const noexcept = 0;
    // 이 레벨에 굽는 다른 레벨의 추가 cookKey 입력. 의존 에셋의 내용을 읽는 쿠커가 그 지문을 쓴다. 기본은 없음.
    virtual Result<void> WriteEmbeddedLevelKey(NuggetKeyWriter&, const AssetIndexEntry& embedded,
                                               const AssetIndex&) const noexcept;
    // 행 하나의 너겟 키 입력(7.5절)을 쓴다. input으로 같은 레벨의 다른 행 byte와 의존 색인을 볼 수 있다.
    virtual Result<void> WriteComponentKey(NuggetKeyWriter&, const LevelComponentCookInput&) const noexcept = 0;
    // 행 하나를 쿠킹한다. out을 비워 두면 쿠킹 패키지에 그 행이 없다.
    virtual Result<void> CookComponent(CookContext&, const LevelComponentCookInput&,
                                       Array<uint8>& out) const noexcept = 0;
    // 편집 행이 없는 노드도 쿠킹할지다. 기본은 거짓이다.
    virtual bool CooksWithoutEditData() const noexcept { return false; }
    // 정한 쿠킹 byte에서 사용자가 알아야 할 것을 읽어 context.warnings에 둔다. 기본은 하는 것이 없다.
    virtual Result<void> ReportCooked(CookContext&, const LevelComponentCookInput&,
                                      Span<const uint8> bytes) const noexcept;
};
```

- **등록**: `LevelCookProcessor::AddComponentDataCooker(TypeId, const LevelComponentDataCooker&)`. `AddPlacementCooker`와 같다(0 타입 `InvalidArgument`, 이미 건 타입 `AlreadyExists`). 지형은 `TerrainTools`가 건다.
- **굽는 레벨의 의존.** 레벨의 cookKey는 자기 Hard 의존의 수정을 따르지만, 스트리밍 레벨에 굽는 안쪽 레벨의 의존은 따르지 않는다. 안쪽 레벨의 행을 의존 에셋의 내용으로 만들거나 거부하는 쿠커는 `WriteEmbeddedLevelKey`에 그 지문을 쓴다. `WriteDerivedKey`가 안쪽 레벨마다 `WriteLevelKey` 뒤에 부른다. 행 너겟 키에는 넣지 않는다(그쪽은 `WriteComponentKey`가 읽는 에셋만 쓴다). 지형은 grass 머티리얼의 지문 닫힘을 쓴다.
- **쿠킹 경고**(개정 31). 행 너겟이 적중하면 `CookComponent`를 부르지 않으므로 그 안에서 남긴 경고는 다음 쿠킹에서 사라진다. 계속 알려야 하는 것(물리가 거부한 형상 등)은 쿠커가 byte에 적고 `ReportCooked`에서 읽어 알린다. 처리기는 byte가 있는 행마다 새로 구웠든 적중이든 한 번 부른다. 오류는 그 행 쿠킹 실패다. 지형의 경고는 아직 `CookComponent`에서 남긴다.
- **편집 행이 없는 노드**(개정 30). 쿠킹 데이터는 필요하지만 저장할 편집 소스가 없는 타입이 있다. 리플렉션 값과 의존 에셋만으로 만드는 값이다(스플라인 메시의 휜 충돌 — [엔진 런타임 46.6절](../EngineRuntime/46-SplineMesh.ko.md)). 쿠커가 `CooksWithoutEditData`를 참으로 주면, 처리기는 행 처리 앞에서 Cooked 본문에 실린 노드를 훑어 그 쿠커(base 사슬 포함)에 걸리는 타입의 노드 가운데 행이 없는 것마다 빈 행을 만든다.
  - 빈 행은 `entity`와 `subPath`가 저장 행과 같은 규칙의 키이고(`MakeLevelEntityRef` — `World::MakeEntityRef`를 장부 없이 Registry만 보고 한다), `type`은 노드 타입, `bytes`는 비고 `hash`는 0이다. `rowIndex`는 `LevelComponentDataNoRow`다.
  - 쿠킹 문맥(진단의 레벨, 색인 항목)은 쿠킹하는 레벨이다. 셀과 굽는 안쪽 레벨의 노드도 같다. 쿠커는 의존 에셋을 `context.dependencies`로 연다.
  - 그 뒤는 저장 행과 같다: 키 순으로 섞고, 너겟, hook 검사, 상한, 배치를 거친다. 쿠커가 `out`을 비우면 행이 없다. 편집 행이 있는 노드는 그 행으로 한 번만 쿠킹한다.
  - 그런 쿠커가 없으면 노드를 훑지 않는다. 배치 prefab이 펼친 노드는 Cooked 본문에 없어 행도 없다(7.3절). Tryout은 쿠커 없이 돌아 해당하지 않는다.
- **쿠커 찾기**는 노드 타입부터 base 사슬로 올라가며 처음 걸린 쿠커다. edit hook이 base에서 물려받듯(`TypeRegistryRegister.cpp` — 파생 지형 component·ScriptExtensible 하위 클래스) 쿠커도 물려받는다.
- **입력** `LevelComponentCookInput`:
  - 행 키·노드 타입
  - 에디터 byte(풀린 것)
  - 임시 Registry의 노드 handle(Strip·인코딩을 마친 그 쿠킹의 값)
  - 같은 레벨의 다른 행을 키로 찾는 조회 — `Find(entity, subPath)` → 풀린 byte·타입·`hash`. 이웃 가장자리를 읽는 쿠커용이다.
  - 입력 byte는 처리기가 쥔다(Cook 동안 유효).
- **자리**: 해석·Strip·배치 쿠커·Cooked 인코딩은 모두 `level_detail::RecodeLevelBodyCooked` 한 호출 안에 있고, 임시 Registry도 그 안에서 만들고 닫는다. 그래서 그 함수에 새 콜백 `LevelRecodeComponentData`(`LevelRecodePlacements` 꼴)를 더한다. 이 콜백은 Cooked 인코딩 뒤·임시 Registry를 닫기 전에 불린다.
- **순서**:
  1. `Cook` 시작에서 에디터 행을 모두 읽어 푼다(bulk 원본 `context.bulkSource`). 레벨 하나의 편집 데이터가 모두 메모리에 올라간다. 최고 메모리는 행 raw 합에 본문을 더한 것이다. 지형이 커서 문제가 되면 LOD 그룹 단위로 나눠 읽는 것을 CR22와 함께 본다.
  2. 콜백 안에서 행마다 Cooked 본문 노드(`out.nodes` — 인코딩이 실은 노드)를 찾는다. 실리지 않은 노드의 행은 버린다. Strip이 뺀 EditorOnly 클래스 객체와 graph Exclude가 뺀 객체(EditorOnly 필드로만 닿음 — `LevelRecodeNodeCheck`와 같은 판정)가 해당한다. 행 `type`과 노드 타입이 다르면 쿠킹 오류 `CorruptPackage`다(에디터 열기가 읽기 전용으로 막는 상태다 — 7.3절 5로 고친다).
  3. 쿠커가 있는 타입(base 사슬 포함)의 행을 쿠킹한다(7.5절 너겟 먼저). 그 타입에 런타임 hook `ReadCookedLevelData`(7.6절)가 없으면 쿠킹 오류 `Unsupported`다(진단 detail = 행 색인, Error 로그에 타입 이름). 쿠킹 행을 읽을 곳이 없으면 로드가 늘 실패하기 때문이다.
  4. 쿠커가 없는 타입의 행은 버리고 타입마다 Info 로그를 남긴다. native 편집 데이터는 정의상 편집 전용이고, 쿠킹 데이터가 필요한 타입은 쿠커를 건다. 쿠커는 base 사슬로 찾으므로 파생 타입이 쿠커를 잃는 일은 없다.
  5. 쿠킹 행은 sidecar(또는 패키지 안)에 둔다. codec·`rawBytes`·`hash`(쿠킹 byte의 BLAKE3)를 채운다.
- **오류**: 쿠커 오류는 레벨 쿠킹 실패다(진단은 `context.failure` — asset = 레벨, detail = 행 색인). 행 키 중복·정렬 위반은 `CorruptPackage`다.
- **의존**: 쿠커가 읽는 에셋(머티리얼·`TerrainLayerInfo` 등)은 본문의 리플렉션 참조로 레벨의 Hard 의존이어야 한다(2.4절 — 지형은 `weightmapLayerAllocations`·머티리얼 필드).
  - 레벨 cookKey는 Hard 의존 전파로 그 에셋의 변경을 담는다. 그래서 의존 에셋만 바뀌어도 레벨이 다시 쿠킹된다.
  - native byte 안의 `AssetId`(지형 `layerInfo`)는 의존을 만들지 않는다. 쿠커는 리플렉션 참조로도 닿는 에셋(직접 또는 Hard 의존을 따라)만 연다. 에디터 에셋은 `context.dependencies`로 열고, 그것이 null인 호스트에서는 오류로 멈춘다.
- 처리기 판(`LevelCookProcessorId` 버전 Guid 3 → 4)을 올린다. 쿠킹 출력 의미가 바뀌기 때문이다.
- **세부(TNR13b2)**:
  - 헤더는 둘이다. `LevelAssetsEditor/LevelComponentCookInput.h`(행 `LevelComponentCookRow`·입력 `LevelComponentCookInput`)와 `LevelAssetsEditor/LevelComponentDataCooker.h`(쿠커·등록 행 `LevelComponentDataCookerRow`).
  - `LevelComponentCookRow`는 에디터 행 하나다: `entity`·`subPath`(`StringView`)·`type`·풀린 `bytes`·에디터 `hash`. 같은 레벨 행 전체가 키 순으로 `rows`에 있고 `Find(entity, subPath)`가 이분 탐색한다(없으면 null). 본문에 실리지 않아 버린 행도 `rows`에 있다(이웃 byte는 원천 값이다).
  - `LevelComponentCookInput`은 `row`(이 행)·`rowIndex`(에디터 표 색인 — 진단 detail)·`cookerType`(쿠커가 걸린 형 — 노드 형이거나 base)·`registry`·`access`·`node`(임시 Registry의 노드 — 쿠커가 노드의 리플렉션 값을 읽는다)·`rows`다. 쿠커는 임시 Registry 접근 범위 안에서 불린다. 편집기 Registry(`context.registry` — 의존 열기)를 쓰려면 `ObjectAccessScope(context.access)`를 연다(배치 쿠커와 같다). `rows`의 byte는 Cook 동안 유효하다. `registry`·`access`·`node`는 임시 Registry의 것이라 그 쿠커 호출 동안만 유효하고, 노드는 읽기 전용이다(본문은 이미 인코딩되었다 — 고쳐도 쿠킹 본문에 들지 않는다). 그래서 행 너겟 키(`WriteComponentKey` — 같은 입력)도 다시 쓰기 콜백 안에서만 만들 수 있다. TNR13c에서 너겟이 적중해도 본문 해석·Strip·인코딩은 돈다.
  - 콜백 `level_detail::LevelRecodeComponentData`는 둘이다. `locate(registry, access, level, user)`는 Commit 뒤·Strip 전에 불리고, `cook(registry, access, level, nodes, user)`는 Strip·배치·인코딩이 모두 성공한 뒤 불린다(`nodes`는 `out.nodes` — Cooked 본문에 실린 노드). 실패하면 다시 쓰기가 그 오류로 실패한다(진단은 콜백이 둔다).
  - **쿠커가 하나도 없으면**(등록 0) 행을 읽지 않는다. 표의 형마다 Info 한 줄로 모두 빼고(TNR13a 동작 그대로) 검사도 하지 않는다. 쿠커가 없는 프로젝트에 지형 크기의 행 읽기 비용을 내지 않기 위해서다.
  - 쿠커가 있으면 에디터 행은 Cook 시작에서, 에디터 본문을 읽기 전에 표 검사(`CheckLevelComponentDataTable` — 위반 `CorruptPackage`)를 하고 모두 읽어 푼다(bulk 읽기의 span은 다음 읽기까지만 유효하므로 본문 span 앞에 끝낸다). 행 하나의 읽기·풀기 실패도 `CorruptPackage`다(detail = 행 색인, Error 로그). 쿠커가 걸리지 않은 형의 행도 읽는다(`Find`로 보는 이웃일 수 있다).
  - 노드 찾기(`locate` — Strip 전, 키 순): 행마다 `FindLevelEntityNode`로 노드를 찾는다. 없으면(entity가 레벨에 없음·경로가 풀리지 않음) 고아 행이다. 에디터는 같은 상태를 열기 대조 실패로 읽기 전용으로 막으므로, 쿠킹도 `CorruptData`·진단 `CorruptPackage`(detail = 행 색인, Error 로그 — 고치는 길 `level-data-drop --mismatched`)로 막는다. Strip 뒤에는 "Strip이 뺐다"와 "원래 없다"를 가를 수 없어서 Strip 전에 찾는다.
  - 행 처리(`cook` — 키 순): 찾은 노드가 `nodes`에 없으면 버림(Strip이 뺀 EditorOnly 클래스 객체·EditorOnly 필드로만 닿는 객체 — 형이 달라도 버린다) → 노드 형이 행 `type`과 다르면 `CorruptData`·진단 `CorruptPackage`(Error 로그) → 쿠커 찾기(노드 형부터 `TypeSchema::baseType` 사슬 — 형 조회 오류는 그 오류, 사슬이 256단을 넘으면 깨진 레코드로 `CorruptData`, 둘 다 Error 로그) → 없으면 버림(형마다 Info 한 줄 — TNR13a 문구 그대로) → `TypeHasCookedLevelData(노드 형)`이 거짓이면 `Unsupported`, 조회 오류면 그 오류 → `CookComponent`. 버린 행 수(본문에 실리지 않은 노드)는 0이 아니면 레벨마다 Info 한 줄이다.
  - 쿠커 오류는 그대로 돌려준다(처리기 Error 로그 — 레벨·형·키·행). 쿠커가 진단(`code`나 `error`)을 두었으면 그것을 쓰고 `error`를 돌려준 오류로 맞춘다. 두지 않았으면 처리기가 둔다(code None). 어느 쪽이든 asset = 레벨, detail = 행 색인이다. 쿠커는 부르기 전과 성공한 뒤에 진단이 비워진다(성공한 쿠커가 쓴 진단이 뒤 실패에 섞이지 않는다). `Unsupported`·`CorruptPackage`도 detail = 행 색인이다. 행과 무관한 실패(표 위반·Actor 표 만들기·할당 실패)의 detail은 `LevelComponentDataNoRow`(u64 최대 — `LevelCook.h`)다. 할당 실패 말고는 모두 Error 로그다.
  - 쿠커가 `out`을 비우면 그 행은 없다. 아니면 쿠킹 행 = (`entity`, `subPath`, `type` = 노드 형, `hash` = 쿠킹 byte의 BLAKE3)이고 byte는 `MaxLevelBodyBytes` 이하여야 한다(넘으면 `CapacityExceeded`). 쿠킹 행은 에디터 키 순 그대로다.
  - 배치: 본문과 같은 `CookChainedBulkSource`에 `Sidecar`로 더한다. `packBulk`(sidecar 있음·프로필 Zstd)면 행마다 Zstd frame(`codec` Zstd·`rawBytes`)이고, 아니면 `codec` None·`rawBytes` 0이다. sidecar가 없으면(서버 프로필) 쓰기가 패키지 안으로 돌린다. 0 byte 쿠킹 행은 없다(빈 `out`이 행 없음이다).
  - `WriteDerivedKey`는 배치 쿠커 다음에 component 쿠커 수(u32)와 쿠커마다(TypeId 순) TypeId 16 byte·`WriteLevelKey`를 쓴다. `WriteComponentKey`는 TNR13c에서 부른다.
- **TNR13a 동안**(쿠커 등록 전): 처리기는 모든 행을 4의 규칙으로 뺐다. TNR13b2도 쿠커가 하나도 없으면 같다(세부 참고).

## 7.5 component 단위 증분 쿠킹

레벨 cookKey는 레벨 패키지 콘텐츠 해시와 Hard 의존을 포함하므로, component 하나를 고쳐도 레벨 전체를 다시 쿠킹한다. 행 쿠킹은 비싸다(지형 렌더 데이터·충돌 쿠킹). 그래서 행마다 너겟(`context.nuggets` — AS 9장, 텍스처 처리기와 같은 캐시)을 둔다(LP-D22).

- **행 너겟 키** = BLAKE3(처리기 id·판, 노드 TypeId, 쿠커가 걸린 TypeId, 프로필 출력 설정 `context.profileSettings`, 쿠커가 쓴 `WriteComponentKey` byte)다. 쿠커는 쿠킹 결과가 기대는 입력을 모두 쓴다.
  - 지형(Terrain 9.3절 `TerrainCookKey`)은 다음을 쓴다.
    - 자기 에디터 byte `hash`
    - 이웃의 가장자리는 넣지 않는다. 가장자리 값은 에디터 병합이 맞춰 저장하고 쿠커는 이웃 행을 읽지 않는다(Terrain TND20).
    - 읽는 에셋(`TerrainLayerInfo`, 물리 재질)과 설정의 지문(`input`이 주는 색인으로 얻는다). 머티리얼은 결과 byte에 들지 않아 넣지 않는다(Terrain 9.7절)
  - 의존 에셋이 바뀌면 레벨 cookKey가 바뀌어 레벨 쿠킹이 다시 돌고(7.4절 의존), 그 에셋을 키에 쓴 행만 너겟을 놓친다.
- 적중이면 쿠커를 부르지 않고 저장된 쿠킹 byte를 쓴다. 놓치면 쿠킹하고 너겟에 넣는다. 넣기 실패는 Warning이고 결과는 같다.
- `context.verifyNuggets`면 적중이어도 다시 쿠킹해 byte로 대조하고, 다르면 `NuggetMismatch`다(AS 10.2절 결정 12 — 처리기 공통 규칙).
- 너겟이 없는 호스트(null)는 늘 쿠킹한다. 결과 byte는 같다.
- **다른 레벨의 이웃**(LP-D24): 쿠커는 같은 레벨 행만 `Find`로 본다.
  - CR22 전에도 같은 LOD 그룹의 지형이 다른 레벨 패키지에 있을 수 있다. 그 이웃의 가장자리는 이번 범위 밖이다. 다른 레벨 쪽 이웃은 "없음"으로 키에 들어가고 쿠킹 가장자리도 이웃 없이 계산한다.
  - 지형에는 이 한계가 없다. 다른 레벨의 이웃까지 에디터 병합이 맞춘 값을 저장한다(Terrain TND20, TN12a5).
  - 레벨 사이 조회(다른 레벨 패키지의 행을 의존으로 열기)는 두지 않는다. 월드 스트리밍은 행을 레벨 전체에서 쿠킹한 뒤 셀로 옮기고(WorldStreaming 3.7절), 지형의 이웃도 저장한 병합 결과에 들어 있다(Terrain 9.8.4절).
- **세부(TNR13c)**:
  - 입력에 `index`(`const AssetIndex*` — `CookContext::index`)를 더한다. 쿠커는 의존 에셋 지문을 `index->FindById(id)`의 `fingerprint`(패키지 헤더·섹션 표의 SHA-256 — 내용이 바뀌면 바뀐다)로 키에 쓴다. 너겟이 없어도 같은 값이 들어온다. null이 아니다(색인 없는 `Cook`은 `InvalidArgument`로 시작하지 않는다). 지문은 그 패키지만 담으므로, 쿠커는 간접으로 읽는 에셋(의존의 의존)도 지문을 따로 쓴다.
  - bucket은 `LevelComponentDataNuggetBucket`(`"level_component"` — `LevelCook.h`)이다.
  - 키 순서: `WriteNuggetKeyHeader(LevelCookProcessorId, nuggets->ProjectGeneration())`(처리기 id·판 — 판을 올리면 모든 행이 놓친다) → 노드 TypeId(`WriteGuid`) → 쿠커가 걸린 TypeId → `context.profileSettings`(`WriteDigest`) → 그 쿠커의 `WriteLevelKey` 출력(쿠커 설정·판 — 레벨 cookKey가 바뀌는 설정 변경은 행도 모두 놓친다) → 자기 에디터 byte `hash` → 쿠커의 `WriteComponentKey` → `Finish`. 처리기가 판·설정·자기 byte를 직접 넣으므로 쿠커가 빠뜨려도 낡은 byte를 쓰지 않는다. 쿠커는 그 밖의 입력(이웃 hash와 없음 표지, 읽는 노드 리플렉션 값, 읽는 에셋마다의 지문)을 쓴다. 키는 `context.nuggets`가 있을 때만 만든다. 키 쓰기 실패(쿠커 오류·writer 실패)는 쿠커 실패와 같다(Error 로그, 처리기 진단 — 키 함수는 context가 없다, detail = 행 색인).
  - 값은 하나(id 0 = 쿠킹 byte)다. 빈 byte도 값이다(쿠커가 빈 `out`을 낸 행 — 적중이면 그 행은 쿠킹 패키지에 없다). 적중 값의 꼴이 다르면(값 수가 1이 아님·id가 0이 아님·`MaxLevelBodyBytes` 초과) `Reject`하고 미적중으로 다룬다(Warning).
  - 조회 실패(`failed`)는 required면 그 오류로 실패(진단 code None·detail 행 색인·Error 로그), 아니면 Warning 뒤 쿠킹한다. `Reject` 실패도 같다.
  - 미적중이면 쿠킹하고, 쿠킹 패키지를 다 쓴 뒤(`StoreLevelComponentNuggets` — `Cook` 끝) 행 순으로 쿠킹 byte를 옮겨 Put한다(사운드와 같다 — 사본이 없어 큰 지형 행도 최고 메모리가 늘지 않는다. 캐시 allocator가 다르면 Put이 한 번 복사한다). 쓰기가 실패하면 넣지 않는다. 그래서 같은 쿠킹 안의 같은 키 두 행은 둘 다 쿠킹한다(둘째 Put은 `Exists`). Put 실패는 required면 그 오류로 실패하고, 아니면 Warning이며 결과 byte는 같다. `Conflict`(같은 키에 다른 값 — 쿠커 결정성 결함이나 키에 빠진 입력)는 `verifyNuggets`면 `NuggetMismatch`(`InvalidArgument`·Error 로그), 아니면 Warning이다(머티리얼은 verify에서만 실패 — 같다, 사운드는 Warning 진단 — 레벨은 진단 칸이 실패용이라 로그만).
  - `verifyNuggets`이고 적중이면 쿠커를 다시 부르고 byte를 대조한다. 다르면 쿠킹 실패 — 진단 `NuggetMismatch`·오류 `InvalidArgument`(처리기 공통 — `CookContext::verifyNuggets`)·detail 행 색인·Error 로그다. 같으면 다시 만든 byte를 쓴다.
  - 적중이면 쿠커를 부르지 않는다. 진단 비우기·byte 상한(`CapacityExceeded`)·빈 byte 규칙은 적중 byte에도 그대로다. 적중 byte는 캐시가 돌려준 버퍼를 옮겨 받으므로 배치가 끝날 때까지 캐시 allocator 메모리다.
  - 처리기 판은 올리지 않는다(쿠킹 출력 의미가 같다 — 너겟은 같은 byte를 다시 쓰는 길이다).

## 7.6 런타임 로드 — 쿠킹 데이터 hook

- 타입 hook `Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept`를 둔다(ObjectRuntime `<Object/CookedLevelData.h>` — 모든 빌드).
  - MetaCompiler가 `NativeEditData` hook과 같은 방식(이름 찾기가 기반 체인의 가장 가까운 선언, `GeneratedType` 안이라 private hook도 본다)으로 함수표 칸 `RuntimeTypeOps::readCookedLevelData`(모든 빌드의 칸 — `editHooks` 밖)에 싣는다. 파생의 생성 코드도 기반 hook(private 포함)을 찾아 자기 칸을 채운다(같은 hook을 부르는 thunk). 빈 칸(손 함수표·오버로드 묶음)은 등록이 기반 레코드에서 물려받는다.
  - 이름이 같은데 모양(반환·매개변수 참조·noexcept)이 계약과 다르면 `RMC2907` 문구의 생성 `static_assert`다(메타 컴파일러의 생성 코드 검증 `RMC3000` 안에 나온다 — `RMC2906`과 같은 방식).
    - 감지는 둘 중 하나다. 그 이름의 보이는 선언이 하나뿐이거나(주소를 얻을 수 있다), reader를 참조로 넘기는 호출이 된다. reader는 복사·이동이 없어서 값 매개변수 hook은 호출로 잡히지 않는다. 그래서 선언 하나는 주소로 본다.
    - 그래서 값 매개변수·다른 매개변수 형식 하나·static 선언도 `RMC2907`이다. 파생이 다른 모양 선언 하나로 기반 hook 이름을 가려도 `RMC2907`이다(기반 hook이 파생 객체에서 조용히 돌지 않게).
    - 계약 형식이 없는 오버로드 묶음(이름만 같은 함수 여럿)은 hook이 아니다. 칸은 비고, 등록이 기반 hook을 물려준다.
  - reader `CookedLevelDataReader`는 byte(`Bytes()` — hook 동안만 유효)를 준다. 쿠킹 byte의 판 번호는 쿠커와 hook이 함께 정한다(쿠커 판이 바뀌면 처리기 판·행 너겟 키가 바뀌어 옛 쿠킹 byte가 남지 않는다).
  - 노드 하나용 `ReadNodeCookedLevelData(registry, access, node, bytes)`(hook 없음 `NotFound`, 타입 조회·Resolve 오류, hook 오류 그대로와 Error 로그)를 둔다.
  - hook 유무는 둘이다. 노드 handle로 보는 `HasCookedLevelData(registry, access, node)`(로더·대조)와 타입으로 보는 `TypeHasCookedLevelData(types, type)`(쿠커가 실리지 않을 형을 거르는 7.4절 순서 3 — 등록되지 않은 형 `NotFound`).
  - 로그: hook 없음 `NotFound`와 타입 조회 오류(낡은 handle 등)는 로그 없이 돌려준다. 호출자가 행 키와 함께 알리고 바꾼다(쿠킹: 등록되지 않은 형은 "hook 없음"이 아니라 쿠킹 실패, 로드: `CorruptData`). Resolve 오류와 hook 오류는 형 이름·handle과 Error 로그다. hook은 노드 함수가 연 접근 범위 안에서 불린다.
  - hook은 객체 밖에 부작용을 두지 않는다. 같은 레벨의 뒤 행 hook이나 편입 검사가 실패하면 레벨 편입이 취소되고, 이미 읽은 객체도 GC로 간다(7.6절 편입 콜백 변경).
- **편입 콜백 변경**(LevelAssets — TNR13b): `LevelBodyLoaded::function`이 `Result<void>`를 돌려주게 바꾼다.
  - 실패하면 `AdoptLevelBody`가 `World::AdoptLevel`을 부르지 않고 그 오류로 멈춘다. 만든 객체는 쿠킹 본문 검사 위반 때처럼 장부 밖에 남아 GC가 회수한다(root를 놓는다).
  - 기존 사용처(Tryout 복제 `TryoutLevelCopy`)는 지금처럼 자기 실패를 기록하고 성공을 돌려준다(동작 그대로).
- **`LevelLoader`**(3.3절):
  - 읽기: 본문 읽기와 같은 단계에서 행 byte를 읽는다. sidecar면 행마다 `OpenStreamedBulk`이고, 패키지 안이면 `Package::BulkBytes`다. 읽기 handle은 본문·navigation 고정 칸 옆에 행 handle 배열을 두고, 취소·종료·대기 경로가 모두 돈다(본문 읽기와 같은 완료 표지 규칙).
  - 풀기: worker 검증 task에서 `ValidateWorldBody` 다음에 한다. Game 스레드 프레임을 막지 않는다. worker가 없는 호스트는 `OnTick` 안에서 한다.
  - 적용: `AdoptLevelBody`의 `LevelBodyLoaded` 콜백(Commit 뒤·`AdoptLevel` 전 — `WorldBodyPrepare`는 Commit 전 클러스터 가입이라 그 자리가 아니다)에서 행마다 노드를 찾고(7.2절) `ReadNodeCookedLevelData`를 부른다.
  - 행 버퍼는 편입 뒤 놓는다. 최고 메모리는 본문 byte에 행 stored·raw 합을 더한 것이다(stored는 풀기 뒤 놓는다). 상주 메모리는 hook이 옮긴 형의 상태뿐이고 행 byte는 상주하지 않는다(sidecar 본문과 같다).
- **오류**:
  - 노드 없음·타입 다름·hook 없음·키 중복은 `CorruptData`다(로드 callback은 `ErrorCode`를 받는다 — 진단 `CorruptPackage`에 해당). 쿠커가 같은 쿠킹의 노드로 만든 행이라 어긋나면 손상이다.
  - 예외는 LP9다. 로더는 모르는 타입을 건너뛴다(`skipUnknownTypes`). Stage가 건너뛴 노드가 있으면, 행 `type`이 등록되지 않았거나 그 행의 노드를 찾지 못할 때(소유 Actor나 경로 중간 객체가 모르는 형으로 빠졌을 수 있다) 그 행은 버리고 Warning(행 키·타입)을 남긴다. 레벨 로드는 계속한다(LP9 — 모르는 타입 Actor를 빼고 편입하는 것과 같다). 버린 수는 `LoadedLevel::SkippedObjects()` 옆 `SkippedComponentData()`로 보인다.
  - bulk 읽기·풀기 오류와 hook 오류(형이 빈 상태로 둔다)는 그 오류다.
  - 모두 레벨 로드 실패이고 callback이 그 오류를 받는다. 쿠킹 데이터가 없는 지형은 그릴 수도 충돌할 수도 없으므로 조용히 편입하지 않는다(LP-D23).
- 같은 레벨을 레벨 인스턴스 둘로 읽으면 행도 편입마다 다시 읽는다(본문과 같다 — 3.3절).
- 텍스처 스트리밍(Terrain TNR3)이 생기면 지형 mip은 행 byte 대신 별도 스트리밍 payload로 옮긴다. 그때 이 절에 행 안 선택 payload 자리를 정한다.
- **세부(TNR13b3)**:
  - `LevelBodyLoaded::function`은 `Result<void> (*)(void* user, ObjectHandle level) noexcept`다. 실패하면 `AdoptLevelBody`가 그 오류를 돌려준다(`AdoptLevel`·배치 펼치기·navigation 편입 없음 — root를 놓아 GC가 회수한다). 에디터 열기(`OpenLevel` 행 대조)와 Tryout 복제는 자기 실패를 기록하고 성공을 돌려준다.
  - 로더 `StartRead`는 LevelAsset 필드를 읽을 때 `componentData` 사본을 두고 `CheckLevelComponentDataTable`로 검사한다(위반은 `CorruptData` — 키 중복·정렬·상한, 로드 실패). 행마다 읽기 칸 하나(stream·handle·완료 표지·buffer·stored·decoded·bytes)를 둔다. 빈 `data`는 0 byte다.
    - sidecar 행은 `OpenStreamedBulk`·`Read`로 본문·navigation 읽기와 함께 건다. 패키지 안 행은 `Package::BulkBytes` span이다(lease가 쥐는 동안 바뀌지 않는다). 범위 IO가 없어 sidecar 행을 읽을 수 없으면 본문과 같은 Error 로그다.
    - `Reading` 단계는 모든 행 읽기가 끝날 때까지 기다린다. 취소는 걸린 행 읽기를 모두 취소하고, 종료는 취소 뒤 완료를 기다린다(`Quiet`도 행 읽기를 본다). 행 읽기 오류는 행 색인·키와 Error 로그 뒤 로드 실패(그 오류)다.
  - 풀기(`DecodeWorldBodyBytes` — 행 `codec`·`rawBytes`, 상한 `MaxLevelBodyBytes`)는 검증과 같은 곳에서 `ValidateWorldBody` 다음에 한다(worker task 또는 inline). 실패는 행 색인과 Error 로그 뒤 그 오류다. Zstd 행은 푼 뒤 읽기 buffer를 놓는다.
  - 적용은 `FinishAdopt`가 넘기는 `LevelBodyLoaded`다(private `LevelLoaderComponentData.h`의 `ApplyLoadedLevelComponentData(world, level, asset, rows, bytes, skippedNodes, skippedRows)`). Level의 Actor 표를 한 번 만들고 행마다(키 순):
    - 건너뛴 노드가 있고(`skippedNodes` > 0) 행 `type`이 등록되지 않았거나(`NotFound` — 다른 형 조회 오류는 `CorruptData`) 노드를 찾지 못하면(소유 Actor나 경로 중간 객체가 빠졌을 수 있다) 버림 Warning(키·형)과 `skippedRows` + 1이다. 건너뛴 노드가 없으면 같은 상태도 아래 오류다. 에디터 열기 대조(7.3절)는 경로 중간 객체가 빠진 행을 대조 실패(읽기 전용)로 두지만, 런타임은 읽기 전용으로 열 수 없으므로 레벨을 막지 않고 버린다.
    - 노드 없음·노드 형 다름·hook 없음(`ReadNodeCookedLevelData`의 `NotFound`)·타입 조회 오류는 `CorruptData`(Error 로그 — 레벨·행·키·형)다. 쿠커가 같은 쿠킹의 노드로 만든 행이라 어긋나면 손상이다.
    - hook 오류와 Resolve 오류는 그 오류다(노드 함수가 Error 로그를 남긴다).
  - 버린 행 수는 `LoadedLevel::SkippedComponentData()`와 `LevelLoaderStats::skippedComponentData`(누적)다. Zstd 행의 읽기 buffer는 풀기 뒤 용량째 놓고(`Reset`), 나머지 행 buffer는 편입 뒤(성공·실패 모두) 놓는다.
  - 실패(`Fail`)는 걸린 본문·navigation·행 읽기를 모두 취소한다(완료 callback은 오고 `Quiet`가 그 뒤 거둔다 — 실패한 레벨을 위해 행을 끝까지 읽지 않는다).
  - 검증 중(Validating)에는 worker가 행 칸의 buffer·stored·decoded·bytes를 쓴다. Game 쪽은 검증이 끝나기 전에 그 칸을 건드리지 않는다(`Quiet`·`Cancel`·`Deinitialize`는 read·완료 표지만 본다).

## 7.7 복제·Tryout·이동

- 레벨 복제(4.2절 LP-D10)와 그룹 복제(`LevelGroupDuplicate` — Prefab 16.39절)는 본문의 Actor `entityGuid`를 `DeriveGuid`로 바꾼다. 같은 변환으로 행 `entity`도 바꾸고 다시 정렬한다(`subPath`·byte는 그대로).
- Tryout 레벨 사본(`TryoutLevelCopy`)·구조 스냅샷은 이 표를 쓰지 않는다. 편집 World 객체의 native 편집 데이터를 NativeEditData 블록으로 옮긴다(Strata 40.6·40.8절).
- 패키지 이동·이름 바꾸기는 bulk를 그대로 옮긴다(키가 패키지 경로와 무관하다).

## 7.8 단계·시험

모든 단계는 시험 fixture 타입으로 본다(지형 없이 — NativeEditData fixture `WorldTestFixtures/NativeEditDataFixture.h`, LevelAssetsEditor·LevelAssets 시험 그룹). 지형 TN2e는 TNR13a 뒤, TN12는 TNR13b·c 뒤다.

### TNR13a — 형식과 에디터 저장·열기(끝)

**내용**:
- `LevelComponentData`·`componentData`(ids add)
- 찾기 함수를 `LevelAssets/LevelEntityLookup.h`로 옮김
- NativeEditData `LevelSave`와 노드 하나용 함수 둘
- `SaveLevel` staging(키·hash 재사용·0 byte 빈 ref·버린 키·Actor 밖 hook 거부·펼친 객체 Warning)
- `SaveLevelCopy` 행 바꿔 쓰기·`UnstageBulk`
- `OpenLevel` 적용(편입 전 콜백·`failedComponentData`·읽기 전용 규칙·LP9·행 없음 Info)
- `DropLevelComponentData`·`level-data-drop`
- 복제·그룹 복제의 `entity` 다시 매기기
- 형식 오류 `CorruptPackage`

**시험** `LevelEditing_ComponentData*`:
- 저장·다시 열기
  - byte 일치(Actor 자신·AddComponent·선언 subobject 경로)
  - 0 byte 행
  - 지운 Component 행 제거
- 저장 재사용과 거부
  - 바뀌지 않은 행의 bulk 재사용(StageBulk 호출 수·writer 저장 byte 복사)
  - 저장(Save) 실패 뒤 다음 저장이 둔 행을 이어 씀(쓰기 실패면 둔 본문·행·navigation bulk를 뗀다)
  - Actor 밖 hook 노드 저장 거부
  - 펼친 객체 Warning
  - hook 쓰기 실패 때 저장 거부·dirty 아님
- 사본·자동 저장: 새 행이 실리고 `LevelAsset`은 그대로이며 unstage됨(사본 쓰기 실패도)
- 열기 대조
  - 실패마다 Warning·`failedComponentData`·읽기 전용(노드 없음·타입 다름·hook 없음·잘린 bulk·hook 실패)
  - 행 없음은 Info만
  - LP9 건너뛴 노드 행
  - 편입 전 적용(등록 hook이 데이터를 봄)
- 형식 오류: 키 중복·정렬 위반·상한(행 수·행 byte) `CorruptPackage`·`CapacityExceeded`
- 타입 다른 행 버리기(API·명령) 뒤 저장 가능, 읽기 전용 집합은 Close 뒤, 저장 실패는 메모리 되돌림
- 복제·그룹 복제의 entity 변환

**구현한 시험**(LevelAssetsEditor `LevelComponentDataTests.cpp`·`LevelCookTests.cpp`, AssetCommandlets `LevelDataCommandletTests.cpp`, ObjectRuntime `NativeEditDataTests.cpp`):
- `LevelEditing_ComponentDataSaveOpen`: 행 넷(AddComponent·0 byte Component·Actor 자신·Component 아래 Inner)의 키·형·크기·빈 ref, 새 집합으로 열면 같은 byte·read hook 한 번·등록 전·용도 `LevelSave`. 다시 저장하면 바뀌지 않은 행은 같은 `data` ref(다시 staging하지 않음 — writer가 저장 byte를 옮긴다), 바뀐 행은 새 ref·hash, 지운 Component 행과 그 bulk가 빠진다(저장소 수 = 본문 + 행).
- `LevelEditing_ComponentDataSaveRefusals`: hook 쓰기 오류 그대로, Level 아래 Inner를 가리키는 hook 노드 `InvalidArgument`(Error 로그), 둘 다 saves·세대·dirty·행 그대로. 펼친 목록 Actor는 Warning 하나·행 없음.
- `LevelEditing_ComponentDataLevelCopy`: 사본에 바뀐 byte, 레벨 에셋 행·저장소 수·saves·세대 그대로(사본 쓰기 실패 `InvalidArgument`도), 사본을 연 집합이 바뀐 byte를 읽는다.
- `LevelEditing_ComponentDataSaveFailureReuse`: 잡지 않은 잠금으로 저장 실패 뒤 다시 저장하면 바뀐 행이 실패 때 둔 같은 ref, 저장소 수 = 본문 + 0 byte 아닌 행.
- `LevelEditing_ComponentDataDeclaredSubobject`: 선언 subobject Component 행(경로 `part`) 저장·새 집합 열기에서 같은 byte·등록 전.
- `LevelEditing_ComponentDataOpenMismatch`: 노드 없음(경로·Actor)·타입 다름·read hook 없음·bulk 없음·건너뛴 노드 없이 등록되지 않은 형·hook 거부는 행마다 Warning·`failedComponentData` 1·읽기 전용, 행 없음은 Info만.
- `LevelEditing_ComponentDataSkippedNodes`: fixture 형 없는 World로 열면 건너뛰기로 읽기 전용, 행은 대조하지 않음(등록되지 않은 형 Info, 소유 Actor가 건너뛰어졌을 수 있는 행 Info), 실패 0. fixture 형 없는 집합의 찾기는 버릴 행 없음·`unchecked` = 행 수.
- `LevelEditing_ComponentDataFormat`: 표 검사(순서·같은 키·codec·크기 기록·행 byte 상한 경계·행 수 상한), 깨진 표 패키지의 열기·대조 `CorruptData`/`CorruptPackage`(편입 없음).
- `LevelEditing_ComponentDataDropMismatched`: 찾기(키 순·`unchecked` 0), 읽기 전용 집합 거부, 빈 키·같은 키 둘·없는 키 거부와 무변경, 버린 뒤 다시 열면 읽기 전용 아님·Info, 저장하면 행이 다시 생긴다.
- `LevelEditing_ComponentDataDropAfterClose`: 읽기 전용으로 연 집합에서 거부, World를 닫고 `Close`한 뒤 찾기·버리기, 다시 열면 읽기 전용 아님.
- `LevelEditing_ComponentDataDropSaveFailure`: 다른 집합이 먼저 저장해 버리기 저장이 `StaleHandle`(`ExternalModification`)이면 메모리 행 수·dirty·saves가 그대로이고 찾기가 같은 행을 다시 준다.
- `LevelEditing_ComponentDataDuplicate`: 복제·묶음 복제 사본 행 entity = `DeriveGuid(DuplicatedEntityDomain, 사본 id, 옛 값)`·키 순·같은 내용, 사본을 열면 같은 byte.
- `LevelCook_ComponentDataNotCooked`: 쿠커가 없으면 쿠킹 패키지 bulk는 본문 하나, 형마다 Info, 에디터 행 그대로(TNR13b2 뒤에도 같다).
- `LevelDataDropCommand_UsageAndTargets`: 사용법 위반 2·도움말 0·대상 해석 실패·레벨 아닌 패키지 1.
- `LevelDataDropCommand_DropsRows`: 등록되지 않은 형의 행 둘을 가진 레벨에서 `--entity=`·`--path=`가 하나를, `--mismatched`가 남은 하나를 버린다(행 줄·끝 줄·0), 버린 행 다시 지정 `NotFound` 1, 버릴 행이 없으면 그 줄과 0.
- `NativeEditData_NodeFunctions*`: 노드 함수 왕복·hook 없음 `NotFound`·실패 때 out 되돌림.
- 시험하지 않은 것: 저장 쪽 `CapacityExceeded`(행 byte 1 GiB·행 100만 — 시험 크기 밖). 같은 상한의 형식 검사는 `LevelEditing_ComponentDataFormat`이 본다.

### TNR13b — 쿠킹·로드

세 묶음으로 나눠 커밋한다(각각 빌드·시험·리뷰).
- **TNR13b1** — `ReadCookedLevelData` hook: ObjectRuntime 형식·칸·물려받기·노드 함수, MetaCompiler 감지·`RMC2907`, 시험 fixture.
- **TNR13b2** — 쿠커·처리기: `LevelComponentDataCooker`·등록·`RecodeLevelBodyCooked` 콜백·행 쿠킹·sidecar·처리기 판 4.
- **TNR13b3** — 로드: `LevelBodyLoaded`가 `Result`, `LevelLoader` 행 읽기·풀기·적용·오류·LP9.

**내용**:
- `LevelComponentDataCooker`·`AddComponentDataCooker`(base 사슬 찾기)
- `RecodeLevelBodyCooked` 콜백
- Cooked 본문 노드만 쿠킹
- 쿠커 타입에 런타임 hook이 없으면 쿠킹 실패
- 쿠커 없는 타입 행 버림(Info)
- sidecar·codec·서버 프로필 패키지 안
- 처리기 판 4
- `ReadCookedLevelData` hook(ObjectRuntime·MetaCompiler·RMC·물려받기)
- `LevelBodyLoaded`가 `Result`를 돌려줌
- `LevelLoader` 행 읽기(handle 배열·취소·종료)·worker 풀기·적용·오류·LP9 행 버림

**시험**:
- 쿠킹 결정성(두 번 같은 byte)
- 행 쿠킹 결과 로드 왕복(편입 전 hook)
- 쿠커 오류 진단
- Cooked 본문에 실리지 않은 노드의 행 없음(EditorOnly 클래스·EditorOnly 필드로만 닿음)
- 파생 타입이 base 쿠커로 쿠킹됨
- 쿠커 타입에 런타임 hook 없음 → 쿠킹 `Unsupported`
- 쿠커 없는 타입 Info·행 없음
- Zstd·None codec·서버 프로필
- 로드 오류 넷 `CorruptPackage`
- LP9로 빠진 Actor의 행 → 로드 성공·Warning·`SkippedComponentData`
- hook 오류 전파와 편입 안 됨(장부에 없음·GC 회수)
- 레벨 인스턴스 둘
- 행 여러 개 읽는 중 취소·종료
- hook 서명 RMC
- Tryout 콜백 동작 그대로

**구현한 시험(TNR13b2 — LevelAssetsEditor `LevelComponentCookTests.cpp`, fixture `WorldTestFixtures/CookedComponentFixture.h`)**:
- `LevelCook_ComponentDataCooked`: 쿠커 형 행과 그 파생 행이 쿠킹되고(파생은 base 쿠커 — 입력 `cookerType`), EditorOnly 클래스 행·EditorOnly Actor 아래 행·EditorOnly 필드로만 닿는 Inner 행(쿠커가 걸려 있어도)은 버림 Info 한 줄, 쿠커 없는 형(행 둘)은 Info 하나, 빈 쿠킹 byte는 행 없음, 입력(행 표·`Find`·임시 Registry 노드 형·비워진 진단). 쿠킹 패키지를 새 Registry로 다시 읽으면 행 키 순·형·hash(쿠킹 byte BLAKE3)·codec·`rawBytes`·배치·byte가 맞다(sidecar Zstd·sidecar None·서버 프로필 패키지 안). 다시 쿠킹하면 패키지·sidecar byte가 같고, 읽을 때마다 같은 버퍼를 다시 쓰는 bulk 원본으로도 같다(에디터 본문 span 수명). 에디터 행은 그대로다.
- `LevelCook_ComponentDataCookerDiagnostics`: 쿠커가 둔 진단(error·related) 유지, 진단 없는 실패는 처리기 진단(code None·related 없음), code만 둔 실패는 그 code에 error를 맞춤 — 모두 asset = 레벨·detail = 행 색인·Error 로그 하나. 진단을 두고 성공한 쿠커 뒤에는 진단이 비워져 쿠킹이 성공한다.
- `LevelCook_ComponentDataRefusals`: 쿠커 형에 런타임 hook 없음 `Unsupported`(detail — `Component`에 건 쿠커가 두 단 위에서 걸린 경우도), base와 파생 모두 쿠커면 파생 쿠커, 실린 노드의 형 다름과 고아 행(entity 없음·경로 없음)과 행 읽기 실패는 `CorruptData`·진단 `CorruptPackage`(detail 행 색인·Error 로그 하나), 표 위반은 진단 `CorruptPackage`(detail `LevelComponentDataNoRow`), Strip된 노드의 행은 형이 달라도 버림, 쿠커가 하나도 없으면 형 다름·읽기 실패가 있어도 쿠킹된다(행을 읽지 않음). 고친 값을 되돌리면 다시 쿠킹된다.
- `LevelCook_ComponentDataCookerKey`: 등록(0 형 `InvalidArgument`·같은 형 `AlreadyExists`), cookKey가 쿠커 유무·`WriteLevelKey` 판에 반응하고 되돌리면 같으며 등록 순서와 무관하고(TypeId 순), `WriteLevelKey` 오류는 키 유도 오류다.
- 시험하지 않은 것: 쿠킹 byte 상한 초과 `CapacityExceeded`(1 GiB — 시험 크기 밖).

**구현한 시험(TNR13b3 — LevelAssets `LevelLoaderComponentDataTests.cpp`, LevelAssetsEditor `LevelLoaderTests.cpp`)**:
- `LevelLoaderComponentData_AppliesRows`: 행 byte가 노드 hook에 간다(파생은 기반 hook), 행 없음은 아무 일 없음, bytes 수가 다르면 `InvalidArgument`(hook 안 부름).
- `LevelLoaderComponentData_Refusals`: 노드 없음(경로·entity — 건너뛴 노드 없음)·노드 형 다름·등록되지 않은 형(건너뛴 노드 없음)·hook 없음은 `CorruptData`, hook 오류는 그 오류이고 첫 실패에서 멈춘다.
- `LevelLoaderComponentData_SkipsRowsOfSkippedNodes`: 건너뛴 노드가 있으면 모르는 형·소유 Actor 없는 행·경로 중간 객체가 없는 행을 버리고(`skippedRows`) 나머지는 적용한다. 그래도 노드 형 다름은 `CorruptData`다.
- `LevelLoader_AppliesCookedComponentData`: sidecar Zstd(검증 inline)·서버 프로필(패키지 안·worker 검증)·sidecar None(worker 검증)에서 두 Component가 편입 전(등록 전)에 쿠킹 byte를 한 번 받고(파생은 기반 hook), 레벨 인스턴스 둘이 각자 받는다. `SkippedComponentData` 0.
- `LevelLoader_CookedComponentDataHookFailure`: hook 오류는 로드 실패 `CorruptData`이고 편입하지 않는다(navigation 편입 없음).
- `LevelLoader_CookedComponentDataReadsCancelAndShutdown`: 본문·행 sidecar 읽기(셋)를 함께 기다리고(하나만 끝나면 편입 없음), 걸린 동안 취소하면 모든 읽기가 취소되고 callback이 없으며, 걸린 동안 World를 끝내면 읽기를 모두 취소·완료한 뒤 ShuttingDown 한 번이다(gate `completeOnCancel` — 취소 완료를 실제 IO처럼 별도 스레드에서 보낸다. Cancel 안에서 끝내면 StreamedBulk 취소 핀과 자기 교착이다).
- `LevelLoader_CookedComponentDataReadError`: 행 sidecar 읽기 오류는 다른 읽기를 기다린 뒤 로드 실패 그 오류이고 편입하지 않는다.
- `LevelLoader_CookedComponentDataCancelWhileValidating`: worker 검증·행 풀기 중 취소는 callback 없음, 검증 끝 뒤 거둬짐.
- 기존 사용처: `LevelBody_*`·`WorldBody_*`(편입 전 콜백 기록 — 성공 반환), `TryoutLevelCopy_*`, `LevelEditing_ComponentData*` 그대로 통과.
- 시험하지 않은 것: 로더 끝단의 LP9 행 버림(모르는 형이 있는 쿠킹 패키지를 같은 시험 등록으로 만들 수 없다 — 적용 함수 시험이 본다).

### TNR13c — 행 너겟

**내용**: 키(`WriteComponentKey`)·적중·넣기·`verifyNuggets`.

**시험**:
- 바뀌지 않은 행 적중(쿠커 호출 0)
- 자기 byte·이웃 byte 변경 때 그 행과 이웃만 다시 쿠킹
- 이웃 없음 → 있음 변경 때 다시 쿠킹
- 쿠커 판·프로필 설정 변경 때 전부 놓침
- 의존 에셋(머티리얼) 변경 때 레벨과 그 에셋을 키에 쓴 행만 다시 쿠킹
- verify 불일치 `NuggetMismatch`
- 너겟 넣기 실패 Warning에도 같은 byte
- 너겟 없는 호스트 같은 byte

**시험 세부**(`LevelComponentNuggetTests.cpp` — 처리기 `Cook`을 직접 부른다. 시험 쿠커는 payload 첫 byte를 행 번호, 둘째를 이웃 번호(0 = 없음), 셋째가 있으면 의존 에셋을 키에 쓰는 행으로 읽는다. 이웃 byte·있음 표지·의존 지문을 키와 쿠킹 byte에 같이 쓴다):
- `LevelComponentNugget_HitsUnchangedRows`: 같은 레벨 두 번째 쿠킹은 쿠커 호출 0이고 쿠킹 패키지 byte가 첫 쿠킹·너겟 없는 쿠킹과 같다(빈 byte 행 포함).
- `LevelComponentNugget_EditsRecookOnlyAffectedRows`: 한 행 payload를 고치면 그 행과 그것을 이웃으로 쓰는 행만 다시 쿠킹, 없던 이웃 번호의 행을 더하면 그 이웃을 기다리던 행(과 새 행)만 다시 쿠킹.
- `LevelComponentNugget_KeyInputsMissEverything`: 쿠커 판(`WriteComponentKey`에 쓰는 값)·`profileSettings`를 바꾸면 모든 행이 놓친다.
- `LevelComponentNugget_DependencyRecooksItsRows`: 의존 에셋(두 번째 레벨 패키지)을 다시 저장하면 그 지문을 키에 쓴 행만 다시 쿠킹.
- `LevelComponentNugget_KeyInputsMissEverything`은 `WriteLevelKey`에만 쓰는 쿠커 설정 변경도 모든 행을 놓치게 하는지 본다(처리기가 그 출력을 행 키에 넣는다).
- `LevelComponentNugget_VerifyAndFailures`: verify 같은 byte 통과(빈 byte 행 포함)·다른 byte `NuggetMismatch`(detail 행 색인)·빈 byte 적중인데 쿠커가 byte를 내면 `NuggetMismatch`, 키 쓰기 실패, 꼴이 다른 적중 값(값 둘·id 1) `Reject` 뒤 다시 쿠킹.
- `LevelComponentNugget_PutFailures`: Put 실패(쓰기 오류 파일 시스템) Warning과 같은 byte·required면 실패.
- `LevelComponentNugget_CacheFailures`: 조회 실패(읽기 오류) Warning 뒤 쿠킹·required면 실패, `Reject` 실패(지우기 오류) Warning 뒤 쿠킹·required면 실패, 같은 세션이 넣은 꼴이 다른 값은 `Reject`가 치우지 않아 Put이 `Conflict` — 아니면 Warning·verify면 `NuggetMismatch`.
- 시험하지 않은 것: 적중 값이 `MaxLevelBodyBytes`를 넘는 꼴(상한 크기 값을 만들어야 한다 — 같은 갈래의 다른 두 꼴이 본다).
