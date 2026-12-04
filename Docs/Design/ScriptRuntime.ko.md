# ScriptRuntime 설계(EI2)

기준일: 2026-12-02 · 개정 55 · 상태: EI2a–EI2e·EI2f1·EI2f3·EI2f4·EI2f5·EI2f6a·EI2f6b·EI2f7·EI2f8a·EI2f8a2·EI2f8b·EI2f8c·EI2f8c2·EI2f8d1a·EI2f8d1b·EI2f8d2a 구현(EI2f8d2b·f8e·f9–f11·EI2g 남음 — f2는 EI5로, f6c는 소비자가 생길 때)

## 개정 이력

- 개정 4(2026-12-02): EI2a 구현(5절).
- 개정 55(2026-12-04): EI2f8d2a 구현(12절 — 고정 원소 Set).
- 개정 54(2026-12-04): EI2f8d2 설계(12절 — f8d2a Set, f8d2b Map·형식 11 CLAS 대상 두 칸; 리뷰 반영: 객체 키 Unsupported, 키 종류 단계 문구, enum 키 표지, 값 없는 넣기, Flush 경고, decode 중복 해시).
- 개정 53(2026-12-04): EI2f8d1b 구현(12절 — enum·struct 원소 배열).
- 개정 52(2026-12-04): EI2f8d1a 구현(12절 — 고정 원소 형식 배열 스크립트 필드).
- 개정 51(2026-12-04): EI2f8d1을 f8d1a(고정 원소 형식 배열 — 기존 템플릿 상자)·f8d1b(enum·struct 원소 — XF8)로 나눔, 형식 11 대상 목록은 f8d2로(12절).
- 개정 50(2026-12-04): EI2f8d 설계(12절 — 컨테이너 스크립트 필드, ExternalFieldStorage XF8·XF9 위, f8d1 배열·f8d2 Set·Map; 리뷰 반영: weak 객체 원소, 값 없는 Insert 규칙, 중첩 거부, 원소 수 상한 경고, CLAS 대상 목록 일반형).
- 개정 49(2026-12-04): EI2f8c2 구현(12절).
- 개정 48(2026-12-04): EI2f8c2 설계(12절 — `S?` 엔진 struct Optional 스크립트 필드, ExternalFieldStorage XF7 위).
- 개정 47(2026-12-04): EI2f8c 구현(12절).
- 개정 46(2026-12-04): EI2f8c 설계(12절 — 엔진 struct 스크립트 필드, ExternalFieldStorage XF6 위; `S?`는 f8c2; 리뷰 반영: 배치 밖 멤버 struct 거부, load의 ReadOnly 멤버 복원, 모양 어긋남 필드 로그).
- 개정 45(2026-12-04): EI2f8b 구현(12절).
- 개정 44(2026-12-04): EI2f8b 설계(12절 — 엔진 enum·enum? 스크립트 필드, ExternalFieldStorage XF5 형식 지움 상자 위; 리뷰 반영: Hidden 값 로드 실패 결정, Flags enum 거부, Sparks enum 판정, 수 필드 targetId 거부 시험).
- 개정 43(2026-12-04): EI2f8a2 설계·구현(12절 — Optional 스크립트 필드, 리뷰 반영: 표지 검사, 엔진 Emplace·Reset 경로 확인, none → "" 통지, string? allocator, 거부 문구).
- 개정 42(2026-12-04): EI2f8a 구현(12절 — 수학 미러·Soft 스크립트 필드).
- 개정 41(2026-12-04): EI2f8 설계(12절 — f8a–f8e 나눔, f8a 수학 미러·Soft 스크립트 필드, 리뷰 반영: Optional 필드 f8a2, 같은 묶음 Soft 대상, 인라인 준비, Color 줄임 진단, verifier 구조 판정, NeedsInit 0 값 구간).
- 개정 40(2026-12-04): EI2f7 계산 속성 구현(12절 — 형식 10, host 묶기·GETF·SETF, CallNative 인자·결과 공용화).
- 개정 39(2026-12-04): EI2f7 계산 속성 설계(12절 — 형식 10 REFS getter·setter ID, 리뷰 반영: 계산 속성 명시, B31 모양·같은 클래스·ValueType 대조, setter OOM, 파괴 지연·가상 접근자·파생·Changed).
- 개정 38(2026-12-04): EI2f6c를 소비자가 생길 때로 미룸(12절 — 스크립트 노출 엔진 함수에 컨테이너 매개변수·반환이 없다).
- 개정 37(2026-12-04): EI2f6b 구현(12절).
- 개정 36(2026-12-04): EI2f6b Registry 컨테이너 필드 설계, 컨테이너 인자·반환은 EI2f6c로(12절).
- 개정 35(2026-12-04): EI2f6a 구현(12절).
- 개정 34(2026-12-04): EI2f6 컨테이너 설계(12절 — f6a 필드, f6b 인자·반환·강한 참조 컨테이너, 리뷰 반영: 키 종류, 약한 참조 키, Soft 원소 null, MaxElements, struct 원소의 숨은 멤버, 성능 한계).
- 개정 33(2026-12-04): EI2f5f 구현(12절).
- 개정 32(2026-12-04): EI2f5f 참조 struct 쓰기 설계(12절).
- 개정 31(2026-12-04): EI2f5e2 구현(12절).
- 개정 30(2026-12-04): EI2f5e2 struct 멤버 Optional 설계(12절).
- 개정 29(2026-12-04): EI2f5e 구현(12절).
- 개정 28(2026-12-04): EI2f5e Optional 설계(12절 — 리뷰 반영: VM `string` 값 non-null 불변식, 단일 값 FieldValue 모양, Emplace의 숨은 멤버 의미, struct 멤버 Optional은 f5e2로).
- 개정 27(2026-12-04): EI2f5d 구현(12절 — FunctionReflection FD9 개정 6 `StructArgument`·`StructResult`).
- 개정 26(2026-12-04): EI2f5c 구현(12절).
- 개정 25(2026-12-04): EI2f5a·EI2f5b 구현(12절).
- 개정 24(2026-12-04): EI2f5 엔진 struct 설계(12절 — f5a–f5f로 나눔, 리뷰 반영: offset은 버퍼 전체 기준 절대 위치, 강한 참조 struct 쓰기는 f5f, host의 버퍼 모양 대조, 기본값 캐시, 숨은 멤버 의미, f5d는 기본 생성 상자).
- 개정 23(2026-12-04): EI2f4 구현(12절 — 구현 중 정정: setter 없는 필드도 상자 하나에 모든 잎을 쓴 뒤 자리 교환, 리뷰 반영: 미러 필드 NaN·무한 읽기 시험, getter 같은 값 통지, 미러 bit 수 고정).
- 개정 22(2026-12-04): EI2f4 수학 미러 설계(12절 — 리뷰 반영: 양방향 유한성·float 범위(f1 실수 경로 포함), 같은 값 판정은 일반 필드만·비트 비교, getter·setter·객체 밖 필드 규칙, Result 값 칸 순서, 시험 보강).
- 개정 21(2026-12-04): EI2f3 구현(리뷰 반영 — 값 원인 로그 양방향(slot 값·enum case), 건너뛴 호출 0 값 실패 로그, 검사 뒤 쓰기, 로그 단언 시험, 경로 있는 반환 시험).
- 개정 20(2026-12-04): EI2f2(Name·Tag·Class)를 EI5로 옮기고(소비자·사전이 없다), EI2f3 Soft 설계(12절 — 리뷰 반영: lo·hi는 host 약속과 변환 한 쌍, 없음은 모든 slot 0, 멤버 이름 원인 로그, 컨테이너 원소 Soft 자리, 시험 보강).
- 개정 19(2026-12-04): EI2f1 구현(리뷰 반영 — 실패 코드 셋 분류·ErrorCode 표·SL `Error.Failed`·파괴 지연 실패·NewResult 무조건 소유 이전·표 완전성 시험).
- 개정 18(2026-12-04): EI2f를 f1–f11로 나누고(12절 — 의존 순) EI2f1(Result 반환·Error 대응)을 정한다.
- 개정 17(2026-12-04): EI2e — 연동 목록(SparksEngineIntegration 개정 10)에 SE-O3·R3·R8과 EI2 상태 반영.
- 개정 16(2026-12-04): EI2d3 구현(리뷰 반영 — 레코드 대조를 Initialize에서 등록 끝 탐침 객체로 옮김(생성 트랜잭션 override 오탐), 실패는 InvalidArgument, 공유 등록 과제 세부, Initialize 계약).
- 개정 15(2026-12-04): EI2d3 설계(11절) — 레코드 대조는 클래스마다 첫 Initialize에서 스크립트 필드만, 그래프 왕복, 여러 Registry가 TypeRegistry를 공유할 때의 hook 문맥 문제를 EI3·EI6 과제로 기록.
- 개정 14(2026-12-04): EI2d2b 구현(10절 "구현 중 정한 것" — 리뷰 반영, EI2c2 타입 참조 정정, interface 대상 필드는 EI2f).
- 개정 13(2026-12-04): EI2d2 설계(10절) — 형식 9 CLAS 기반 TypeId, 클래스 등록(TypeSchema·함수표 합성), 지원 필드 형식(EI2c2 값 대응 — 그 밖은 EI2f까지 등록 거부), attach는 생존 검사 없이(생성 중 객체), SETF 통지는 instance별 bitset과 FlushFieldWrites, `ObjectRegistry::MarkExternalWrite`.
- 개정 12(2026-12-04): EI2d1 구현(9절 그대로, 리뷰 반영 — 바뀜 비교는 유지 자원 해제 앞, 캡처 중 AWAIT 금지, MakeLiteral 결정성 계약).
- 개정 11(2026-12-02): EI2d를 EI2d1(VM host API)·EI2d2(등록·attach·통지)·EI2d3(레코드 대조·그래프 왕복)로 나누고 EI2d1을 정한다(9절). attach의 Buf는 깊은 복사가 아니라 공유(VM 값은 COW — SparksVm LC5b2)로 정정.
- 개정 10(2026-12-02): EI2c2 설계 확정·구현(8절) — 엔진 enum은 Hidden을 뺀 case 번호로 대응(SparksBinding B4), 객체 참조는 `?<x>`, 필드는 PathRead·PathWrite, 계산 속성은 EI2f로 옮김, 런타임 노출 표지가 없는 한계(EI2g). 개정 8의 생존 판정을 바로잡는다 — B12의 PendingDestroy는 World 파괴 지연(Registry로는 Alive — FunctionReflection FD8)이고 Registry 파괴 요청은 모든 접근이 Destroyed라, IsAlive는 Alive만이고 파괴 지연은 host 조회 함수(`SetPendingDestroyQuery` — EI3가 World로 채움)가 알린다.
- 개정 9(2026-12-02): EI2c1 구현(7절).
- 개정 8(2026-12-02): EI2b 리뷰 반영 — 종료 순서 계약(SR-D2 — 객체 회수 → 타입 해제 → runtime → Registry, 남은 instance는 Fatal), IsAlive는 Alive·DestroyRequested(lease 없는 InspectLifecycle).
- 개정 7(2026-12-02): 엔진 참조를 이름이 아니라 안정 ID로 묶는다(SR-D3·SR-D4) — 형식 8의 REFS 항목에 엔진 선언 ID(FunctionId·FieldId·TypeId)와 주인 TypeId를 싣고, host는 TypeRegistry에서 ID로 찾는다(런타임은 binding schema 파일도 컴파일러도 읽지 않는다, 엔진 이름 바꾸기에도 안전하다). EI2c를 EI2c1(형식·컴파일러·VM 묶기 요청)과 EI2c2(host 묶기·호출)로 나눈다.
- 개정 6(2026-12-02): EI2b 구현(6절).
- 개정 5(2026-12-02): EI2a 리뷰 반영 — subobject attribute bit, verifier의 ID 중복·모르는 attribute 거부, 초기값 캡처의 전제(SL은 변경 가능한 전역이 없다, 결정성은 두 번 캡처해 대조, Buf는 attach마다 깊은 복사, 로드 객체는 `$init` 없음, 임시 instance용 VM API).
- 개정 3(2026-12-02): 상수 초기값 표 대신 초기값 캡처(SR-D10) — host가 등록 때(처리 표시 밖) 엔진 객체 없는 임시 instance에서 `$init`을 한 번 돌려 slot 값을 캡처하고, attach와 raw load가 그 캡처를 쓴다(XF-D11이 구조로 성립 — struct·문자열·컨테이너 기본값도 된다). 컴파일러가 상수식을 판정하지 않아도 된다. `$init`이 엔진을 건드려 캡처가 실패하는 클래스만 `NeedsInit`(생성 뒤 `$init`, 레코드 없음). 형식 8은 ID와 attribute만(SR-D3).
- 개정 2(2026-12-02): 설계 교차 검증 반영 — attach는 instance 저장소와 상수 초기값 표만, `$init`은 처리 표시 밖 새 spawn에서만(SR-D10, 형식 8에 상수 초기값 표 — SR-D3), TypeSchema 합성의 앞부분 규칙(subobject·interface 구현 표·이벤트 연산·상속 flag·Within을 싣고 함수 표는 싣지 않는다 — SR-D8), session은 Registry 하나에 묶이고 먼저 닫힌다(SR-D2), VmHost 함수별 대응표와 FieldId 묶기·계산 속성(SR-D4), SETF 알림은 바뀐 값만·변경 표지·통지 묶음(SR-D7), ID 발급 역할 분담(SR-D3), 모듈 로드·session 소유와 시험 fixture(4절).
- 개정 1(2026-12-02): 첫 설계.

## 1. 목적과 범위

EI2는 Sparks VM을 엔진 객체 위에서 돌리는 host를 만든다. 결과물은 모듈 `ScriptRuntime`(ObjectRuntime 위)이다.

- **VM host 구현:** `VmHost`(SparksVm `VmHost.h`)를 ObjectRegistry 위에서 구현한다. Ref bank 값과 객체 handle을 잇고, 엔진 함수·필드·타입을 묶어 호출한다.
- **Sparks 클래스 타입 등록:** 링크된 모듈의 CLAS 구역에서 런타임 TypeSchema를 만들어 등록한다. 스크립트 필드는 객체 밖 필드(ExternalFieldStorage)이고 저장소는 VM instance다.
- **instance 수명:** 엔진 객체 생성·소멸에 VM instance 생성·Detach를 붙인다(XF-D6 hook).

범위 밖: World 연결(ScriptableComponent, hook 호출 시점, 스크립트 단계 — EI3), 에셋 로드와 유지 자원(EI4), Tag·Loc 등 게임 시스템 리터럴(EI5), reload 경계 적용(EI6 — TypeRevision TR3), Sparks class의 interface 구현 dispatch(IF3), 스크립트 재정의(FR3).

## 2. UE 대응

| UE | Rocks |
|---|---|
| Verse: `UVerseClass`(CoreUObject `Public/VerseVM/VVMVerseClass.h`), 값은 UObject 메모리 안(`VRestValue`) | VM 저장소가 객체 밖(ExternalFieldStorage), 런타임 TypeSchema 등록 |
| Blueprint `UBlueprintGeneratedClass` — 컴파일 결과로 UClass를 만들고 FProperty를 객체 메모리에 둔다, CDO가 기본값 | CLAS에서 TypeSchema를 만들고 필드는 host 저장소, 기본값 레코드는 상수 초기값 표 |
| `UFunction` 호출(`ProcessEvent`·thunk) | 리플렉션 함수 호출(`Object/FunctionCall.h` — FR1) |

## 3. 결정

- **SR-D1 모듈.** `Engine/Source/Runtime/ScriptRuntime`이다. 의존은 SparksVm·ObjectRuntime·ObjectSerialization(SR-D13)·Core다. 컴파일러(SparksCompiler)에는 의존하지 않는다 — 실행에 필요한 것은 bytecode에 싣는다(SR-D3). 시험만 컴파일러를 쓴다(4절).

- **SR-D2 handle 표현과 session 수명.** VM의 Ref 값(u64)은 한 Registry 안의 handle이다: 상위 32비트 slot, 하위 32비트 generation(0은 null). host 하나와 그 VmSession은 Registry 하나에 묶인다. 종료 순서는 계약이다(개정 8): (1) 스크립트 클래스 객체를 모두 파괴·회수한다(Registry Shutdown 포함 — release hook이 session Detach를 부른다), (2) 이 묶음이 등록한 스크립트 타입을 해제한다, (3) ScriptRuntime을 소멸한다(붙은 instance가 남아 있으면 Fatal — 엔진 객체의 attach 표지가 남아 이중 release가 된다), (4) Registry를 소멸한다. 새 Registry는 slot·generation을 다시 쓰므로 옛 Registry의 Ref를 다른 Registry에 쓰지 않는다. 생존(IsAlive)은 Registry의 Alive만이다(개정 10 — 파괴 요청·Discard·cutoff는 Registry 접근도 Destroyed라 null로 읽는다, FunctionReflection FD8). SparksBinding B12의 PendingDestroy는 World 파괴 지연(Registry로는 Alive)이고 host 조회 함수(`SetPendingDestroyQuery` — EI3가 World로 채운다)가 알린다 — 그 대상의 비 Const 호출·setter는 건너뛴다. 조회는 lease 없는 `InspectLifecycle`이다. 편집기 World와 Tryout World는 session을 공유하지 않는다(EI3·EI6에 적는다). 다른 Registry의 handle은 VM에 넘기지 않는다(WrongContext).

- **SR-D3 bytecode 형식 8.** CLAS에 다음을 더한다.
  - 클래스: TypeId(16 byte).
  - REFS 항목: 엔진 선언 참조(NativeFunction·Field·StructField·Type·Event가 엔진 schema를 가리킬 때)의 선언 ID(16 byte — FunctionId·FieldId·TypeId, 이벤트는 그 필드 ID)와 주인 TypeId(16 byte — 타입 참조는 0). 컴파일러가 binding schema의 `id`에서 채운다(Sparks 선언 참조는 0). 계산 속성 필드는 getter·setter FunctionId가 필요하므로 선언 ID 자리에 getter, 별도 칸에 setter를 둔다(EI2c2에서 정한다 — 그 전에는 0).
  - 필드: FieldId(16 byte), attribute bit(u32 — `@edit`·`@save`·`@net`·`let`, SL 10.1). 엔진 FieldFlags로의 대응은 host가 한다(SR-D8): attribute 없는 `var`는 Transient, `@edit`은 영속(편집 노출은 CU1), `@save`는 SaveGame, `@net`은 네트워크 단계, 모든 스크립트 필드는 Notify(SL 5.3 Changed를 엔진 구독자도 받는다).
  - ID 값은 컴파일러가 ID manifest로 푼 것이다(SparksBytecode 6.1). 발급 대기 선언은 0이다. 편집기·개발 빌드의 compile action은 발급 대기를 manifest에 자동 발급해 기록하고 다시 컴파일한다(EI6 — LC8 `sparks ids`와 같은 발급). CI·쿠킹은 발급 누락을 오류로 낸다(C++ RMC2100과 같은 역할 분담). host는 ID가 0인 클래스·필드를 등록하지 않는다(진단).
  - 덤프는 0이 아닌 ID와 attribute만 쓴다(attribute를 쓴 corpus 필드 줄이 바뀐다 — EI2a에서 golden 갱신).

- **SR-D4 VmHost 대응표.**

  | VmHost 함수 | EI2 |
  |---|---|
  | Bind — NativeFunction | REFS의 주인 TypeId·FunctionId로 TypeRegistry에서 함수를 찾는다(자기와 기반 사슬·구현 interface — IF1c `FindFunctionLocked`와 같은 규칙), 서술자는 함수 schema 시그니처와 대조 |
  | Bind — Field | 주인 TypeId·FieldId로 찾는다(index는 revision·파생에서 밀린다). 계산 속성(SparksBinding B30–B35)은 getter·setter FunctionId로 묶는다 |
  | Bind — Type | TypeId → 묶음 번호 ↔ TypeId 표(엔진 클래스·interface·enum·struct) |
  | Bind — Context·Literal | Context는 host 문맥(EI3), Literal은 숫자·문자열만(Tag·Asset 등은 EI4·EI5) |
  | IsAlive | Registry 조회(살아 있고 파괴 요청 전) |
  | GetContext | host 문맥 handle(EI2는 시험이 정한다) |
  | GetField·SetField | 엔진 필드 read·write(FieldWriteOperation), 계산 속성은 getter·setter 호출(setter 실패는 원인 로그 + 값 유지, PendingDestroy는 setter를 건너뜀 — B33) |
  | CallNative | FunctionCall(SR-D5) |
  | IsA | 엔진 클래스는 `TypeLease::IsA`, 엔진 interface는 `Implements` |
  | ResolveVirtual | EI2는 Sparks 함수만(같은 모듈 override는 VM 링크가 푼다), native override는 FR3·IF3 |
  | ReleaseHeld·StartLoad·WatchLoad | EI4(지금은 계약 위반 — 진단) |
  | MakeLiteral | 숫자·문자열, 그 밖은 EI5 |
  | InitializeStruct·AppendName·AppendEnumName | 엔진 enum 이름은 EI2(enum schema), struct·Name은 EI2f |

- **SR-D5 호출.** CallNative는 `FunctionCall`(FR1)로 창의 값을 FieldValue로 옮겨 인자에 넣고 부른 뒤 결과를 창에 쓴다. 대상 해석·Busy 규칙은 FunctionCall 그대로이고, PendingDestroy 대상의 비 const 호출 건너뛰기(SparksBinding B12)는 host가 한다.

- **SR-D6 값 대응.** 이 표에 없는 형식은 EI2f까지 묶기에서 거부한다.

  | 엔진 값 | VM |
  |---|---|
  | Bool·정수·Enum | Scalar 1 slot |
  | Float32·Float64 | Scalar 1 slot(f64 비트) |
  | WeakObjectReference·ObjectReference(읽기) | Ref 1 slot(SR-D2) |
  | Utf8String | Buf 1 slot(VM 문자열 버퍼) |
  | 엔진 struct·배열·Map·Set·Name·Soft | EI2f |

- **SR-D7 Sparks 필드의 VM 쓰기.** Sparks 필드(같은 모듈)의 `SETF`는 VM이 instance 저장소를 직접 쓴다. VmSession은 SETF가 **값을 바꾼** 때만 host hook(`OnFieldWritten(handle, class, field)`)을 부른다(같은 값은 부르지 않는다 — CN-D15). host는 그 객체의 변경 표지를 올리고(`ObjectRegistry::MarkExternalWrite` — 새 API, asset-set 재준비·undo 기대 표지가 변경을 알게) Notify 필드면 통지한다. 통지는 host가 VM 진입(RunHook·Call·Emit)마다 연 `NotifyGroup`이 나올 때 모아서 낸다(구독자가 VM에 다시 들어오는 재진입을 막는다).

