# 레벨 패키지 — 2. 패키지 형식

[목차](README.ko.md)

## 2.1 패키지와 대표 에셋

레벨 패키지는 새 섹션이 없는 일반 A1 패키지(AS 5절)다. 대표 에셋은 `LevelAsset` 하나이고 다른 export는 없다. Level·Actor·Component는 export가 아니라 `LevelAsset.body`의 값이다(LP-D1 — 프리팹 패키지와 같은 방식, Prefab 3.6절).

- 위치: 새 런타임 모듈 `LevelAssets`(`Engine/Source/Runtime/LevelAssets` — AudioAssets·PhysicsAssets와 같은 꼴). World·AssetRuntime·ObjectSerialization·EngineAssets(`LevelLoader`가 EngineAssets Subsystem의 `AssetManager`를 쓴다 — WorldIntegration과 같은 꼴)에 의존한다. World는 이 모듈에 의존하지 않는다(엔진 런타임 3절 의존 방향 — World는 ObjectSerialization을 모른다).
- 클래스: `ROCKS_CLASS() class LevelAsset : public Asset`(WorldOnly가 아니다 — 에셋 Registry에 산다). 새 필드마다 `ids add --field`, 새 struct는 `ids add --type`(RMC2100).
- PrimaryAsset 타입 이름은 `Level`이다(UE `Map` — `AssetManager.cpp:634`. Rocks 이름을 쓴다).
- AssetIndex 태그(에디터 저장 hook): `Level.Objects`(본문 노드 수), `Level.Actors`(Actor 수). 레벨 브라우저·검색용이고 정체성이 아니다.

## 2.2 `LevelAsset` 필드

"World 데이터를 값으로 담는 패키지"의 공용 방식이다. 프리팹 패키지도 같은 칸을 쓴다(5.4절 — Prefab 3.6절 개정, LP-D2).

| 필드 | 형식 | 내용 |
|---|---|---|
| `body` | `BulkDataRef` | 레벨 본문 — graph v2 byte(2.3절). 에디터 패키지는 패키지 안 bulk(Zstd), 쿠킹 패키지는 프로필이 sidecar를 만들면 sidecar, 아니면(서버 프로필 — AS 20절) 패키지 안 bulk(3.4절) |
| `bodyTypes` | `Array<WorldBodyType>` | 본문 노드 타입 지문 표(2.5절) |
| `bodySubobjects` | `Array<WorldBodySubobject>` | 본문의 선언 subobject 노드가 기준으로 쓰는 subobject 기본값 지문 표(2.5절) |
| `assetReferences` | `ObjectRefArray<Object>` | 본문 Soft 값 가운데 함께 읽을 대상(2.4절) — 패키지 import라 Hard 의존(Sparks 클래스는 의존이 아니다 — 3.7절) |
| `editorAssetReferences` | `ROCKS_PROPERTY(EditorOnly) ObjectRefArray<Object>` | EditorOnly에서만 쓰는 대상(2.4절) — EditorOnly 의존(쿠킹 폐포에 들어가지 않는다) |
| `softReferences` | `Array<SoftObjectRef<Object>>` | 함께 읽지 않는 대상(다른 레벨, `LazyLoad` 필드 값) — Soft 의존 |
| `entityLevels` | `Array<LevelEntityLevel>` | 다른 Level을 가리키는 `SoftEntityId` 값의 대상 레벨 표(4.4절) — 안의 `SoftObjectRef`가 Soft 의존 |
| `objectCount` | `uint32` | 본문 노드 수(로드 전 예산·태그·진단 — NodeTable과 다르면 `CorruptPackage`) |
| `actorCount` | `uint32` | Level `actors`의 Actor 수(태그·진단 — 본문과 다르면 `CorruptPackage`) |
| `lightingData` | `SoftObjectRef<LevelLightingData>` | 레벨 조명 자료(Ignis 14.6.7절 IGD25 — UE `ULevel::MapBuildData`). Soft 의존이라 쿠킹 폐포에는 들어가지만 자료가 없거나 손상돼도 레벨 적재는 실패하지 않는다. 굽기 게시(Ignis IG7)만 바꾼다. 스트리밍 레벨의 쿠킹 패키지에서는 비어 있다 |
| `lightingPart`·`lightingCodec`·`lightingRawBytes`·`lightingTextures`·`lightingBulk` | Ignis 14.17.4절 | 스트리밍 레벨의 쿠킹 패키지에만 있다. 늘 읽는 Actor의 구운 조명과 레벨 전체의 광원·거친 볼륨이다. 셀의 몫(고운 볼륨 벽돌 포함)은 `streamingCells`에 있다 |

