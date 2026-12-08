# Rocks Foundation 최초 구현 상태

기준일: 2026-11-11. 이 문서는 **Core·Object의 첫 실행 가능한 구현 범위**를 기록한다. C00–C13 전체 완료, Foundation Gate 통과, 제품용 엔진 완성을 뜻하지 않는다. 설계 PDF와 작업 CSV는 목표 기준이며 실제 진척은 이 문서와 실행 증거를 함께 확인한다.

현재 소스는 Name·Text·플랫폼 기반 위에 worker 실행기, 점진·병렬 GC, Clang 생성 리플렉션과 객체 그래프 직렬화, C#/.NET 기반 빌드 도구를 포함한다. 아래 실행 기록과 [5차 검증 기록](../Reviews/ImplementationRound5.FoundationValidation.ko.md)은 각각 해당 당시 소스에 대한 결과다. Windows 검증은 아래에 각각 해당 소스 시점으로 기록하며, 과거 CI를 현재 소스나 macOS의 통과 근거로 사용하지 않는다.

신규 Stack·Binned·가상 메모리 코드는 테스트와 하네스를 포함한다. 할당기 추가 당시 소스의 Windows Core Debug·Release 및 Foundation Debug·ASan 검증은 통과하였으며, 이후 변경된 소스와 macOS 빌드·실행의 통과 근거는 아니다. 가상 메모리의 OS 실패·부분 변경 fault injection은 보강해야 한다. Windows에서 mimalloc v3.6.1을 별도 scratch probe로 연결한 결과는 통과하였으나 제품 빌드·배포 통합이나 macOS 검증은 아니다. jemalloc·TCMalloc의 실제 제품 연결 및 성능은 미검증이다.

할당기 추가 당시 Windows 검증에서 Core Debug·Release는 각각 PASS였고, Core Release는 native 211건과 harness 50건을 실행하였다. Foundation Debug는 native 298건·harness 57건·meta 41건, Foundation ASan은 native 298건·harness 58건·meta 41건이 PASS였다. build evidence는 실행 중 source가 안정적이고 runner report가 당시 실행한 소스에 해당함을 기록한다. 이 결과는 제품 성능, 외부 공급자 제품 통합 또는 macOS 실행을 보증하지 않는다.

이전 경로·파일 I/O 변경의 Windows Foundation 검증에서 Debug는 native 354건·harness 65건·meta 41건, ASan은 native 354건·harness 66건·meta 41건이 PASS였다. 두 실행의 build evidence는 `sourceStableDuringRun=true`, `runnerReportCurrent=true`를 기록한다. 전체 `clang-format` 검사도 PASS였으며, 별도 빌드 도구 회귀는 해당 실행 시점에 18개 그룹 PASS였다. 결과는 각각 `out/final-platform-foundation-debug/`, `out/final-platform-foundation-asan/`과 `out/path-build-tests.log`에 기록되어 있다.

두 Foundation 실행에서 파일 symlink fixture는 호스트 권한 또는 파일시스템 제약으로, 메타컴파일러 symlink fixture는 Windows 계정 권한 제약으로 생성이 건너뛰어졌다. 당시 전체 PASS에 포함된 해당 테스트는 링크 동작의 실제 검증으로 간주하지 않았다. 이후 Windows 개발자 모드를 활성화하고 별도로 재검증한 결과는 아래에 기록한다. 현재 변경분의 macOS 실기기 빌드·실행, 실제 OS close 실패 강제 주입은 미검증이다. 전체 stat, 디렉터리 생성·열거, 복사·이동, flush·truncate, 비동기 쓰기·scatter/gather·우선순위, mapping·watch와 wrapper chain 관리자는 후속 범위다. 비동기 위치 지정 읽기(`Platform/AsyncFile.h`)는 아래 2026-11-11 절에 기록한다.

이전 Core 공용 기능 확장의 Windows 검증은 Foundation Debug native 407건·harness 66건·meta 41건, Foundation ASan native 407건·harness 67건·meta 41건, Core Release native 320건·harness 59건이 각각 PASS였다. 세 빌드 evidence 모두 `sourceStableDuringRun=true`, `runnerReportCurrent=true`이며 `clang-format`도 PASS다. 당시 파일 및 메타컴파일러 symlink fixture는 권한 제약으로 SKIP되었다. 이후 별도 재검증에서 두 fixture가 실제 실행되어 통과했다. 현재 변경의 macOS 실기기 빌드와 테스트는 미검증이다.

## 1. 현재 동작하는 경로

`Base → PlatformBase → Core → MetaSchema/Task → ObjectRuntime`을 기반으로 `Serialization → Core`, `ObjectSerialization → ObjectRuntime + Serialization`을 연결한다. CPU 전용 테스트 호스트에서 실제 worker, 생성 리플렉션, 객체 그래프 저장·복원과 비이동 점진·병렬 GC를 실행한다. 기존 InlineExecutor와 full STW collector는 기준 경로로 유지한다. 객체 변경은 단일 소유 스레드이며 병렬 marker와 mutator를 동시에 실행하지 않는다.

엔진 소유 Runtime과 공개 API에는 STL을 사용하지 않는다. C++23, 예외 비활성, RTTI 비활성, 공개 헤더 단독 컴파일, 경고를 오류로 처리하는 설정을 사용한다. OS/컴파일러 기반 기능은 Platform과 compiler intrinsic 경계로 제한한다.

## 직관적 API의 현재 상태

직관적인 사용법과 오류·수명 안전성은 전체 계획의 공통 요구다. 현재 `TypeRegistry::IsA()`는 `Result<bool>`을 반환하므로 조건문의 성공 여부와 상속 여부가 혼동될 수 있어 후속 개선이 필요하다. 현재 생성 헤더를 포함한 타입은 `TypeIdOf<T>()`와 `TypeOf<T>()`로 정적 ID와 schema를 얻고, 유효한 객체 Borrow에서는 `GetType()` 또는 `TryGetType()`으로 실제 등록 타입 lease를 얻는다. lease의 `Id()`는 값이며 `Name()`·`Schema()`·`Ops()`의 뷰와 참조는 lease 수명에 종속된다. `T::StaticType()` 멤버와 클래스 자체를 데이터로 다루는 전체 메타클래스 기능은 별도 후속 범위다. 새 코드에 대한 플랫폼별 실행 결과는 과거 검증 기록과 구분한다.

## 런타임 클래스 기능의 현재 범위

현재 타입 메타데이터와 `TypeLease`, `TypeRegistry`는 클래스 정보와 수명을 관리하는 기초다. 다음 리플렉션 보강(리플렉션 B9 — 값 종류·지정자·경로·텍스트 codec)은 [리플렉션 B9](../Design/ReflectionExtensions.ko.md)에 있고, 구현은 B9a1(값 종류 성질 표 — 런타임 `ValueKindProperties`·MetaCompiler `ValueKindTable`과 대조 헤더, 동작 불변)과 B9a2(정수 폭 `int8`·`int16` 필드·struct 멤버·배열 원소 — wire I64와 범위 검사, enum underlying을 UE와 같은 정수 8종으로), B9a3(Serialization wire Optional 14·Set 15·Map 16·InstancedStruct 17·Text 18의 reader·writer와 ValueArray 원소 tag 확장 — 그 wire를 쓰는 값 종류의 codec 연결은 뒤 단계), B9b1(Core `Transform3f`·`Transform3d` — 정밀도가 하나인 TRS와 세 Transform 사이 변환), B9b2(STRUCT `Atomic` 지정자·`TypeFlags::Atomic`·RegisterStruct의 struct 플래그 mask·descriptor flags·`StructView::IsAtomic`, Core 값 타입 미러 17종(Transform3f·3d 추가) 중 Transform을 뺀 16종 Atomic — 통째 단위의 차이 쓰기·override·되돌리기는 A5, 되돌리기는 struct 통째 되돌리기 후속과 함께), B9c1(Core `NamePool::TryFind` — intern·할당 없는 조회, pool 없는 원문 비교 `NameTextEquals`, base·번호 분해 `SplitNameText`), B9c2(리플렉션 `Name` 값 종류 — 클래스 필드·struct 멤버·`Array<Name>` 원소, 표시 문자열 wire, `RegistryOptions::names` pool과 쓰기·저장의 토큰 검사, 복원 1단계 수집·2a 일괄 intern·작업량 선청구, 관찰 struct의 Name 제한), B9d1(리플렉션 `WeakObjectRef<T>` 값 종류 — 클래스 필드·struct 멤버·`Array<WeakObjectRef>` 원소, 문맥 weak 참조 쓰기·읽기, 저장 정책별 처리와 Include 지연 덮어쓰기, hook `weak`, 쓰기의 생존·기대 타입 검사, 도달 검사·GC·관찰 struct 제외), B9d2(`ClassRef<Base>` 값 종류 — 클래스 필드·struct 멤버·`Array<ClassRef>` 원소, 쓰기·저장·복원의 등록·Base 파생 검사, decode 정책 `unknownClass`와 진단 `UnknownClassReference`, 타입 도구 이름 `ROCKS_CLASS`·`ROCKS_STRUCT`(`Name=`)·`TypeSchema::toolName`·TypeRegistry 색인 `AcquireByToolName`·파생 조회 `AcquireDerivedClass`), B9e(`Optional<T>` 값 종류 — 클래스 필드·struct 멤버, 내부는 단일 값·String·Name·enum·값 struct, wire Optional(present byte), 누락 = 기준과 unset의 구별, FieldValue `present`·필드 단위 aggregate 판정 `FieldIsAggregate`, 경로 `PathEmplaceOptional`·`PathResetOptional`·unset 멤버 `OptionalUnset`, 최상위 Optional<struct>의 1단계 선청구, 객체 allocator 공개 조회 `ObjectAllocator()`)와 B9f1(Core `OrderedMap`·`OrderedSet`·`SeededHash`), B9f2(`OrderedMap<K, V>`·`OrderedSet<T>` 값 종류 Map·Set — 클래스 필드·struct 멤버, 키·원소는 정수·Bool·enum·Guid·AssetId·Digest·String·Name·Soft·ClassRef, 값은 단일 값·값 struct, wire Map·Set(삽입 순서), `FieldSchema.key`와 키 enum 의존(`keyNativeType`·`FieldKeyEnum`), 1단계 키 중복 판정(String byte·Name 규칙 — InvalidArgument)과 키 자리의 값 대체 정책 거부, 진단 경로의 항목 삽입 순번, 저장의 MaxElements, 필드 통째 저장·복원), B9f3(경로 key 단계 — `PathSelector`·`PathKey`(키 wire 정규형 `AppendPathKey`·`ReadPathKey`)·키 값 비교 `SamePropertyPath`, Map 항목 `PathRead`·`PathWrite`(넣기·교체)·`m[k].member`, `PathInsertKey`(Set 원소·Map 값 struct 기본 값)·`PathEraseKey`·`PathContains`·`PathCount`·`PathClear`, Name 키의 할당 없는 조회, 문자열 경로 key 텍스트·따옴표 문법·Soft·ClassRef key 텍스트 hook, Core OrderedMap·OrderedSet의 2단계 예약 `PrepareReserve`·`CommitReserve`와 게시 뒤 옛 저장소 반환), B9g(정적 배열 `T x[N]` 값 종류 StaticArray — 클래스 필드·struct 멤버, 원소는 성질 표 정적 배열 원소 열(ObjectRef·참조 struct 원소 포함 — Registry 컨테이너 없이), wire는 배열과 같고 decode는 count = N만 받음, `[i]` 경로와 삽입·삭제·비우기의 `FixedLength`, NATIVE 형질의 C 배열 특수화, 성질 표 대조 시험), B9f4(`ObjectRefMap<K, T>` — Registry 편집·staged·Trace·관찰자·경로·그래프), B9h1(필드 플래그 DuplicateTransient·NonTryoutDuplicateTransient·SaveGame·TextExportTransient, 포함 필터 `includeFlags` — 멤버마다 자기 플래그, Atomic 통째), B9h2(클래스 Transient·Deprecated — 저장 정책 `UnsaveablePolicy`, 저장 불가 조상 제외, 로드 진단, ClassRef 쓰기의 Deprecated 거부와 같은 값 재기록 허용, Within — `OuterSummary` 타입·정체성 규칙, RMC2208·2209), B9i1(Core `JsonWriter::Float`·`JsonValue::Position`·StringSplit escape·JSON 멤버 색인 seed 해시), B9i2(객체 변경 표지 `MutationStamp`·묶음 게시 구간 `BeginBatchPublish`), B9i3a(새 모듈 ReflectionText — 용도 `TextUse`의 출력·입력 제외 판정, 진단 모음 `TextDiagnostics`, codec 옵션 `TextCodecOptions`), B9i3b(명령행 값·경로 표기 — `TextCodecContext`·`ResolveTextPath`·`ParseTextValue`·`FormatTextValue`, 참조 resolver hook, 경로 key와 공유하는 단일 값 표기 `Object/ValueText.h`), B9i3c0(타입 무관 값 연산 `ValueCopy`·분리 상자 `PathDetach`·`PathPrepareAttach`), B9i3c1–c4(대입 묶음 `PrepareAssignments`·`Append`·`Touches`·`Publish` — 값 단위, 단일 참조 단위, Registry 컨테이너 단위와 참조 struct `{}`, StructRefArray 원소 지우기·비우기), B9i4(JSON export·import `ExportJson`·`ImportJson`·키 열거 `PathReadKeys`)와 그 묶음 리뷰 반영(통째 값 같은 값 무동작·ReadOnly 호출 끝 대조, Append 호출 오류 뒤 게시 거부, MergeByKey 준비 상태, 경로 해시 색인, 버린 단위의 고정 해제)까지다. 등록된 `TypeId`는 `ObjectRegistry::NewObject<Object>(access, typeId)`를 통해 낮은 수준의 런타임 객체 생성 경로에 전달할 수 있다. 타입 제한 클래스 참조, 클래스 기본값 레코드(UE CDO 대신 불변 레코드 — 아래 설계 문서의 '클래스 기본값 결정', A5), 함수 리플렉션, 에디터 클래스 선택과 모듈 reload 대응을 포함한 전체 메타클래스 기능은 별도 후속 범위다. 요구·수명 규약·검증 계획은 [런타임 클래스 메타데이터 설계](../Design/RuntimeClassMetadata.ko.md)에 정리한다.