- **SR-D8 Sparks 클래스 TypeSchema 합성.** 링크된 모듈의 클래스마다(기반 먼저):
  - id = CLAS TypeId, 이름 = 표시 이름(도구 이름은 비운다 — 엔진 타입과 겹치지 않게 Sparks 클래스는 패키지 경로 키가 정체성이다), base = 엔진 기반 타입 또는 Sparks 기반 클래스의 TypeId.
  - 기반에서 앞부분으로 그대로 싣는 것: 필드 표와 함수표(이벤트 필드면 `RuntimeEventOps`도 짝으로), subobject 표·소유 구조 칸·`ops.subobjects`(Prefab 10.2), interface 구현 표(IF1b — 같은 native라 offset이 같다), `editorOnlyFieldIds`, 상속 flag(WorldOnly·Transient·Deprecated·EditorOnly — Abstract는 아니다), `withinType`.
  - 싣지 않는 것: 함수 표(클래스 함수는 자기 것만 — FD10, 기반 함수를 다시 실으면 AlreadyExists).
  - 이 클래스가 선언한 스크립트 필드(FieldId·이름·값 형식·flag)를 뒤에 더한다. 객체 필드는 WeakObjectReference다(XF-D5).
  - RuntimeTypeOps: 크기·정렬·생성·소멸·trace·nativeType = 가장 가까운 C++ 기반의 것, nativeBaseType = 그 native, `completeFieldLayout`·`generatedFieldCodecs`는 기반의 것, 스크립트 필드는 객체 밖 함수표(SR-D9), `externalInstance`(SR-D10).
  - FR3(스크립트 재정의)는 다른 native(대리 클래스)가 필요하므로 그때 이 결정을 다시 본다.

- **SR-D9 스크립트 필드 함수표.** 필드 형식 T마다 `detail::MakeExternalFieldOps<T, Target>()`에 host 저장소 연산을 채운다.
  - load: 게시·staged는 handle → instance → 필드 slot → 상자. raw(레코드)는 초기값 캡처(SR-D10) → 상자(캡처가 없는 `NeedsInit` 클래스면 Unsupported → `ExternalDefaults`).
  - prepareStore: 상자 → slot 값 준비(문자열은 VM 버퍼를 미리 만든다).
  - commitStore: 준비한 slot 값과 지금 값을 교환한다(옛 버퍼는 prepared로).
  - discardStore: prepared에 남은 버퍼를 놓는다.
  - VmSession에 host용 instance 필드 접근 API를 더한다(지금 `FieldSlots`는 private).

- **SR-D10 instance 수명.**
  - 초기값 캡처(등록 때 — 처리 표시 밖): host는 클래스마다 `VmSession::CaptureInitialValues(module, classIndex)`로 엔진 객체 없는 임시 instance(this는 null handle — `CreateInstance`는 살아 있는 handle을 요구하므로 별도 API)에서 기반 먼저 `$init`을 돌려 slot 값(Scalar·Ref·Buf — Buf는 참조를 쥔다)을 캡처한다. `$init`이 host를 부르면(엔진 읽기·native 호출 — null this) 캡처가 실패하고 그 클래스는 `NeedsInit`이다.
  - 캡처의 전제: SL은 변경 가능한 전역 변수가 없다(01-Requirements 제외 항목) — 모듈 상태로 instance마다 다른 값을 만들 수 없다. 남는 비결정(난수 등 라이브러리 상태)은 캡처를 두 번 돌려 slot이 다르면 `NeedsInit`으로 잡는다(클래스 기본값의 NonDeterministic 검사와 같은 방식).
  - attach(처리 표시 아래): `VmSession::CreateInstance(handle, module, classIndex, init: false)`로 저장소를 만들고 캡처로 채운다(Buf는 참조를 더해 공유한다 — VM 값 버퍼는 COW라 쓰는 쪽이 먼저 복제한다, SparksVm LC5b2. 개정 11). `NeedsInit` 클래스는 0 값으로 채운다(레코드는 `ExternalDefaults`). 코드는 실행하지 않는다. 그래서 attach 결과 = raw load(레코드) — XF-D11이 구조로 성립한다.
  - `$init`(`NeedsInit` 클래스): 새 spawn에서만, 처리 표시 밖의 정해진 단계에서 host가 `VmSession::RunInit(instance)`로 부른다(EI3 OnConstruct 앞 — EI2는 host API `ScriptHost::Initialize(handle)`). 로드한 객체는 부르지 않는다(값은 decode가 채운다 — 부작용 포함, SL 수명 규칙의 "생성"은 새 spawn이다).
  - release: `VmSession::Detach(instance)`.

- **SR-D11 스레드.** host와 session은 Registry 소유 스레드(게임 스레드)에서만 쓴다.

- **SR-D12 후속.** Sparks struct·enum 런타임 등록, 컨테이너 값 대응(EI2f), native override(FR3).

- **SR-D13 레코드 대조.** host는 revision마다 첫 객체 생성 뒤 한 번 `FindChangedFields`로 객체 밖 필드를 레코드와 대조하고, 다르면 원인 로그(필드 경로)와 함께 계약 위반으로 멈춘다(ExternalFieldStorage XF-D11). SR-D10으로 둘이 같은 표에서 나오므로 이 대조는 표 해석 오류를 잡는다. 레코드 없는 클래스(`ExternalDefaults`)는 대조하지 않는다.

- **SR-D14 쿠커.** 쿠커가 스크립트 클래스 인스턴스를 쿠킹하려면 host 등록이 먼저다(등록하지 않으면 레코드 없음으로 전부 저장).

## 4. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| EI2a 형식 8 | CLAS 클래스 TypeId, 필드 FieldId·attribute, 컴파일러가 manifest로 ID를 채움, 읽기·쓰기·덤프 | 컴파일러 시험(manifest로 CLAS ID·attribute 왕복), corpus golden 갱신 |
| EI2b 모듈·session | 모듈 뼈대, `ScriptHost`(VmHost) — handle 변환·IsAlive·GetContext, 모듈 로드·링크·session 소유(누가 만들고 닫는지 — Registry보다 먼저), 시험 fixture(시험에서 SparksCompiler로 소스 컴파일, SparksTestHost 재사용, 엔진 fixture는 ReflectionTestFixtures + 생성 binding schema) | handle 왕복·죽은 handle·session 수명 시험 |
| EI2c1 참조 ID | 형식 8 REFS의 선언 ID·주인 TypeId, 컴파일러가 binding schema `id`로 채움, VM 묶기 요청(`VmBindRequest`)에 실음, 덤프 | 컴파일러 시험(엔진 함수·필드·타입·이벤트 참조의 ID), corpus golden 갱신 |
| EI2c2 엔진 묶기·호출 | Bind(NativeFunction·Field·Type — ID로), CallNative, GetField·SetField, IsA, AppendEnumName, 미지원 함수의 진단 | Sparks 모듈이 엔진 fixture 함수 호출·필드 읽기·쓰기·`as?` |
| EI2d1 VM host API | VmSession `CaptureInitialValues`·`ReleaseInitialValues`·`AttachInstance`(캡처로 채움, `$init` 없음)·`RunInit`·`FieldLocation`·`InstanceStorage`, `VmHost::OnFieldWritten`(SETF가 값을 바꾼 때만) — 9절 | 캡처(상수·문자열·기반 필드 읽기)·NeedsInit(host 호출·비결정)·캡처로 만든 instance·RunInit·필드 접근·hook(바뀐 값만, `$init` 제외) 시험 |
| EI2d2a 형식 9 | CLAS 기반 TypeId(엔진 기반·Sparks 기반), 컴파일러가 schema·manifest ID로 채움, 읽기·쓰기·덤프·verifier | 컴파일러 시험(엔진·Sparks 기반 ID), corpus golden 갱신 |
| EI2d2b 클래스 등록 | `ObjectRegistry::MarkExternalWrite`, `ScriptRuntime::RegisterClasses`·`UnregisterClasses`(TypeSchema·함수표 합성 — SR-D8·SR-D9), attach·release·`Initialize`, SETF 통지(bitset·`FlushFieldWrites` — SR-D7) — 10절 | 등록·생성(캡처 초기값)·Initialize(NeedsInit)·엔진 경로 읽기·쓰기·VM 쓰기 통지·소멸·거부 사유 시험 |
| EI2d3 레코드 대조 | SR-D13(ObjectSerialization 의존), 그래프 저장·읽기 왕복 | 레코드 대조·그래프 왕복 시험 |
| EI2e 정리 | 연동 목록 SE 항목 상태, 문서 | — |
| EI2f 값 확장 | 엔진 struct·배열·Name·Soft 값 대응, 계산 속성(getter·setter FunctionId — 형식 8 REFS 칸), Result 반환 함수, 스크립트 필드의 enum·struct·컨테이너 형식, component 생성 필드(default subobject), interface 대상 객체 필드(엔진 참조 검사의 interface 대상), 엔진 쪽 변경의 VM Changed 연결(스크립트 객체 Registry 통지 → VM Changed 대기열 — EI3와 함께) | 형식별 왕복 시험 |
| EI2g 런타임 노출 표지 | 생성 schema가 `ScriptCallable` 함수·노출 필드 표지를 런타임 schema에 싣고(FunctionFlags·FieldFlags), host가 노출하지 않은 선언의 묶기를 거부 | 노출하지 않은 함수·필드 ID를 가리키는 모듈 거부 시험 |

## 5. 구현(EI2a)

- **형식 8(SparksVm):** `BytecodeFormatVersion` 8, `BytecodeStableId`(high·low), `BytecodeClass::id`, CLAS 필드의 `id`·`attributes`(`BytecodeFieldEdit`·`Save`·`Net`·`Let`), 파일 읽기·쓰기(클래스 +16 byte, 필드 +20 byte), 덤프(attribute 낱말, 0이 아닌 ` id <32자리 hex>`).
- **컴파일러:** `Compilation::symbolIds_`(심볼별 안정 ID) — `CheckPackageIds`가 manifest 항목과 이은 선언(Direct·Renamed·Carried의 type·field·subobject)의 `id`를 푼다. CLAS 인코더가 클래스·필드 ID와 attribute(`HasAttribute`·`SymbolFlags::Let`)를 쓴다.
- **시험:** `SparksStableIds_BytecodeCarriesClassIds`(manifest로 TypeId·FieldId·attribute, 파일 왕복, manifest 없으면 0), `SparksStableIds_BytecodeIdsAttributesAndRejections`(high가 0이 아닌 ID 분할, `@formerly`로 이은 필드의 옛 항목 ID, `@edit`·`@net`·`let`·subobject attribute, 발급 대기만 0, verifier의 ID 중복·모르는 bit 거부). corpus golden 4개는 `@edit`·`@net` 필드 줄에 attribute 낱말이 붙었다.
- **리뷰 반영:** `BytecodeFieldSubobject`(컴파일러가 manifest kind `subobject`로 판정 — host가 subobject 표를 만들 때 쓴다), verifier가 같은 모듈 안 0이 아닌 ID 중복(클래스·필드 사이 포함)과 모르는 attribute bit를 거부한다.

## 6. 구현(EI2b)

- **모듈:** `Engine/Source/Runtime/ScriptRuntime`(공개 의존 Core·ObjectRuntime·SparksVm, Unity on, 진입점 `ScriptRuntimeModule.cpp`). EngineTests 시험 목록과 시험 묶음 가시성(`TestGroupModules` — SparksCompiler·SparksTestHost·ReflectionTestFixtures·ObjectSerialization, 시험만)에 넣었다.
- **`ObjectRegistry::HandleDomain`:** handle의 registry 칸 값(VM Ref 값에서 handle을 되살린다).
- **`ScriptHost`(VmHost):** `ToVm`(다른 Registry WrongContext, null 0)·`FromVm`, `IsAlive`(AcquireType 성공 — 파괴 요청·회수는 거짓), `SetContext`·`GetContext`. Bind는 EI2c 전까지 사유("not available yet")와 함께 Unsupported, 호출은 ContractViolation, 로드는 0·NotRequest.
- **`ScriptRuntime`:** host·링크한 모듈·VmSession을 가진다(session이 마지막 멤버라 먼저 소멸 — Registry보다 먼저 닫는다). `AddModule`은 링크 → 새 모듈의 import만 새 모듈과 앞선 모듈 안에서 풀기(앞선 모듈은 바꾸지 않아 실패한 새 모듈을 가리키는 import가 남지 않는다) → session에 더하기.
- **시험:** `ScriptRuntimeHostTests.cpp` — handle 왕복·null·생존·파괴 요청·다른 Registry·문맥, 시험에서 컴파일한 모듈의 함수 실행과 같은 경로 모듈 재추가 거부, runtime을 Registry보다 먼저 닫음.

## 7. 구현(EI2c1)

- **형식 8 REFS(SparksVm):** `BytecodeRef::id`·`owner`(엔진 선언 ID·주인 TypeId), 파일 읽기·쓰기(항목 +32 byte), 덤프(` id`·` owner`), `VmBindRequest::id`·`owner`(링크가 참조에서 옮긴다).
- **컴파일러:** `BytecodeEncoder::EngineIds` — 엔진 타입 심볼은 schema 타입 `id`, 필드·함수·이벤트 심볼은 그 `id`와 주인 타입 `id`. 심볼 참조(`SymbolRef`)와 타입 참조(`TypeRef`)가 싣는다. 안정 ID 글자 해석은 공유 헤더 `StableIdText.h`(`detail::ParseStableIdHex` — manifest·schema 공통).
- **시험:** `SparksStableIds_BytecodeCarriesClassIds`에 엔진 필드·이벤트 참조의 ID·주인과 Sparks 함수 참조의 0을 더했다. corpus golden 6개는 엔진 참조 줄에 ID가 붙었다.
- **남은 것:** 계산 속성 필드의 getter·setter FunctionId는 EI2c2(선언 ID 자리는 schema 필드 `id`가 비어 0이다).

## 8. 구현(EI2c2)

- **묶기(`ScriptHost::Bind`):** 엔진 함수는 `TypeRegistry::FindFunction(주인 TypeId, FunctionId)`(자기·기반·구현 interface), 필드는 주인 클래스 lease의 `FieldIndex(FieldId)`, 타입은 클래스(`Acquire`)·enum·interface(`AcquireValueType`) 레코드로 찾는다. ID가 0이면 이름으로 대신 찾지 않고 거부한다(함수 InvalidArgument, 필드·타입 Unsupported — 계산 속성은 EI2f). 서술자는 런타임 schema에서 같은 문법으로 만들어 글자로 대조한다(함수 `x`(static은 없음)·매개변수·`>`·결과 또는 `void`, 필드 `>글자`). 필드 묶음은 ID만 기억하고 쓸 때마다 실제 타입에서 찾는다(파생·객체 밖 필드). 함수 묶음은 묶을 때 찾은 함수 schema·연산표를 그 타입의 lease와 함께 쥐고, 호출은 lease 사본으로 `FunctionCall`을 만든다(엔진 C++ 타입은 reload하지 않고, lease는 runtime이 TypeRegistry보다 먼저 소멸하는 종료 순서와 맞다 — 리뷰 반영: 호출마다 FindFunction의 잠금·사슬 탐색을 하지 않는다). 엔진 struct 타입·Result 반환 함수·대응 없는 값 형식은 사유와 함께 Unsupported(EI2f)다.
- **값 대응(SR-D6 확정):** Bool·정수는 Scalar 원시 값(부호·0 확장), 실수는 f64 비트(Float32는 float로 반올림한 double), 엔진 enum은 **Hidden을 뺀 선언 순 case 번호**(SparksBinding B4 — binding schema `cases`와 같은 순, 엔진 값 ↔ 번호는 host가 enum schema로 바꾼다, Hidden·선언 밖 값을 읽으면 계약 위반), 객체 참조(ObjectReference·WeakObjectReference)는 Sparks에서 늘 `T?`라 서술자 `?<x>`(Ref 1 slot — SR-D2), 문자열은 Buf(읽기는 새 VM 문자열, 쓰기는 FieldValue로 복사 — VM 버퍼를 보관하지 않는다). 창의 죽은 Ref(회수·파괴 요청)는 인자·필드 값에서 null로 읽는다(VM 계약 — 생존은 쓸 때 판정, 리뷰 반영). non-null을 요구하는 대상만 엔진이 거부한다.
- **필드:** `GetField`·`SetField`는 필드 ID 한 단계 경로의 `PathRead`·`PathWrite`다(실제 타입에서 다시 찾음, 쓰기 검사·Busy·변경 통지·객체 밖 필드가 경로 규칙 그대로). World 파괴 지연 대상(`SetPendingDestroyQuery`)의 쓰기는 효과 없이 건너뛴다. 값 거부(setter·값 검증의 InvalidArgument — 정상 실행 중에 생긴다)는 원인 경고 로그 뒤 값을 두고 실행을 이어 간다(SparksBinding B33과 같다 — UE식). 대상·형식·접근 오류는 계약 위반이다.
- **호출:** `CallNative`는 `FunctionCall` — 창의 값을 bank별로 앞에서부터 FieldValue로 옮겨 `SetArgument`, `Invoke`, `ReadResult`를 결과 창 0번에 쓴다. World 파괴 지연 대상의 비 Const 함수는 부르지 않고 결과 자리에 0 값(수 0, enum 첫 case, 객체 null, 빈 문자열)을 둔다(SparksBinding B12). 엔진 오류는 할당 실패면 `call.Fail(OutOfMemory)`, 그 밖은 원인 오류 로그(카테고리 `ScriptHost` — 멤버 이름·연산·오류 코드, VM fault는 위치만 안다) 뒤 `ContractViolation`이다.
- **IsA·AppendEnumName:** IsA는 대상 lease의 `IsA`(클래스 기반 사슬) 또는 `Implements`(interface), AppendEnumName은 case 번호의 실효 도구 이름(도구 이름이 없으면 C++ 이름 — binding schema `cases`와 같다).
- **형식 8 규칙(EI2c1 리뷰):** `BytecodeRefCarriesStableId`(NativeFunction·Field·StructField·Type·Event)만 ID를 싣고(컴파일러는 그 종류에서만 채운다) 타입 참조의 주인은 0이다 — verifier가 그 밖의 ID를 거부한다. 컴파일러 `EngineIds`는 종류를 먼저 보고 주인 TypeId를 주인 타입 심볼의 schema에서 읽는다.
- **알려진 한계(EI2g):** 런타임 schema에는 `ScriptCallable`·노출 필드 표지가 없어 host는 리플렉션된 함수·필드면 ID로 묶는다. 노출은 binding schema 생성(메타 컴파일러)이 보장하므로 schema로 컴파일한 모듈은 노출 선언만 가리키지만, 손으로 만든 bytecode는 노출하지 않은 선언을 가리킬 수 있다. EI2g가 표지를 런타임 schema에 싣고 host가 거부한다.
- **시험:** `ScriptHostBindingTests.cpp` — 리플렉션 fixture `CallTarget`(FunctionFixture.h)의 등록 ID로 binding schema를 만들어 컴파일한 모듈이 인스턴스·static·const 함수(int32·string·enum·객체 인자), int32·string 필드 읽기·쓰기, `as?`(엔진 파생 클래스), enum 이름 보간, World 파괴 지연 대상 건너뛰기(읽기·Const·static만)를 실행하고 Registry 파괴 요청 대상은 죽은 handle이다. 상태를 바꾸는 엔진 호출은 메서드에서만 되므로(최상위 함수는 조회만) `class Driver : CallTarget` instance를 엔진 객체에 붙여 부른다. 묶기 거부: 매개변수·필드 서술자 불일치, 없는 FunctionId, Result 반환 함수, ID 없는 요청. `ScriptHostValueTests.cpp` — 모듈 등록 fixture(`Node`·`IntegerWidthFields`·`EnumFields`·`ScoreKeeper`)로 정수 폭별 최솟값·최댓값(부호·0 확장, int64 최댓값을 넘는 u64), Float32 반올림, Hidden을 뺀 enum case 번호의 양방향·이름(`8BitData`)과 Hidden 값 읽기의 계약 위반, interface 함수 호출(주인 interface TypeId)과 interface `as?` 거짓, 죽은 Ref 인자·필드 값의 null, 실패한 모듈 추가의 묶음 되돌림. 시험 공용 도구는 `ScriptRuntimeTestSupport.h`(컴파일·함수·클래스 찾기, 등록 ID로 schema 글자 펼치기).
- **남은 시험(후속):** OutOfMemory 경로(NFail allocator — EI2d의 instance 할당과 함께), C++ ReadOnly 필드 SETF(schema 어긋남 — 해당 fixture가 생길 때).

## 9. 설계(EI2d1 — VM host API)

