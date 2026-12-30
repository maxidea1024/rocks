# prefab 설계 — PF7g0 클래스 migrate 등록 칸

[목차](README.ko.md)

### 16.35 PF7g0 상세(개정 138)

16.4절 P7-D10이 PF7g(override 마이그레이션) 앞에 둔 일이다. 3.7절 override 마이그레이션은 노드 타입의 migrate를 부분 Record에 적용한다. 그런데 지금 등록 마이그레이션 칸은 struct에만 있다(`RuntimeStructOps::migrate`). 클래스 Record는 graph 로드 옵션 콜백(`ObjectGraphLoadOptions::migrate`)으로만 올릴 수 있다. 엔진의 graph 호출자(패키지 로더·`LevelBody`)는 이 콜백을 넘기지 않는다. 그래서 낮은 스키마 버전의 클래스 노드는 `Unsupported`다([레벨 패키지](../LevelPackage/03-SaveLoad.ko.md) 3장이 "별도 단계"로 둔 것). PF7g0은 클래스 migrate를 타입 등록에 싣고, 생성기가 연결하고, graph 로드가 기본으로 찾게 한다. PF7g는 이 칸을 부분 Record에 쓴다.

#### 16.35.1 UE 근거

UE 5.8(로컬 클론 5.8.4, commit `f45729c0b6f097038e72b52d366a62baeca3275b`)에서 클래스 데이터를 올리는 코드는 클래스 자신의 가상 함수다. `UObject::Serialize(FArchive&)`(CoreUObject/Public/UObject/Object.h 388행)와 `PostLoad()`(346행)가 그 자리다. 클래스는 `FArchive::UsingCustomVersion`(Core/Public/Serialization/Archive.h 2006행)으로 버전 키를 선언한다. 읽을 때 `CustomVer`(269행)로 저장 당시 버전을 보고 옛 값을 바꾼다. 가상 함수라 파생 클래스는 재정의하지 않으면 기반의 올리기 코드를 그대로 쓴다.

Rocks는 버전을 클래스 Record의 스키마 버전(`ROCKS_CLASS(Version = N)`)으로 둔다. 올리기는 Record 단위 migrate다(struct와 같은 모양 — [리플렉션 기초](../ReflectionFoundations.ko.md) 4.6절). UE의 "파생이 기반 코드를 물려받는다"는 버전 번호를 공유하는 경우에만 맞는다. 리플렉션 파생 클래스는 자기 Version을 가지므로 기반 migrate를 그 번호에 쓸 수 없다. native 파생(조상 배치·조상 버전 — 레벨 패키지 3.6절)만 물려받는다.

#### 16.35.2 결정

- **G1 이름**: `StructMigration`을 `RecordMigration`으로 바꾼다. struct와 클래스가 함께 쓰고, 모양은 그대로다: `Result<Array<uint8>> (*)(Allocator&, TypeId type, uint32 sourceVersion, uint32 targetVersion, Span<const uint8> record) noexcept`. 하위호환 별칭은 두지 않는다.
- **G2 칸**: `RuntimeTypeOps::migrate`(`RecordMigration`, 선택)를 더한다. 계약은 struct migrate와 같다.
  - `record`는 `type`·`sourceVersion` Record다. 결과는 넘긴 allocator로 만든 `type`·`targetVersion` Record다.
  - `type`은 저장된 노드의 TypeId다. native 파생 노드면 파생 ID다. 결과 envelope도 그 ID여야 한다(graph 로드가 다시 검증한다).
  - 순수 함수다. 전역 상태·Registry를 읽지 않고 아무 스레드에서나 불린다(graph 1단계가 Validate 스레드에서 부른다).
  - 실패는 그 로드의 실패다. 결과는 신뢰하지 않고 envelope·TLV를 모두 다시 검사한다(지금 옵션 콜백 규칙 그대로).
- **G3 등록 상속**: `TypeRegistry::Register`가 칸을 그대로 담는다. 조상 배치 타입(`ancestorFieldLayout` — native 파생)은 자기 칸이 비었으면 기반 레코드의 칸을 물려받는다. 스키마 버전도 조상 것이기 때문이다. 기반이 native 파생이어도 그 기반이 이미 물려받았으므로 사슬 전체가 풀린다. 리플렉션 파생(`completeFieldLayout`)과 손 함수표는 물려받지 않는다. 버전 번호가 자기 것이라 기반 migrate의 from·to 해석이 맞지 않기 때문이다. 레벨 패키지 3장의 "native 파생 노드는 가장 가까운 리플렉션 조상의 것으로 푼다"가 이 규칙이다.
- **G4 생성기**: MetaCompiler의 두 앞단(clang AST·헤더 앞단)이 `ROCKS_CLASS`의 `Migrate` 선언도 감지한다(지금은 struct만). 생성 `GeneratedType<C>::Ops`가 `ops.migrate = &C::Migrate;`를 싣는다.
  - 감지는 그 클래스가 직접 선언한 멤버만 본다. 파생이 기반의 `Migrate`를 이름으로 볼 수 있어도 연결하지 않는다(G3과 같은 이유).
  - 시그니처·noexcept가 다르면 생성 코드 컴파일이 거부한다(RMC3000 — 조용히 마이그레이션 없이 등록되지 않는다).
  - private `Migrate`는 struct처럼 `ROCKS_GENERATED_BODY`가 있어야 연결된다(없으면 RMC2000 — 생성 특수화가 friend여야 주소를 얻는다).
  - interface는 다른 경로라 해당 없다.
