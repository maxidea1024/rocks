# 레벨 패키지 — 5. 결정·단계

[목차](README.ko.md)

## 5.1 결정

모두 권장안이다.

| ID | 결정 | 버린 대안 |
|---|---|---|
| LP-D1 | Level·Actor·Component는 `LevelAsset.body`(graph v2 값)에 담고 World registry로 바로 읽는다. 에셋 Registry의 `rejectWorldOnly`는 그대로다 | (가) 본문 객체를 패키지 export로 — 에셋 Registry에 WorldOnly를 허용하면 패키지 정책(Discard로만 죽음, outer → inner 강한 간선)과 Actor의 개별 파괴가 한 Registry에서 충돌하고 AssetLease 누수 차단(AS 11.4절)이 뚫린다. (나) export를 World registry로 읽는 둘째 로더 — 패키지 로더의 import·Hard·대조 규칙을 Registry 둘에 걸쳐 다시 만들어야 하고, World 객체 → 같은 패키지 에셋 객체의 강한 참조가 Registry를 넘는다 |
| LP-D2 | 본문 Soft 값의 대상을 쓰임별로 나눠 필드로 담는다 — 함께 읽을 대상은 `assetReferences`(import → Hard), EditorOnly 쓰임은 `editorAssetReferences`(EditorOnly), 다른 레벨·`LazyLoad`는 `softReferences`(Soft). 프리팹 패키지도 같은 칸을 쓴다(5.4절) | (가) `extraDependencies`나 저장 hook이 Dependencies를 직접 냄(Prefab 3.6절의 옛 계획) — 로드 대조 규칙(Hard·Soft·EditorOnly는 Objects 디코딩 결과와 대조, AS 5.2절)과 어긋나 `CorruptPackage`가 되고 쿠킹 패키지는 extra를 받지 않는다. (나) 모두 Hard — 다른 레벨을 가리키면 레벨끼리 SCC로 묶여 함께 상주·함께 다시 쿠킹되고, EditorOnly 쓰임이 쿠킹 폐포에 들어가 `NeverCookReferenced`가 난다. (다) 모두 Soft — 편입 뒤 컴포넌트가 하나씩 비동기로 읽는다(첫 프레임 빈 화면) |
| LP-D3 | 본문은 bulk. 쿠킹은 프로필이 sidecar를 만들면 sidecar(상주 안 함), 서버 프로필은 패키지 안 bulk | `Array<uint8>` 필드 — 비-Bulk 섹션 64 MiB 상한에 걸리고 본문 byte가 World 객체와 함께 늘 두 벌 상주한다 |
| LP-D4 | `bodyTypes`·`bodySubobjects`로 본문 노드의 스키마 버전·클래스 기본값·subobject 기본값 지문을 담아 패키지 Summary와 같은 버전 판정을 한다 | 판정 없음 — 기본값이 바뀌면 차이 Record가 조용히 다른 값으로 풀린다 |
| LP-D5 | 본문 한도는 `LevelGraphLimits`(1M 객체 등 — LP2에서 측정해 확정) | export 상한 4096 그대로 — 보통 크기 레벨도 못 담는다 |
| LP-D6 | World registry에 `worldOnlyCreationKey` 정책, 바깥 로더는 World가 발급한 생성 허가로 키를 얻는다 | 장부 밖 규칙에만 기댐 — 아무 코드나 World 타입을 만들어 장부와 어긋난 객체가 생겨도 막지 못한다 |
| LP-D7 | native 파생은 리플렉션 조상 배치(`ancestorFieldLayout`)로 저장·복원, 스키마 버전은 조상 것 | (가) 레벨 저장 거부 — 게임 코드의 native `Pawn` 파생을 레벨에 놓을 수 없다. (나) native 상태 직렬화 hook — "native 파생은 영속 상태가 없다"는 계약을 깨고 리플렉션 밖 저장 경로가 생긴다 |
| LP-D8 | World 객체 Soft 참조는 MetaCompiler가 형식으로, 모든 에셋 저장·쿠킹 검증이 값으로 거부한다(`WorldObjectSoftReference`) | 값 검사만 — 잘못된 필드 선언이 데이터가 생긴 뒤에야 드러난다 |
| LP-D9 | 다른 Level을 가리키는 `SoftEntityId`의 대상 레벨은 `LevelAsset.entityLevels` 표(Soft 의존, 정체성 아님). `SoftEntityId` 형식은 그대로 | `SoftEntityId`에 힌트 칸 — 본문 bulk 안이라 의존이 생기지 않고 `EntityRef`와 값이 갈린다(WE-D10). 힌트 없음 — 쿠킹·편집기가 대상 레벨을 모른다 |
| LP-D10 | 레벨 복제는 복제 hook이 본문을 다시 인코딩하며 Actor `entityGuid`와 프리팹 배치 `instanceGuid`를 `DeriveGuid(DuplicatedEntity.v1, 새 AssetId, 옛 값)`으로 바꾸고 같은 Level 참조를 함께 고친다 | writer가 본문을 해석 — writer가 World 타입·`SoftEntityId`를 알아야 한다(AssetRuntime → World 의존) |
| LP-D11 | 쿠킹은 본문을 Cooked 구성으로 다시 인코딩하고 EditorOnly 클래스 객체를 저장 집합에서 뺀다(소유 배열 압축) | 본문 byte 그대로 복사 — EditorOnly 필드·Actor가 게임 데이터에 남고 Cooked 기본값 기준 차이가 아니게 된다 |
| LP-D12 | 런타임 로드: 해석 시작·생성·편입은 Game, Validate는 worker. 생성부터 편입까지 한 번에. 시간 분할은 CR22와 함께 | 지금 시간 분할 — 편입(29장)이 한 번에 도는 계약이라 함께 바꿔야 하고, 측정 전에 정할 근거가 없다 |
| LP-D13 | 새 런타임 모듈 `LevelAssets`(본문·`LevelLoader`), 편집기 쪽은 Developer 모듈 `LevelAssetsEditor` | World에 둔다 — World가 ObjectSerialization·AssetRuntime에 의존하게 된다 |
| LP-D14 | PrimaryAsset 타입 이름 `Level` | UE 이름 `Map` — Rocks 이름 규칙 |
| LP-D15 | World 타입의 Soft 필드는 기본이 "레벨과 함께 읽음"(Hard)이고, 지연 의미는 필드 지정자 `LazyLoad`로 연다 | 기본 Soft — AS 6.3절(World 데이터의 Soft는 Hard 의미)과 어긋나고 메시·머티리얼이 편입 뒤 늦게 뜬다 |
| LP-D16 | 모르는 노드 타입이면 열기·로드가 `NotFound`(TypeId 목록 진단). 건너뛰고 여는 지원은 후속(LP9) | 지금 건너뛰기 — graph Validate에 부분 트리 건너뛰기와 소유 배열 정리가 필요해 범위가 크다. UE는 경고 후 그 Actor를 뺀다 |