```cpp
ROCKS_STRUCT()
struct WorldBodyType {
    ROCKS_PROPERTY() Guid type;                 // 노드 TypeId
    ROCKS_PROPERTY() uint32 schemaVersion;      // 저장 당시 스키마 버전(노드 Record의 version과 같다)
    ROCKS_PROPERTY() ContentHash classDefaults; // 저장 구성의 클래스 기본값 레코드 지문(없는 타입은 0)
};

ROCKS_STRUCT()
struct WorldBodySubobject {
    ROCKS_PROPERTY() Guid owner;                // 소유 클래스 TypeId
    ROCKS_PROPERTY() Guid subobject;            // SubobjectGuid
    ROCKS_PROPERTY() ContentHash defaults;      // 저장 구성의 subobject 기본값 레코드 지문
};

ROCKS_STRUCT()
struct LevelEntityLevel {
    ROCKS_PROPERTY() Guid entity;                       // 본문 SoftEntityId 값의 entity(다른 Level 값)
    ROCKS_PROPERTY() SoftObjectRef<LevelAsset> level;   // 그 대상이 속한 레벨
};
```

- 모든 필드는 `ReadOnly`다(경로로 바꾸지 않는다 — 저장 단계만 쓴다, 3.2절).
- **조명 자료 패키지**(개정 20, Ignis 14.6.4절): 조명 자료는 `<레벨>_LightingData` 패키지(대표 에셋 `LevelLightingData`)이고 atlas 텍스처는 `<레벨>_LightingData_<종류><n>` `Texture2D` 패키지다(종류 `HqCoefficients`·`LqCoefficients`·`SkyOcclusion`·`StaticShadow`, n = atlas 번호 — ImportRecord 소유자는 `LevelLightingData`). Level 인스턴스로 편입한 Level의 결과는 그 레벨의 자료가 아니라 **주 Level** 자료에 있다(Ignis 9.6·14.6.8절 — 볼륨은 `VolumeLightmapEntry::levelInstance`로 나뉜다).
- 공용 struct로 묶을지(프리팹과 같은 struct 하나 — 리플렉션 struct 안 `ObjectRefArray`가 되는지)는 LP2에서 확인한다. 묶지 못하면 같은 이름·의미의 필드를 두 대표 에셋에 둔다.

## 2.3 본문(graph v2)

- 형식: ObjectFoundations 5.1절 graph v2(형식 3), **NodeTable 있음**, BaseOuter 없음. 노드 Record는 클래스 기본값 레코드 대비 차이(선언 subobject 노드는 subobject 기본값 레코드 대비 — Prefab 10.4절)다. 클래스 기본값이 없는 타입은 전체 Record다(`IsClassWithoutDefaults`).
- 노드 1은 `Level`이다. 나머지 노드와 순서는 graph Include 발견이 정한다(6.2절 LP-W3 — 너비 우선·필드 metadata 순·Outer 조상 먼저. 순서는 객체 값에서만 나와 같은 값이면 같은 byte이고, 다른 프로세스·다른 타입 등록 순서에서도 같다. 소유 배열 순서는 값이며 편집 World는 그 순서를 지켜 뗀다).
- 외부 참조(`externalCount`)는 0이다. 본문은 에셋 객체를 강한 참조로 가리킬 수 없고(AS 6.3절), 다른 Level·World 객체는 `SoftEntityId`로만 가리킨다(WorldEditing 2.5절). 외부 참조가 있으면 저장은 `InvalidArgument`, 로드는 `CorruptPackage`다.
- weak 참조(`WeakObjectRef` — 부착 부모 등)는 같은 본문 안 대상만 보존한다(밖이면 null + 진단 — 기존 graph 규칙).
- 이벤트 바인딩(EV3a)은 graph 규칙대로 저장되고, 해석 뒤 `BindEvents`가 잇는다(3.1절).

## 2.4 본문 Soft 값의 분류 — Hard·EditorOnly·Soft

AS 6.3절 "World 데이터의 하드 의미는 그 World 데이터를 담는 패키지의 Dependencies(Hard)"를 실제 import로 한다(LP-D2). 저장이 본문을 인코딩하며 Soft 수집 hook(`FieldCodecHooks` — `SoftReferenceInfo`)으로 본문의 모든 `SoftObjectRef` 값을 모으고, 대상마다 한 곳으로 나눈다.

