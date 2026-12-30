# 객체 밖 필드 저장소 설계

기준일: 2026-12-23 · 개정 34 · 상태: XF1–XF9·XF9b·XF10a·XF10b·XF10c·XF10d·XF10e·XF10f·XF11 구현

## 개정 이력

- 개정 34(2026-12-23): 상자의 값 자리 표 `RuntimeExternalFieldOps::member`(32절 — StateTree 13.2절).
- 개정 33(2026-12-12): XF10f 구현(31절 — `GuidKind` 칸 변환, Core 시험 Links·Marks).
- 개정 32(2026-12-12): XF10f 형식 지움 칸의 Guid 키·값·멤버 설계(31절 — ScriptRuntime EI5g5b).
- 개정 31(2026-12-12): XF10e 형식 지움 Set·Map의 ClassRef 키·값(30절 — ScriptRuntime EI5g4d).
- 개정 30(2026-12-11): XF10d 런타임 struct의 ClassRef 단일 값 멤버(29절 — ScriptRuntime EI5g4a).
- 개정 29(2026-12-11): XF9b 형식 지움 Map의 Text 값 칸(28절 — ScriptRuntime EI5b4c2).
- 개정 28(2026-12-07): XF11 구현(27절 "구현에서 정한 점" — 리뷰 반영: present 없는 칸 값은 null, 상속 칸 번호 고정, 칸 필드 Notify·접근 칸 거부, trace 기반 위치 없음 Fatal).
- 개정 27(2026-12-07): XF11 런타임 참조 칸 설계(27절 — ScriptRuntime f9 소유 component 필드, 교차 검토 반영: 저장소 크기 helper·GcType 칸·사슬 배치 고정·revision 대조).
- 개정 26(2026-12-07): XF10c 구현(26절 "구현에서 정한 점"), 리뷰 반영 XF-D32(InstancedStruct 담기 거부·독립 Record 데이터 깊이).
- 개정 25(2026-12-07): XF10c 자기 참조 struct 설계(26절).
- 개정 24(2026-12-07): XF10b 구현(25절).
- 개정 23(2026-12-07): XF10b 상세 설계(24절 — 컨테이너·Optional 멤버는 기존 상자에 위임, 멤버 함수표 문맥, 단일 값 멤버 분리·붙이기).
- 개정 22(2026-12-05): XF10a 구현(23절 — 런타임 struct).
- 개정 21(2026-12-04): XF-D22 생성 문맥 구현(22절 — ScriptRuntime f8e3a).
- 개정 20(2026-12-04): XF10 설계 리뷰 반영(21절 — 재배치 계약, 직접 construct 호출 막기, 값 연산 사본, size·정렬 신고, Atomic 아님, native 키).
- 개정 19(2026-12-04): XF10 설계(21절 — C++ 형식 없는 런타임 struct: 생성 문맥, 자기 서술 저장소, 기본 이미지).
- 개정 18(2026-12-04): XF9 구현(20절).
- 개정 17(2026-12-04): XF9 상세 설계(19절 — 형식 지움 Set·Map 상자 `detail::ErasedMap`, OrderedMap 재사용; 리뷰 반영: weak 값 포함(대상 TypeId는 host가 본다), 칸 정규형, 생성과 다른 규칙 기록).
- 개정 16(2026-12-04): XF8 구현(18절 — 범위는 C++ 형식 없는 enum·struct 원소만, 고정 원소 배열은 기존 템플릿).
- 개정 15(2026-12-04): XF8(형식 지움 배열)·XF9(형식 지움 Set·Map) 설계(17절 — ScriptRuntime EI2f8d; 리뷰 반영: 정책 템플릿 일반화, 원소 종류별 압축 저장, weak 원소, O(N) 한계).
- 개정 14(2026-12-04): XF7 구현(16절).
- 개정 13(2026-12-04): XF7 설계(15절 — XF-D17 형식 지움 Optional<struct> 상자, ScriptRuntime EI2f8c2; 리뷰 반영: 공유 validateTree, 복사·decode의 allocator는 대상 상자의 것, inner가 다른 복사, 관찰 상자 계약, 등록 aggregate 조건).
- 개정 12(2026-12-04): XF6 구현(14절).
- 개정 11(2026-12-04): XF6 설계(13절 — XF-D16 형식 지움 struct 상자: 런타임 TypeId로만 아는 엔진 struct 객체 밖 필드, ScriptRuntime EI2f8c; 리뷰 반영: struct 루트 ReadOnly 허용, 끝 단계 Detach·Attach는 루트 상자 값 연산).
- 개정 10(2026-12-04): XF5 구현(12절).
- 개정 9(2026-12-04): XF5 설계(11절 — XF-D15 형식 지움 단일 값 상자: C++ 형식 없이 런타임 TypeId로만 아는 enum·Optional<enum> 객체 밖 필드, ScriptRuntime EI2f8b; 리뷰 반영: 형식 지움 경로 진입, 교환·생성의 할당 없음, wire·진단 동일성 시험).
- 개정 8(2026-12-02): XF4 리뷰 반영 — XF-D11 대조는 host가 revision마다 한 번(ScriptRuntime SR-D13), reload 기본값 전파·쿠커 표 경계, 시험 추가.
- 개정 7(2026-12-02): XF4 구현(10절) — 레코드는 기존 빌더 그대로(객체 밖 필드의 encode가 원본 모드에서 host 초기값을 읽는다), host가 초기값을 주지 못하면 `FieldEncodeContext::ReportExternalDefaultsUnavailable`로 이유 `ExternalDefaults`(레코드 없는 정상 타입·기억), `generatedFieldCodecs`는 객체 밖 필드를 생성 codec과 같이 센다. XF-D11의 Debug 대조는 C++ 생성자 대조가 아직 없어 그것과 함께 후속.
- 개정 6(2026-12-02): XF3b 구현(9절) — 경로의 객체 밖 분기는 getter·hook 상자 흐름의 일반화(읽기는 상자 경유, 하위 변경은 최상위 hook 상자, staged 최상위 단일 값은 dispatcher), 붙이기는 준비 때 지금 값을 읽어 두고 게시 때 host 확정 뒤 상자와 맞바꾼다(옛 값이 상자에 남는다), decodeValue에 construction·owner 인자(1단계는 host를 부르지 않는다), `detail::MakeExternalFieldOps<T, Target>`(Object/ExternalFieldOps.h). 복제: 지금 객체 복제 API는 없고 패키지 로드는 그래프, spawn은 생성 트랜잭션이라 메모리 복사 경로가 없다.
- 개정 5(2026-12-02): XF3을 XF3a(값 단위 dispatcher)·XF3b(경로·편집)로 나눔, XF3a 구현(8절). 스레드 규칙(XF-D14)은 Registry의 접근 검사가 늘 소유 스레드를 요구해 dispatcher의 Resolve가 WrongThread를 낸다.
- 개정 4(2026-12-02): XF2 구현과 리뷰 반영(7절) — hook은 host instance 수명이라 객체 밖 필드가 없는 클래스도 둘 수 있다(attach·release 함께, context만 금지), 붙음 여부와 새 revision의 hook 유무가 다르면 ReplaceRevision TypeMismatch, attach·release 안의 Registry 호출은 Busy(헤더 명시).
- 개정 3(2026-12-02): XF1 구현과 리뷰 반영(6절) — EditorOnly 거부, bitfield는 path가 비어 자연히 막힘, instance hook 판정은 기반 사슬까지, 상속 객체 밖 필드는 상자 형식(값 ops native 타입)도 같아야, 쓰기 dispatch는 대상 객체 실제 타입의 함수표, XF3 완료 조건에 Required 검사의 staged load.
- 개정 2(2026-12-02): 설계 교차 검증 반영 — 값 단위 칸만 dispatcher로 채우고 경로·상자·게시는 경로 실행기의 명시 분기(XF-D4·XF-D7), store를 준비·확정 두 단계로(CN3b 원자 교환 — XF-D13), attach 표지 bit·staged 생성 attach·host 문맥 수명(XF-D6), 스레드 규칙(XF-D14), ReflectionText를 XF3에, revision 비교는 FieldId 기준·교체는 attach를 다시 부르지 않음(XF-D9), 재컴파일과 레코드 지문(XF-D10), 객체 필드는 약한 참조(XF-D5), 복제 경로 확인(XF3).
- 개정 1(2026-12-02): 첫 설계 — 연동 요구 SE-O3(Docs/Design/SparksEngineIntegration.ko.md 2.2절)의 엔진 몫.

## 1. 목적과 범위

Sparks 클래스의 필드는 C++ 멤버가 아니라 VM instance 저장소에 놓인다. 그 저장소는 bank별 slot이다(Docs/Design/SparksRuntime.ko.md 2절 R2 — Scalar·Ref·Buf로, 엔진 메모리 배치가 아니다). SL 18절의 결정("Sparks 필드의 저장소는 VM이 가진다")이다. 그래도 엔진에는 런타임 등록 schema의 필드로 보여 다음에 참여해야 한다(SL 10.1절).
- 리플렉션 읽기·쓰기와 경로 연산
- 패키지 저장·로드
- prefab override
- 변경 통지(Changed)
- undo·Interactive 편집
- 텍스트 편집(Inspector·asset-set)
- 클래스 기본값 레코드

지금 필드 접근은 전부 "객체 주소 + 생성 thunk" 모양이라 두 가지가 막힌다.
- `RuntimeFieldOps`의 `read`·`readStaged`·`writeStaged`는 필드별 문맥 인자가 없는 함수 포인터라 객체 밖 저장소를 가리킬 수 없다.
- 경로 실행기는 path thunk로 객체 안 멤버 주소를 찾아 분리·붙이기·게시한다.

이 문서는 그 접근 경로를 객체 밖 저장소로 넓히는 엔진 쪽 규칙을 정한다.

범위 밖:
- host 구현(VM slot ↔ 엔진 값 변환, 타입 등록, 필드 migration) — EI2(`ScriptRuntime`)와 EI6.
- Sparks struct·enum의 런타임 등록. 스크립트가 선언한 struct·enum 형식의 필드는 그 등록이 들어올 때까지 엔진 schema에 낼 수 없다(EI2가 거부 진단을 정한다).
- 스크립트 이벤트(`event`)의 엔진 노출, 소유 component 필드(default subobject — RuntimeClassMetadata L2). 둘 다 5절의 후속이다.

## 2. UE 대응

| UE | Rocks |
|---|---|
| Blueprint 필드: `FProperty`가 UObject 메모리 안(클래스 크기가 늘어남), 레이아웃이 바뀌면 리인스턴싱 | 객체 밖 VM 저장소 — 엔진 부분이 같으면 객체를 다시 만들지 않는다(TypeRevision TR-D5) |
| Verse 필드: `VRestValue`가 UObject 메모리 안(`FVerseDynamicProperty` — `VerseVM/VBPVMDynamicProperty.h`) | 같은 이유로 객체 밖 |
| `FInstancedPropertyBag`(`StructUtils/PropertyBag.h`): 런타임에 만든 schema(`UPropertyBag::GetOrCreateFromDescs`), 값은 별도 메모리, 레이아웃이 바뀌면 `MigrateToNewBagStruct` | 가장 가까운 선례 — 런타임 schema + 객체 밖 값 + migration. 다만 Rocks는 값 메모리를 엔진이 아니라 host(VM)가 가진다 |
| setter·getter 경유 쓰기(`PerformOperationWithSetter`) | 경로 실행기의 setter·getter 분기(ChangeNotification CN-D14·CN-D25) — 이 설계의 객체 밖 분기는 그 일반화다 |

## 3. 결정

- **XF-D1 저장 모드는 실행 정보다.** `RuntimeFieldOps::external`(새 칸 — `const RuntimeExternalFieldOps*`)이 null이 아니면 그 필드는 객체 밖 필드다. schema(`FieldSchema`)에는 flag를 두지 않는다. 저장 위치는 패키지 wire·FieldId·지문·descriptor와 무관하기 때문이다. 조회는 `TypeLease::IsExternalField(index)`다.

- **XF-D2 엔진은 상자로만 주고받는다.** 엔진은 객체 밖 값의 주소를 보지 않는다.
  - host가 `load`로 엔진 형식 값(상자 — 필드 형식 T의 값)을 채운다.
  - 엔진은 `prepareStore`·`commitStore`로 돌려준다(XF-D13). 확정은 교환이라 상자에는 옛 값이 남고 호출자가 버린다(setter 상자와 같다 — CN-D14).
  - `RuntimeExternalFieldOps`가 싣는 상자 연산은 셋이다.
    - 상자 형식 연산: 함수 칸과 같은 `RuntimeParameterOps`(값 ops + FieldValue 변환 — FunctionReflection FD9)
    - 하위 경로(struct 멤버·배열 원소) 진입: `DetachedPathFunction enter`(`DetachedValue::enter_`와 같다)
    - 상자 값 codec: `encodeValue`·`decodeValue`
  - 엔진이 `detail::MakeExternalFieldOps<T>()`로 엔진 형식 T마다 이 연산들을 채워 준다(생성 codec·경로 템플릿 재사용). host는 지원하는 형식마다 인스턴스화한다.

- **XF-D3 문맥과 대상.** 콜백은 `self`(그 `RuntimeExternalFieldOps`)를 받고, 그 안의 `context`(`const void*`)는 host가 소유한 필드 서술자다(session·클래스·bank·slot 위치). 대상은 `ExternalFieldTarget`이며 세 모드 중 하나다.
  - 게시: `registry`+`handle`. 게시된 객체의 읽기·쓰기다.
  - staged: `construction`+`handle`. 공개 전 객체의 로드·override·spawn 값이다.
  - raw: 모든 칸이 null이다. 클래스 기본값 레코드용이며, host는 필드 `context`로 클래스를 알아 초기값을 준다(XF-D10).

  콜백은 noexcept이고 Registry 잠금 밖에서 불린다. 재진입 규칙은 getter·setter와 같다.
  - `load`: 읽기 Borrow(또는 staged 접근)와 encode 고정 아래.
  - `prepareStore`: 같은 조건 아래. 할당은 여기서 한다.
  - `commitStore`: 쓰기 Borrow 또는 묶음 게시 안. 실패하지 않는다.
  - 그 객체의 Registry 쓰기 재진입은 Busy다.

- **XF-D4 값 단위 칸은 dispatcher, 경로·상자는 명시 분기.** 혼합 방식이다.
  - **값 단위 칸:** `read`·`write`·`readStaged`·`writeStaged`·`encode`·`decode`.
    - 객체 밖 필드의 함수표는 이 칸을 비운다(채워 있으면 InvalidArgument).
    - 등록이 이 칸을 엔진 dispatcher(`detail::ExternalRead` 등 — `self.external`로 상자 연산을 부른다)로 채운다.
    - 그래서 이 칸을 부르는 기존 호출자는 바뀌지 않는다: 변경 비교(`RuntimeTypeOps.cpp`의 같은 값 판정), 범용 codec, 그래프 저장·로드, `FindChangedFields`.
    - 이를 위해 `read`·`readStaged`·`writeStaged`에 `const RuntimeFieldOps& self` 인자를 더한다(`encode`·`decode`·`path`와 같은 모양). `FieldWriteOperation`은 묶을 때 그 필드 함수표를 기억한다.
    - 하위호환은 두지 않는다. 생성 템플릿과 수동 함수표를 같은 커밋에서 바꾼다.
  - **경로·상자·게시 칸:** `path`·`storage`·`setter`·`getter`.
    - 객체 밖 필드에서 비어 있어야 하고 등록도 채우지 않는다. setter·getter는 `(Object&, …)` 모양이라 필드 문맥도 handle도 없으므로 시그니처를 늘리지 않는다.
    - 경로 실행기가 "객체 밖 최상위 필드" 분기를 setter·getter 분기와 같은 자리에 둔다(XF-D7).

- **XF-D5 허용 형식.** 객체 밖 필드에 다음은 둘 수 없다(InvalidArgument).
  - Registry 참조를 담는 형식: 강한 `ObjectReference`, ObjectRefArray·ObjectRefMap, 강한 참조를 품은 struct. 스크립트 상태는 GC root가 아니고 객체 참조는 약한 handle이다(SL 00 KeyDecisions, 4.1절). 그래서 trace·참조 위치 표·클러스터 장부는 객체 밖 필드를 보지 않는다.
  - `FieldKind::Event`(값 필드 연산표로 — 이벤트 필드는 `RuntimeFieldOps`가 없다, ED15). 객체 밖 이벤트는 `context`가 있는 `RuntimeEventOps`(host 연산표 — EventReflection ED16 개정 11, ScriptRuntime 13장 d2-D4)로 등록한다. 등록 규칙(연산표 수·순서 — 상속 포함)은 생성 이벤트와 같다.
  - EditorOnly — 에디터 데이터 빌드와 게임 빌드의 host 필드 집합이 갈린다. SL이 편집 전용 스크립트 필드를 정할 때까지 거부한다.
  - bitfield — FieldSchema에 표지가 없는 C++ 멤버 성질이다. 객체 밖 필드는 path 등 객체 안 칸이 비어야 하므로 자연히 막힌다.

  약한·Soft 참조, ClassRef, 값 struct, 배열·Map·Set, Optional은 허용한다. 단 host가 그 형식의 `MakeExternalFieldOps<T>`를 줄 수 있어야 한다.

  Sparks의 객체 필드(`@edit var Target: Actor?`)는 엔진 schema에서 WeakObjectReference다. SL 4.1절 표와 같다. 같은 prefab 안 참조는 prefab 저장 단위 안의 약한 참조로 보존되고(Prefab D12), non-null 검사는 Sparks 쿡·spawn 검증이 한다. 소유 component 필드(`let PickupRange = SphereCollider(...)`)는 엔진 표현이 소유 subobject `ObjectRef`라 객체 밖 필드가 될 수 없다. default subobject 도입(L2) 때 객체 안 선언 subobject로 다룬다(5절).