## 5.2 단계

| 단계 | 내용 | 담당 | 선행 |
|---|---|---|---|
| LP1 | ObjectRuntime: `RegistryPolicy::worldOnlyCreationKey`와 키 칸(`ConstructionContext`·`NewObject` 새 오버로드·graph 옵션), `ancestorFieldLayout`(등록·graph 저장·복원)과 native 스키마 버전 복사. MetaCompiler: `SoftObjectRef<WorldOnly>` 거부 RMC 코드. 주석 정정 `ObjectGraph.h:564`("formatVersion이 2가 아니면" → 3) | 에셋(rocks-73) | — |
| LP1w | World: 생성 허가, World registry를 키와 함께 만들기, World API·내부 경로가 키를 넘김, 장부 밖 시험을 허가로 | World(rocks-e8) | LP1 |
| LP2w | World: `label`(EditorOnly), EditorOnly 판정 하나, Level 소속 판정, Strip, 편집 World 순서 보존 제거, `DuplicatedEntityDomain`(6.13절) | World | LP1w |
| LP2 | `LevelAssets` 모듈: `LevelAsset`과 표 struct(ids add), `LazyLoad` 지정자, 본문 API 세 단계, `LevelGraphLimits` 측정·확정, 타입 표 판정, 공용 struct 가능 여부 | 에셋 | LP2w |
| LP3w | World: 참조 방문기(ObjectRuntime), 레벨 저장 검증 함수와 레벨 진단, 저장 안전 지점, 편입 옵션(레벨 AssetId·클러스터·`LevelKeepAlive`)·`JoinLevelCluster`, 편집 World 모드(6.13절) | World | LP2w |
| LP3 | `LevelAssetsEditor`: 새 레벨 팩토리, `SaveLevel`·`OpenLevel`, EditorPackageSet `StageBulk`·`WriteSaveFields`, 의존 표 분류, 태그 hook, `WorldObjectSoftReference` 저장 검증(모든 에셋) | 에셋 | LP2·LP3w |
| LP4 | 쿠킹 처리기(Cooked 재인코딩·EditorOnly 제외·검증·bulk 배치·cookKey), 쿠커 `WorldObjectSoftReference`, sidecar 무압축 비용 측정 | 에셋 | LP3 |
| LP5 | `LevelLoader`·`LoadedLevel`·`UnloadLevel`, 취소·종료, 서버 프로필, 단계 측정 Trace | 에셋 | LP4 |
| LP6 | `entityLevels` 채우기·검증·쿠킹 확인 | 에셋 | LP3 |
| LP7w | World: `RemapEntities`(6.10절 — WE1b `ReissueEntityGuids`와 공용) | World | LP3w |
| LP7 | 복제 hook 칸과 `LevelAsset` 복제 hook | 에셋 | LP3·LP7w |
| LP8 | Sparks 클래스 Actor(스크립트 에셋 Hard 의존, 임시 Registry session) | 에셋 + Sparks(EI3) | LP5·EI3 |
| LP9 | 모르는 노드 타입 건너뛰기(graph 부분 트리 건너뛰기) | 에셋 | LP5 |