- **`VmInitialValues`(SparksVm `VmSession.h`):** 한 클래스의 초기값 캡처다 — 모듈·클래스 번호와 instance와 같은 배치의 저장소(기반 사슬 전체, 기반 구역 먼저 — `RegionStart`), Buf는 참조를 쥔다. session이 만든 버퍼라 `ReleaseInitialValues`로 놓는다(session보다 먼저, 그 캡처를 쓰는 revision이 retire될 때도 — TypeRevision·EI6 순서).
- **`CaptureInitialValues(module, classIndex, out)` → `Captured`·`NeedsInit`:** 엔진 객체 없이(this = 0) 기반 먼저 각 클래스의 `$init`을 캡처 저장소에서 돌린다. 임시 저장소(Staging)에 모드를 둔다 — `SingleClass`(reload 기본값 계산 — 그 클래스 구역, 위치는 필드 offset 그대로)와 `Chain`(캡처 — 기반 사슬 전체, 위치는 `RegionStart` + offset). `Chain`에서는 사슬의 클래스(모듈 경계를 넘는 Sparks 기반 포함 — 기반 모듈이 session에 있어야 `RegionStart`·`BaseOf`가 푼다)의 GETF·SETF가 캡처 저장소를 쓰므로 파생 `$init`이 기반 필드를 읽어도 된다.
- **캡처 중 금지(리뷰 반영 — 캡처는 등록 때 한 번 돌고 결과를 모든 instance가 쓰므로, instance마다 실행돼야 의미가 맞는 것은 막는다):** (1) 엔진 host 호출 — GETF·SETF의 host 경로, `GETCTX`, `CALLN`, `CALLV`의 native 대상, `EMIT`, `Soft.Load`(StartLoad); (2) session 상태를 바꾸거나 비결정인 언어 함수 — `Random.*`(session 난수 상태 전진), `Log.*`(등록 때 한 번만 남는다), 대기(`Delay`·`NextTick`·`NextFixedTick`·`All`·`Race`·`LoadRequest.IsDone`). 언어 함수 금지는 링크가 묶음에 "캡처 가능" 표지를 둔다(대기 표 전체와 Random·Log — `VmLibrary::Capturable`). 막힌 호출은 ContractViolation fault라 `NeedsInit`이다. 조회(`IsAlive`·`AppendEnumName`·`AppendName`·`IsA`·`ResolveVirtual`·`InitializeStruct`)와 검증 리터럴 `NEWLIT`(Tag·Asset 등 — 필드 초기값의 상수식이고 MakeLiteral은 부작용 없는 결정적 생성이다)은 허용한다. RPC는 VM이 실행하지 않는다(ContractViolation). 시각은 host 언어 함수(`Time.*` — 묶음 없음)라 이미 막힌다.
- **캡처 판정:** fault·막힌 호출이면 `NeedsInit`. 두 번 캡처해 값(Scalar·Ref 비트, Buf는 `VmValuesEqual`)이 다르면 `NeedsInit`(비결정). 캡처 Buf의 논리 크기 합(`VmLogicalBytes`)이 instance 메모리 예산(`instanceMemory`)을 넘으면 `NeedsInit`(생성은 예산을 보지 않으므로 넘는 캡처로 만든 instance는 모든 Buf SETF가 BudgetExceeded가 된다). 할당 실패는 OutOfMemory다. 실행 중·닫힌 session·모르는 모듈·범위 밖 클래스는 InvalidArgument.
- **`AttachInstance(handle, module, classIndex, const VmInitialValues* initial)`:** `$init` 없이 저장소를 만든다(이름을 `CreateInstance`(`$init` 실행)와 나눈다 — 리뷰 반영). initial이 있으면(그 클래스의 캡처여야 한다 — 아니면 InvalidArgument) 그 값으로 채우고 Buf는 참조를 더해 공유한다. 공유가 안전한 근거: VM 값 버퍼는 값 의미이고 쓰는 명령은 모두 COW다(SparksVm 2절 — 컨테이너 쓰기 명령·`SETSF`는 공유된 버퍼를 먼저 복제, 문자열은 바꾸는 명령이 없고 `CONCAT`·`LOADSTR`가 새 버퍼를 만든다). null이면 0·null이다(`NeedsInit` 클래스). 쓰기 bit·Changed는 없다.
- **`RunInit(instance)`:** 기반 먼저 사슬의 `$init`을 돌린다(`CreateInstance`의 초기화와 같은 규칙 — 쓰기 bit·Changed·OnFieldWritten 없음, 명령 수 합산). fault면 결과에 담고 instance는 남긴다(host가 정한다). 없는·떨어진 instance는 InvalidArgument.
- **`FieldLocation(module, classIndex, field, out)`:** 클래스의 CLAS 필드(절대 번호 `classFields` — 그 클래스 범위 안)의 bank·slot 수·instance 저장소 위치(`RegionStart` + 필드 offset). `InstanceStorage(instance)`는 붙은 instance의 Scalar·Ref·Buf 저장소 span이다(host가 객체 밖 필드 load·store에 쓴다 — Buf 교체는 host가 `Execution().Retain`·`Release`로 맞춘다, XF3 prepare·commit·discard와 맞물린다). host의 저장소 쓰기는 쓰기 bit·Changed·OnFieldWritten을 내지 않는다(엔진 쪽 통지는 Registry 경로가 한다).
- **`VmHost::OnFieldWritten(handle, module, classIndex, field)`:** 같은 모듈 Sparks 클래스 필드의 SETF가 값을 **바꾼** 때만 부른다(Scalar·Ref는 비트, Buf는 `VmValuesEqual` — Changed와 같은 비교, CN-D15). 순서: 예산 검사 → `NoteWrite`(Changed 시작 값) → 쓰기 전 값 비교 → 저장 → `MarkWritten` → (바뀌었으면) `OnFieldWritten`. 저장 전에 실패한 SETF(BudgetExceeded 등)는 부르지 않는다. `$init`(생성·RunInit)·캡처·reload 기본값 계산에서는 부르지 않는다. field는 실행 중 모듈의 CLAS 필드 절대 번호다(이전 revision 코드면 그 모듈의 번호 — host는 FieldId로 바꾼다). host는 VM을 다시 부르지 않고 할당하지 않는다 — EI2d2 host는 attach 때 instance별 필드 bitset을 미리 할당해 표지만 켜고, VM 진입점이 끝난 뒤 표지를 훑어 변경 표지·Registry 통지를 한다(재진입·할당 없음이 구조로 성립). 기본 구현은 아무것도 하지 않는다. 링크가 `LocalField`에 필드 번호를 기록한다.
- **SL 필드 초기값과의 관계:** SL은 필드 초기값을 상수식(리터럴·검증 리터럴·enum·const·산술·struct·컬렉션 리터럴·`Math.Radians`·`Degrees`)과 component 생성으로 제한한다(SL 03.11 S0510, 04절). 그래서 컴파일러가 만든 `$init`은 결정적이고 엔진을 부르지 않으며, 위 금지·두 번 캡처는 손으로 만든·손상된 bytecode에 대한 방어다. 정상 코드에서 `NeedsInit`이 되는 것은 component 생성(`NEWC` — 아직 VM이 실행하지 않아 fault)뿐이다. component 생성 초기값은 default subobject(Prefab PF1)로 엔진이 만들고 host가 attach 때 그 slot을 채우는 방식으로 EI2d2에서 정한다(캡처는 그 slot을 비워 둔다).
- **후속(기록):** reload 기본값 계산(`SingleClass`)에서 파생 `$init`이 기반 필드를 읽으면 실제 instance의 기반 값을 읽어 기본값 레코드가 live 상태에 의존한다(기존 동작) — `Chain` 모드로 옮기는 것은 SparksReload 5절 개정과 함께 한다.
- **시험:** 캡처(상수·문자열·배열, 기반 사슬 값), NeedsInit 사유(fault, 금지 host 호출(native), Random·Log, 예산 초과 — 금지 사유는 컴파일한 모듈의 `$init` 번호를 같은 모양의 최상위 함수로 바꿔 손으로 만든 bytecode를 모사한다), COW 격리(캡처한 배열·문자열 필드를 instance A에서 바꿔도 B와 캡처가 그대로), 다른 클래스 캡처로 AttachInstance → InvalidArgument, null 캡처 생성 뒤 RunInit(한 번·fault 결과), OnFieldWritten(바뀐 SETF에만 한 번, 같은 값·`$init`·RunInit·캡처에서는 없음), host InstanceStorage 쓰기는 hook·Changed 없음, reload 기본값 계산 회귀(기존 시험).

## 10. 설계(EI2d2 — 클래스 등록)

- **형식 9(EI2d2a):** CLAS 클래스에 `baseId`(16 byte — 엔진 기반은 binding schema 타입 `id`, Sparks 기반은 그 클래스의 manifest TypeId, 기반이 없거나 발급 대기면 0), CLAS 필드에 `targetId`(16 byte — 객체 필드 `T?`의 대상 TypeId: 엔진 타입은 schema `id`, Sparks 클래스는 manifest TypeId, 객체 필드가 아니면 0)를 더한다(리뷰 반영 — 대상 0(Object)으로 등록하면 엔진 경로(로드·prefab override·Inspector·asset-set)가 아무 타입의 객체를 넣어 VM의 형식 믿음이 깨진다). host는 엔진 기반·대상을 이름으로 찾지 않는다(binding schema 이름은 `ScriptName`으로 도구 이름과 다를 수 있다 — SR-D4와 같은 이유). verifier: 기반이 없는 클래스의 `baseId`는 0. 덤프는 ` base <hex>`·` target <hex>`.
- **`ScriptRuntime::RegisterClasses(linked, reason)`:** 링크된 모듈의 클래스를 기반 먼저 등록한다(같은 모듈 기반은 앞선 클래스, 다른 모듈 Sparks 기반은 이 runtime이 먼저 등록한 것이어야 한다 — 아니면 NotFound). 모두 성공하거나 이 호출에서 등록한 것을 되돌린다. 클래스마다:
  - 거부(사유와 함께): CLAS TypeId·baseId가 0(발급 대기 — InvalidArgument), 엔진 기반이 클래스가 아님·없음(NotFound·TypeMismatch), 객체 필드의 대상이 0이거나 등록되지 않음(NotFound), 지원하지 않는 필드 형식(EI2f — Unsupported), component 생성 필드(`BytecodeFieldSubobject` — default subobject 연동은 EI2f, Unsupported). 그래서 component 생성 필드를 가진 흔한 클래스는 EI2f까지 등록되지 않는다 — EI3 착수 조건에 EI2f의 component 몫을 넣는다.
  - TypeSchema: id = CLAS TypeId, version 1, 이름 = 클래스 표시 이름, toolName = 결정적 한정 이름(리뷰 반영 — ClassRef 텍스트·asset 명령·편집기 클래스 선택이 쓴다: `<패키지>_<모듈 경로>_<클래스>`를 `IsTypeToolName` 규칙으로 정규화, 엔진 타입·다른 클래스와 겹치면 등록이 AlreadyExists — 사유로 드러낸다), baseType = baseId, flags = 기반 flag에서 Abstract를 뺀 것, withinType·editorOnlyFieldIds·subobjects·interfaces는 기반 그대로, 함수 표는 비운다(FD10). fields = 기반 필드 표 + 이 클래스 필드.
  - 필드 형식(CLAS 필드의 bank·slot과 타입 표기로 정한다 — EI2c2 값 대응 SR-D6): `bool`·`int8`–`int64`·`int`(Int64)·`uint8`–`uint64`·`float32`·`float64`·`float`(Float64)·`string`(Utf8String)·객체 `T?`(WeakObjectReference, 대상 = `targetId` — XF-D5). 유지 자원 필드(`BytecodeFieldHeld`)는 엔진 필드로 싣지 않는다(VM 전용 — 저장·경로 대상이 아니다, EI4).
  - FieldFlags(리뷰 반영): 모든 스크립트 필드 Notify(SL `X.Changed`와 엔진 통지 일치 — 통지 번호가 클래스 필드 수만큼 는다), `@edit`·`@save`가 없는 필드는 Transient(`var`·`let` 모두 — 상수 초기값이라 저장할 것이 없다), `@save`는 SaveGame, `let`은 ReadOnly. `@edit`의 편집 노출은 CU1, `@net`은 네트워크 단계가 flag를 정한다.
  - RuntimeTypeOps(리뷰 반영 — 기반 `Ops()` 복사에서 바꾸는 것): `nativeType`·`nativeBaseType` = 기반의 `nativeType`(등록은 `nativeBaseType == 기반 nativeType`을 요구한다 — 같은 C++ 객체), `functions` = 비움(schema 함수 표와 같은 수), `fields` = 기반 함수표 + 객체 밖 함수표(SR-D9), `externalInstance` = {이 클래스 기록, attach, release}. 그대로 두는 것: 크기·정렬·생성·소멸·trace·`referenceLayout`·`completeFieldLayout`·`generatedFieldCodecs`·`editHooks`·`events`·`subobjects`(schema에 같은 수·순서로 싣는다). 상속 필드의 쓰기 연산은 등록이 새 레코드로 다시 묶는다. 기록·함수표·필드 표는 runtime이 등록 동안 쥔다(TypeRegistry는 `external` 포인터를 보관한다).
  - 초기값: 등록 때 `CaptureInitialValues`(Captured면 기록에 둔다, NeedsInit이면 null — SR-D10).
  - 필드 번호 표: 클래스 기록은 (모듈, CLAS 필드 절대 번호) → 엔진 필드 색인(FieldId로 찾은 instance 타입 레코드의 위치 — held 필드는 없음)을 만든다. 다른 모듈 Sparks 기반 필드와 Keep 실행의 옛 revision 번호도 FieldId로 같은 색인에 닿는다(리뷰 반영).
- **`UnregisterClasses()`:** 파생 먼저 해제하고 캡처를 놓는다(종료 순서 (2) — SR-D2). 객체가 남아 있으면 TypeRegistry가 Busy를 돌려주고 그대로 둔다. `~ScriptRuntime`는 등록이 남아 있으면 Fatal이다(종료 순서 위반).
- **attach·release·Initialize:** attach(handle, object)는 `AttachInstance(ToVm(handle), linked, classIndex, 캡처)` — 생성 중 객체는 Registry로 아직 살아 있지 않으므로 `AttachInstance`는 생존 검사를 하지 않는다(host가 정체성을 보증한다 — EI2d1 정정. 헤더에 "엔진 instance hook 전용, 다른 호출자는 `CreateInstance`" 계약을 적는다, 같은 handle 중복 거부는 유지). release는 더러운 목록에서 그 instance를 빼고 `Detach(Find(handle))`. `ScriptRuntime::Initialize(handle)`는 NeedsInit 클래스의 새 spawn에서 `RunInit`(SR-D10 — EI3가 OnConstruct 앞에서 부른다), Captured 클래스는 할 일 없음.
- **객체 밖 함수표(SR-D9):** 지원 형식 T마다 `MakeExternalFieldOps<T, Kind>()`에 host 연산을 채운다(context = 필드 기록 — runtime·클래스·CLAS 필드 번호·저장소 위치·형식). load: 게시·staged는 `Find(ToVm(handle))`의 저장소 → 상자, raw는 캡처 → 상자(캡처가 없으면 Unsupported — 엔진이 ExternalDefaults로 남긴다, XF-D10). prepareStore: 상자 → VM 값(문자열은 새 VM 문자열, 객체는 ToVm — 다른 Registry면 WrongContext)과 instance·위치를 prepared에 둔다. commitStore: 저장소 값과 교환(실패·할당 없음). discardStore: prepared에 남은 VM 문자열을 놓는다. 엔진 쪽 쓰기는 OnFieldWritten을 부르지 않는다(Registry 경로가 통지·변경 표지를 맡는다).
- **SETF 통지(SR-D7):** `ScriptHost::OnFieldWritten`은 필드 번호 표로 엔진 필드 색인을 찾아 instance별 bitset(attach 때 할당 — 할당 실패면 attach 실패)의 bit만 켜고 더러운 instance를 표시한다(할당·재진입 없음). `ScriptRuntime::FlushFieldWrites()`는 VM 실행 밖에서만 부른다(구독자가 VM을 다시 부를 수 있다 — 주석에 적는다). 통지 묶음을 열고 더러운 instance마다 `MarkExternalWrite`와 켜진 필드의 `NotifyIfTarget`을 내고 bit를 지운다. 그 사이 파괴 요청·회수된 객체(release가 목록에서 뺀다, 파괴 요청은 Destroyed)는 원인 로그 없이 건너뛴다(정상 경로). VM 진입(Call·RunHook·Emit)을 감싸는 EI3 host가 진입이 끝날 때마다 부른다(EI2d2는 공개 API와 시험).
- **`ObjectRegistry::MarkExternalWrite(access, handle)`:** 그 객체의 변경 표지(`MutationStamp`)를 올린다 — 객체 밖 저장소의 VM 직접 쓰기를 asset-set 재준비·undo 기대 표지가 알게 한다(SR-D7, 엔진 경로 쓰기는 Borrow가 이미 올린다 — 주석에 적는다). 오류는 `MutationStamp`와 같다(Alive가 아니면 CheckLive 규칙).
- **구현 중 정한 것(EI2d2b):** (1) C++ 기반이 추상(생성 함수 없음)이면 Unsupported로 거부한다(대리 클래스는 FR3). (2) 기반이 Sparks 클래스면 그 레코드의 객체 밖 필드 함수표에는 등록이 채운 dispatcher 칸이 있으므로 상속 함수표는 fieldId·external만 다시 싣는다. (3) EI2c2 정정 — 타입 참조: ID 없는 Type 참조는 엔진 의미가 없는 타입(언어 타입 `Array<int>` 같은 컨테이너 원소 표기, 발급 대기 Sparks 클래스)이라 묶음만 만든다(IsA·AppendEnumName 거짓 — 전에는 거부해서 배열을 쓰는 모듈이 링크되지 않았다). 컴파일러는 Sparks 클래스 타입 참조에 그 클래스의 TypeId를 싣고(`as?`가 등록된 런타임 타입으로 판정된다), host는 ID가 있으면 등록된 엔진·Sparks 타입이거나 runtime이 더한 모듈의 CLAS 클래스(`ScriptHost::AddScriptClasses` — 링크 전에 더하고 실패하면 되돌린다)여야 묶는다. (4) 시험 도구 `FailWith`(준비 실패의 진단·링크·등록 사유를 실패 기록으로). (5) 리뷰 반영 — 객체 필드의 대상이 자기 자신이거나 이 runtime의 Sparks 클래스면 등록 전이어도 받는다(자기 참조·같은 모듈 뒤 클래스·상호 참조 — weak 대상은 등록을 요구하지 않는다), 엔진 타입만 Registry로 확인한다. interface 대상 객체 필드는 Unsupported로 거부한다(엔진 참조 쓰기·로드가 기대 타입을 클래스 native 키로만 대조해 엔진 경로가 쓸 수 없다 — 반쪽 동작 대신 EI2f에서 엔진 쪽 interface 대상 검사와 함께). 엔진 경로 문자열 쓰기도 instance 메모리 예산을 지킨다(`VmSession::InstanceBufferFits` — 넘으면 CapacityExceeded·경고 로그). prepared에 handle을 두고 commit에서 instance 번호를 단언한다. 통지 자리가 넘치면 원인 오류 로그(가정 위반 — 조용히 버리지 않는다). (6) 상속한 Sparks 필드의 raw load는 기반 클래스의 캡처를 읽는다 — SL 필드 초기값은 그 필드를 선언한 클래스의 `$init`만 쓰고(파생은 기반 필드의 초기값을 다시 정하지 못한다 — 03.11 필드 선언), 기반 구역은 기반 `$init`만 채우므로 파생 캡처의 기반 구역과 같다(XF-D11 유지).
- **순서 제약:** EI2d2b부터 스크립트 객체를 저장할 수 있지만 레코드 대조(SR-D13)는 EI2d3이다 — d3 전에는 저장 왕복을 쓰는 사용처(EI3)를 열지 않는다(캡처를 attach와 raw load가 함께 쓰므로 XF-D11은 구조로 성립하고 대조는 안전망이다).
- **시험:** 등록(스키마 필드·flag·기반 필드 상속, 함수·Event 필드·subobject·interface 구현 표가 있는 엔진 기반, Abstract 기반 아래 비 Abstract), 거부 사유(ID 0, 지원하지 않는 형식, component 생성, 다른 모듈 Sparks 기반 미등록 NotFound, 중간 실패의 되돌림), 생성(캡처 초기값 — 엔진 경로 읽기), NeedsInit 클래스 Initialize, 엔진 경로 쓰기 → VM 읽기와 그 통지, 다른 타입 객체를 엔진 경로로 넣으면 거부, VM SETF → FlushFieldWrites의 통지·변경 표지(다른 모듈 Sparks 기반 필드, SETF 뒤 Flush 전 회수), 문자열·객체 필드 왕복, Transient·SaveGame·ReadOnly 대응, 소멸 release(instance 없음), `UnregisterClasses`의 Busy와 회수 뒤 성공.

## 11. 설계(EI2d3 — 레코드 대조·그래프 왕복)

- **레코드 대조(SR-D13 — 리뷰 반영: 등록 탐침):** `RegisterClasses`가 등록을 마친 뒤 캡처한 클래스마다 override 없는 탐침 객체 하나를 만들어 `FindChangedFields`(ObjectSerialization — ScriptRuntime이 비공개로 의존한다)로 그 사슬의 스크립트 필드(FieldId)가 클래스 기본값 레코드와 같은지 보고, 탐침을 바로 파괴·회수한다(release가 instance를 뗀다). 다르면 필드마다 원인 오류 로그를 남기고 이 호출의 등록을 되돌려 InvalidArgument로 실패한다(캡처 저장소와 instance 저장소 해석의 어긋남 — host 불변식 위반이라 데이터 손상 코드가 아니다). 엔진 필드의 차이는 보지 않는다(엔진 생성자·subobject가 정하고 레코드도 같은 결과다). NeedsInit(레코드 없음)은 대조하지 않는다. 탐침을 만들 수 없는 클래스(Within·WorldOnly 등)는 원인 경고 뒤 건너뛴다. 생성 경로에 붙이지 않는 이유: 새 spawn은 생성 트랜잭션 안에서 spawn 매개변수·prefab override가 스크립트 필드를 바꿀 수 있어 정상 객체가 오탐된다.
- **Initialize 계약:** NeedsInit 클래스의 새 spawn에서만 `RunInit`을 부른다(EI3 — OnConstruct 앞). 로드한 객체에는 부르지 않는다(attach 뒤 decode가 값을 채운다). 캡처한 클래스는 할 일이 없다.
- **그래프 왕복:** 스크립트 객체의 그래프 저장·로드는 SE-O3 경로 그대로다(객체 밖 필드 codec이 상자를 거쳐 VM 저장소를 읽고, 로드는 attach(캡처 값) 뒤 staged decode가 저장된 필드만 prepare·commit으로 덮는다). 차이 저장(`GraphBaseline::Editor`)은 레코드(같은 캡처의 raw load)와 같은 값을 빼므로 생략된 필드는 로드 때 캡처 값 = 레코드 값으로 돌아온다. Transient 스크립트 필드(`@edit`·`@save` 없음)는 저장되지 않는다. 레코드 없는 클래스(NeedsInit — ExternalDefaults)는 전부 저장한다. 시험은 같은 Registry 안에서 저장·로드한다(아래 한계).
- **알려진 한계(EI3·EI6 과제):** 스크립트 타입의 instance hook·객체 밖 함수표의 context는 그 타입을 등록한 runtime(Registry 하나)다. TypeRegistry를 여러 Registry(편집기 World·Tryout World)가 공유하면 다른 Registry의 객체 생성이 이 runtime의 attach를 불러 ToVm이 WrongContext로 실패하고, 같은 TypeId를 두 runtime이 등록할 수도 없다(AlreadyExists). EI3·EI6은 클래스 등록을 TypeRegistry 단위(공유)로 두고 다음을 함께 바꾼다: attach·release·객체 밖 함수표가 객체 handle의 Registry(`HandleDomain`)로 runtime을 찾는 dispatch, 캡처(`VmInitialValues` — Buf가 그것을 만든 session의 버퍼라 다른 session이 공유하면 경계가 깨진다)를 runtime별로 두거나 session과 무관한 값 표현으로 바꾸기, raw load(클래스 기본값 레코드)가 쓸 캡처의 출처, 모든 runtime의 객체가 사라진 뒤에만 공유 등록 해제.
- **시험:** 클래스 기본값 분류(Present·WithoutRecord(ExternalDefaults) — NeedsInit은 `$init`을 금지 경로 함수로 바꾼 손 bytecode 모사), 등록 탐침 대조 통과(탐침 회수 — 붙은 instance 0), override한 객체의 Initialize 정상, 스크립트 필드 차이의 FindChangedFields, 그래프 저장·로드 왕복(정수·문자열, Transient는 캡처 값), 차이 저장 크기, NeedsInit 객체의 Initialize와 전부 저장 왕복.

## 12. 설계(EI2f — 값 확장)

- **하위 단계(의존 순):**

  | 단계 | 내용 |
  |---|---|
  | EI2f1 Result 반환 | `ReturnsResult` 엔진 함수(`R<T>`)의 묶기·호출, 엔진 ErrorCode ↔ Sparks `Error` case 대응, VM host용 Result 버퍼 생성 API |
  | ~~EI2f2 Name·Tag~~ | EI5로 옮김(아래 "EI2f2 이동") |
  | EI2f3 Soft | VM `Soft<T>`(AssetId 두 Scalar slot) ↔ 엔진 SoftObjectReference(AssetId + objectPath) — objectPath가 있으면 손실이라 읽기 거부 |
  | EI2f4 수학 미러 | 엔진 수학 struct(Vector2/3/4·Quaternion·Rotator·Transform·LinearColor·Matrix — CoreTypeBindings 미러) ↔ VM 수학 글자(`v2`·`v3`·`v4`·`q`·`r`·`t`·`c`·`m` — Scalar 묶음) |
  | EI2f5 엔진 struct | `st`·StructField 묶기(배치 `structSlots`·`offset`), InitializeStruct, host struct 버퍼 API, 멤버 단위 경로 읽기·쓰기, struct 매개변수·반환(FunctionCall 반사 칸 접근) |
  | EI2f6 컨테이너 | `A<…>`·`M<…>`·`S<…>` ↔ 엔진 Array·Map·Set(경로 Count·Index·Key 연산), 원소 접근 API |
  | EI2f7 계산 속성 | 형식 10 REFS 둘째 ID(setter) — getter·setter FunctionId 묶기·호출, setter 실패 경고·값 유지(B33) |
  | EI2f8 스크립트 필드 형식 | Sparks 클래스 필드의 enum(엔진 enum·Sparks enum 등록 — SR-D12)·struct·컨테이너·Name·Soft 형식 |
  | EI2f9 component 필드 | `NEWC`·subobject attribute 필드 — default subobject(Prefab PF1)로 엔진이 만들고 attach가 slot을 채운다 |
  | EI2f10 interface 대상 | 엔진 참조 쓰기·로드의 interface 기대 타입 검사(`Implements`) — 그 뒤 interface 대상 스크립트 필드를 받는다 |
  | EI2f11 엔진 변경 → VM Changed | 스크립트 객체의 Registry 통지를 VM Changed 대기열로(엔진 경로 쓰기도 `on X.Changed`) — EI3와 함께 |