- **XF-D6 인스턴스 수명 hook.** `RuntimeTypeOps::externalInstance`(새 칸 — `context`·`attach`·`release`)를 둔다. hook은 host instance의 수명이다 — attach·release는 함께 두고(한쪽만·context만은 InvalidArgument), 사슬에 객체 밖 필드가 있는 구체 클래스는 둘 다 필수다. 객체 밖 필드가 없는 클래스도 둘 수 있다(필드 없는 스크립트 클래스에도 VM instance가 붙는다 — 개정 4). 사슬의 객체 밖 필드는 모두 한 VM instance에 있으므로, 가장 파생된 레코드의 hook 하나만 부른다.
  - **attach(self, handle, Object&):**
    - 부르는 곳: 슬롯 생성 helper의 native 생성자 직후. 공개 Create와 staged 생성(ConstructionContext)이 함께 지나는 자리이고, 선언 subobject·기본값·decode보다 먼저다.
    - host가 할 일: instance 저장소를 만들고 필드 초기값을 채운다.
    - 성공하면 슬롯의 `externalAttached` bit를 켠다(hot byte 여유 — RO1 표지와 같은 자리).
    - 실패하면 그 생성이 실패하고 객체는 소멸한다. bit가 꺼져 있어 release는 불리지 않는다.
  - **release(self, handle):**
    - 모든 소멸이 지나는 `DestroyReclaimed`(Rollback `FinishReclaim`·GC 회수·Registry 종료)에서, bit가 켜진 객체만 `ops.destroy` 직전에 정확히 1회 부른다.
    - 순서: 회수 관찰자 `NotifyReclaimed`(RO1) → 통지 상태 반환 → release → destroy. 관찰자가 VM instance를 Detach하는 동안 저장소를 아직 읽을 수 있어야 하기 때문이다.
  - **host 문맥 수명:** host 문맥(VM session·필드 서술자)은 그것을 쓰는 Registry보다 오래 산다. Registry 종료의 회수가 release를 부르기 때문이다(ReclaimObserver RO-D3과 같은 규칙).

- **XF-D7 경로 대응(어느 함수가 어느 분기로 가는가).** 경로 실행기에 커서 함수 둘을 새로 둔다.
  - `DetachExternal`: 상자를 `load`로 채운다. 진입 함수·필드 스키마·형식은 `RuntimeExternalFieldOps`와 필드 프레임에서 가져온다.
  - `CommitExternal`: 상자 값 트리 검증 → 변경 표지 대조 → `prepareStore` → `commitStore` → 변경 표지·Changed.

  | 호출 | 객체 밖 최상위 필드의 처리 |
  |---|---|
  | 최상위 단일 값 read(FieldValue) — 등록된 `read` | dispatcher: 상자 → `load` → `slot.read` |
  | 최상위 단일 값 write — 등록된 `write` | dispatcher: `slot.write`(검증·변환) → 상자 → `CommitExternal`과 같은 꼬리 |
  | 경로 읽기(게시) — 하위 멤버·원소, struct 보기 | getter 분기와 같은 자리: `DetachExternal` → 상자 위 읽기 |
  | 경로 변경(게시) — 하위 멤버·원소 대입·삽입·삭제 | setter 분기와 같은 자리: `DetachExternal` → 상자 위 연산 → `CommitExternal` |
  | 경로 변경(staged — 로드 뒤 적용·prefab override·spawn 값, PropertyPathStaging) | 같은 분기, 대상이 staged. 지금 setter 필드가 staged에서 메모리 경로로 가는 것과 달리, 객체 밖 필드는 늘 상자 경로다 |
  | Detach(`CaptureUndoValue`·`DetachStartValues`·텍스트 상자) | `DetachExternal`(SkipGetter는 객체 밖 필드에 뜻이 없다 — 늘 load) |
  | Attach(`PathPrepareAttach`·`PreparedAttach::Publish` — CN3b `SwapTarget`, ReflectionText 대입 묶음의 게시, 클래스 기본값 되돌리기) | 준비 단계에서 `prepareStore`, 게시(묶음 게시 안 실패 없는 단계)에서 `commitStore`(XF-D13) |
  | `PathCommitThroughSetter`(텍스트 대입의 setter 필드) | 객체 밖 필드는 `CommitExternal` |
  | 그래프·패키지 encode — 등록된 `encode` | dispatcher: `load` → `encodeValue`(raw 대상이면 XF-D10) |
  | decode 1단계(검증) | dispatcher: 임시 상자에 `decodeValue`(게시 없음) |
  | decode 2단계 | dispatcher: `decodeValue` → staged `prepareStore`·`commitStore` |
  | `storage` 멤버 찾기(CN-D10) | 해당 없음 — Registry 참조·컨테이너 API가 객체 밖 값을 만지지 않는다 |
  | trace·참조 위치 표·클러스터 | 해당 없음(XF-D5) |

  게시된 객체 쓰기의 Changed와 변경 표지(`MutationStamp`)는 엔진이 `commitStore` 뒤 객체 안 필드 쓰기와 같은 자리에서 낸다. VM이 자기 필드를 직접 쓰는 `SETF`는 엔진을 거치지 않으므로, host가 그 필드가 Notify면 `ObjectRegistry::Notify`를 부른다(EI2).

  편집 hook(BeforeEdit·AfterEdit·CanEdit)은 객체 단위라 이 분기와 무관하게 그대로 돈다.

- **XF-D8 객체 밖 값의 같음.** 변경 비교(같은 값 쓰기는 통지 없음)와 A5b 차이 쓰기는 상자 값으로 한다. 단일 값은 dispatcher `read`로 얻은 FieldValue 비교, aggregate는 `encodeValue` wire byte 비교다(A5b와 같은 규칙).

- **XF-D9 revision 교체.**
  - **비교 범위:** `TypeLease::HasSameObjectLayout`은 객체 안 필드만 비교한다. schema 색인이 아니라 FieldId 순으로 짝지어 flag·값 형식·값 ops를 대조한다. 객체 밖 필드가 사이에 끼면 색인이 revision마다 밀리기 때문이다. 객체 밖 필드 집합은 revision 사이에 달라도 된다. 그래서 TypeRevision TR-D5의 "필드 표가 같아야 교체"가 "객체 안 필드가 같아야 교체"가 된다(TypeRevision 개정 4).
  - **attach는 다시 부르지 않는다:** 교체는 attach를 다시 부르지 않는다. 그래서 붙은 객체(`externalAttached`)는 release hook이 있는 revision으로만, 붙지 않은 객체는 hook 없는 revision으로만 바꾼다(다르면 TypeMismatch — 개정 4). 새 revision에 추가된 객체 밖 필드의 값은 host migration(SparksReload R2)이 채운다. 통지 재매김은 대상 ID 기준이라 객체 밖 Notify 필드의 추가·삭제도 맞게 처리된다.
  - **교체 뒤 release·문맥:** 교체 뒤 release는 그때의 revision의 hook을 부른다. 옛 revision의 `context`는 그 revision이 retire될 때까지 산다. lease가 함수표를 쥐고 host는 그 동안 문맥을 유지한다.
  - **undo·Interactive 상자:** 옛 revision lease를 쥔 undo·Interactive 상자는 TR2와 같다. host가 reload 경계에서 지우거나 옮긴다.

- **XF-D10 클래스 기본값 레코드 합성.** Sparks 클래스의 레코드 값은 다음을 합친 것이다(RuntimeClassMetadata '클래스 기본값 결정' — base 생성자 결과 + 필드 초기값 덮기).
  - 객체 안 필드: 가장 가까운 C++ base 생성자 결과(지금 경로 — 원본 모드 encode).
  - 객체 밖 필드: raw 대상의 `load`(host가 컴파일된 상수 초기값을 준다) → `encodeValue`.

  분류(`ClassifyClassDefaults`)는 객체 밖 필드의 encode를 생성 codec과 같이 취급한다. 엔진 dispatcher가 원본 모드를 지원하기 때문이다.

  초기값이 상수식이 아니어서 host가 raw 값을 줄 수 없으면 `load`가 Unsupported를 돌려준다. 그 경우는 다음과 같이 처리한다.
  - 레코드는 새 이유 `ExternalDefaults`로 "레코드 없음"이 된다.
  - 이 이유는 기억되는 결정적 실패다(`IsRememberedClassDefaultsFailure`).

  참조 기본값 규칙(null만 — L2 전)은 그대로다.

  raw `load`는 쿠커 등 소유 스레드가 아닌 곳에서도 불린다. 그래서 host는 raw 값을 불변 컴파일 결과에서만 준다(스레드 무관).

  스크립트를 재컴파일해 초기값이 바뀌면 레코드와 그 지문(쿡 키)도 바뀐다. 이것은 의도다.

- **XF-D11 attach의 초기값과 레코드의 관계.** attach가 채우는 초기값과 raw `load`가 주는 값은 같은 컴파일 결과에서 나와야 한다. 그래야 생성 직후 객체가 레코드와 같다. C++ 타입은 레코드가 곧 생성자 결과라 어긋날 수 없지만, 객체 밖 필드는 두 host 경로(attach·raw load)에서 나오므로 어긋나면 차이 저장이 레코드와 같은 값을 생략하고 로드가 attach 초기값으로 두어 값이 조용히 바뀐다. 그래서 host가 revision마다 첫 객체 생성 뒤 한 번 `FindChangedFields`로 객체 밖 필드를 레코드와 대조하고, 다르면 원인 로그와 함께 계약 위반으로 멈춘다(ScriptRuntime SR-D13 — EI2 착수 조건). 엔진 시험은 그 대조가 차이를 잡는지 본다(개정 8).

- **XF-D12 시험 host.** 엔진 시험은 가짜 host(handle → 필드별 값 map, 호출 횟수·순서 기록, 실패 주입)를 쓴다. VM 없이 수명·접근·저장·레코드를 결정적으로 단언한다.

- **XF-D13 store는 준비·확정 두 단계다.**
  - **두 콜백:**
    - `prepareStore(self, target, box, PreparedExternalStore&)`: 상자 값을 host 표현으로 바꿀 준비를 한다. 할당·변환·검사를 하며 실패할 수 있다.
    - `commitStore(self, PreparedExternalStore&)`: 준비한 값을 저장소에 넣는다. 교환이며 실패하지 않는다. 준비를 버릴 때는 `discardStore`를 부른다.
  - **CN3b `SwapTarget`:** 객체 단위 원자 교환(CN-D28 — `restored`·Partial 계약)은 "준비가 모두 성공하면 묶음 게시 안에서 실패 없는 교환"이다. 객체 밖 필드가 섞여도 준비 단계에서 `prepareStore`를 마치고 묶음 게시 안에서 `commitStore`만 부르므로 계약이 그대로 선다. 단일 쓰기는 두 단계를 바로 잇는다.
  - **PreparedExternalStore:** 엔진이 소유한 작은 고정 저장소이며 host가 해석한다. 크기 상한은 이름 있는 상수이고, 넘는 준비는 host가 자기 할당으로 가리킨다.

- **XF-D14 스레드 규칙.**
  - 게시·staged 대상의 host 콜백은 소유 스레드에서만 부른다. host 저장소는 Registry 잠금과 무관한 host 자료이기 때문이다.
  - 객체 밖 필드가 있는 객체의 encode(그래프·패키지 저장)·`FindChangedFields`·텍스트 export·경로 읽기를 다른 스레드에서 부르면 WrongThread다. encode 고정은 다른 스레드의 읽기를 허용하는 장치지만 객체 밖 필드에는 적용하지 않는다.
  - 쿠커와 비동기 저장 경로가 이 규칙을 지키는지 XF3에서 확인한다. World 객체 저장은 소유 스레드다. 쿠커는 패키지를 로드한 자기 Registry의 소유 스레드다.
  - raw 대상은 예외다(XF-D10).

## 4. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| XF1 등록 | `RuntimeExternalFieldOps`·`PreparedExternalStore`, `RuntimeTypeOps::externalInstance`, `read`·`readStaged`·`writeStaged` self 인자(생성 템플릿·수동 함수표·시험 함께), 등록 검증(XF-D4·D5·D6), 값 단위 dispatcher 채우기(본체는 Unsupported 자리), `TypeLease::IsExternalField`, `HasSameObjectLayout` 개정(XF-D9), `detail::MakeExternalFieldOps<T>` | 등록 수락·거부 시험, 기존 시험 전부 통과 |
| XF2 수명 | `externalAttached` bit, 슬롯 생성 helper의 attach(공개·staged), `DestroyReclaimed`의 release, 관찰자 순서 | attach 실패 rollback(release 없음)·staged 생성 attach·Rollback release 1회·GC 회수·종료 release·관찰자 → release 순서 시험 |
| XF3a 값 단위 | dispatcher 본체(read·write·readStaged·writeStaged·encode·decode — 상자·host load·두 단계 store), 변경 표지(쓰기 Borrow)·Changed·같은 값 무통지(FieldWriteOperation 경유), 스레드 규칙(Resolve의 소유 스레드 검사) | 가짜 host로 게시 읽기·쓰기, 값 검증이 host보다 먼저, 통지·같은 값 무통지, staged 쓰기·읽기와 공개, prepare 실패 시 값 불변 |
| XF3b 경로·편집 | 경로 실행기 분기(`DetachExternal`·`CommitExternal` — 게시·staged·Detach·Attach·`PathCommitThroughSetter`), CN3b 교환의 두 단계 store, ReflectionText 대입·export, `detail::MakeExternalFieldOps<T>`(엔진 형식 codec·경로 진입), 복제 경로(spawn·prefab 인스턴스·Duplicate)가 그래프 encode·decode를 지나는지 확인 | 게시 하위 경로(struct 멤버·배열 원소), staged 로드·prefab override, undo·Interactive Cancel, 텍스트 대입·export, 그래프 왕복, Required 객체 밖 필드의 생성 끝 검사(staged load), revision 교체 뒤 객체 밖 필드 추가·삭제와 통지 재매김 시험 |
| XF4 레코드 | raw 대상 load, 분류의 객체 밖 필드 취급, `ExternalDefaults` 이유(기억되는 실패), A5b 차이 쓰기, Debug 대조(XF-D11) | 레코드·차이 저장·기억 시험 |

host 연결(실제 VM 저장소·등록)은 EI2다. reload 경계의 교체·migration은 EI6(TypeRevision TR3)이다.

## 5. 후속

- 스크립트 이벤트의 엔진 노출: 객체 밖 Event 필드. VM 이벤트 표를 엔진 `MulticastDelegate` 형태로 보이게 할지는 EI3 연결 규칙과 함께 정한다.
- 소유 component 필드: default subobject 도입(RuntimeClassMetadata L2)과 함께 객체 안 선언 subobject로 다룬다.
- Sparks struct·enum 런타임 등록(스크립트 선언 형식의 객체 밖 필드).

## 6. 구현(XF1)

- **RuntimeTypeOps.h:** `ExternalFieldTarget`·`PreparedExternalStore`(64 byte, 16 정렬 — `PreparedExternalStoreBytes`)·`RuntimeExternalFieldOps`·`RuntimeExternalInstanceOps`, `RuntimeFieldOps::external`(끝 칸 — 생성 코드의 위치 초기화가 그대로다), `read`·`writeStaged`·`readStaged`의 self 인자와 편의 멤버 `Read`·`WriteStaged`·`ReadStaged`, `FieldWriteOperation::Bind`의 self, `RuntimeTypeOps::externalInstance`.
- **등록(TypeRegistryRegister.cpp·새 ExternalFields.cpp):** `IsValidExternalField`(객체 안 칸 전부 비어 있음 — apply 포함, host 연산 갖춤, 단일 값은 slot 변환·aggregate는 변환 없음과 enter, 강한 참조·Event·EditorOnly 거부), struct 대상 강한 참조 검사를 객체 밖 필드에도, completeFieldLayout codec 판정에 객체 밖 필드 포함, instance hook 규칙(자기 함수표 + 기반 사슬, Abstract는 hook 없이 허용, 사슬에 객체 밖 필드가 없으면 hook·context 금지), 상속 필드의 저장 모드와 상자 형식 동일(TypeMismatch), 등록된 복사본의 값 단위 칸을 dispatcher로(`BindExternalDispatch` — 본체는 XF3까지 Unsupported).
- **쓰기(RuntimeTypeOps.cpp):** `FieldWriteOperation`이 객체 밖 필드면 검증·통지 비교는 그대로 하고 callback 자리에서 대상 객체 실제 타입 함수표의 dispatcher(`detail::ExternalWrite`)를 부른다.
- **TypeLease:** `IsExternalField`, `HasSameObjectLayout`이 객체 안 필드만 FieldId로 짝지어 비교(`SameInObjectFields` — 서술이 하나라도 다르면 교체 거부, R3).
- **생성 코드:** 메타 컴파일러 read·writeStaged lambda와 bitfield 템플릿에 self 인자. 시험 수동 함수표·UiWidget `WidgetTemplate.cpp` 호출을 편의 멤버로.
- **시험:** `ExternalFieldRegistrationTests.cpp` — 등록·dispatcher 채움·IsExternalField·지금은 Unsupported인 읽기·쓰기, 거부 사례, 파생의 저장 모드·상자 형식, hook 사슬 규칙, 쓰기 검증 순서, revision 비교.

## 7. 구현(XF2)

- **슬롯 표지:** `externalAttached`(hot byte의 bit — 소유 스레드만 쓴다, 남은 여유 세 bit).
- **attach(ObjectRegistryCreate.cpp `CreatePending`):** native 생성자·기반 위치 기록·참조 위치 표 뒤, 처리 표시 아래·잠금 밖에서 부른다. 성공하면 표지를 켠다. 실패하면 `RetirePendingLocked`(Rollback 본문에서 뺀 helper — 클러스터 지정·Retired·이름 색인·부모 고리)로 그 슬롯을 되돌리고 `FinishReclaim`한 뒤 실패를 돌려준다(새 객체가 회수 불가면 Fatal). ConstructionContext는 그 실패로 트랜잭션을 실패로 고정한다.
- **release(ObjectRegistryGcReclaim.cpp `DestroyReclaimed`):** 회수 관찰자 → 통지 상태 반환 뒤, destroy 직전에 표지가 켜진 객체만 부르고 표지를 끈다. hook은 회수 lease(그때의 revision)의 것이다. GC·Discard·Rollback·Shutdown·Registry 소멸이 모두 이 함수를 지난다. 시간 한도로 미뤄진 회수는 다음 회수에서 한 번 부른다.
- **ReplaceRevision:** 붙음 여부와 새 revision의 release 유무가 다르면 TypeMismatch.
- **시험:** `ExternalInstanceLifecycleTests.cpp` — 회수 순서(관찰자 → release → 소멸자), 다시 수집해도 한 번, attach 실패(release 없음·소멸자 돎·슬롯 재사용), 같은 부모·이름 재생성과 상태 계수, 트랜잭션 안 둘째 attach 실패(첫 객체만 release), attach 안 Registry 호출 Busy, Rollback·Shutdown·Registry 소멸 release, revision 교체 두 방향.
- **시험하지 않은 것:** 클러스터를 켠 Registry의 attach 실패(가입 지정 해제 — Rollback과 같은 helper), 시간 한도로 미뤄진 회수의 release(같은 함수 경로).