## 2. 모듈·파일과 구현 범위

| 작업 | 현재 구현 | 아직 구현하지 않은 범위 |
|---|---|---|
| C00 | .NET 10 SDK 고정, C# `*.Build.cs`/`*.Target.cs` 모듈·타깃 규칙, MSBuild 진입점, 네이티브 작업 그래프·로컬 증분 검사, 설치 SDK·외부 게임 빌드, C# 검사 하네스·서식/STL/경고 검사, 단독 헤더 검사, 모듈 템플릿 plan/apply/validate, CI 정의 | 분산 빌드·공유 artifact 캐시, PCH·unity·공유 라이브러리, 완전한 SDK 패키징, 전체 프로젝트·컴포넌트·프리팹 템플릿, 복구 저널 |
| C01 | Base 정수 타입, Guid POD, checked arithmetic | 전체 ABI·compiler 추상화 |
| C02 | 정렬 할당, 가상 메모리 예약·commit·decommit·release, 단조 시계, 스레드 식별, Thread/Mutex/CV/Event/Semaphore, 스레드 이름·우선순위·스택 크기(`ThreadOptions`), 최소 fatal sink, 플랫폼 경로 선택과 초기 동기 파일 I/O | 가상 메모리 OS 실패·부분 변경 fault injection, 파일 기능의 OS close 실패 강제 주입과 macOS 실행 검증, RWLock, thread affinity·취소 |
| C03 | Result/Error, Move/Forward, 범용 Base/TypeTraits, `Optional`, `ScopeExit`, `Tuple`(구조적 바인딩 포함), `Variant`, `Delegate`/`MulticastDelegate`, `UniquePtr`, `SharedPtr`/`WeakPtr`/`SharedRef`/`EnableSharedFromThis`(사용자 deleter `TryAdopt`·aliasing 포함), `UniquePtr<T, Deleter>`, CRC-32·Base64, RFC 3986 URI 분해·상대 참조 해석·정규화·percent encoding | delegate payload·GC 객체 바인딩·스레드 안전 모드·Event, 여러 Variant 동시 Visit, 압축, IDN·IRI |
| C04 | SystemAllocator·ArenaAllocator·StackAllocator·PoolAllocator·BinnedAllocator·BudgetAllocator·DebugAllocator, 프레임 수명 arena `FrameArena`(소멸자 등록·스레드별 writer·블록 재사용), 외부 backend와 벤더 함수 바인딩, 소유권 ledger·통계 | 자동 일괄 해제 stack·thread cache·page guard, 실제 공급자 제품 통합·플랫폼 검증, 주소 검색 최적화·성능 측정 |
| C05 | Array·Span·BitArray·HashMap·HashSet·OrderedMap·OrderedSet(삽입 순서 보존, 기본 해시는 seed를 넣은 SipHash-2-4 `SeededHash` — 리플렉션 B9f1)의 부분 구현과 STL 호환 반복자(contiguous·random-access·forward, HashMap 구조 변경 후 반복자 사용은 Fatal), 배열 삽입·삭제·크기 조절·추가·검색, 비트 단위 검색·집합 연산 및 실패 시 상태 유지 | queue·inline·sparse/stable-slot, 범용 알고리즘·추가 범위 연산, Map/Set 정책, 내부 콜백 재진입 완전 진단 및 장시간 성능 검증 |
| C06 | Function, ModuleLease, InlineExecutor와 WorkerScheduler, 의존성·취소·drain, 전용 lane 실행기 `DedicatedLane`(Thread·Inline 모드)·작업 lane 표지 `TaskLane`, 순서 전용 선행·직렬 체인 `SerialTaskChain`·범위 병렬 `ParallelFor`, 고정 용량 로그·프로파일 scope, assert, 음성 대조군 | priority/work-stealing/fiber scheduler, 비동기 로그 writer·viewer |
| C07 | C# Clang AST 메타 생성·선언 검증, CLASS/PROPERTY·typed 필드 접근·자동 Trace, 상속 metadata IsA, 깊은 복사·revision/module lease, Archive/Record·객체 그래프 직렬화 | 자동 메타 unit 발견·프로젝트 전역 ID 검증, 범용 native 상속 cast, method/enum/container reflection, compile DB 입력 재구성·생성 캐시·외부 에셋 참조 |
| C08 | 비이동 64-slot chunk, registry domain·generation, 고갈 슬롯 격리, 진단 캡처, chunk 포인터 표 O(1) handle 조회·빈 슬롯 목록(LIFO)·회수 대상 목록·상태 전이 갱신 통계 | 대규모 벤치마크(pause percentile) |
| C09 | RootRef/WeakObjectRef/ObjectRef/Borrow/BackendLease, 문맥·스레드 검사 | root owner chain, 전체 safepoint 시스템 |
| C10 | 비공개 생성 트랜잭션, 간선 검증 후 일괄 공개, 역순 롤백 | ClassDefaults·instancing, 트랜잭션 활성 중 GC, 전체 lifecycle hook |
| C11 | full STW와 점진 mark/sweep, 삽입 장벽·cutoff, 선택적 병렬 mark, soft 시간·작업량 예산, OOM 시 sweep 금지·독립 oracle | 다중 mutator·동시 필드 스캔, hard deadline, 병렬 sweep·cluster·대규모 성능 검증 |
| C12 | logical destroy·retire·실제 회수 분리, Busy 종료·재시도, 모의 backend lease | 실제 GPU/IO/audio 연동, 장시간 시스템 스트레스 |
| C13 subset | 자체 UTF-8 String/StringView 검색·분리·치환 일부와 code point 단위 Left/Right/Mid·개수·순회, Name의 ASCII 비교·표기·None·번호와 pool/lease 수명·intern 없는 조회·pool 없는 원문 비교, Path 문자열 처리와 String `/`·`/=` | Unicode case folding·정규화·format 등 전체 문자열 기능, 영속 Name identity, Guid 생성/parse, 암호학적·영속 hash 정책, 플랫폼 경로 보정·기본 디렉터리 조회 |
| Core Math | CPU별 `PlatformMath`(Generic→Clang→SSE2/NEON)·4-lane 레지스터, 벡터·정수 벡터·행렬·투영/뷰 행렬 생성·quaternion·Rotator·Transform(모든 성분 double — UE FTransform)·Transform3f·Transform3d·cm↔m 단위 경계 변환(`UnitConversion.h`)·Box2/IntRect·Interval·Float16·정점 패킹(snorm·unorm·10:10:10:2·법선)·보간·허용 오차 상수, 기본 도형 8종과 광선·선분·겹침·최근접 판정, Color/LinearColor, PCG32 RandomStream | frustum·swept shape·접촉 정보, AVX2/FMA dispatch·double 레지스터·SoA batch, Float16 색·noise·BoxSphereBounds, 밀도·각충격량 단위 변환, macOS·ARM64 실행 검증 |

### 엔진 렌더 기반(2026-11-17)

Core 위 엔진 계층의 렌더 기반 첫 묶음([렌더 기반](../Design/RenderBase/README.ko.md) GX7·GX10·GX11·CP6·RB1·GX3a)과 업로드·readback(GX8)·GPU 계측(GX9)을 구현했다. Graphics 장치의 제출 완료 지점(`GpuFencePoint`)·`Retire`·스레드 안전 fence 대기·통지·작업 이벤트(`Graphics/FenceTimeline.h`·`GpuFenceEvent.h`, OpenGL은 fence sync), 장치 소유 스레드 모델과 소유권 이관(`DeviceOwnership`), Engine 종료 단계 hook, 새 모듈 RenderBase의 렌더 lane(`RenderLane`·프레임 slot·전달 타입 등록·`RenderNotices`·`RenderHandleTable`), 정점 원소 형식 20종·정점 배치·index·instanced 그리기와 CPU 정점 패킹(`Core/Math/VertexPacking.h`), 업로드 ring·내용 갱신·스트리밍 staging pool·비동기 readback(D3D12 다른 스레드 생성 허용), timestamp 프레임 slot 링·debug marker·CPU·GPU 시간 대응이다. CPU 시험은 EngineTests(기록 backend 대조 포함), GPU 시험은 `Sandbox --self-test`(D3D12·WARP·OpenGL)이며 GPU가 없는 환경에서는 NOT RUN이다. 계약과 남은 범위(lease·대체 자원·설정 snapshot·장치 재생성·copy queue·`GpuScope`)는 [렌더 기반 구현](RenderBase.ko.md)을 따른다.

### 경로와 파일 I/O의 초기 구현

