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
| LP-D12 | 런타임 로드: 해석 시작·생성·편입은 Game, Validate는 worker. 생성부터 편입까지 한 번에. 시간 분할의 단위는 스트리밍 셀이다([WorldStreaming](../WorldStreaming/04-Runtime.ko.md) 4.6절 WSD11) | 지금 시간 분할 — 편입(29장)이 한 번에 도는 계약이라 함께 바꿔야 하고, 측정 전에 정할 근거가 없다 |
| LP-D13 | 새 런타임 모듈 `LevelAssets`(본문·`LevelLoader`), 편집기 쪽은 Developer 모듈 `LevelAssetsEditor` | World에 둔다 — World가 ObjectSerialization·AssetRuntime에 의존하게 된다 |
| LP-D14 | PrimaryAsset 타입 이름 `Level` | UE 이름 `Map` — Rocks 이름 규칙 |
| LP-D15 | World 타입의 Soft 필드는 기본이 "레벨과 함께 읽음"(Hard)이고, 지연 의미는 필드 지정자 `LazyLoad`로 연다 | 기본 Soft — AS 6.3절(World 데이터의 Soft는 Hard 의미)과 어긋나고 메시·머티리얼이 편입 뒤 늦게 뜬다 |
| LP-D16 | 모르는 노드 타입이면 열기·로드가 `NotFound`(TypeId 목록 진단). 건너뛰고 여는 지원은 후속(LP9) | 지금 건너뛰기 — graph Validate에 부분 트리 건너뛰기와 소유 배열 정리가 필요해 범위가 크다. UE는 경고 후 그 Actor를 뺀다 |
| LP-D17 | Actor 아래 객체(Actor 자신 포함)의 큰 byte는 `LevelAsset.componentData` 표(키 (entity, subPath) — 노드의 영속 식별)에 행마다 bulk 하나로 둔다(7.2절 — Terrain TNR13 방식 (가)) | (나) 본문 노드 안 `BulkDataRef` — writer가 export 리플렉션만 돌므로 writer·로더·쿠커가 본문 graph를 알아야 한다. (다) 레벨에 bulk 하나로 묶음(navigationData 꼴) — component 하나만 바뀌어도 전체를 다시 staging·쿠킹하고 나중의 component 단위 스트리밍(CR22·TNR3)을 막는다. 키로 노드 번호 — 쿠킹 Strip이 번호를 바꾼다 |
| LP-D18 | 에디터 행 byte는 기존 타입 hook 짝 `WriteNativeEditData`·`ReadNativeEditData`(용도 `LevelSave`)로 얻고 넣는다(7.3절) | 레벨 저장 전용 hook — 구조 스냅샷·복제와 같은 데이터에 hook 짝이 둘이 되고 형이 같은 byte 형식을 두 번 잇는다 |
| LP-D19 | 저장은 행 byte의 BLAKE3가 이전 행과 같으면 bulk를 다시 staging하지 않는다 | 늘 다시 staging — 큰 지형에서 component 하나 고친 저장이 전체 bulk를 다시 압축한다 |
| LP-D20 | hook 있는 본문 노드는 늘 행이 있다(0 byte 포함). 열기의 행 대조 실패(노드 없음·타입 다름·hook 없음·읽기·hook 실패)는 Warning·`failedComponentData`·읽기 전용이고, hook 있는 노드의 행 없음은 Info만(옛 레벨에 hook을 더한 경우 — 잃을 데이터가 없다), 형식 손상(키 중복·정렬·상한)은 `CorruptPackage` | 행 없음 = 빈 상태로 손상과 구별하지 않음 — 지운 bulk가 조용히 빈 지형이 된다. 행 없음도 읽기 전용 — hook을 새로 더한 타입의 옛 레벨을 풀 길이 없다. 대조 실패를 열기 실패로 — 데이터 하나 때문에 레벨을 못 연다(LP3d와 같은 이유) |
| LP-D21 | 쿠킹 행은 노드 타입부터 base 사슬로 찾은 쿠커(`AddComponentDataCooker` — 배치 쿠커와 같은 꼴)가 Cooked 인코딩 뒤 임시 Registry에서 만든다(`RecodeLevelBodyCooked` 콜백). Cooked 본문에 실리지 않은 노드의 행과 쿠커 없는 타입의 행(Info)은 버리고, 쿠커가 있는데 런타임 hook이 없으면 쿠킹 `Unsupported` | 에디터 byte 그대로 — 쿠킹 패키지에 편집 원천이 남는다. 정확한 TypeId로만 찾기 — 파생 지형 component의 쿠킹 데이터가 조용히 사라진다. 쿠커 없는 타입을 오류로 — native 편집 데이터는 정의상 편집 전용이라 쿠킹 데이터가 필요 없는 타입도 막힌다. Strip 뒤 노드로 거르기 — graph Exclude가 빼는 노드의 행이 남아 로드가 `CorruptPackage`가 된다 |
| LP-D22 | 행마다 너겟(키 = 처리기·노드 타입·프로필 설정·쿠커 키 입력 — 지형은 이웃 가장자리 해시 포함)으로 component 단위 증분 쿠킹(7.5절) | 레벨 단위 cookKey만 — component 하나 고쳐도 모든 행 쿠킹을 다시 한다 |
| LP-D23 | 런타임은 타입 hook `ReadCookedLevelData`(ObjectRuntime·MetaCompiler 함수표 칸, base에서 물려받음)를 `LevelBodyLoaded` 콜백(Commit 뒤·편입 전 — `Result`를 돌려주게 바꾼다)에서 부르고, 대조·읽기·hook 실패는 레벨 로드 실패다(편입하지 않는다). 다만 LP9로 건너뛴 노드의 행은 버리고 Warning이다. 풀기는 worker에서 한다 | 모듈별 함수 등록 표 — World·LevelAssets 의존 방향과 등록 시점(모듈 로드 순서)을 형마다 맞춰야 한다. 실패한 행만 빼고 편입 — 쿠킹 데이터 없는 지형이 보이지도 충돌하지도 않은 채 남는다. 콜백 void 그대로 — 실패해도 편입이 돈다 |
| LP-D24 | 쿠커는 같은 레벨 행만 본다(다른 레벨의 같은 LOD 그룹 이웃은 "없음"으로 키·가장자리에 든다 — Terrain TN12 한계). 스트리밍 레벨은 원본이 레벨 하나라 행을 셀로 나누기 전에 같은 레벨 조회로 끝난다([WorldStreaming](../WorldStreaming/03-Cook.ko.md) 3.1절) | 지금 레벨 사이 조회 — 셀 경계·로드 단위가 아직 없고, 다른 레벨 행을 의존으로 열면 레벨끼리 쿠킹이 묶인다 |
| LP-D25 | 타입이 달라진 행(형 교체 등)은 명시로 버리는 길(`DropLevelComponentData`·명령 `level-data-drop --mismatched`)로 읽기 전용을 푼다. 배치 prefab이 펼친 객체의 native 편집 데이터는 레벨에 저장하지 않고 Warning이다 | 열기가 자동으로 버림 — 데이터를 조용히 잃는다. 펼친 객체 행 저장 — 원형은 prefab 패키지이고 다시 펼치면 원형 값으로 돌아간다 |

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
| TNR13a | Actor·Component 데이터 형식과 에디터 저장·열기(7.3절) — 끝 | 에셋 | LP3·Strata NP1 |
| TNR13b | Actor·Component 데이터 쿠킹 쿠커·sidecar와 런타임 hook·로드(7.4·7.6절) | 에셋 | TNR13a·LP5 |
| TNR13c | 행 너겟 — component 단위 증분 쿠킹(7.5절) | 에셋 | TNR13b |
| LP7w | World: `RemapEntities`(6.10절 — WE1b `ReissueEntityGuids`와 공용) | World | LP3w |
| LP7 | 복제 hook 칸과 `LevelAsset` 복제 hook | 에셋 | LP3·LP7w |
| LP8 | Sparks 클래스 Actor(의존 없음 — 프로그램 등록, 쿠킹 등록, 임시 Registry binder, 클래스 모듈 cookKey). LP8a 레벨 쪽 interface·연결, LP8b1 Tryout 복사 binder 인자, LP8b2 끝단 시험 | 에셋 + Sparks(EI6f3b) | LP5·EI3(LP8a), EI6f3b1(LP8b1), EI6f3b2(LP8b2) |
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
  - 진행(2026-12-04, LevelLoaderTests): 단독·인스턴스 편입과 같은 Entity ID `AlreadyExists`, Hard 대상 선상주, sidecar Zstd·패키지 안(서버 프로필) 본문, worker 검증과 검증 task 취소 `Cancelled`, 본문 읽기 창 취소, World 종료 `ShuttingDown`, 손상 sidecar `CorruptData`와 World 불변, 인자 오류. 에셋 대기·검증 창 취소. 목록 밖 Soft 값 Warning(Stats outsideSoftReferences). 지문 다름 `Unsupported`(진단 UnsupportedVersion — 로더 경로). `UnloadLevel` 뒤 Level 회수 다음 lease 해제(keepAlive — 레벨 패키지와 Hard 대상이 내려감), 쿠킹 Strip 뒤 EditorOnly 객체 없음. LD5 cooked 재검사는 `AdoptLevelBody`의 `LevelBodyAdoptChecks::cookedLoad`(로더가 켠다 — 위반이면 Error 로그와 `CorruptData`)로 연결했다(레벨 스크립트 규칙 위반 시험과 실패 뒤 회수 확인은 LevelScript LS2의 `LevelPackage_LevelScriptCookedLoadRejects`). 로더 callback은 오류 코드만 주므로 위반은 `CorruptData`와 Error 로그다(진단 `CorruptPackage`는 로더 진단 자리가 생기면 맞춘다). 건너뛴 노드가 있는 본문의 클러스터 가입은 LevelBody_SkipsUnknownTypes가 본다. 한계: LP9가 고아로 만든 노드(건너뛴 노드를 거쳐야만 닿던 객체)의 Outer가 Level이면 Level 아래 객체로 클러스터에 들어가 Level과 함께 산다(작은 누수 — 결과는 같다). 저장 비용: SaveLevel은 EditorSave 검증 두 번 + 인코딩으로 본문을 세 번 훑는다(큰 레벨 저장 측정은 LevelBench 후속). 클러스터 가입(LevelLoader_JoinsLevelCluster — Actor가 Level 클러스터 소속).