쓰임마다 두 표지를 본다 — **EditorOnly**(`SoftReferenceInfo::effectiveFlags`가 EditorOnly이거나, 노드 클래스·Outer 사슬이 EditorOnly 클래스)와 **지연**(대표 타입이 `LevelAsset`인 대상 — 다른 레벨을 여는 값, 또는 `LazyLoad` 필드의 값). 한 대상의 쓰임을 모아 아래 순서로 첫 행 하나에만 넣는다.

| 순서 | 대상의 쓰임 | 들어가는 곳 | 의존 |
|---|---|---|---|
| 1 | EditorOnly가 아니고 지연도 아닌 쓰임이 하나라도 있음 | `assetReferences` | Hard |
| 2 | EditorOnly가 아닌 쓰임이 있고 모두 지연 | `softReferences` | Soft |
| 3 | 모든 쓰임이 EditorOnly(지연이어도) | `editorAssetReferences` | EditorOnly — 편집기 전용 참조가 `cookSoftReferences`로 게임 쿠킹에 끌려가지 않는다 |

- 대표 타입이 `LevelAsset`인 대상은 1행에 가지 않는다(늘 지연 — 레벨끼리 Hard로 묶지 않는다, 아래). 3행의 레벨 대상도 `editorAssetReferences`가 아니라 지연이므로 handle을 만들지 않고 행에서 뺀다(편집기 전용 레벨 참조는 의존을 남기지 않는다 — 편집기는 값 자체로 연다).
- `LazyLoad`는 `SoftObjectRef` 필드 지정자이고 FieldFlags 비트다 — struct·배열 안 값도 `effectiveFlags`로 전해진다(MetaCompiler 새 지정자, World 타입 필드에서만 뜻이 있다. 에셋 객체의 Soft 필드는 원래 Soft다). LP2에서 더했다(`FieldFlags::LazyLoad` = 1024, `PropagateFieldFlags`가 안쪽으로 전파, 종류 위반은 RMC2202 — 2026-12-04).
- 본문 노드 타입이 Sparks 클래스여도 의존을 더하지 않는다. Sparks 클래스는 에셋이 아니라 프로그램이 등록한다(3.7절).
- 정렬은 (AssetId, 객체 경로) byte 순, 같은 대상은 한 목록에 하나다.
- **자기 에셋**: 대상이 그 레벨 자신의 에셋이면(본문 값이 자기 레벨을 가리킴 — 예: 자기를 다시 여는 Level 인스턴스 Actor, Prefab 34장 I5) 어느 목록에도 넣지 않는다(의존 없음, 아래 대상 판정도 하지 않는다). writer가 자기 의존을 버리고(`tally.asset == self`) prefab 규칙(`PrefabReferenceRules(asset)`)도 같다. 저장과 쿠킹이 같은 규칙 `LevelReferenceRules(self)`로 판정한다 — 쿠킹이 자기 값을 "저장된 의존 목록에 없는 대상"으로 보고 `MissingDependency`를 내던 결함(PF9b 시험에서 발견)을 고친다. 로더의 목록 밖 Soft 수(아래 로드 대조)도 자기 에셋 값은 세지 않는다.
- Hard 목록 덕분에 writer가 대상을 ObjectImports·Dependencies(Hard)로 쓰고(`PackageWriter.cpp:131-161`·`1570-1577`), 로더는 `LevelAsset`을 공개하기 전에 그 대상을 읽는다. 레벨이 상주하는 동안 대상도 상주한다(에셋 Registry GC 간선). 쿠킹 폐포도 Hard로 따라간다(EE1의 `/Engine/Editor` 규칙 포함 — AS 10.5절). EditorOnly 목록은 쿠킹 대상 계산이 따라가지 않으므로 편집기 전용 Actor가 `/Engine/Editor` 에셋을 써도 쿠킹 오류가 아니다.
- 다른 레벨을 Hard로 두지 않는 까닭: Hard는 전이이고(AS 6.2절 표) 서로 가리키는 레벨이 한 SCC로 묶여 함께 상주·함께 다시 쿠킹된다. 레벨 사이 값은 "그 레벨을 연다"는 뜻이라 Soft다.
- **대상 판정**: Hard·EditorOnly 목록 대상은 `EditorPackageSet`에서 handle을 만든다(읽혀 있지 않으면 읽는다). Soft 목록 대상(다른 레벨·`LazyLoad`)은 AssetIndex로 존재와 대표 타입만 본다 — 읽으면 그 레벨의 Hard 폐포 전체가 편집기에 열린다.
- **대상이 없으면**(파일 없음·경로의 객체 없음): 경고를 내고 값은 그대로 둔다. Hard 목록에는 넣지 않고, EditorOnly가 아닌 쓰임이 있으면 `softReferences`에 넣어 색인이 참조를 잃지 않게 한다(개정 35 — [AssetSystem 7.1절 33](../AssetSystem/07.33-UnresolvedSave.ko.md) 4절). 지운 메시 하나 때문에 레벨을 저장하지 못하면 안 된다(UE도 없는 import를 경고하고 저장한다). 쿠킹도 둘을 같이 다룬다: 안쪽 객체가 없으면 경고를 내고 쿠킹 의존에서 뺀다. 다만 `Required` Soft 필드의 값이면 저장을 거부한다(`MissingDependency` 오류 — AS 6.2절 Required Soft 규칙과 같다).
- **타입이 틀리면**(대상 실제 타입이 `SoftObjectRef<T>`의 T가 아님): 없는 대상과 같이 경고를 내고 목록에서 뺀다. 런타임에 그 값을 읽는 쪽이 `RequestAsset`의 `TypeMismatch`를 받는다(AS 6.2절 Soft 행 — 기존 규칙은 로드 때 판정). 저장 때 경고를 더하는 것은 대상을 이미 찾았기 때문이다.
- **경고의 꼴**: `MissingDependency`·`TypeMismatch`는 오류 수준 코드다(`AssetDiagnosticIsWarning` 거짓). 편집기 저장 경고는 새 `EditorWarningKind`(참조를 의존 목록에서 뺌 — 까닭: 대상 없음·타입 틀림, 본문 노드 경로·필드 경로)로 내고, 쿠킹은 `CookDiagnostic`의 warning 표지로 그 코드를 낸다(LP3·LP4).
- **import 상한**: object import 131072(AS 5.1절)이 Hard·EditorOnly 목록 합을 묶는다. 넘으면 저장 `CapacityExceeded`(진단에 대상 수).
- 로드 대조는 하지 않는다. 본문 Soft 값 가운데 어느 목록에도 없는 것(EditorOnly 쓰임만 있는 없는 대상, 쿠킹한 레벨에서는 없는 대상과 없는 안쪽 객체 모두)은 편입 뒤 컴포넌트가 평소처럼 비동기로 읽는다(엔진 런타임 33장). 로더는 그런 값의 수를 레벨마다 Warning 한 줄로 남긴다.