`Core/Text/Path.h`는 Windows·POSIX 문법을 선택해 루트·정규화·결합·절대/상대 변환·포함 판정, 파일명·디렉터리·부모·확장자 분리와 설정을 제공한다. `Directory`는 마지막 구분자 기준 분리이고 `Parent`는 루트 보존을 우선한다. `Split(".")`의 이름은 빈 값, `Split("..")`의 이름은 `..`이며, `BaseFileName("..")`은 `.`이다. `ChangeExtension`은 구분점 없는 이름을 유지하고 `SetExtension`은 추가한다. `NormalizeFilename`은 역슬래시를 슬래시로 바꾸며 별도의 `CollapseRelativeDirectories`는 UE 5.8 규칙의 축약을 수행한다(`PathViews.cpp` 635–829). 첫 `/` 앞의 `:`까지는 볼륨으로 보존하고(`C:a/../b`는 `C:b`, 첫 `/` 뒤의 `:`는 일반 문자), `..name`·`a..`처럼 점으로 시작하거나 끝나는 이름과 이름 안의 `./`(`a.../x`)는 그대로 두며, 선행 `./`는 한 번만 지운다(`././a`는 `./a`). 5.6의 축약 뒤 `./` 일괄 제거와 지울 범위의 `:` 거부는 5.8에서 없어졌으므로 Rocks도 따랐다. UE 5.8의 `bCollapseAllPossible`에는 `PathCollapseMode`가 대응한다. 기본 `RequireAll`은 축약할 수 없는 `..`가 있으면 `InvalidArgument`로 실패하고(UE는 이때 일부만 축약한 문자열을 남기지만 Rocks는 결과를 내지 않는다), `AllPossible`은 그 `..`를 남긴 결과로 성공한다. UE 5.8에서 참을 넘기는 호출은 `CreateStandardFilename`의 두 분기(루트 밖 절대 경로, `GetRelativePathToRoot()`로 시작하는 경로)와 BuildPatchServices 설치 경로의 세 곳이며 모두 반환값을 쓰지 않으므로, `AllPossible`은 전부 축약했는지를 따로 돌려주지 않는다. UE 5.8과 다른 점은 뜻이 바뀌는 레거시 결과 두 가지다(겹친 구분자가 없고 루트를 지우지 않는 입력은 UE 5.8과 결과가 같다). 첫째, UE 주석(`PathViews.cpp` 755–761)은 겹친 구분자를 "없앤 것처럼" 축약한다고 하지만 `..` 앞의 연속만 그렇게 다루어 `C://../x` → `C:x`, `a/..//x` → `/x`, `.//a` → `/a`가 된다. Rocks는 루트 구분자 연속(볼륨 바로 뒤나 맨 앞의 `/` 연속, `//server`의 `//`는 개수까지 유지) 뒤의 겹친 구분자를 먼저 하나로 줄여 그 의도를 따르고(`a/..//x` → `x`, AllPossible `..//../Game` → `../../Game`), 루트 구분자 바로 뒤의 `..`는 축약할 수 없는 것으로 본다(`C://../x`는 RequireAll에서 실패, UE의 `//..` → 빈 값도 실패). 둘째, UE는 끝까지 지울 때 루트 구분자도 지운다(`C:/a/..` → `C:`, `/a/..` → 빈 값). UE 시험 표도 이를 "incorrect but legacy behavior"로 적으므로 Rocks는 루트를 남긴다(`C:/`, `/`). 이에 따라 UE 시험 표 64행 중 그렇게 적힌 6행만 Rocks 기대값이 다르다. 현재 이 함수의 호출부는 Core 시험뿐이다. OS별 `NormalizePath` 보정 hook은 아직 연결되지 않았다.

`String`의 `/`와 `/=`는 `Path::Combine`·`Append`에 연결되며 원문을 결합하고 `Result`로 실패를 전달한다. `/=`는 실제 변경이 없거나 capacity가 충분하면 기존 저장소를 재사용하며 입력 별칭을 처리한다. 재할당이 필요한 연산에는 기존 `String`과 할당기의 반환 순서 계약이 적용된다. 정규화·포함 판정은 문자열 연산일 뿐 실제 파일 접근 가능성, 링크 해석이나 보안 경계를 보장하지 않는다.

`Platform/File.h`는 `FileSystem`·`FileHandle` 경계, 물리 Windows/macOS backend와 소유형 `File`을 제공한다. 열기·존재·삭제, read/write, 반복 전송 `ReadExact`·`WriteAll`, seek·size·close와 오류 코드를 포함한다. wrapper는 자체 구현해 주입할 수 있으나 Unreal식 wrapper chain 관리자나 실제 제품 wrapper가 구현됐다는 뜻은 아니다. 단위 테스트는 경로 입력, 짧은 전송·실패, EOF, 잘못된 소유·재진입과 동시성 일부를 다룬다. 디렉터리 생성·삭제·열거, Stat(종류·크기·수정 시각·link 여부), 같은 volume 이동·파일 복사, 재귀 생성·삭제(link 비추적), 기본 경로(`Platform/Path.h` `GetStandardDirectory`)는 Windows에서 구현·검증했다(macOS 미빌드). truncate·mapping·watch, 시각·권한 변경, OS close 오류 강제 주입, macOS 실기기 검증은 후속이다. 비동기 읽기·쓰기는 `Platform/AsyncFile.h`(`AsyncReadFile`·`AsyncWriteFile`·공용 `AsyncIoRequest`, Windows IOCP Native·공용 WorkerPool, macOS는 WorkerPool만이며 미빌드)가 담당한다. `AsyncIoContext`의 완료 게시 보류(`HoldCompletions`·`ResumeCompletions`)로 IO 완료 시점을 호출자가 정해 결정적 시험을 만든다([플랫폼 계층](../Design/PlatformLayer.ko.md) 비동기 파일 절). close 오류는 terminal이며 OS 자원 회수 성공을 보장하지 않는다.

플랫폼의 단조 시계와 WorkerScheduler는 시간 측정 및 작업 실행 기반이다. 게임·엔진의 가변 틱, 고정 틱, 시간 배율, 틱 그룹과 멀티스레드 틱은 아직 구현하지 않았다. Component의 생성·부착·소유·수명 시스템과 프리팹, 에디터·Tryout도 미구현이다. `Templates/Game/Foundation`은 현재 Object/CLASS 예제이며 Component 예제는 실제 시스템 구현 이후 추가한다.

빌드 도구는 .NET 10과 MSBuild로 호스트 도구 및 규칙을 구성하고, `Rocks.Build`가 C++ 컴파일·정적 라이브러리·실행 파일의 의존성과 로컬 증분 판단을 수행한다. 설치 SDK에는 헤더·빌드된 라이브러리·호스트 도구와 호환성 manifest가 포함되며 외부 게임은 별도 경로에서 빌드한다. 현재 SDK 내보내기는 임의 컴파일·링크 옵션이나 외부 사전 빌드 라이브러리가 있는 모듈을 지원하지 않고 명시적으로 거부한다. CMake/Python 파일은 이전 구현의 참고 경로이며 새 빌드·검증의 기준은 .NET 경로다.

메타컴파일러는 빌드가 표지(`ROCKS_CLASS`·`ROCKS_STRUCT`·`ROCKS_ENUM`)로 찾은 모듈의 리플렉션 헤더를 모듈 단위로 한 번에 Clang AST로 분석하고, 허용된 대상 컴파일 조건을 사용해 생성 C++도 검사한다. 모듈은 의존 순서로 생성되며 의존 모듈의 타입은 descriptor(`<M>.rocksmeta.json`) import로 쓴다. 모듈마다 명세의 활성 선언 누락·중복을, 타깃의 모든 명세 사이에서 ID 중복을 검사한 뒤 모든 생성물을 한 트랜잭션으로 게시한다. 한 헤더를 여러 모듈이 소유하는 구성은 거부한다. 리플렉션 헤더는 빌드가 표지로 자동 발견한다(규칙에 목록이 없다). 사용자 정의 전체 컴파일 옵션·완전한 compilation database 재구성·생성 캐시도 아직 제공하지 않는다.

별도 `Localization → Core` 모듈에서 Text 불변 이력·catalog snapshot·named format을 구현하였다. 지역별 plural/날짜/통화·추출·쿠킹·UI는 후속이다. [Name·Text 구현 계약](NameTextImplementation.ko.md), [플랫폼 독립 동시성](PlatformConcurrency.ko.md), [컴파일러 경고 정책](../Design/CompilerDiagnostics.ko.md)을 함께 따른다.

새 구현의 구체적 계약은 [WorkerScheduler](WorkerScheduler.ko.md), [점진·병렬 GC](IncrementalGarbageCollection.ko.md), [Reflection·메타 생성](ReflectionMetadata.ko.md), [직렬화](Serialization.ko.md)를 따른다. 이들 실행 경로의 구현 완료와 전체 Core 작업 목록의 완료는 구분한다.

주요 파일 위치는 다음과 같다.

- `Core/Source/Runtime/Core/Public/Core/Memory`, `Containers`, `Text`: 메모리·컨테이너·문자열 계약.
- `Core/Source/Runtime/Core/Public/Core/Function.h`, `Lifetime`, `Diagnostics`: callable·코드 수명·시스템 진단.
- `Core/Source/Runtime/ObjectRuntime/Public/Object`: 타입 등록·핸들·참조·생성·GC 공개 API.
- `Core/Source/Runtime/ObjectRuntime/Private`: 스키마 저장소, 비이동 Registry와 수집·회수 구현.
- `Core/Source/Runtime/Core/Tests`, `Core/Source/Runtime/PlatformBase/Tests`, `Core/Source/Runtime/ObjectRuntime/Tests`, `Programs/FoundationTests`, `Build/Legacy/Integration`: 단위·통합·장애·음성 대조군.
- `Rocks.proj`, `Build/Rules`, `Programs/Rocks.Build*`: MSBuild 진입점과 C# 규칙·네이티브 빌드·SDK 도구.
- `Programs/Rocks.MetaCompiler`, `Programs/Rocks.ToolTests`: C# 메타컴파일러와 검사·회귀 하네스.

## 3. 반드시 지켜야 할 수명·동시성 계약

1. Allocator → TypeRegistry → ObjectRegistry 순으로 생성하고 반대로 정리한다. 각 wrapper/뷰는 소유자가 살아 있는 동안만 사용할 수 있다. 종료 실패를 무시하고 먼저 파괴하면 강제 해제하지 않고 fatal로 드러낸다.
2. 객체 접근·생성·변경·GC는 Registry 생성 스레드 전용이다. gate는 상태와 계수를 보호하며 객체 필드까지 스레드 안전하게 만들지는 않는다. 서로 다른 RootRef의 Clone/Reset, 반환할 Borrow/BackendLease의 Reset은 정해진 범위에서 다른 스레드에도 허용한다. 동일 wrapper를 동시에 변경하지 않는다.
3. RootRef는 외부 GC 루트, ObjectRef는 소유 객체 안의 강한 간선, WeakObjectRef는 비소유 값 핸들이다. Borrow는 제한된 포인터 접근권이며 하나라도 활성 상태면 Collect와 Begin/StepCollection이 Busy를 반환한다. BackendLease는 해당 저장소 회수만 지연하며 루트나 자식 접근권은 아니다.
4. Object와 ObjectRef의 복사·이동은 금지한다. ObjectRef는 SetReference를 통해 변경하고 소유자의 Trace가 빠짐없이 방문해야 한다. 현재는 객체 안에 직접 포함된 필드만 지원한다. 생성 메타데이터는 지원하는 전체 필드와 자동 Trace를 대조하지만, 수동 Trace 누락과 임의 raw pointer 오용까지 증명하지 않는다.
5. RequestDestroy는 논리적 접근을 닫는다. 외부 RootRef에서 도달 가능한 동안 파괴 요청 객체와 그 강한 간선의 자식을 보존하며, 도달 불가능한 cycle은 수거한다. 기존 RootRef의 Clone과 새로운 WeakObjectRef pin은 다르게 처리한다. `Discard`는 부분 트리를 논리 파괴하면서 이름 색인·자식 고리에서 바로 뺀다. 패키지 정책 Registry에서는 outer → inner도 강한 간선이고 RequestDestroy가 Unsupported라 소속 객체는 Discard로만 죽으며, 붙인 `ReferenceObserver`가 패키지 사이 강한 간선 다중도 변화를 합산한다([객체 생명주기](ObjectLifecycle.ko.md)의 "Discard"·"패키지 사이 참조 관찰").
6. ConstructionContext는 전체 공개 전까지 객체를 격리한다. 실패 가능한 초기화는 호출자가 결과를 확인하고 Commit을 생략한다. `Commit(roots, out)`은 호출자가 고른 객체마다 루트를 돌려주고(`Commit()`은 첫 staged 객체 하나), 루트가 없는 객체는 그 루트에서 도달하거나(inner → outer 간선 포함) 별도 루트가 있어야 한다. 객체는 생성 때 정한 불변 Outer·이름을 가진다([객체 생명주기](ObjectLifecycle.ko.md)의 "Outer와 이름").
7. GC는 작업 큐를 먼저 확보한다. 단 STW `Collect`는 root가 없으면 확보하지 않는다 — 표식 씨앗은 root뿐이고(영구 영역은 trace하지 않는다) 큐에 아무것도 들어가지 않는다. 그래서 root를 다 놓은 Registry의 `Shutdown`(파괴자 포함)은 이 할당에 기대지 않는다(2026-11-26 — asset-cook 할당 실패 전수가 찾음: 파괴자의 `Shutdown`이 파괴 요청 넷의 큐 할당 실패로 Busy가 되어 Fatal). OOM이나 잘못된 간선으로 mark가 끝나지 않으면 sweep하지 않는다. 사용자 생성자·Trace·소멸자와 할당기 callback은 Registry 잠금 밖에서 실행한다. 변경 재진입은 거부하며 활성 생성 트랜잭션의 재진입 롤백은 금지한다.
8. Shutdown은 새 소유권 유입을 닫고 회수를 시도한다. 보유권이 남으면 Busy이며 반환 후 재시도한다. 접근 검증이나 processing 재진입 거부는 닫기 전에 반환한다. 닫은 뒤의 회수 실패는 닫힌 상태를 유지한다.

