# 타입 revision(SE-O2)

기준일: 2026-12-14 · 개정 6 · 상태: TR1·TR2 구현, 값 타입 revision(TR-D2 개정 5) 구현(ScriptRuntime 29장 32.14절), `RevertRevision`(개정 6) 구현(32.16절)

이 문서는 Sparks 핫 리로드(SL 12.4절)가 요구하는 엔진 쪽 계약 SE-O2를 코드 단위의 결정과 단계로 옮긴다: 같은 TypeId 아래 여러 revision 레코드의 공존, instance별 revision, reload 경계에서의 교체, 마지막 사용이 끝난 revision의 retire. 쓰는 곳은 Sparks 실행 host(EI2 등록 — 스크립트 클래스의 런타임 타입, SE-O3)와 편집기 핫 리로드(EI6)다. 엔진 C++ 타입은 reload하지 않는다(Tryout 재시작 — SL 12.4 등급 표).

- 개정 6(2026-12-14): TR-D2에 `RevertRevision`(가장 최근 revision 등록을 정확히 되돌림 — ScriptRuntime 29장 32.15절 b4b-D1).
- 개정 5(2026-12-14): Sparks enum·struct 선언 변경(ScriptRuntime 29장 32.13절 EI6b4) — TR-D2에 struct·enum overload, native 키 색인 교체, TR-D7의 `boundToRetired`가 필드 대상(값·원소·key)도 센다.
- 개정 4(2026-12-02): 객체 밖 필드(SE-O3 — [ExternalFieldStorage](ExternalFieldStorage.ko.md) XF-D9) — TR-D5의 같은 필드 표 조건은 객체 안 필드만 FieldId로 짝지어 본다, 객체 밖 필드 집합은 revision 사이에 달라도 된다, 교체는 attach를 다시 부르지 않는다(구현은 XF1).
- 개정 3(2026-12-02): TR1·TR2 구현과 리뷰 반영(5·6절) — GC 타입 공유 항목의 참조 위치 표는 레코드의 첫 객체가 다시 정한다, 구독 해제 handle은 목록 일련번호로 찾는다(번호 재매김 뒤에도 통한다), 교체 뒤 옛 revision lease를 쥐는 undo·Interactive 상자는 host가 reload 경계에서 지우거나 옮긴다, 교체 알림과 회수 순서는 TR3 host 몫.
- 개정 2(2026-12-02): 설계 교차 검증 반영 — 레코드 목록 순회(`ListTypeVersions`·`ForEachClassDefaults`·`Stats`)는 retired를 거른다, GC 타입 표 키를 ops 주소에서 내용(trace·참조 위치 함수·잎·병렬 trace)으로 바꿔 같은 저장 배치의 revision이 항목을 공유한다(TR-D13), instance 교체는 필드·subobject·구현 표·WorldOnly·Abstract·Within까지 같아야 하고 새 레코드에 객체의 ObjectOffset을 기록한다, 대기 통지·통지 묶음·편집 진행 중 Busy, retired lease로 새 객체를 만들지 못한다, 옛 revision에 묶인 현재 레코드 수를 Stats에 싣는다, 도구 이름 교체는 잠금 한 번, UE와의 차이(제자리 lease 교체)를 표에 적는다.
- 개정 1(2026-12-02): 첫 판(TR-D1–TR-D12, 단계 TR1–TR3).

## 1. 현재 상태