## 8. 구현(XF3a)

- **dispatcher(ExternalFields.cpp):** 상자(`ExternalBox` — 64 byte·16 정렬 안이면 내장, 넘으면 allocator)를 slot 값 ops로 만들고 소멸한다. read는 읽기 Borrow·encode 고정 아래 load → slot read. write는 쓰기 Borrow(encode 고정 중이면 Busy, 변경 표지를 올림) 아래 slot write(값 변환·검사) → prepareStore → commitStore. readStaged·writeStaged는 staged 객체(`ConstructionContext::Get`·`GetForWrite`)로 같은 흐름. encode는 원본(레코드 — scratch allocator, handle null)·staged·게시 대상 중 하나로 load → encodeValue. decode 1단계는 임시 상자에 decodeValue, 2단계는 staged 객체에 두 단계 store.
- **리뷰 반영:** 게시 쓰기는 쓰기 Borrow 뒤 encode 고정을 쥐고 변환·준비·확정한다(할당 콜백·host 준비 안의 같은 객체 쓰기는 Busy — 생성 쓰기와 같다, 상자 소멸은 고정 밖). read는 게시 전, write는 확정 전에 owner 생존을 다시 보고(실패하면 discardStore). staged 쓰기의 weak 참조 칸은 트랜잭션 인지 변환(`RuntimeParameterOps::writeStaged` — `detail::ValidateStagedWeakTarget`, 그 트랜잭션의 공개 전 대상도 받는다). staged encode는 대상 객체를 먼저 확인한다. 헤더에 상자 보관 금지·실패한 준비는 거둘 것이 없음을 적었다.
- **통지·같은 값:** 게시 쓰기는 FieldWriteOperation이 dispatcher를 부르므로 객체 안 쓰기와 같은 자리에서 Notify 필드 통지와 같은 값 무통지(등록된 read로 비교)가 된다.
- **시험:** `ExternalFieldAccessTests.cpp` — 가짜 host(handle별 int32, attach 초기값 5) 게시 읽기·쓰기·형식 검증·통지·같은 값 무통지, prepare 실패 시 값 불변·확정 없음, staged 쓰기·읽기와 공개 뒤 읽기, host 준비 안의 같은 객체 쓰기 Busy, 같은 트랜잭션 공개 전 객체를 가리키는 weak 객체 밖 필드의 staged 쓰기·공개 뒤 읽기.
- **시험하지 않은 것:** encode·decode 왕복·decode 단계별 host 호출(엔진 형식 codec helper와 함께 XF3b), Required 검사의 staged load(XF3b), 64 byte를 넘는 상자(allocator 경로), 할당 중 파괴 요청(read 미게시·write discard).

## 9. 구현(XF3b)

- **경로 실행기(PropertyPathRunner.cpp):** 최상위 단계 가용성에 객체 밖 필드(path 없이). 객체(게시·staged) 시작 위치의 읽기는 getter 경유처럼 최상위 값을 상자로 분리해 같은 연산을 상자에 한다(`PathCursor::externalRead_` — InstancedStruct 단계 해석 포함). staged 객체의 최상위 단일 값 읽기·쓰기는 등록된 dispatcher(`RunTopStagedExternal` — readStaged·writeStaged). 하위 변경(게시·staged)은 최상위 hook 상자(hook 0 — setter 없는 getter 필드와 같은 자리)라 분리 → 상자 위 연산·검증 → 붙이기다. 최상위 하나의 Detach·Attach는 생성 thunk 대신 `DetachExternal`·`AttachExternal`.
- **분리·붙이기(PropertyPathDetached.cpp):** `DetachValue`가 객체 밖 최상위 필드면 host load로 상자를 채운다(SkipGetter와 무관 — 원래 자리가 없다). `AttachExternal`은 상자 형식 대조, 지금 값 사본 load(상자 allocator), 상자 값의 prepareStore를 `PreparedAttach`에 둔다. 게시(묶음 게시 안 — `ObjectBatchPublish::PublishExternal`이 변경 표지를 올리게 기록, 또는 staged)는 commitStore 뒤 사본과 상자를 맞바꿔 옛 값을 상자에 남긴다(undo의 redo 값). 게시하지 않은 준비는 소멸자가 discardStore, 사본은 소멸자가 반환한다.
- **FieldWriteOperation:** bool 변환이 등록된 객체 밖 필드에도 참이다(최상위 단일 값 쓰기 가용성). 게시 객체의 최상위 단일 값 경로 쓰기는 hook 상자보다 앞의 최상위 값 분기에서 등록된 write로 가므로 같은 값 비교(무통지)가 그대로다.
- **확정·버림 계약(리뷰 반영):** commitStore는 교환만 하고(옛 host 값을 prepared로 옮긴다 — 묶음 게시 구간 안, 할당·해제 없음), 성공한 준비마다 discardStore가 정확히 한 번(확정했으면 구간 밖에서) 남은 것을 거둔다(`StoreBox`·`ExternalWrite`·`PreparedAttach` 소멸자). 객체 안 자리가 옛 값을 상자에 남겨 구간 밖에서 반환하는 것과 같은 모양이다.
- **할당 주의:** 객체 밖 필드의 되쓰기(Interactive Cancel·ApplyUndo — CN-D27·CN-D28)는 붙이기 준비가 host 준비와 지금 값 사본을 할당할 수 있다. 실패는 그 객체의 실패이고 원자성은 지켜진다(앞 필드의 준비는 PreparedAttach 소멸이 거둔다).
- **진입점:** 변경의 상자 경유는 hook을 돌리는 공개 경로 진입점(RunOperation)만 켠다. 다른 변경 진입점이 객체 밖 필드에 오면 NoPathAccess로 명시 실패한다. 상자 경로를 타지 않는 참조 준비·준비 사본·원소 준비물은 강한 참조·Registry 컨테이너 전용이라 객체 밖 필드에 오지 않는다(XF-D5).
- **codec helper(Object/ExternalFieldOps.h):** `EncodeExternalValue<T>`(생성 encode의 `EncodeMemberValue`), `DecodeExternalValue<T>`(aggregate는 생성 decode 템플릿에 상자를 대상으로, 단일 값은 해석 뒤 slot 변환 — weak는 트랜잭션 기준), `MakeExternalFieldOps<T, Target>`(slot 정적 표·`PathEnterDetached` 진입). decodeValue는 construction·box가 null이면 1단계(검증만 — dispatcher는 1단계에 상자를 만들지 않는다).
- **시험:** `ExternalFieldPathGraphTests.cpp`(ObjectSerialization) — 가짜 host(int32 Count·int32 배열 Items)로 게시 하위 경로 읽기·쓰기·원소 삽입·최상위 쓰기, 최상위 쓰기의 같은 값 무통지, ReadOnly 경로 쓰기 거부와 undo 되쓰기 허용, staged 최상위·하위 쓰기와 읽기, 분리·붙이기(옛 값이 상자에 남음·준비 실패 시 host 그대로·게시하지 않은 준비 버림), 그래프 저장·로드 왕복(새 Registry의 attach 저장소로), undo·redo(`CaptureUndoValue`·`ApplyUndo`).
- **시험하지 않은 것:** ReflectionText 대입·export(대입 묶음의 setter 없는 필드는 같은 PreparedAttach 붙이기, export는 같은 경로 읽기), Interactive 취소(같은 SwapTarget), Required 객체 밖 필드의 생성 끝 검사(readStaged dispatcher), 읽기 연산별(Length·Contains·ReadKeys·QueryInstanced)·InsertKey 무변경·SetInstancedType(상자 경로가 같은 코드), 섞인 대상의 둘째 필드 준비 실패(SwapTarget 원자성), decode 2단계의 같은 그래프 weak·1단계 Name·enum 거부(생성 decode 템플릿 그대로), struct 필드(같은 상자 경로 — 시험 host는 int32·배열), revision 교체 뒤 객체 밖 필드 추가·삭제와 통지 재매김(대상 ID 재매김 — TR2 시험이 본다).

## 10. 구현(XF4)

- **레코드 빌더:** 바꾸지 않았다. 레코드는 Registry 밖 임시 인스턴스(native 생성자)를 원본 모드로 encode한다. 객체 안 필드는 생성 thunk가 임시 인스턴스를 읽고, 객체 밖 필드는 엔진 dispatcher가 원본 대상(모든 칸 null)으로 host load를 부른다 — host는 필드 `context`로 클래스를 알아 컴파일된 상수 초기값을 준다. 차이 쓰기(A5b)는 그 레코드와 같은 wire byte를 생략한다(객체 밖 필드도 같은 비교).
- **`generatedFieldCodecs`:** 객체 밖 필드는 생성 codec과 같이 센다(RuntimeTypeOps 주석). host는 객체 안 필드에 생성 함수표를 쓰면 표지를 켠다.
- **`ExternalDefaults`:** host load가 원본 모드에서 Unsupported면 dispatcher가 `FieldEncodeContext::ReportExternalDefaultsUnavailable`를 부르고, 레코드 문맥(`DefaultsEncodeContext`)이 이유와 경로(그 필드)를 남긴다. `IsClassWithoutDefaults`(레코드 없는 정상 타입 — 전부 저장)이고 Unsupported 오류라 기억된다(`IsRememberedClassDefaultsFailure`).
- **시험:** `ExternalFieldPathGraphTests.cpp` — 레코드 Present, Editor 기준 차이 저장이 초기값과 같은 객체를 더 작게 쓰고 바뀐 값은 로드가 되살림, host가 초기값을 주지 못하면 WithoutRecord·ExternalDefaults·경로·기억.
- **XF-D11 대조(리뷰 반영):** C++ 생성자 대조는 실제로 없다(빌더는 임시 인스턴스 두 벌의 결정성만 본다). 객체 밖 필드 대조는 host가 revision마다 한 번 한다(ScriptRuntime SR-D13). 시험 `ExternalFieldDefaults_FreshObjectMatchesRecord`가 생성 직후 `FindChangedFields`가 비고, attach 초기값을 다르게 준 host에서 그 필드가 잡히는지 본다.
- **경계:** `ExternalDefaults` 클래스는 `FindChangedFields`가 Unsupported라 reload 경계의 기본값 전파(SL 12.4)를 엔진 비교로 할 수 없다 — host가 자기 쓰기 bit(SparksReload K5)로 한다(TypeRevision TR-D10). 쿠커 표(`CookClassDefaultsTable`·`ForEachClassDefaults`)는 등록된 타입만 보므로 스크립트 클래스 인스턴스를 쿠킹하려면 host 등록(EI2)이 먼저다(빠지면 레코드 없음으로 전부 저장 — 정확성은 유지).
- **시험(리뷰 반영 추가):** 레코드 없는 타입의 Editor 기준 저장이 전부 저장되고 왕복이 같음(`ExternalFieldDefaults_WithoutRecordSavesAll` — 이 시험이 GraphSave의 레코드 없음 판정이 이유를 직접 나열해 `ExternalDefaults`를 실패로 본 것을 잡았다, `IsClassWithoutDefaults`로 고침).

## 11. 설계(XF5 — 형식 지움 단일 값 상자)

- **배경:** `detail::MakeExternalFieldOps<T, Target>()`는 상자 형식·값 변환·codec·경로 진입이 모두 C++ 형식 T의 템플릿이다. Sparks 스크립트 필드의 엔진 enum(과 그 Optional)은 C++ enum 형식 없이 TypeId로만 안다(ScriptRuntime 12절 EI2f8b). 그래서 host가 C++ 형식 없이 만들 수 있는 함수표가 필요하다.
- **XF-D15 형식 지움 단일 값 상자.** `detail::MakeErasedExternalFieldOps()`(Object/ExternalFieldOps.h)는 상자가 `FieldValue`인 함수표를 준다(host는 `context`·`load`·`prepareStore`·`commitStore`·`discardStore`만 채운다 — 다른 형식과 같다).
  - 대상: 단일 값 필드 중 FieldValue에 소유 저장소가 없는 종류 — Bool·정수·실수·Enum, 그리고 그 내부의 Optional(`present`). 이번 소비자는 Enum·Optional<Enum>이다. String·Text·Name·참조·Soft는 상자 값 복사에 할당·토큰 규칙이 있어 이 상자에 두지 않는다(이미 고정 형식 함수표가 있다 — 필요해지면 따로 넓힌다).
  - 상자 값 연산(`RuntimeValueOps`): 크기·정렬은 `FieldValue`, 생성은 `FieldValue(allocator)`(할당하지 않는다 — 빈 String·Text, 상자 생성은 실패하지 않는다), 소멸, 복사와 교환은 대상 종류의 값 칸(kind·present·boolean·정수·실수·type)만 옮긴다(할당 없음 — String·Text 등 allocator를 쥔 칸은 건드리지 않는다, 대상 밖 kind의 복사는 Unsupported). `nativeType`은 고유 키 `detail::ErasedValueNativeType()`다.
  - 칸 변환(`RuntimeParameterOps`): `write`는 FieldValue를 상자에 복사한다(대상 밖 kind면 Unsupported — 스키마 대조는 경로 쓰기 검증(ValidateFieldWrite)이 먼저 하고, enum 선언 여부·대상 ID는 host 준비도 본다), `read`는 상자를 그대로 복사한다. `writeStaged`는 비운다(트랜잭션 Registry의 `write`로 간다 — 참조가 없다).
  - codec: `encodeValue`는 상자 FieldValue를 범용 단일 값 wire로 쓴다(`EncodeFieldWire` — Optional은 present byte, enum은 `FieldEnum` 이름·값 — 생성 codec과 같은 wire). `decodeValue`는 `ParseFieldValue`로 해석한다(1단계 상자 null은 검증만 — 등록 enum 스키마로 선언 여부를 본다, 2단계는 상자에 채운다).
  - 경로 진입(`enter` — 리뷰 반영): 고정 형식 함수표는 단일 값에도 `PathEnterDetached<Target, T>`를 준다. Detach는 그 진입을 상자에 싣고, 분리된 상자 위 경로 연산(대입 묶음의 상자 준비, CU4 Undo 캡처·적용, Interactive 편집, 클래스 기본값 되돌리기, `RevertWouldChange`·`EditValueDiffers`)이 그것으로 첫 단계(필드 자신)를 지난다. 그래서 형식 지움 진입 `detail::PathEnterErasedValue`·`PathEnterErasedOptional`(비템플릿 — Optional 여부로 둘)을 둔다. 한 단계짜리다: 대상 종류는 상자 FieldValue의 kind(host load가 정한다), `CheckTarget(kind, Optional이면 Optional)`·enum이면 `CheckEnum(상자 type)`, 끝 단계의 Detach·Attach는 상자 값 연산(`DetachValue`·`AttachValue`), Read는 상자 사본을 `PublishRead`, Write는 옛 값을 담고(Output이 있으면) 입력을 상자에 복사한 뒤 `PublishOutput`(Optional이 아니면 present = false는 InvalidArgument), 그 밖 연산·더 깊은 단계는 NotStruct다. 검증(ValidateFieldWrite — 스키마 enum 대상·선언 여부)은 고정 형식과 같은 지점을 지난다.
- **등록(XF-D5 보강):** 함수표의 `valueNativeType`이 `ErasedValueNativeType()`이면 객체 밖 필드이고 상자 값 연산이 형식 지움 상자이며 필드가 단일 값(aggregate 아님)이어야 한다(아니면 InvalidArgument). 그런 필드의 Enum 대상은 `ResolveValueTypes`가 native 형식 대조를 건너뛴다(대상 레코드가 Enum인지·등록돼 있는지는 그대로 본다 — 의존 계수도 같다). 상속 필드를 다시 실을 때도 같은 표지를 싣는다.
- **그 밖의 경로:** 최상위 단일 값 읽기·쓰기는 dispatcher(`load` → `read`, `write` → `prepareStore`)다. Detach·Attach는 상자 값 연산(같은 native 키라 상자 형식 대조가 맞다)이다. 같음(XF-D8)은 `read`로 얻은 FieldValue 비교다.
- **시험(Core — 가짜 host, XF-D12):** enum·Optional<enum> 형식 지움 필드의 등록(표지가 없으면 TypeMismatch, aggregate 필드·고정 상자에 표지면 InvalidArgument), 경로 읽기·쓰기(선언 안 된 값은 검증이 거부), Detach → 상자 `PathWrite`·`PathRead` → Attach, 그래프 왕복과 wire 동일성(같은 스키마의 생성 필드와 byte가 같다 — `E`, `Optional<E>`의 있음·없음, 밑 정수 폭이 다른 enum uint8·int64), decode 1단계의 선언 안 된 값 거부 오류가 생성 codec과 같음, 클래스 기본값 레코드(raw load), 상자 복사의 대상 밖 kind Unsupported.

## 12. 구현(XF5)

- `Private/ErasedExternalValue.cpp`: 상자 값 연산(FieldValue — 값 칸만 복사·교환), 칸 변환, 범용 wire codec, 진입 `PathEnterErasedValue`·`PathEnterErasedOptional`, `MakeErasedExternalFieldOps(optional)`. `ErasedValueNativeType()` 선언은 `RuntimeTypeOps.h`(등록 코드가 템플릿 헤더를 끌어오지 않게), 함수표는 `ExternalFieldOps.h`.
- 등록: `IsValidExternalField`가 표지와 상자 native 키가 함께인지·단일 값인지 보고, `ResolveValueTypes`가 형식 지움 Enum 대상의 native 대조를 건너뛴다.
- wire 동일성: 생성 codec도 단일 값·Optional 단일 값을 `CopyFieldValue` → `EncodeFieldWire`로 쓰므로(GeneratedFieldCodec·OptionalFieldCodec) 형식 지움 상자의 `EncodeFieldWire`와 같은 함수를 지난다(구조로 같다). decode도 같은 `ParseFieldValue`다.
- 시험: ScriptRuntime ScriptFieldTypeTests `EnumFields`(실제 host — 등록, 경로 읽기·쓰기, 분리 상자 PathDetach → 상자 PathRead·PathWrite → PathPrepareAttach, 그래프 왕복, 레코드). Core 시험 ObjectSerialization `ErasedExternalFieldTests`(가짜 host — 등록 규칙: 표지 없음·고정 상자에 표지·aggregate에 표지는 InvalidArgument, 상자 값 연산: 값 칸만 교환·대상 밖 kind 복사 Unsupported, 게시 읽기·쓰기·선언 안 된 값 거부, 분리 상자 unset 쓰기의 값 칸 비우기, 그래프 왕복, 레코드). 리뷰 반영: Write는 생성 thunk와 같은 순서(CheckOwner → 대입 → ReleasePin → PublishOutput), unset 쓰기는 값 칸을 0으로, 상자 kind·type 불변식을 헤더에. 남은 시험: 밑 정수 폭이 다른 enum(int64)의 생성 필드와 wire byte 대조, decode 1단계 거부 오류 대조.