각 계약은 해당 공개 헤더와 복잡한 처리 단계에 한국어 주석으로도 남긴다. [코드 스타일](../CodingStyle.md)은 주석의 정확성과 갱신을 리뷰 기준으로 요구한다.

## 4. 문자열과 표시 문구

`std::string`이나 `std::wstring`을 도입하지 않는다. `String`은 Allocator 기반 UTF-8 소유 값, `StringView`는 길이 기반 비소유 뷰다. 길이 API는 byte 단위이며 문자·grapheme 수와 혼용하지 않는다. 정규화, 대소문자 언어 규칙, BiDi와 글꼴 shaping은 별도 계층이다.

`Text`는 String의 별명이 아니라 지역화 ID·원문·형식 인자·카탈로그 revision의 수명을 갖는 불변 표시 문구 계층으로 구현하였다. `Name`은 pool domain을 구별하는 별도 intern 식별자다. 기능·의존성·검증 기준은 [문자열과 지역화 경계](StringAndText.ko.md)를 따른다.

### Core 공용 문자열·이름과 컨테이너

- `String`과 `StringView`는 앞/뒤 `Find`, `Contains`, `StartsWith`, `EndsWith`, `Split`, byte 범위 부분 문자열, ASCII 공백 제거와 대소문자 변환을 제공한다. `String::TryReplace`는 겹치지 않는 일치를 치환한다. 검색 기본값은 ASCII 대소문자 무시이며 비ASCII는 바이트를 그대로 비교한다. 결과 인덱스는 UTF-8 byte 단위로 UE의 `TCHAR` 단위와 다르다. byte 부분 문자열 API는 UTF-8 코드 포인트 경계를 검사한다. `StringView` 검색과 분리는 비소유 byte view에 대한 연산이므로 호출자가 유효한 UTF-8과 원본 수명을 관리한다. 치환은 자기 별칭과 할당 실패를 고려하며 실패 시 기존 문자열을 보존한다. format, Unicode folding·정규화 등 전체 UE 문자열 기능은 아직 미구현이다.
- `Name{}`은 유효한 None이며 빈 문자열 및 ASCII 대소문자와 무관한 `None`도 None과 비교된다. 정상 이름은 ASCII case-insensitive 비교 ID와 원래 표기의 표시 ID를 분리하고 숫자 접미사를 지원한다. 번호가 있는 `None_N`은 None이 아니다. `GetNumber()`는 외부 표기의 N을 반환하고 번호가 없으면 -1을 반환한다. 이는 UE의 내부 번호 표현과 다르다. 보통 이름은 pool domain이 다르면 동일하지 않으며 발급 token과 view의 실제 유효성은 해당 pool의 `Acquire`와 `NameLease`로 확인한다. token은 영속·네트워크 식별자가 아니다. 비ASCII case folding은 제공하지 않는다.
- `Array`는 단일 원소 삽입·emplace, span/배열 append, resize, 순서 보존/교환 삭제, pop, 앞/뒤 검색, reset·empty·shrink를 제공한다. 이동 전용 원소, 자기 별칭과 할당 실패 시 원상 보존을 고려한다. 재할당·삽입·삭제 시 포인터와 view의 무효화 및 할당기의 반환 순서 계약을 따라야 한다. 정렬·heap과 추가 범위 API는 후속이다.
- `BitArray`는 bit 단위 크기 조절·삽입·삭제·검색·설정·개수 및 AND/OR/XOR 조합을 제공한다. 자동 크기 증가는 기하 성장하고 명시적 reserve는 워드 경계로 반올림한다. 실패하면 기존 내용과 저장소를 보존한다. UE 5.8과 같이 겹치는 구간의 교환 삭제는 `Array`와 `BitArray`가 서로 다른 원본 구간에서 채울 수 있으므로 두 연산의 결과를 동일하다고 가정하지 않는다. 동시 변경에는 외부 동기화가 필요하다.

관련 테스트는 `Core/Source/Runtime/Core/Tests`의 `StringOperationsTests`, `NameNoneTests`·`NameTokenReviewTests`·`NameEqualityPropertyTests`, `ArrayFeatureTests`·`ArrayGrowthReviewTests`·`ArrayStackReviewTests`, `BitArrayTests`·`BitArrayBoundaryTests`·`BitArrayGrowthTests` 및 실패 대조군에 있다. 존재하는 테스트와 해당 소스의 실제 플랫폼별 실행 결과는 별도로 구분한다.

## 5. 진단과 검증

SystemAllocator와 Arena·Stack·Pool·Binned·Budget·Debug·External allocator는 사용 범위별 live allocation·byte 계수 또는 통계를 제공한다. 상세 사용법과 확인되지 않은 외부 공급자 지원은 [할당기 설계와 사용 규약](Allocators.ko.md)에 정리한다. ObjectRegistry의 Stats는 상태와 보유 계수를, CaptureDiagnostics는 호출자가 준 버퍼에 객체별 스냅샷을 제공한다. 캡처는 할당하지 않으며 용량 부족 시 부분 기록하지 않는다. LastGcReport는 마지막 성공 GC의 검사·표식·retire·회수 개수와 ns 시간을 보존한다.

로깅은 [로깅 설계](../Design/LoggingSystem.ko.md) LG1–LG10을 구현했다(사용법은 [로깅 사용 안내](Logging.ko.md)). 카테고리·컴파일 타임 하한·호출 위치·메시지 템플릿을 갖춘 `Log::*`, Async·Sync·Manual 모드의 `LogSystem`(무할당 lock-free 큐·블록 풀·출력 스레드·장애 격리·`Log::Fatal`), 레이아웃·stderr·JSON lines·파일 sink(회전·보관)와 선택적 봉인(`crypto::LogFileSealer`, Commandlet `log keygen`·`log decode`)이 있다. Engine·World·그래픽 backend가 기록하고, Sandbox(자체 검사 Sync, `--engine` Async)·Commandlet·셰이더 도구 스파이크가 LogSystem을 설치한다. 설정 파일의 `log.*` 콘솔 설정으로 모드·레벨·파일 기록을 고른다(`LogHost`). 크래시 때의 마지막 로그는 크래시 수집기의 종료 콜백이 비운다(아래 2026-11-19 절). 남은 것: 전문 viewer. LogBuffer는 단일 스레드 초기 진단으로 남는다.

Commandlet은 CPU-only 독립 실행 진입점과 명령 등록·목록·도움말을 제공한다. 현재 core-check 외의 에셋·cook·패키징·엔진 부트 명령은 구현되지 않았다. 상세 실행법과 인수·수명 계약은 Programs/Commandlet/README.ko.md를 따른다.

빌드 도구의 프로세스 정리는 제한 시간과 정리 작업 수 상한을 두지만, 운영체제 수준의 모든 분리 자손 격리나 실제 회수를 보장하지 않는다. stdout/stderr 수집 크기 제한은 아직 없으므로 과도한 출력이 메모리를 소모할 수 있다. 정리 완료를 확인하지 못한 빌드 임시 경로는 삭제하지 않고 실패로 보고한다.

Windows 재현 명령은 저장소 루트에서 실행한다. 사전에 .NET 10 SDK, Clang C++ 도구 체인과 `clang-format` 21.1.6이 필요하다. 컴파일러 자동 발견이 불가능하면 각 명령에 `/p:Compiler=<clang-cl 실행 파일 경로>`를 추가한다.

```text
dotnet msbuild Rocks.proj /t:Test /p:Configuration=Debug /p:RocksTarget=Core
dotnet msbuild Rocks.proj /t:Test /p:Configuration=Debug /p:RocksTarget=Foundation
dotnet msbuild Rocks.proj /t:Test /p:Configuration=Release /p:RocksTarget=Foundation
dotnet msbuild Rocks.proj /t:Test /p:Configuration=Asan /p:RocksTarget=Foundation
dotnet out/dotnet/bin/Rocks.ToolTests/Debug/net10.0/Rocks.ToolTests.dll format --root .
out/dotnet-windows-foundation-debug/bin/FoundationTests.exe --list
out/dotnet-windows-foundation-debug/bin/FoundationTests.exe --filter Object --seed 7351 --repeat 100
```

macOS native host에서도 동일한 `dotnet msbuild` 타깃을 사용한다. OS별 빌드 정의와 실제 실행 성공은 구분한다. 별도 네이티브 빌드 및 설치 SDK·게임 통합 하네스의 실행법은 [빌드 안내](../../Build/README.md)를 따른다.

새 빌드 경로는 구성별 `out/dotnet-<플랫폼>-<타깃>-<구성>/`에 `foundation-report.json`, `build-evidence.json`, `action-report.json`과 도구 검사 보고서를 기록한다. 증거에는 소스 digest 전후, Git HEAD/dirty, compiler, seed, 단계 결과와 보고서 유효성을 기록한다. dirty 작업 트리의 검증을 clean commit 검증으로 표시하지 않는다.

### 이전 단계 실행 기록의 범위

다음 하위 절의 CTest·CMake/Python 결과와 테스트 수치는 각각 명시된 이전 소스와 해당 시점의 도구 경로에 한정된다. 현재 .NET 경로 또는 현재 변경분의 최종 Windows/macOS 결과가 아니다.

### 이전 String/Object 단계의 실행 기록

문자열 회귀 13개와 주석·LF 정리를 포함한 동일 소스로 다음 native 실행을 확인하였다. 로컬 compiler는 Clang 21.1.6이며 seed는 7351이다.

| 구성 | Foundation 테스트 | CTest 묶음 | 결과 |
|---|---:|---:|---|
| Windows Core-only Debug | 38개 | 5개 | PASS |
| Windows 전체 Debug | 65개 | 5개 | PASS |
| Windows 전체 Release | 65개 | 5개 | PASS |
| Windows 전체 AddressSanitizer | 65개 | 6개 | PASS — 실제 sanitizer UAF 음성 대조 포함 |

각 구성의 build-evidence는 sourceStableDuringRun=true, runnerReportCurrent=true를 기록한다. 로컬 검증 당시 소스 입력 80개의 digest는 `62cfbadfab18902669f767aae452a0a7a901be8eea67554cd14a02aa55b7b3c4`다. 로컬 검증 시점은 최초 설계 커밋 위의 dirty 작업 트리이며 clean commit 실행으로 표시하지 않는다.

같은 소스의 Release 전체 100회 반복, **65 × 100 = 6,500회 실행**도 실패 0으로 통과하였다. `out/windows-clang-release/repeat-report.json`과 `repeat-evidence.json`에 별도 보관하여 기본 실행 보고서를 덮어쓰지 않았다. 이는 해당 fixture 반복이며 전체 엔진의 장시간 실사용·플랫폼 통합 시험을 대체하지 않는다.