- **빠진 형식의 자리(리뷰 반영):** `Class<T>`(ClassReference — VM은 이름 번호 Scalar)는 EI5(f2와 함께), 엔진 `Optional<T>` 필드·매개변수는 f5(aggregate 경로), `Text`(Loc)는 EI5. 순서는 표 그대로다(계획 순서 — EI3는 EI2 전체 뒤에 시작하므로 f9를 앞당길 이유가 없다).

- **EI2f1 Result 반환:**
  - 묶기: `ReturnsResult` 함수의 서술자는 `…>R<T>`(T는 결과 값 형식의 글자, `Result<void>`는 `R<void>` — 컴파일러 AppendDescriptor와 같다). T는 지금 대응하는 Scalar·문자열 형식이다. 객체 결과(`Result<T?>`)는 SparksBinding RMC2601·S0401로 노출되지 않으므로 묶기에서 거부한다.
  - 결과 배치(SparksBytecode 2절 — VM `TRY`·`ENDEXEC`와 같다): T가 Scalar이거나 void면 Scalar Result(결과 창 Scalar 0번 = 코드, 1번부터 값 — 실패면 0), T가 Buf면 Buf Result 버퍼(VM `OK`·`ERR`와 같은 배치). 코드 규칙(0 성공, 실패는 `Error` case + 1)은 VM의 `VmErrorResultCode`·`VmScriptError` 하나를 host와 `ERR`가 같이 쓴다. host용 VM API `VmExecution::NewResult(code, valueBank, values)` — 값 slot의 Buf 참조는 늘 넘겨받는다(실패해도 놓는다), 예산은 보지 않는다(NewString과 같다).
  - 함수 실패 셋(리뷰 반영): (a) OutOfMemory는 VM 실행 실패(host 경로와 같이 `call.Fail`), (b) WrongThread·WrongContext·ShuttingDown은 계약 위반 Fault(원인 로그), (c) 나머지는 Sparks `Error` case. (c)의 표(case 순서는 SL 03.08 — 끝에 범용 `Failed`를 더했다):

    | `Error` case | 엔진 ErrorCode |
    |---|---|
    | NotFound | NotFound |
    | InvalidArgument | InvalidArgument·Overflow·TypeMismatch·AlreadyExists·AlreadyRegistered·CycleDetected |
    | Unsupported | Unsupported·UnsupportedCapability |
    | Busy | Busy·NotReady |
    | Failed | StaleHandle·Destroyed·ScopeClosed·Cancelled·CapacityExceeded·DependencyFailed·IoError·CorruptData·AuthenticationFailed, 표에 없는 코드(원인 경고 — 새 ErrorCode는 표에 더한다) |

    LoadFailed·SpawnFailed·NotAuthority·AlreadyTraveling·ModuleUnloading은 해당 엔진 기능(EI4·EI3·네트워크)이 자기 실패를 그 case로 낼 때 대응을 더한다. 호출 장치 실패(대상 해석 — Destroyed 등)는 지금처럼 Fault다.
  - 파괴 지연 대상의 건너뛴 Result 함수는 실패(`Error.Failed`)다(리뷰 반영 — 성공으로 알리면 스크립트가 성공 경로를 탄다, SparksBinding B12 문구에 더했다).
  - 시험: Result<int32>·Result<bool>·Result<float32>·Result<enum> 성공, 실패 case 대응(표의 행), Result<void> 성공·실패, Result<string>(Buf Result), 문맥 오류 Fault, 서술자 `R<void>`·`R<s>` 대조, 파괴 지연 실패, `try`·`match`로 case를 꺼내는 스크립트.
- **EI2f1 구현:** `VmScriptError`·`VmErrorResultCode`(SparksVm `Vm.h` — VM `ERR`와 host 공용), `VmExecution::NewResult`, `ScriptHost` — `R<T>` 서술자, Result 분기(`StopsExecution` 분류 → `Fault`, 표 `ErrorCases` → `Error` case, `WriteOutcome` Scalar·Buf Result), `KnowsErrorCode`(표 완전성), `ScalarOf`(WriteResult에서 분리). 시험 fixture `ResultTarget`(ReflectionTestFixtures `ResultFixture.h` — ClassDefaults 지문 golden에 줄 추가), `ScriptResultTests.cpp`(표의 모든 행·문맥 오류 Fault·float32·enum·void·string·파괴 지연 Failed·표 완전성), SparksVm `SparksVmContainer_HostResultBuffers`(성공·실패 배치, 잘못된 입력에서 넘긴 참조 놓음). 남은 것: Scalar Result의 여러 slot 값(f4 수학 미러에서 `WriteOutcome`이 값 slot 수를 받는다), 할당 실패 주입 시험(VM 버퍼 할당은 NFail 주입이 닿지 않는다 — 실행 단위 할당 실패 시험 체계와 함께), `try`·`match` 전파 golden.
- **EI2f2 이동(개정 20):** Name·Tag·Class는 EI2에서 묶을 것이 없다 — 엔진 `Name`·`ClassReference` 필드는 Sparks에 노출할 수 없고(SparksBinding B4 표 — 이름 대응 타입 없음, `Class<T>` 노출은 Spawn과 함께), 태그 사전(SE-G2)이 없으며, `Class<T>`를 소비하는 엔진 함수(Spawn)는 EI3다. 그래서 VM 이름 번호 ↔ 엔진 Name 토큰 표·`AppendName`·`Class<T>` 대응은 EI5(리터럴·사전 묶기 — `Tag`·`Row`·`InputAction`)와 함께 한다. 그때까지 `n` 글자 필드·매개변수는 지금처럼 묶기에서 거부한다(Unsupported, 원인 문구).
- **EI2f3 Soft:**
  - 값 대응: 엔진 SoftObjectReference는 최상위에서 `Soft<T>?`다(SparksBinding B4 — 빈 값이 있다). VM 배치는 Scalar 3 slot `[있음, AssetLo, AssetHi]`(컴파일러 IrBuilder — `Soft<T>`는 AssetLo·AssetHi, `?`가 있음 표지를 앞에 붙인다), 서술자 `?<zs2>`다. AssetLo는 `Guid::low`, AssetHi는 `Guid::high`다 — 컴파일러는 에셋 id를 slot에 넣지 않으므로(`Asset(...)`은 host 리터럴, `Assets.Find`는 host 처리) 이 뜻은 host 약속이다. 정의는 한 곳(`ScriptHost::AssetSlots`·`AssetOfSlots`, VmHost `StartLoad` 주석)이고 필드·인자·반환(f3), `StartLoad`(EI4), `Asset` 리터럴·`Assets.Find`(EI5)가 모두 이 한 쌍을 쓴다.
  - 엔진 → VM(필드 읽기·함수 반환): null(에셋 0·빈 경로)은 `[0, 0, 0]`, 에셋만 있으면 `[1, low, high]`. 객체 경로(objectPath — 에셋 안 하위 객체)가 있으면 Sparks `Soft<T>`로 나타낼 수 없어(에셋 단위 참조 — SL SD19) 읽기를 거부한다: 계약 위반 Fault와 원인 오류 로그(경로 — 이어서 멤버 이름 로그, 조용히 경로를 버리지 않는다). 경로 있는 값의 노출은 Sparks에 하위 객체 참조 표기가 생길 때 함께 정한다.
  - VM → 엔진(필드 쓰기·함수 인자): `[0, 0, 0]`이면 null, `[1, lo, hi]`면 에셋 `Guid{high, low}`·빈 경로(경로가 있던 필드도 스크립트가 쓰면 에셋만 남는다). VM의 없음은 모든 slot이 0이고(묶음 같음은 비트 비교 — SparksVm 6절, 없음은 "표지 0과 0 slot") Sparks `Soft` 값은 `Asset(...)`·`Assets.Find`만 만들어 늘 에셋이 있으므로, 그 밖(있음 0·1 밖, 0이 아닌 slot을 단 없음, 에셋 0인 있음)은 계약 위반이다. host 값 변환의 계약 위반은 멤버 이름 원인 로그를 남긴다(인자·필드·결과 모두 — 조용한 Fault 없음).
  - 에셋 종류(T) 검사는 하지 않는다: 엔진 SoftObjectReference의 대상 TypeId는 하위 객체 클래스이고 에셋 id만으로는 종류를 알 수 없다(로드 전) — 로드 결과의 타입 검사는 EI4 `Soft.Load`가 한다.
  - `Result<Soft<T>?>`는 SparksBinding B14(RMC2601)로 노출되지 않으므로 묶기에서 거부한다(객체 참조 결과와 같다 — nullable 결과).
  - host 일반화: 값 형식별 Scalar slot 수(`SlotsOf` — Soft 3, 그 밖 1)를 묶기(필드 `slots`)·인자 읽기·결과 쓰기·0 값 쓰기가 같이 쓴다. Scalar Result의 값 slot도 이 수를 따른다 — f3에는 여러 slot Result가 없으므로(`Result<Soft>` 거부) 그 경로는 f4 수학 미러 시험이 처음 덮는다.
  - 컨테이너 원소(f6 컨테이너 단계 — f5 aggregate는 엔진 struct·Optional이다): `Array<Soft<T>>` 원소는 `?`가 없는 `zs2`(2 slot)다. 엔진 원소가 null이거나 경로가 있으면 읽기를 거부한다(계약 위반 — 원소 null은 Sparks `Soft<T>`에 없다).
  - 시험 fixture `SoftTarget`(ReflectionTestFixtures `SoftFixture.h`): 필드 `asset`(SoftObjectRef<>)·`calls`, 함수 `Same()`(필드의 에셋만 담은 값 반환, const 아님)·`Exact()`(경로까지 담은 값 — 경로 있는 반환 거부)·`Holds(value)`(인자가 필드와 같은 에셋이고 경로가 없는지)·`Lookup()`(`Result<SoftObjectRef<>>` — 묶기 거부용). 시험(`ScriptSoftTests.cpp` — high·low가 다른 Guid): VM slot 직접 단언(필드 읽기·함수 반환 `[1, low, high]`, null `[0, 0, 0]`, slot을 준 인자 — 뒤바뀐 순서는 거짓), 다른 객체 값 복사 쓰기, slot에서 쓰기(`Guid{high, low}`)·null 쓰기, 만들 수 없는 값 셋(`[1,0,0]`·`[2,…]`·`[0,7,9]`)의 필드 쓰기·인자 Fault와 필드 불변, 경로 있는 값 읽기 Fault(필드·최상위 함수·엔진 함수 반환)와 스크립트 쓰기의 경로 비움, 원인·멤버 로그 단언(`ManualScriptLogs` 캡처 — 경로, slot 값, 멤버 이름), instance 격리(같은 instance 세 번째 fault — SparksRuntime 2.6절) 때문에 Fault 경우는 새 Probe 객체에서, 파괴 지연 대상 함수의 0 값(세 slot 0), 묶기 거부(필드 서술자 `?<zs3>` InvalidArgument, `Result<Soft>` Unsupported).
- **EI2f3 구현:** `ScriptHost` — `LetterOf`(`?<zs2>`)·`SlotsOf`·`IsNullableKind`(Result 거부 문구), `FromScalars`(VM slot → FieldValue, 검사 뒤 쓰기, slot 값·enum case 원인 로그)·`ScalarsOf`(FieldValue → slot, 경로·enum 원인 로그), `AssetSlots`·`AssetOfSlots`(lo·hi 약속 한 곳), `Reported`·`StopOf`(멤버 이름 로그 — 인자·필드·결과·건너뛴 호출 0 값), `WriteOutcome`·`WriteResult` 여러 slot. VmHost `StartLoad` 주석에 lo·hi 뜻. 시험 fixture `SoftTarget`(ClassDefaults 지문 golden에 줄 추가), `ScriptSoftTests.cpp`, 시험 지원 `ScriptHostLogCapture`·`ManualScriptLogs`.
- **EI2f4 수학 미러:**
  - 대응(SparksBinding B4 표의 수학 미러 — CoreTypeBindings Binds 미러 TypeId ↔ VM 글자, VM slot은 모두 f64 Scalar):

    | 엔진 타입(미러) | 글자 | VM slot 순서(엔진 멤버 경로) |
    |---|---|---|
    | Vec2·Vec2d | `v2` | x, y |
    | Vec3·Vec3d | `v3` | x, y, z |
    | Vec4·Vec4d | `v4` | x, y, z, w |
    | Quat·Quatd | `q` | x, y, z, w |
    | Rotator<float>·Rotator<double> | `r` | pitch, yaw, roll |
    | LinearColor | `c` | r, g, b, a |
    | Transform·Transform3f·Transform3d | `t` | translation.x·y·z, rotation.x·y·z·w, scale.x·y·z(VM Location 3·Rotation 4·Scale 3 — SparksBytecode 2절, VmLibraryMath) |

    같은 글자의 float·double 미러(Vec3·Vec3d 등)는 TypeId로 가른다. 표 밖의 미러(Color 8비트·IntVec·Box·FrameRate·커브)와 사용자 struct는 f5에서 엔진 struct로 묶인다(host는 노출 표지를 모른다 — 표 밖 미러의 노출 금지는 메타 컴파일러 SparksBinding B4가 막는다), 미러를 담은 Optional·컨테이너는 f5e·f6이다. `mat4`는 엔진 미러가 없어 대응이 없다. 정규화되지 않은 quat도 그대로 받는다(미러에 검증 hook이 없다 — UE와 같다).
  - 유한성·정밀도(리뷰 반영 — SparksVm V8: host 경계의 Scalar 실수는 유한): VM 성분은 f64다. 엔진 → VM은 정확한 확장이고 NaN·무한 성분이 하나라도 있으면 계약 위반(원인 로그 — 멤버·성분), VM → 엔진은 가장 가까운 float로 반올림하고 float 범위를 넘어 무한이 되면 계약 위반(원인 로그)이다. f1의 단일 값 `float32`·`float64` 경로(필드·인자·반환)도 같은 규칙으로 맞춘다.
  - host 구조: 미러 표는 새 파일(`ScriptMath` — TypeId는 `TypeIdOf<T>()`, CoreTypeBindings 생성 헤더가 필요해 ScriptRuntime이 CoreTypeBindings에 private 의존)에 두고, 표 항목마다 글자·slot 수·잎 멤버 이름 경로와 C++ 형식별 변환(함수 frame의 `SetArgumentValue<T>`·`ResultValue<T>`)을 함께 둔다. 잎 멤버의 FieldId는 struct 스키마에서 이름으로 찾아 host가 미러마다 한 번 캐시한다(Transform은 두 단계 — `translation` 멤버 타입의 `x`). `SlotsOf`·`LetterOf`·`BankOf`는 ValueType(종류와 TypeId)을 받는다.
  - 필드 읽기(GETF): 잎마다 경로 읽기(필드 → 잎, Transform은 세 단계). 소유 스레드 안이라 잎 사이에 값이 바뀌지 않는다. getter 필드는 경로 읽기 규칙대로 getter 값이다 — 한계: getter가 잎 수만큼 불린다(값을 한 번 읽어 잎을 꺼내는 상자 읽기는 getter를 거치는 분리 API가 생길 때 — 계산 getter 비용).
  - 필드 쓰기(SETF): 쓰면 늘 모든 잎을 쓴다(일부만 쓰면 getter 필드의 메모리가 섞인다). 필드 연산표(`FieldOps(index)`)로 나눈다:
    - 객체 밖 필드(`external`): 잎마다 host 왕복·부분 확정이 생기므로 거부한다(계약 위반 — 수학 스크립트 필드는 f8이 VM 저장소에 직접 쓴다).
    - setter 필드: 변경 표지를 읽고 필드를 상자로 분리(`PathDetach`, ReadOnly 허용 — setter가 검증한다) → 상자 위에서 모든 잎 쓰기 → `PathCommitThroughSetter`(표지 대조) — setter는 한 번 불리고 중간 값을 보지 않는다(클래스 기본값 되돌리기와 같은 방식). 같은 값 판정은 setter의 규칙이다(CN-D15·CN-D25 — f1 단일 값 setter 쓰기와 같다). setter 거부(InvalidArgument)는 B33 경고·값 유지.
    - getter 필드: 같은 값 판정 없이 쓴다(CN-D25 — getter 값이 같아도 메모리가 다를 수 있다). 그래서 같은 값 쓰기도 통지한다(한계 — getter 밖에서 메모리를 비교할 수단이 생기면 줄인다).
    - 일반 필드: 잎 값이 모두 지금 값과 같으면 아무것도 하지 않는다(통지 없음). 같음은 VM 값을 엔진 정밀도로 반올림한 뒤의 비트 비교다(엔진 CN-D15 비트 같음과 같다 — −0과 +0은 달라 쓰고 알린다, VM `EQN.F`의 ±0 같음과 다르다, 엔진 NaN은 늘 다르다).
    - setter 없는 필드(getter·일반)의 쓰기는 상자 하나에 모든 잎을 쓴 뒤 자리와 맞바꾼다(구현 중 정정 — 잎마다 객체에 경로 쓰기를 하면 getter 필드는 잎마다 getter 값으로 다시 분리돼 메모리가 어긋난다): 변경 표지 → `PathDetach` → 상자 위 잎 쓰기(ReadOnly는 여기서 거부) → `PathPrepareAttach` → owner Borrow 아래 `BeginBatchPublish`·`Publish`·`End` → `NotifyIfTarget`(통지 한 번 — 대입 묶음과 같은 순서). 전부 또는 없음이다.
  - 함수 인자·반환: frame 칸이 aggregate라 `SetArgument`·`ReadResult`가 받지 않으므로 C++ 형식별 변환으로 `SetArgumentValue<T>`·`ResultValue<T>`를 쓴다. `Result<T>`(T 수학)는 Scalar Result(코드 + slot 묶음 — f3의 여러 slot 일반화를 처음 쓴다): frame 결과 칸은 T이고 실패 코드는 따로 있으므로 `FunctionError()`를 먼저 보고, 실패면 값 칸을 읽지 않고 0 slot이다. `ResultValue<T>`·`SetArgumentValue<T>`의 형식 불일치(미러 표와 스키마가 어긋남)는 0 값으로 대신하지 않고 계약 위반·원인 로그다.
  - 파괴 지연·0 값: 모든 slot 0(B12 "0 값" — quat도 성분 0).
  - 시험 fixture `MathTarget`(ReflectionTestFixtures — 미러 14종 Notify 필드, setter 필드(`ROCKS_SETTER` — Apply가 호출 수를 센다), getter만 있는 필드(`ROCKS_GETTER`), ReadOnly 미러 필드, float32 필드, 미러 매개변수·반환 함수와 `Result<Transform>` 함수, 표 밖 미러(IntVec3)·미러 Optional 필드): 미러마다 읽기 slot 직접 단언(비대칭 값 — 성분 순서, Transform·Transform3f·Transform3d 따로), 쓰기 왕복, float 반올림과 경계(`FLT_MAX` 반 ulp 안·밖), 엔진 NaN·무한 성분 읽기·반환 Fault와 로그, float32 단일 값 범위 밖 쓰기 Fault, 같은 값 쓰기의 통지 없음, −0을 +0 위에 쓰기의 통지 한 번, 구독자가 받는 통지 수(일반 필드 1 — 잎 수가 아니다), setter 필드 한 번 호출·통지 한 번(setter 거부 B33은 생성 setter가 수학 미러에 거부를 낼 수단 — 검증 hook — 이 없어 시험하지 않는다, 처리는 단일 값 쓰기와 같은 분기), 미러 필드의 NaN·무한 성분 읽기 Fault, getter 필드 읽기(getter 값)와 모든 잎 쓰기, ReadOnly 거부, 함수 인자·반환·`Result<Transform>` 성공·실패(0 slot), 파괴 지연 0 값(quat 네 성분 0), 묶기 거부(표 밖 미러·Optional·서술자 불일치).
- **EI2f4 구현:** `ScriptMath`(미러 표 14종·잎 이름·C++ 형식별 `Codec`·`ValuesFromSlots`·`SlotsFromValues`), `ScriptHostMath.cpp`(`MathLeafIds` 캐시 — 묶을 때 확인, `ReadMathField`, `WriteMathField`), `ScriptHost` — `LetterOf`·`BankOf`·`SlotsOf`가 ValueType, `CallNative` 수학 인자·반환·Result, `WriteZero`·`WriteOutcome` 수학 slot, f1 실수 경로 유한성·float32 범위. ScriptRuntime은 CoreTypeBindings에 private 의존(시험 묶음 visibility도). 시험 fixture `MathTarget`(ClassDefaults 지문 golden에 줄), `ScriptMathTests.cpp`. CoreValueTypes.h의 낡은 Transform 주석(혼합 정밀도)도 고쳤다.
- **EI2f5 엔진 struct(하위 단계):**

  | 단계 | 내용 |
  |---|---|
  | EI2f5a VM struct 버퍼 host API | `VmExecution::NewStruct(scalars, refs, children)`(자식 참조는 늘 넘겨받는다), 읽기 helper `VmStructScalars`·`VmStructRefs`·`VmStructChildCount`·`VmStructChildAt`(구역 크기 노출 — host의 모양 대조용), `VmExecution::SetStructChild`(참조 1인 struct에만 — 실패해도 자식을 넘겨받는다), `VmHostCall::StructBuffer`(InitializeStruct의 새 버퍼 — Buf 멤버 기본값). SparksVm 6.5절·35행 "Buf 필드는 null" 정정·시험 |
  | EI2f5b host struct 배치 | 엔진 struct Type 묶기(`structSlots`), `StructField` 묶기(bank·slot 수·버퍼 전체 기준 절대 위치 — Ref는 Scalar 수부터, Buf는 Scalar 수 + Ref 수부터), `InitializeStruct`(schema 기본값 — struct 타입마다 한 번 기본 생성 값에서 멤버를 읽어 Scalar·Ref slot 그림과 Buf 자식(불변 COW라 Retain으로 공유)을 캐시하고 NEWS마다 복사) |
  | EI2f5c struct 필드 읽기·쓰기 | GETF: 엔진 필드의 멤버를 경로로 읽어 새 struct 버퍼(중첩 struct는 자식 버퍼, 수학 미러 멤버는 "필드 접두 + 미러 잎" 경로로 일반화), SETF: 상자 하나에 모든 멤버를 쓴 뒤 setter 한 번 또는 자리 교환(EI2f4 수학 쓰기를 aggregate 쓰기로 일반화 — 같은 값 판정은 일반 필드만). 강한 참조(ObjectRef)를 담은 struct 쓰기는 상자 분리가 NotCopyable이라 f5f까지 Unsupported(약한 참조는 상자에 복사된다) |
  | EI2f5d struct 매개변수·반환 | 엔진 API(FunctionReflection FD9 개정 6): `FunctionCall::StructArgument(index, lease)`·`StructResult(lease)` — 형식 무관 struct 칸 주소. host는 그 칸에서 `PathTarget::Value`로 멤버를 쓰고(`WriteStructMembers` — Prepare가 기본값으로 만들어 둔 칸, 상자·교환이 필요 없다) 결과는 그림으로 읽는다(`BuildImage`). 설계 리뷰가 권한 "기본 생성 상자 + SetArgumentFrom"보다 단순하다(칸이 이미 기본값이다). 수학 미러 인자를 이 길로 합칠지는 측정 뒤(지금은 C++ 형식 변환) |
  | EI2f5e Optional | 엔진 `Optional<T>` 필드·매개변수·반환과 struct 멤버의 Optional: 단일 값 내부(`FieldValue::present` — VM `?<…>` 있음 표지, struct 멤버는 Flag + 안쪽 slot), struct 내부(`PathIsOptionalSet`·`PathEmplaceOptional`·`PathResetOptional` — VM null struct 버퍼). 그때까지 struct 멤버의 Optional은 배치에서 뺀다(StructField 묶기 Unsupported) |
  | EI2f5f 참조 struct 쓰기 | 강한 참조 멤버가 있는 struct의 SETF·인자: ReflectionText 대입 묶음과 같은 방식(값 멤버는 멤버마다 `PathDetach`·`PathPrepareAttach`, 참조 멤버는 `PathPrepareReference`와 `BatchTargetCheck`·`BatchEdgeChange`, 묶음 게시 하나). 참조 struct 매개변수의 FunctionReflection 허용·frame rooting 확인 먼저 |

  - **배치 규칙(f5b — 멤버마다 bank·slot 수는 컴파일러 IrBuilder Layout과 같다, 링크가 대조한다):** 멤버를 struct 스키마 필드 순(기반 struct 필드가 스키마에 들어 있는지 구현 때 확인 — 없으면 `base` 사슬을 앞에서부터)으로 보며 bank별로 센 뒤 절대 위치를 준다: 단일 값·enum Scalar 1, Soft Scalar 3, 수학 미러 Scalar 성분 수, 객체 참조 Ref 1, 문자열·중첩 struct Buf 1(자식 버퍼). 대응이 없는 멤버(Name·컨테이너 — f6, Optional — f5e 등)는 배치에서 빼고 그 멤버의 `StructField` 묶기는 Unsupported다(스크립트는 binding schema의 멤버만 이름으로 부른다 — 배치는 host가 실행 중에 정하므로 멤버를 더해도 형식이 바뀌지 않는다).
  - **숨은 멤버의 의미(리뷰 반영 — 경로마다 다르다):** 배치에 없는 멤버는 필드 쓰기(f5c)에서 엔진의 옛 값을 유지하고(상자는 지금 값에서 분리), 인자(f5d)에서는 기본값이다. 스크립트가 새로 만든 struct를 필드에 써도 숨은 멤버는 옛 값으로 남는다 — UE Make struct(숨은 멤버 기본값)와 다른 한계다. 노출 범위가 넓어지면 숨은 멤버가 줄어든다.
  - **버퍼 모양 대조(리뷰 반영):** host가 VM struct 버퍼를 읽을 때(SETF 값·인자)는 null이 아니고(Optional 자리 밖) kind가 Struct이며 구역 크기(`VmStructScalars`·`VmStructRefs`·`VmStructChildCount`)가 그 타입의 `structSlots`와 같은지 먼저 본다 — 어긋나면 계약 위반·원인 로그(VM은 `FieldFits`로 스스로를 지키지만 host 읽기에는 이 대조가 없다).
  - **f5a 소유 규칙:** `NewStruct`는 예산을 보지 않는다(host 입력 — `NewString`과 같다). 자식 참조는 `NewStruct`·`SetStructChild` 모두 실패해도 넘겨받는다(`NewResult`와 같은 규칙 — 호출자가 다시 놓지 않는다). `SetStructChild`는 host가 방금 만든 버퍼(참조 1)에만 쓴다(VM이 넘긴 버퍼는 공유일 수 있어 읽기 전용 — COW). 중첩 자식을 만드는 도중 실패하면 만든 자식을 놓고(아직 부모에 넣지 않은 것) 부모는 만들지 않는다. host가 만든 struct 버퍼를 결과 창에 둘 때는 `PutBuffer`(소유 이전).
  - **한계(리뷰 참고):** getter struct 필드는 멤버마다 경로 읽기라 getter가 멤버 수만큼 불린다(EI2f4와 같은 한계). 컨테이너 안 struct(`Array<S>` — f6)도 원소 버퍼가 같은 구역 helper를 쓴다.