순서: LP1 → LP1w → LP2w → LP2 → LP3w → LP3 → LP4 → LP5 → LP6 → LP7w → LP7 → LP8 → LP9. 프리팹 배치 참조 형식(LP-W12)은 PF5 전에 Prefab과 함께 고친다. Strata ST4e·ST9a는 LP3 뒤 풀린다.

클래스 스키마 마이그레이션 등록(지금 struct만 있다 — 패키지 로더와 레벨 본문이 함께 쓸 클래스 migrate 칸)은 이 문서 밖 후속이다. 생기기 전에는 낮은 버전 노드가 `Unsupported`다(2.5절).

## 5.3 시험(완료 조건)

에셋 시험 규칙대로 단계마다 양성·음성·경계·손상·할당 실패를 모두 둔다.

- LP1: 키 없는 WorldOnly 생성 `Unsupported`(NewObject·ConstructionContext·graph Stage 셋 다), 다른 키 `Unsupported`, 같은 키 성공, WorldOnly 아닌 타입은 키 무관, `rejectWorldOnly`와 함께 켜면 Registry 생성 `InvalidArgument`. native 파생 저장·복원(3.6절 시험 — R 버전 올림 포함), RMC 거부 golden(필드·배열·Map·Optional 원소, WorldOnly 상속 클래스).
- LP2: 빈 Level·Actor 여럿·부착·태그·native 파생·선언 subobject·이벤트 바인딩이 든 Level 왕복(값·부착·Entity ID·바인딩 같음), 같은 World 두 번 인코딩 byte 같음·다른 프로세스·다른 등록 순서에서도 같음, 외부 참조 거부, 한도 경계(정확히 한도 통과·하나 넘으면 `CapacityExceeded`), 표 불일치(행 빠짐·여분·버전 다름·subobject 행 없음) `CorruptPackage`, 지문 다름(Editor 진단·계속, Cooked `UnsupportedVersion` — 클래스 기본값·subobject 기본값 각각), 낮은 스키마 `Unsupported`·높은 스키마 Editor 읽기 전용, 모르는 노드 타입 `NotFound`와 목록, worker 스레드 Validate, 본문 byte 변이 fuzz(손상은 `CorruptPackage`·Fatal 없음), 할당 실패 주입, 큰 장면 측정(10만·100만 객체 — 시간·피크 메모리 기록).
  - 보강(2026-12-04): worker 스레드 Validate, 본문 모든 위치 byte 변이(실패는 손상 계열 — graph Validate가 byte에서 읽은 값의 수치 넘침 `Overflow`도 본문 경계에서 `CorruptData`로 바꾼다), 인코딩·세 단계 해석 할당 실패 주입, 큰 장면 측정(02 2.6절 — `Programs/LevelBench`). 다른 등록 순서·다른 메모리 배치(별도 Registry·allocator)에서 같은 byte — 고정 Entity ID, 프로세스가 달라도 바뀌는 입력(주소·handle·등록 순서)의 대역(LevelBody_EncodingIndependentOfRegistrationAndLayout).