이후 구현을 `927f37f`에 커밋하고, CI의 macOS runner label만 지원되는 macOS 15로 바꾼 `ea0537c`에서 [Windows/macOS native CI](https://github.com/maxidea1024/rocks/actions/runs/42766665330)가 모두 통과하였다. 결과 artifact의 JSON·CTest 로그·build-evidence를 내려받아 직접 확인하였다.

| CI 구성 | 실제 호스트·컴파일러 | Foundation 테스트 | CTest | 결과 |
|---|---|---:|---:|---|
| Windows Debug | x64 · Clang 20.1.8 | 65개 | 5개 | PASS |
| macOS 15 Debug | ARM64 · Apple Clang 17.0.0 | 65개 | 5개 | PASS |
| macOS 15 ASan | ARM64 · Apple Clang 17.0.0 | 65개 | 6개 | PASS |

세 구성 모두 정확한 HEAD `ea0537cd6b9ac0947300eabc92eb889e05b83bde`, Git dirty=false, sourceStableDuringRun=true, runnerReportCurrent=true이며, 소스 입력 80개의 digest는 `11c67a2cf4e1724942fd0895f2f9a99be73c9d5cef2e5cb576bbb13498e1ecbb`로 일치한다. 앞선 로컬 digest와의 차이는 runner label 변경이다. 실제 Windows/macOS native 검증 완료는 이 Foundation subset에 한하며 Mac 에디터·입력·렌더러나 Intel Mac 실행까지 검증한 것은 아니다.

최종 문서 대조에서 보고서 쓰기 실패 시험의 범위가 과장된 것을 발견하여, 파일 생성 실패를 검증하는 자식 프로세스 회귀를 추가하였다. `556e5a28c9127d4929ae782350ae8a9dce112ec2`의 [최종 CI 실행 42767199402](https://github.com/maxidea1024/rocks/actions/runs/42767199402)에서 Windows Debug와 macOS Debug/ASan이 다시 각각 65개 테스트, CTest 5/5/6개를 통과하였다. 세 결과 모두 dirty=false·stable/currentReport=true이며 최종 소스 digest는 `8843d7f11f521d648b2b442a36c980a37a1117f52f3564f2a835f3608bb29a83`다. 이 후속 변경은 Python 회귀와 문서이며 엔진 C++ 코드는 바꾸지 않았다.


### Name·Text·플랫폼 확장: 당시 로컬 검증

이전 65개 단계에 Name 10개, Localization 24개, Platform 추가 11개를 더한 해당 단계 전체는 **110개**다. 플랫폼 API 이관과 경고 규약까지 포함한 동일 소스로 다음 실행을 확인하였다. compiler는 Clang 21.1.6, seed는 7351이다.

| 구성 | Foundation fixture | CTest | 결과 |
|---|---:|---:|---|
| Windows Core-only Debug | 83개 | 8개 | PASS |
| Windows 전체 Debug | 110개 | 8개 | PASS |
| Windows 전체 Release | 110개 | 8개 | PASS |
| Windows 전체 ASan | 110개 | 9개 | PASS |

모든 evidence가 sourceStableDuringRun=true, runnerReportCurrent=true, testsStatus=PASS다. 입력 116개 digest는 `e4b9e381004fda7b8c5252c241783496fe5a14a000a8d6d631ab7e27f57d02ed`다. Git HEAD `fce27b519e944db4229adb68f4fb46a7b5f031bc` 위 dirty 작업 트리 실행이며 clean commit 검증으로 표시하지 않는다.

CTest에는 실제 컴파일 경고의 오류 처리, 경고 옵션·pragma 강등 음성 대조, 공용 코드의 OS 의존 유입 감사·음성 대조가 포함된다. 소유 Thread의 Join 누락과 활성 NameLease를 남긴 pool 파괴도 자식 프로세스에서 Fatal을 확인한다. ASan 구성은 실제 UAF 대조군이 sanitizer 진단으로 실패해야 통과한다.

같은 Release 소스를 100회 반복하여 **110 × 100 = 11,000회** 모두 통과하였다. `out/windows-clang-release/repeat-report.json`과 `repeat-evidence.json`을 기본 보고서와 별도로 보관하였다. 종료 시 임시 소유권·allocator ledger 검사도 각 fixture의 규약대로 반복한다. 이 결과를 장시간 제품 워크로드나 모든 스케줄의 검증으로 확대하지 않는다.

교차 검토는 Name·Text 구현/테스트 분리, 플랫폼 수명·동시 제어, 빌드 정책의 독립 재검토로 진행하였다. 중복 Text 인자의 오류 코드 불일치, Windows SDK 매크로와 Yield 이름 충돌, 경고 감사의 플래그 누락·강등 누락을 수정하고 양의 work/depth 경계·catalog 정리 재진입·동시 Join/Wait 시험을 보강하였다. 상세 기록은 `ImplementationRound4.*.ko.md`를 따른다.

네이티브 Thread 생성/Join 실패 강제 주입, TSan, 임의 스케줄 전체 탐색, Linux/콘솔 backend는 미완료다. Null renderer·에디터·Tryout의 실제 실행을 이 CPU 헤드리스 fixture 통과와 합산하지 않는다.


### Name·Text·플랫폼 확장: 최종 Windows/macOS CI

검증한 소스를 `b38c9437b32dcd41837b5df7b8ab2a1dbc622272`에 커밋한 뒤 [CI 실행 42771207691](https://github.com/maxidea1024/rocks/actions/runs/42771207691)에서 Windows와 macOS job이 모두 성공하였다. 내려받은 원본 JSON·CTest 로그·build-evidence를 직접 대조하였다.

| CI 구성 | 실제 호스트·컴파일러 | Foundation | CTest | 결과 |
|---|---|---:|---:|---|
| Windows Debug | x64 · Clang 20.1.8 | 110개 | 8개 | PASS |
| macOS 15 Debug | ARM64 · Apple Clang 17.0.0 | 110개 | 8개 | PASS |
| macOS 15 ASan | ARM64 · Apple Clang 17.0.0 | 110개 | 9개 | PASS |

세 구성 모두 위 HEAD, dirty=false, sourceStableDuringRun=true, runnerReportCurrent=true다. 보고서 해시도 실제 파일과 일치한다. 입력 116개의 digest `e4b9e381004fda7b8c5252c241783496fe5a14a000a8d6d631ab7e27f57d02ed`는 로컬 최종 빌드·11,000회 반복과 동일하다. warning_policy의 실제 경고 오류 대조군과 공용 OS 경계 감사가 각 호스트에서 실행된 것을 로그로 확인하였다. artifact는 `out/ci-42771207691`에 별도로 보관한다.

이는 CPU Foundation의 native 실행 검증이다. macOS Intel, Linux·콘솔, 전체 worker scheduler·병렬 GC, 에디터·렌더러·UI·Tryout 통합은 별도 후속 Gate다. 리뷰 보고서의 ‘당시 미실행’ 문구는 검토 시점의 범위이고 이번 CI 실행 결과와 구분한다.

### GC·Reflection·Serialization 확장: 최종 로컬 검증

Clang 21.1.6, seed 7351로 다음 구성을 실제 실행하였다. 기존 110개에 worker·GC·Reflection·직렬화·metadata 접근 69개를 추가한 전체 179개다.

| 구성 | C++ fixture | CTest | 결과 |
|---|---:|---:|---|
| Windows Core-only Debug | 118개 | 8개 | PASS |
| Windows 전체 Debug | 179개 | 10개 | PASS |
| Windows 전체 Release | 179개 | 10개 | PASS |
| Windows 전체 ASan | 179개 | 11개 | PASS |

네 구성 모두 sourceStableDuringRun=true, runnerReportCurrent=true, testsStatus=PASS이며 실제 report SHA-256과 evidence가 일치한다. 소스 입력 147개의 digest는 `a321125b22a4ca628f5bbc15b3bb0f74b9ab1bfda003e46bb33ffa015e75b27a`다. HEAD `b38c9437b32dcd41837b5df7b8ab2a1dbc622272` 위 dirty 작업 트리 시험이며, clean commit 실행과 구분한다.

같은 소스로 Release 전체를 100회 반복하여 **179 × 100 = 17,900회** 실패 0을 확인하였다. repeat-report와 repeat-evidence를 기본 빌드 보고서와 분리하였다. 변형·N-fail 내부 반복을 이 숫자에 추가하지 않는다. 실제 Clang 메타 생성과 15개 음성 검사 그룹, 생성 헤더 단독 컴파일, 경고 오류·STL·플랫폼 경계 검사, ASan UAF 음성 대조가 포함된다.

독립 회귀에는 중첩 scheduler Submit의 바깥 Shutdown 교착 방지, 부분 marker 제출 OOM 후 drain, generated metadata 기반 cycle의 저장·복원 및 scratch 파괴 후 접근, native 참조 불일치의 생성 전 거부, 같은 native 타입의 별명 TypeId 보존이 포함된다. [5차 검증 기록](../Reviews/ImplementationRound5.FoundationValidation.ko.md)에 수정 근거와 범위 제한을 기록하였다.

### GC·Reflection·Serialization 확장: 최종 Windows/macOS CI

구현 커밋 `a310ba5dcd5f19eff4e8bf43a3d35d468a067e20`의 [CI 실행 42775786556](https://github.com/maxidea1024/rocks/actions/runs/42775786556)에서 Windows 및 macOS job이 모두 성공하였다. 원본 artifact의 report, build-evidence, CTest 로그를 내려받아 실행 목록·결과·해시를 직접 대조하였다.

| CI 구성 | 실제 compiler·architecture | Foundation | CTest | 결과 |
|---|---|---:|---:|---|
| Windows Debug | clang version 20.1.8 · x64 | 179개 | 10개 | PASS |
| macOS 15 Debug | Apple clang version 17.0.0 · arm64 | 179개 | 10개 | PASS |
| macOS 15 ASan | Apple clang version 17.0.0 · arm64 | 179개 | 11개 | PASS |


세 구성 모두 위 HEAD, dirty=false, sourceStableDuringRun=true, runnerReportCurrent=true다. source digest `a321125b22a4ca628f5bbc15b3bb0f74b9ab1bfda003e46bb33ffa015e75b27a`와 147개 입력 파일은 로컬 네 구성 및 17,900회 반복과 동일하다. 실제 report SHA-256도 각각 evidence와 일치한다. 새 독립 회귀를 포함한 179개 이름의 집합, seed 7351, 메타 컴파일러 15개 그룹, 경고 오류·플랫폼/STL 감사의 실행 성공을 확인하였다. macOS ASan은 실제 UAF 음성 대조를 포함한다.

artifact는 `out/ci-42775786556`에 보관한다. 별도의 검토자가 로컬 결과와 CI 원본 산출물을 독립 대조하여 같은 커밋·소스·실행 목록·보고서 해시 및 실제 음성 대조군 성공을 확인하였다. 불일치는 없었다. 문서만 갱신한 후속 커밋은 이 C++/빌드 입력 digest를 변경하지 않는다. 이는 CPU Foundation subset의 native 실행 결과이며 전체 엔진·Intel Mac·콘솔·TSan 검증으로 확대하지 않는다.

### 테스트 범위

- 할당기 정렬·실패·소유권·스레드 계수, Array 성장·자기 alias·소멸 수, Span stride 검증.
- Function/ModuleLease의 정리 callback 재진입, capture 반환 뒤 task 완료, logger 잘림·포화.
- 스키마 원본 변경 후 독립 복사본 읽기·deep copy·실패 복구·활성 reader 및 코드 module lease.
- registry/context/type/generation 분리, 비이동 주소, generation 고갈 격리.
- 생성 비공개성·역순 rollback·일괄 publication·OOM 복구.
- 별도 인접 배열/DFS 기준 그래프와 GC 결과 비교, 2,048-node 깊은 그래프, scratch OOM에서 잘못된 sweep 금지.
- logical destroy, root/강한 간선 보존, weak pin 거부, borrow Busy, backend 지연·종료 재시도, 소멸자 재진입.
- 잘못된 CLI·불일치 filter·보고서 파일 생성 실패·assert 종료·잠긴 stderr·worker 실패 집계를 실제 자식 프로세스로 검사. 보고서 출력 중 디스크 용량 소진·close 실패의 전용 주입 시험은 아직 실행하지 않았다.
- ASan preset에서는 의도적인 해제 후 접근이 실제 sanitizer 진단과 함께 실패하는 음성 대조군을 추가한다.

Windows ASan은 LeakSanitizer가 아니며, 소유권 ledger와 종료 검사를 대체하지 않는다. 모든 실행 환경에서 메모리 누수가 절대 없다는 주장은 하지 않는다. 알려진 raw pointer 주소 재사용 한계, 수동 Trace의 완전성, wrapper보다 오래 살아야 하는 Registry 계약을 명시하고 회귀 테스트를 확대한다.

## 6. 교차 검토에서 수정한 항목

- Span의 derived 배열→base 배열 변환으로 발생할 수 있는 잘못된 stride를 차단하였다.
- Object/ObjectRef 복사·이동으로 정체성과 간선 변경 검사를 우회하지 못하게 하였다.
- DestroyRequested 객체의 기존 RootRef 복제가 저장소 보존 규약을 지키도록 수정하였다.
- Function/ModuleLease의 이전 capture 정리 중 재진입 대입으로 새 소유권을 잃던 경로를 수정하였다.
- assertion 경로의 CRT stderr lock 의존, 테스트 실패 집계의 worker 경합, profile 이름 잘림 정보 유실을 수정하였다.
- 주석 검토에서는 Shutdown 닫기 전 실패, callback 재진입 예외, 타입 식별자 표현, wrapper 동시 사용 제한을 보완하였다.

근거는 `Docs/Reviews/ImplementationRound*.ko.md`와 각 회귀 테스트에 둔다. 과거 회차 보고서는 당시 실행 범위를 보존하며 5차 Foundation 확장 검증 기록 역시 해당 소스의 결과로 구분한다.

## 7. 이번 범위와 이후 작업

현재 범위는 Core·Object의 실행 경로와 C#/.NET 기반 빌드·메타 도구의 초기 구현이다. 각 경로의 구현과 검증 결과를 전체 Core 또는 엔진 기능의 완료로 확대하지 않는다.

전체 Foundation에는 자동 일괄 해제 stack·thread cache 등 후속 할당기, 가상 메모리 오류 주입 검증, queue 및 기타 후속 컨테이너, 미완성 경로 유틸·파일 I/O와 플랫폼 검증, atomics/RWLock, root owner 진단, 정밀한 빌드 의존 추적과 메타 unit 자동 발견, 장시간 스트레스·대규모 pause 성능 검증 등이 남아 있다. 수학·기본 충돌 라이브러리는 첫 구현이 들어갔으나 frustum·swept shape·접촉 정보와 macOS·ARM64 실행 검증이 남아 있다([수학 구현](Math.ko.md)). 엔진 틱, Component와 상위 에디터·Tryout·입력·렌더러 통합은 별도 후속 작업이다. 전체 C00–C26/Foundation Gate는 미완료이며 초기 선형 탐색과 고정 상한을 제품 성능 충족으로 간주하지 않는다.

## 2026-11-11 Windows 심볼릭 링크 재검증

Windows 개발자 모드를 활성화한 뒤 기존 빌드의 파일 링크 fixture를 별도로 실행하여 유효한 링크와 대상이 삭제된 링크의 존재 판정이 통과했다. 메타컴파일러 전체 41건도 재실행하여 모두 통과했고, 디렉터리 링크를 통한 경로 동일성·충돌 검사 fixture도 실제 실행되었다. 두 fixture 모두 SKIP되지 않았다. 결과는 `out/symlink-recheck/file.log`, `file.json`, `meta.log`, `meta.json`에 기록했다. 이는 별도 재검증이며 기존 Foundation 전체 Debug·ASan 또는 Core Release 테스트를 다시 실행했다는 의미는 아니다.

## 2026-11-11 Core 정렬·검색 구현과 검증

`Core/Algorithms.h`에 할당 없는 비안정 정렬, lower/upper bound와 이진 탐색을 추가하고 `Array::Sort()`와 비교기 오버로드를 제공한다. 상세 계약과 사용 예는 [정렬·이진 탐색](Algorithms.ko.md)을 따른다. UE 5.8 `TArray` 정렬 기능과 비교하되 포인터 자동 역참조 정책은 다르며, UE 5.8 별도 `Algo` 헤더 전수 대조는 아직 하지 않았다.

Windows Foundation Debug는 native 415건, harness 67건, meta 41건이 통과했다. 이후 C# 하네스에 양방향 이종 키 컴파일 음성 대조와 컴파일러 미지정 시 생략 표시를 보강했으며, 동일한 Debug native 바이너리로 보강된 harness 67건을 다시 실행해 통과했다. 컴파일러 미지정 직접 실행에서는 `[SKIP]` 표시를 확인했다. Debug 전체 실행 결과는 `out/core-algorithms-debug.log`, 보강 후 harness는 `out/core-algorithms-debug-harness-recheck.log`에 있다.

Windows Foundation ASan 최초 실행에서는 native 415건이 통과했으나 기존 `Native.Fatal.thread-unjoined` 음성 테스트가 제한 시간을 초과했다. 해당 실행은 성공으로 간주하지 않으며 원인은 확인되지 않았다. 별도 출력 경로에서 재시도한 전체 ASan 실행은 native 415건, harness 68건, meta 41건이 통과했고 `sourceStableDuringRun=true`, `runnerReportCurrent=true`다. 같은 음성 테스트를 별도로 5회 실행하여 각각 예상 종료와 진단을 확인했으나 간헐적 시간 초과의 원인 해결을 입증하지는 않는다. 결과는 `out/core-algorithms-retry-asan.log`, 최초 실패 하네스 보고서는 `out/core-algorithms-foundation-asan/tool-native-report.json`이다. macOS 실기기 빌드·실행은 이번에 수행하지 않았다.

## 2026-11-11 Core 수학·도형 독립 리뷰 수정과 검증

수학 계층과 기본 도형 판정을 각각 독립 subagent가 검토했다. 확인된 결함을 수정하고 재현 입력을 회귀 테스트로 옮겼다. 계약 변경은 [수학 구현](Math.ko.md)에 기록한다.

- 도형: 허용 오차 안의 비단위 회전을 가진 OrientedBox 판정 누락, capsule 옆면 위에서 출발한 광선 누락, 끝점이 삼각형 위인 선분 누락, 거의 평행한 평면 광선의 Inf 거리·NaN 점 Hit, `Box::ExpandedToInclude`의 NaN 소실을 고쳤다. 뒷면 삼각형 시작 접촉의 -0 거리도 +0으로 맞췄다.
- 수학: LookTo 평행 판정(외적 정확 0 → sin 하한), Reversed 깊이에서 뒤집히던 oblique clip(`DepthRange` 필수 인자), `AngularDistance` 정밀도, 극단 크기 quaternion 역원, 보간·Slerp의 NaN 소실, 큰 far plane overflow, Rotator −π, 음수 grid의 `GridSnap` 경계, `InvSqrt(-0)` 문서를 고쳤다.
- 빌드: 모든 native 대상에 `-ffp-contract=off`를 추가했다(메타컴파일러 허용 인자 포함). ARM64 대상 codegen에서 fused 연산 28개 → 0개를 확인했다. ARM64 실행은 하지 않았다.

Windows x64(clang-cl 21.1.6) 결과:

- Foundation Debug native 625건, harness 84건(`shared-ptr-empty`, `random-invalid-0..2` 음성 대조 포함), meta 41건, policy·format 통과. Debug native 마지막 실행은 clang-format 적용(공백만 변경) 직전 소스다.
- Foundation ASan native 625건 통과, AddressSanitizer 오류 0. ASan harness는 이번에 실행하지 않았다(`Native.Fatal.thread-unjoined` 간헐 시간 초과 원인 수정은 미적용, Core 상세 명세 §7-5).
- Foundation Release native 625건 통과.
- 리뷰어 재현 프로그램(도형 20개, 수학 probe)을 수정된 소스로 다시 실행해 실패 0을 확인했다.

C# self-test는 이번에 다시 실행하지 않았다. 직전 실행에서 IdentityGit 4건이 PowerShell 7(`pwsh`) 미설치로 실패한 상태이며 환경 문제로 분류했다. macOS·iOS·Android 빌드·실행은 수행하지 않았다.

### 수정분 재검토와 후속 추가(같은 날)

수정분을 별도 subagent가 다시 검토해 회귀 1건(회전된 삼각형의 공면 선분이 t = 1 Hit), 테스트 공백 1건, `AngularDistance`의 π 초과, 기존 문제 4건을 찾았고 모두 수정했다(내용은 [수학 구현](Math.ko.md) 5절). 같은 날 URI 상대 참조 해석, `SharedRef`, `Tuple`(구조적 바인딩)을 추가했다([Core 범용 유틸리티](CoreUtilities.ko.md)).

마지막 소스 기준 Windows x64(clang-cl 21.1.6) 결과: Foundation Debug native 639건·harness 85건(`shared-ref-from-empty` 포함), ASan native 639건(AddressSanitizer 오류 0), Release native 639건, policy·format 통과. self-test는 65건 중 IdentityGit 4건만 `pwsh` 미설치로 실패했다. ASan harness, macOS·iOS·Android(libc++ 포함) 빌드·실행은 수행하지 않았다.

## 2026-11-11 Android backend와 에뮬레이터 실행

PlatformBase를 `Private/Posix`(macOS·Android 공통)와 OS hook(`Private/Apple`·`Private/Android`)으로 나누고 Android backend를 추가했다(상세: [플랫폼 계층](../Design/PlatformLayer.ko.md) 모바일 절). NDK r29로 Foundation 전체를 Android x86_64·arm64(API 26)로 교차 빌드했고, x86_64는 Android 15 에뮬레이터에서 662건 전부 통과했다(seed 4종). arm64 실기기 실행, Rocks.Build 정식 Android 대상(현재 임시 스크립트), macOS 재빌드는 아직이다. 실행 중 찾은 결함(POSIX 비동기 파일 `EEXIST` 변환 누락)과 테스트 결정성 결함(난수 호출 평가 순서)을 고쳤고, Windows Foundation Debug native 665건도 다시 통과했다.

Rocks.Build에 Android 대상을 정식으로 추가했다(`--platform android`, msbuild `-p:RocksPlatform=android`). Windows host에서 x86_64 Debug 빌드(281 동작)와 `test`(adb로 에뮬레이터 실행, 보고서 회수) 662건 통과, arm64 Release 빌드 통과를 확인했다. 같은 변경 뒤 Windows Foundation Debug native 665·harness 90·meta 41, 빌드 도구 회귀 18그룹, policy·format이 통과했다.

### 파일 시스템 독립 리뷰 반영

플랫폼 리뷰(a56971b·e1aa983 대상)에서 확인된 결함을 고쳤다. `DeleteDirectoryTree("link/")`가 끝 구분자 때문에 link를 따라가 대상 내용을 지우던 문제(루트의 끝 구분자 제거, Windows link 판정을 `OPEN_REPARSE_POINT` handle로 변경), Windows `C:`를 드라이브 루트로 다루던 열거·자식 경로 결합, 대상 없는 link 루트 삭제 실패, POSIX 자기 자신 `Copy(replace)`가 원본을 비우던 문제(dev·ino 비교, Windows도 file id 비교로 같은 결과), 2^63 이상 offset이 Windows에서 특수 offset으로 해석되던 문제(InvalidArgument), Windows `Move`의 디렉터리 덮어쓰기·종류 혼합 결과가 POSIX와 다르던 문제(AlreadyExists·WrongType으로 통일, 대소문자만 바꾸는 이름 변경은 유지), link가 아닌 reparse point 디렉터리를 `Delete`가 지우던 문제, 작업 디렉터리 조회 경합 시 Busy(재시도), 범위 밖 파일 시각 overflow(0), Windows 실행 파일 경로 16640–32767자 Overflow, macOS `HOME` 끝 '/'·`getcwd` 길이 제한(Android 포함)이다. `Copy(replace)` 실패 시 기존 대상이 없어지는 동작과 Windows Native backend가 파일을 늘리는 쓰기를 제출 호출 안에서 동기로 처리할 수 있다는 점은 계약 문서에 적었다. Windows Foundation Debug native 666·harness 90·meta 41, policy·format 통과, Android x86_64 에뮬레이터 663건 통과. macOS 변경(Apple hook·`Mac/Path.cpp`)은 빌드하지 않았다. 도구 self 검사의 IdentityGit 4건은 `pwsh`가 없어 실행되지 않는다(기존과 같음).

### 파일 시스템 수정 재검토 반영

수정 커밋(7ece555)을 독립 재검토한 결과를 반영했다. `DeleteDirectoryTree("link/.")`가 POSIX에서 여전히 link 대상을 비우던 문제는 마지막 구성 요소 `.`·`..`를 InvalidArgument로 거부해 막았다. POSIX `Move`는 같은 파일 객체(대소문자만 바꾸는 이름 변경)이면 no-replace 이동 대신 일반 rename을 써서 대소문자를 구분하지 않는 volume(macOS 기본·Android casefold 저장소)에서도 되게 했다(macOS·casefold 저장소에서는 미실행). Windows `Move`는 link를 POSIX처럼 디렉터리가 아닌 것으로 분류하고, 같은 파일 판정은 ReFS에서 유일하지 않을 수 있는 64-bit index 대신 128-bit `FILE_ID_INFO`를 비교한다. `Copy`의 같은 파일 판정은 link를 따라가 POSIX와 같은 InvalidArgument를 낸다. hard link 사이 `Move`의 플랫폼 차이, 끝 구분자 `Stat`의 `isLink` 차이, 순환 link 루트의 Stat 오류 반환은 계약 문서에 적었다. Windows Foundation Debug native 685·harness 92·meta 41, policy·format, Android x86_64 에뮬레이터 682건 통과.

## 2026-11-12 C03·T01·T02·T05·P07과 저장소 구성 개편

- C03 `SparseArray`·`SlotArray`, T01 `StringBuilder`·`{}` 서식·엄격한 숫자 해석·분할/결합, T02 영속 `NameKey`, T05 경로 구성 요소·플랫폼 표기를 구현하고 각각 독립 리뷰 결과(서식의 배열 밖 읽기·LIFO allocator Fatal·최단 표기 오류, NT namespace 변환, SlotArray 반복자 재사용 감지 등)를 반영했다.
- P07 `TimeSpan`·`DateTime`·`platform::UtcTicks`를 구현했다(UTC 전용, 시간대·timecode·engine tick은 후속).
- 저장소를 Core(기반 라이브러리)·Engine(게임 엔진 계층)·Programs·Build로 나누고 모듈마다 `<모듈>.Build.cs`·`Tests/`를 두는 구성으로 바꿨다([저장소 구성](../Guides/RepositoryLayout.ko.md)). 이전 CMake/Python 경로는 제거했다. 프로젝트·플러그인 기술자(`.rocksproject`·`.rocksplugin`)의 형식·검증·플러그인 해석을 추가했다(빌드 통합은 후속).
- 검증: Windows Debug native 719·harness 94·meta 41, policy·format, 빌드 도구 회귀 19그룹, SDK·외부 게임 통합 테스트, Commandlet, Android x86_64 에뮬레이터 716. 도구 self 검사의 IdentityGit 4건은 `pwsh`가 없어 실행되지 않는다. macOS는 빌드하지 않았다.

## 2026-11-12 엔진 작업 준비: 빌드 구성·기술자 기반 빌드·B01/B02

- 빌드 구성 Debug·Development·Release·Asan([빌드 구성](../../Build/README.md#빌드-구성)). Release는 ThinLTO(compiler 폴더의 llvm-lib·lld-link 강제)와 PDB를 쓴다. 구성 매크로 `ROCKS_BUILD_*`(정확히 하나), 모듈 최적화 재정의 `CodeOptimization`(UE `OptimizeCode` 대응), 임시 최적화 끄기 `ROCKS_DISABLE_OPTIMIZATION`과 제품 소스·규칙에 남지 않게 하는 정책 검사를 추가했다.
- 게임 빌드가 `.rocksproject`·`.rocksplugin`으로 모듈을 고른다(플러그인 활성화, Editor·Release Developer·플랫폼 필터, 규칙과 기술자 대조, 켠 플러그인 모듈 빌드). 엔진 저장소의 `Engine/Plugins` 연동은 후속이다([저장소 구성](../Guides/RepositoryLayout.ko.md)).
- B01·B02(a67689d)와 위 빌드 변경을 각각 독립 리뷰했다. 반영: 혼합 타입 검사 산술이 음수 인자를 usize로 바꾸던 문제와 usize·uint64 플랫폼 이식성, `[[nodiscard]]`, 곱셈 oracle의 성공 경로 부족, AVX2·FMA의 AVX 의존, archiver·linker를 PATH 대신 compiler 폴더에서 찾기, 최적화 인자 거부 범위(`/Oy-` 허용, `--optimize`·link LTO 인자 거부), Release PDB, 기술자 snapshot 순서, 켠 플러그인 모듈 빌드, 정책의 `optnone`·`#pragma optimize`·커밋된 `CodeOptimization.Never`. 후속으로 남긴 것: 규칙 Configure가 기술자 필터 전에 실행됨, ThinLTO 캐시, CPU bit의 OS 값 대조 oracle, ToolTests 단독 compile probe의 구성 매크로 전달.
- macOS CI가 처음 실제로 실행되며(저장소 공개 전환 후) `std::to_chars(double)`가 배포 대상 macOS 13.0에서 사용 불가인 테스트 문제를 드러냈다. libc++가 사용 불가로 표시하면 표준 대조를 건너뛰고 왕복만 확인하도록 고쳤다.
- 검증(Windows x64 clang-cl, 마지막 소스): Debug native 728(BaseTests 포함), Development native 728, Release(ThinLTO) native 728·harness 94·meta 41(구성 4 × 최적화 재정의 3 프로필), ASan native 728·ASan harness 95, 빌드 도구 회귀 20그룹, SDK·외부 게임 통합 16건(Release ThinLTO SDK·게임 실행, 플러그인 필터 포함), Commandlet, policy·format. Android x86_64 에뮬레이터 Debug 725·Release(ThinLTO) 725. 도구 self 검사의 IdentityGit 4건은 `pwsh`가 없어 실행되지 않는다. macOS는 CI 결과로 확인한다.

## 2026-11-13 PlatformBase 자식 프로세스(P06 일부)

셰이더 컴파일 워커·외부 도구 실행의 선행 기반으로 `Platform/Process.h`를 추가했다(상세 계약·UE 5.8 대조: [플랫폼 계층](../Design/PlatformLayer.ko.md) "자식 프로세스와 pipe"). 시작·대기·종료 코드·자손까지 강제 종료(Windows job object, macOS 프로세스 그룹)·시간 제한 pipe·출력·오류 동시 수집 `RunProcess`·PID 생존 확인·실행 파일 경로를 제공한다. Android는 `Unsupported`다. Windows UTF-16 변환·`\?\` 접두사 제거·오류 변환은 파일 backend와 함께 `Private/Win64/WindowsString.h`·`WindowsError.h`로 모았다.

- 독립 리뷰 2회를 반영했다: Windows batch 파일 인자 주입 거부, 출력이 쉬지 않을 때의 굶주림과 남은 출력 수집 상한(전체 시간 ≤ timeout + 10초), pipe 이름 난수, 닫힌 부모 표준 handle, `Terminate` 실패 시 요청 미기록, macOS kqueue 경합·`ECHILD`·대기 실패와 시간 초과 구분·`E2BIG`·argv[0].
- Windows 입력 pipe는 비차단(`PIPE_NOWAIT`) 동기 handle로 바꿨다. overlapped 쓰기를 시간 초과로 취소하면 자식이 이미 읽은 일부를 0바이트로 보고해 `WriteInput`의 쓴 양이 틀렸다.
- 검증(Windows x64 clang-cl): 프로세스 시험 21건, Debug native 897, ASan native 897, 정책·형식 검사. 자식은 테스트 실행 파일을 `--process-probe`로 다시 띄운 probe다. Android x86_64 에뮬레이터(API 35) Debug는 894건 중 프로세스 21건을 포함해 889건이 통과했다. 실패 5건(Json·Unicode)은 저장소 시험 데이터 파일을 기기에 올리지 않아 생기며 이번 변경과 무관하다. macOS 구현은 로컬에서 빌드하지 않았으며 CI 결과로 확인한다. 첫 macOS CI(run 43372088377)에서 빌드와 프로세스 시험 20건이 통과했고, 1건(`Process_WaitTerminateCloseAndRestart`)은 스스로 끝난 자식의 `Terminate`가 실패했다. macOS는 zombie만 남은 프로세스 그룹에 신호를 보내면 ESRCH가 아니라 EPERM을 돌려주기 때문이며, 직접 자식이 끝난 뒤의 EPERM을 성공으로 보도록 고쳤다.
- Android 실행에서 기존 `FileSystem_StandardDirectories`가 앱 디렉터리를 scratch 경로로 등록한 뒤 지워, 이후 `Temporary`가 없는 경로를 가리키는 것을 확인했다(등록은 프로세스 전역이며 되돌릴 수 없다). 프로세스 시험은 다른 PlatformBase 시험처럼 작업 디렉터리 기준 상대 이름을 쓰도록 바꿨다. 등록 시험의 정리 방식은 후속이다.

## 2026-11-15 Crypto 모듈(C1–C4)

libsodium 1.0.22-stable 기반 범용 암호 모듈 `Crypto`를 추가했다(설계: [Crypto](../Design/Crypto.ko.md), 세그먼트 형식: [CryptoSegmentFormat](../Design/CryptoSegmentFormat.ko.md)). 브랜치 `feature/crypto`.

- C1 기반과 일회성: SecretArena 키 저장소, 키 타입·KeyBlob 직렬화·label 등록부, 난수·상수 시간 hex·base64, 해시·MAC·KDF·Argon2id, AEAD(XChaCha20·ChaCha20-IETF·AES-256-GCM·AEGIS), Ed25519·Ed25519ph, kx·sealed box, X-Wing·ML-KEM-768, macOS arm64 DIT.
- C2 HW 전용 AES 경량 계층(libsodium aesni·armcrypto 파생, `Derivation.json`): AES-128-GCM, GCM 멀티파트, CTR(32·64·128 bit 카운터), AES-CMAC. 소프트웨어 AES는 없다.
- C3 스트리밍: secretstream, 세그먼트 스트림(순차·임의 접근·병렬 writer), 고정 seed 변형 fuzz 시험. C4: KeyRing·공급자, AsyncCrypto(Task 모듈).
- 정책 검사: target 속성·AES/SHA intrinsics 디렉터리 허용 목록, 시험 접근점·`ROCKS_TESTING`·libsodium 전역 설정 위치, 파생 소스 출처. Android 기기 runner가 data 라이브러리 파일을 올린다.
- 검증(Windows x64 clang-cl): Debug native 1352, Asan·Release, Android x86_64·arm64 빌드, x86_64 에뮬레이터 1349, Wycheproof(AES-GCM·ChaCha·XChaCha·HMAC·HKDF·Ed25519·X25519·ML-KEM·AES-CMAC·secretstream). macOS arm64 CI(run 43686796858, macos-15)에서 `armAes·armPmull·armDit·armSb`가 모두 감지되고 arm64 AES 커널 스칼라 대조·자가 시험을 포함해 Debug·Asan·Release 각 1349건이 통과했다(Windows job도 통과). macOS의 DIT 범위 비용 측정(6.4절)은 아직이다.

## 2026-11-16 PlatformBase 동적 라이브러리(셰이더 P10)

셰이더 워커의 도구 로드와 Vulkan 로더의 선행 기반으로 `Platform/DynamicLibrary.h`를 추가했다(상세 계약·UE 5.8 대조: [플랫폼 계층](../Design/PlatformLayer.ko.md) "동적 라이브러리", 요구: [셰이더 시스템](../Design/ShaderSystem/05-Prerequisites.ko.md) 5.3절 P10). 절대 경로만 받는 `Open`(Windows는 의존 DLL을 같은 디렉터리·System32에서만 찾는다), OS 공급 라이브러리를 이름으로 여는 `OpenSystem`, 심볼 표를 한꺼번에 찾고 실패하면 되돌리는 `Find`, 얻은 심볼 표를 세는 `DynamicLibraryLease`(남아 있으면 `Close`가 `Busy`, 소유자가 먼저 사라지면 마지막 lease가 내린다)를 제공한다. PlatformWindow의 XInput 직접 로드(`LoadLibraryExW`·`GetProcAddress`)를 `OpenSystem`·`Find`로 옮겼다.

- 시험 라이브러리: Rocks.Build에 공유 라이브러리 모듈 종류를 더하지 않으므로 시험 지원 코드(`TestSupport/DynamicLibraryFixture.h`)가 실행 중에 데이터 전용 PE32+ DLL(export·import만, 코드 없음)을 직접 쓴다. macOS·Android 생성기는 후속이며 그 플랫폼에서는 의존·검색 시험이 SKIP이다.
- 검증(Windows x64 clang-cl): 동적 라이브러리 시험 8건 — 인자 음성 대조, 파일·디렉터리·비라이브러리·없는 시스템 이름 오류, 심볼 조회·없는 심볼·표 되돌리기·lease 수·`Busy`·이동, 8 스레드 동시 조회의 lease 수, 같은 디렉터리 의존 해결(A의 import 칸 = B의 export 주소)과 의존 없음 `NotFound`, 소유자 소멸 뒤 lease가 내림, MAX_PATH 경계 앞뒤(239–261)와 긴 경로(작업 디렉터리 길이와 무관하게 정확한 길이로 만든다), 그리고 음성 대조(의존 DLL을 현재 디렉터리에만·PATH에만 두면 `NotFound`이고 같은 자리에서 OS 기본 검색 대조군은 연다, 자식 probe에서 실행). Foundation Debug·Asan native 각 1820건 통과, Engine 대상 Debug 빌드(PlatformWindow XInput), 정책·형식 검사.
- Android: arm64·x86_64 교차 빌드, x86_64 에뮬레이터(API 35)에서 동적 라이브러리 시험 4건 통과·4건 SKIP(시험 라이브러리 생성기 없음). macOS는 이 기계에서 빌드하지 않았다(CI가 맡는다).

## 2026-11-17 셰이더 도구 표·도구 열기·Release 배제(셰이더 P4)

셰이더 워커 선행 기반으로 도구 표와 도구 열기 계층, 정책 검사를 추가했다(요구·진척: [셰이더 시스템](../Design/ShaderSystem/05-Prerequisites.ko.md) 5.3절 P4·9절). 브랜치 `feature/shader-tools`.

- 도구 표 `Developer/ShaderToolTable`: 규칙이 Engine 루트 `kind: binary` manifest에서 생성 TU를 만들고(Rocks.Tooling.Common `ShaderToolTableSource`) Rocks.Build가 `<out>/GeneratedSources/<모듈>/`에 써서 컴파일한다. 이를 위해 Rocks.Build에 `NativeModuleInput.GeneratedSources`(규칙이 만든 생성 번역 단위, BuildInfo와 같은 방식)를 더했다. 빌드 대상 호스트의 도구 이름·버전·저장소 디렉터리 이름·파일 SHA-256·크기·role만 담는다.
- 도구 열기 `Developer/ShaderToolLoader`(워커 자리): 사용자 저장소 루트(bootstrap과 같은 위치), runtime 파일의 크기·SHA-256 대조 뒤 `DynamicLibrary::Open`, bootstrap 안내 오류(`NotBootstrapped`·`DigestMismatch`), DXC·FXC·SPIRV-Cross·SPIRV-Tools 함수 표와 네 도구 묶음 `ShaderToolSet`, DXC 버전 조회(Windows). `dxcapi.h`는 `Windows.h`·`Unknwn.h`·`objidl.h` 뒤에서 경고 0이다(빌드가 `WIN32_LEAN_AND_MEAN`을 정의한다).
- 정책 검사: `shader-tool-table`·`shader-tool-binary-load`(도구 표 참조와 binary 로드를 따로), Release 배제 `release-developer-module`·`release-shader-compiler`·`release-windows-opengl`. "Release 대상"은 새 `TargetRules.Type`(UE TargetType 대응, 기본 Game, 도구·시험·벤치마크·Commandlet은 Program)이 Game인 타깃이다. 규칙 평가를 위해 `RuleLoader`를 Rocks.Build.Abstractions로 옮기고 `LoadAll`을 더했다. 알려진 예외(D3D12Graphics `d3dcompiler`, Sandbox의 Windows OpenGLGraphics)는 `policy` 출력에 `note:` 줄로 나왔고, 없어지면 `release-exception-stale`이 실패한다. SH2e2(2026-11-24)에서 `D3DCompile`·`d3dcompiler` 링크와 Windows Release OpenGL 링크를 없애며 예외를 모두 지웠다(정책이 예외 없이 통과한다).
- 시험 probe: FoundationTests runner에 상위 계층 시험이 `--process-probe` 모드를 이름으로 등록하는 `RegisterProcessProbe`를 더했다(도구 열기의 현재 디렉터리·PATH 음성 대조가 쓴다).
- 남은 것: 런타임 의존 파일 복사(`RuntimeDependencies`·`redist`)는 결정 3 뒤, macOS 도구 열기(산출물 없음)·`QueryDxcVersion` macOS 구현, CI의 저장소 캐시(SH0).
- 검증(Windows x64 clang-cl, Debug): Foundation native 1836·self 130, EngineTests native 1914(도구 표 3건·도구 열기 5건 포함, bootstrap한 저장소로 네 도구를 열어 SKIP 없음), Sandbox·Commandlet 빌드, Rocks.Build 회귀 41그룹(생성 번역 단위 포함), SDK·외부 게임 통합 22건, policy(알려진 Release 예외 2건 알림)·format. Asan은 실행하지 않았다(엔진 브랜치 병합 전 묶음 검증에서 돈다). macOS는 빌드하지 않았다.

## 2026-11-17 셰이더 형식 정의·엔진 컴파일 프로필(셰이더 P6a)

셰이더 형식 정의와 엔진 컴파일 프로필을 추가했다(요구·진척: [셰이더 시스템](../Design/ShaderSystem/05-Prerequisites.ko.md) 5.1절 P6a·12.1절). 같은 날 사용자가 결정 2(HLSL 2021: D3D12·Vulkan·Metal 켬, D3D11 끔)·3(D3D12 SM 6.6, Windows 10은 Agility SDK 재배포)·5(metallib은 Apple Metal Developer Tools가 있는 Windows에서도)·6(자체 전처리기)을 정했고 형식 정의 값에 반영했다. 브랜치 `feature/shader-tools`.

- 형식 정의 `Engine/Config/ShaderFormats/<id>.json5`: `D3D12_SM6`·`D3D11_SM5`·`VULKAN_SM5`·`METAL_SM5`·`GLES31_ANDROID`·`GLES31_PC`, 자리만 둔 `VULKAN_ANDROID`·`METAL_IOS`. 도구 목록·HLSL 2021 기본값·컴파일 경로와 셰이더 모델·target env·ESSL·MSL 버전·바인딩 규약 버전·처리기 버전·상한·기능·장치 요구·생산 호스트를 담는다. SH0 측정(S2·S12·`ROCKS_IMAGE_FORMAT`)을 값으로 옮겼다.
- 엔진 컴파일 프로필 `Engine-Windows.json`·`Engine-MacOS.json`(`{schema, id, host, formats}`).
- 읽기 코드 `Developer/ShaderCompiler`(`ShaderCompilerCommon/ShaderFormatDefinition.h`, Core JSON): 모르는 속성·어휘 밖 값 거부, 도구 이름을 도구 표(P4)와 대조, backend–처리기–경로 짝, 프로필 형식의 해석(없음·자리만 둔 형식·생산 호스트 아님), 프로필 공통 상한 `CommonLimits`, 형식 정의 SHA-256(파일 byte, job 키 3항). 오류는 JSON 경로와 줄을 돌려준다.
- 남은 것: job 키 계산(P5), 공통 상한의 워커 검사, 런타임 의존 파일 복사(Agility SDK `redist`, P6b 또는 SH2), macOS 실행 시험.
- 검증(Windows x64 clang-cl, Debug): EngineTests `ShaderFormat_*` 8건(저장소 정의 8·프로필 2 전체 읽기, 결정·측정 값, Windows 프로필 공통 상한, 음성 대조 40건), format·policy.

## 2026-11-17 좌표·단위 UE 5.8 전환(Core 수학·World)

사용자 요구에 따라 공간 좌표계·회전 의미·행렬·Transform 규약·월드 단위를 UE 5.8과 같게 바꿨다. 이전 규약(오른손 +Y 왼쪽·미터·라디안·column vector)은 요구와 달랐으며 호환 계층은 두지 않았다. 규약·UE 근거·시험은 [수학 구현](Math.ko.md) 2절·5절에 있다.

- Core 수학(C1–C4): 왼손 +X 전방·+Y 오른쪽·+Z 위 방향 상수와 외적 설명, quaternion 양의 각 = 왼손 회전, `Rotator` 도·`pitch, yaw, roll` 순서·UE 변환식·정규화, 행 벡터 `p·M`·행 우선 색인(메모리 바이트는 그대로)·`A * B`는 A 먼저, `Transform` 모든 성분 double·`TryMultiply(local, parentToWorld)`, UE 인자의 원근·직교·view 행렬, 기하 앞면은 UE `FPlane`·Chaos 식(렌더 메시 앞면과 반대임을 명시), `Ray` 기본 방향 +Z, cm↔m 경계 변환 `UnitConversion.h`.
- World·리플렉션(C1·C2·C5): `SceneComponent` 위치 cm·월드 행렬 = 상대 × 부모, Core 값 미러(`Rotator` 필드 순서·도, `Transform` 멤버 순서·double) 주석과 시험. 위치·회전 저장 데이터가 없어 migration은 두지 않았다.
- 문서(C6·C8): 전체 구현 계획 개정 1.12(2.2·2.3·10.4·16·33.17절 등), Core 상세 명세, 리플렉션·World·공간 인덱스(cm)·Sparks(SD18 번복) 설계를 고쳤고, 물리 기준을 PhysX 5에서 Jolt로 되돌리며 [물리 어댑터 경계](../Design/PhysicsJoltAdapter.ko.md)를 새로 썼다(설계만, Jolt 미도입).
- 남은 것: 렌더 경계 코드(셰이더 행렬 전달·앞면·Sandbox 기대값, 렌더 세션 소관), 카메라·입력 이동·물리 구현(미구현, 계약만), Jolt 규약과 UE 물리 API 단위 검증 항목(물리 어댑터 경계 8절), 밀도·각충격량 단위 변환 함수.

## 2026-11-19 공통 실행 진입점과 크래시 수집(LC1–LC7)

[크래시 처리·실행 진입점 설계](../Design/CrashHandlingAndLaunch.ko.md) LC1–LC7을 구현했다(사용법: [공통 실행 진입점과 크래시 수집](CrashHandlingAndLaunch.ko.md)).

- PlatformBase 크래시 수집기: Windows SEH 보호 프레임·unhandled filter·CRT 치명 hook·선택 기능 힙 손상 VEH, 같은 실행 파일의 덤프 도우미(`PssCaptureSnapshot` 덤프, 실패하면 프로세스 안 덤프), `CrashInfo.json`, 종료 콜백(로그 flush), 연관 파일 칸, 실행 단계 표시. POSIX는 신호 처리기·`sigaltstack`·`CrashInfo.json`이고 덤프는 OS 수집기에 넘긴다. 로깅 LG18의 처리기를 이 수집기로 옮겼다.
- Core `ProcessCommandLine`과 `Launch` 모듈(`ROCKS_IMPLEMENT_APPLICATION`): 모든 native 실행 파일(Sandbox·RocksCommandlet·시험 실행기·벤치·ShaderToolSpike·게임 템플릿)이 같은 진입점·크래시 수집·도구 로그·종료 코드 경로를 탄다. 진입점 직접 정의는 policy `process-entry-point`가 막는다.
- 엔진 연계: Engine 단계 표시, Sandbox 종료 요청 다리(Ctrl-C → 다음 프레임 경계의 `RequestExit`), `RequestExit` 소유 스레드 검사, unhandled filter 교체 경고.
- 검증(LC7 끝 체인): Windows Foundation·EngineTests Debug, Release ThinLTO 크래시 필터, Rocks.Build.Tests·IntegrationTests, format·policy, Commandlet·Sandbox self-test 통과. Asan 크래시 필터는 LC5–LC6에서 통과. Android x86_64 에뮬레이터에서 C++ 시험과 크래시·Launch probe를 직접 실행했다. macOS·POSIX Asan·Android 실기기·Windows arm64는 실행하지 않았다(설계 24.2절).