## 2.5 타입 지문 — `bodyTypes`·`bodySubobjects`

본문 노드는 패키지 export가 아니어서 패키지 Summary의 타입 버전 표·`ClassDefaults`(AS 5.2절)에 들어가지 않는다. 두 표가 같은 판정을 본문에 준다(LP-D4).

- 저장: 본문 노드 타입마다 한 행(TypeId 정렬), 선언 subobject가 있는 (소유 타입, SubobjectGuid)마다 한 행((owner, subobject) 정렬). 지문은 저장 구성(에디터 패키지 = Editor 레코드, 쿠킹 = Cooked 레코드 — `Object/ClassDefaults.h`)의 값이고, 클래스 기본값이 없는 타입과 subobject 기본값 레코드가 없는 경우(추상·불완전 배치 — 전부 저장)는 0이다. subobject 기본값은 생성자가 아니라 `InitSubobjectDefaults`에서 오므로(RCM 59·72행) 소유 클래스 지문으로는 그 변경을 알 수 없다 — 그래서 표를 따로 둔다.
- 로드 판정은 AS 5.3절 타입 데이터 축과 같다.
  - 에디터: 스키마 버전이 높으면 읽기 전용으로 열고 저장은 `NewerVersion` 거부. 낮으면 그 타입의 등록 migrate(`RuntimeTypeOps::migrate` — [prefab](../Prefab/27-Pf7g0ClassMigrate.ko.md) 16.35절 G6)가 있을 때만 열고 graph 로드가 노드마다 올린다. 없으면 `UnsupportedVersion`과 원인 Log Error다(3.1절). 기본값 지문이 다르면 "기본값이 바뀐 타입·영향받은 노드"를 진단하고 연다.
  - 쿠킹: 정확히 일치해야 한다. 다르면 `UnsupportedVersion`(다시 쿠킹).