## 13. 설계(XF6 — 형식 지움 struct 상자)

- **배경:** Sparks 스크립트 필드의 엔진 struct(ScriptRuntime 12절 EI2f8c)는 C++ struct 형식 없이 TypeId로만 안다. Core에는 이미 형식 지움 struct 기반이 있다: struct 값 연산(`RuntimeStructOps` — 생성·소멸·복사·교환·검증), codec(`EncodeStructRecord`·`DecodeStructField` — StructView, InstancedStruct codec과 같은 기반), 경로(`PathTarget::Value(lease, view, 저장소, allocator)`, 비템플릿 `PathCursor::Descend`).
- **XF-D16 형식 지움 struct 상자.** `detail::MakeErasedStructExternalFieldOps(const RuntimeParameterOps& slot)`(Object/ExternalFieldOps.h)는 상자가 그 struct의 C++ 값(저장소는 struct 값 연산이 만든다)인 함수표를 준다.
  - 칸(`slot`)은 호출자가 소유한다: `detail::StructValueOps(const TypeLease& structType, RuntimeValueOps& out)`가 struct 레코드의 `RuntimeStructOps`에서 값 연산(크기·정렬·native 키·생성·소멸·복사·교환·validateTree)을 채우고, 칸은 `{&out, read = null, write = null}`이다(aggregate — 값 변환 없음). 호출자는 struct lease를 함수표보다 오래 쥔다(값 연산 포인터가 레코드를 가리킨다).
  - codec: `encodeValue`는 지금 위치 프레임의 struct view(`context.Current()->structure` — 필드 스키마로 정해진다)와 상자 native 키를 대조한 뒤(어긋나면 TypeMismatch — `MatchesStructView`와 같은 규칙) `EncodeStructRecord`, `decodeValue`는 같은 대조 뒤 `DecodeStructField`(1단계는 상자 null).
  - 경로 진입 `detail::PathEnterErasedStruct`(비템플릿): 첫 단계(필드 자신)는 `CheckTarget(Struct)` 뒤, 끝이 아니면 `CheckStruct(대상 struct native 키)` → `Descend(상자)`로 멤버 thunk를 부른다(대상 native 키는 커서의 지금 단계 struct 레코드에서 — 새 조회 `PathCursor::TargetStructNative()`, 등록이 함수표 `valueNativeType`과 그 레코드를 이미 대조했다). 끝 단계 통째 읽기·쓰기는 AggregateValue(생성과 같다), 끝 단계 Detach·Attach는 커서의 루트 상자 값 연산(`PathCursor::RootBoxValueOps()` — 분리 상자 루트에서 같은 필드를 통째로 다시 분리·부착하는 경우, 고정 형식과 같은 모양)으로 한다(객체에서의 최상위 Detach·Attach는 DetachExternal·AttachExternal이 값 연산으로 한다).
  - 등록: 함수표 `valueNativeType`은 그 struct 레코드의 native 키다(일반 struct 대조를 그대로 지난다 — XF5 같은 예외 표지 없음). 강한 참조 struct는 이미 객체 밖 필드에서 거부된다(XF-D5).
- **struct 루트의 ReadOnly 허용(리뷰 반영):** host가 저장된 값을 상자로 복원하는 쓰기(ScriptRuntime f8c load — 사용자 편집이 아니다)는 ReadOnly 멤버도 써야 한다. `PathTarget::AcceptingReadOnlyWrites()`(struct 값 시작 위치 `Value(lease, view, …)`에만 — 분리 상자의 `AcceptReadOnlyWrites`와 같은 의미)를 두고 `PathCursor::AcceptsReadOnlyWrites`가 그 표지도 본다.
- **대상 밖:** Optional<struct>·struct 배열·Map 값 struct(형식 지움 컨테이너·Optional 상자)는 다음 단계(ScriptRuntime f8c2·f8d)다.
- **시험(Core — 가짜 host):** 형식 지움 struct 필드(C++ fixture struct를 대상 레코드로) 등록, 멤버 경로 읽기·쓰기(상자 진입 — 중첩 struct·문자열 멤버), 분리 상자 위 멤버 경로, 그래프 왕복과 같은 struct의 생성 필드와 wire 대조, 클래스 기본값 레코드, encode의 struct view 어긋남 TypeMismatch.

## 14. 구현(XF6)

- `ErasedExternalValue.cpp`: `StructValueOps`(RuntimeStructOps → RuntimeValueOps), `MakeErasedStructExternalFieldOps`, codec(프레임 struct view와 상자 native 대조 → `EncodeStructRecord`·`DecodeStructField`), 진입 `PathEnterErasedStruct`(끝이 아니면 `CheckStruct(TargetStructNative())` → `Descend`, 끝 통째 읽기·쓰기 AggregateValue, 끝 Detach·Attach는 `RootBoxValueOps()`).
- `PathTarget::AcceptingReadOnlyWrites`·`AcceptsReadOnlyWrites`(struct 루트만), `PathCursor::AcceptsReadOnlyWrites`가 그 표지도 본다, `PathCursor::TargetStructNative`·`RootBoxValueOps`.
- 시험: `ErasedExternalField_StructPathsAndGraph`(가짜 host — 값 연산으로만 상자를 채운다, 중첩 멤버 경로, ReadOnly 멤버 경로 쓰기 거부, struct 루트 ReadOnly 허용 쓰기, 분리 상자 멤버 경로, 그래프 왕복, 레코드), ScriptRuntime `StructFields`(실제 host). 남은 시험: 분리 상자 루트에서 같은 필드 통째 재분리, encode 프레임 struct view 어긋남 TypeMismatch, 레코드 Unregister가 값 연산 lease로 막힘.

## 15. 설계(XF7 — 형식 지움 Optional<struct> 상자)

- **배경·제약:** `RuntimeValueOps`의 함수 포인터(생성·소멸·복사·교환)는 문맥을 받지 않는다. 그래서 C++ 형식 없이 TypeId로만 아는 struct S의 `Optional<S>` 상자 값 연산을 S마다 만들 수 없다(XF6의 struct 상자는 S 자신의 레코드 함수 포인터를 그대로 썼다). `RuntimeValueOps`에 문맥을 더하는 것은 모든 값 연산(생성 코드·ValueCopy·상자)을 바꾸는 큰 변경이라, 상자 값이 내부 연산을 스스로 쥐게 한다.
- **XF-D17 형식 지움 Optional<struct> 상자.** 상자 C++ 형식은 Core의 `detail::ErasedOptionalStruct`다: `inner`(내부 struct 값 연산 — `StructValueOps`로 만든 것), `value`(있으면 내부 struct 값 — 그 allocator로 할당), `allocator`. 있음 = `value`가 null이 아님.
  - 상자 값 연산(문맥 없음 — 모든 S가 공유): 생성은 빈 상자(`inner` null, 생성 allocator를 쥔다, 할당 없음 — 실패하지 않는다), 소멸은 값이 있으면 `inner->destroy` 뒤 상자 allocator로 반환, 복사(리뷰 반영)는 대상에 값이 있고 원본과 `inner`가 다르면 대상의 옛 `inner`로 소멸·반환한 뒤 `inner`를 옮기고, 원본이 없음이면 비우고, 있음이면 대상에 값이 없을 때 대상 상자의 allocator로 할당 + `inner->construct` 뒤 `inner->copy`(그 allocator — 실패하면 새로 만든 값을 소멸·반환하고 대상은 복사 전 그대로), 교환은 세 칸(inner·값·allocator)을 맞바꾼다(값은 자기 allocator와 함께 옮긴다 — 할당 없음), `validateTree`(리뷰 반영)는 있음이면 `inner->validateTree`(없으면 성공), 없음이면 성공이다(struct 검증 hook — `DetachedValue::ValidateTree`·`PathPrepareAttach`가 부른다). `nativeType`은 고유 키(`ErasedOptionalStructNativeType()`).
  - 불변식: 상자의 `inner`는 host load(없음일 때도)와 decode 2단계(함수표의 `inner`로)가 채우고, 복사는 원본의 것을 옮긴다(DetachValue). 채우지 않은 상자에서의 Emplace·decode는 InvalidArgument다(헤더에 적고 시험으로 고정 — enum 상자의 kind 불변식과 같은 모양). 관찰(decode 1단계의 관찰 자리) 상자는 ObservationScratch 값이라 교환·Attach에 쓰지 않는다(계약 — 지금 객체 밖 Attach는 prepareStore가 VM으로 복사하므로 넘어가는 경로가 없다).
  - 함수표: `detail::MakeErasedOptionalStructExternalFieldOps(const RuntimeParameterOps& slot, const RuntimeValueOps& inner)` — `RuntimeExternalFieldOps`에 새 칸 `inner`(형식 지움 Optional<struct>의 내부 값 연산, 그 밖에는 null)를 둔다. slot은 `{&상자 값 연산(공유 정적), read·write null}`.
  - codec(생성 `EncodeOptionalStruct`·`DecodeOptionalStruct`와 같은 wire): encode는 프레임 struct view native와 `inner->nativeType` 대조 → 없음이면 `WriteUnset`, 있음이면 `BeginSet(Record)` + `EncodeStructRecord` + `End`. decode는 wire Optional·struct 대조 → `OptionalWireReader` → 2단계 몫 → 없음이면 비우기, 있음이면 상자에 값이 없을 때 상자 allocator로 `inner->construct`(소멸과 짝 — 리뷰 반영) 뒤 `DecodeStructValue`.
  - 경로 진입 `PathEnterErasedOptionalStruct`(생성 `PathOptionalStruct`와 같은 모양): `CheckTarget(Struct, Optional)`·`CheckStruct(inner native)` → 끝이 아니면 없음이면 NotFound(OptionalUnset), 있음이면 `Descend(value)`; 끝이면 EmplaceOptional(고정 → 새 값 할당·생성 → owner 확인 → 옛 값과 교체 → 고정 풀기, 옛 값은 그 뒤 반환), ResetOptional(옛 값을 지역으로 옮겨 비운 뒤 반환), QueryOptional(`SetLength`), Detach·Attach(`RootBoxValueOps` — XF6과 같다), 그 밖은 AggregateValue.
  - 등록: 함수표 `valueNativeType` = 내부 struct 레코드 native(생성 `Optional<Inner>`와 같다). `IsValidExternalField`는 상자 native가 `ErasedOptionalStructNativeType()`이면 함수표 `inner`가 있고 그 native가 `valueNativeType`과 같으며 필드가 Optional<struct>(aggregate)인지, 반대로 `inner`가 있으면 상자가 그 상자인지 본다(아니면 InvalidArgument — XF5와 같은 모양).
- **시험(Core — 가짜 host):** 등록(inner 없음·native 어긋남·단일 값 필드에 상자 InvalidArgument), 없음·있음 그래프 왕복과 없음 → 있음 decode, Emplace·Reset·Query, 있을 때 멤버 경로, 없을 때 OptionalUnset, 분리 상자 경로·통째 재분리 뒤 Emplace, 상자 값 연산(복사·교환·소멸 — 할당 누수 없음, inner 없는 상자 Emplace InvalidArgument), 검증 hook 있는 struct의 상자 검증, 클래스 기본값 레코드.

## 16. 구현(XF7)

- `detail::ErasedOptionalStruct`(ExternalFieldOps.h — `SetInner`·`Emplace`·`Reset`·`Swap`), 공유 값 연산 `ErasedOptionalStructValueOps()`(validateTree 포함), `MakeErasedOptionalStructExternalFieldOps(slot, inner)`, 진입 `PathEnterErasedOptionalStruct`, codec(ErasedExternalValue.cpp). `RuntimeExternalFieldOps::inner` 칸과 `ErasedOptionalStructNativeType()`(RuntimeTypeOps.h). `IsValidExternalField`가 상자 native ↔ `inner` ↔ Optional<struct> 필드 ↔ `valueNativeType`을 함께 본다.
- 시험: `ErasedExternalField_OptionalStruct`(가짜 host — inner 없는 함수표 거부, 상자 값 연산: inner 없는 Emplace InvalidArgument·복사의 inner 이동·교환·validateTree, 없음 Query·멤버 OptionalUnset, Emplace·멤버 쓰기, 있음·없음 그래프 왕복), ScriptRuntime `StructFields`의 `S?`. 리뷰 반영: decode 없음 분기에서도 inner를 채운다(없음 로드 뒤 Emplace — 시험), 복사는 임시 상자에 만든 뒤 교환(강한 보장), ResetOptional도 생성 순서(CheckOwner → 교체 → ReleasePin). 남은 시험: 분리 상자 통째 재분리 뒤 Emplace, 검증 hook 있는 struct의 상자 검증 거부, 할당 계수로 누수·복사 실패(실패하는 allocator) 확인.

## 17. 설계(XF8·XF9 — 형식 지움 컨테이너)

- **배경:** 배열·Set·Map codec(ArrayFieldCodec 881줄·MapFieldCodec 884줄)과 경로(`PathContainer`·`PathKeyedContainer`)는 원소·키 C++ 형식의 템플릿이다. Sparks 컨테이너 스크립트 필드(ScriptRuntime EI2f8d)의 원소·키는 수·문자열·Soft·enum·엔진 struct(수학 미러 포함)이고, 고정 형식 템플릿으로 모두 내면 Map에서 K × V 인스턴스가 폭증한다(빌드 시간 최우선 원칙에 어긋난다). 그래서 형식 지움 컨테이너를 Core에 둔다.
- **원소 저장(리뷰 반영 — 원소 종류별 압축):** 원소마다 FieldValue를 두면 int32 하나에 수십 배 크기와 생성·소멸 비용이 붙는다. 상자는 원소 종류·stride·연속 저장소를 쥐고 FieldValue는 원소 접근 경계(경로 읽기·쓰기·codec)에서만 만든다: 수·enum·bool은 8 byte slot(enum은 enumerator 값), 문자열은 `String`, Soft는 `SoftObjectRef<Object>`, weak 객체는 `WeakObjectRef<Object>`(XF-D5 — 강한 참조는 둘 수 없다), struct는 `inner` 값 연산(XF6과 같다).
- **XF-D18 형식 지움 배열(XF8).** 상자 `detail::ErasedArray`(Core): 원소 종류(단일 값 FieldValue 또는 struct — `inner` struct 값 연산), 원소 수·저장소(상자 allocator). 상자 값 연산은 문맥 없이 공유하고 원소 연산은 상자가 쥔다(XF-D17과 같은 이유 — 불변식: host load·decode 2단계가 원소 형식을 채운다).
  - codec: 생성 `EncodeArrayElements`·`DecodeValueArray`·`DecodeStructArray`와 같은 wire다. 몸통 일반화(리뷰 반영): 런타임 함수 인자(원소마다 간접 호출 — 생성 codec의 뜨거운 경로가 느려진다)가 아니라 **정책 템플릿**(원소 접근 정책 클래스 — 원소 수·원소 i 읽기(FieldValue·text)·struct 원소 주소·예약·추가)으로 몸통을 받는다. 생성 쪽은 지금처럼 원소 C++ 형식 정책으로 인스턴스화되어 성능이 같고, 형식 지움 쪽은 상자 정책 하나로 한 벌만 늘어난다(빌드 시간 영향이 작다). 그래서 wire·상한(`maxElements`·`MaxArrayElements`)·enum 판정 집합·`AddElements`·`ReserveArrayApply`가 한 몸통을 지난다. 시험은 그래도 원소 종류마다 생성 `Array<T>` 필드와 wire byte를 대조한다.
  - 경로 진입 `PathEnterErasedArray`: 생성 `PathContainer`와 같은 연산(끝 Length·Clear, index 단계의 Read·Write(단일 값 — 원소 접근 경계의 FieldValue로 `PathValue`와 같은 규칙), struct 원소 Descend, Insert·Remove(`InsertArrayElement`·`RemoveArrayElement`와 같은 규칙 — 할당은 고정 아래, 옛 원소는 게시 뒤 소멸), 끝 Detach·Attach는 루트 상자 값 연산). 가능한 곳은 codec과 같이 정책 템플릿으로 생성 몸통을 공유한다.
  - 성능 한계(리뷰 반영): 객체 밖 컨테이너는 원소 하나에 접근해도 dispatcher가 상자 전체를 load하고(쓰기는 prepare도) O(N)이다. 큰 스크립트 컨테이너의 엔진 쪽 원소 접근은 비싸다 — 스크립트 쪽(VM) 접근은 그대로다.
  - 통지 단위: 원소 단위 엔진 연산(Insert·Remove·원소 쓰기)도 필드 하나의 통지 하나다(객체 밖 필드 규칙) — 스크립트 `Changed`는 원소 변경을 구분하지 않는다.
  - 등록: 함수표 `valueNativeType` = 원소 enum이면 `ErasedValueNativeType()`(XF5 예외 — 원소 대상), struct 원소면 그 레코드 native, 그 밖은 null. `IsValidExternalField`가 배열 상자 native ↔ 함수표 원소 정보 ↔ Array 필드를 함께 본다.
- **XF-D19 형식 지움 Set·Map(XF9).** 상자 `detail::ErasedMap`(Set은 값 없음): 키는 단일 값(FieldValue — 같음은 wire 같음과 같은 `SameFieldValue` 규칙, 해시는 그 값으로), 값은 단일 값 또는 struct. 순서는 OrderedMap·OrderedSet처럼 넣은 순서. codec은 MapFieldCodec과 같은 wire, 경로는 `PathKeyedContainer`와 같은 연산(key 단계 Read·Write·InsertKey·EraseKey·Contains·ReadKeys, 값 struct Descend). 설계 세부는 XF8 구현 뒤 그 일반화 결과로 정한다.
- **나눔:** XF8(배열) → ScriptRuntime f8d1, XF9(Set·Map) → f8d2. 각 단계는 Core 시험(가짜 host — 생성 같은 원소 배열 필드와 wire byte 대조 포함)과 ScriptRuntime 시험을 둔다.

## 18. 구현(XF8)