- `TypeRegistry`(`Object/TypeRegistry.h`)는 TypeId 하나에 레코드 하나다. `Register`는 같은 ID를 AlreadyExists로 거부하고, `Unregister(token)`은 lease나 의존(`dependents`)이 남아 있으면 Busy다(`Private/TypeRegistry.cpp` 340행). RuntimeClassMetadata "모듈 reload"는 이 Busy 거부를 전제로 한다.
- 레코드 색인은 ID(`byId_`)·native 키(`byNative_` — 클래스는 넣지 않는다)·타입 도구 이름(`byToolName_`)이다. 클래스 레코드가 native 키 색인에 없으므로 같은 C++ 저장 타입(스크립트 대리 클래스)을 여러 레코드가 써도 충돌하지 않는다.
- 객체는 슬롯마다 `TypeLease`를 쥔다(`ObjectRegistryCreate.cpp` 388행 — instance별 레코드 참조가 이미 있다). GC 타입 표(`AcquireGcType`)는 레코드의 `RuntimeTypeOps` 주소를 키로 한다(`ObjectRegistryGcData.cpp` 37행). 저장소 시작에서 Object까지의 거리(`ObjectOffset`)·클래스 기본값·참조 위치 표·변경 통지 번호(`notifyIds`)는 레코드마다다.
- 변경 통지 구독은 객체마다 통지 번호로 저장한다(`ObjectRegistryNotify.cpp` — `notifyStates_`). 번호는 레코드의 통지 표가 정한다(ChangeNotification CN-D2).

## 2. UE 대조

| UE 5.8(5.8.4 `f45729c0`) | 위치 | Rocks |
|---|---|---|
| Blueprint 재컴파일은 옛 클래스를 `REINST_` 이름으로 남기고 새 클래스를 만든 뒤 `ReplaceInstancesOfClass`가 늘 새 instance를 만들어 값을 복사한다(옛 CDO와 같던 값은 새 CDO 기본값을 받는다) | `Editor/UnrealEd/Public/Kismet2/KismetReinstanceUtilities.h` 107(`FBlueprintCompileReinstancer`)·228(`ReplaceInstancesOfClass` — 217행은 deprecated 오버로드)·247행(`REINST_` 판정) | 같은 TypeId 아래 revision 레코드(TR-D1). **차이:** 엔진 부분 배치가 같으면 객체를 다시 만들지 않고 instance의 revision lease만 바꾼다(TR-D5 — SL R1·R2, 스크립트 필드는 객체 밖 저장소라 host가 FieldId migration), 배치가 바뀌면 R3 재생성(SL 12.4 — host 몫). 기본값 전파는 SL 12.4 보존 규칙("쓰기 있음" bit — UE의 "옛 CDO와 같은 값" 대신)을 host가 따른다 |
| 옛 클래스는 GC가 참조가 없어질 때 거둔다 | 같은 파일(FGCObject) | 옛 revision은 lease·의존이 없어지면 retire 대상이고 소유 스레드의 회수가 해제한다(TR-D4) |

## 3. 결정