- **G5 graph 로드 기본 조회**: 저장 버전이 현재보다 낮은 클래스 노드는 다음 순서로 올린다(struct의 `migrateStruct` → `RuntimeStructOps::migrate` 규칙과 같다).
  1. `options.migrate`가 있으면 먼저 부른다.
  2. 그것이 `Unsupported`를 돌려주거나 없으면 노드 타입 lease의 `Ops().migrate`를 부른다.
  3. 둘 다 없으면 그 로드는 `Unsupported`다.

  `Unsupported`가 아닌 콜백 실패는 그대로 실패다(대체하지 않는다). 예산(`maxMigrationBytes`·`maxBytes`)과 재검증은 지금 그대로다. 높은 저장 버전은 지금처럼 `policy.newerVersion`이 정한다.
- **G6 호출자**: 패키지 로더와 `LevelBody`는 콜백을 넘기지 않는다. graph 로드가 기본으로 찾기 때문이다. 패키지 로더는 이미 편집기에서 낮은 버전을 통과시킨다.
  - World 본문(레벨·prefab)의 표 판정(`CheckWorldBodyTables`)은 graph 로드 앞에서 낮은 저장 버전 행을 모두 거부했다. 이것을 고친다.
  - Editor: 그 행 타입 lease의 `Ops().migrate`가 있으면 통과시킨다. 없으면 `UnsupportedVersion`과 "the type declares no Migrate" Log Error다.
  - Cooked: 낮은 버전도 `UnsupportedVersion`이다(다시 쿠킹 — 패키지 custom version 규칙과 같다). 원인 Log Error를 남긴다.
  - 표 행 버전과 노드 버전 대조는 둘 다 저장 버전(`GraphNodeSummary::version`)이라 그대로다.
  - 레벨 패키지 2.5절과 3장의 "클래스 마이그레이션" 항목을 이 결정으로 고친다.
- **G7 범위 밖**:
  - 부분 Record(`PartialRecord`)에 클래스 migrate를 쓰는 일은 PF7g다.
  - Sparks 스크립트 클래스(손 함수표)는 칸을 비워 둔다. 스크립트 클래스 버전 정책은 언어 쪽 몫이다.
  - 클래스 기본값 레코드(A5)는 현재 버전으로만 만들므로 해당 없다.
- **G8 공지**: Core 공개 형식(`RuntimeTypeOps`·`RecordMigration`)과 생성기가 바뀐다. push 뒤 peer 세션 전체에 공지한다(이름 개명·클래스 `Migrate` 사용법).

#### 16.35.3 시험

- **ObjectSerialization 손 등록**(`ObjectGraphTests`, 기존 `RegisterNode(types, version)`에 migrate 인자를 더함): `ObjectGraph_ClassMigrationUsesRegisteredMigrate`
  - v1 graph를 v2 등록(`ops.migrate` 있음)으로 읽으면 등록 migrate가 노드마다 한 번 불리고 성공한다.
  - `options.migrate`가 성공하면 등록 migrate는 불리지 않는다.
  - `options.migrate`가 `Unsupported`면 등록 migrate로 넘어간다.
  - `options.migrate`가 다른 오류(`CorruptData`)면 그 오류로 실패하고 등록 migrate는 불리지 않는다.
  - 등록 migrate가 버전을 올리지 않은 Record를 돌려주면 재검증이 거부한다.
- **생성 고정물**(`ReflectionTestFixtures/ClassMigrateFixture.h`, 시험 `GeneratedClassMigrateTests.cpp`):
  - `MigrateNode`(Version 2, public `Migrate` — v1의 옛 필드 ID `LegacyCountFieldId`를 `count`로 옮긴다)
  - `MigrateHidden`(Version 2, private `Migrate`)
  - `MigrateChild : MigrateNode`(Version 3, `Migrate` 없음)
  - 시험 내용:
    - 생성 ops의 칸이 각 클래스의 `Migrate` 주소다.
    - `MigrateChild`의 칸은 null이다(기반 것을 물려받지 않는다).
    - 손으로 만든 v1 Record graph를 읽으면 `count`가 옛 필드 값으로 채워진다.
    - `MigrateChild` v2 Record는 `Unsupported`다.
    - native 파생(`RegisterNativeClass` — `MigrateNode`의 조상 배치)은 레코드 칸이 `MigrateNode::Migrate`다. 그 v1 노드를 읽으면 migrate가 파생 TypeId로 불리고 성공한다.
- **World 본문**(`LevelAssets/Tests/LevelBodyClassMigrateTests.cpp` — `LevelBody_ClassMigrationOpensOlderBody`):
  - `MigrateNode`를 v1 스키마로 등록한 Registry에서 저장·`DescribeLevelBody`한 본문을 v2 등록으로 연다.
  - Editor는 세 단계를 마치고 등록 migrate가 노드마다 한 번 불리며 값이 남는다.
  - Cooked는 `Unsupported`·`UnsupportedVersion`이고 migrate를 부르지 않는다.
  - migrate 칸을 비운 v2 등록은 Editor에서도 `Unsupported`·`UnsupportedVersion`이다.
- **메타 도구 시험**(`MetaTests`): 다음을 본다.
  - 클래스 public·private `Migrate` 연결
  - `Migrate` 없는 파생에 칸이 없음
  - 클래스 `Migrate` 시그니처 거부(RMC3000)
  - `ROCKS_GENERATED_BODY` 없는 private 클래스 `Migrate` 거부(RMC2000)