- **범위 조정:** 배열은 원소 형식당 인스턴스 하나라 조합 폭증이 없으므로, 고정 C++ 원소(수·문자열·Soft·weak·수학 미러)는 기존 `MakeExternalFieldOps<Array<T>>`(생성 codec·경로 그대로)를 쓰고, 형식 지움 배열은 C++ 형식이 없는 enum·엔진 struct 원소만 맡는다(ScriptRuntime f8d1a·f8d1b). 그래서 정책 템플릿 일반화는 하지 않고, 원소와 무관한 공용 함수(`ValueArrayWriter`·`RecordListWriter`·`PrepareEnumElements`·`ReadValueWire`·`ResolveUndeclaredEnum`·`ReportParsedValue`·`ReserveArrayApply`·`ArrayGrowthCapacity`)를 같이 쓰는 별도 몸통이다(리뷰의 차선책 — 생성과 같은 wire는 시험으로 지킨다).
- `Private/ErasedExternalArray.cpp`: `detail::ErasedArray`(enum 원소 int64·struct 원소 inner 값 연산 — 옮김은 생성 + inner swap, memcpy 없음), 공유 값 연산(복사는 새 배열 뒤 교환), codec(enum 원소 ValueArray — enum 판정 집합, struct 원소 RecordList — 프레임 struct native 대조), 경로 `PathEnterErasedArray`(Length·Clear·원소 Read·Write(enum)·Insert(용량 안·성장)·Remove, struct 원소 Descend, 끝 Detach·Attach는 루트 상자 값 연산). `IsValidExternalField`의 상자별 규칙을 하나로 정리했다(FieldValue 상자·Optional<struct>·배열·고정 형식).
- 시험: `ErasedExternalField_ArrayElements`(가짜 host — struct 원소 inner 없는 함수표 거부, enum 원소 읽기·쓰기·넣기·빼기·선언 안 된 값 거부, struct 원소 멤버 쓰기·기본 원소 넣기·비우기, 그래프 왕복, 레코드), ScriptRuntime `ErasedArrayFields`. 리뷰 반영: struct 원소 Remove는 옛 원소를 지역 자리로 옮겨 배열을 먼저 일관되게 한 뒤 소멸(생성과 같은 순서), enum 원소 Write는 CheckOwner → 대입 → ReleasePin → 게시. 수용 한계 차이(기록): enum 원소의 2단계 몫은 저장 크기 8 byte로 세므로(생성은 밑 정수 크기) wire는 같아도 몫 상한 근처의 같은 데이터를 생성 필드는 받고 형식 지움 필드는 거부할 수 있다. 남은 시험: 생성 `Array<E>`(같은 enum·struct, 밑 정수 폭 uint8·int64) 필드와 wire byte 대조, 성장 경로의 할당 실패, 분리 상자 원소 경로, String 멤버 struct 원소 Remove의 소멸이 게시 뒤인지.

## 19. 설계(XF9 상세 — 형식 지움 Set·Map)

- **범위:** C++ 형식 없이 런타임 TypeId로만 아는 키·값의 Set·Map 객체 밖 필드(ScriptRuntime EI2f8d2b). 키(Set 원소 포함)는 정수 8종·bool·String·Soft·enum이다(엔진 키 규칙 중 스크립트가 쓰는 것 — Name·Guid·AssetId·Digest·ClassRef 키는 받지 않는다). Map 값은 정수·실수·bool·String·Soft·enum·weak 객체(`WeakObjectRef` 칸 — handle)·struct(`inner` 값 연산 — XF6과 같다)·Text(XF9b — 28절)다. weak 값의 대상 검증 경계(리뷰 반영): 경로 실행기(`ValidateFieldWrite`)가 생존과 스키마 기대 타입의 native 파생을 보고, 생성 thunk의 `CheckWeakTarget`은 정적 C++ 대상 파생을 더 볼 뿐이다 — 형식 지움 진입은 정적 대상이 없어 그 검사를 건너뛴다(null — 고정 `WeakObjectRef<Object>` 배열과 같다). native 파생은 같은 C++ 기반의 다른 런타임 타입(Sparks 클래스)을 가르지 못하므로 TypeId 기준 대상 확인(IsA)은 저장소 주인(host prepare)이 한다(ScriptRuntime 12절 EI2f8d2b 리뷰 반영). 고정 C++ 원소의 Set은 기존 `MakeExternalFieldOps<OrderedSet<T>>`다(ScriptRuntime f8d2a) — 형식 지움 Set은 enum 원소만 맡는다.
- **XF-D20 저장(17절 XF-D19의 "선형 탐색으로 시작"을 바꾼다):** 상자 `detail::ErasedMap`은 Core `OrderedMap<ErasedSlot, ErasedSlot>`(Set은 `OrderedSet<ErasedSlot>`)을 쥔다. 그래서 해시 색인(키 조회 O(1) — 큰 decode의 중복 판정도), 넣은 순서, 할당·게시를 나누는 예약(`PrepareReserve`·`CommitReserve`), 순회 보호(`IsIterating`)를 생성 컨테이너와 같은 구현으로 얻는다. `ErasedSlot`은 `bits[2]`(정수·bool·enum은 `bits[0]` — enum은 enumerator 값 int64, 부호 없는 정수는 비트 그대로, 실수는 그 폭의 bit 패턴, Soft는 asset Guid의 low·high), `String text`(String 값, Soft의 객체 경로), `void* structure`(struct 값 — 상자 allocator로 `inner`가 만든 저장소), `const RuntimeValueOps* inner`다. 옮김은 칸 교환(할당 없음), 소멸은 struct면 `inner->destroy` 뒤 반환한다. 키 같음·해시는 `bits`·`text`만 본다(한 상자의 키는 한 종류이고 같음은 wire 같음과 같다 — String·Soft 경로는 byte, 정수·enum·Guid는 값). 조회는 할당 없는 `ErasedSlotView{bits, StringView}`(Hash·Equal의 이질 오버로드 — 생성 String 키의 StringView 조회와 같다). 칸 정규형(리뷰 반영 — 깨지면 같은 키가 둘로 들어간다): 부호 있는 정수·enum은 int64로 부호 확장, 부호 없는 정수·bool은 0 확장, `bits[1]`은 Soft 밖에서 0, `text`는 String·Soft 경로 밖에서 빈 값, weak 값은 `bits[0]`에 handle. 칸의 `inner`는 상자 값 `inner`와 같아야 한다(칸 소멸자가 쓰므로 칸에 둔다 — 넣을 때 단언).
  - 크기 trade-off(기록): 항목은 키·값 고정 크기 칸 한 벌씩이다(배열 XF8의 종류별 압축과 다르다). OrderedMap 재사용이 주는 것(색인·예약·순회 보호·순서 — 생성과 같은 게시 규칙)이 이유이고, 스크립트 Map은 객체 밖이라 엔진 접근마다 통째 load(O(N))이므로 크기보다 그 비용이 먼저다. 큰 스크립트 Map의 메모리가 문제가 되면 측정 뒤 종류별 열 저장으로 바꾼다.
- **상자 형식 정보:** 키 종류·키 enum ID, 값 종류·값 enum ID·값 `inner`, Set 여부. 불변식은 XF8과 같다 — host load와 decode 2단계가 채우고 진입·codec은 상자 자신의 형식을 기준으로 한다. native 키 `ErasedMapNativeType()`, 상자 값 연산 `ErasedMapValueOps()`(복사는 대상 allocator의 새 상자 뒤 교환 — 강한 보장, `validateTree`는 struct 값마다).
- **codec(MapFieldCodec과 같은 wire — Set 15·Map 16):**
  - encode: 생성 `EncodeMapField`와 같은 순서(Count ≤ maxElements → AddElements → writer Begin(MaxArrayElements·원소 모양) → 항목마다 ElementIndexScope → 키(Required 검사 없음 — Set 원소는 필드 Required) → 값 → 가변 칸이면 Check → End). 칸 → FieldValue 변환(`SlotValue` — 생성 `ElementWireValue`와 같은 칸)으로 `WriteValueWire`를 쓰고, enum 키·값은 비어 있지 않은 컨테이너마다 판정 집합 한 번(`PrepareEnumElements`), struct 값은 `PrefixedRecordWriter` + `EncodeStructRecord`(프레임 struct native ↔ `inner->nativeType` 대조).
  - 생성과 다른 규칙(리뷰 반영 — 기록·시험): enum 키·원소의 선언 판정은 정적 `IsDeclared` 대신 등록 스키마다(스키마와 C++ enumerator가 같아 결과가 같다 — 생성 필드와 같은 입력 대조 시험). 2단계 몫은 `ErasedSlot` 크기 기준 `ReservedBytes`라 wire는 같아도 몫 상한 근처의 수용 한계가 생성 필드와 다를 수 있다(XF8과 같은 기록). Flags enum은 키로 받지 않으므로(등록 거부) `KeyDomainLimit`는 선언 수로 충분하다.
  - decode: 생성 `DecodeMapEntries`와 같은 순서. 키 자리 규칙 그대로(미선언 enum 키 CorruptData — 등록 스키마 기준, 값을 바꾸는 정책 없음), 1단계 중복 판정은 ObservationScratch의 `OrderedSet<ErasedSlotView>`(입력 byte를 빌린다 — 해시, 리뷰 반영 그대로)와 `KeyDomainLimit` 상한(bool 2·8·16비트 정수·Flags 아닌 enum 선언 수), 값 enum은 `ResolveUndeclaredEnum`(필드 정책), 2단계는 상자 Clear·Reserve(줄인 count) 뒤 Insert·Add(AlreadyPresent는 계약 위반 InvalidArgument), struct 값은 기본 값을 넣은 자리에 `DecodeStructValue`. 2단계 몫은 상자 `ReservedBytes(count)`(OrderedMap·OrderedSet의 값) + 2 × 문자열·경로 byte + struct 값 크기 × count다.
- **경로 `PathEnterErasedMap`(생성 `PathKeyedContainer`·`PathKeyedValueContainer`와 같은 연산·게시 순서):** 먼저 키 종류(Map — `CheckKey(kind, enum ID)`)와 값 struct(`CheckStruct(inner native)`)를 대조한다. key 없는 끝 단계는 Length·Clear(고정 아래 지역으로 옮기고 게시 뒤 소멸 — 형식 정보는 둔다)·ReadKeys(삽입 순서 복사)·Detach·Attach(루트 상자 값 연산 — XF8과 같다). key 단계는 `PathFrame::key`(실행기가 해석·검증한 정규형)를 조회 view로 바꿔 항목을 찾는다: 중간 단계는 struct 값 Descend(없으면 KeyNotFound), 끝 단계는 Contains, InsertKey(Set·struct 값 Map — 생성 `InsertPathKey`와 같은 순서: 길이 검사 → 고정 → `PrepareInsertedKey` → 키·기본 값을 상자 allocator로 만들기 → `PrepareReserve` → `CheckOwner` → `CommitReserve` → 무할당 Insert·Add, 있는 struct 값 키는 자리를 지키며 기본 값으로 교체 — 생성과 같다), EraseKey(removed — Set 원소·단일 값 복사, struct 값은 지역으로 옮긴 뒤 Erase·고정 풀기·소멸), Read·Write(단일 값 Map — 있으면 값 교체: owner 확인 → 대입 → 고정 풀기 → 옛 값 게시, 없는 키의 Write는 생성 `InsertMapValue`와 같은 순서로 끝에 넣고 previous는 present = false, Read는 KeyNotFound). 단일 값 Map의 InsertKey는 생성과 같이 InvalidArgument(InvalidValue)다. 입력 값의 종류·enum 선언은 경로 실행기가 필드 스키마로 이미 봤다(XF5와 같은 경계) — 진입은 상자 종류와 대조해 다르면 TypeMismatch다.
- **등록:** `MakeErasedMapExternalFieldOps(slot, inner)`. `IsValidExternalField`의 Map 상자 규칙: 필드 value가 Map·Set, 키(Set 원소) enum이면 함수표 `keyNativeType`(Set은 `valueNativeType`)이 `ErasedValueNativeType()`, Map 값 struct면 `inner` 필수·`inner->nativeType`이 값 native, 값 enum이면 `valueNativeType`이 `ErasedValueNativeType()`, 그 밖은 `inner` 없음. `ResolveValueTypes`는 키 enum의 native 대조도 건너뛴다(값 enum과 같다).
- **시험(Core — 가짜 host):** 등록 규칙(표지·inner 조합), bool 키 Map 항목 셋 파일의 1단계 거부, String 키 이질 조회의 할당 0, EraseKey 뒤 다시 넣은 키가 끝으로, 값 enum 미선언 정책(`ResolveUndeclaredEnum`), 경계 크기 Map decode, Set(enum 원소)·Map(정수·String·Soft·enum 키 × 정수·실수·String·Soft·enum·struct 값)의 Contains·InsertKey·EraseKey(removed)·ReadKeys·Length·Clear·값 Read·Write(있는 키 교체·없는 키 넣기·previous), struct 값 멤버 경로·InsertKey 기본 값, 그래프 왕복 순서 보존, 생성 `OrderedMap`·`OrderedSet` 필드와 wire byte 대조(enum 키 밑 정수 폭 둘), 파일 안 중복 키 거부(1단계), 미선언 enum 키 CorruptData.

## 20. 구현(XF9)

- `Private/ErasedExternalMap.cpp`: `ErasedSlot`(이동 생성은 출처를 비우고 이동 대입은 칸 교환 — 옛 값은 출처 칸이 소멸할 때 반환, 같은 allocator 칸끼리만), `ErasedSlotHash`(bits·guid·text의 SipHash)·`ErasedSlotEqual`(이질 조회), `ErasedMap`(형식 + `OrderedMap<ErasedSlot, ErasedSlot>`·`OrderedSet<ErasedSlot>`), 공유 값 연산(복사는 새 상자 뒤 교환), codec(생성 `EncodeMapField`·`DecodeMapField`와 같은 순서 — 칸 → FieldValue `SlotValue`, 1단계 중복 판정 `OrderedSet<ErasedSlotView>`, 2단계 몫에 struct 값 저장소를 더한다), 경로 `PathEnterErasedMap`(생성과 같은 연산 — 저장소 준비·확인은 생성 `ReserveForInsertion` 템플릿 재사용, EraseKey는 고정 뒤 늘 owner 확인, 키는 생성과 같이 Erase 안에서 소멸). 칸 변환 `AssignErasedSlot`·`CopyErasedSlotValue`·`MakeErasedStructSlot`·`ErasedMapShapeOf`를 공개했다(host가 같은 정규형을 쓴다 — ScriptRuntime f8d2b3). `IsValidExternalField` Map 상자 규칙(`keyNativeType` 표지 포함 — 다른 상자는 키 표지를 거부), `ResolveValueTypes`가 키 enum의 형식 지움 표지를 받는다. XF5 파일의 지역 상수 `ErasedSlot`은 `ErasedValueSlot`으로 바꿨다(이름 충돌).
- 시험 `ErasedExternalMap_SetAndMapFields`(가짜 host — 상자 여섯: enum Set, String → int32, enum → struct, uint8 → enum, int8 → float64, Soft → String): 등록 거부 셋(Map enum 키 표지 없음, struct 값 inner 없음, Set enum 원소 표지 없음), Contains·InsertKey(있는 키 0, 미선언 enum 키 거부)·EraseKey(removed)·지운 뒤 다시 넣은 키가 끝으로·ReadKeys, 단일 값 Map 값 읽기·쓰기(previous, 없는 키 넣기 previous present = false, 없는 키 읽기 거부, InsertKey 거부), struct 값 멤버 쓰기·새 키 기본 값·있는 키 InsertKey 교체(결과 0, 기본 값), 정규형 교차(음수 int8 키 부호 확장 비트, Soft 키 asset만과 경로 있는 키는 다른 키 — 경로로 넣고 저장·로드한 상자에서 찾는다), 그래프 왕복 순서 보존, Clear(형식은 둔다), 클래스 기본값 레코드.
- 남은 시험(리뷰 우선순위): 생성 `OrderedMap`·`OrderedSet` 필드와 wire byte 대조(키 enum 밑 정수 폭 둘, 값 struct·enum·String), 1단계 거부(bool 키 항목 셋 파일, 파일 안 중복 키, 미선언 enum 키 CorruptData, 값 enum 미선언 정책), weak 값(죽은 대상), 실수 NaN bit 패턴 유지, String 키 조회 할당 0, 경계 크기 decode, host가 넣은 키를 경로로 지우는 교차(ScriptRuntime f8d2b3 시험).

## 21. 설계(XF10 — 런타임 struct)