- LP3 진행(2026-12-04): 안전 지점 밖 `Busy`, 저장 검증 위반(CrossLevelReference·EditorOnlyRoot)이면 저장하지 않음(dirty 아님)과 같은 이름 진단 — LevelEditing_SaveChecksSettleAndViolations. 나머지 LP3 항목은 LP3d·LP6 시험(LevelEditingTests)이 덮는다.
- LP3: 저장 → 열기 왕복, 저장이 편집 World 값을 바꾸지 않음, 안전 지점 밖 `Busy`, 저장 검증 실패면 파일이 그대로, 의존 표 분류(2.4절 순서 — EditorOnly 필드·EditorOnly 클래스 노드 쓰임은 EditorOnly, 섞이면 Hard, 다른 레벨·`LazyLoad`는 Soft, EditorOnly 필드의 `LazyLoad`·레벨 값은 Soft로 가지 않음, 레벨끼리 서로 가리켜도 SCC가 생기지 않음, Soft 대상 레벨을 저장이 읽지 않음), 없는 대상 경고(`EditorWarningKind`)와 저장 성공, `Required` Soft 없는 대상은 저장 거부, 타입 틀린 대상 경고, import 상한 초과 `CapacityExceeded`, 대상이 읽혀 있지 않아도 저장이 읽어 둠, 읽기 전용 열기에서 저장 `NewerVersion`, `WorldObjectSoftReference`(레벨·데이터 에셋 모두, 경로 있음 거부·경로 없음 허용).
- LP4: EditorOnly Actor·Component·필드 제외와 소유 배열 압축, 제외 대상 weak null과 수 로그, `editorAssetReferences`의 `/Engine/Editor` 대상이 쿠킹 오류를 내지 않음·`assetReferences`의 그것은 `NeverCookReferenced`, 의존 표 재계산, cookKey가 클래스·subobject 기본값·스키마 변경에 반응, 두 번 쿠킹 byte 같음·편집 저장 본문을 임시 Registry에서 Strip → Cooked 인코딩한 결과와 같음, EditorOnly 노드 뒤 배치 참조가 맞게 풀림, 서버 프로필은 패키지 안 bulk.
  - LP4 진행(2026-12-04): cookKey가 선언 subobject 기본값 변화에 반응(LevelCook_DerivedKeyReactsToDefaults — 기본값 레코드는 타입 등록에 기억되므로 새 등록 = 다음 실행에서 보인다), 두 번 쿠킹 byte 같음, 서버 프로필 패키지 안 본문. EditorOnly Actor·Component 제외(Strip — LevelLoader_CookStripsEditorOnlyObjects). 쿠킹 저장 검증 위반은 쿠킹 오류와 같은 이름 진단(LevelCook_RejectsCookCheckViolations).