- **모르는 노드 타입**(등록되지 않은 클래스 — 모듈이 없거나 클래스를 지움): 기본은 graph Validate가 `NotFound`를 낸다(`unknownClass` 정책은 ClassRef 값에만 있다). UE는 그 Actor를 경고와 함께 빼고 연다. LP9(2026-12-04 — 설계 교차 검증 반영 뒤 구현):
  - **graph 옵션**(ObjectSerialization — `ObjectGraphLoadOptions::skipUnknownNodeTypes`, 기본 거짓 — 패키지 로드는 지금처럼 `NotFound`): 켜면 1단계가 세 가지 노드를 **건너뛴다** — 타입이 미등록인 객체 노드(Record를 해석하지 않는다), Outer 사슬에 건너뛴 노드가 있는 노드(선언 subobject 노드 포함 — NodeTable은 Outer가 앞이라 한 번에 정해진다), 참조 위치 자체가 Required 단일 필드·struct 멤버(ObjectRefArray 원소·ObjectRefMap 값·Optional이 아님 — null이 되면 객체가 깨진다)이고 대상이 건너뛴 노드인 노드(노드 순서로 바뀌지 않을 때까지 되풀이 — 결정적, 훑는 일은 예산으로 청구. 그 노드가 선언 subobject 노드면 소유 노드를 건너뛴다 — 소유 객체가 만들 때 함께 생기는 subobject만 뺄 수 없다). 노드마다 hooks 진단 `UnknownNodeSkipped`(이유 1 타입·2 Outer·3 Required 대상, 1단계 hook — Validate 스레드) 한 번이고, hooks 없이 켜면 `InvalidArgument`, 노드 1을 건너뛰어야 하면 `NotFound`다. 건너뛴 노드도 정체성 표의 자리를 둔다(local ID를 맞춘다 — 규칙은 보지 않는다).
  - **건너뛴 노드를 가리키는 값**: 컨테이너 원소·Required 아닌 단일 참조·weak는 null로 적용하고 기대 형식을 검사하지 않는다. 컨테이너의 null 정리는 소비자 몫이다. 대상이 건너뛴 노드인 이벤트 바인딩은 null 대상 규칙대로 진단 없이 버린다. 건너뛴 노드를 거쳐야만 닿는 노드는 건너뛰지 않는다 — 단계형 복원(레벨)은 그런 노드를 고아로 만들고, 편의 복원은 도달 검사가 거부한다. 처음부터 건너뛴 노드(미등록 타입·Outer)의 외부 참조 쓰임·Soft 수집은 세지 않지만 고정점에서 늦게 건너뛴 노드는 이미 1단계를 거쳐 남는다(레벨은 외부 참조가 0 — 패키지 로드가 켜면 Dependencies 대조가 어긋날 수 있어 켜지 않는다). Stage `NodeSummary`에 `skipped` 표지가 있다(건너뛴 노드는 버전 0 — Outer로 건너뛴 선언 subobject 노드는 타입도 0).
  - **레벨 본문**: `WorldBodyLoadOptions::skipUnknownTypes`(기본 거짓). 켜면 Stage가 건너뛰기 hook(진단을 세고 호출자 hook으로 넘긴다)을 graph에 두고, `BeginLevelBody`는 미등록 타입의 `bodyTypes` 행과 미등록 소유 타입의 `bodySubobjects` 행을 판정하지 않고 타입마다 Warning을 남긴다. `ValidateWorldBody`는 건너뛴 노드의 행을 쓰임으로만 세고 버전을 대조하지 않으며, 건너뛴 노드가 있으면 쓰이지 않는 타입 행(타입 없는 건너뛴 선언 subobject의 행)을 손상으로 보지 않는다. 건너뛴 수는 `WorldBodyStage::SkippedNodes()`이고 Commit(Game)이 수와 함께 Warning을 남긴다. 남은 null(Level actors·Actor components 원소, 범위 밖 attachParent)은 World `AdoptLevel`이 정리한다(`droppedEntries` — 6장 기존 동작).
  - **소비자 정책**: 게임 로더(LP5)는 켠다(경고 뒤 그 Actor를 빼고 편입 — UE와 같다). 편집기 열기(LP3 `OpenLevel`)는 켜되 건너뛴 노드가 있으면 패키지를 **읽기 전용**으로 연다(저장이 그 Actor를 조용히 지우지 않게 — UE보다 엄격). 쿠커(LP4)는 끈다(모르는 타입은 쿠킹 오류 `NotFound` — 출시 데이터에서 조용히 빼지 않는다).
  - **범위 밖·후속**: 클래스에서 사라진 SubobjectGuid(`ResolveDeclaredSubobjectNode` `InvalidArgument`)와 추상이 된 타입(`Unsupported`)은 건너뛰지 않는다. 건너뛴 Component가 부착 부모였으면 자식은 AdoptLevel이 떼어 Transform이 바뀐다(로그는 AdoptLevel 몫). 편집기에서 모듈 없이 건너뛴 Actor를 명시로 정리하는 명령과 클래스 이름 바꾸기 리다이렉트(UE CoreRedirects 대응)는 후속이다. 건너뛴 수는 `LoadedLevel::SkippedObjects()`와 로더 Stats `skippedObjects`로 보인다(패키징에서 모듈이 빠진 것을 찾는다).