- LP6: 다른 Level 값마다 행, 대상이 상주하지 않으면 이전 행 이어 씀, 둘 다 없으면 경고, 표가 Soft 의존·`cookSoftReferences` 따름, 낡은 행이어도 Resolve 같음, 행 대상 타입 틀림 `TypeMismatch`.
  - 진행(2026-12-04, LevelEditingTests — LP3d SaveLevel이 채운다): 다른 Level 값마다 행(대상 Level의 패키지), 대상이 상주하지 않으면 이전 행 이어 씀, 둘 다 없으면 경고(`unresolvedEntityLevels`), 행의 레벨이 Soft 의존(Hard 아님), 행 대상 타입 틀림 저장 `TypeMismatch`(related = 그 대상). "낡은 행이어도 Resolve 같음"은 구조로 성립한다(`World::Resolve`가 표를 보지 않는다 — 4.4절).
- LP7: 4.2절 시험.
  - 진행(2026-12-04, LevelEditing_DuplicateRemapsEntities — 4.2절 "LP7 구현"): 프리팹 배치 몫 말고 전부. 프리팹 배치·펼친 노드 참조는 PF5 뒤.
  - 진행(2026-12-09, Prefab PF5g1 — 14.9절): 프리팹 배치 몫 끝(instanceGuid·펼친 노드 파생 값·override payload·행 대상 다시 매기기, 원본과 사본을 한 편집 World에 열기).