- LP5: 쿠킹 레벨 로드 → 편입(단독·인스턴스 둘), Hard 대상이 편입 전에 상주, sidecar 본문 미상주, 서버 프로필 레벨 로드, 취소 세 창(에셋 대기·본문 읽기·worker 검증), World 파괴·종료 때 남은 티켓 `ShuttingDown`, 손상 본문 `CorruptPackage`와 World 불변, 지문 다름 `UnsupportedVersion`, LD5 cooked 재검사, `UnloadLevel` 뒤 Level 회수 다음 lease 해제·Entity 색인 비움, 목록 밖 Soft 값 수 Warning.
  - 진행(2026-12-04, LevelLoaderTests): 단독·인스턴스 편입과 같은 Entity ID `AlreadyExists`, Hard 대상 선상주, sidecar Zstd·패키지 안(서버 프로필) 본문, worker 검증과 검증 task 취소 `Cancelled`, 본문 읽기 창 취소, World 종료 `ShuttingDown`, 손상 sidecar `CorruptData`와 World 불변, 인자 오류. 에셋 대기·검증 창 취소. 목록 밖 Soft 값 Warning(Stats outsideSoftReferences). 지문 다름 `Unsupported`(진단 UnsupportedVersion — 로더 경로). `UnloadLevel` 뒤 Level 회수 다음 lease 해제(keepAlive — 레벨 패키지와 Hard 대상이 내려감), 쿠킹 Strip 뒤 EditorOnly 객체 없음. LD5 cooked 재검사는 `AdoptLevelBody`의 `LevelBodyAdoptChecks::cookedLoad`(로더가 켠다 — 위반이면 Error 로그와 `CorruptData`)로 연결했다(지금 CookedLoad 규칙은 LevelScript 단계 전이라 비어 있다 — 위반 시험과 실패 뒤 회수 확인은 levelScript 필드가 생길 때). 로더 callback은 오류 코드만 주므로 위반은 `CorruptData`와 Error 로그다(진단 `CorruptPackage`는 로더 진단 자리가 생기면 맞춘다). 건너뛴 노드가 있는 본문의 클러스터 가입은 LevelBody_SkipsUnknownTypes가 본다. 한계: LP9가 고아로 만든 노드(건너뛴 노드를 거쳐야만 닿던 객체)의 Outer가 Level이면 Level 아래 객체로 클러스터에 들어가 Level과 함께 산다(작은 누수 — 결과는 같다). 저장 비용: SaveLevel은 EditorSave 검증 두 번 + 인코딩으로 본문을 세 번 훑는다(큰 레벨 저장 측정은 LevelBench 후속). 클러스터 가입(LevelLoader_JoinsLevelCluster — Actor가 Level 클러스터 소속).
- LP6: 다른 Level 값마다 행, 대상이 상주하지 않으면 이전 행 이어 씀, 둘 다 없으면 경고, 표가 Soft 의존·`cookSoftReferences` 따름, 낡은 행이어도 Resolve 같음, 행 대상 타입 틀림 `TypeMismatch`.
  - 진행(2026-12-04, LevelEditingTests — LP3d SaveLevel이 채운다): 다른 Level 값마다 행(대상 Level의 패키지), 대상이 상주하지 않으면 이전 행 이어 씀, 둘 다 없으면 경고(`unresolvedEntityLevels`), 행의 레벨이 Soft 의존(Hard 아님), 행 대상 타입 틀림 저장 `TypeMismatch`(related = 그 대상). "낡은 행이어도 Resolve 같음"은 구조로 성립한다(`World::Resolve`가 표를 보지 않는다 — 4.4절).