- **TR-D1 revision 레코드:** 레코드에 `revision`(uint32 — 첫 등록 1, 다음 revision은 이전 + 1)과 `retired` 표지를 둔다. ID·도구 이름 색인은 **현재 revision** 하나만 가리킨다. 옛 revision은 색인에서 빠지지만 레코드 목록(`records_`)에는 남아 lease·의존이 있는 동안 산다. 목록을 훑는 경로는 retired를 명시적으로 다룬다: `ListTypeVersions`(cook key)·`ForEachClassDefaults`·`Stats`의 등록 타입 수는 현재만, `Stats`는 retired 수·retired lease 수를 따로 싣고, `Shutdown`·회수 순회는 retired를 포함한다(목록 head가 의존자 쪽이라 새 revision이 뒤에 등록돼도 파괴 순서가 맞다). `TypeLease::Revision()`·`TypeLease::IsCurrent()`를 더한다.
- **TR-D2 등록:** `TypeRegistry::RegisterRevision(TypeRegistrationToken current, const TypeSchema&, RuntimeTypeOps) -> Result<TypeRegistrationToken>`. 클래스용이다. 개정 5: Sparks enum·struct 선언 변경용으로 `RegisterRevision(current, const TypeSchema&, RuntimeStructOps)`·`RegisterRevision(current, const EnumSchema&, RuntimeEnumOps)`를 더한다 — `RegisterStruct`·`RegisterEnum`의 검사를 그대로 거치고, 현재 레코드의 종류가 overload와 다르면 Unsupported(interface와 클래스 레코드를 값 타입 overload로 바꿀 수 없다), ID·도구 이름·native 키 충돌은 옛 revision 자신을 빼고 보며, 세 색인(ID·도구 이름·native 키)의 교체는 잠금 한 번 안에서 한다. 엔진 struct·interface는 reload하지 않는다(C++ 모듈 reload는 RCM). 개정 6: `RevertRevision(current, const TypeLease& previous)`는 가장 최근 revision 등록을 되돌린다 — 현재 레코드(lease·의존 없음, 아니면 Busy)를 세 색인에서 떼어 해제하고, 호출자가 lease로 붙잡은 같은 ID의 retired 레코드를 다시 현재로 둔다(revision 번호 그대로, 옛 token이 다시 유효). 핫 리로드 묶음 등록이 중간에 거부될 때 쓴다(옛 입력 재등록은 값 타입의 native 키가 달라 성립하지 않는다). `current`는 그 ID의 현재 revision token이어야 하고(아니면 StaleHandle), 새 schema는 같은 ID이며 `Register`의 모든 검사를 거친다(같은 함수 본문을 "교체 등록" 모드로 쓴다 — 도구 이름 충돌은 옛 revision 자신을 빼고 본다, 이름이 바뀌면 옛 항목 삭제와 새 항목 삽입을 잠금 한 번 안에서 한다 — 두 이름이 공존하거나 둘 다 없는 순간이 없다). base·필드·함수·subobject·구현 표·도구 이름이 달라도 된다(R3 계층 변경도 새 revision이다 — instance 처리는 host). 성공하면 새 레코드가 색인에 들어가고 옛 레코드는 retired가 되며 옛 token은 무효다(그 뒤 `Unregister(old)`는 StaleHandle). 새 token은 새 generation이다.
- **TR-D3 조회:** `Find`·`Acquire`·`AcquireByToolName`·`AcquireDerivedClass`·`FindFunction`·기반 해석(새 등록의 base·필드 대상)은 현재 revision만 본다. 옛 revision lease는 schema·ops·기본값·함수 표를 계속 쓴다(대기 중인 실행 `Keep` — SL SD30: `FunctionHandle`이 선언 레코드 lease를 쥐어 호출 동안 retired 레코드가 살고, 옛 thunk가 교체된 객체를 불러도 Borrow가 nativeType으로 풀린다). 새 객체는 현재 revision으로만 만든다 — lease를 받는 생성·구성 경로가 retired lease를 받으면 StaleHandle이다.
- **TR-D4 retire와 회수:** retired 레코드는 lease와 의존이 모두 0이면 회수 대상이다. 해제(블록·module lease 반환·의존 대상 계수 내림)는 결정적으로 **소유 스레드**의 `TypeRegistry::CollectRetired() -> usize`(해제한 수)가 한다 — lease 반환은 어느 스레드에서나 일어나므로 반환 경로에서 해제하지 않는다(시간에 기대지 않는다). `RegisterRevision`·`Unregister`·`Shutdown`도 끝에 회수를 부른다. 의존 계수가 내려가 옛 base revision이 0이 되면 같은 회수에서 이어 해제한다(사슬). `Stats`에 retired 수와 "retired 레코드에 묶인 현재 레코드 수"(base·subobject 타입이 retired인 현재 클래스 — TR-D7)를 더한다.
- **TR-D5 instance 교체:** `ObjectRegistry::ReplaceRevision(const ObjectAccessContext&, ObjectHandle, const TypeLease& revision) -> Result<void>`. 소유 스레드, 객체는 Alive(cutoff 아님 — StaleHandle·Destroyed), 그 객체의 Borrow·encode pin·backend lease가 없어야 하고, GC cycle·callback 처리 중, 그 객체의 대기 통지(`notifyPending_`)·열린 통지 묶음·통지 발행 중, 편집 진행 중(EditObjects·InteractiveEdit — Registry 편집 진입 Busy)이 아니어야 한다(Busy — reload 경계는 프레임 끝 정리 뒤이고 host가 GC cycle을 마친 뒤 부른다). `revision`은 같은 TypeId의 **현재** revision이고 객체의 revision보다 새것이어야 한다(InvalidArgument). 엔진 부분이 같아야 한다 — 같은 `ops.size`·`ops.alignment`·`nativeType`, 같은 객체 안 필드 표(FieldId로 짝지은 ID·종류·값 형식·flag — 저장·경로·통지가 새 schema로 같은 메모리를 읽는다. 객체 밖 필드(ExternalFieldStorage XF-D9)는 비교하지 않고 revision 사이에 달라도 된다 — host가 FieldId로 저장소를 옮기고, 교체는 attach를 다시 부르지 않는다), 같은 subobject 표(`SameSubobject`), 같은 구현 표(`SameImplementation` — IF1b), 같은 `WorldOnly`·`Abstract` flag와 `withinType`, 새 레코드의 `ObjectOffset`이 기록돼 있으면 같은 값(아니면 TypeMismatch — R3 재생성 대상). 스크립트 필드는 객체 밖(SE-O3)이라 이 제약이 R1·R2를 막지 않는다. 새 레코드의 `ObjectOffset`이 아직 없으면 객체의 값으로 기록한다(이후 생성과 IF1b 범위 검사가 같은 값을 본다). 바꾸는 것: 슬롯 lease, hot 레코드의 GC 타입(`AcquireGcType(new ops)` — 참조 위치 표는 새 타입 첫 객체에서 정한다), 변경 통지 구독의 번호(대상 ID로 새 통지 표에 다시 매기고 새 revision에 없는 대상의 구독은 지운다 — 돌려주는 값에 지운 수). 필드 값은 바꾸지 않는다(스크립트 필드는 객체 밖 저장소 — SE-O3, host가 FieldId migration). Changed를 발행하지 않고 지운 구독은 알림 없이 사라진다(SL 12.4 보존 규칙, CN-D11). 교체 뒤에도 옛 revision lease를 쥐는 것 — undo 기록(CN3b `CaptureUndoValue`)·Interactive 시작 값의 `DetachedValue` 상자 — 는 옛 필드 스키마를 가리켜 그 상자의 되돌리기가 TypeMismatch가 되고 옛 revision을 살려 둔다: host가 reload 경계에서 그 객체의 undo 기록을 지우거나 새 revision 상자로 옮긴다(UE 리인스턴싱도 transaction 버퍼를 따로 처리한다). Transient·Deprecated처럼 저장 의미만 다른 차이는 교체 뒤 저장에 반영된다. 구독 해제 handle은 목록 일련번호(Registry 안에서 유일)로 찾아 번호가 바뀌어도 통한다.
- **TR-D6 Unregister:** 현재 revision의 `Unregister`는 지금 규칙 그대로다(lease·의존이 있으면 Busy). 옛 revision은 token이 없고 Registry가 소유한다(TR-D4).
- **TR-D7 의존:** 파생 클래스·필드 대상·subobject·구현 표의 레코드 포인터는 등록 때 정해진 revision을 가리킨다. base가 새 revision이 되어도 기존 파생 레코드는 옛 base를 붙잡는다(의존 계수 — 옛 base는 retire돼도 해제되지 않는다). host는 바뀐 패키지와 의존 패키지를 한 묶음으로 다시 등록하고(SL SD29 all-or-nothing) 묶음 뒤 `Stats`의 "retired에 묶인 현재 레코드 수"가 0인지 단언한다. 개정 5: 이 수(`boundToRetired`)는 base·subobject에 더해 필드 대상(값·원소·key — 클래스·struct)이 retired인 현재 레코드를 센다(값 타입 revision 뒤 쓰는 쪽을 다시 등록하지 않은 경우).
- **TR-D8 Shutdown:** 남은 retired 레코드를 회수한 뒤 지금 규칙(lease가 남으면 Busy)을 따른다.
- **TR-D9 한도:** Registry는 revision 수를 제한하지 않는다(모듈별 8개 한도는 VM — SL 12.4).
- **TR-D10 클래스 기본값·subobject 기본값:** 레코드마다(지금 그대로) — 새 revision은 처음 쓸 때 합성한다(SL 12.4 계획 단계의 재합성은 host가 `ResolveClassDefaults`를 미리 불러 실패를 판정한다). 레코드 없는 스크립트 클래스(`ExternalDefaults` — ExternalFieldStorage XF-D10)는 `FindChangedFields`가 Unsupported라 기본값 전파를 host가 자기 쓰기 bit(SparksReload K5)로 한다.
- **TR-D13 GC 타입 표:** `ObjectRegistry::AcquireGcType`의 키를 `RuntimeTypeOps` 주소에서 내용(trace 함수·참조 위치 함수·병렬 trace 안전·잎 여부)으로 바꾼다. 같은 저장 배치의 revision(같은 대리 C++ 타입)이 항목 하나를 공유해 reload를 거듭해도 표(uint16 상한)가 자라지 않는다. 참조 위치 표는 그 C++ 배치의 것이라 공유해도 맞다.
- **TR-D11 버린 대안:** (a) 같은 레코드를 제자리에서 고치기 — 대기 중인 실행(`Keep`)이 옛 schema를 쓰므로 공존이 필요하다. (b) lease 반환 경로에서 즉시 해제 — 반환 스레드가 정해지지 않고 module lease 반환이 잠금 순서를 어지럽힌다. (c) `Unregister`의 Busy를 지연 해제로 바꾸기 — C++ 모듈 unload의 계약(RCM)을 흐린다, revision 교체에만 retire를 둔다.
- **TR-D12 시험:** ObjectRuntime(revision 등록·조회가 현재만·옛 lease 계속 사용·옛 token StaleHandle·도구 이름 바꾸기·거부 사례(클래스 아님·현재가 아닌 token·검사 실패), 목록 순회에서 retired 제외(`ListTypeVersions`·`ForEachClassDefaults`·`Stats`), retire와 회수(lease 0·의존 0 뒤에만, 사슬, Shutdown, 다른 스레드에서 lease 반환 뒤 소유 스레드 회수, `FunctionHandle`이 retired를 붙잡고 반환 뒤 회수), retired lease 생성 거부, 옛 base에 묶인 파생 수, instance 교체(GC 타입 공유·통지 번호 재매김·없어진 대상 구독 삭제·Changed 없음·ObjectOffset 기록, 거부 — Borrow·GC 중·대기 통지·옛 revision·배치·필드·subobject 표 다름·다른 ID), reload N회 반복 뒤 GC 타입 수 유계, 옛 함수 handle로 교체된 객체 호출, 교체 뒤 저장(graph encode)이 새 schema를 씀).