- **배경:** Sparks struct(ScriptRuntime EI2f8e3)는 C++ 형식이 없는 struct다. Core `RegisterStruct`는 `RuntimeStructOps`(size·alignment·nativeType·construct·destroy·copy·swap·멤버 함수표)를 받는데, 멤버 thunk(`RuntimeStructFieldOps` encode·decode·path)와 값 연산(`construct(void*, Allocator&)` 등)에 타입 문맥 인자가 없다 — 생성 코드는 C++ 형식마다 함수가 따로 있어 필요 없었다.
- **XF-D21 자기 서술 저장소:** 런타임 struct 값은 머리에 배치 포인터(`const ErasedStructLayout*`)를 두고 그 뒤에 멤버 칸(`ErasedSlot` — XF9 칸 정규형)을 둔다. 멤버 thunk·destroy·copy·swap·validateTree는 값 머리에서 배치를 읽고 `self.fieldId`로 멤버를 찾는다(배치가 FieldId → 칸 번호 표를 쥔다). 그래서 함수는 모든 런타임 struct가 하나씩 공유한다.
- **XF-D22 생성 문맥(정공법 — Core 확장):** 빈 저장소에는 배치 포인터가 없어 `construct`만 타입을 알 수 없다. `RuntimeStructOps`·`RuntimeValueOps`에 선택 칸 `constructContext`(`const void*`)와 `constructWith(void* storage, Allocator&, const void* context)`를 더하고, Core 안의 생성 호출(지금 25곳 — 배열·Map·Optional·InstancedStruct·분리 상자·기본값 레코드·함수 호출 칸 등)을 공용 `detail::ConstructValue(ops, storage, allocator)`(constructWith가 있으면 문맥과 함께, 없으면 construct)로 바꾼다. 생성 코드(`MakeRuntimeStructOps`)는 그대로 construct만 채운다. 등록은 둘 중 정확히 하나를 요구한다. 대안(함수 K개짜리 trampoline 풀 — 런타임 struct 수 상한 K)은 인위적 상한이라 택하지 않는다.
- **XF-D23 기본 이미지:** SL struct 멤버 초기값은 컴파일러가 생성 자리에서 내리고 TYPE 표에 없다. 엔진이 만드는 기본 값(배열·Map 기본 원소, Optional Emplace, 그래프 로드의 빠진 멤버)이 SL 초기값과 다르면 조용히 어긋나므로, 배치는 기본 이미지(멤버 칸 한 벌)를 쥐고 `constructWith`가 그것을 복사한다. 기본 이미지는 등록하는 쪽(host)이 채운다(ScriptRuntime f8e3 — 컴파일러가 struct마다 내는 기본값 함수를 VM으로 불러 칸으로 옮긴다).
- **멤버 범위(나눔):** XF10a는 단일 값 멤버(정수·실수·bool·String·Soft·weak 객체·enum)와 struct 멤버(런타임·엔진 struct — 칸 `structure` + inner, 수학 미러 포함)다. XF10b는 컨테이너·Optional 멤버(칸 `structure`에 XF8·XF9·Optional 상자를 inner로 — 그 상자의 codec·경로를 멤버 thunk가 부른다)다.
- **codec·경로:** 멤버 encode·decode는 XF9 칸 변환(`SlotValue`·`ParsedView`)과 같은 `WriteValueWire`·`ReadValueWire`를 쓰고 struct 멤버는 `EncodeStructRecord`·`DecodeStructValue`(inner 레코드 — 등록 struct의 함수표)를 부른다. 경로는 단일 값 끝(Read·Write — XF9 `ValueAccess`와 같은 규칙)과 struct 멤버 Descend다. 값 연산은 멤버 칸마다(복사는 새 값 뒤 교환 — 강한 보장).
- **등록 계약:** 배치는 멤버 스키마(FieldSchema — id·name·value·element·flags)·칸 번호·멤버 struct의 값 연산(inner)·기본 이미지를 쥐고, 등록된 동안 살아 있어야 한다(host 소유). Core는 `MakeErasedStructOps(layout)`(RuntimeStructOps)와 멤버 함수표 배열을 준다. 멤버 struct는 먼저 등록되어야 한다(Core 규칙 그대로 — host가 의존 순으로 등록).
- **시험(Core — 가짜 배치):** 생성 문맥(ConstructValue — 생성 코드 struct는 그대로, 런타임 struct는 기본 이미지), 멤버 읽기·쓰기·Descend, 클래스 필드·배열 원소·Map 값·Optional로 쓴 런타임 struct(분리 상자 포함), 그래프 왕복, 생성 struct와 같은 멤버의 wire byte 대조, 등록 거부(constructWith·construct 둘 다·둘 다 없음).
- **리뷰 반영(개정 20):**
  - **재배치:** Core가 struct 값을 바이트로 옮기는 곳이 있어도 런타임 struct 값은 안전하다 — 머리 배치 포인터는 값 밖을 가리키고, 멤버 칸의 String은 힙 버퍼만 쥔다(인라인 저장 없음 — 자기 안을 가리키는 포인터가 없다), struct 멤버는 칸의 `structure` 포인터(힙)다. 그래서 "런타임 struct 값은 바이트 재배치 가능"을 계약으로 적고, 구현에서 XF8 배열·분리 상자 인라인 저장소·PreparedAttach·FunctionCall 칸이 값 연산(construct·swap)만 쓰는지 확인한다(String 멤버 struct 원소의 배열 성장·Insert·Remove·Map 재해시 시험).
  - **직접 construct 호출 막기:** 런타임 struct의 `construct`는 Fatal trampoline("construct called without context — use detail::ConstructValue")으로 채워 앞으로의 직접 호출이 조용히 null을 부르지 않게 하고, 등록은 `constructWith`가 있으면 construct가 그 trampoline인지 본다. `RuntimeStructOps` → `RuntimeValueOps` 사본을 만드는 곳(XF6 `StructValueOps` 등 — XF7·XF8·XF9 inner)도 `constructWith`·`constructContext`를 함께 옮긴다(교체 목록에 넣는다).
  - **size·정렬:** 등록 계약 — `RuntimeStructOps::size` = 머리 + 멤버 수 × `sizeof(ErasedSlot)`(정렬 올림), `alignment` = `alignof(ErasedSlot)`와 포인터 정렬 중 큰 것.
  - **멤버 단위(Atomic 아님):** Sparks struct는 UE USTRUCT 기본과 같이 멤버 단위다(차이 저장·prefab override가 멤버로 내려간다).
  - **native 키:** 배치 기록 주소(enum과 같은 방식 — 등록된 동안 산다).
  - **강한 참조 없음:** weak 멤버만(XF-D5) — `ContainsStrongReference`는 거짓이다.
  - **메모리(기록):** 멤버당 `ErasedSlot` 하나(대략 64 byte). 측정 뒤 압축을 검토한다.

## 22. 구현(XF10 — f8e3a 생성 문맥)

- `RuntimeStructOps`·`RuntimeValueOps` 끝에 `constructWith`·`constructContext`(값 표 상수의 위치 초기화와 맞게 끝에 둔다), `detail::ConstructValue(ops, storage, allocator)`(두 표 모두 받는 템플릿), `detail::ConstructWithoutContext`(Fatal — constructWith가 있는 struct의 construct 자리). 등록(`RegisterStruct`)은 constructWith가 있으면 construct가 그 Fatal 함수인지 보고 레코드로 두 칸을 옮긴다, `StructValueOps`(XF6 값 연산 사본)도 옮긴다.
- 교체한 struct·값 생성: Core — 형식 지움 배열(성장·끝 넣기·자리 넣기·지울 원소 붙잡기), 형식 지움 Map struct 값, 형식 지움 Optional<struct> Emplace, 객체 밖 상자(ExternalBox), 분리 상자(DetachedValue 셋), InstancedStruct(둘), struct 멤버 codec 관찰 임시 값, StructRecord, ReflectionText 대입; Engine — AssetDatabase import 값, NodeGraphTools 레코드 텍스트, ScriptHost struct 기본값 그림. 그대로 둔 것: 클래스 객체 생성(`RuntimeTypeOps::construct` — 객체), 함수 호출 칸(`FunctionOps`), `StructElementOps`(참조 struct 원소 — C++ struct만, 런타임 struct는 강한 참조가 없어 오지 않는다), C++ 정적 `ValueOpsOf<T>`(이벤트·함수 묶기).
- 시험 `ConstructContext_RuntimeStructCarriesContext`(construct가 Fatal 함수가 아니면 등록 거부, 레코드·값 연산 사본이 문맥을 옮기고 ConstructValue가 문맥으로 만든다 — 형식 지움 배열 기본 원소·성장, Optional<struct> Emplace, Map struct 칸 포함). Foundation 전체·Engine Script·Asset·NodeGraph·Sparks 시험 통과.
- 리뷰 반영: UnrealExchange 머티리얼 그래프의 등록 struct 생성도 교체했고, 직접 construct 호출은 policy 검사 `struct-construct-calls`(PolicyChecks.StructConstructCalls — 허용 목록: RuntimeTypeOps.h 자신, 클래스 객체 생성 둘, 함수 frame, StructElementOps 둘, C++ ValueOpsOf 둘 — 이유와 함께)가 막는다. `constructWith`가 있고 `constructContext`가 null인 등록은 받는다(문맥 없이도 되는 런타임 생성 — 등록은 construct가 Fatal 함수인지만 본다). 남은 시험: InstancedStruct·StructRecord decode의 빠진 멤버·분리 상자 대상·TextAssignments 상자가 문맥으로 만드는지(f8e3c 런타임 struct로).

## 23. 구현(XF10a — f8e3c)

- `Private/ErasedExternalStruct.cpp`: `ErasedStructLayout`(멤버 `ErasedStructMember{id, type, inner}`·기본 이미지 칸 — `Assign`이 0 값 칸과 struct 멤버의 inner 기본 값을 만든다, `IndexOf`·`ValueSize`·`ValueAlignment`), 값 = 머리(배치 주소) + 멤버 칸(정렬 올림), `ErasedStructSlots`·`ErasedStructLayoutOf`, `MakeErasedStructOps(layout, nativeType, fields)`(construct = `ConstructWithoutContext`, constructWith = 기본 이미지 복사 — construct는 실패를 돌려줄 수 없어 할당 실패는 Fatal, destroy·copy(새 칸 뒤 칸 교환 — 강한 보장, 같은 배치만)·swap(칸 교환)·validateTree(struct 멤버), 멤버 thunk: encode(단일 값은 `ErasedSlotWireValue` + `EncodeFieldWire`, struct 멤버는 프레임 native 대조 뒤 `EncodeStructRecord`)·decode(1단계는 필드 스키마로 검증, 2단계 단일 값은 `ParseFieldValue` + `AssignErasedSlot`, struct 멤버는 `DecodeStructField`)·path(단일 값 끝 Read·Write는 `PathErasedSlotValue` — XF9와 같은 규칙, struct 멤버는 Descend), valueNativeType(enum은 형식 지움 표지, struct는 inner native)). XF9 칸 공용 연산을 공개했다(`ErasedSlotWireValue`·`CopyErasedSlot`·`PathErasedSlotValue`).
- 범위 밖(XF10b와 함께 — 사유와 함께 거부): 멤버 struct를 통째로 다루는 끝 단계(Read·Write AggregateValue), 멤버 단위 분리·붙이기(NoPathAccess), 컨테이너·Optional 멤버.
- 시험 `ErasedStruct_RuntimeStructValues`(int32·String·enum·엔진 struct 멤버, 기본 이미지 생성, 멤버 경로 읽기·쓰기·struct 멤버 Descend, `SaveStructRecord`·`LoadStructRecord` 왕복, 복사·교환). Foundation 전체 통과.
- 리뷰 반영: (1) weak 칸 쓰기(XF9 Map 값·XF10 struct 멤버)는 `PathCursor::CheckWeakTargetType`(TypeId 기반 사슬·interface — 같은 C++ 기반의 다른 런타임 클래스를 가른다)으로 본다. (2) 생성 문맥은 실패를 돌려준다 — `constructWith`·`ConstructValue`가 `Result<void>`(런타임 struct 기본 이미지 복사의 할당 실패는 OutOfMemory, 만든 칸은 소멸), Core·Engine 생성 지점은 모두 실패를 전파하고 저장소를 반환한다(형식 지움 배열 성장은 새 자리를 모두 만든 뒤 옮긴다 — 실패해도 옛 원소 그대로, `DetachedValue::ResetToDefault`는 새 값을 따로 만든 뒤 맞바꾸고 `Result`를 돌려준다). (3) struct 멤버의 끝 단계 분리·붙이기는 멤버 값 연산(분리 상자 진입은 `PathEnterErasedStruct`). (5) swap은 배치가 다르면 Fatal(무실패 계약 위반), 서로 다른 allocator의 값끼리는 칸 교환이 String·struct 저장소를 allocator와 함께 옮겨 안전하다. 단일 값 멤버의 끝 단계 분리·붙이기는 NoPathAccess로 남긴다(FieldValue 상자 — XF10b 때 정한다). 미선언 enum 멤버 decode는 `ParseFieldValue`의 필드 정책을 따른다. 남은 시험: weak 멤버 다른 클래스 거부, 기본 이미지 할당 실패 전파, struct 멤버 분리·붙이기, 다른 배치 copy TypeMismatch, 다른 allocator swap 뒤 소멸, 생성 struct와 wire byte 대조, 중첩 validateTree.

## 24. 설계(XF10b — 런타임 struct의 컨테이너·Optional 멤버, ScriptRuntime f8e3e1)

- **XF-D24 상자 멤버(위임):** 컨테이너·Optional 멤버는 새 저장 형식을 만들지 않고 객체 밖 필드가 이미 쓰는 상자를 멤버 칸에 담는다 — 칸 `structure`가 상자 값(힙), 칸 `inner`가 상자 값 연산이다(XF10a struct 멤버와 같은 칸 모양). 상자는 객체 밖 필드 함수표(`RuntimeExternalFieldOps` — `slot->value` 값 연산·`encodeValue`·`decodeValue`·`enter`·`inner`)로 서술하고, 멤버 thunk는 그 함수를 그대로 부른다. 그래서 상자 종류(생성 템플릿 `Array<T>`·`OrderedSet<T>`·`Optional<T>`, 형식 지움 XF5 `FieldValue`·XF7 `ErasedOptionalStruct`·XF8 `ErasedArray`·XF9 `ErasedMap`)마다 멤버 코드를 따로 두지 않는다 — 객체 밖 필드와 struct 멤버가 같은 wire·경로 규칙을 지난다. `ErasedStructMember`에 `box`(`const RuntimeExternalFieldOps*` — null이면 XF10a 멤버)·`valueNativeType`·`keyNativeType`(멤버 함수표 칸 — 객체 밖 필드 함수표와 같은 값, Map enum 키의 native 키 포함)를 더한다. `box`와 `inner`(struct 멤버)는 함께 쓰지 않는다(Assign이 InvalidArgument). host는 함수표·상자 값 연산을 배치보다 오래 쥔다(XF10a inner와 같다). 상자 함수표의 `context`·`load`·`prepareStore`·`commitStore`·`discardStore`는 멤버에서 부르지 않는다.
- **XF-D25 멤버 함수표 문맥:** 2단계 decode·encode·경로는 값 머리에서 배치를 읽지만, 1단계 decode는 값이 없어(structValue null) 상자를 찾을 수 없다. `RuntimeStructFieldOps` 끝에 `context`(`const void*` — 위치 초기화와 맞게 끝)를 더하고 런타임 struct 멤버 함수표는 배치 주소를 싣는다. 멤버 찾기는 `context` 배치의 `IndexOf(fieldId)`이고, 값이 있으면 값 머리의 배치가 그 배치인지 본다(다르면 TypeMismatch — 지금 FindMember와 같은 결과). 생성 코드는 null이다(쓰지 않는다).
- **상자 형식 채우기(불변식):** 형식 지움 상자는 원소·내부 형식을 상자 자신이 쥔다(XF5·XF7·XF8·XF9 불변식 — host load·decode 2단계가 채우고, 복사는 원본의 것을 옮긴다). 런타임 struct 값은 기본 이미지의 복사로 만들어지므로(XF-D23) 기본 이미지의 상자 칸에 형식이 있으면 모든 값의 상자에 있다. 그래서 `Assign`은 상자 칸을 상자 값 연산으로 만든 뒤 멤버의 `shapeBox`(`void (*)(const ErasedStructMember&, void* box)` — host가 채운다, 형식 지움 상자만, 생성 템플릿 상자는 null)를 부른다. 상자 함수표·형식 지움 상자 API는 그대로다.
- **codec:** encode는 `box->encodeValue(*box, 칸 structure, out, context)`. decode 1단계는 `box->decodeValue(*box, nullptr, owner, nullptr, field, context)`(객체 밖 필드 1단계와 같다). 2단계는 기존 상자에 덧쓰지 않고(상자 decode는 빈 상자를 전제할 수 있다 — 객체 밖 필드도 새 상자에 decode한다) 멤버의 allocator로 새 상자를 `ConstructValue` + `shapeBox`로 만든 뒤 decode하고 칸 상자와 교환한다(실패면 칸 그대로 — 강한 보장, 옛 상자는 새 상자 자리로 소멸). 지금 위치 프레임은 struct 레코드 codec이 멤버 스키마로 세운 것이라 객체 밖 필드 codec이 보는 `context.Field()`·`Current()`와 같다.
- **경로:** 끝 단계이고 선택자가 없는 Detach·Attach는 멤버 thunk가 상자 값 연산으로 한다(`DetachValue(*box->slot->value, 칸 structure, box->enter)`·`AttachValue(*box->slot->value, 칸 structure)` — 생성 `PathDetachedMember`와 같다; 상자 진입 함수의 Detach 처리는 분리 상자 루트 전용이라 거치지 않는다). 그 밖은 `box->enter(cursor, 칸 structure)`에 넘긴다 — 진입 함수는 "첫 단계가 상자에 담은 필드 자신"이라 멤버 단계와 같은 자리다(대상 종류·컨테이너 종류·enum 대조, Length·Clear·원소 선택자·Insert·Remove·원소 Descend·Optional Set·Reset 등). 끝 단계 통째 읽기·쓰기는 상자 규칙대로 AggregateValue다.
- **XF-D26 단일 값 멤버 분리·붙이기:** XF10a는 NoPathAccess로 남겼다. 분리 상자는 칸 자체(`ErasedSlot`)이고, 값 연산은 모든 칸 상자가 나누는 하나(`ErasedSlotValueOps()` — 크기·정렬 = ErasedSlot, native 키 `ErasedSlotNativeType()`, 생성 = 빈 칸, 복사 = `CopyErasedSlot`(새 칸 뒤 교환 — 대상 allocator), 교환 = 칸 이동 대입)다. 형식은 상자에 싣지 않는다: 분리 상자 진입 `PathEnterErasedSlot`은 지금 프레임의 필드(상자 루트의 첫 프레임은 상자가 담은 멤버 FieldSchema — `value` kind·TypeId, `frame.enumeration`, weak 기대 클래스)로 XF10a 단일 값 끝과 같은 규칙(대상 종류·enum 대조, 한 단계, Read·Write는 `PathErasedSlotValue`)을 따른다. 붙이기 범위는 Core 규칙 그대로 "분리해 온 바로 그 멤버 FieldSchema"다(`PathPrepareAttach` 끝 단계가 상자 필드와 끝 필드가 다르면 StaticTypeMismatch — 같은 struct 타입의 다른 값 같은 멤버에는 붙고, 다른 멤버·다른 struct에는 붙지 않는다; 생성 struct도 같다). 그래서 공유 native 키로도 int 칸이 String 멤버에 놓이지 않는다.
- **struct 멤버 통째 읽기·쓰기:** 생성 struct 멤버도 AggregateValue라(`PathMember` — 끝 단계 struct) 같은 규칙으로 둔다(XF10a "범위 밖" 목록에서 지운다).
- **값 연산:** destroy·copy·swap은 칸 단위 그대로(상자 칸도 `structure`+`inner` — XF9 칸 정규형). validateTree는 상자 값 연산의 validateTree도 부른다(struct 원소 배열·`S?` 안 검증 hook). 강한 참조는 여전히 없다(상자 원소는 weak만 — host가 강한 참조 원소 상자를 멤버로 주면 Assign이 InvalidArgument다: 상자 값 연산 native 키로는 판정할 수 없으므로 host 계약으로 적고, Core 등록 `ResolveValueTypes`의 값 struct 조건이 원소 struct를 본다).
- **자기 참조:** 멤버 상자의 원소 struct가 그 struct 자신(`S { Kids: Array<S> }`)이면 Core 등록이 원소 레코드를 찾지 못한다(NotFound — 원소 struct는 먼저 등록). 이 단계는 받지 않는다(host가 사유와 함께 건너뛴다 — ScriptRuntime f8e3e2). 받으려면 등록이 자기 레코드를 원소 대상으로 허락하고(의존 계수에서 자기 제외), 상자 inner가 등록 전 배치의 값 연산을 쓰면 된다 — 후속 XF10c(ScriptRuntime f8e3e3)로 둔다.
- **시험(Core — 가짜 배치):** 멤버 `Array<int32>`(생성 템플릿 상자)·`Array<enum>`(XF8)·`Map<String, int32>`(XF9)·`Optional<int32>`(생성 템플릿)·`Optional<enum>`(XF5)·`Optional<struct>`(XF7)·`Set<String>`(생성 템플릿)을 담은 런타임 struct: 기본 이미지(형식 채움·기본 원소), 클래스 필드·배열 원소로 쓴 값의 `SaveStructRecord`·`LoadStructRecord` 왕복과 같은 멤버를 가진 생성 struct와 wire byte 대조, 1단계 decode의 잘못된 wire 거부(값 없이), 2단계 decode 실패면 칸 그대로, 경로(Length·원소 읽기·쓰기·Insert·Remove·Map 키 넣기·Optional Set·Reset·원소 struct Descend), 상자 멤버 Detach·Attach(다른 값 사이), 단일 값 멤버(int32·String·enum·weak) Detach·Attach, 다른 형식 칸 붙이기 거부, 복사·교환·validateTree(원소 struct hook), Assign 거부(box·inner 함께).
- **리뷰 반영(설계):** (1) XF-D26의 형식 대조는 Core Attach 끝 단계의 필드 레코드 대조가 이미 하므로 `constructContext`에 형식을 싣지 않는다(생성 문맥 칸의 의미를 겹치지 않는다) — 진입은 프레임 필드로 형식을 읽는다, 붙이기 범위는 같은 멤버 FieldSchema. (2) 상자 진입 함수의 분리 상자 전용 가정은 끝 단계 Detach·Attach(`RootBoxValueOps` 대조)에만 있어 멤버 thunk가 가로채면 닿지 않는다(생성 템플릿 상자의 진입은 스스로 처리 — 같은 결과). XF5 상자 진입은 상자 kind·type을 기준으로 삼으므로 `shapeBox`는 형식 지움 상자에 필수다. (3) 2단계 decode는 새 상자에 받는다(struct 원소 배열 decode는 덧붙인다). struct 원소 상자의 decode는 지금 프레임의 struct view가 원소 struct이길 요구한다 — 런타임 struct 레코드 codec이 멤버 프레임에 원소 레코드를 싣는지 시험으로 고정한다. 시험 더함: 상자·단일 값 멤버의 같은 멤버 붙이기 성공과 다른 멤버·다른 struct 거부, `Array<S>` 원소 S 안의 상자 멤버 decode 프레임, `Map<enum, S>` 멤버의 `keyNativeType` 등록 대조.