- **EI2f5a 구현:** SparksVm — `VmExecution::NewStruct`·`SetStructChild`(참조 1인 struct·자기 자신 거부, 실패해도 자식을 놓는다), VmBuffer.h 읽기 helper(전제 조건은 호출자 대조), `VmHostCall::StructBuffer`(NEWS가 InitializeStruct에 넘긴다). 시험 `SparksVmContainer_HostStructBuffers`. NEWS → InitializeStruct의 Buf 자식 경로는 f5b 시험이 실제 host로 덮는다. 남은 것: `NewStruct` 할당 실패의 자식 해제 시험(VM 버퍼 할당 실패 주입 체계와 함께).
- **EI2f5b 구현:** `ScriptHostStruct.cpp` — `StructLayoutIndex`(스키마 필드 순 배치 — 생성 스키마가 기반 struct 필드를 앞에 펼쳐 담으므로 `base` 사슬을 따로 걷지 않는다, 대응 없는 멤버는 뺀다, 0 slot struct는 Unsupported로 NEWS 계약과 맞춘다, Registry 컨테이너를 담은 struct는 값 경로 시작 위치가 될 수 없어 Unsupported — 리뷰 반영), `FindStructMember`, 값 그림(`BuildImage` — 멤버를 경로로 읽는다: Scalar·Soft·수학 미러 잎·Ref·문자열·중첩 struct 재귀, `MaterializeImage`·`MaterializeChild`, `TruncateImages`), `InitializeStruct`(struct 타입마다 한 번 기본 생성 값에서 그림을 만들어 캐시하고 NEWS마다 Scalar·Ref slot 복사와 Buf 자식 생성). Bind — 엔진 struct Type(`structSlots`), `StructField`(`>st` 중첩·대응 글자 대조, bank·slot·절대 위치). 시험 fixture `ScriptPoint`·`ScriptInner`·`StructTarget`(`ScriptStructFixture.h` — ClassDefaults 지문 golden에 줄), `ScriptStructTests.cpp`(기본값 수·float32·vec3·문자열·null 참조·중첩 struct 수·문자열, 이름 지정 생성, VM 안 멤버 쓰기와 보간, 묶기 거부 — Name 멤버 Unsupported·서술자 불일치), 시험 지원 `ExpandSchema`가 struct 필드 ID도 찾는다. 한계(리뷰 참고): 기본 그림의 Ref slot은 기본 생성 값의 handle을 캐시한다(지금 기본값은 null — 객체를 가리키는 기본값이 생기면 대상이 죽은 뒤 generation 대조로 null이 된다). 0 멤버 struct는 Type 참조 묶기 자체를 거부한다(매개변수 타입으로만 쓰는 모듈도 링크 거부 — 드문 경우). 남은 시험: 기본 그림 캐시 재사용 수, Soft·enum·강한 참조 멤버 기본값, Hidden enumerator 기본값의 NEWS Fault.
- **EI2f5c 구현:** 엔진 struct 필드는 Buf 1 slot `>st`(묶기에서 host 배치 번호를 `Binding::structLayout`에 둔다). GETF는 필드 아래 멤버를 경로로 읽어 그림을 만든 뒤 새 struct 버퍼로(`BuildImage`·`MaterializeImage` — 임시 그림은 `TruncateImages`), SETF는 VM 버퍼 모양을 대조하고(`StructShapeMatches` — 중첩 자식 재귀, 문자열 null은 빈 글자) 필드 쓰기 방식(`FieldWriteKind` — 객체 밖 필드 거부·setter·getter)을 본 뒤 `CommitAggregate`(EI2f4 수학 쓰기에서 뽑은 공용 상자 커밋 — 상자에 `WriteStructMembers`로 모든 멤버를 쓰고 setter 한 번 또는 자리 교환·통지 한 번). struct 쓰기는 같은 값 판정이 없다(경로 쓰기의 하위 경로 통지와 같다 — 비교 없이). VM이 만들 수 없는 멤버 값은 TypeMismatch로 계약 위반(B33 InvalidArgument와 가른다). 표 밖 미러(IntVec3 등)도 엔진 struct로 묶인다(노출 금지는 메타 컴파일러 B4). 시험 `ScriptStructTests.cpp`(필드 읽기 수·중첩 문자열·vec3 성분, 쓰기 — 모든 멤버·중첩 struct·숨은 멤버(weight) 유지·통지 한 번, 새로 만든 struct 쓰기). 멤버 변환 실패는 멤버 FieldId 원인 로그를 남긴다(리뷰 반영). 한계: struct 필드는 같은 값을 써도 통지한다(수학 미러는 같은 값이면 쓰지 않는다 — 매 프레임 같은 struct를 쓰는 스크립트는 통지가 매번 나간다), GETF마다 그림의 문자열 멤버 할당이 생기고 getter struct 필드는 멤버마다 getter가 불린다(성능 측정 대상). 표 밖 미러를 host가 struct로 묶는 것은 host 쪽 사실일 뿐 노출 규칙(B4 "노출할 수 없다")과 겹치지 않는다(FrameRate는 GeneratedType 경로로 private 멤버가 읽히고, 커브 미러는 배열 멤버가 배치에서 빠진다). 남은 것: 강한 참조 struct 쓰기(f5f — 지금은 상자 분리가 Unsupported), 시험 — 숨은 멤버(Name) 유지, 죽은 weak handle의 null, 강한 참조 struct 쓰기 Fault, setter·getter·ReadOnly struct 필드, 잘못된 모양 버퍼(스크립트로 만들 수 없다 — VM 단위 host 시험과 함께).
- **EI2f5d 구현:** 엔진 API `FunctionCall::StructArgument(index, lease)`·`StructResult(lease)`(FunctionReflection FD9 개정 6 — 칸 값 형식 Struct·TypeId·native 형식 대조). host: 엔진 struct 값 형식은 `st`·Buf 1(`LetterOf`·`BankOf`·`SlotsOf` — 묶기 때 매개변수·반환 struct의 배치를 확인), 인자는 모양 대조 뒤 칸에 `WriteStructMembers`(`SetStructArgument` — 숨은 멤버는 칸의 기본값), 반환은 결과 칸 그림 → 버퍼(`StructResultBuffer`), `Result<struct>`는 Buf Result(`WriteOutcome`이 만든 버퍼를 넘겨받는다), 건너뛴 호출의 0 값은 schema 기본값 struct(`DefaultImage` — InitializeStruct와 같은 캐시, null이면 멤버 읽기가 계약 위반이라). 시험(`ScriptStructTests.cpp` — StructTarget `Sum`·`Make`·`MakeChecked`): struct 인자 멤버·기본값 멤버, struct 반환의 수·문자열, Result<struct> 성공·실패 case, 파괴 지연의 기본값 struct. 인자의 값 거부(InvalidArgument)는 B33 경고가 아니라 Fault다(단일 값 `SetArgument`와 같다 — 필드 쓰기만 B33 경고·값 유지). 칸 경로의 allocator는 `FunctionCall`의 것(host `*allocator_` — 같다). 남은 시험(f5c·d 리뷰): 숨은 멤버(Name)의 인자 기본값·필드 옛 값 유지, 죽은 weak handle의 null, struct 인자의 만들 수 없는 멤버 값 Fault와 FieldId 로그, 모양 불일치(C++ host 시험), 강한 참조 struct 인자 쓰기 거부와 반환 읽기, setter·getter·ReadOnly struct 필드 — f5f(참조 struct)와 함께 fixture를 늘려 한 번에 더한다.
- **EI2f5e Optional 설계:**
  - 대응(SparksBinding B4 — `Optional<T>` → `T?`, 내부는 값 종류뿐): VM 서술자 `?<내부 글자>`. 내부가 Scalar(수·enum·수학 미러)면 Scalar `[있음, 내부 slot…]`(없음은 모든 slot 0 — 0이 아닌 slot을 단 없음·표지 0·1 밖은 Soft처럼 계약 위반), 내부가 Buf(문자열·엔진 struct)면 Buf 1(null이 없음 — 빈 문자열 `""`도 있음이라 null이 아닌 버퍼). 이는 VM의 `string` 값이 null이 아니라는 불변식에 기댄다(리뷰 반영 — SparksVm 2.2절에 적었다: `LOADSTR ""`·0 값 `LowerZero`·host `NewString("")` 모두 null이 아닌 버퍼, null은 `LOADNULL`(없음)뿐). host의 `string` 자리 null 관용(빈 글자로 읽음)은 방어로 남기되 `string?` 자리에서는 null이 없음이다. 불변식은 `$init` 뒤다(리뷰 반영 — NeedsInit 클래스의 attach는 필드를 0·null로 두고 `$init`이 채운다, 그 사이 스크립트는 돌지 않는다. host의 스크립트 `string` 필드 읽기는 그 상태를 빈 글자로 관용한다). 경로별 시험(첫째 NeedsInit attach 뒤 `$init` 전 필드, Sparks struct NEWS 직후, 빈 `Slice`·`Concat` 결과, 컨테이너 원소 0 값)은 남은 VM 시험 항목이다.
  - 단일 값 FieldValue 모양(리뷰 반영): kind는 Optional이 아니라 내부 종류이고 set 여부는 `present`다. 읽기는 `present` 거짓이면 모든 slot 0(Buf는 null), 참이면 `[1, 내부…]`(Buf는 버퍼). 쓰기는 VM 표지가 0이면 `present = false`(내부 값은 보지 않는다 — 단 0이 아닌 slot을 단 없음은 계약 위반). 내부 값의 거부 규칙(enum Hidden, 실수 NaN·무한·float 범위)은 내부 종류의 규칙 그대로다.
  - 필드(모든 내부): 단일 값 내부(수·enum·문자열)는 경로 읽기·쓰기의 `FieldValue::present`(리플렉션 B9e — 쓰기 false가 unset). 수학 미러·struct 내부는 aggregate: 읽기는 `PathIsOptionalSet` 뒤 set이면 멤버 경로(`opt.member` — EI2f4·f5c와 같은 경로), 쓰기는 `CommitAggregate`의 상자 안에서 없음이면 `PathResetOptional`, 있음이면 unset일 때만 `PathEmplaceOptional`(이미 set이면 Emplace가 기본값으로 덮으므로 하지 않는다) 뒤 모든 멤버(상자 하나 — setter 한 번 또는 자리 교환·통지 한 번). 그래서 set → set 쓰기는 숨은 멤버가 옛 값으로 남고 unset → set 쓰기는 숨은 멤버가 기본값이다(f5c와 같은 의미). Optional 수학 필드는 같은 값 판정 없이 쓰고, unset → unset 쓰기도 상자 교환·통지 한 번이다(aggregate 쓰기 — 비교 없이).
  - 매개변수·반환: 단일 값 내부만(`SetArgument`·`ReadResult`가 Optional 칸의 present를 받는다). 수학 미러·struct 내부의 Optional 매개변수·반환은 묶기 Unsupported(엔진 `StructArgument`가 Optional 칸을 받지 않는다 — 필요해지면 Optional 칸 API와 함께). `Result<T?>`는 B14(RMC2601)라 거부(nullable 결과). 건너뛴 호출의 0 값은 없음.
  - struct 멤버의 Optional은 f5e2로 나눈다(리뷰 반영 — f5c 변환 `FromScalars`·`ScalarsOf`의 Optional 분기와 `Optional<String>` 멤버의 null = 없음을 모양 대조·쓰기에 함께 넣어야 한다). 그때까지 배치에서 빠진다(StructField 묶기 Unsupported).
  - 시험 fixture `OptionalTarget`(Optional<int32>·Optional<float>·Optional<String>·Optional<Vec3>·Optional<ScriptInner> 필드, Optional<int32> 매개변수·반환 함수): 필드마다 unset·set 읽기 slot과 쓰기(unset·set·빈 문자열 있음), aggregate Optional 쓰기의 Emplace·Reset·숨은 멤버 의미·통지, 인자·반환 present, 표지 0·1 밖·0이 아닌 slot을 단 없음 Fault, 파괴 지연 0 값(없음), 묶기 거부(Optional<struct>·Optional<Vec3> 매개변수, `Result<int32?>`).
- **EI2f5e 구현:** `ScriptHostOptional.cpp` — `GetOptionalField`·`SetOptionalField`(단일 값 내부는 `ReadOptionalArgument`·`WriteOptionalResult`의 present, aggregate 내부는 `PathIsOptionalSet` 뒤 멤버 경로·`CommitAggregate`의 Emplace·Reset), `WriteOptionalZero`, `StructFieldBuffer`(struct 필드 GETF 공용 — 일반 struct 필드도 쓴다). `CommitAggregate`에 Optional(없음이면 Reset·멤버를 쓰지 않음, 있음이면 unset일 때만 Emplace). Bind — Optional 필드 `>?<내부>`(내부가 Buf면 Buf 1, 아니면 Scalar 1 + 내부), Optional 매개변수·반환은 수·enum·문자열 내부만, `Result<T?>` 거부. 시험 fixture `OptionalTarget`(`ScriptOptionalFixture.h` — ClassDefaults 지문 golden에 줄), `ScriptOptionalTests.cpp`(int32?·string?(빈 글자 있음·null 없음)·vec3?·Inner? 읽기·쓰기·Emplace·Reset·통지 한 번씩, int32? 인자·반환, 파괴 지연 없음, 표지 0·1 밖·0이 아닌 slot을 단 없음 Fault와 필드 불변), ScriptMathTests의 `maybe`(Optional<Vec3>)는 이제 `?<v3>`로 묶인다. 한계: aggregate Optional 필드는 unset → unset 쓰기도 상자 교환·통지 한 번이다(aggregate 쓰기 — 비교 없이). 남은 것: EI2f5e2 struct 멤버 Optional, 리뷰 시험 항목(숨은 멤버가 있는 Optional<struct>로 set → set 옛 값·unset → set 기본값, Optional enum Hidden·Optional float 범위 밖·NaN, setter가 있는 aggregate Optional 필드의 Emplace·Reset·setter 한 번, VM `string` non-null 경로별 시험, 묶기 거부 시험 — Optional<Vec3>·Optional<struct> 매개변수·`Result<int32?>`) — f5f 시험 묶음과 함께.
- **EI2f5e2 struct 멤버 Optional 설계:** 단일 값 내부(수·enum·문자열) Optional 멤버를 struct 배치에 넣는다 — Scalar 내부는 Scalar `1 + 1`(표지·값), 문자열 내부는 Buf 1(null이 없음). 배치 항목(`StructMember`)이 내부 형식(element)을 가진다. 그림(`BuildImage`)은 멤버 경로 읽기의 `present`로 표지·값(없음은 모든 slot 0)이나 문자열 자식(없음은 null)을 채우고, 쓰기(`WriteStructMembers`)는 VM 표지(0·1 밖·0이 아닌 slot을 단 없음은 TypeMismatch — 계약 위반)나 null 자식으로 `present`를 정해 멤버 경로에 쓴다. 모양 대조는 `Optional<String>` 자식의 null을 없음으로 받는다. 수학 미러·struct 내부 Optional 멤버는 계속 배치에서 뺀다(aggregate Optional 멤버 — 필요해지면). 시험: ScriptPoint에 `Optional<int32> limit`·`Optional<String> alias`(기본 unset)를 더해 NEWS 기본값(없음), 스크립트 쓰기·읽기, 필드 쓰기의 C++ 값.
- **EI2f5e2 구현:** `ScriptHostStruct.cpp` — `FieldShape`·`OptionalMemberShape`(단일 값 내부 Optional 멤버 배치), `StructMember::element`, `BuildImage`(present → 표지·값 또는 문자열 자식, 없음은 0·null), `StructShapeMatches`(Optional<String> 자식 null은 없음), `WriteStructMembers`(표지 규칙 위반은 FieldId 로그와 TypeMismatch). StructField 묶기의 Optional 멤버 서술자 `>?<내부>`. 시험: ScriptPoint `limit`·`alias`(NEWS 기본 없음, 필드 쓰기·읽기·지우기 — C++ 값, 통지는 쓰기마다 한 번), StructTarget ClassDefaults 지문 갱신. 남은 시험(f5f 묶음과 함께): 표지 위반 Fault·FieldId 로그·필드 불변, Optional<String> 멤버의 `""` 있음, Optional float 범위 밖·enum Hidden, struct 인자·반환·파괴 지연의 Optional 멤버, 중첩 struct 안 Optional 멤버. f8(스크립트 필드 형식)에서 다시 볼 것: NeedsInit attach 뒤 `$init` 전에 엔진 C++가 스크립트 `string?` 필드를 읽는 구간(지금은 엔진 `String`이 Optional이 아니라 문제없다).
- **EI2f5f 참조 struct 쓰기 설계:** 강한 참조(`ObjectRef`) 멤버를 (중첩 포함) 담은 struct 필드는 상자 분리가 NotCopyable이고 setter를 둘 수 없다(CN2b 등록 거부). 그래서 대입 묶음의 단위별 준비(`PathPrepareReference`·간선 선언) 대신 다음으로 쓴다: (1) 모양 대조 뒤 참조 멤버 값마다 미리 검증 — 0이 아니고 살아 있으면 대상이 멤버의 기대 클래스(또는 파생)인지(`IsA`), 죽은 handle은 null(VM 계약), 어긋나면 TypeMismatch 계약 위반·원인 로그, (2) 통지 묶음 하나 안에서 멤버마다 객체 경로 쓰기(값은 `PathWrite`, 참조는 경로 쓰기의 SetReference — 통지 한 번). 미리 검증한 뒤 남는 실패(ReadOnly·Busy·수명)는 첫 멤버 쓰기에서 나므로 사실상 전부 또는 없음이다(EI2f4 일반 필드와 같은 논리). 참조 struct 자신은 검증 hook을 가질 수 없고(등록 거부), 안쪽 값 struct에 hook이 있으면(`validateTree` — 멤버 쓰기 중간에 거부할 수 있다) 원자성을 지킬 수 없어 Unsupported다(필요해지면 대입 묶음 방식으로). 참조 struct 인자는 frame 칸 경로(`PathTarget::Value`)가 강한 참조 쓰기를 막으므로 묶기 Unsupported(참조 struct 매개변수의 FunctionReflection 허용·rooting과 함께), 반환 읽기는 된다. 시험 fixture `LinkTarget`(struct `ScriptLink` — `ObjectRef<StructTarget> target`·`int32 count`): 참조와 값 쓰기·통지 한 번·C++ 값, null 쓰기, 죽은 handle의 null, 기대 타입이 아닌 대상 거부(손으로 만든 schema로 다른 클래스 대상), 읽기. f5c–f5e2 리뷰가 남긴 시험 묶음도 이 단계 시험에 함께 더한다(숨은 멤버 유지·weak 죽은 handle·만들 수 없는 멤버 값·Optional 표지 위반·`""` 있음 등 — 스크립트로 만들 수 있는 것부터).
- **EI2f5f 구현:** `ScriptHostStruct.cpp` — `LayoutHasStrongReference`(중첩 포함), `CheckStructReferences`(살아 있는 대상의 기대 클래스 — `IsA`, 어긋나면 FieldId 로그·TypeMismatch), `WriteReferenceStruct`(validateTree 거부 → 검증 → 통지 묶음 안 `WriteStructMembers`를 객체 대상으로 — 참조는 경로 쓰기의 SetReference). `WriteStructField`가 참조 struct를 이 길로 보낸다. Bind는 참조 struct 매개변수를 Unsupported로 거부한다. 시험 fixture `ScriptLink`·`LinkTarget`(ClassDefaults 지문 golden에 줄), `ScriptStruct_WritesReferenceStructs`(참조·값 쓰기·통지 한 번, 읽기, null 쓰기, 파괴 요청한 대상의 null). 리뷰 반영: 쓰기 전에 모든 멤버 값을 미리 변환·검증한다(`CheckStructReferences` — 수·enum·Soft·수학·Optional 표지까지, 상자 없는 쓰기가 중간에 변환으로 거부되지 않게). 남는 쓰기 도중 실패는 문자열 할당 실패와 SetReference의 미리 막을 수 없는 경우(관찰자 Registry — 에디터·쿠커 — 의 참조 키 공간 예약 실패·재진입 Busy, 대상 문맥)뿐이라 "관찰자 없는 런타임 Registry에서는 전부 또는 없음"이 범위다(한계 — 관찰자 Registry에서도 원자성이 필요해지면 대입 묶음 방식: `PathPrepareReference` + `BatchEdgeChange`로 `BeginBatchPublish`에서 미리 예약). 그 실패는 "앞 멤버를 이미 썼을 수 있다" 원인 로그를 남긴다. struct의 ReadOnly 멤버는 VM → 엔진 쓰기에서 숨은 멤버처럼 건너뛴다(스크립트는 ReadOnly 멤버를 바꿀 수 없다 — 엔진 값 유지, 상자 경로·참조 경로·인자 모두). `Optional<참조 struct>` 필드는 묶기 Unsupported(상자 분리 불가). `validateTree`는 트리 전체(중첩 struct hook 포함)를 덮는다. 남은 시험: 참조 멤버 뒤 범위 밖 vec3 값의 거부와 참조·통지 불변(회귀 방지), ReadOnly 멤버 건너뛰기, 기대 클래스가 아닌 대상 거부(손으로 만든 schema 변형), 참조 struct 매개변수 묶기 거부 시험, f5c–f5e2 리뷰의 시험 묶음(스크립트로 만들 수 있는 것: 숨은 멤버 유지 — Name 기본값 대조, Optional<String> 멤버 `""`, struct 인자·반환의 Optional 멤버, 중첩 struct 안 Optional 멤버) — f6 시험과 함께 이어서 더한다.
- **EI2f6 컨테이너 설계:**

  | 단계 | 내용 |
  |---|---|
  | EI2f6a 컨테이너 필드 | 엔진 `Array<E>`·`OrderedMap<K, V>`·`OrderedSet<E>` 필드 ↔ VM `A<…>`·`M<…,…>`·`S<…>`(Buf 1 — `NewContainer`), 원소·키·값은 단일 값(수·enum·문자열·`Soft<T>` — 원소에는 `?` 없음), 수학 미러, 엔진 struct, 약한 참조(`WeakObjectRef<T>` 원소 — VM `T`, 읽기는 B4대로 `T?`) |
  | EI2f6b Registry 컨테이너 필드 | `ObjectRefArray<T>`(원소 ObjectReference)·`ObjectRefMap<K, T>`·`StructRefArray<S>`(참조 struct 원소) 필드 ↔ `A<x>`·`M<k,x>`·`A<st>` |
  | EI2f6c 컨테이너 인자·반환 | 엔진 FunctionCall의 컨테이너 칸 분리·붙이기 API(FunctionReflection 스펙 먼저 — FD9 "분리된 값 위의 경로 편집은 요구 시"), Map 값 struct |

  - **원소 배치(VM 컨테이너 표지 — `EncodeContainerMarker`):** 원소 하나의 bank·slot은 struct 멤버와 같은 규칙(단일 값 Scalar 1, `Soft<T>` Scalar 2 — `zs2`, 수학 미러 Scalar 성분 수, 약한 참조 Ref 1, 문자열·struct Buf 1). Map은 key slot 뒤 값 slot. 원소 수는 VM 단일 버퍼 상한과 필드 `MaxElements`를 따른다.
  - **키·Set 원소(리뷰 반영):** 컴파일러 `IsEquatable`과 같은 집합만 — 정수·bool·문자열·enum·`Soft<T>`. 실수·수학 미러·struct 키는 Unsupported. 약한 참조 키·Set 원소도 f6a에서는 Unsupported다(죽은 대상이 둘 이상이면 VM 읽기에서 같은 null key가 되어 `NewContainer`가 거부한다 — 필요해지면 죽은 키 처리와 함께).
  - **읽기(GETF):** `PathCount`로 원소 수를 얻고 원소마다 경로 읽기(`[필드, 번호]`, Map·Set은 `PathReadKeys`로 키를 얻은 뒤 `[필드, 키]` — 삽입 순), struct 원소는 그림(`BuildImage` — 접두 `[필드, 번호]`), 수학 원소는 잎 경로. 원소 slot을 이어 `NewContainer`(Buf 원소는 빌려 준다 — 성공·실패와 무관하게 host가 만든 원소를 놓는다, `NewStruct`의 소유 이전과 반대). 약한 참조 원소의 죽은 대상은 null. `Soft<T>` 원소의 null·경로 있는 값은 `Soft<T>`로 나타낼 수 없어 계약 위반이고 원소 번호를 원인 로그에 남긴다(한계 — 엔진 데이터의 빈 칸이 흔하면 필드 전체 읽기가 Fault다).
  - **쓰기(SETF):** 컨테이너 통째 대입이라 aggregate다 — `CommitAggregate`의 상자 안에서 `PathClear` 뒤 원소마다 넣기(Array는 `PathInsertElement` 끝에 — 단일 값은 값으로, struct는 빈 값을 넣고 멤버 경로 쓰기, Map은 `PathInsertKey` 뒤 값 쓰기, Set은 `PathInsertKey`) → setter 한 번 또는 자리 교환·통지 한 번. 같은 값 판정 없음(aggregate). VM 버퍼 모양(kind·표지)을 먼저 대조한다(어긋나면 계약 위반). 원소 수가 필드 `MaxElements`를 넘으면 상자를 분리하기 전에 B33 경고·값 유지(엔진의 데이터 상한 — 계약 위반이 아니다). struct 원소는 빈 값을 넣고 멤버를 쓰므로 숨은 멤버·ReadOnly 멤버는 기본값이다(옛 값을 유지하는 struct 필드 — f5c와 다르다).
  - **묶기:** 필드 서술자 `>A<원소>`·`>M<키,값>`·`>S<원소>`(컴파일러 AppendDescriptor와 같다). 대응 없는 원소(Name·Guid·Optional 원소·컨테이너 원소·강한 참조 원소 — f6b)는 Unsupported.
  - **한계·범위 밖:** GETF마다 컨테이너 통째 복사다(스크립트가 루프에서 `obj.Items[i]`를 쓰면 O(n²) — 원소 접근 host 명령은 측정 뒤 검토). struct 멤버인 컨테이너·중첩 컨테이너·Optional 원소는 범위 밖이다(B4 — 중첩·Optional 원소는 노출 금지, struct 안 컨테이너는 f6 뒤 필요해지면).
  - **시험 fixture `ContainerTarget`:** `Array<int32>`·`Array<String>`·`Array<Vec3>`·`Array<ScriptInner>`·`Array<WeakObjectRef<StructTarget>>`·`OrderedMap<String, int32>`·`OrderedSet<int32>`·`Array<SoftObjectRef<>>` 필드. 시험: 필드마다 읽기 원소·순서, 쓰기(빈·여러 원소)·C++ 값·통지 한 번, Map 삽입 순서 왕복, MaxElements 넘는 쓰기의 경고·값 유지, 죽은 약한 참조 원소 여럿의 null, null Soft 원소 읽기 Fault, `Array<ScriptPoint>` 숨은 멤버 기본값, 키 종류 거부(실수 키 Map·약한 참조 Set — 묶기 Unsupported).