- LP8: Sparks 클래스 Actor가 든 레벨 저장 → 쿠킹 → 로드(3.7절 — LevelScript는 LevelScript 단계 뒤 같은 길).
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
| [LevelScript](../LevelScript/README.ko.md) 544행 표 | 레벨 패키지 단계 = 이 문서 | LP3 |
| [ChangeNotification](../ChangeNotification.ko.md) CN-D30, [Strata](../RocksStrata/40-PeerRequests.ko.md) 40.8절 1 | `NativeEditDataPurpose::LevelSave`(레벨 저장·열기 — 7.3절) | 끝(TNR13a — ChangeNotification 개정 23, Strata 40장 개정 22) |
| [Terrain](../Terrain/10-StagesRequests.ko.md) 10.2절 TNR13 행·2.3절 | 표 필드 이름 `componentData`, 편집 원천 저장 = `WriteNativeEditData`(용도 `LevelSave`), 쿠커 `LevelComponentDataCooker`, 런타임 hook `ReadCookedLevelData` — Terrain 담당에 알림 | TNR13a 착수 전 |

## 5.5 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 10 | 2026-12-16 | TNR13b3 세부(7.6절): `LevelBodyLoaded`가 `Result`를 돌려줌·실패면 편입 없음, 로더 행 표 검사·행마다 읽기 칸(sidecar·패키지 안)·취소·종료, 검증 자리 풀기, `ApplyLoadedLevelComponentData` 규칙(LP9 버림은 건너뛴 노드가 있을 때만, 나머지 `CorruptData`), `SkippedComponentData`. 리뷰 반영: LP9에서 노드를 못 찾는 행도 버림(경로 중간 객체가 빠진 경우 — 에디터는 읽기 전용), 로드 오류 이름 `CorruptData`, `Fail`이 걸린 읽기 취소, Zstd buffer 용량째 놓기, hook은 객체 밖 부작용 없음 |
| 11 | 2026-12-16 | TNR13c 세부(7.5절): 쿠커 입력에 `index`(의존 지문), bucket `level_component`, 행 키 순서(머리·노드 형·쿠커 형·프로필 설정·`WriteComponentKey`), 값 하나(빈 byte 포함), 꼴이 다른 적중 `Reject`, 조회·Put 실패는 required만 실패, verify 대조 `NuggetMismatch`, 처리기 판 그대로. 7.8절 gate 취소 완료는 별도 스레드. 리뷰 반영: 행 키에 처리기가 쿠커의 `WriteLevelKey` 출력과 자기 에디터 byte hash를 직접 넣음(쿠커 설정 변경 때 낡은 byte 재사용 방지), 계약에 노드 리플렉션 값·간접 의존 지문, Put은 쿠킹 패키지를 다 쓴 뒤 byte를 옮김(사본 없음), verify 아닌 `Conflict`는 Warning, `index`는 null이 아님 |
| 12 | 2026-12-16 | 3.7절 다시 씀(Sparks 세션과 맞춤): Sparks 클래스는 프로그램이 등록 — 스크립트 에셋 Hard 참조를 거둠(02장 표·2.4절도), 등록 없음은 LP9, 쿠킹 프로세스 등록(Sparks 몫 — 실패면 그 레벨만 실패), 임시 Registry는 `LevelScriptRegistryBinder`로 runtime을 묶음(객체를 만들므로 — g2-D3), cookKey에 클래스 모듈과 그 import 닫힘의 `(경로, contentHash)`(`LevelScriptClassKeySource`), Bind·Release는 session 소유 스레드. LP8은 EI6f3b 뒤 |
| 13 | 2026-12-16 | LP8을 LP8a(레벨 쪽 interface·연결 — 시험 구현)·LP8b(실제 Sparks 클래스 끝단 — EI6f3b 뒤)로 나눔. LP8a 세부(3.7절): `LevelScriptHooks.h`, binder는 LevelAsset hook 표 확장(쿠커·버리기 검사·복제가 같은 표 — Tryout 복사는 LP8b에서 Strata와), Bind는 임시 Registry 생성 직후·Release는 Shutdown 뒤, 키 공급은 처리기 등록·`WriteDerivedKey` 끝 |
| 14 | 2026-12-16 | LP8b Tryout 복사 binder 경로(3.7절 — Sparks와 맞춤): `EncodeLevelForTryout`·`AdoptTryoutLevel`에 binder 인자(null이면 묶지 않음), 편집 쪽은 `ShellTryout`이 편집기 hook 표에서, Tryout 쪽은 `PopulateTryoutWorld`가 그 World의 Sparks session에서(찾기 함수는 EI6f3b 상세). LP8a 계약(Shutdown 실패면 Release 없음, scope는 binder가 엶)은 ScriptRuntime 32.124절 lp8-D3에 기록됨 |
| 15 | 2026-12-16 | WorldSettings WT2(Docs/Design/WorldSettings 4장): 새 레벨 본문에 WorldSettings(3.2절), 저장 검증 규칙과 진단 셋(6.4절), 5단계의 편집 수리·`main`·`PrepareLevelBody`·`AdoptPreparedLevel` 나눔(3.3절) |
| 16 | 2026-12-16 | LP8b를 LP8b1·LP8b2로 나눔(3.7절 — ScriptRuntime 32.128절 EI6f3b 상세를 따름): Tryout 쪽 binder는 값 객체 `ScriptWorldRegistryBinder`(Developer `ScriptLevelHooks` — EI6f3b2). LP8b1은 두 복사 함수의 binder 인자(기본 인자 없음)·`ShellTryout`의 셸 hook 표 binder·`TryoutSession`은 null(EI6f3b2가 바꿈)·시험 binder 시험, LP8b2는 실제 Sparks 클래스 끝단 |
| 17 | 2026-12-17 | Tryout 편입 나눔(3.7절 — RocksStrata 40.20절 TRP1a): `PrepareTryoutLevel`이 binder를 받고 `AdoptPreparedTryoutLevel`은 binder 없음, `AdoptTryoutLevel`은 둘을 잇는 것과 같다 |
| 18 | 2026-12-17 | LZ5c2a2(4.2절 — Localization 6.4절): 복제 사본 본문·override payload의 에셋 문구 재발급. 새 id는 `DeriveDuplicatedTextId(사본, 옛)`(결정적 — 묶음 기록 hook과 같은 값, a1 PackageWriter도 같은 함수), `WorldBodyRewrite::textCopy`, `RewriteWireTextIds`·`RewritePrefabOverrideTextIds`, `EntityRemapAssets::textCopy` |
| 19 | 2026-12-17 | LP8b2 세부(3.7절 — 시험만): 두 모듈 시험 프로그램(Marker `@save`·`@edit`·Transient 필드, 관계없는 Other), 저작 → 쿠킹 재료 → 게임 host 차례(같은 TypeRegistry), 시험 자리(ScriptLevelHooks 시험·EditorTests 셸 binder), 쿠킹 실패 code(미등록 `NotFound`·binder 없음 `WrongContext`), LP9 로드, 클래스 모듈 키, Tryout 복사 끝단(두 TypeRegistry), 셸 hook 표 binder의 복제·Encode. 시험하지 않는 것(LevelScript 키·에셋 리터럴·패키징 옵션·실제 Tryout Engine) |
| 25 | 2026-12-24 | Sparks binder를 `TypeRegistry`로 옮겨 레벨과 prefab이 함께 씀(3.7절 "지금 구조", ScriptRuntime 54장): binder 인자·hook 표 확장을 없애고 키 공급은 `ScriptClassCookSource`. cookKey가 클래스 목록 길이를 늘 써서 한 번 바뀐다 |
| 9 | 2026-12-16 | TNR13b2 세부(7.4절): 헤더 둘(입력·쿠커), 입력의 행 표·`Find`·임시 Registry 노드·접근 범위, 콜백 자리·인자, Cook 시작 표 검사·행 읽기 실패 `CorruptPackage`, 행 처리 순서와 진단 detail, 빈 `out`은 행 없음·byte 상한, 배치·codec, `WriteDerivedKey` 입력. 리뷰 반영: 쿠커 0이면 행을 읽지 않음, 행 읽기는 본문 읽기 전, 노드 찾기는 Strip 전(`locate` — 고아 행 `CorruptPackage`), 진단 규칙(쿠커 진단 인식·성공 뒤 비움·행 무관 detail `LevelComponentDataNoRow`·Error 로그), 입력 수명(쿠커 호출 동안·노드 읽기 전용 — TNR13c 영향) |
| 8 | 2026-12-16 | TNR13b1 구현과 리뷰 반영(7.6절): `ReadCookedLevelData` hook 감지는 선언 하나(주소)나 참조 호출 — 값 매개변수·다른 형식·static·이름 가림은 `RMC2907`, 계약 없는 오버로드 묶음은 hook 아님, 노드 함수 로그 규칙(hook 없음·조회 오류는 호출자가 알림), 접근 범위 |
| 7 | 2026-12-16 | TNR13a 리뷰 반영(7장): 건너뛴 노드 없이 등록되지 않은 형의 행은 대조 실패, 찾기의 `unchecked` 수와 명령 `UncheckedRows` 경고, 읽기 전용 집합은 `Close` 뒤 버리기, 버리기 저장 실패의 메모리 되돌림, 저장 실패 때 bulk 떼기·이어 쓰기 규칙, 시험 추가(7.8절) |
| 6 | 2026-12-16 | TNR13a 구현 끝(7장): 키 순 (entity (high, low), subPath byte)과 표 규칙 헤더 `LevelComponentTable.h`, 행 찾기·버리기 API 서명, TNR13a 동안 쿠킹은 행을 모두 뺌(Info), 구현한 시험 목록(7.8절) |
| 5 | 2026-12-16 | 7장 Actor·Component 데이터(Terrain TNR13 — 방식 (가)): `LevelAsset.componentData` 표, 에디터 byte = native 편집 데이터 hook(용도 `LevelSave`·노드 하나용 함수), 저장 hash 재사용·사본 저장, 열기 대조 실패는 읽기 전용·행 버리기 명령, 쿠커(base 사슬·Cooked 노드만)·행 너겟(이웃 가장자리 키), 런타임 hook `ReadCookedLevelData`·`LevelBodyLoaded` Result·LP9 행 버림. 결정 LP-D17–LP-D25, 단계 TNR13a–c. 설계 교차 검증 1회(필수 5·권장 12·사소 5) 반영 |
| 2 | 2026-12-04 | World 몫 6장(rocks-e8 — 교차 검증 1회 반영): 결정 LP-W1–LP-W15, 2.3·3.1·3.2·3.3·3.5·4.1·5.3절의 맞물린 문장 정정, World 단계 LP1w–LP3w·LP7w. WorldEditing 개정 6·Strata 8.5절 반영 |
| 1 | 2026-12-04 | 에셋 몫 초안(rocks-73). 설계 교차 검증 1차(필수 9·권장 14·참고 9)와 2차(필수 2·권장 3·참고 6)를 반영했다. World 몫 6장은 rocks-e8 |