## 25. 구현(XF10b — f8e3e1)

- `RuntimeStructFieldOps::context`(끝 칸), `ErasedStructMember{box, valueNativeType, keyNativeType, shapeBox}`, `ErasedSlotValueOps()`·`PathEnterErasedSlot`(ExternalFieldOps.h). `Private/ErasedExternalStruct.cpp`: 멤버 찾기는 함수표 문맥의 배치(`FindMember` — 값이 있으면 머리 배치 대조), 상자 멤버 encode·1단계 decode(상자 null)·2단계 decode(칸 allocator의 새 상자 + `shapeBox` 뒤 decode, 성공하면 칸 교환)·경로(끝 단계 선택자 없는 Detach·Attach는 상자 값 연산, 그 밖은 `box->enter`), 단일 값 끝 `SlotEnd`(Read·Write·Detach·Attach — 칸 상자 `SlotBoxOps`: 빈 칸 생성·대상 allocator 새 칸 복사 뒤 교환·칸 교환), `PathEnterErasedSlot`(형식은 지금 프레임 필드), `Assign`(box·inner 함께·불완전 상자 함수표 InvalidArgument, 상자 기본 값 + `shapeBox`), `ValidateStruct`는 칸 inner(struct·상자 멤버 함께), `MakeErasedStructOps`가 context·상자 멤버 native 키를 채운다.
- 시험 `ErasedStruct_BoxedMembers`(ObjectSerialization): 멤버 `Array<int32>`(생성 템플릿)·`Array<enum>`(XF8)·`Optional<int32>`(생성 템플릿)·`Optional<enum>`(XF5 — `shapeBox`가 present false)·`Array<struct>`(XF8 struct 원소)·`Optional<struct>`(XF7) — 기본 값 빈 상자(형식 채움), 원소 넣기·struct 원소 멤버 쓰기·Optional 쓰기·Emplace·내부 멤버 쓰기, Record 왕복(원소 struct 프레임 포함), 상자·단일 값 멤버(int32·String) Detach → 다른 값 같은 멤버 Attach, 분리 칸 상자 위 읽기·쓰기, 다른 멤버 Attach 거부(TypeMismatch), 복사, box·inner 함께 Assign 거부, 누수 없음. Foundation ErasedStruct·External·ConstructContext, EngineTests Script 통과.
- 리뷰 반영: Assign 실패 뒤 배치는 쓸 수 없다는 주석, 헤더 절 제목, struct 원소 배열·`Optional<struct>` 멤버의 codec 프레임 시험. 남은 시험: `Map<String, int32>`·`Map<enum, struct>`(키 native 대조)·`Set<String>` 멤버, 1단계 잘못된 wire 거부·2단계 실패 뒤 칸 그대로, 상자 멤버 Remove·Clear·Map 키 넣기·지우기, 칸 상자 String·enum·weak(기대 클래스 거부) Detach·Attach, 상자 멤버 swap·다른 allocator swap 뒤 소멸, 상자 원소 struct의 validateTree hook, 같은 멤버 생성 struct와 wire byte 대조.

## 26. 자기 참조 struct(XF10c — ScriptRuntime f8e3e3)

목표: 상자 멤버의 원소·값·내부 struct가 등록 중인 struct 자신인 런타임 struct(`Node { Kids: Array<Node> }`·`Map<K, Node>`)를 받는다. 값 크기는 유한하다(상자는 원소를 따로 할당한다 — 빈 컨테이너가 기본값).

- **XF-D27 자기 대상 해석:** `RegisterStruct`의 `ResolveValueTypes`는 대상 TypeId가 등록 중인 스키마 자신이면(`schema.id`) 찾지 않고 자기 표지로 둔다. 허용 자리는 상자 간선만이다: 원소 배열(Array)·Optional·Map 값(FieldTargetType이 Struct이고 field.value.kind가 Array·Optional·Map). 직접 struct 멤버(`value.kind == Struct`)·정적 배열의 자기 대상은 값이 무한이라 InvalidArgument다. native 대조는 등록하는 함수표의 `ops.nativeType`과 한다(아니면 TypeMismatch). 레코드를 만든 뒤 공개(PublishLocked) 전에 그 칸의 `fieldTypes[i]`를 새 레코드로 채운다. 형질 전파가 끝난 뒤 자기 형질로 원소 자리 조건을 다시 본다(비자기 대상과 같은 규칙 — Optional·Map 값 자리는 강한 참조 금지, 원소 배열은 강한 참조 + Registry 컨테이너 금지, WorldOnly 소유자 요구는 ownerWorldOnly 규칙). 위반은 InvalidArgument다.
- **XF-D28 의존 계수:** 자기 대상은 `dependents`를 올리지 않는다(올리면 자기 해제가 늘 Busy). `Unregister`의 감소도 `target == record`면 건너뛴다. 형질 전파(깊이·강한 참조·Required·WorldOnly·Name·weak·InstancedStruct)는 자기 대상을 건너뛴다 — 자신의 형질은 다른 멤버로 이미 정해지는 고정점이다(자기를 담는 것은 형질을 더하지 않는다). 깊이(`depth`)는 자기 간선을 세지 않는다 — 정적 깊이(자기 간선 밖 struct 단계)다. 해제 경로(`Unregister`·retire 수거)의 의존 감소는 모두 자기 대상을 건너뛴다.
- **XF-D29 타입 그래프 정적 순회:** 레코드의 `fieldTypes`를 데이터 없이 재귀로 내려가는 곳은 자기 간선에서 멈춘다. 전수 확인 결과(설계 교차 검증): 멈춤이 필요한 곳은 `EditDefaults.cpp` `StructHasEditLimits`(Optional 멤버를 내려간다 — 시작 struct와 같은 view면 멈춘다) 하나다. 그 밖(`OverrideSet` `ExpandLeaves`·`ResetReferenceMembers`·형질 전파·`CheckInstancedStructContent`·host `LayoutCoversAllMembers`)은 struct 값 멤버만 내려가거나 형질만 봐서 자기 간선(상자)을 타지 않는다. 경로·codec·ClassDefaults·Graph·ReflectionText·Config 순회는 데이터 구동이다.
- **XF-D31 데이터 깊이 불변식:** Core의 고정 크기 스택(codec 위치 프레임 `MaxPropertyPathSteps`·decode Record 스택 `MaxRecordDepth`·경로 단계)은 struct 값의 위치 깊이 + 담긴 깊이 ≤ `MaxStructDepth`를 전제한다(InstancedStruct 11절 규칙과 같다). 자기 참조 struct는 정적 깊이가 이것을 보장하지 않으므로 값의 데이터 깊이(struct 값 단계 수 — 자기 상자 원소를 따라 센다)를 불변식으로 지킨다: 깊이를 늘리는 길마다 위치 + 깊이 > `MaxStructDepth`면 CapacityExceeded(원인과 함께)이고 아무것도 바꾸지 않는다. 길: 경로 원소 넣기·Map 항목 넣기·Optional Emplace(위치 + 원소 정적 깊이 — `CheckInstancedStructDepth`와 같은 식), Attach(위치 + 상자 데이터 깊이 — `detail::ErasedStructDataDepth`가 상자 값을 따라 센다, 한도 + 1에서 멈춘다), decode(Record 스택 한도 — 이미 CapacityExceeded), 등록하는 쪽의 외부 입력(ScriptRuntime VM → 엔진: VM 버퍼 깊이를 쓰기 전에 잰다). 복사·기본 생성은 깊이를 늘리지 않는다. 불변식 아래에서 encode·`BuildPath`는 한도를 넘지 않는다(넘으면 계약 위반 — 지금처럼 Fatal). 한도는 최상위 필드의 트리가 16단계다(깊은 그래프는 Registry 객체 참조로 만든다 — 값 트리는 얕은 구조용).
- **XF-D30 상호 재귀:** 서로를 상자로 담는 struct 둘 이상(`A { Bs: Array<B> }`·`B { As: Array<A> }`)은 이 단계에서 받지 않는다(한 레코드씩 등록하므로 앞 struct가 뒤 struct를 찾지 못한다 — 묶음 등록이 필요하다). 등록하는 쪽(ScriptRuntime)이 사유와 함께 건너뛴다. 자기 참조만으로 트리·그래프 값의 흔한 모양(`Node`)을 덮는다.
- **시험(ObjectSerialization ErasedStruct):** `Array<self>`·`Map<String, self>`·`Optional<self>` 멤버 struct 등록, 원소 넣기·2단계 원소 멤버 쓰기·Record 왕복(중첩 2단계), 복사, 해제가 Busy 아님(자기 계수 없음), 직접 멤버·정적 배열 자기 대상 InvalidArgument, native 불일치 TypeMismatch, 자기 struct를 담은 다른 struct의 형질·깊이, 깊이 한도 경계(넣기·Emplace·Attach 직전 성공·직후 CapacityExceeded, 깊은 Record decode 거부), `Optional<self>` 둘인 struct의 EditDefaults 검사가 끝난다.
- **XF-D32 InstancedStruct·독립 Record(리뷰 반영):** InstancedStruct 깊이 규칙(위치 + 담긴 struct 정적 깊이)은 자기 참조 struct의 데이터 깊이를 보지 못한다(정적 깊이는 자기 간선을 세지 않는다 — 자기 참조 struct를 struct 멤버로 담은 struct도 같다). InstancedStruct 값은 템플릿 생성 코드로만 다뤄 형식 지움 깊이 계산을 넣을 자리가 없으므로, 등록 형질 `containsSelfReference`(자기 간선 또는 그 형질을 가진 struct 멤버·원소 — `StructView::ContainsSelfReference()`)를 두고 `CheckInstancedStructContent`가 거부한다(InstancedStruct<Base>의 Base도). 독립 struct Record(`SaveStructRecord`·`LoadStructRecord` — 위치 0의 값 루트)는 받는다: 저장은 값의 데이터 깊이(`detail::ErasedStructDataDepth`)가 `MaxStructDepth`를 넘으면 CapacityExceeded, 읽기는 Record 스택 한도가 막는다.
- **구현에서 정한 점(개정 26):**
  - 등록: `ResolveValueTypes(..., self, selfNative)` — 자기 대상은 `RegisterStruct`만 준다. 자기 대상 자리의 형질 조건은 하나로 줄였다: 자기 struct가 강한 참조를 담으면 어느 자기 자리(원소 배열 포함 — 자기 원소 배열이 참조 struct 원소 배열이 되어 원소가 Registry 컨테이너를 담게 된다)든 InvalidArgument다.
  - 데이터 깊이: `ErasedStructMember::depth`(담긴 생성 struct의 정적 깊이 — 등록하는 쪽이 lease의 `Depth()`로 채운다)와 `detail::ErasedValueDataDepth`·`ErasedDefaultDataDepth`. 런타임 struct 내용은 칸의 값 연산(`slot.inner`)을 따라 센다. `PathCursor::PositionDepth()`(분리 상자 `position_`과 같은 식)·`CheckDataDepth()`가 원소 넣기·Map 항목 넣기·Optional Emplace·`AttachValue`·`AttachExternal`에서 부른다 — 사유는 `PropertyPathError::TooDeep`(CapacityExceeded).
  - 자기 값 연산(`RuntimeValueOps`)은 배치 `Assign` 뒤 `detail::StructValueOps(const RuntimeStructOps&, out)`(새 overload)로 채운다 — 상자·형식 채우기는 주소만 쥔다(native 키만 먼저 정한다).
  - decode 깊이와 `Optional<self>` EditDefaults 종료는 기존 한도(Record 스택·`StructHasEditLimits` 깊이 인자)와 자기 멈춤으로 지켜지며 따로 시험하지 않았다. 남은 시험 빈틈(리뷰 권장): 데이터 깊이 정확히 16인 트리의 가장 깊은 노드에서 `BuildPath`를 부르는 진단(미해결 Soft 참조 등)으로 프레임 17을 밟는 왕복, 손으로 만든 17단계 바이트 decode가 CapacityExceeded인지 — 런타임 struct 멤버에 Soft 참조가 생길 때(EI5) 함께 넣는다.
  - 시험(`ErasedStruct_SelfReference`): `Array<self>`·`Optional<self>` 등록, `ContainsSelfReference`와 InstancedStruct 담기 거부, native 불일치 TypeMismatch, 직접 멤버 InvalidArgument, 15단계 사슬(값 깊이 16)과 그 아래 넣기·Emplace CapacityExceeded(TooDeep), 한 단계 위 Emplace 성공, Record 왕복, Attach 위치 경계(위치 1 성공·위치 2 거부), 깊은 값 복사, 해제(Busy 아님). `Map<K, self>`는 ScriptRuntime 시험이 덮는다.

## 27. 런타임 참조 칸(XF11 — ScriptRuntime f9)

목표: 소유 component 필드(`let PickupRange = SphereCollider(Radius: 200.0)`)를 선언 subobject(Prefab 10절)의 소유 필드로 받는다. 소유 필드는 강한 `ObjectRef`이고 Core가 객체 안 주소로 쓴다(`CreateDeclaredSubobjects`의 `SetEdge`·trace·참조 위치 표·`SubobjectDefaultsContext`) — 객체 밖 필드(VM 저장소)가 될 수 없다(8절). UE BlueprintGeneratedClass가 부모 C++ 크기 뒤에 자기 property 저장소를 붙이는 것과 같이, 손 함수표 타입이 native 기반 크기 뒤에 강한 참조 칸을 붙인다.