## 4. 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| TR1 revision 등록·retire | TR-D1–TR-D4·TR-D6–TR-D10 | 없음 |
| TR1b GC 타입 키 | TR-D13 | 없음 |
| TR2 instance 교체 | TR-D5 | TR1 |
| TR3 host 연결 | EI2(스크립트 클래스 등록 — SE-O3와 함께)·EI6(reload 경계 적용 — GC cycle 완료 뒤 교체, 교체한 객체의 undo 기록 정리, 교체한 객체 목록을 편집 관찰자(Inspector 등)에 알림, 끝에 `CollectRetired`, Stats 단언, `ModuleRegistration`의 되돌리기 기록은 revision token으로 갱신해야 한다 — 옛 token은 StaleHandle) | TR2·SE-O3 |

## 5. 구현(TR1)

- **TypeRegistry:** `Record::revision`·`retired`(`TypeRegistryInternal.h`), `RegisterRevision`(`Register`와 본문 `RegisterClass`를 함께 쓴다 — 잠금 안에서 현재 token·종류 확인, 도구 이름 겹침은 옛 revision 자신을 뺀다, 게시와 같은 잠금 안에서 옛 ID·도구 이름 색인 삭제·retired·revision + 1), `CollectRetired`(소유 스레드 — retired·lease 0·의존 0을 목록에서 떼고 잠금 밖에서 해제, 의존 사슬은 다음 바퀴가 이어 해제, `RegisterRevision`·`Unregister`가 끝에 부른다), `Stats`(현재·retired·retired lease·`boundToRetired`)·`ListTypeVersions`가 retired를 거른다, `TypeLease::Revision`·`IsCurrent`(잠금 — 다른 스레드에서는 돌려받은 직후 달라질 수 있다).
- **GC 타입 표(TR-D13):** `AcquireGcType` 키를 trace 함수 주소로 하고 일치 조건에 참조 위치 함수·병렬 trace 안전·잎을 더한다(옛 "같은 주소 재채움" 경로는 없앴다). 타입 레코드의 첫 객체가 공유 항목의 참조 위치 표를 다시 정한다(`PrepareReferenceLayout`의 `firstForRecord` — C++ 모듈을 다시 올려 같은 주소에 다른 배치의 코드가 놓여도 옛 표를 쓰지 않는다). `ObjectStats::gcTypes`.
- **시험:** `TypeRevisionTests.cpp`(등록·retire·회수, 거부, 의존 사슬과 `boundToRetired`, revision 1000회 뒤 색인·대소문자 도구 이름, reload 8회 뒤 GC 타입 1).
- **시험하지 않은 것:** 다른 스레드에서 lease 반환 뒤 소유 스레드 회수(회수가 반환 경로에 없다는 것은 코드 구조가 보장 — Release는 계수만 내린다), `CollectRetired` Busy(콜백 안 재진입 — Unregister와 같은 `mutating_` 경로).