- **모르는 형식의 값**(2027-01-02): `InstancedStruct`나 `PropertyBag`이 등록되지 않은 struct·enum을 쓰면 그 값만 비우고 Warning을 남긴다(`WorldBodyLoadOptions::unknownStructType`, 기본은 거부). 값 하나 때문에 레벨 전체를 잃지 않게 한다.
  - 비우는 곳: 게임의 레벨 읽기, 편집기의 레벨 열기, 사용자가 편집하려고 여는 프리팹의 자기 본문, 게임의 프리팹 spawn.
  - 편집기는 형이 바뀐 필드와 함께 세어 **읽기 전용**으로 연다(`retypedFields`). 형식을 되돌리고 다시 열면 값이 돌아온다.
  - 거부하는 곳: 쿠킹과 본문을 다시 쓰는 도구, 편집기의 그 밖의 프리팹 spawn(배치, 펼치기). 값을 잃은 채 저장되거나 출시되지 않게 한다. 배치 하나가 실패해도 레벨은 열린다.
- 본문 노드 타입 집합과 `bodyTypes`의 TypeId 집합이 다르거나, 스키마 버전이 노드 Record와 다르거나, 선언 subobject 노드의 (소유 타입, SubobjectGuid)가 `bodySubobjects`에 없으면 `CorruptPackage`다.

## 2.6 상한

graph v2 한도(ObjectFoundations 5.6절)는 호출자 옵션이다. 레벨 본문은 패키지 export 상한(4096)을 받지 않고 `LevelGraphLimits`를 쓴다(LP-D5). 값은 LP2에서 큰 장면으로 재어 확정했다(아래 측정).

| 칸 | 값 | 이름 있는 상수 |
|---|---|---|
| `maxObjects` | 1,048,576 | `MaxLevelObjects` |
| `maxExternalReferences` | 0 | — (2.3절) |
| `maxTotalFields` | 16,777,216 | `MaxLevelTotalFields` |
| `maxTotalElements` | 67,108,864 | `MaxLevelTotalElements` |
| `maxBytes` | 1 GiB | `MaxLevelBodyBytes` |
| `maxValueBytes` | 256 MiB | `MaxLevelValueBytes`. 인스턴스 수백만 개의 배열 하나를 담는다([PackedStructArray](../PackedStructArray.ko.md) 5절). 이관 보관 한도도 이 값이다 |
| `maxWork` | 8 × (fields + elements + bytes) | 기존 식 |

- 본문은 bulk라 비-Bulk 섹션 64 MiB 상한을 받지 않는다. 패키지 파일 상한(64 GiB)은 그대로다.
- 넘으면 저장 `CapacityExceeded`(어느 한도인지 진단), 로드 `CorruptPackage`다.
- 메모리 피크: 저장은 본문 byte의 약 2배(ObjectFoundations 5.6절 저장 피크와 같은 구조), 로드는 본문 byte + 생성 객체다. 1M 객체 규모는 엔진이 감당할 몫이다(측정은 LP2).
- **LP2 측정**(2026-12-04, `Programs/LevelBench` — Development, Windows x64, 컴포넌트 없는 Actor N개의 Level 하나, 편집 본문을 다른 World로 해석·편입):

  | Actor | 본문 | 인코딩(Editor) | Begin | Validate | 편입(Commit + AdoptLevel) | 해석·편입 최대 할당 |
  |---|---|---|---|---|---|---|
  | 10,000 | 1.23 MiB | 66 ms | 0.0 ms | 12 ms | 18 ms | 17.6 MiB |
  | 100,000 | 12.3 MiB | 749 ms | 0.0 ms | 129 ms | 212 ms | 172 MiB |
  | 1,000,000 | 123 MiB | 6,690 ms | 0.0 ms | 1,193 ms | 2,079 ms | 1,804 MiB |

  모든 단계가 객체 수에 선형이다(Actor당 본문 약 129 byte, 인코딩 약 6.7 µs, 해석·편입 약 3.3 µs). 위 표의 값으로 확정한다(1M 객체 본문이 1 GiB의 1/8 — 컴포넌트가 붙은 실제 Actor도 같은 한도 안에 든다). 인코딩이 해석보다 두 배 느린 것은 저장 쪽 graph 발견·정렬 비용이고, 편집기 저장(Game 스레드 정지)이 1M에서 7초라 줄이는 일은 Strata 저장 UX(ST9a)와 함께 측정으로 본다.