- LP7: 4.2절 시험.
  - 진행(2026-12-04, LevelEditing_DuplicateRemapsEntities — 4.2절 "LP7 구현"): 프리팹 배치 몫 말고 전부. 프리팹 배치·펼친 노드 참조는 PF5 뒤.
  - 진행(2026-12-09, Prefab PF5g1 — 14.9절): 프리팹 배치 몫 끝(instanceGuid·펼친 노드 파생 값·override payload·행 대상 다시 매기기, 원본과 사본을 한 편집 World에 열기).
- LP8: Sparks LevelScript가 든 레벨 저장 → 쿠킹 → 로드.
- LP9: 모르는 타입 Actor를 경고와 함께 빼고 연다(그 하위 Component·참조 정리).

## 5.4 다른 문서 개정

| 문서 | 고칠 것 | 시점 |
|---|---|---|
| [에셋 시스템](../AssetSystem/README.ko.md) 6.3절(32행) | World 데이터를 담는 패키지의 의존 = 대표 에셋의 의존 필드(LP-D2), 기본 Hard·`LazyLoad`·다른 레벨 Soft | 끝(2026-12-04) |
| 에셋 시스템 5.2절 Summary 행 | "ClassDefaults 행 ⊆ export 타입"은 export 타입만 — 값으로 담은 graph는 대표 에셋의 타입 표가 맡는다 | 끝(2026-12-04) |
| 에셋 시스템 4.6절 | `WorldObjectSoftReference`, 레벨 진단의 저장·쿠킹·cooked 로드 지점 | 끝(2026-12-04) |
| [Prefab](../Prefab/04-StoragePropagationRuntime.ko.md) 3.6절 | 원형 본문의 Hard 의존·타입 행을 "저장 hook이 직접 낸다"에서 LP-D2 필드 방식으로 | 끝(2026-12-04) |
| [RuntimeClassMetadata](../RuntimeClassMetadata.ko.md) 232행 | 값으로 담은 graph의 기본값 지문 자리 = 대표 에셋의 타입 표 | 끝(2026-12-04) |
| [ObjectFoundations](../ObjectFoundations.ko.md) 1.3절·5.6절 | `worldOnlyCreationKey`(후속 자리 채움), 레벨 본문 한도 | LP1·LP2 |
| [ReflectionFoundations](../ReflectionFoundations.ko.md) 9.1절, `NativeClass.h` 주석 | `ancestorFieldLayout`, native 스키마 버전 | LP1 |
| [엔진 런타임](../EngineRuntime/README.ko.md) 4.6절·14장·29장 | 로드 호출자 = `LevelLoader`·`OpenLevel`, 외부 생성 정책, native 파생 저장 한계 해소 | LP1w·LP5 |
| [WorldEditing](../WorldEditing.ko.md) 4장·2.5절 | 막힌 이유 (a)–(d)의 답(1.2절), WE4 = 이 문서. 4장의 "레벨 에셋 복제의 `ReissueEntityGuids`"를 WE-D17(쓰기 시점 결정적 변환)로, 2.5절의 "PackageWriter 진단"을 4.3절 자리로, "대상 레벨 힌트"를 `entityLevels`로 | 끝(WorldEditing 개정 6) |
| [Rocks Strata](../RocksStrata/08-Prerequisites.ko.md) 8.5절 | SP-AS2 = 이 문서 | 끝 |
| [LevelScript](../LevelScript.ko.md) 544행 표 | 레벨 패키지 단계 = 이 문서 | LP3 |

## 5.5 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 2 | 2026-12-04 | World 몫 6장(rocks-e8 — 교차 검증 1회 반영): 결정 LP-W1–LP-W15, 2.3·3.1·3.2·3.3·3.5·4.1·5.3절의 맞물린 문장 정정, World 단계 LP1w–LP3w·LP7w. WorldEditing 개정 6·Strata 8.5절 반영 |
| 1 | 2026-12-04 | 에셋 몫 초안(rocks-73). 설계 교차 검증 1차(필수 9·권장 14·참고 9)와 2차(필수 2·권장 3·참고 6)를 반영했다. World 몫 6장은 rocks-e8 |