- **XF-D33 칸 선언·배치:** `RuntimeTypeOps::referenceSlotCount`(기본 0)는 이 타입(기반 사슬의 칸 포함 — 파생은 기반 칸 수 이상, 앞 칸은 기반과 같은 뜻)이 가진 강한 참조 칸 수다. `ops.size`는 native 크기 그대로 두고 Core가 칸을 저장소 꼬리에 둔다: 칸 시작 = `AlignUp(ops.size, alignof(ObjectRef<Object>))`, 저장소 크기 = 칸 시작 + 수 × `sizeof(ObjectRef<Object>)`(handle 하나 — standard-layout), 할당 정렬 = `max(ops.alignment, alignof(ObjectRef<Object>))`. 저장소 크기는 `detail::ObjectStorageSize(ops)` 하나로 구하고, 할당과 **모든 소유자 저장소 범위 검사**(`SetEdge`·컨테이너 간선·Batch 검사 — 지금 `Ops().size`까지만 받는다)가 이것을 쓴다(칸 간선이 범위 안이어야 한다). 칸이 있는 기반의 파생(손 함수표)은 `ops.size`·`alignment`를 바꾸지 않는다(InvalidArgument — 칸 k의 객체 기준 위치가 사슬 안에서 하나로 정해져 필드 함수표·소유 필드 주소가 같은 식을 쓴다; 스크립트 클래스는 이미 `baseOps.size`다). 칸은 native 생성자 직후(host attach 전) null로 채우고 소멸은 할 일이 없다(handle은 trivially destructible). 칸의 객체 기준 위치는 첫 객체에서 정한 기반 위치(`TypeLease::ObjectOffset`)로 셈한다 — 칸 주소 = 객체 주소 − 기반 위치 + 칸 시작 + k × 칸 크기. 칸이 있으면 `hasStrongReferences`가 참이어야 한다(InvalidArgument). 상한은 `MaxClassSubobjects`와 같은 `MaxReferenceSlots`(넘으면 CapacityExceeded) — 칸은 지금 소유 필드만 쓴다.
- **XF-D34 trace·GC:** lease로 trace하는 자리(클러스터 구성·생성 검증·관찰자 Commit/Discard 계수)는 `ops.trace` 뒤 칸을 같은 visitor로 방문하는 Core helper(`detail::TraceObject(lease, object, visitor)`)를 부른다. GC 표식은 공유 `GcType`으로 trace하므로(표 없는 경로 `VisitStrongEdges`·클러스터 표식) `GcType`이 칸을 가진다: 키(TR-D13 내용 키 — `AcquireGcType`은 첫 객체 생성 전이라 기반 위치를 모른다)에 저장소 기준 칸 시작(`AlignUp(ops.size)`)과 칸 수를 더하고(같은 trace는 같은 native 배치다), 객체 기준 칸 위치는 첫 객체의 `PrepareReferenceLayout`에서 채운다. 표 경로는 표 끝에 칸을 `Single`로 덧붙이고, 표 없는 경로는 `trace` 뒤 칸을 방문한다. Debug 표·trace 대조는 기준을 trace + 칸으로 둔다(칸을 덧붙인 표가 trace만과 어긋나지 않게).
- **XF-D35 칸 필드 함수표:** 칸 하나를 필드로 내보이는 연산은 Core가 만든다: `MakeReferenceSlotFieldOps(Guid fieldId, uint32 slot)`(`RuntimeFieldOps::referenceSlot`에 칸 번호 — 그 밖 필드는 `NoReferenceSlot`). read(게시 객체 — handle을 `FieldValue::reference`로), writeStaged(트랜잭션 `SetReference` — 복원·생성), encode·decode(`EncodeThroughFieldValue`·`DecodeThroughFieldValue`), 경로 thunk는 없다(최상위 단일 값은 read·writeStaged가 맡는다 — 칸 아래 경로가 없다). 게시 객체 write는 없다(칸 필드는 ReadOnly 소유 필드만이다). 등록은 칸 필드가 ObjectReference 단일 값·`referenceSlot < referenceSlotCount`·칸마다 필드 하나인지 본다(InvalidArgument). revision 배치 대조(`HasSameObjectLayout`)는 `referenceSlotCount`와 필드마다 `referenceSlot` 번호가 같아야 같은 배치다. 기록 모드 임시 인스턴스(ClassDefaults `TemporaryInstance`·`TemporarySubobjectSet`)는 칸 있는 타입을 Unsupported로 거른다(지금은 손 함수표 거부로 오지 않는다 — 방어).
- **XF-D36 소유 필드 = 칸:** `RuntimeSubobjectOps::referenceSlot`(기본 `NoReferenceSlot`)이 있으면 `field`는 null이고 소유 필드 주소는 칸 주소다. 소유 필드 주소를 쓰는 모든 곳(`CreateDeclaredSubobjects`·`DeclaredSubobject`·`RestoreDeclaredSubobjectList`·`ClearSubobjectField`·`SubobjectDefaultsContext::Find`)은 `detail::SubobjectFieldAddress(lease, entry, owner)` 하나로 구한다. `ValidateSubobjectList`는 둘 중 정확히 하나(`field` 또는 칸)를 요구하고, 칸이면 그 필드의 `RuntimeFieldOps::referenceSlot`이 같은 칸인지 본다.
- **XF-D37 기본값 hook 문맥:** `SubobjectDefaultsContext`에 `DeclaringType()`(지금 부르는 hook을 가진 사슬 클래스의 lease — 손 함수표 hook이 자기 문맥을 `Ops().externalInstance.context` 등에서 찾는다), `IndexOf(Guid subobjectId)`(펼친 표 번호, 없으면 `NoIndex`), `Subobject(index)`(Object*), instancing 모드의 `Transaction()`·`SubobjectHandle(index)`(기록 모드면 null·null handle)를 더한다. 런타임 hook은 `PathTarget::Staged(*Transaction(), SubobjectHandle(index))`로 경로 쓰기를 한다(공개 전 subobject — Registry 잠금 밖, 트랜잭션 소유 스레드). 기록 모드(subobject 기본값 레코드 — 손 함수표 소유 클래스는 Unsupported라 지금 오지 않는다)에서 Transaction이 null이면 런타임 hook은 Unsupported를 돌려준다.
- **XF-D38 시험(ObjectRuntime — 계획):** 손 함수표 타입(칸 2)의 칸 null 시작·칸 SetEdge 범위 안·칸 끝 바로 밖 주소 거부·칸만이 붙잡은 객체가 GC에 살아남고 칸을 비우면 회수된다(참조 위치 표 있는·없는 기반 둘), 같은 trace의 칸 수가 다른 두 타입의 GC 항목 분리, 칸 필드 read·staged 쓰기·graph 왕복, 칸 소유 필드 subobject 생성·배선·`RestoreDeclaredSubobjectList`, `DeclaringType`·`Transaction` hook 경로 쓰기, Debug 표 대조가 칸 있는 표에서 Fatal 아님, 등록 거부(칸 수 초과·`hasStrongReferences` 거짓·칸 번호 밖·칸 공유·`field`와 칸 둘 다/둘 다 없음·칸 있는 기반의 파생이 size를 바꿈), revision 대조(칸 수가 다르면 다른 배치).
- **구현에서 정한 점(개정 28):**
  - 배치 helper는 `detail::ReferenceSlotStart`·`ObjectStorageSize`·`ObjectStorageAlignment`(RuntimeTypeOps.h)이고, 칸 주소는 `TypeLease::ReferenceSlot(object, k)`(기반 위치 기록 전·칸 번호 밖이면 null)다. 칸 null 채우기는 `ObjectRef<Object>` placement 생성이다(Registry 생성 — 기반 위치 기록 뒤, attach 앞). `NoReferenceSlot`은 `NumericLimits<uint32>::Max()`다.
  - trace helper `detail::TraceObject`는 기반 위치가 없으면 Fatal이다(살아 있는 객체에는 생길 수 없다 — 소유 필드 주소 helper와 같은 규칙). GC 쪽은 `GcType::TraceWithReferenceSlots`다. `PrepareReferenceLayout`은 객체 기준 위치 인자(`objectOffset`)를 받는다(생성·revision 교체가 넘긴다).
  - 칸 필드 함수표(`ReferenceSlotFields.cpp`): `writeStaged`는 present가 거짓인 값(Record의 null 참조 — 파괴된 선언 subobject를 저장한 것, Prefab 10.4절)을 null로 받는다(생성 `ObjectRef` 필드와 같다 — 복원이 `RestoreDeclaredSubobjectList`의 되돌림에 닿게). 대상 타입은 스키마 기대 타입의 파생인지 TypeId로 본다(TypeMismatch). 게시 객체 `write`는 Unsupported 안전장치다(ReadOnly라 오지 않는다).
  - 등록: 칸 필드는 `FieldSchema::kind = ObjectReference`·ReadOnly여야 하고 Notify·객체 안 접근 칸(storage·getter·setter·path)을 거부한다(통지는 storage 주소로 필드를 찾는다 — 조용히 빠지는 통지 대신 거부). 칸 있는 기반의 파생은 기반 칸 필드를 같은 FieldId·같은 칸 번호로 가져야 하고, 새 칸 필드는 기반 칸 수 뒤다(InvalidArgument). ClassDefaults는 기록 모드(`BuildSubobjectDefaults` 소유자)뿐 아니라 클래스 레코드(`BuildDefaults`)·subobject 타입 반복에서도 칸 있는 타입을 ManualFields로 거른다(방어).
  - `SubobjectDefaultsContext::SetDeclaringType`은 공개다(ObjectRuntime 내보내기 함수 friend 선언이 dllimport 속성과 어긋나 — 주석으로 hook이 부르지 않는다고 적었다).
  - 시험(`ReferenceSlot_*` 9개): 칸 소유 필드 subobject 생성·`DeclaredSubobject`·hook 문맥(`DeclaringType`·`IndexOf`·`Transaction`·staged 경로 쓰기)·칸 필드 읽기·ReadOnly 쓰기 Unsupported·`ClearSubobjectField`, 칸 null 시작·staged 쓰기·present 없는 값 null·TypeMismatch·GC 생존과 회수(표 켬·끔, 같은 trace 두 타입), 소유자 범위(마지막 칸 안·칸 끝 밖 InvalidArgument), 버린 트랜잭션의 칸 간선(대상 회수), revision 교체 뒤 GC(표 켬·끔), 등록 거부(칸 수 상한·잎·칸 번호 밖·칸 공유·ReadOnly 아님·Notify·storage·항목 접근자와 칸 둘 다/둘 다 없음/다른 칸·파생 size·칸 수·상속 칸 번호 바꿈·상속 칸 필드 뺌), revision 배치 대조. graph 왕복(encode·decode·null 포함)과 `RestoreDeclaredSubobjectList`의 칸 경로는 생성 코덱이 있는 소유 클래스가 필요해 ScriptRuntime f9c 시험이 덮는다. 클러스터 `LeaveTrace`·`VerifyClusterLedger`의 칸 간선은 같은 helper를 쓰며 따로 시험하지 않았다.

## 28. 형식 지움 Map의 Text 값(XF9b — ScriptRuntime EI5b4c2)

- **배경:** 스크립트 `Map<K, Text>`(ScriptRuntime 19장 23.14절)는 형식 지움 Map 상자(XF-D20)에 둔다. 칸(`ErasedSlot` — bits·Guid·String·struct)은 Text를 담지 못했다. Text는 키·Set 원소 종류가 아니므로(같음이 문구 정체성이 아니라 wire byte — 리플렉션 B9l) **Map 값 자리만** 넓힌다.
- **XF-D33 Text 값 칸:** `ErasedSlot`에 `Text localized`를 더한다(Map 값 Text — 그 밖의 칸에서는 빈 Text). 노드는 문구 allocator(프로세스 수명 — Localization 4.8절)에 있어 칸 allocator와 무관하고, 사본은 노드 공유 `Clone`(할당 없음)이다. 이동 생성은 출처를 비우고 이동 대입은 칸 교환에 함께 넣는다. 해시·같음(키 전용)은 보지 않는다. 크기: 칸이 포인터 하나만큼 커진다(XF-D20 크기 trade-off와 같은 기록).
- **규칙(생성 `OrderedMap<K, Text>` — MapFieldCodec·PathValue와 같다):**
  - 값 종류: `MapValueKind`가 Text를 받는다(decode 형식 대조·등록).
  - 칸 변환: 입력(경로 쓰기·host `AssignErasedSlot`)은 `value.text.Clone()`, 칸 → FieldValue(`SlotValue`·`CopyErasedSlotValue` — encode·previous·removed)는 `slot.localized.Clone()`, 칸 복사(`CopyErasedSlot`)도 Clone이다.
  - encode: Text 값은 가변 칸이라 항목마다 writer `Check`, 값은 `WriteValueWire`의 Text(영속 형태 — 생성 `WriteTextValue`와 같은 byte).
  - decode: 1단계는 생성과 같이 형태·원문을 검사하고 원문 byte를 2단계 몫(2 × 문자열 byte)에 센다. 2단계는 `MakeParsedText`(Empty·Invariant·Localized·CodeLiteral)로 칸을 채운다(실패는 그 오류 — 생성과 같다).
  - 경로: 값 Read·Write는 `PathCursor::ReadTextValue`·`WriteTextValue`(고정 아래 새 노드 준비, 게시는 노드 교환, 옛 노드는 고정 밖에서 반환 — 생성 `PathValue<Text>`와 같다). 없는 키의 Write는 `InsertMapValue`(입력 Clone — previous present = false), EraseKey removed는 옛 값 Clone.
- **대상 밖:** 런타임 struct(XF10)의 단일 값 Text 멤버는 이 칸을 쓰지 않는다(ScriptRuntime은 Text 멤버를 엔진 Text 상자 멤버로 둔다 — 19장 23.12절). 칸 배치가 Text 단일 값 멤버를 받게 할지는 소비자가 생길 때 정한다.
- **시험(`ErasedExternalMap_SetAndMapFields`에 상자 하나 — `Captions: Map<int32, Text>`):** 없는 키 Write(previous present = false), 있는 키 교체(previous는 옛 Text — `IsIdentical`), Read, EraseKey removed, 그래프 왕복에서 Invariant·Localized 형태가 그대로(`IsIdentical`), 빈 Text 값 왕복.

## 29. 런타임 struct의 ClassRef 멤버(XF10d — ScriptRuntime EI5g4a)

- **배경:** Sparks struct의 `Class<T>` 멤버(ScriptRuntime 23장 27.7절)는 런타임 struct(XF10)의 단일 값 칸에 둔다. 칸 변환이 ClassReference의 Guid를 옮기지 않아 쓰기가 칸에 남지 않고 읽기는 null이었다.
- **XF-D34 ClassRef 칸:** 칸의 `guid`가 클래스 TypeId다(Soft의 에셋 Guid와 같은 자리 — `bits`·`text`는 비어 있다).
  - 칸 변환: 입력(`AssignInput` — 경로 쓰기·decode 2단계·host `AssignErasedSlot`)과 wire 조회 view(`ParsedView`)는 `value.guid`, 칸 → FieldValue(`SlotValue` — encode·읽기·previous)는 `slot.guid`다.
  - 경로 쓰기: 등록·스키마 Base 파생은 검증 지점(PathRunner `ValidateClassReference`)이 이미 본다. 칸은 정적 Base가 없으므로 `CheckClassTarget(NativeTypeKey<Object>(), 지금 칸 값)`으로 Deprecated 규칙(같은 값의 재기록만)을 생성 `PathValue<ClassRef>`와 같게 본다.
  - codec: encode는 `EncodeFieldWire`, decode는 `ParseFieldValue`(ClassRef 조회·정책 — `ResolveClassReference`)로 생성 필드와 같은 wire다.
- **대상 밖:** Map 키·값과 Set 원소(`KeyKind`·`MapValueKind`)는 넓히지 않는다(ScriptRuntime EI5g4d에서 정한다 — 30절 XF10e).
- **시험:** ScriptRuntime `ScriptFieldTypes_ClassFields`의 struct 멤버 `Recipe.Made` — VM 쓰기 → 칸(Optional struct 필드 안), 경로 읽기, 그래프 왕복.

## 30. 형식 지움 Set·Map의 ClassRef 키·값(XF10e — ScriptRuntime EI5g4d)

- **배경:** Sparks `Set<Class<T>>`·`Map<Class<T>, V>`·`Map<K, Class<T>>`(ScriptRuntime 23장 27.11절)는 형식 지움 Set·Map(XF9)에 둔다. 칸의 키 종류에 ClassReference가 없어 등록이 상자를 만들지 못했다.
- **XF-D35 ClassRef 키:** `KeyKind`에 ClassReference를 더한다. Map 값 종류(`MapValueKind`)는 키 종류를 포함하므로 Map 값도 열린다. 칸은 XF-D34와 같다(`guid`가 클래스 TypeId).
  - 경로 키 view(`KeyView`)는 `key.guid`를 둔다. 해시·같음은 칸 view(bits·guid·text)라 그대로다.
  - 키 넣기(Map 키·Set 원소): 등록·스키마 Base 파생은 지금처럼 넣기 준비(`PrepareInsertedKey`)가 본다. 정적 Base는 Object라 `CheckKeyClass`는 부르지 않는다(늘 통과한다).
  - 새 Map 값 넣기(`InsertMapValue`): 생성 `InsertMapValue`처럼 `CheckClassTarget(NativeTypeKey<Object>())`를 본다. 있는 값 쓰기는 XF-D34대로 `ValueAccess`가 본다.
- **시험:** Core 전용 시험은 더하지 않았다. ScriptRuntime `ScriptClassBinding_SetAndMapKeys`가 이 칸을 쓴다: VM 쓰기 → 칸(Set 원소·Map 키·Map 값·struct 멤버 Map 키), 경로 키 읽기·넣기, Base 밖 키·값 넣기와 있는 값 쓰기 거부, 그래프 왕복.

## 31. 형식 지움 칸의 Guid 키·값·멤버(XF10f — ScriptRuntime EI5g5b)

- **배경:** Sparks `InputAction`의 엔진 칸은 액션 실효 id Guid다(ScriptRuntime 23장 27.13절). 원소·키·값과 Sparks struct 멤버(27.15절)는 형식 지움 Map(XF9)과 런타임 struct(XF10)의 칸에 둔다. 칸의 종류에 Guid가 없다.
- **XF-D36 Guid 칸:** 칸의 `guid`가 값이다(ClassRef XF-D34와 같은 자리 — `bits`·`text`는 비어 있다).
  - `KeyKind`(Set 원소·Map 키)에 Guid를 더한다. Map 값 종류는 키 종류를 포함하므로 Map 값도 열린다.
  - 칸 변환: 경로 키 view(`KeyView`), wire 조회 view(`ParsedView`), 입력(`AssignInput` — 경로 쓰기·decode 2단계·host `AssignErasedSlot`), 칸 → FieldValue(`SlotValue`)가 guid를 옮긴다. 해시·같음은 칸 view라 그대로다.
  - 런타임 struct 단일 값 Guid 멤버도 같은 칸 변환을 쓴다.
  - 대상 검증은 없다(ClassRef의 `CheckClassTarget`에 해당하는 것이 없다). codec은 생성 Guid 필드와 같은 wire(`EncodeFieldWire`·`ParseFieldValue`)다.
- **시험(구현 — 개정 33):** `ErasedExternalMap_SetAndMapFields`에 `Links: Map<Guid, Guid>`·`Marks: Set<Guid>` 상자 — 없는 키 쓰기·읽기, 넣기·지우기, 그래프 왕복. 런타임 struct Guid 멤버는 ScriptRuntime `ScriptHostValue_InputActionElementsAndMembers`(27.16절)가 본다.

## 32. 상자의 값 자리 표(StateTree SR7a)

- **배경:** 경로를 미리 풀어 두고 값을 거듭 읽는 쪽(StateTree binding)은 상자 값 안의 주소가 필요하다. 경로 연산(`enter`)은 한 번에 값 하나를 옮기므로 맞지 않는다.
- **XF-D39 `member`:** 함수표에 `const RuntimeStructFieldOps* member`를 더한다. 상자가 C++ 형식 T면 `MakeExternalFieldOps<T, Target>`가 T의 정적 표(`detail::ClassMemberValueOps<T>`)를 넣는다. 형식 지움 상자는 null이고 `enter`로 종류를 가린다. 손으로 만든 함수표가 비워 두면 그 필드의 값 자리는 `Unsupported`다. 저장·로드·경로 연산은 이 칸을 보지 않는다.
- **읽기 규칙과 시험:** [StateTree 13.2절](StateTree/13-ScriptNodes.ko.md)·13.10절.