- **EI2f6a 구현:** `ScriptHostContainer.cpp` — 원소 종류(`ElementKindOf` — 수·enum·Soft(`zs2`)·수학·약한 참조·문자열·struct), `ReadElement`·`WriteElement`·`ElementValue`, `GetContainerField`(`PathCount`·배열 원소 index 경로·Map·Set `PathReadKeys`와 wire 키 경로 → `NewContainer`, 만든 Buf 원소는 늘 놓는다), `SetContainerField`(모양 대조 — VM의 Set은 원소를 key 자리에 둔다(`NewContainer`도 Set 표지의 값 자리를 key로 옮긴다), 문자열·struct 자식, MaxElements 넘으면 상자 분리 전 B33 경고·값 유지 → `CommitAggregate`), `FillContainer`(상자 안 `PathClear` 뒤 Array는 `PathInsertElement`(aggregate 원소는 기본 원소를 넣고 멤버 쓰기), Map 단일 값 항목은 경로 쓰기 — 넣기·교체, 수학 값 항목은 `PathInsertKey` 뒤 잎 쓰기, Set은 `PathInsertKey`). VmBuffer.h `VmContainerElement`. Bind — 컨테이너 필드 `>A<…>`·`>M<…,…>`·`>S<…>`(`ElementLetter` — Soft `zs2`·약한 참조 `x`), 키·Set 원소는 정수·bool·문자열·enum·Soft만, Map 값 struct·참조 struct 원소는 Unsupported(f6b). 시험 fixture `ContainerTarget`(`ScriptContainerFixture.h` — 엔진은 실수 키 Map을 RMC2305로 막아 거부 시험은 Guid 키), `ScriptContainerTests.cpp`(수·문자열(빈 글자 포함)·vec3·struct(기본 멤버)·약한 참조 Array, 문자열 키 Map, 정수 Set 쓰기·읽기, 통지 한 번, 비우기, MaxElements 경고·값 유지, Guid 키 거부). 리뷰 반영: 읽기 실패 로그에 원소 번호·Map Soft 키 번호, `PathReadKeys` 수와 `PathCount`가 다르면 계약 위반, 빈 컨테이너는 쓰기 표지로(kind 없는 대체 버퍼 대신). 남은 시험: `Array<SoftObjectRef<>>`(읽기·쓰기 `zs2` Guid 순서, null·경로 있는 원소 Fault와 로그), Map 삽입 순서 왕복, 수학 값 Map(`PathInsertKey` 뒤 잎 쓰기), 죽은 약한 참조 원소 여럿의 null, 모양 불일치 버퍼(C++ host 시험), `Array<ScriptPoint>` 숨은 멤버 기본값, 키 종류 거부(`OrderedSet<Vec3>`·약한 참조 Set) — f6b 시험과 함께.
- **EI2f6b Registry 컨테이너 필드 설계:** 강한 참조 원소(`ObjectRefArray`·`ObjectRefMap`)와 참조 struct 원소(`StructRefArray`)는 Registry 컨테이너라 상자로 분리할 수 없다(NotCopyable). f5f처럼 쓴다: (1) 모양 대조와 원소 수 상한, (2) 모든 원소를 미리 검증(참조는 살아 있으면 원소 기대 클래스 — `IsA`, 참조 struct 원소는 `CheckStructReferences`, 키는 `ElementValue`), (3) 통지 묶음 하나 안에서 객체 경로로 `PathClear` 뒤 원소마다 넣기(ObjectRefArray는 `PathInsertElement` 값 — 경로가 `InsertReferenceAt`로 보낸다, StructRefArray는 빈 원소를 넣고 `WriteStructMembers`, ObjectRefMap은 키 경로 쓰기). 읽기는 f6a 그대로(원소 경로 읽기 — 죽은 참조는 null). 남는 쓰기 도중 실패(관찰자 Registry 키 예약 등)는 f5f와 같은 한계(부분 쓰기 원인 로그). ObjectReference 원소 글자는 `x`(VM은 객체 원소를 Ref 1로 둔다), Set·Map 키의 객체 참조는 계속 Unsupported. 시험 fixture에 `ObjectRefArray<StructTarget>`·`ObjectRefMap<String, StructTarget>`·`StructRefArray<ScriptLink>` 필드: 쓰기·읽기·통지 한 번·null 원소·죽은 대상 null.
- **EI2f6b 구현:** `ScriptHostContainer.cpp` — 원소 종류 `StrongRef`(ObjectReference — Ref 1, 글자 `x`), `WriteRegistryContainer`(모든 원소·키 미리 검증 — 참조 기대 클래스·`CheckStructReferences`·`ElementValue` → 통지 묶음 안 객체 경로 `PathClear` 뒤 ObjectRefArray는 `PathInsertElement`, StructRefArray는 빈 원소 뒤 멤버 쓰기, ObjectRefMap은 키 경로 쓰기, 실패는 원소 번호·부분 쓰기 원인 로그). `SetContainerField`가 강한 참조·참조 struct 원소를 이 길로 보낸다. 시험 fixture `ContainerTarget`에 `owned`·`named`·`links`(ClassDefaults 지문 갱신), `ScriptContainerTests`(쓰기·통지 한 번·크기, 읽기). 발견: VM 라이브러리에 `Array.AliveCount`(객체 원소 Array — SL 03.08)가 없다(링크 거부 `A<x>>i64`) — VM 언어 함수 빈틈, LC5c 표 항목으로 따로 더한다(이 단계 범위 밖). 리뷰 반영: Clear 전에 owner가 Alive인지 보고(파괴 요청된 owner는 비우기만 되고 넣기가 실패해 필드가 빈 채로 남는다), setter·객체 밖 필드는 방어로 거부, ObjectRefMap 값은 키 경로 쓰기(넣기·교체). 한계: 미리 검증으로 막을 수 없는 실패(원소 버퍼 성장 OOM — 새 원소 수가 옛 용량보다 클 때, 재진입 Busy, 관찰자 Registry의 참조 키 예약)는 Clear 뒤라 옛 원소가 지워지고 새 원소 일부만 남는다(원인 로그가 그렇게 알린다) — Registry에 용량 예약 API(`ReserveReferences(owner, field, count)` 같은 것)가 생기면 Clear 전에 불러 성장 OOM을 없앤다. 남은 시험: 죽은 대상 원소의 null, 기대 클래스가 아닌 원소 거부(Fault·필드 불변), Map 값 null, 옛 원소 수보다 많은 새 원소(버퍼 성장), 참조 struct 원소의 숨은·ReadOnly 멤버 기본값, 파괴 요청된 owner의 필드 불변.
- **EI2f6c 미룸(개정 38):** 컨테이너 매개변수·반환은 엔진 FunctionCall 칸에 경로 접근이 없어(매개변수 ops에 path thunk가 없다 — 생성 코드가 칸 형식마다 `PathMember` thunk를 내야 한다, Core·MetaCompiler 변경) 비용이 크고, 지금 스크립트에 노출된 엔진 함수(`ScriptCallable` — SceneComponent의 넷)에 컨테이너 매개변수·반환이 없다. 그래서 f2처럼 소비자가 생길 때(컨테이너를 받거나 돌려주는 `ScriptCallable` 함수가 생길 때) FunctionReflection FD9 개정과 함께 한다. Map<K, struct> 필드(경로 키 아래 struct 그림 — `BuildImage`·`WriteStructMembers`에 키 전달)도 노출된 필드가 없어 함께 미룬다. 그때까지 묶기는 원인 문구와 함께 Unsupported다.
- **EI2f7 계산 속성 설계(SparksBinding B30–B38):**
  - **형식 10(리뷰 반영 — 추론 대신 명시):** REFS 항목에 ID 둘 `getter`·`setter`(각 16 byte, 모든 항목 — 하위호환 없음)를 더한다. 계산 속성 Field 참조는 `id` = 0, `getter` = getter FunctionId(0이 아님), `setter` = setter FunctionId(읽기 전용이면 0), `owner` = 주인 TypeId다(B34 — 계산 속성에는 필드 `id`가 없다). verifier: `getter`·`setter`는 Field 종류에만, `setter`가 0이 아니면 `getter`도, `getter`가 0이 아니면 `id`는 0이고 `owner`는 0이 아니다. 컴파일러 `EngineIds`가 schema 필드의 `computed`·`getter`·`setter`로 채운다. SparksBytecode·SparksVm 형식 표와 Codegen golden을 갱신하고, VM 묶기 요청(`VmBindRequest`)에 두 ID를 싣는다.
  - **묶기:** 요청의 `getter`가 0이 아니면 계산 속성이다. `FindFunction(owner, getter)`가 getter 모양(런타임 flag에 ScriptGetter가 없으므로 모양으로 — `Const`·`Pure`·static 아님·매개변수 없음·값 반환, `ReturnsResult` 아님 — B31)이어야 한다. 서술자는 `>` + getter 반환 글자(필드와 같은 대응 — 수학·struct·Optional·Soft, 컨테이너 반환은 f6c 미룸이라 Unsupported). setter ID가 있으면 `FindFunction(owner, setter)`가 setter 모양(static·`Const`·`Pure` 아님, 매개변수 하나 — 그 ValueType(종류·TypeId)이 getter 반환과 같다, 반환은 void 또는 `Result<void>`)이고 getter와 같은 클래스에 선언됐어야 한다(B31 — `FindFunction`은 기반 사슬까지 찾으므로 함수 lease의 타입을 대조). 묶음은 getter·setter 함수 표를 주인 lease와 함께 쥐고 호출마다 lease를 복제한다(CallNative와 같다).
  - **GETF:** getter를 대상 객체로 부르고(`FunctionCall` — 인자 없음) 반환을 엔진 함수 반환과 같은 규칙으로 창에 쓴다(CallNative의 반환 쓰기를 공용으로 뽑는다). getter의 실패(대상 해석 등)는 계약 위반. getter는 `Const`라 World 파괴 지연 대상에도 부른다(B12).
  - **SETF:** World 파괴 지연 대상이면 건너뛴다(B12). setter를 창의 값 하나로 부른다(인자 읽기도 공용 — 수·enum·Soft·수학·struct·Optional). 같은 값이어도 setter를 늘 부른다(같은 값 판정은 setter의 일 — f1 setter 필드와 같다). 경로 대입(`Level += 1`)은 GETF → 수정 → SETF 두 호출이다. setter의 `Result<void>` 실패(`FunctionError`)는 EI2f1과 같은 분류다: OutOfMemory는 `call.Fail`(실행 실패), WrongThread·WrongContext·ShuttingDown은 Fault(원인 로그), 그 밖은 B33대로 원인(속성 이름·오류 코드) 경고 뒤 값 유지. Invoke 자체의 실패(대상 해석 — StaleHandle·Destroyed·Busy)는 CallNative와 같은 계약 위반. 읽기 전용 계산 속성의 SETF는 컴파일러가 막는다(오면 계약 위반).
  - **`Changed`(B35):** getter FunctionId 통지 구독은 EI3(VM Changed 대기열 — f11)이다. setter가 내는 필드 통지와 계산 속성 `Changed`의 관계(어느 통지 대상을 구독하는지)는 그때 정한다.
  - **한계:** C++ virtual 접근자는 thunk가 C++ 가상 호출로 디스패치하지만 Sparks 파생 클래스의 접근자 override는 없다(B14 `overridable`·FR3을 쓰지 않는다 — UE BP도 접근자 override는 함수 override로만). owner는 선언 타입이고 파생 객체도 그 함수 표로 부른다(시험에 파생 Sparks 클래스에서 기반의 계산 속성 읽기·쓰기).
  - **시험 fixture `ComputedTarget`(지정자 없이 — fixture 클래스는 ScriptType이 아니라 `ScriptGetter`가 RMC2608이므로 손으로 만든 schema에 `computed`·`getter`·`setter`): `int32 Level`(setter `Result<void>` — 음수 거부), `Vec3d Spot`(void setter), 읽기 전용 `Doubled`. 시험: 읽기·쓰기·경로 대입(`Level += 1` — GETF → 수정 → SETF), 파생 Sparks 클래스의 기반 계산 속성, setter 거부 경고·값 유지, 파괴 지연(GETF는 부르고 SETF는 건너뜀), struct·Optional 반환 getter, 묶기 거부(getter 모양 아님·setter 매개변수 형식 불일치·서술자 불일치·getter ID가 함수가 아님), 형식 10 verifier 규칙(SparksVm 시험).
- **EI2f7 구현(개정 40):**
  - 형식 10: `BytecodeRef`·`VmBindRequest`에 `getter`·`setter`, REFS 항목 13 + 64 byte, verifier 규칙, 덤프 ` getter <hex>`·` setter <hex>`. 컴파일러 `EngineIds`가 계산 속성 필드면 `id`를 0으로 두고 schema `getter`·`setter`를 싣는다. Codegen golden은 형식 번호만 바뀐다.
  - host: `ScriptHost::BindComputed`가 묶고(`Binding::computed`, getter는 `function`·`functionOps`, setter는 `setter`·`setterOps`, lease는 getter 선언 클래스 하나), `GetComputedField`·`SetComputedField`가 부른다. CallNative의 준비·인자 읽기·호출은 `InvokeFromWindow`, 결과 쓰기는 `WriteFunctionResult`로 뽑아 셋이 같이 쓴다(GETF·SETF 창은 같은 형식의 필드 창 — 인자는 창 처음부터, 결과는 창 처음에).
  - 시험: ScriptComputedTests(읽기·쓰기·`Level += 1`·같은 값 setter 호출·setter 거부 경고·값 유지·수학 미러·struct·Optional·파괴 지연, 묶기 거부 — Pure 아님·setter 모양·매개변수 형식·서술자·함수가 아닌 ID·필드 id가 함께 있는 참조), SparksStableIdTests `ComputedPropertyRefs`(참조 ID와 verifier 거부).
  - 리뷰 반영: 거부 시험(static·Result getter, 매개변수 둘 setter, aggregate Optional getter, 다른 클래스의 setter — 파생 fixture `ComputedChild`), setter 실행 정지 분류(OutOfMemory → 실행 실패, WrongContext → 원인 로그 뒤 fault), `Binding::member`가 계산 속성에서는 getter FunctionId임을 주석으로(EI3 `Changed` 구독 때 구별).
  - 남은 시험: 컨테이너 반환 getter 거부(f6c와 함께), 읽기 전용 계산 속성의 SETF 계약 위반(컴파일러가 막아 바이트코드를 손으로 만들어야 한다 — VM assembler 시험 기반이 생길 때), Pure setter(MetaCompiler가 non-const Pure를 받는지 확인 뒤). 강한 참조 struct setter 거부는 방어 검사다 — 엔진이 그런 struct를 함수 매개변수·결과로 만들지 않는다(RMC2704).