- **저장 검증 비용**(LP3e 뒤 측정, 2026-12-04 — LevelBench `check` 줄, 같은 실행 안 비교 — 그 실행은 다른 빌드와 겹쳐 절대값이 위 표보다 1.5배쯤 크다): `ValidateLevelForSave(EditorSave)`(편집·쿠킹 두 구성으로 `SaveObjectGraphSet` — byte는 버린다)가 Editor 인코딩의 1.27배(10k 144 ms / 114 ms, 100k 1.45 s / 0.99 s, 1M 14.1 s / 11.1 s), Cook 검증이 Cooked 인코딩의 0.73배(1M 7.4 s / 10.1 s)다. 객체 수에 선형이다. 그래서 편집기 저장은 검증 + 인코딩으로 인코딩만일 때의 약 2.3배, 쿠킹은 약 1.7배(Strip도 Cook 검증을 다시 돌리므로 실제는 2.5배쯤)다. 6.4절 "큰 레벨 비용은 재서 문제면 byte 없는 방문 모드"의 조건이 1M에서 드러났다: 다음 단계는 graph에 byte를 쓰지 않는 방문 모드(외부 참조 hook만 — 인코딩 byte 쓰기·정렬 제외)를 열고, 쿠킹의 Cook 검증 두 번(쿠커·Strip)을 하나로 줄이는 것이다(World·ObjectSerialization 몫 — rocks-e8에 넘김). 저장 UX(ST9a)와 함께 다시 잰다.
- **graph 참조만 저장 모드**(LP3f — 위 측정의 1항, 2026-12-04 설계): `ObjectGraphSaveOptions::referencesOnly`(ObjectSerialization, 기본 거짓). 구간 측정(1M, 검증 pass 하나): 노드 필드 encode 3.4–3.9 s(75%), WriteGraph 0.4–0.6 s, 배치 검사 0.33 s, 집합 추가 0.13 s다. 검증은 차이 기준이 없어(baseline None) 참조가 없는 필드까지 전부 encode하므로, byte 출력만 빼는 것보다 필드를 거르는 것이 효과가 크다.
  - 켜면 **객체 참조를 담을 수 있는 필드만** encode한다: `FieldKind::ObjectReference`, 이벤트 필드(바인딩 대상), 대상 형식(`FieldTargetType` — 컨테이너면 원소·값, Map은 `FieldKeyType`도)이 ObjectReference·WeakObjectReference·InstancedStruct·Opaque(정적으로 모른다 — 보수적으로 방문)이거나 그런 멤버를 재귀로 담는 Struct. 판정은 타입마다 한 번 계산해 그 저장 동안 기억한다(struct 중첩이 `MaxReferenceScanDepth`(32)를 넘으면 방문 — 보수적).
  - 건너뛴 필드는 encode·hook(Soft 수집·struct 치환·진단)을 부르지 않는다. Soft 참조·`SoftEntityId`는 객체 참조가 아니다(LevelScript LD6의 `SoftEntityId` 검사가 생기면 그 검사는 이 모드 밖에서 본다).
  - 출력 byte와 외부 참조 위치 표를 만들지 않는다(결과 `TakeBytes`는 빈 배열 — WriteGraph 생략). 노드 목록·외부 참조 목록·Include 발견·Admit hook·weak 지연 판정·Required 검사·한도 청구는 같다(방문한 필드만큼).
  - `baseline`이 None이 아니거나 `writeNodeTable`이면 `InvalidArgument`다(둘 다 byte 출력 형식이다).
  - 선언 subobject 가리기(Prefab 10.4절)는 하지 않는다(2026-12-08 정정 — 가리기는 출력 NodeTable의 노드 종류만 정하고, 이 모드는 출력도 이름 버퍼도 없다). 한도 청구는 가리기와 같은 양(노드 수)을 그대로 하고, ClassSubobject 이름 정합성 검사는 보통 저장만 본다. 정정 전에는 NodeTable 없는 저장이 소유 객체와 함께 든 선언 subobject를 `InvalidArgument`로 거부해, 선언 subobject를 가진 Actor가 있는 레벨의 `ValidateLevelForSave`가 진단 없이 실패했다(Prefab PF5e2가 발견 — `LevelPackage_SaveChecksPassSubobjectActor`).
  - 쓰는 곳: World `ValidateLevelForSave`(6.4절 — 집합 밖 참조만 본다). World 쪽 한 줄 변경은 rocks-e8에 알린다.
  - **구현·측정**(2026-12-04 — rocks-e8이 (1)을 맡김, (2) EditorOnly 객체가 없으면 편집 저장의 쿠킹 구성 훑기 생략·(3) Strip이 검증 결과를 돌려 쿠킹 검증 한 번은 rocks-e8 d8cfaa8f4): 판정 표는 `GraphEncodeContext::ReferenceFieldMask`(TypeId별 기억 — struct는 `AcquireValueType(Struct)`로 재귀), `EncodeObjectFields`의 visit 표, WriteGraph·위치 표 생략. World `CollectOutsideReferences`가 켠다. LevelBench(같은 실행 비교): 검증이 Editor 인코딩의 0.35배(1M 3.8 s / 10.8 s, 100k 0.39 s / 1.02 s, 10k 38 ms / 146 ms — 이전 1.27배, 14.1 s), Cook 검증이 Cooked 인코딩의 0.35배(1M 3.7 s / 10.8 s — 이전 0.73배). 편집기 저장은 인코딩만일 때의 약 1.35배, 쿠킹은 약 1.35배다.
  - 시험: `GraphExternal_ReferencesOnlyMatchesFullSave`(보통·참조만 저장의 Admit hook 호출·외부 참조 집계(단일·배열 원소·struct 멤버·둘째 노드)·노드 목록이 같음, byte 빈 배열, 참조 없는 필드를 건너뛰어 작업량이 적음, baseline·writeNodeTable과 함께면 `InvalidArgument`). weak·Map 항목·EditorOnly 필드 참조는 World 저장 검증 시험(LevelPackage_SaveChecks*)이 이 모드로 본다. 리뷰 반영(2026-12-04): 값 종류 분류는 default 없는 switch와 `ValueKindCount` static_assert로 새 종류를 컴파일 때 잡는다. Required 검사는 객체 참조 위치만 같다(Soft의 Required는 보지 않는다 — 검증은 그 정책을 켜지 않는다). Optional·ObjectRefMap 값·StaticArray·InstancedStruct·이벤트 바인딩 장면에서 보통·참조만 저장의 Include 노드·외부 목록이 같다(`ReferencesOnlyTestSupport.h` `MatchesFullSave`).