## 6. 구현(TR2)

- **ObjectRegistry:** `ReplaceRevision`(새 `ObjectRegistryRevision.cpp` — 잠금 안 검사(접근·종료·GC cycle·처리·묶음 게시·편집·통지 묶음 Busy, Alive, 그 객체의 Borrow·encode pin·backend lease·대기 통지·발행 중 Busy, 같은 ID·새 revision, `TypeLease::HasSameObjectLayout`, ObjectOffset), 처리 표시 아래 잠금 밖에서 GC 타입·첫 객체 offset 기록·통지 재매김·참조 위치 표, 다시 잠금 안에서 lease·hot GC 타입·잎 bit·변경 표지 교체, 끝에 지운 구독과 옛 lease 반환), `RemapNotifyTargets`(`ObjectRegistryNotify.cpp` — 할당 먼저, 대상 ID로 재매김·번호 순 정렬, 없는 대상 목록 제거), `Unsubscribe`가 목록을 일련번호로 찾는다. 클러스터 장부는 다시 보지 않는다(엔진 부분이 같아 trace가 같은 참조 집합을 낸다).
- **TypeLease:** `HasSameObjectLayout`(크기·정렬·native 타입·WorldOnly·Abstract·Within·필드·subobject·구현 표).
- **시험:** `TypeRevision_ReplaceRevision`(NotifyModel fixture — Notify 함수를 뺀 revision으로 교체, 남은 대상 통지·옛 handle 해제·없어진 대상 구독 삭제·전체 구독 유지, 변경 표지 증가, 옛 revision 회수, 거부 — Borrow Busy·같은 revision InvalidArgument·필드 flag가 다른 revision TypeMismatch·파괴 요청 뒤).
- **시험하지 않은 것:** Busy 사례 나머지(encode pin·backend·대기 통지·발행 중·통지 묶음·Interactive·묶음 게시·GC cycle — 같은 조건식의 항목), `HasSameObjectLayout` 요소별 TypeMismatch(subobject·구현 표·WorldOnly·Within·Abstract), 교체 뒤 GC trace(같은 저장 배치라 같은 trace 함수).