- **EI2f8 설계(스크립트 필드 형식 — 개정 41):**
  - **나눔(엔진 쪽 기반이 다르다):** 객체 밖 필드 함수표(SR-D9)는 `MakeExternalFieldOps<T, Kind>()` — 상자 형식·경로 진입·codec이 모두 C++ 형식 T의 템플릿이다. 그래서 C++ 형식이 정해진 단일 값과 런타임 TypeId로만 아는 형식을 나눈다.

    | 단계 | 내용 | 엔진 쪽 기반 |
    |---|---|---|
    | f8a 수학 미러·Soft | `vec2`·`vec3`·`vec4`·`quat`·`Rotator`·`Color`·`Transform`, `Soft<T>?` | 있음(고정 C++ 형식) |
    | f8a2 Optional 단일 값 | `T?`(T = 수·`string`·수학 미러 — `Optional<int32>`·`Optional<String>`·`Optional<Vec3d>` 등) | 있음(고정 C++ 형식 — aggregate Optional도 enter 템플릿 그대로) |
    | f8b 엔진 enum | 엔진 enum 필드(case 번호 ↔ enumerator 값), enum 내부 Optional | 형식 지움 enum 객체 밖 연산(상자 = 밑 정수 폭, codec·경로는 enum TypeId) — ExternalFieldStorage 개정 먼저 |
    | f8c 엔진 struct | 엔진 struct 필드(`st` 버퍼 ↔ struct 상자), struct 내부 Optional | 형식 지움 struct 객체 밖 연산(`StructView`·`EncodeStructRecord`·`DecodeStructValue`, 형식 지움 경로 진입 — 지금 `enter`는 `PathEnterDetached<Target, T>` 템플릿이라 StructView 기반 진입(`PathTarget::Value(lease, view, storage, allocator)`와 같은 기반)을 Core에 새로 둔다, InstancedStruct codec과 같은 기반) — ExternalFieldStorage 개정 먼저 |
    | f8d 컨테이너 | Array·Map·Set 필드 | 원소 형식 지움 컨테이너 연산 — f8b·f8c 뒤 설계 |
    | f8e Sparks enum·struct | Sparks enum·struct 타입의 런타임 등록(SR-D12)과 그 필드 | f8b·f8c 연산 위에 런타임 enum·struct 등록 |

    Name은 EI5(f2와 함께 — Name 사전·노출)다. 그때까지 등록은 지금처럼 원인 문구와 함께 Unsupported다(문구에 그 형식을 맡는 단계 이름을 싣는다 — 수학·Soft f8a, Optional f8a2, enum f8b, struct f8c, 컨테이너 f8d, Name EI5).
  - **f8a 수학 미러 필드:** CLAS 필드 타입 표기 `vec2`·`vec3`·`vec4`·`quat`·`Rotator`·`Color`·`Transform`(Scalar 2·3·4·4·3·4·10 slot — f64 비트). 엔진 필드 형식은 double 판이다(Sparks 수학 값이 double — `Vec2d`·`Vec3d`·`Vec4d`·`Quatd`·`Rotator<double>`·`Transform`, `Color`만 `LinearColor`(float 판뿐)) — `ValueType{Struct, TypeId}`. 의도: `Vec*d`·`Quatd`·`Rotator<double>`·`LinearColor`는 Atomic(통째 override)이고, `Transform`은 비Atomic(UE FTransform과 같음 — prefab override·차이 저장이 멤버 단위)이다(`Transform3d`(Atomic)를 고르지 않는다). 상자는 그 C++ 형식, 성분 변환은 ScriptMath 표의 Codec(VM 순서 — EI2f4)을 쓴다(MathMirror에 상자 읽기·쓰기 함수 둘을 더한다).
    - load(게시·staged·raw): 저장소 slot → 성분 → 상자. 저장소 값은 VM이 만든 유한 값이다.
    - prepareStore: 상자 → 성분 → 유한성 검사(NaN·무한은 원인 로그 뒤 InvalidArgument — EI2f4 양방향 규칙, VM 실수는 유한) → 성분 slot 값을 prepared에 둔다. 4 slot 이하(32 byte — `vec2`·`vec3`·`vec4`·`quat`·`Rotator`·`Color`)는 prepared 고정 저장소 안(인라인)이고, `Transform`(10 slot — 80 byte)만 host 블록(런타임 allocator, 할당 실패는 OutOfMemory — XF-D13 "상한을 넘는 준비는 host가 자기 할당을 가리킨다")이다. commitStore: 저장소 slot들과 인라인 값·블록을 교환한다(할당·실패 없음). discardStore: 블록이면 반환하고 인라인이면 할 일이 없다(확정 뒤에도 정확히 한 번 — XF 확정·버림 계약).
    - `Color`: 엔진 쓰기는 float 성분이라 늘 double로 넓혀진다(손실 없음 — 다만 엔진이 쓴 0.1f는 VM에서 0.100000001로 보이는 정밀도 비대칭이 있다). VM 쓰기 → 엔진 읽기는 float로 줄인다(`narrow`). VM의 Color 성분은 f64라 float 범위 밖 유한 값(1e39)을 스크립트가 만들 수 있고, 거부가 엔진 load(그래프 저장·경로 읽기·레코드 대조)에서 나면 저장 하나가 객체 전체 실패로 번진다. 그래서 (1) `FlushFieldWrites`가 바뀐 Color 필드의 범위를 보고 넘으면 필드 이름과 함께 원인 경고를 미리 남기고, (2) load 실패도 필드 이름을 담은 원인 로그를 남긴다. Color 성분을 SL에서 float 범위로 제한하는 규칙은 후속 검토(VM F32 규칙과 맞추는 방향)다.
  - **f8a Soft 필드:** `Soft<T>?` Scalar 3 slot [있음, lo, hi](EI2f3). 엔진 필드 형식 `ValueType{SoftObjectReference, 대상}`, 상자 `SoftObjectRef<Object>`.
    - 대상은 CLAS `targetId`다(리뷰 기준과 같은 이유 — 대상 0으로 등록하면 엔진 경로가 아무 에셋 타입을 넣는다). 형식 9의 `targetId`를 Soft 필드에도 싣는다: 컴파일러가 `Soft<T>?` 필드에 T의 TypeId(엔진 타입은 schema id, Sparks 클래스는 manifest TypeId)를 싣고, verifier는 `targetId`를 객체 필드(Ref 1 slot)와 Soft 필드(Scalar 3 slot이고 타입 표기가 정규형 `Soft<…>?` — SL 3.6, 앞뒤 모양으로 본다)에만 허용한다. 구조가 같아 형식 번호는 그대로다(SparksBytecode 형식 9 문장 갱신). `targetId` 0은 verifier가 거부하지 않는다(발급 대기 Sparks 대상이면 0 — 객체 필드와 같다) — 등록이 InvalidArgument로 거부한다. 대상 판정은 객체 필드와 같다: 자기 자신·이 runtime의 Sparks 클래스(같은 등록 묶음의 뒤 클래스 포함 — 등록 전이어도 받는다)는 받고, 엔진 타입은 등록돼 있어야 한다(아니면 NotFound).
    - load: [0, 0, 0] → null, [1, lo, hi] → 에셋만(경로 없음). prepareStore: 하위 객체 경로가 있는 참조는 원인 로그 뒤 InvalidArgument(Sparks `Soft<T>`는 에셋 단위 — EI2f3과 같다, 조용히 버리지 않는다), null은 [0, 0, 0], 그 밖은 [1, lo, hi]. 세 slot은 prepared 고정 저장소에 둔다(블록 없음).
    - 엔진 경로의 Soft 대상 타입 검사는 엔진 Soft 필드와 같다(로드 전이라 Core 규칙 그대로 — host가 더 보지 않는다).
  - **그 밖:** FieldFlags·Notify·Transient·SaveGame·ReadOnly는 10절 그대로. 레코드 대조(EI2d3 탐침)·그래프 왕복·raw load(클래스 기본값 레코드)는 새 형식도 같은 경로를 탄다.
  - **NeedsInit의 0 값 구간:** 캡처가 없는 클래스(NeedsInit)는 attach가 저장소를 0으로 채운다. 수학 필드면 `quat`(0, 0, 0, 0)·`Transform`(회전 0·scale 0)처럼 엔진이 보면 무효인 값이다. 이 값이 엔진에 보이는 구간은 attach와 `Initialize`(RunInit — EI3가 생성 직후 OnConstruct 앞에서 부른다) 사이뿐이다: 새 spawn의 생성 트랜잭션 안 decode·override는 그 값을 덮고(로드는 저장 값), 레코드 대조 탐침은 NeedsInit을 대조하지 않으며, raw load는 Unsupported다(ExternalDefaults). 그 구간에 엔진이 그 필드를 읽는 것(생성 hook 안의 C++ 읽기)은 f5e `string` 불변식과 같은 알려진 구간으로 둔다 — Initialize가 바로 이어 덮는다.
  - **f8a 시험:** 수학 일곱·Soft 필드를 가진 Sparks 클래스 등록(엔진 필드 형식·대상), 캡처 초기값의 엔진 읽기(raw·게시), 엔진 경로 쓰기 → VM 읽기(통지), VM 쓰기 → Flush → 엔진 읽기, 수학 잎 경로(`Spot.x` — 상자 진입), 비유한 성분 거부(값 유지), `Color` 줄임과 범위 밖 쓰기의 Flush 경고·load 실패 문구, `Transform`(블록)과 4 slot(인라인) 준비, 경로 있는 Soft 거부, Soft 대상 0·미등록 엔진 타입 거부, 같은 묶음 Sparks 클래스 대상 Soft, 그래프 저장·로드 왕복, 수학 필드의 차이 저장(같은 값 생략, Transform 멤버 단위 차이), 레코드 대조 통과, verifier: Soft 아닌 Scalar 필드의 targetId 거부(SparksStableIdTests). f8a2 시험은 그 단계에서 정한다(단일 값·문자열·수학 내부 Optional — 없음·있음 왕복, 엔진 경로 Emplace·Reset).
- **EI2f8a 구현(개정 42):**
  - ScriptClasses.cpp: `MathFieldMirror`(타입 표기 → double 판 미러), `IsSoftFieldType`, `PreparedSlot`(count·`owned` — Buf 버퍼 또는 Transform 블록, 4 slot 인라인 `values`), `LoadMath`·`PrepareMath`·`MathOpsOf<T>`, Soft `Load`·`Prepare`(경로 거부), Commit·Discard의 다중 slot 교환·블록 반환, `WarnUnstorable`(FlushFieldWrites가 부른다). ScriptMath `MathMirror::fromBox`·`toBox`. `ScriptHost::AssetSlots`·`AssetOfSlots`를 public으로(객체 밖 연산이 같은 한 쌍을 쓴다).
  - 구현 중 정한 것: struct 형식 객체 밖 필드는 함수표에 `valueNativeType`(상자 native 키)을 실어야 등록이 struct 대상의 native 형식을 대조한다(비우면 InvalidArgument) — 상속 필드를 다시 실을 때도 싣는다. 비 Optional `Soft<T>`(2 slot — null 없음) 필드는 EI5다(기본값이 필수이고 그 기본값이 EI5 `Asset` 리터럴 — 그때 Scalar 2 slot 대응: 엔진 null 쓰기는 원인 로그 뒤 InvalidArgument, load는 에셋만, 컴파일러 `targetId`·verifier `targeted`를 Scalar 2 slot·`Soft<…>` 표기까지 넓힌다). 등록 거부 문구에 싣는다. 리뷰 반영: Flush 미리 경고는 instance가 없으면 건너뛰고 로그 없는 판정(`SlotsFitEngine`)을 쓴다, `MathOpsFor`는 일곱 형식을 명시 비교하고 그 밖은 계약 위반 Fatal(조용히 Transform으로 보내지 않는다). 시험 로그 수집(ScriptRuntimeTestSupport)이 "ScriptRuntime" 범주도 받는다.
  - 컴파일러 BcClasses.cpp: `Soft<T>?` 필드(Scalar 3 slot, 일반형 기호 `Soft`)의 `targetId` = T의 TypeId. verifier: `targetId`는 객체 필드와 `Soft<…>?` Scalar 3 slot 필드에만.
  - 시험: ScriptFieldTypeTests(`MathAndSoftFields` — 일곱 수학·두 Soft 필드 등록 형식·대상, 같은 묶음 뒤 클래스 대상 Soft, 파생 Sparks 클래스의 상속 수학 필드, 캡처 잎 읽기, 인라인·블록 잎 쓰기, NaN 거부, VM 쓰기 → 엔진 읽기, Color 줄임과 범위 밖의 Flush 경고·load 실패 문구, Soft 왕복·경로 거부, 그래프 왕복, 차이 저장의 Atomic 통째·Transform 멤버 단위; `RefusesUnregisteredSoftTarget`), SparksStableIdTests(Soft 필드 `targetId` 싣기·왕복).
  - 남은 시험: Soft 대상 0(발급 대기) 등록 거부, Transform 블록 준비의 할당 실패가 아무것도 남기지 않음(NFail allocator), 엔진 경로로 Color 넓힘 뒤 VM 읽기 정밀도, VM 진입 안에서 회수된 객체의 Flush 미리 경고 건너뜀.
- **EI2f8a2 설계(Optional 스크립트 필드 — 개정 43):**
  - 대상: CLAS 타입 표기 `T?`에서 T가 수(`bool`·정수·실수 — `int`·`float`는 64비트)·`string`·수학 미러(f8a 일곱)인 필드. 객체 `T?`(Ref)와 `Soft<T>?`는 이미 있다. enum 내부는 f8b, struct 내부는 f8c다.
  - VM 배치(EI2f5e 필드와 같다): 수·수학 내부는 Scalar 1 + 내부 slot [있음, 값…](없음은 모든 slot 0 — 엄격), `string?`은 Buf 1(null = 없음).
  - 엔진 필드: `value = {Optional}`, `element` = 내부 형식(수는 그 종류, `string`은 Utf8String, 수학은 `{Struct, double 판 TypeId}`), 상자 `Optional<T>`(`MakeExternalFieldOps<Optional<T>, ValueKind::Optional>` — 수학 내부는 aggregate라 상자 진입). 수학 내부의 함수표 `valueNativeType`은 내부 형식의 native 키다(생성 코드 `Optional<Inner>`와 같다).
  - load: 표지 0 → `Reset`, 1 → `Emplace`(수는 slot 변환, 수학은 `toBox`·Color는 f8a처럼 줄임과 범위 밖 load 실패, 문자열은 엔진 Object allocator의 String). VM 저장소 값은 VM이 만든 값이다.
  - prepareStore: 없음 → 모든 slot 0(문자열은 null), 있음 → [1, 값…](수학은 유한성 검사, 문자열은 새 VM 문자열과 instance 메모리 예산 검사 — 빈 문자열도 있음). slot 수가 4를 넘으면(`vec4?`·`quat?`·`Color?`·`Transform?`) f8a처럼 host 블록이다.
  - Flush 미리 경고(`Color?`)는 있음일 때만 성분을 본다.
  - 시험: 수·`float32?`·`string?`·`vec3?`·`Transform?`·`Color?` 필드 등록 형식(value·element), 캡처 초기값(없음·있음) 엔진 읽기, 엔진 경로 쓰기(있음·없음 — Emplace·Reset, 빈 문자열 있음) → VM 읽기, VM 쓰기 → 엔진 읽기, 수학 내부 잎 경로(있을 때), NaN 거부, 그래프 왕복(없음 유지 포함), 레코드 대조 통과.
- **EI2f8a2 구현(개정 43):**
  - ScriptClasses.cpp `LoadOptional`·`PrepareOptional`·`OptionalOpsOf<U, Math>`·`OptionalOpsFor`·`OptionalMathOpsFor`(내부 native 키를 함께 돌려준다), `ScriptFieldRecord::element`, `OpsFor`가 함수표의 `valueNativeType`을 정한다(수학 필드는 상자, Optional 수학 내부는 내부 형식의 키, 그 밖은 null), 등록의 `T?` 대응(Scalar 2 slot 수, Buf 1 `string?`, Scalar 1 + n 수학).
  - 구현 중 정한 것: 경로 thunk(`MakeExternalFieldOps<Optional<U>, K>`)의 대상 종류 K는 Optional이 아니라 내부 종류다(`FieldAccessKind<Optional<U>>()` — 생성 코드와 같다). load는 host `OptionalFlag`와 같은 표지 규칙(0·1, 없음은 모든 slot 0 — 어기면 원인 로그 뒤 InvalidArgument). `string?`의 load가 Emplace하는 String은 엔진 Object allocator다(빈 Optional 상자에는 allocator가 없다 — PropertyPath의 "빈 자리 새 값"과 같다, String이 자기 allocator로 놓는다). 엔진의 Optional 수학 내부 `PathEmplaceOptional`·`PathResetOptional`·`PathIsOptionalSet`은 객체 밖 최상위 필드의 상자 경유로 동작한다(시험으로 확인 — Core 변경 없음). VM 없음 → `""` 쓰기는 바뀐 값으로 통지된다(시험으로 확인).
  - 시험: ScriptFieldTypeTests `OptionalFields`(`int32?`·`int?`·`bool?`·`float32?`·`string?`·`vec3?`·`Transform?`·`Color?` 등록 형식, 캡처 있음·없음, present 쓰기·지우기, 빈 문자열 있음, VM none → `""` 통지, 엔진 Reset·Emplace·잎 쓰기, NaN 거부, `Transform?` 블록, `Color?` 미리 경고·load 실패·없음은 경고 없음, 표지 위반 load, 상속, 그래프 왕복, 바꾸지 않은 객체의 차이 없음).
  - 리뷰 반영: 엔진 → VM 실수 쓰기(비 Optional `float`·`float32` 필드와 Optional 수 내부)에도 유한성 검사(원인 로그 뒤 InvalidArgument, 값 유지 — EI2d2b부터 있던 빈틈, EI2f4 양방향 규칙). 시험에 NaN 거부·값 유지와 `int?` 음수 왕복.
  - 남은 시험: `Transform?` 블록 할당 실패(NFail allocator), `string?` 있음의 instance 메모리 예산 초과(CapacityExceeded·값 유지), 있음 Transform?의 차이 저장 단위.
- **EI2f8b 설계(엔진 enum 스크립트 필드 — 개정 44):**
  - 기반: ExternalFieldStorage XF5(XF-D15 형식 지움 단일 값 상자 — 상자는 FieldValue)를 먼저 Core에 둔다.
  - 대상 TypeId: CLAS 타입 표기는 Sparks 이름이라(binding schema 이름 — SR-D4처럼 이름으로 찾지 않는다) enum 필드에도 `targetId`를 싣는다. 컴파일러는 enum 필드(`E`·`E?` — 엔진 enum은 schema id, Sparks enum은 manifest TypeId)에 싣고, verifier는 `targetId`를 Ref 1 slot·Scalar 1–2 slot·`Soft<…>?` Scalar 3 slot 필드에 허용한다(형식 번호 그대로 — 무엇의 대상인지는 host가 레코드 종류로 본다). host는 Scalar 1 slot(`E`)·Scalar 2 slot(`E?` — 타입 표기 끝 `?`) 필드에 `targetId`가 있으면 `AcquireValueType(id, Enum)`으로 엔진 enum을 찾는다. 없으면: 타입 표기(끝 `?`를 뗀)가 같은 모듈 TYPE 표의 enum 이름이면 Sparks enum이라 Unsupported(f8e — TYPE 표에는 id가 없어 모듈 자기 선언의 이름으로 본다, 엔진 타입을 이름으로 찾는 것이 아니다), 그 밖은 NotFound. `targetId`가 있는데 수 표기면(enum 아님 — 손으로 만든 CLAS) InvalidArgument. Flags enum은 Sparks에 노출되지 않지만(SparksBinding B4) case 번호 대응이 성립하지 않으므로 방어적으로 Unsupported다.
  - 엔진 필드: `E`는 `{Enum, id}`, `E?`는 `{Optional}` + element `{Enum, id}`. 함수표는 `MakeErasedExternalFieldOps()` + host 연산, `valueNativeType` = `ErasedValueNativeType()`.
  - load: VM case 번호(EI2c2 — Hidden을 뺀 case 순번) → FieldValue{Enum, id, 값 = enumerator 값}(host의 enum 대응 `FromScalars`를 공용으로 쓴다). `E?`는 [있음, case](없음은 모든 slot 0 — f8a2 표지 규칙), 없음은 `present = false`(type은 enum id).
  - prepareStore: 상자 kind가 Enum이고 type이 필드 enum이어야 한다(아니면 원인 로그 뒤 TypeMismatch). enumerator 값 → case 번호(`ScalarsOf` — Hidden이거나 선언 안 된 값은 원인 로그 뒤 InvalidArgument, 값 유지). `E?`의 present = false는 [0, 0].
  - Hidden 값의 로드(리뷰 반영 — 결정): 선언된 Hidden enumerator는 decode 1단계(선언 여부)를 지나 2단계 prepare에서 거부되므로 그 객체의 로드가 실패한다. 이를 의도로 둔다 — 스크립트 필드에 Hidden 값은 엔진 쓰기가 막으므로 저장 데이터에 생기는 경우는 enumerator가 나중에 Hidden이 된 데이터 이전뿐이고, 조용히 다른 case로 바꾸지 않는다(no silent fallback). 원인 로그(필드·enum·값)로 알리고, 이전은 enum 쪽의 값 이전(재지정)으로 한다. NeedsInit 0 값은 `E`는 case 0(첫 비Hidden enumerator), `E?`는 없음이라 유효하다.
  - 시험: 엔진 enum `E`·`E?` 스크립트 필드 등록(형식·대상), 캡처 기본값(enumerator 값으로 읽힘), 엔진 쓰기 → VM case, VM 쓰기 → 엔진 enumerator, Hidden enumerator 쓰기 거부(값 유지)와 Hidden 값을 담은 그래프 로드 실패·원인 로그, 선언 안 된 값 거부, 그래프 왕복, 레코드 대조, 수 필드의 `targetId` 거부(손으로 만든 CLAS), Flags enum 대상 거부, Sparks enum 필드는 f8e Unsupported 문구, 분리 상자 경로(대입 묶음 또는 PathDetach·PathAttach).
- **EI2f8b 구현(개정 45):**
  - ScriptClasses.cpp: 등록의 enum 분기(Scalar 1·2 slot + `targetId` — 수 표기면 InvalidArgument, 엔진 enum 아님이면 같은 모듈 TYPE 표 enum 이름은 Unsupported(f8e)·그 밖 NotFound, Flags enum Unsupported), `LoadEnum`·`PrepareEnum`·`EnumOps`(형식 지움 상자 위), `ScriptFieldRecord::value`. ScriptHost `ScalarsOf`·`FromScalars`·`MaxValueSlots`를 public으로(객체 밖 연산이 enum 대응을 공용으로 쓴다).
  - 컴파일러 BcClasses.cpp: enum 필드(`E`·`E?` — Sparks enum·엔진 enum 기호)의 `targetId`, Sparks enum 필드의 enum은 TYPE 표에 늘 싣는다(참조가 없어도 — f8e가 case 표를 쓴다, Codegen Objects golden에 `type1 = enum Mode`). verifier: `targetId`를 Scalar 1·2 slot에도 허용.
  - 시험: ScriptFieldTypeTests `EnumFields`(등록 형식·대상, 캡처 enumerator 값(Bias −2), 엔진 쓰기 → VM case(폭 uint8·int32), Hidden 거부·값 유지·원인 로그, `E?` VM 쓰기·엔진 없음 쓰기, 분리 상자 경로, 그래프 왕복, 손으로 만든 CLAS의 수 필드 targetId 거부, Sparks enum Unsupported), SparksStableIdTests(문자열 필드 targetId 거부로 바꿈).
  - 남은 시험: Hidden 값을 담은 그래프 로드 실패(저장 데이터를 손으로 만들어야 한다), Flags enum 대상 거부(binding schema가 Flags enum을 노출하지 않아 손으로 만든 CLAS·등록이 필요), 표지 위반 `E?` load.