- **Level의 Actor 배열 상한**: 측정 중 `Level::actors_`가 리플렉션 기본 배열 상한(`DefaultMaxElements` 65,536)을 받아 Actor 65,537개부터 저장이 `CapacityExceeded`였다. 필드에 `MaxElements = 1048576`(= `MaxLevelObjects`)을 지정한다(UE `ULevel::Actors`는 상한이 없다 — 본문 한도가 실제 상한이다).
- **본문 codec(LP4e 확정, 2026-12-04)**: sidecar 항목은 압축이 없으므로(AS 20절 — codec None) 쿠킹 본문은 본문 자체를 Zstd 한 frame으로 압축해 sidecar에 둔다. `LevelAsset.bodyCodec`(`WorldBodyCodec` — None·Zstd)과 `bodyRawBytes`(Zstd면 푼 byte 수, None이면 0)가 그것을 말한다. 쿠커는 sidecar 배치이고 프로필 `bulkCodec`이 Zstd일 때만 압축한다(패키지 안 배치 — 서버 프로필·sidecar 없음 — 는 패키지 bulk codec이 맡으므로 이중 압축하지 않는다). 에디터 본문은 패키지 bulk Zstd 그대로(None). 로더·도구는 `DecodeWorldBodyBytes`로 푼다(푼 크기가 `bodyRawBytes`와 다르거나 frame 손상·`MaxLevelBodyBytes` 초과는 `CorruptData`).
  - 측정(LevelBench, Development): Cooked 본문 Zstd 기본 수준이 15%(1M Actor 123 → 18.8 MiB), 압축 252 ms, 해제 52 ms(Validate 1.5 s의 3.4%). 디스크·읽기 IO가 6.5배 줄고 해제 비용은 해석에 견주어 작다. 패키지 안 bulk(로드 때 풀어 둠)를 고르지 않는 까닭: `Package::BulkBytes`의 byte는 `LevelAsset`이 상주하는 동안(레벨 수명 — `LevelKeepAlive`) 함께 상주한다.