- **EI2f8c 설계(엔진 struct 스크립트 필드 — 개정 46):**
  - 기반: ExternalFieldStorage XF6(XF-D16 형식 지움 struct 상자).
  - 대상 TypeId: struct 필드(`S` — Buf 1 slot struct 버퍼)에도 CLAS `targetId`를 싣는다(엔진 struct는 schema id, Sparks struct는 manifest TypeId — f8e). verifier는 `targetId`를 Buf 1 slot에도 허용한다(문자열 필드는 host가 거부 — 수 필드와 같다). host는 Buf 1 slot + `targetId`면 `AcquireValueType(id, Struct)`·`StructLayoutIndex`(host 배치)로 엔진 struct를 찾는다. 수학 미러 struct는 f8a(Scalar)라 여기 오지 않는다. 같은 모듈 TYPE 표의 struct 이름이면 Unsupported(f8e), 그 밖은 NotFound, 문자열 표기에 대상이 있으면 InvalidArgument, 강한 참조 struct는 Unsupported. 배치 밖 멤버(host 배치가 대응하지 않는 Name·컨테이너·aggregate Optional 멤버 등 — 중첩 포함)가 있는 struct는 Unsupported다(리뷰 반영 — VM이 값을 쥐는 스크립트 필드라 그 멤버는 엔진 쓰기가 prepare에서 버려지고 load에서 기본값으로 돌아온다: 데이터 손실, f5c 엔진 필드의 "숨은 멤버는 엔진 값 유지"가 성립하지 않는다).
  - 엔진 필드: `{Struct, id}`, 함수표는 `MakeErasedStructExternalFieldOps` + host 연산, 값 연산은 `StructValueOps`(host 필드 기록이 struct lease와 함께 쥔다), `valueNativeType` = struct 레코드 native 키.
  - load: 상자(그 struct 기본 생성 값) ← VM 버퍼. ScriptHost의 struct 경로 쓰기를 상자 대상(`PathTarget::Value(lease, view, 상자, allocator)` — 깊이 0)으로 부른다(`WriteStructMembers` — 모양 대조 `StructShapeMatches` 먼저, 어긋나면 원인 로그 뒤 InvalidArgument). VM 버퍼가 null이면(NeedsInit attach의 `$init` 전 구간 — 비 Optional struct는 그 뒤 늘 버퍼다) 상자의 기본 생성 값 그대로다(엔진 기본값 — 무효 값이 아니다). load는 저장된 값의 복원이라 ReadOnly 멤버도 쓴다(리뷰 반영 — `PathTarget::AcceptingReadOnlyWrites`, `WriteStructMembers`의 ReadOnly 건너뜀은 VM → 엔진 필드 쓰기(f5f)에만). 모양 어긋남은 필드 이름을 담은 원인 로그 뒤 load 실패다.
  - prepareStore: 상자 → 그림(`BuildImage` — 같은 상자 대상) → VM 버퍼(`MaterializeImage`)를 prepared에 둔다(instance 메모리 예산 검사 — 넘으면 CapacityExceeded·경고). commit은 Buf 교환, discard는 남은 버퍼 반환(f8a Buf와 같다). 그림 저장소는 쓰고 나서 비운다(`TruncateImages`).
  - ScriptHost 공개 진입(ScriptClasses가 쓴다): 상자 대상의 `StructValueFromBuffer`(쓰기)·`StructBufferFromValue`(만들기) — 내부는 위 함수들.
  - 시험: 엔진 struct `S` 스크립트 필드 등록(형식·대상), 캡처 기본값(멤버 경로 읽기 — 중첩 struct·문자열·Optional 멤버), 엔진 멤버 쓰기 → VM 읽기, VM 쓰기 → Flush → 엔진 읽기, 분리 상자 멤버 경로, 그래프 왕복, 레코드 대조, 거부(문자열 표기의 대상, 강한 참조 struct, Sparks struct f8e 문구), 상속.
  - **f8c2(다음):** `S?`(Buf 1 null = 없음) — 형식 지움 Optional<struct> 상자(Core)가 먼저다.
- **EI2f8c 구현(개정 47):**
  - ScriptClasses.cpp: 등록의 struct 분기(Buf 1 + `targetId` — 문자열 표기 InvalidArgument, 엔진 struct 아님이면 같은 모듈 TYPE struct 이름 Unsupported(f8e)·그 밖 NotFound, `S?` Unsupported(f8c2), 강한 참조 Unsupported, 배치 밖 멤버 Unsupported), `LoadStruct`(상자 대상 `AcceptingReadOnlyWrites` 위 `WriteStructValue` — null 버퍼는 기본 값), `PrepareStruct`(`StructBufferOf` → 예산 검사 → Buf 준비), `StructOps`, `ScriptFieldRecord`의 struct lease·값 연산·칸·배치. `IsModuleType`(enum·struct 공용).
  - ScriptHost: `StructLayoutIndex` public, `LayoutCoversAllMembers`(배치 `complete` + 중첩 재귀), `StructBufferOf`·`WriteStructValue`(공개 진입), `WriteStructMembers`는 대상이 ReadOnly를 허용하면 ReadOnly 멤버도 쓴다.
  - 컴파일러: struct 필드(`S`·`S?` — Buf 1)의 `targetId`, Sparks struct 필드의 struct는 TYPE 표에 늘 싣는다. verifier: `targetId`를 Buf 1 slot에도.
  - 시험: ScriptFieldTypeTests `StructFields`(등록 형식, 캡처 멤버 읽기 — 중첩·문자열 기본값·ReadOnly 캡처 복원, 엔진 멤버 쓰기 → VM, ReadOnly 멤버 엔진 쓰기 거부·값 유지, VM의 ReadOnly 멤버 쓰기 → 엔진 읽기, 분리 상자 중첩 멤버 경로, 그래프 왕복, 상속, 배치 밖 멤버(Name) struct 거부), SparksStableIdTests(수학 필드 targetId 거부로 바꿈).
  - 리뷰 반영: EditorOnly 멤버(스키마 `editorOnlyFieldIds` 또는 flag)가 있는 struct도 배치가 완전하지 않은 것으로 거부한다(에디터 데이터 빌드에만 있는 멤버라 빌드마다 판정·스크립트 필드 집합이 갈리지 않게 — XF-D5 EditorOnly 규칙과 같은 취지).
  - 남은 시험: 강한 참조 struct 거부 문구, 약한 참조 멤버 struct, struct 검증 hook(validateTree) 거부의 값 유지, 예산 초과 CapacityExceeded, Sparks struct f8e 문구, 중첩 struct 안에만 배치 밖 멤버, EditorOnly 멤버 struct 거부, NeedsInit null 버퍼 load.
- **EI2f8c2 설계(`S?` 스크립트 필드 — 개정 48):**
  - 기반: ExternalFieldStorage XF7(XF-D17 형식 지움 Optional<struct> 상자 — 상자가 내부 값 연산을 쥔다).
  - 등록: f8c와 같은 판정(Buf 1 + `targetId`, 엔진 struct·배치 완전·강한 참조 없음)에 타입 표기 끝 `?` → `{Optional}` + element `{Struct, id}`. 함수표는 `MakeErasedOptionalStructExternalFieldOps(slot, struct 값 연산)` + host 연산, `valueNativeType` = struct 레코드 native.
  - load: 상자 `inner`를 채운다. VM 버퍼 null(없음 — `S?`의 VM 없음)이면 상자를 비운다. 있으면 상자에 값을 만들고(`inner->construct`) f8c처럼 `WriteStructValue`(ReadOnly 복원 허용) — 모양 어긋남은 필드 로그 뒤 load 실패.
  - prepareStore: 없음이면 prepared Buf null(교환으로 VM null), 있음이면 `StructBufferOf`(값 대상) → 예산 검사.
  - NeedsInit 0 값(null)은 유효한 없음이다.
  - 시험: `S?` 필드 등록 형식(value Optional·element struct), 캡처 없음·있음, 엔진 Emplace·Reset·멤버 쓰기 → VM, VM 쓰기·지우기 → 엔진, 분리 상자, 그래프 왕복(없음 유지), 상속.
- **EI2f8c2 구현(개정 49):** ScriptClasses.cpp `LoadOptionalStruct`(inner를 늘 채우고 null이면 Reset, 있으면 Emplace 뒤 `WriteStructValue` — ReadOnly 복원)·`PrepareOptionalStruct`(없음은 null 준비)·`OptionalStructOps`, 등록 struct 분기의 `S?`(value Optional·element struct, slot은 공유 Optional<struct> 값 연산). 시험: `StructFields`의 `Spare: Inner?`(등록 형식, 캡처 없음, 엔진 Emplace(기본 값)·멤버 쓰기·Reset ↔ VM, VM 쓰기 → 엔진(문자열 기본값 포함), 그래프 왕복, VM 지우기 → 엔진 없음).
- **EI2f8d 설계(컨테이너 스크립트 필드 — 개정 50):**
  - 기반: ExternalFieldStorage XF8(형식 지움 배열)·XF9(형식 지움 Set·Map). 고정 형식 템플릿으로 원소·키 조합을 모두 내지 않는다(Map 인스턴스 폭증 — 빌드 시간).
  - VM 배치: 컨테이너는 Buf 1 slot(VM 컨테이너 버퍼 — EI2f6과 같은 원소 대응: 수·문자열·enum·Soft·수학·struct·weak 객체). CLAS 타입 표기(`Array<T>`·`Set<T>`·`Map<K, V>`).
  - 대상 TypeId(리뷰 반영 — 처음부터 일반형): 원소·키·값의 enum·struct·객체 TypeId가 필요하고 Map은 둘이다. CLAS 필드의 `targetId` 하나를 늘리지 않고, 형식 11에서 CLAS 필드에 대상 목록(필드마다 0개 이상의 TypeId — 순서: 단일 값·원소·Map 키 → Map 값, 중첩이 생겨도 펼친 순서로 담는다)을 둔다. 기존 `targetId`는 그 목록의 첫 항목으로 옮긴다(하위호환 없음 — Codegen golden 갱신). f8d1에서 이 형식 바꿈을 함께 한다.
  - f8d1(배열): 원소 = 수·문자열·Soft·enum·엔진 struct(수학 미러 포함)·weak 객체(`Array<Actor>` — 엔진 원소 `WeakObjectRef`, 죽은 대상은 null, 대상 클래스는 대상 목록). 엔진 필드 `{Array}` + element. load: VM 배열 버퍼 → 상자(원소마다 — EI2f6의 원소 대응 `ElementValue`·struct 그림 경로를 상자 원소 대상으로), prepare: 상자 → 새 VM 배열 버퍼(예산 검사). 엔진 필드 `maxElements`는 0(무제한)이지만 codec 전역 상한(`MaxArrayElements`)이 있다 — VM 배열이 그보다 길면 저장이 실패하므로 Flush 미리 경고(필드 이름·길이)와 prepare 거부(CapacityExceeded)로 알린다(f8a Color와 같은 성격).
  - 값 없는 엔진 Insert(리뷰 반영): `PathInsertElement`에 값을 주지 않으면 기본 원소가 들어간다. Soft 원소의 기본(null)은 VM `Soft<T>`에 없음이 없고, enum 원소의 기본(정수 0)은 선언되지 않았거나 Hidden일 수 있다 — 그 원소 종류에서 값 없는 Insert는 prepare가 원인 로그 뒤 InvalidArgument로 거부한다(값 유지). struct·수·문자열·weak(null) 원소는 기본 원소가 유효하다.
  - 거부(문구에 단계 이름): 중첩 컨테이너(`Array<Array<int>>` — 엔진 리플렉션이 받지 않는다)는 Unsupported, Text·Name·Tag 원소는 EI5, Sparks enum·struct 원소는 f8e, 배치 밖·EditorOnly 멤버 struct 원소는 f8c와 같다. Optional 원소는 SL이 막는다(타입 인자의 `?`).
  - f8d2(Set·Map): XF9 뒤.
  - 시험(f8d1): 원소 종류별(수·문자열·Soft·enum·struct·수학·weak) 배열 필드 등록·캡처·엔진 원소 읽기·쓰기·Insert(값 있음·값 없음 — Soft·enum 거부)·Remove·Clear ↔ VM, VM 쓰기 → 엔진, 분리 상자, 그래프 왕복과 생성 `Array<T>` 필드와 wire byte 대조, 레코드, 상속, struct 원소 ReadOnly 멤버 load 복원, 큰 배열(상한 경계 — 미리 경고), 원소 대상 거부(중첩·배치 밖 멤버 struct 원소 등).
  - f8d2(Set·Map — XF9 뒤): weak 객체 Set 원소·Map 키는 죽은 대상이 여럿이면 null 키가 겹친다(EI2f6 필수 2번과 같은 문제) — 그때 정한다(거부 또는 건너뜀 + 로그).
- **EI2f8d1 나눔(개정 51 — 구현 착수 때 정함):**
  - 배열은 Map과 달리 조합 폭증이 없다(원소 형식당 인스턴스 하나). 그래서 C++ 형식이 정해진 원소(수 13·문자열·Soft·weak 객체·수학 미러 7)는 기존 `MakeExternalFieldOps<Array<T>, 원소 종류>`를 쓴다(**f8d1a** — codec·경로가 생성 `Array<T>`와 같은 코드라 wire가 구조로 같다, 인스턴스 약 23벌). host 연산은 T별 템플릿으로 VM 컨테이너 버퍼(`NewContainer` — 원소 모양은 EI2f6 `ElementShape`) ↔ `Array<T>` 상자를 바꾼다.
  - C++ 형식이 없는 enum·엔진 struct 원소는 XF8 형식 지움 배열로 한다(**f8d1b**).
  - CLAS 대상 목록(형식 11)은 Map(키·값 대상 둘)이 처음 필요로 하므로 **f8d2**에서 한다. f8d1의 원소 대상(weak 객체 클래스·Soft 에셋 클래스·enum·struct)은 기존 `targetId` 하나로 담는다 — 컴파일러가 `Array<T>`·`Set<T>` 필드(Buf 1 slot)의 T 대상을 싣는다.
  - 엔진 필드 `maxElements`는 0(무제한)이 아니라 codec 상한 `MaxArrayElements`로 둔다(Core 저장의 `count > maxElements` 검사 — 0이면 비어 있지 않은 배열이 모두 거부된다).
- **EI2f8d1a 구현(개정 52):**
  - ScriptClasses.cpp: 등록의 `Array<…>` 분기(Buf 1 — 중첩 Unsupported, 수·문자열·수학은 표기로, 그 밖은 원소 `targetId`로: 엔진 enum·struct·같은 모듈 enum·struct 이름은 Unsupported(f8d1b), 대상 없음 InvalidArgument, 미등록 NotFound, `Soft<A>` 원소는 소프트 참조·객체는 weak), 엔진 필드 `maxElements` = `MaxArrayElements`, `LoadArray<T>`·`PrepareArray<T>`(VM 컨테이너 ↔ `Array<T>` — 원소 모양 EI2f6과 같다, 문자열 원소는 빌려 준 뒤 놓는다, Soft 원소는 null·경로 거부, 수는 유한성 검사, 예산 검사), `ArrayOpsOf<T, Kind>`·`ArrayOpsFor`(23벌, 수학 원소는 원소 native 키).
  - 컴파일러: `Array<T>` 필드의 원소 대상(`Soft<A>`면 A)을 `targetId`로.
  - 구현 중 확인한 것: Core는 단일 값 원소 넣기에 값을 늘 요구한다(`PathInsertElement` — 값 없으면 InvalidArgument) — 설계의 "값 없는 Insert" 걱정은 Core가 이미 막는다(struct 원소는 기본 원소 — f8d1b). VM의 빈 배열 리터럴은 원소 배치 표지가 0이라 원소가 있을 때만 모양을 대조한다. SL은 `@save` 필드에 객체 배열을 두지 못하고 객체 배열의 `Count`를 막는다(죽은 원소 — VM `Array.AliveCount` 빈틈과 같은 문제).
  - 시험: ScriptFieldTypeTests `ArrayFields`(int32·string·vec3·Soft·weak 원소 등록 형식·상한, 레코드, 캡처 원소 읽기(수학 잎 포함), 엔진 쓰기·넣기·빼기 → VM 합, VM Add → 엔진 수, 비우기, Soft 원소 넣기·경로 있는 원소 거부(값 유지), weak 원소 넣기·읽기, 그래프 왕복), ScriptClassTests(거부 예를 `Set<int>`로).
  - 리뷰 반영: interface 대상 원소는 Unsupported(EI2f10 — 단일 객체 필드와 같다), weak 원소의 다른 Registry 객체 원인 로그, Flush 미리 경고에 배열 길이(`MaxArrayElements` 초과)와 Color 원소 범위 밖.
  - 남은 시험: 생성 `Array<T>` 필드와의 wire byte 대조(같은 코드라 구조로 같다 — 확인 시험), 상한 길이 경계·미리 경고, 분리 상자 원소 경로, NeedsInit null 버퍼, 다른 Registry 원소 WrongContext, interface 원소 거부, 상속한 수학 배열. `Array<T>?`(Optional 배열)는 SL 허용 여부를 확인해 단계 이름을 문구에 넣는다.
- **EI2f8d1b 구현(개정 53):** ScriptClasses.cpp 배열 등록의 enum 원소(Flags 거부)·엔진 struct 원소(f8c와 같은 판정 — 강한 참조·배치 밖·EditorOnly 멤버 거부), `LoadErasedArray`(VM case → enumerator `FromScalars`, VM struct 버퍼 → 원소 `WriteStructValue` — ReadOnly 복원)·`PrepareErasedArray`(enumerator → case `ScalarsOf` — Hidden 거부, 원소 → `StructBufferOf`, 컨테이너는 빌려 준 뒤 놓기)·`ErasedArrayOps`. 시험: ScriptFieldTypeTests `ErasedArrayFields`(등록 형식, 레코드, 캡처 enum·struct 원소, enum 원소 쓰기·넣기·빼기 → VM, Hidden 원소 거부·값 유지, struct 원소 멤버 쓰기·기본 원소 넣기 → VM, VM Add → 엔진, 그래프 왕복).
- **EI2f8d2 설계(Set·Map 스크립트 필드 — 개정 54):**
  - **f8d2a Set:** `Set<T>`(Buf 1 slot — VM Set은 원소를 key 자리에 둔다, EI2f6). SL 키 규칙(`TypeFacts::IsEquatable`)은 정수·bool·문자열·Tag·InputAction·Soft·Row·Clock·enum(Sparks·엔진)·객체(엔진·Sparks class·interface)를 받고 실수를 막는다. 지원(리뷰 반영): 정수·bool·문자열·Soft·엔진 enum. 고정 원소(정수·bool·문자열·Soft)는 배열과 같이 기존 `MakeExternalFieldOps<OrderedSet<T>>`(원소당 한 벌 — 생성 codec·경로 그대로)이고 host가 VM Set ↔ `OrderedSet<T>`를 바꾼다. enum 원소는 XF9의 형식 지움 집합이다(f8d2b와 같은 상자 — 키만 있는 Map). 거부(문구에 단계): 객체 키는 Unsupported(엔진 형식은 weak 키인데 죽은 대상이 여럿이면 VM → 엔진에서 null 키가 겹친다 — EI2f6 필수 2와 같은 문제, 죽은 대상 키를 VM에서 걷어 내는 파괴 통지(EI3) 뒤 정한다), Tag·Row·InputAction·Clock 키는 EI5, Sparks enum·class 키는 f8e.
  - **f8d2b Map:** `Map<K, V>`. K × V 조합이 폭증하므로 모두 XF9 형식 지움 Map이다(ExternalFieldStorage 17절 XF-D19). 키는 Set 원소와 같은 종류, 값은 배열 원소와 같은 종류(수·문자열·Soft·weak·enum·엔진 struct·수학 미러).
  - **형식 11(CLAS 대상 두 칸 — 리뷰 반영):** 엔진 필드 모양에서 대상이 가장 많은 것은 Map(키·값)의 둘이다(중첩 컨테이너는 엔진이 받지 않고, Optional은 내부 하나, struct 멤버는 struct 스키마가 준다). 그래서 목록 대신 CLAS 필드에 `valueTargetId`(16 byte — Map 값 대상) 한 칸을 더한다: `targetId`는 단일 값·원소·Map 키, `valueTargetId`는 Map 값이다. verifier는 Map이 아닌 필드의 `valueTargetId`가 0인지 본다(Map 판정은 Buf 1 slot이고 표기가 `Map<`로 시작). 덤프 ` value-target <hex>`, Codegen golden 갱신.
  - **엔진 쪽 성능(기록):** 객체 밖 Map은 키 하나에 접근해도 상자 전체 load다(O(N) — XF8과 같다). 그래서 XF9 상자의 경로 키 찾기는 선형 탐색으로 시작한다(넣은 순서 보존 — OrderedMap과 같다). decode(그래프 로드)의 키 중복 판정은 선형이면 O(N²)이므로 처음부터 해시로 한다(리뷰 반영).
  - **enum 키 표지(리뷰 반영):** 생성 `OrderedMap<E, V>`의 enum 키는 함수표 `keyNativeType`으로 대조된다. 형식 지움 Map은 키 enum이면 `keyNativeType`에도 `ErasedValueNativeType()`을 싣고, `ResolveValueTypes`가 키 enum의 native 대조도 건너뛰며, `IsValidExternalField`에 Map 상자 규칙(키 표지·값 `inner`·값 표지)을 둔다(XF9).
  - **값 없는 넣기(리뷰 반영):** 엔진 `PathInsertKey`가 기본 값을 넣으면 Soft 값은 null, enum 값은 0이 된다 — 그 값 종류에서는 prepare가 원인 로그 뒤 InvalidArgument로 거부한다(배열 원소와 같다). struct 값은 기본 값이 유효하다(ReadOnly 멤버 load 복원·배치 밖 멤버 거부는 f8c 그대로).
  - **Flush 미리 경고:** Set·Map 길이 상한(`MaxArrayElements`)과 Color 값 원소의 범위 밖은 배열과 같이 미리 알린다.
  - 시험: Set(정수·문자열·Soft·enum 원소) 등록·캡처·엔진 Contains·InsertKey·EraseKey·Clear ↔ VM·그래프 왕복, Map(정수·문자열·enum·Soft 키 × 수·문자열·struct·weak 값) 등록·키 읽기·쓰기·넣기(값 없는 Soft·enum 값 거부)·지우기·값 struct 멤버 경로·그래프 왕복, enum 키 등록 대조, 객체 키 거부 문구, 형식 11 verifier 규칙, 생성 `OrderedMap`·`OrderedSet`과 wire byte 대조(키 enum 폭 포함), 큰 Map decode(해시 중복 판정).
- **EI2f8d2a 구현(개정 55):** ScriptClasses.cpp 등록의 `Set<…>` 분기(Buf 1 — 정수·bool·문자열·`Soft<A>`(대상 등록 확인) 원소, 실수는 Unsupported, 엔진 enum은 f8d2b, Sparks enum은 f8e, 객체는 EI3, 그 밖은 EI5 문구), 엔진 필드 value `{Set}`·key 비움·element·`maxElements` = `MaxArrayElements`. `LoadArray<C, T>`·`PrepareArray<C, T>`를 컨테이너(`Array<T>`·`OrderedSet<T>`) 공용으로 바꿨다(Set은 VM 버퍼 종류 Set·원소 모양을 key 자리로 대조, 넣기는 `OrderedSet::Add`, 만들기는 `NewContainer(Set, 값 자리 표지)` — VM이 key 자리로 옮긴다), `SetOpsOf<T, Kind>`·`SetOpsFor`(11벌). 컴파일러는 `Set<T>` 필드에도 원소 `targetId`를 싣는다(BcClasses — 배열과 같은 규칙, verifier는 Buf 1 대상을 이미 허용). 시험: ScriptFieldTypeTests `SetFields`(등록 형식, 캡처 키 순서·Contains, 엔진 InsertKey(있는 키 false)·EraseKey(removed)·Clear → VM, VM Add(같은 키 하나) → 엔진, Soft 원소 빈 캡처, 그래프 왕복 순서 보존), ScriptClassTests의 미지원 컨테이너 예는 `Map<int, int>`로(f8d2b에서 다시 바꾼다). 리뷰 반영: Soft 원소 거부 분류(대상 없음 InvalidArgument, 미등록 NotFound — 배열과 같다), load에서 엔진 같음으로 겹친 Set 원소는 VM 계약 위반이라 원인 로그 뒤 CorruptData(조용히 빼지 않는다), `NewContainer` 실패 원인 로그, Flush 미리 경고의 원소 수 상한을 Set에도. 시험 더함: bool·uint64 원소, 경로 있는 Soft 원소 거부(값 유지), `SetRefusals`(미등록 Soft 대상·엔진 enum f8d2b·Sparks enum f8e·객체 EI3). 남은 시험: 생성 `OrderedSet<T>` 필드와 wire byte 대조(같은 템플릿이라 구조상 같다).
