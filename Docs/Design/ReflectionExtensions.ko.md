# 리플렉션 보강(리플렉션 B9) 설계

기준일: 2026-11-15, 확정안(설계 교차검증 3건 — UE 5.8 대조, Rocks 코드·스펙 정합과 구현 가능성, 소비자 적합성 — 과 사용자 결정(2026-11-15), 반영 확인 리뷰 1건과 조정자 결정을 반영). [에셋 시스템 설계](AssetSystem/README.ko.md)(이하 AS) 1절의 A0-O와 A0-G 사이에 두는 리플렉션 보강 단계다. 기준 코드는 `a4a7bcc`(A0-B B1–B8, A0-O Oa–Oe 구현 완료)다. 이름은 [엔진 구현 계획](EngineImplementationPlan.ko.md)(이하 EIP)의 벤치마크 ID `B9`(EIP 2416·2538행)와 구별하려고 문서에서 "리플렉션 B9"라고 쓴다. 하위 단계는 B9a–B9m이고 문자 순서가 의존 순서다. B9n(PropertyBag — 28절)은 2026-12-16 StateTree SR0b가 더했다.

근거: [리플렉션·빌드 보강 설계](ReflectionFoundations.ko.md)(이하 RF) 3–7절과 12절 열린 문제, [객체·그래프 보강 설계](ObjectFoundations.ko.md)(이하 OF) 1·4·5절, [런타임 클래스 메타데이터](RuntimeClassMetadata.ko.md)(이하 RCM) '클래스 기본값 결정', [Sparks 언어](SparksLanguage/README.ko.md)(이하 SL), [UI 툴킷](UiToolkit/README.ko.md)(이하 UI) CU4·CU8, [리플렉션 메타데이터 구현](../Implementation/ReflectionMetadata.ko.md)(이하 RM), 현재 코드(`Core/Source/Runtime/MetaSchema`·`ObjectRuntime`·`ObjectSerialization`·`Serialization`·`Core`·`Localization`, `Programs/Rocks.MetaCompiler`). UE 대조는 UE 5.8(5.8.4, commit `f45729c0b6f0`) 원본을 파일:행으로 확인했다(18절).

원칙(RF와 같다): 실패 원자성(읽기 실패는 출력 불변, 쓰기 실패는 미게시, 로드는 전부 공개 또는 전부 rollback), 결정성(같은 입력 → 같은 byte), 모든 길이·개수·작업량에 한도, 하위호환 없음(`FieldSchema`·wire tag·`PathStep`·생성 코드 형식을 바로 바꾸고 시험을 고친다). 필드 접근은 생성 thunk만 쓰고 raw offset을 공개하지 않는다(RF 원칙). 범용 기능(해시·텍스트 분해·숫자 표기·JSON)은 Core 공용 모듈에 두고 기능 모듈에 다시 만들지 않는다.

이름: 약한 객체 참조는 `WeakObjectRef<T>`로 부른다(2026-11-18 사용자 결정, [Sparks](SparksLanguage/README.ko.md) SD23). 현재 코드 이름은 `WeakObjectRef<T>`이며 코드 개명은 후속 작업이다(Sparks 17.2절). 구현 문서(Docs/Implementation)는 코드 개명 때까지 현재 이름을 쓴다.

약어:

- Rocks 코드: `MS` = Core/Source/Runtime/MetaSchema/Public/Meta, `OR` = Core/Source/Runtime/ObjectRuntime/Public/Object, `ORP` = Core/Source/Runtime/ObjectRuntime/Private, `OS` = Core/Source/Runtime/ObjectSerialization, `MC` = Programs/Rocks.MetaCompiler, `CORE` = Core/Source/Runtime/Core/Public/Core.
- UE: `CUO/` = Engine/Source/Runtime/CoreUObject/, `UT` = CUO/Public/UObject/UnrealType.h, `OM` = CUO/Public/UObject/ObjectMacros.h, `CH` = CUO/Public/UObject/Class.h, `CC` = CUO/Private/UObject/Class.cpp, `PR` = CUO/Private/UObject/Property.cpp, `NET` = CUO/Public/UObject/NoExportTypes.h, `UOG` = CUO/Private/UObject/UObjectGlobals.cpp, `UHT/` = Engine/Source/Programs/Shared/EpicGames.UHT/, `PM` = UHT/Specifiers/UhtPropertyMemberSpecifiers.cs, `CS` = UHT/Specifiers/UhtClassSpecifiers.cs. 파일 이름만 쓴 UE 파일의 위치는 18.0절 표에 있다.

## 0. 범위와 현재 상태

| 항목 | 현재(`a4a7bcc`) | 리플렉션 B9 뒤 |
|---|---|---|
| 값 종류 | 스칼라 9종·Guid·String·AssetId·Digest256·ObjectRef·SoftObjectRef·Enum·Struct·Array(MS/TypeSchema.h:79-102) | + Int8·Int16·Name·WeakObjectRef·ClassRef·Optional·Map·Set·StaticArray·InstancedStruct·Text, bitfield bool(Bool) |
| enum underlying | uint8·uint16·uint32·int32(RF 3.4절, RMC2401) | UE와 같은 8종 |
| struct | 상속 금지(RMC2301), 타입 플래그 없음 | 단일 리플렉션 base + 필드 없는 비리플렉션 base, `Atomic` |
| Core 값 타입 미러 | 15종(`CoreTypeBindings/CoreValueTypes.h`) | 17종(Transform3f·Transform3d 추가), 16종 Atomic |
| 필드 플래그 | Transient·ReadOnly·EditorOnly·Required | + DuplicateTransient·NonTryoutDuplicateTransient·SaveGame·TextExportTransient |
| 클래스 | Abstract·WorldOnly | + Transient·Deprecated·Within, 타입 도구 이름 |
| 컨테이너 | Array·ObjectRefArray·StructRefArray | + Core `OrderedMap`·`OrderedSet`, `ObjectRefMap`, 정적 배열 |
| 경로(B6) | 필드 + 배열 index | + Map key·Set 원소 단계, 대입 묶음(Prepare → Publish) |
| 텍스트 표기 | 없음(RF 650행 "도구 계층") | 새 모듈 `ReflectionText`(명령행·JSON) |
| wire | `WireType` 1–13(Serialization/Record.h:10-28) | + Optional 14·Set 15·Map 16·InstancedStruct 17·Text 18 |

이 단계가 하지 않는 것: 함수 리플렉션(CU2)·delegate(CU3)·interface(CU9)·편집 메타데이터(CU1)·setter·통지(CU5)·동적 속성(CU6), Replicated 계열(네트워크 단계), Instanced 하위 객체(prefab), Config 계열(프로젝트 설정 계층), 클래스 기본값 레코드·차이 쓰기·override 집합(A5 — 이 문서는 단위 규칙만 정한다), 객체 단위 EditorOnly(A1), Sparks 바인딩 계열(`SoftClassRef`·`ScriptName`), custom Serialize·Identical, TLazyObjectPtr(AssetId Soft + SubobjectGuid가 대체), `TSubScriptStructOf` 대응(Sparks 데이터 테이블 단계), `ObjectRefSet`(객체 정체성을 키로 쓰는 집합), struct·실수 키, UE `NonTransient`(20절 결정 15).

## 1. 공통 기반

### 1.1 스키마

`ValueKind` 끝에 붙인다(MS/TypeSchema.h:79-102, 지금 마지막 Digest256 = 18).

| ValueKind | 값 | C++ 선언 | wire | 단계 |
|---|---|---|---|---|
| Int8 | 19 | `int8`(Clang 철자 `signed char`) | I64(4) | B9a |
| Int16 | 20 | `int16`(`short`) | I64 | B9a |
| Name | 21 | `rocks::Name` | String(8) | B9c |
| WeakObjectReference | 22 | `WeakObjectRef<T>` | 참조 wire(graph v2 U32) | B9d |
| ClassReference | 23 | `ClassRef<Base>` | Guid(7) | B9d |
| Optional | 24 | `Optional<T>` | Optional(14) | B9e |
| Map | 25 | `OrderedMap<K,V>`·`ObjectRefMap<K,T>` | Map(16) | B9f |
| Set | 26 | `OrderedSet<T>` | Set(15) | B9f |
| StaticArray | 27 | `T x[N]` | ValueArray(13)·RecordList(11) | B9g |
| InstancedStruct | 28 | `InstancedStruct<Base>` | InstancedStruct(17) | B9j |
| Text | 29 | `rocks::Text` | Text(18) | B9l |

bitfield bool은 새 종류가 아니다(`Bool`, wire Bool(1) — 14절).

`FieldSchema`(MS/TypeSchema.h:115-140):

- 끝에 `ValueType key{}`를 붙인다. Map만 쓴다(그 밖은 Opaque).
- `element`의 뜻을 넓힌다: Array·StaticArray·Set의 원소, Map의 값, Optional의 내부 형식.
- `maxElements`: Array·Map·Set은 길이 상한(기본 65,536, 최대 16,777,216 — 배열과 같다). StaticArray는 **정확한 원소 수 N**이다.
- `value.type`: 지금의 Enum·Struct·ObjectReference·SoftObjectReference에 더해 WeakObjectReference(기대 대상, 0 = Object)·ClassReference(Base 클래스 ID, 필수)·InstancedStruct(Base struct ID, 0 = 제한 없음).
- `FieldTargetType`(MS/TypeSchema.h:149-151)은 컨테이너 종류(Array·StaticArray·Set·Map·Optional)면 `element`를 돌려준다. 새 `FieldKeyType`이 Map 키를 돌려준다.
- 등록 규칙(RF 3.5절) 개정: `kind == ObjectReference` ⇔ value가 ObjectReference이거나, Array·StaticArray의 원소가 ObjectReference이거나, Map의 값이 ObjectReference(ObjectRefMap)다. WeakObjectReference는 `FieldKind::Value`다.

`TypeSchema`(MS/TypeSchema.h:202-210):

- `TypeId withinType{}`(클래스만, 0 = 제한 없음 — 9절)와 `Span<const char> toolName{}`(타입 도구 이름 — 5.2절)을 더한다. `toolName`은 B9d2에서 끝 칸으로 더했다(`withinType`은 B9h2).
- struct의 `baseType`을 연다(12절). RegisterStruct의 `flags != 0` 거부(ORP/TypeRegistryRegisterStruct.cpp `RegisterStruct`)는 struct 전용 허용 mask(`KnownStructFlags` = Atomic)로 바꾼다.

`FieldValue`(OR/RuntimeTypeOps.h:60-91)에 칸을 더한다: `Name name`(B9c), `bool present`(B9e), `Text text`(B9l). ClassRef는 `guid` 칸(클래스 TypeId), WeakObjectRef는 `reference` 칸을 쓴다. Optional 단일 값의 `kind`는 **내부 종류**이고 `present`가 set 여부다.

Map 키 대상: 지금 등록·lease·codec frame은 필드당 대상 하나다(TypeRegistryRegisterStruct.cpp `ResolveValueTypes`의 `targets[index]`, RuntimeTypeOps.h `valueNativeType`, `TypeLease::FieldEnum`·`FieldStruct`, `FieldCodecFrame::enumeration`). Map 키가 Enum·ClassRef·Soft면 키 대상이 따로 필요하므로 `RuntimeFieldOps::keyNativeType`·`RuntimeStructFieldOps::keyNativeType`, 등록 레코드의 키 대상 포인터(의존 계수 포함 — ClassRef Base는 값 자리처럼 의존으로 붙잡지 않는다, 5.2절 "구현(B9d2)에서 정한 점"), `TypeLease::FieldKeyEnum(index)`, `FieldCodecFrame::keyEnumeration`을 더한다(B9f2). 구현(B9f2): 레코드는 `fieldTypes` 옆에 같은 길이의 `fieldKeyTypes`(같은 할당 블록)를 두고 키가 Enum인 Map만 그 enum 레코드를 가리킨다(값 대상과 같은 `dependents` 계수 — 의존 계수 여유는 필드 수의 두 배로 본다). Soft 키의 기대 타입도 ClassRef Base처럼 레코드를 붙잡지 않으므로 키 대상 레코드는 Enum뿐이다. `ResolveValueTypes`의 thunkType 콜백은 `key` 인자로 `valueNativeType`·`keyNativeType`을 고르고, 등록은 `keyNativeType`이 있음 ⇔ 키가 Enum인 Map임을 본다(어긋나면 InvalidArgument, 다른 enum이면 TypeMismatch). `StructView::FieldKeyEnum`도 더했다. `FieldScope`는 끝 인자로 키 enum을 받고 `FieldCodecContext::FieldKeyEnum()`이 돌려준다. `RuntimeFieldOps::keyNativeType`은 함수표 끝 칸이다(생성 코드는 Map 필드에서만 path·readStaged 뒤에 싣는다).

### 1.2 wire

`WireType`(Serialization/Record.h:10-28)에 더한다. 정수는 little-endian, Guid·String·Bytes는 Archive 규칙이다.

| WireType | 값 | payload |
|---|---|---|
| Optional | 14 | u8 present(0·1, 그 밖은 InvalidArgument). 1이면 u32 내부 wire + 내부 payload. 내부가 struct면 Record 바이트(남은 길이 전부) |
| Set | 15 | u32 원소 wire, u32 count, 원소 payload × count |
| Map | 16 | u32 키 wire, u32 값 wire, u32 count, (키 payload, 값 payload) × count. 값이 Record면 u64 길이 + Record. 값이 InstancedStruct면 u64 길이 + (0이면 비어 있음, 아니면 Record) |
| InstancedStruct | 17 | 필드 값으로는 빈 payload(0 byte) = 비어 있음, 아니면 Record(schema = 실제 struct ID, version = 저장 당시 struct 버전). ValueArray 원소·Map 값 자리에서는 u64 길이 + 같은 내용 |
| Text | 18 | u8 형태. 0 = 비어 있음, 1 = Invariant(String), 2 = Localized(Guid textId, U64 sourceRevision, String fallback), 3 = CodeLiteral(String 키 — 비어 있지 않고 128 byte 이하, String 저장 당시 원문 — 현지화 LZ1d, [현지화](Localization/README.ko.md) 4.9절), 4 = Composed(U64 길이 + 이력 byte, 비지 않음 — Format·숫자·대소문자 조합 이력, 현지화 LZ7·LZ12). 그 밖은 CorruptData |

- ValueArray·Set·Map 원소·키·값으로 받는 tag는 Bool·U32·U64·I64·F32·F64·Guid·String·Bytes·SoftObjectReference(지금, RF 5.4절)와 InstancedStruct(17)·Text(18)이고, 자리마다 1.3절 성질 표로 좁힌다(B9a3 — 아래 "구현(B9a3)에서 정한 점"의 자리 표): Set 원소·Map 키는 실수·InstancedStruct·Text를 받지 않고, Map 값은 Record(값 struct)도 받는다. Record·RecordList·ValueArray·Optional·Set·Map은 원소·키 tag가 아니다. struct 원소 배열은 지금처럼 RecordList다.
- reader는 tag가 schema 종류의 wire와 같은지 보고, count를 할당 전에 schema 종류의 최소 크기(InstancedStruct 8, Map 값 Record 52 = u64 길이 + Record header 44, Text 1, 그 밖은 RF 5.4절)로 남은 byte와 비교하며, count만큼 work를 먼저 청구한다.
- Serialization reader는 형식(tag·길이·count·잘림)만 본다. Set 원소·Map 키의 중복은 codec 1단계가 종류 규칙으로 판정한다(String은 byte, Name은 Core Name 규칙 — 7.2절). 중복은 Set·Map 모두 InvalidArgument다.
- Set·Map을 ValueArray로 쓰지 않는 이유: Record만 읽어도 종류가 드러나고, Array → Set 같은 schema 변경이 조용히 통과하지 않는다.
- 그래프 한도(OF 5.6절): Set 원소·Map 항목·StaticArray 원소는 `maxTotalElements`에 1씩, Map 값·Optional 내부·InstancedStruct의 Record 필드는 `maxTotalFields`에 센다.

구현(B9a3)에서 정한 점(Serialization 계층만 — 그 wire를 쓰는 값 종류의 codec 연결은 B9c2·B9e·B9f2·B9j·B9l이 한다):

- 공개 API(`Core/Source/Runtime/Serialization/Public/Serialization`): `Record.h`의 `WireType` 14–18·`ReadRecordHeader`·`RecordReader::OpenNestedRecord`, `WireSlot.h`(자리 `WireSlot`·`WireSlotShape`, 원소 자리 길이 prefix Record의 `PrefixedRecordWriter`·`ReadPrefixedRecord`, 값 하나의 크기 `WireValueShape` — 지금까지의 `ValueArrayShape`가 Set·Map·Optional에도 쓰이므로 이름을 바꿔 이 헤더로 옮겼다), `OptionalWire.h`(`OptionalWireReader` — `Open`·`OpenField`·`IsSet`·`Inner`·`RecordBytes`·`Finish`, `OptionalWireWriter` — `WriteUnset`·`BeginSet`·`End`), `SetWire.h`(`SetWireReader`·`SetWireWriter`), `MapWire.h`(`MapWireReader`·`MapWireWriter`), `InstancedStructWire.h`(`InstancedStructWire`·`ReadInstancedStructField`·`ReadInstancedStructElement`), `TextWire.h`(`TextWireForm`·`TextWireValue`·`WriteTextWire`·`ReadTextWire`), Archive `WriteU8`·`ReadU8`. Set·Map reader는 ValueArray처럼 `Open(ArchiveReader&&, …)`·`OpenField(parent, field, …)`(wire 불일치 TypeMismatch, 부모 트리 예산 공유)와 `Count`·`Elements`(Map은 `Entries`)·`Finish`, writer는 `Begin`·`Check`·`End`(바깥 writer에 제자리 쓰기)다. wire 인자는 ValueArray처럼 `uint32`와 `WireType` 오버로드가 있다. ValueArray·Set·Map은 header 검사·count 사전 검사·exact 검사를 한 구현(`Private/WireInternal.h`·`WireSequence.cpp`의 원소 열)으로 같이 쓰고, 기대 tag·shape 오류(호출자 인자)는 payload를 옮기기 전에 거부하므로 그때는 호출자 reader가 그대로다(Optional도 같다).
- 자리 표(`WireSlot` — 1.3절 성질 표에서 그 자리에 올 수 있는 종류의 wire만 받는다. 스펙 첫 항목의 "원소·키·값 tag" 목록을 자리별로 좁힌 것이다):

| 자리 | 받는 tag(최소 크기) |
|---|---|
| ArrayElement(ValueArray 원소) | Bool 1·U32 4·U64 8·I64 8·F32 4·F64 8·Guid 16(고정 폭), String 8·Bytes 8·SoftObjectReference 24·InstancedStruct 8(u64 길이 + 내용)·Text 1 |
| Key(Set 원소·Map 키) | Bool·U32·U64·I64·Guid·String·Bytes·SoftObjectReference — 실수(같음이 byte 같음과 다르다)·InstancedStruct·Text는 키 종류가 없다 |
| MapValue(Map 값) | ArrayElement 전부 + Record 52(u64 길이 + Record) |
| OptionalInner(Optional 내부) | Bool·U32·U64·I64·F32·F64·Guid·String·Bytes + Record 44(길이 prefix 없이 payload의 남은 byte 전부) — 참조·InstancedStruct·Text는 Optional 내부 종류가 없다 |

- 자리 표의 한계: wire가 같은 종류끼리는 tag로 구별할 수 없다. 그 자리에 올 수 없는 종류 중 받는 tag와 wire가 같은 것 — Optional 내부의 ClassRef(Guid)·WeakObjectRef(U32), Set 원소·Map 키의 WeakObjectRef·ObjectRef(U32) — 은 codec(B9e·B9f2)이 schema 종류로 거른다.
- 형식 세부: Optional present는 `ReadBool`과 같은 0·1 검사이고 unset 뒤에 byte가 남으면 InvalidArgument다. Optional 내부 Record·InstancedStruct 내용·Map 값 Record는 `ReadRecordHeader`(새 공개 함수 — envelope header만 검사하고 schema·버전·필드 수를 돌려준다)로 "Record 하나"인지 본다(뒤 byte가 붙으면 payloadBytes 불일치로 InvalidArgument, envelope version ≠ 1은 Unsupported). `ReadRecordHeader`는 44 byte 미만을 magic보다 먼저 InvalidArgument로 거부하고(Open은 잘린 입력도 앞에서부터 읽으므로 magic·envelope가 맞는 짧은 입력에서 Unsupported가 날 수 있다) schema는 0만 본다(기대 schema와의 비교는 Open의 TypeMismatch). 그 밖의 순서는 Open과 같다. InstancedStruct는 담긴 struct ID를 미리 모르므로 reader가 header의 schema·schema version을 돌려준다. Text 형태 byte는 Archive에 새로 둔 `WriteU8`·`ReadU8`로 쓰고, 셋 밖이면 InvalidArgument다. **Localized의 textId·sourceRevision 0은 wire에서 InvalidArgument다**(Localization `Text::Localized`가 거부하는 값이라 복원 2단계가 실패하지 않게 1단계 형식 검사로 당겼다 — 스펙에 없던 규칙, 13절에 교차 참조). Empty 형태는 내용이 없고, 빈 원문 Invariant(형태 1 + 길이 0)는 Empty와 다른 값이다. 원문 상한(`TextCreateLimits`)은 codec(B9l)이 본다. `WriteTextWire`는 고정 칸(형태·Guid·U64·원문 길이)을 prefix 하나로 모아 원문과 함께 Archive의 한 번 붙이기로 쓴다 — Write*처럼 원문이 out 자신의 View를 가리켜도 되고, 실패하면 out은 호출 전 byte 그대로다.
- shape: `WireValueShape`의 exact는 고정 폭과 길이 prefix 하나로 크기가 정해지는 String·Bytes·SoftObjectReference에만 뜻이 있다. Record·InstancedStruct·Text에 exact를 주면 모순 조합 InvalidArgument다. 열들의 최소 크기 합이 usize를 넘는 shape(Map 키 + 값)도 InvalidArgument다(감기면 count 사전 검사가 무력해진다). Map은 키·값이 모두 exact일 때만 남은 byte = count × (키 + 값)과 항목마다 길이 prefix를 미리 보고, 한쪽이 exact가 아닌 가변이면 항목 간격이 정해지지 않으므로 합계 하한만 본다(원소 경계·exact 길이는 항목 Read와 codec이 본다 — Digest 키는 ReadBytes 뒤 길이 32). 모든 열이 고정 폭이면 원소를 훑지 않는다(지금까지의 ValueArray와 같은 비용).
- 예산: Record 내용(Optional 내부·Map 값·InstancedStruct)을 넘길 때는 operation 하나만 청구하고, 내용 byte는 단독 reader(`ArchiveReader::Create`)일 때만 청구한다 — Record 트리의 공유 예산 reader면 그 byte를 트리의 Open이 이미 청구했다. 내용 Record는 새 `RecordReader::OpenNestedRecord(allocator, record, schema, min, max, maxFields)`(이 Record 입력 안의 범위만 받는다 — 비었거나 밖이면 InvalidArgument, 색인만 청구. `OpenRecordField`와 본문을 같이 쓴다)로 같은 예산에서 연다. 그래서 값 struct 안 Optional·Map 값 struct처럼 중첩해도 작업이 깊이 배수로 불어나지 않는다(`OpenRecordField`·RecordList와 같은 모델).
- **뒤 단계 주의(B9e·B9f2·B9j)** — B9e가 아래 내용을 `FieldDecodeContext::OpenRecordBytes`(Span판 OpenRecord — 6절 "구현(B9e)에서 정한 점")로 구현했고 B9f2·B9j가 같은 문맥 함수를 쓴다: 그래프 로드 2단계의 최상위 값은 단독 reader로 열린다(GraphApply.cpp `OpenTopLevelValue` = `ArchiveReader::Create(…, Unlimited())`). 그래서 최상위 Optional<struct>·Map<K, struct>·필드 InstancedStruct의 내용 byte를 2단계는 청구하고 1단계(공유 예산)는 청구하지 않는다. "1단계 청구가 2단계 몫을 덮는다"는 계약을 지키려면 그 codec이 최상위 필드에서 내용 byte를 1단계에 미리 청구해야 한다(최상위 struct·RecordList의 선례 — GraphLoad.cpp `OpenRecord`·`OpenRecordList`의 "2단계 몫" 청구). 또 2단계 최상위에는 부모 RecordReader가 없어 `OpenNestedRecord`를 쓸 수 없으므로 단독 `RecordReader::Open`을 쓴다(GraphApply.cpp `OpenRecord`의 스택이 빈 갈래). FieldCodec 문맥에는 Span을 받는 `OpenRecord`판이 필요하다(1단계는 맨 위 또는 객체 Record의 `OpenNestedRecord`, 2단계는 스택이 비면 단독 Open, 있으면 맨 위의 `OpenNestedRecord`).
- 실패 원자성: 복합 읽기(`ReadPrefixedRecord`·`ReadInstancedStruct*`·`ReadTextWire`)는 실패하면 cursor를 호출 전 위치로 되돌리고, `WriteTextWire`는 실패하면 out을 호출 전 byte로 둔다(소비한 예산은 환급하지 않는다 — Archive 규약). 제자리 writer(`Begin`·`End`)는 지금 writer들처럼 실패하면 out을 버린다. 호출자가 End 전에 out을 Begin 위치보다 짧게 줄이면 `Check`·`End`가 InvalidArgument다(지금까지 ValueArray `End`는 그때 감긴 길이로 CapacityExceeded였다).
- 시험(Serialization): `WireSlot_ShapesFollowSlotTable`·`WireSlot_PrefixedRecordRoundTripAndWriterMisuse`·`WireSlot_ReadPrefixedRecordRejectsMalformedContentWithoutMovingCursor`·`WireSlot_PrefixedContentIsChargedOnceInRecordTree`(WireSlotTests.cpp), `OptionalWire_UnsetScalarAndRecordMatchFormat`·`OptionalWire_PresentByteAndInnerTagChecksRunInOrder`·`OptionalWire_RecordInnerMustBeExactlyOneRecord`·`OptionalWire_WriterChecksInnerPayload`·`OptionalWire_OpenFieldChecksWireAndChargesRecordOnce`·`OptionalWire_ArgumentErrorsKeepPayloadAndWriterRejectsShrunkOutput`, `SetWire_RoundTripEveryKeyWireAndByteLayout`·`SetWire_HeaderChecksRejectNonKeyTagsInOrder`·`SetWire_OpenFieldRejectsValueArrayWireAndWriterLimits`, `MapWire_RoundTripScalarRecordInstancedStructAndTextValues`·`MapWire_HeaderChecksRunInOrder`·`MapWire_SizePrecheckRunsBeforeAnyAllocation`·`MapWire_WriterLimitsAndMisuse`·`KeyedWire_ArgumentErrorsKeepPayloadAndShrunkOutputIsRejected`(KeyedWireTests.cpp), `InstancedStructWire_FieldAndElementContentRoundTrip`·`InstancedStructWire_MalformedContentIsRejectedWithoutMovingCursor`·`InstancedStructWire_FieldContentIsChargedOnceInRecordTree`, `TextWire_FormsMatchGoldenAndRoundTrip`·`TextWire_MalformedFormsAreRejectedWithoutMovingCursor`·`TextWire_WriterRejectsInconsistentValuesWithoutPartialBytes`·`TextWire_SourceMayAliasTheWriterBuffer`, `ValueArray_InstancedStructAndTextElements`(과 기존 ValueArray 시험의 새 tag 행), `RecordReadHeaderChecksEnvelopeOnly`·`RecordOpenNestedRecordRequiresContainedRangeAndSharesBudget`, `ArchiveU8RoundTripsEveryByteValueAndTruncationKeepsCursor`, 손상 입력 `WireFormats_EveryByteMutationEndsInFormatErrorWithinBudget`(14–18을 섞은 Record 트리 — 필드 자리 InstancedStruct 포함 — 의 모든 byte 변경이 정해진 오류 코드로 끝나고 예산이 포화되지 않으며 작업량이 정상 입력의 2배 안)·`WireFormats_NestedRecordContentIsChargedOnce`(Optional·Map 값 12단 중첩의 작업량).

### 1.3 종류 성질 표

값 종류의 성질을 MetaSchema(`MS/TypeSchema.h`)의 constexpr 함수 하나로 모은다. 지금은 원소 종류 목록이 OR/GeneratedFieldAccess.h·OR/GeneratedFieldCodec.h·ORP/TypeRegistryRegister.cpp·MC/SchemaValidator.cs·MC/SchemaModel.cs·MC/ModuleDescriptor.cs(374-442행)에 반복되고, TypeRegistry는 `<= Digest256` 숫자 범위로 지원 종류를 판정한다(TypeRegistryRegister.cpp `SupportedFieldKind`). 이 판정은 표 조회로 바꾼다. wire 대응은 MetaSchema가 Serialization에 의존하지 않도록 ObjectRuntime codec의 switch 하나(`detail::FieldWireType` — Object/FieldValueWire.h)에 둔다.

성질(값 종류마다 bool): 단일 필드, struct 멤버, Array 원소, StaticArray 원소, Map 키, Map 값, Set 원소, Optional 내부, InstancedStruct 내용, Required 허용, 대상 타입 있음, 대상 ID 필수, 컨테이너, FieldValue 통째 읽기·쓰기(비aggregate).

MetaCompiler(C#)와 런타임(C++)의 표 대조: MetaCompiler가 "모든 종류 × 모든 성질"의 C# 표를 `static_assert(rocks::ValueKindCanBeMapKey(rocks::ValueKind::Name) == true)` 꼴로 한 번에 내는 대조 헤더를 생성하고, ToolTests가 이를 Clang으로 컴파일한다. 양방향(C#이 허용하고 C++가 거부하는 칸, 그 반대)을 모두 잡고, 생성 헤더마다 비용이 들지 않는다. Sparks 컴파일러·LSP도 같은 constexpr 표를 쓴다(SL 3.3·15절의 키·저장 가능 판정).

허용 표(○ 허용, × 거부, 이름은 쓰는 컨테이너):

| 종류 | 단일·멤버 | Array 원소 | StaticArray 원소 | Map 키 | Map 값 | Set 원소 | Optional 내부 | 통째 FieldValue |
|---|---|---|---|---|---|---|---|---|
| Bool·정수 8종 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| Float32·Float64 | ○ | ○ | ○ | × | ○ | × | ○ | ○ |
| Enum(Flags 포함) | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| Guid·AssetId·Digest256 | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| String·Name | ○ | ○ | ○ | ○ | ○ | ○ | ○ | ○ |
| ObjectRef | ○ | ObjectRefArray | ○ | × | ObjectRefMap | × | × | ○ |
| WeakObjectRef | ○ | ○ | ○ | × | ○ | × | × | ○ |
| SoftObjectRef | ○ | ○ | ○ | ○ | ○ | ○ | × | ○ |
| ClassRef | ○ | ○ | ○ | ○ | ○ | ○ | × | ○ |
| 값 struct(강한 참조 없음) | ○ | ○ | ○ | × | ○ | × | ○ | × |
| 참조 struct | ○ | StructRefArray | ○ | × | × | × | × | × |
| Array 계열·Map·Set·StaticArray·Optional | ○ | × | × | × | × | × | × | × |
| InstancedStruct | ○ | ○ | ○ | × | ○ | × | × | × |
| Text | ○ | ○ | ○ | × | ○ | × | × | ○ |

- "통째 FieldValue"가 ×인 종류는 aggregate다(read·write·writeStaged가 null, 경로 연산으로만 쓴다 — RF 3.6절 규칙을 넓힌다). Optional은 내부가 ○면 비aggregate, 값 struct면 aggregate다.
- 직접 중첩만 막는다. 값 struct가 Array·Map 멤버를 담고 그 struct가 원소가 되는 간접 중첩은 지금처럼 허용한다(UE도 직접 중첩만 막는다 — 18.7절).
- Optional 내부에서 참조를 막는 이유: 참조는 이미 null이 "없음"이다(SL 0절 "없음은 하나다", SL 19절 SD19).
- InstancedStruct 내용으로 받는 struct는 11절 조건(강한 참조·Registry 컨테이너·InstancedStruct·Required 없음, WorldOnly 소유자 요구 없음 — B9j 구현에서 더한 조건)을 지켜야 한다.

구현(B9a1, 동작 불변)에서 정한 점:

- C++: `MS/TypeSchema.h`의 `enum class ValueKindProperty`(성질 14개, 비트 0–13)와 표 함수 `detail::ValueKindTableEntry`(switch 하나, default 없음 — 열거자 여부와 성질 비트)가 유일한 표이고, `ValueKindProperties(ValueKind) -> uint32`가 그 비트를 준다. 이름 있는 질의 `ValueKindCanBeField`·`ValueKindCanBeStructMember`·`ValueKindCanBeArrayElement`·`ValueKindCanBeStaticArrayElement`·`ValueKindCanBeMapKey`·`ValueKindCanBeMapValue`·`ValueKindCanBeSetElement`·`ValueKindCanBeOptionalInner`·`ValueKindCanBeInstancedStructContent`·`ValueKindAcceptsRequired`·`ValueKindHasTargetType`·`ValueKindRequiresTargetId`·`ValueKindIsContainer`·`ValueKindIsWholeFieldValue`가 `HasValueKindProperty`로 이것을 읽는다. `HasValueKindProperty`와 C# `ValueKindTable.Has`는 성질 하나만 받는다(None·여러 비트는 C++ `ROCKS_ASSERT`, C# ArgumentException — 같은 이름이 같은 뜻이게). `ValueKindCount`(마지막 열거자 + 1)는 헤더의 static_assert가 표와 맞춘다(새 열거자: case 누락은 -Wswitch, `ValueKindCount` 누락은 이 static_assert, C# 행 누락은 대조 헤더가 컴파일에서 잡는다). 파생 판정 `ValueKindIsAggregate`(필드 종류이면서 통째 FieldValue가 아님 — 지금 Struct·Array, 표를 한 번 읽는다)를 함께 둔다. `FieldTargetType`은 `ValueKindIsContainer`로 원소를 고른다.
- 행의 뜻: 표는 종류 단위다. Struct 행은 값 struct 기준이고 참조 struct의 제한(StructRefArray, Map 값·Optional 내부·InstancedStruct 내용 ×)은 struct 형질로 따로 본다. ObjectReference의 Array 원소·Map 값 ○는 Registry 컨테이너(ObjectRefArray·ObjectRefMap)를 쓴다는 뜻이다. "InstancedStruct 내용"은 그 종류가 InstancedStruct에 담기는 값이 될 수 있는지다(Struct만 ○ — 담을 수 있는 struct 조건은 11절 형질 검사). Required·대상 타입 성질은 필드의 대상 종류(`FieldTargetType` — 컨테이너면 원소)로 판정한다. Opaque(비typed 수동 메타데이터)는 모든 성질이 ×이고, TypeRegistry는 클래스의 Opaque 필드를 표 밖에서 받는다(지금과 같다). 열거자 밖의 값은 성질이 없다.
- 뒤 단계 주의(B9e): `ValueKindIsAggregate`와 그 호출처(TypeRegistry `IsAggregateField`, `FieldWriteOperation`·`ValidateFieldWrite`, 경로 `IsAggregateKind`)는 종류만 받는다. Optional은 내부가 단일 값이면 비aggregate, 값 struct면 aggregate이므로(위 표 아래 첫 항목) B9e가 필드 단위 판정(예: `FieldIsAggregate(const FieldSchema&)`)으로 넓힌다. 참조 struct의 Map 값·Optional 내부·InstancedStruct 내용 거부도 B9e·B9f2·B9j가 형질과 묶은 판정 도우미로 둔다.
- 표로 바꾼 곳: TypeRegistry 등록(`<= Digest256` 범위 판정 제거 — 클래스 필드는 Field, struct 멤버는 StructMember 열, Array 원소·Required·대상 타입·aggregate), `FieldWriteOperation`·`ValidateFieldWrite`의 aggregate, 경로의 aggregate, 그래프 `ValidateLayout`의 대상 타입, 생성 codec의 배열 원소 static_assert. `FieldValueKind<T>`는 단일 값 형식 대응을 `ScalarValueKind<T>` 한 곳에 맡긴다.
- C#: `MC/ValueKindTable.cs`의 `ValueKindProperty`(같은 비트)·`ValueKindTable.Rows`(이름·열거자 값·성질)·`ValueKindTable.Has`. 원본 선언 검증(`SchemaValidator.Validate`)도 철자 해석이 정한 종류가 그 자리(클래스 필드·struct 멤버·Array 원소)에 표가 허용하는지 확인한다(지금은 늘 통과 — 철자 해석이 만드는 종류 집합 `SchemaValidator.SourceValueKinds`와 표의 Array 원소 열이 같음을 `Meta.ValueKindTableMatchesSourceResolution`이 고정한다). 대조 헤더는 `ValueKindTable.ParityHeader(rows)`가 만들고(MetaCompiler 명령행 하위 명령은 두지 않았다 — ToolTests가 같은 어셈블리 함수를 직접 부른다), `rows` 인자가 시험이 칸을 바꾼 표를 넣는 통로다. 헤더는 칸마다의 질의 대조에 더해 성질 비트 값, `ValueKindCount == 행 수`, 행마다 열거자 값을 대조한다(종류 행이 한쪽에만 있는 경우도 잡는다). ToolTests `Meta.ValueKindTableMatchesRuntime`(Queries가 성질 전체를 덮는지 포함)·`Meta.ValueKindTableMismatchFailsToCompile`이 컴파일하고, C++ 표 = 이 절 허용 표는 `ValueKindProperties_MatchSpecTable`, 등록이 표를 따르는지(Array 원소·struct 멤버·클래스 필드)는 `ValueKindProperties_TypeRegistryFollowsTable`(ObjectRuntime 시험)이 고정한다.

구현(B9a2)에서 정한 점(성질 표 — 정수 폭의 나머지는 2절 "구현(B9a2)에서 정한 점"):

- 성질 표에 행 둘을 더했다: `Int8` = 19, `Int16` = 20(1.1절 표의 값). 행은 위 허용 표의 "Bool·정수 8종" 칸이다(C++ `ValueKindTableEntry`의 keyed 묶음, C# `Keyed`). `ValueKindCount`는 21이다. 이번 단계가 실제로 여는 자리는 클래스 필드·struct 멤버·Array 원소(`Array<int8>`·`Array<int16>`)이고, StaticArray 원소·Map 키·값·Set 원소·Optional 내부는 표 칸만 ○이며 그 컨테이너 단계(B9e·B9f2·B9g)가 연다(B9a1이 정한 "뒤 단계 칸 선기입"과 같다). 원본 철자 해석(`SchemaValidator.Scalars`)에 `signed char` → Int8, `short` → Int16을 더해 `SourceValueKinds` = 표의 Array 원소 열이 그대로 성립한다.
- 시험: 성질 표 시험(`ValueKindProperties_MatchSpecTable`·`ValueKindProperties_TypeRegistryFollowsTable`·`Meta.ValueKindTable*`)의 새 행, 대조 헤더 변이에 Int16 칸 뒤집기.

구현(B9c2)에서 정한 점(성질 표 — Name의 나머지는 4절 "구현(B9c2)에서 정한 점"):

- 성질 표에 행 `Name` = 21을 더했다(허용 표의 "String·Name" 칸 — C++ `ValueKindTableEntry`의 keyed 묶음, C# `Keyed`). `ValueKindCount`는 22다. 이번 단계가 여는 자리는 클래스 필드·struct 멤버·Array 원소(`Array<Name>` — 클래스 필드·struct 멤버·struct 원소 배열 안)이고 Map 키·값·Set 원소·StaticArray 원소·Optional 내부는 표 칸만 ○이다(B9e·B9f2·B9g가 연다). 원본 철자 해석 `SchemaValidator.Scalars`에 `rocks::Name` → Name을 더해 `SourceValueKinds` = Array 원소 열이 그대로 성립한다. Required는 표에 없으므로 지금의 RMC2202(지정자-종류 불일치)다.
- 시험: 성질 표 시험의 새 행, C# `Meta.ValueKindTableMatchesRuntime`의 Name 칸 확인, 대조 헤더 변이에 Name 칸 뒤집기("C# 표에만 있는 종류" 변이는 아직 런타임에 없는 WeakObjectReference로 바꿨다).

구현(B9d1)에서 정한 점(성질 표 — WeakObjectRef의 나머지는 5.1절 "구현(B9d1)에서 정한 점"):

- 성질 표에 행 `WeakObjectReference` = 22를 더했다(허용 표의 WeakObjectRef 칸 — 단일·멤버·Array 원소·StaticArray 원소·Map 값·통째 FieldValue, 대상 타입 있음·대상 ID 선택(0 = Object), Required ×). `ValueKindCount`는 23이다. 이번 단계가 여는 자리는 클래스 필드·struct 멤버·Array 원소(`Array<WeakObjectRef<T>>` — 클래스 필드·struct 멤버·struct 원소 배열 안)이고 StaticArray 원소·Map 값은 표 칸만 ○이다(B9g·B9f2가 연다). 원본 철자 해석 `SchemaValidator.ReferenceSpelling`에 `rocks::WeakObjectRef<T>` → WeakObjectReference를 더해 `SourceValueKinds` = Array 원소 열이 그대로 성립한다. 대상은 강한·소프트 참조와 같이 리플렉션 클래스 또는 Object여야 한다(아니면 RMC2003). Required는 표에 없으므로 RMC2202다(안내 문구에 weak가 Required가 될 수 없는 이유를 적었다). descriptor `fieldKind`는 Value다.
- 시험: 성질 표 시험의 새 행, C# `Meta.ValueKindTableMatchesRuntime`의 WeakObjectReference 칸 확인, 대조 헤더 변이에 WeakObjectReference의 Required 칸 뒤집기("C# 표에만 있는 종류" 변이는 아직 런타임에 없는 ClassReference로 바꿨다), `Meta.WeakReferenceFieldsReachDescriptorAndGeneratedCode`·`Meta.WeakReferenceRejectsRequired`·`Meta.WeakReferenceTargetMustBeReflectedClass`.

구현(B9d2)에서 정한 점(성질 표 — ClassRef·타입 도구 이름의 나머지는 5.2절 "구현(B9d2)에서 정한 점"):

- 성질 표에 행 `ClassReference` = 23을 더했다(허용 표의 ClassRef 칸 — 단일·멤버·Array 원소·StaticArray 원소·Map 키·Map 값·Set 원소·통째 FieldValue, Required 허용, 대상 타입 있음·대상 ID 필수, Optional 내부·InstancedStruct 내용 ×). `ValueKindCount`는 24다. 이번 단계가 여는 자리는 클래스 필드·struct 멤버·Array 원소(`Array<ClassRef<B>>` — 클래스 필드·struct 멤버·struct 원소 배열 안)이고 StaticArray 원소·Map 키·값·Set 원소는 표 칸만 ○이다(B9g·B9f2가 연다). 원본 철자 해석 `SchemaValidator.ReferenceSpelling`에 `rocks::ClassRef<T>` → ClassReference를 더해 `SourceValueKinds` = Array 원소 열이 그대로 성립한다. Base는 리플렉션 클래스여야 하고 `rocks::Object` 자체·리플렉션 struct·enum·리플렉션되지 않은 타입은 RMC2003이다. Required는 표가 받으므로 ClassRef 필드·`Array<ClassRef>`에 쓸 수 있다(RMC2202 문구에 ClassRef를 더했다). descriptor `fieldKind`는 Value다.
- 시험: 성질 표 시험의 새 행, C# `Meta.ValueKindTableMatchesRuntime`의 ClassReference 칸 확인, 대조 헤더 변이에 ClassReference의 RequiresTargetId 칸 뒤집기("C# 표에만 있는 종류" 변이는 아직 런타임에 없는 Optional로 바꿨다).

구현(B9e)에서 정한 점(성질 표 — Optional의 나머지는 6절 "구현(B9e)에서 정한 점"):

- 성질 표에 행 `Optional` = 24를 더했다(허용 표의 "Array 계열·Map·Set·StaticArray·Optional" 칸 — 단일·멤버와 컨테이너만 ○). `ValueKindCount`는 25다. "통째 FieldValue" 칸은 ×로 두었다: 내부에 따라 달라지므로(위 표 아래 첫 항목) 종류 단위 `ValueKindIsAggregate(Optional)`은 참이고, 필드 하나는 새 판정 `FieldIsAggregate(const FieldSchema&)`(Optional이면 `!ValueKindIsWholeFieldValue(element.kind)`, 그 밖은 `ValueKindIsAggregate(value.kind)`)로 가른다. B9a1이 적어 둔 호출처(TypeRegistry `IsAggregateField`, `FieldWriteOperation` — 묶을 때 `aggregate_`로 계산, 경로 끝 분류의 최상위 단일 값 판정)를 이 판정으로 바꿨다. `FieldTargetType`은 컨테이너인 Optional에서 `element`(내부 형식)를 돌려주므로 enum·struct 대상 해석·Required·대상 타입 성질·관찰 struct 형질(Name·weak 담김)이 내부 형식으로 그대로 판정된다.
- 참조 struct의 Optional 내부 거부는 형질과 묶어 TypeRegistry `ResolveValueTypes`(대상 struct가 `containsStrongReference`면 InvalidArgument), MetaCompiler(RMC2306 — 형질 계산 뒤 `CheckOptional`, import descriptor는 RMC1000), 생성 static_assert(`GeneratedType<S>::ContainsStrongReference`가 거짓)가 같이 본다.
- 원본 철자 해석: `rocks::Optional<T>`는 배열처럼 컨테이너 철자로 따로 푼다(C# `OptionalRules.Inner`). 그래서 `SourceValueKinds`(= Array 원소 열)에는 Optional이 들어가지 않는다.
- 시험: 성질 표 시험의 새 행과 `ValueKindProperties_TypeRegistryFollowsTable`의 Optional 내부 자리(등록 성공 ⇔ `ValueKindCanBeOptionalInner`), `ValueKindProperties_OptionalFieldShape`(value.type·maxElements·Required·함수표 모양), C# `Meta.ValueKindTableMatchesRuntime`의 Optional 칸 확인, 대조 헤더 변이에 Optional의 ArrayElement 칸 뒤집기("C# 표에만 있는 종류" 변이는 아직 런타임에 없는 Map으로 바꿨다).

구현(B9f2)에서 정한 점(성질 표 — Map·Set의 나머지는 7.2절 "구현(B9f2)에서 정한 점"):

- 성질 표에 행 `Map` = 25, `Set` = 26을 더했다(허용 표의 "Array 계열·Map·Set·StaticArray·Optional" 칸 — 단일·멤버와 컨테이너만 ○, 통째 FieldValue ×). `ValueKindCount`는 27이다. 둘 다 늘 aggregate이고(`ValueKindIsAggregate`·`FieldIsAggregate`), `FieldTargetType`은 Map의 값·Set의 원소(`element`)를, 새 `FieldKeyType`은 Map 키(`FieldSchema::key`)를 준다. 이번 단계가 연 자리는 Map 키·Map 값·Set 원소 칸 전부(Map 값의 ObjectReference는 ObjectRefMap이라 B9f4가 열었다 — 7.4절)이고, Required·대상 타입 성질은 그대로 대상 종류(값·원소)로 판정한다 — 키에는 Required가 없다.
- 시험: 성질 표 시험의 새 행, `ValueKindProperties_TypeRegistryFollowsTable`의 Map 키·Map 값·Set 원소 자리(등록 성공 ⇔ 그 칸), C# `Meta.ValueKindTableMatchesRuntime`의 Map·Set 칸 확인, 대조 헤더 변이에 Map의 MapValue 칸·Set의 Container 칸 뒤집기("C# 표에만 있는 종류" 변이는 아직 런타임에 없는 StaticArray로 바꿨다).

구현(B9g)에서 정한 점(성질 표 — 정적 배열의 나머지는 8절 "구현(B9g)에서 정한 점"):

- 성질 표에 행 `StaticArray` = 27을 더했다(허용 표의 "Array 계열·Map·Set·StaticArray·Optional" 칸 — 단일·멤버와 컨테이너만 ○, 통째 FieldValue ×). `ValueKindCount`는 28이다. 늘 aggregate이고 `FieldTargetType`은 원소(`element`)를 준다. 이번 단계가 연 자리는 정적 배열 원소 열 전부다(ObjectReference 원소는 Registry 컨테이너 없이 `FieldKind::ObjectReference`).

구현(B9j)에서 정한 점(성질 표 — InstancedStruct의 나머지는 11절 "구현(B9j)에서 정한 점"):

- 성질 표에 행 `InstancedStruct` = 28을 더했다(허용 표의 InstancedStruct 칸 — 단일·멤버·Array 원소·StaticArray 원소·Map 값, 대상 타입 있음·대상 ID 선택, 통째 FieldValue ×). `ValueKindCount`는 29다. 이번 단계가 연 자리는 그 칸 전부이고, Struct 행의 InstancedStruct 내용 칸(값 struct ○)은 담기 조건 형질로 좁힌다. `ValueKindIsAggregate(InstancedStruct)`는 참이고 `FieldIsAggregate`도 같다.

### 1.4 플래그 비트

| 플래그 | 값 | 대상 | 전파·상속 | 단계 |
|---|---|---|---|---|
| FieldFlags::DuplicateTransient | 16 | 필드 | 전파 없음 | B9h |
| FieldFlags::NonTryoutDuplicateTransient | 32 | 필드 | 전파 없음 | B9h |
| FieldFlags::SaveGame | 64 | 필드 | 전파 없음(멤버마다 표시) | B9h |
| FieldFlags::TextExportTransient | 128 | 필드 | 전파 없음 | B9h |
| FieldFlags::TextMapMergeByKey | 256 | Map 필드 | 전파 없음 | AssetSystem 10.3.1절(A4f1) |
| (예약) NonTransactional | 256 | 필드 | — | CU4가 의미를 정할 때 |
| (예약) AssetRegistrySearchable | 512 | 필드 | — | A1이 플래그 방식을 고를 때 |
| TypeFlags::Transient | 4 | 클래스 | 상속 | B9h |
| TypeFlags::Deprecated | 8 | 클래스 | 상속 | B9h |
| TypeFlags::Atomic | 16 | struct | struct base에서 상속 | B9b |

- 새 필드 플래그는 `PropagateFieldFlags`(MS/TypeSchema.h:52-57)의 전파 집합에 넣지 않는다. UE 전파 집합(OM:509-513)에도 없다. 바깥 필드가 제외되면 안쪽은 방문되지 않으므로 제외 플래그에는 전파가 필요 없고, SaveGame은 UE처럼 멤버마다 표시한다(9.1절).
- 예약 비트는 등록하지 않는다(알 수 없는 비트는 지금처럼 등록 거부 — TypeRegistryRegister.cpp `KnownClassFlags`·`KnownFieldFlags`, TypeRegistryRegisterStruct.cpp `KnownStructFlags`). 문서에 번호만 잡는다.

### 1.5 경로 key 단계

`PathStep{Guid fieldId; uint32 index; bool indexed}`(MS/TypeSchema.h:155-159)를 바꾼다(B9f3).

```cpp
enum class PathSelector : uint8 { None, Index, Key };
// Map 키·Set 원소의 값이다. wire는 그 키 종류의 wire payload 정규형(ValueArray 원소와 같은 byte)이다.
struct PathKey {
    ValueKind kind = ValueKind::Opaque;
    Span<const uint8> wire{};   // 비소유
};
struct PathStep { Guid fieldId; uint32 index = 0; PathSelector selector = PathSelector::None; };
struct PropertyPath { Span<const PathStep> steps; Span<const PathKey> keys{}; };
```

- `selector == Key`면 `index`는 `keys`의 위치다. `IsCanonicalPathStep`: None이면 index 0, Key면 index < keys 수.
- `SamePropertyPath`는 key를 wire byte로 비교한다. 예외는 Name 키다: Core Name 규칙(ASCII 대소문자 무시·번호 접미)으로 비교한다(4절).
- key가 wire payload라서 경로를 Record로 그대로 인코딩할 수 있다. CU4의 소유형 경로(`OwnedPropertyPath`)와 그 Record 형식은 CU4가 정하고, 이 단계는 key 단계가 인코딩 가능함을 보장한다.
- 문자열 문법(대소문자 무시, 도구 이름): `name ('.' name | '[' index ']' | '[' key ']')*`. key는 schema의 키 종류로 해석하므로 따옴표 없이 쓴다(`Downscale.perPlatform[Android]`). `]`·`,`·`=`·`"`·`\`·공백·제어 문자가 있을 때만 큰따옴표로 감싼다(따옴표 없는 key는 이 글자를 담을 수 없다 — 표기가 하나가 되게). 따옴표 안 escape는 UE `ParseQuotedString`(Core/Private/Misc/Parse.cpp:381-440 — `\\`·`\"`·`\'`·`\n`·`\r`·`\t`·8진)에서 `\\`·`\"`·`\n`·`\r`·`\t`만 받고 그 밖의 `\x`(UE의 `\'`·8진 포함)와 날 제어 문자는 문법 오류다(표기가 하나가 되게). 출력은 따옴표 안의 `\`를 늘 `\\`로, 개행·CR·탭을 `\n`·`\r`·`\t`로 쓴다. 그래서 `\`로 끝나는 키(`"C:\\Program Files\\"`)와 개행·탭을 담은 키도 쓸 수 있다. 그 밖의 제어 문자(0x00–0x1F 중 셋을 뺀 것, 0x7F)가 든 키는 문자열 경로로 쓸 수 없다(20절 열린 문제 — UE에 없는 `\u` 표기는 넣지 않았다). 따옴표 밖 명령행 값의 `\`는 그대로 글자다(10.4절, 사용자 결정 2026-11-16).
- `MaxPropertyPathSteps`(17)는 그대로다. key·index는 단계를 늘리지 않는다.

### 1.6 진단 경로

`FieldDiagnostic::path`·`SoftReferenceInfo::path`·`ExternalReferenceInfo::path`(OR/FieldCodecHooks.h)는 `Span<const PathStep>`이다. 진단 경로에서는 Map 항목·Set 원소·StaticArray 원소를 **삽입 순번 index**(`selector = Index`)로 표기한다. 1단계(worker일 수 있음)에서 키를 복사하지 않고 할당도 없다. key 단계는 편집 경로(B6·텍스트) 전용이다. `ElementIndexScope`(지금 Array가 아니면 Fatal)와 `FieldCodecFrame`을 StaticArray·Set·Map에 일반화한다(B9f2·B9g). 구현(B9f2): `ElementIndexScope`는 Array·Map·Set 필드 프레임을 받고(그 밖은 Fatal) Map 항목·Set 원소마다 삽입 순번을 프레임의 index 칸에 쓴다 — 진단(`ArrayTooLong`·`UndeclaredEnumValue`·`RequiredMissing`)과 Soft 수집 경로가 `[map[i]]`·`[map[i], member]`가 된다. StaticArray는 B9g가 더한다.

### 1.7 공통 규칙

- **누락 = 기준**(OF 4절): 새 종류도 같다. Record에 없는 필드·멤버는 기준 값이다. Optional의 unset, Map·Set의 빈 값, InstancedStruct의 비어 있음은 "있는 값"이며 누락과 다르다.
- **제외·포함 정책**: `FieldEncodePolicy`·`FieldDecodePolicy`(OR/FieldCodecPolicy.h)에 `includeFlags`를 더한다(9.1절). 판정 위치는 지금 excludedFlags와 같다(OF 4절 "구현에서 정한 점"). 새 컨테이너의 원소·키·값은 그 필드의 유효 플래그를 그대로 받는다.
- **두 단계 decode**(RF 6.2절): 1단계는 파싱·형식·한도·중복 키·TypeRegistry 조회만 하고 ObjectRegistry를 건드리지 않는다. 2단계는 할당 말고는 실패하지 않는다. Name intern만 그 사이 2a에서 한다(4절).
- **키 위치의 decode 정책**: 값을 바꾸는 정책(미선언 enum `ReportAndDefault`, `unknownClass = ReportAndNull`)은 Map 키·Set 원소에 적용하지 않는다. 키 위치는 늘 거부다. 대체 값이 서로 다른 두 키를 같게 만들어 2단계에서 중복이 생기는 일을 막는다.
- **allocator**: Optional·InstancedStruct·Text처럼 값이 없던 자리에 새 값을 만들 때는 객체 생성자에 주입되는 registry allocator(RuntimeTypeOps.h:400-420)를 쓴다. 공개 조회 `ObjectRegistry::ObjectAllocator()`·`ConstructionContext::ObjectAllocator()`를 더한다(B9e에서 구현 — 생성 때 받은 allocator 자체를 돌려준다). 수명은 Registry·트랜잭션과 같고, 소유 스레드 계약은 다른 Registry API와 같다(접근자는 상태를 읽지 않으므로 어느 스레드에서나 부르지만, 그 allocator로 객체 값을 만들고 바꾸는 일은 소유 스레드다).
- **같음**(RCM 63행): 기준과 같은 wire byte 비교다. Map·Set은 삽입 순서까지, Name은 표시 문자열 byte로 비교한다.
- **저장 불가 객체**: 클래스가 Transient·Deprecated인 객체와 그 부분 트리(Outer 사슬에 그런 객체가 있는 객체)는 패키지 저장(저장 정책 Exclude)에서 빼고, 스냅샷·undo·Tryout 복제(Keep)에서는 보존한다(9.2절). 판정 도우미 `IsUnsaveableObject`를 ObjectRuntime에 두고 A1 export 집합 구성과 그래프 저장이 같이 쓴다.

### 1.8 descriptor(`<M>.rocksmeta.json`) 형식 변경

모듈 사이 계약(RF 1.4절, MC/ModuleDescriptor.cs:13·19·374-442)을 바꾼다. 읽기는 지금처럼 모르는 속성을 거부한다(schema 번호는 올리지 않는다 — 하위호환 없음).

- 필드: `key`(Map), `element`(Optional·Set·StaticArray·Map 값), StaticArray의 `maxElements` = N, `bitfield`(bool, 14절).
- 클래스: `within`(정규 이름), `toolName`, flags에 `Transient`·`Deprecated`·`Exported`(클래스 전체 export — [빌드 타깃](BuildTargets/03-Design/03.08-LinkType.ko.md) 3.8절 BS8d3, descriptor schema 2).
- struct: `base`(정규 이름), `toolName`, flags에 `Atomic`, 비리플렉션 빈 base는 기록하지 않는다(12절).
- 종류 검증(`IsSupportedValueKind`·`IsSupportedElementKind`·`KindAcceptsRequired`·`KindHasTargetType`)은 1.3절 C# 표를 쓴다. B9a1에서 이 넷과 `KindRequiresTargetId`를 지우고 `ValueKindTable.Has`로 바꿨다(필드 값 종류는 클래스면 Field, struct면 StructMember 열, 원소는 ArrayElement 열).

## 2. 정수 폭(B9a)

- B9a1: 1.3절 성질 표와 대조 헤더. 동작 불변 리팩터다.
- B9a2: `int8`·`int16` 필드·멤버·원소. enum underlying을 UE와 같은 8종(`uint8`·`uint16`·`uint32`·`uint64`·`int8`·`int16`·`int32`·`int64`)으로 넓힌다.
- B9a3: Serialization의 wire 14–18 reader·writer와 ValueArray 원소 tag 확장(1.2절). 형식만 검증하는 시험을 먼저 고정한다(구현에서 정한 점은 1.2절 끝).
- wire는 I64다. 정수 폭을 넓히는 schema 변경이 wire 호환으로 남는다(RF 결정 14). decode는 I64 값이 int8·int16 범위인지 검사한다(Object/FieldValueWire.h에서 UInt8·UInt16의 `UnsignedLimit` 옆에 `SignedLimit`). 배열 원소도 I64 원소 tag의 ValueArray다. 기존 wire만 쓰므로 B9a2는 B9a3(wire 14–18)와 독립이다(16절 선행 B9a1만).
- 평범한 `char`는 거부한다(부호가 구현 정의 — 필드·원소는 RMC2000 "unsupported field type", enum underlying은 RMC2401). Clang desugar 철자 `signed char`·`short`를 MC/SchemaValidator.cs:5-20 표에 더한다.
- uint64 enum의 열거자 값은 int64 최댓값 이하여야 한다(`EnumeratorSchema::value`가 int64 — MS/TypeSchema.h:238-248, 위반은 RMC2401). Flags uint64 enum은 비트 0–62를 쓴다. 검증기 `IsDeclared(int64)`와 wire I64를 그대로 쓰기 위해서다.
- 경로·FieldValue는 `signedInteger` 칸, 텍스트는 10진이다.

구현(B9a2)에서 정한 점(정수 폭 — 성질 표의 새 행은 1.3절):

- wire는 기존 I64(4)다(위 항목). 단일 값과 ValueArray 원소 tag 모두 I64이고 I64는 지금도 원소 tag이므로, B9a2는 B9a3(wire 14–18)에 기대지 않고 완결된다. 범위 검사는 `detail::SignedLimit`·`FitsSignedLimit`(Object/FieldValueWire.h, `UnsignedLimit` 옆 — Int8·Int16·Int32를 한 판정으로)를 저장(`WriteValueWire`)·로드(`ReadValueWire`)가 같이 쓰고(범위 밖 Overflow), FieldValue 쓰기(`WriteTargetValue` — 필드 write·staged·경로)는 대상 C++ 형식의 `NumericLimits<T>`로 같은 범위를 본다. FieldValue 칸은 `signedInteger`다.
- C++ 형식 대응은 `ScalarValueKind`가 `int8`(= `signed char`)·`int16`(= `short`)을 받는다. 평범한 `char`는 다른 형식이라 Opaque다. MetaCompiler는 평범한 `char` 필드·원소를 지금의 "unsupported field type"(RMC2000)으로 거부하고 `int8`·`uint8`을 안내한다(새 진단 코드를 두지 않았다). enum underlying 자리의 `char`는 RMC2401이다.
- enum underlying 8종: Clang desugar 철자 `unsigned char`·`unsigned short`·`unsigned int`·`unsigned long long`·`signed char`·`short`·`int`·`long long`만 받고 그 밖(`char`·`bool`·`long` — LLP64·LP64에서 폭이 다르다 — ·`wchar_t` 등)은 RMC2401이다. 범위 표는 런타임 `EnumUnderlyingRange`와 C# `EnumRules.Range` 한 쌍이고 UInt64는 [0, int64 최댓값]이다(넘는 열거자는 전용 문구의 RMC2401 — UE와 다른 점은 18.1절). 생성 코드: `UnderlyingTypeT` 대조 static_assert에 `uint64`·`int8`·`int16`·`int64`, int64 최솟값은 리터럴로 쓸 수 없어 `(-9223372036854775807ll - 1)`로 쓰고, Flags enum의 `IsDeclared`는 상한이 int64 최댓값(UInt64·Int64)이면 상한 비교를 내지 않는다. descriptor의 `underlying`·필드 `kind` 값은 ValueKind 이름(`UInt64`·`Int8`·`Int16`·`Int64`)이고 schema 번호는 그대로다(1.8절).
- Binds 미러 멤버도 같은 철자 해석을 거치므로 int8·int16 멤버를 받는다(지금 미러에는 그런 멤버가 없다).
- 시험: ObjectRuntime `IntegerWidth_FieldValueConversionChecksRange`·`IntegerWidth_CodecWireAndWidthLimits`·`IntegerWidth_EnumUnderlyingRangesMatchUe`·`IntegerWidth_RegisterEnumAcceptsEightUnderlyingKinds`, ObjectSerialization `IntegerWidthGraph_RoundTripKeepsBoundaryValuesAndResavesIdentically`·`IntegerWidthGraph_LoadRejectsOutOfRangeValues`·`IntegerWidthGraph_SaveRejectsUndeclaredWideEnums`·`IntegerWidthGraph_FieldAndPathWritesCheckWidth`(생성 fixture `ReflectionTestFixtures/IntegerWidthFixture.h`), ToolTests `Meta.IntegerWidthFieldsReachDescriptorAndGeneratedCode`·`Meta.PlainCharFieldIsUnsupported`·`Meta.EnumValuesFollowClangEvaluation`(8종·경계값·생성 헤더 컴파일)·`Meta.EnumUnderlyingAndValuesAreRestricted`(char·bool·long·wchar_t)·`Meta.EnumUint64ValuesAboveInt64AreRejected`(uint64 값 상한의 전용 문구).

## 3. Atomic·Transform3f·Transform3d(B9b)

### 3.1 Atomic

- `ROCKS_STRUCT(Atomic)` → `TypeFlags::Atomic`(16, struct 전용). descriptor flags `Atomic`, `StructView::IsAtomic()`. RegisterStruct는 struct 전용 허용 mask(Atomic)만 받는다. TypeRegistry.h의 "struct에는 클래스 플래그 없음" 주석을 고친다.
- **뜻: Atomic struct 값은 통째 단위다.**
  - 차이 저장(A5): 멤버 하나라도 기준과 다르면 struct Record를 쓰고 모든 멤버를 넣는다. 같으면 쓰지 않는다. 비교 대상은 struct Record 전체의 wire byte다.
  - override 집합(RCM 62행)의 단위는 그 struct 필드 경로다. 경로 쓰기로 멤버 하나를 바꿔도 struct 경로가 기록된다(10.2절의 override 경로 정규화).
  - 되돌리기 단위도 struct 통째다. 구현은 A5가 RCM 70행의 "struct 통째 되돌리기" 후속과 함께 하고, 이 단계는 단위만 정한다.
  - 텍스트 출력은 모든 멤버를 쓴다(기준 차이 출력이 생겨도).
  - SaveGame 포함 필터는 Atomic struct 안의 멤버에 적용하지 않는다(통째 — 9.1절).
  - 중첩: Atomic 안의 비Atomic 멤버도 통째로 쓴다. 비Atomic struct 안의 Atomic 멤버는 그 멤버 경로에서 멈춘다.
- 로드는 바뀌지 않는다. 누락 = 기준은 형식 규칙이다(writer가 늘 모든 멤버를 쓸 뿐이다). 경로 접근도 멤버 단위 그대로다.
- Atomic은 struct base에서 상속되고 파생이 끌 수 없다(12절, UE `STRUCT_Inherit`도 같다 — 18.2절).
- **UE `Atomic`과의 관계**: Rocks `Atomic`은 UE `STRUCT_Atomic`과 이름은 같지만 뜻은 UE `immutable` 수학 타입·native Serializer 타입의 결과(통째)를 따른다. UE `Atomic`만 켠 struct는 태그 저장에서 기준과 같은 멤버를 건너뛰고, 다른 멤버만 기준 없이 깊게 쓴다(CC:2016-2029). 이 "깊은 전체 쓰기"에 대응하는 Rocks 의미는 없다. UE 데이터를 옮길 때 `USTRUCT(Atomic)`은 Rocks `Atomic`보다 덜 쓴다는 점을 반입 도구가 알아야 한다.
- 이 단계는 플래그·MetaCompiler·descriptor·미러 표시·조회 API를 구현한다. 차이 쓰기 자체는 A5다.

### 3.2 Core 값 타입과 미러

Core 수학(`CORE/Math/Transform.h`)에 둘을 더한다(사용자 결정 U4).

**2026-11-17 좌표 규약 UE 전환 이후(현재).** 좌표·행렬 규약을 UE 5.8과 같게 바꾸면서(전체 구현 계획 개정 1.12, [수학 구현](../Implementation/Math.ko.md) 2절) `Transform`은 회전·이동·scale이 모두 double인 UE FTransform 대응이 되었고 연산은 같은 값의 `Transform3d`와 같은 구현이다(결과 비트 동일). 세 타입의 멤버·생성자 순서는 UE와 같은 rotation·translation·scale이고, 합성은 `TryCompose(parent, local)`(world = parent * local, column vector)에서 `TryMultiply(a, b)`(UE `A * B` — a를 먼저 적용, 부모·자식은 `TryMultiply(local, parentToWorld)`, 행 벡터)로 바뀌었다. 미러도 같은 순서·형식이다(필드 ID는 이름 기반이라 그대로, 저장 값이 없어 Version 1 유지). 아래 표와 API 항목은 현재 규약으로 고쳤고, B9b1·B9b2 구현 기록 중 혼합 정밀도 `Transform`·translation 먼저인 멤버 순서에 관한 서술은 그 당시 기록이며 괄호로 현재 상태를 덧붙였다.

| 타입 | 멤버(이 순서) | 계산 정밀도 |
|---|---|---|
| `Transform` | `Quatd rotation`, `Vec3d translation`, `Vec3d scale`(B9b1 당시 `Vec3d translation`·`Quat rotation`·`Vec3 scale`) | double(EIP 2.3절 authoring LocalTransform) |
| `Transform3f`(새) | `Quat rotation`, `Vec3 translation`, `Vec3 scale` | float(분해·역 TRS 구성은 double 뒤 반올림 — 아래 B9b1) |
| `Transform3d`(새) | `Quatd rotation`, `Vec3d translation`, `Vec3d scale` | double |

- API는 `Transform`과 같은 수준이다: `Identity`, `IsValid`, `HasUniformScale`, `TransformPoint`·`TransformVector`·`TransformDirection`, `TryInverseTransformPoint`·`TryInverseTransformVector`, `ToMatrix`(Transform3f는 `Mat4`(float), Transform3d는 `Mat4d` — CORE/Math/Matrix4.h:316-317), `TryFromMatrix`, `TryMultiply`(B9b1 당시 이름 `TryCompose`), `TryInverse`. 점 변환 순서(scale → rotation → translation), 합성 규약(UE와 같은 `TryMultiply(a, b)` = a 먼저, world = `TryMultiply(local, parentToWorld)` — B9b1 당시 world = parent * local), shear면 근사하지 않고 Unsupported인 실패 규약은 `Transform`과 같다(EIP 2.3절).
- 변환: `Transform` ↔ `Transform3d`, `Transform` ↔ `Transform3f`, `Transform3f` ↔ `Transform3d`를 이름 있는 명시 함수로 둔다. 넓힘은 정확하고, 좁힘은 가장 가까운 값으로 반올림한다. 좁힌 결과가 유한한지는 호출자가 `IsValid`로 본다.
- EIP 2.3절과의 관계: authoring LocalTransform은 `Transform`(B9b1 당시 혼합 정밀도, 2026-11-17부터 모든 성분 double)이다. Transform3f·Transform3d는 정밀도가 하나인 값 타입이다(UE FTransform3f·FTransform3d 데이터 반입, GPU·애니메이션용 float 변환, 도구용 double 변환). EIP 2.3절과 `Transform.h` 머리 주석에 이 관계를 적는다(21절).
- 미러(`CoreTypeBindings/CoreValueTypes.h`): `Transform3fBinding`·`Transform3dBinding`을 더한다. 17종 중 **16종에 `Atomic`을 명시한다**: Vec2·Vec2d·Vec3·Vec3d·Vec4·Vec4d·Quat·Quatd·Rotator·Rotatord·Color·LinearColor·IntVec2·IntVec3·Transform3f·Transform3d. `TransformBinding`은 **비Atomic**이다(UE `FTransform`처럼 멤버 단위 — 멤버 Vec3d·Quat·Vec3는 각각 Atomic이라 멤버마다 통째). `TransformBinding`의 세 멤버에는 `SaveGame`을 단다(UE FTransform 멤버도 SaveGame이다 — NET:2120·2124·2128).
- prefab·instance override에서 이동만 덮고 회전·크기는 기준 변경을 따라가는 UE 동작이 `Transform`에서 그대로 유지된다.

구현(B9b1)에서 정한 점(Core 타입만 — 미러·Atomic은 B9b2):

- 형태: `Transform3<T>` 템플릿 하나와 별칭 `Transform3f`·`Transform3d`(`CORE/Math/Transform.h`). 정밀도만 다르고 구조·알고리즘이 같아 Vector3·Quaternion·Matrix4·Rotator처럼 템플릿으로 두었다(UE `TTransform<T>`와 같다). 혼합 정밀도 `Transform`은 성분마다 형식이 다르고(Vec3d·Quat·Vec3) 계산 정밀도도 저장 정밀도와 달라 같은 템플릿에 넣지 않았다 — 넣으면 성분 형식 셋과 계산 형식을 매개변수로 받는 일반화가 되어 API와 미러 Binds 철자만 복잡해진다. 대신 affine → TRS 분해(`detail::TryDecomposeAffine`, double)와 역변환 가능 scale·균일 scale 판정을 공통 도우미로 나눴다. `Transform`의 결과 비트는 바뀌지 않는다(같은 연산을 같은 순서로 한다 — 분해의 열 길이도 지금 식(`AffineColumnLength::Direct`), 역변환도 지금처럼 4x4 역행렬 뒤 분해). float↔double 행렬 변환은 Matrix4의 explicit 변환 생성자(`Mat4d(Mat4)`·`Mat4(Mat4d)`, Vector3·Quaternion과 같은 관례)로 두었다. 멤버 순서는 당시 translation·rotation·scale이었다(2026-11-17부터 UE와 같은 rotation·translation·scale, 혼합 정밀도 `Transform`은 없어지고 `Transform3d` 구현을 쓴다).
- 변환 함수 이름: 넓힘은 `To…`(정확), 좁힘은 `RoundTo…`(성분마다 가장 가까운 값, 같은 거리면 짝수 쪽). `Transform::ToTransform3d`·`Transform::RoundToTransform3f`(이동만 반올림), `Transform3f::ToTransform`·`Transform3f::ToTransform3d`, `Transform3d::RoundToTransform`(회전·scale 반올림)·`Transform3d::RoundToTransform3f`. 좁힌 회전은 다시 정규화하지 않는다(단위 회전의 길이 오차는 float 반올림 수준으로 `IsValid` 허용치 안이다). 변환 생성자·암시 변환은 두지 않는다(UE는 explicit 생성자 — TransformVectorized.h:1492-1503).
- 범위 밖 좁힘: float 범위를 넘는 성분은 ±Inf다. Clang은 float 표현 범위를 [-inf, +inf]로 보아 이 변환을 정의된 동작으로 다루고(`-fsanitize=float-cast-overflow`도 float→정수만 본다), x64 `cvtsd2ss`·AArch64 `fcvt`가 IEEE 기본 환경에서 ±Inf를 낸다. 포화(FLT_MAX로 자르기)는 overflow를 유한한 값으로 숨겨 "결과 유한성은 `IsValid`로 확인" 계약을 깨므로 하지 않는다. 전제(IEEE-754 기본 환경 — 최근접 짝수 반올림, FTZ/DAZ 꺼짐)는 `Transform.h` 머리 주석에 적고, fast-math 유입은 `Base/NumericLimits.h`(Types.h를 거쳐 거의 모든 번역 단위에 들어간다)가 `__FAST_MATH__`·`__FINITE_MATH_ONLY__`(0이 아님)를 빌드 오류로 막는다(Rocks.Build의 FP 모델 인자 거부에 더한 이중 방어 — clang 21·clang-cl·NDK clang 20에서 매크로 의미 확인).
- 계산 정밀도: 위 표의 "float"는 점·벡터·방향 변환, 역변환 점·벡터, `ToMatrix`, `TryMultiply`(당시 `TryCompose`)의 행렬 곱에 적용한다. `TryFromMatrix`의 분해는 입력을 double로 정확히 넓혀 계산한 뒤 회전·scale을 T로 가장 가깝게 반올림한다(float 행렬을 double로 계산하는 `Matrix4::TryInverse`·`Quaternion::TryFromRotationMatrix`와 같다). `TryInverse`는 역 affine [S⁻¹Rᵀ | −S⁻¹Rᵀt]를 double로 직접 만들어 같은 분해를 거친다. 행렬식(s³)을 쓰지 않으므로 4x4 일반 역행렬처럼 |s|가 약 1e±102 밖에서 행렬식이 넘쳐 실패하지 않고, `TryInverseTransformPoint`·`TryFromMatrix(ToMatrix())`가 성공하는 범위와 맞는다. 역 이동·역 scale이 T 범위를 넘으면 InvalidArgument다. 그래서 같은 행렬 값의 shear·0 scale 판정이 세 타입에서 같고(B9b1 당시 혼합 `Transform`은 열 성분이 약 1e±150 밖이면 열 길이가 넘쳐 InvalidArgument가 먼저 났다 — 2026-11-17부터 `Transform`은 `Transform3d`와 같은 구현이다), float 열 길이 계산의 overflow로 표현 가능한 scale을 거부하는 일이 없다. 합성은 세 타입 모두 행렬 곱의 분해다 — 현재 `TryMultiply(first, second)` = `TryFromMatrix(first.ToMatrix() * second.ToMatrix())`(행 벡터, first 먼저), B9b1 당시 `TryCompose(parent, local)` = `TryFromMatrix(parent.ToMatrix() * local.ToMatrix())`(column vector).
- 열 길이(Transform3f·3d): 최대 성분이 [2^-500, 2^500] 밖일 때만 그 성분으로 나눠 길이를 구한다(`AffineColumnLength::Rescaled`). 범위 안에서는 지금 식과 비트가 같고, 밖에서는 제곱의 overflow(1e155에서 InvalidArgument)·subnormal 정밀도 손실(1e-160에서 상대 오차 5.6e-6)·underflow(1e-165에서 0 scale)가 없다.
- 회전 정규화: `Transform`처럼 길이 오차가 `IsValid` 허용치(1e-4) 안인 rotation은 모든 연산이 정규화해 쓴다(Transform3f는 float, Transform3d는 double로 정규화). 제곱 길이가 [2^-60, 2^60]이면 1/sqrt 한 번과 곱 네 번이고 그 밖은 `Quaternion::TryNormalize`다(IEEE 기본 연산뿐이라 결정적). B9b1 당시에는 빠른 경로 때문에 Transform3d와 같은 값의 혼합 `Transform`과 마지막 비트가 다를 수 있었다(2026-11-17부터 `Transform`이 `Transform3d` 구현을 써서 비트 단위로 같다). Transform3f `TransformPoint` 비용(Release /O2 + ThinLTO, 4096점, TSC tick/점 — 리뷰 probe)은 30.2 → 18.2다(당시 혼합 `Transform` 64.8, 정규화 없는 회전 4.0). 같은 변환을 많은 점에 쓸 때는 `ToMatrix()` 한 번 뒤 Mat4 변환(2.8)을 쓰라고 주석에 적었다.
- 역변환 가능 scale: 성분이 유한하고 0이 아니며 역수도 그 정밀도로 유한해야 한다. 거부되는 것은 |s| < 1/max(T)인 값뿐이다(float 약 2.94e-39, double 약 5.56e-309 — subnormal의 일부). 그보다 큰 subnormal은 받아들인다. 같은 float 값을 double로 계산하는 `Transform`은 float subnormal scale도 역변환한다. 역수가 유한해도 `TryInverseTransformPoint`·`TryInverseTransformVector`의 결과가 T 범위를 넘으면 비유한 성분으로 성공한다(Transform3f scale 5e-39, x = 1000 → +Inf — 세 타입 모두 주석에 적었고 동작은 바꾸지 않는다. NaN 입력 점과 구별되지 않아 실패로 바꾸지 않았다).
- 0 scale 판정 범위: 0 길이 열이 남는 합성·분해는 InvalidArgument이고, 0 scale parent와 회전된 child의 합성처럼 0 길이 열 대신 평행한 열이 생기는 행렬은 TRS로 표현할 수 없어 shear와 같이 Unsupported다(`Transform`과 같은 판정 순서). 어느 쪽이 나오는지는 회전 행렬 원소가 정확히 0인지에 달려 있으므로(Identity child면 InvalidArgument, 90°도 반올림 때문에 대개 Unsupported) 호출자는 오류 코드로 0 scale을 판정하지 않는다(`TryMultiply` 주석).
- UE 대조(경로는 Engine/Source/Runtime 기준 — 코드 주석에는 파일 이름만 두고 행 번호는 여기 둔다): `Multiply`는 음수 scale이 없으면 성분별 곱으로 shear를 버린다(Core/Private/Math/TransformVectorized.cpp:294-345). `Inverse`는 세 축 scale이 모두 SMALL_NUMBER 이하일 때만 항등이고(Core/Public/Math/TransformVectorized.h:363-374), 그 밖은 `InverseFast`가 거의 0인 축의 역수를 0으로 두며(`GetSafeScaleReciprocal` 1404-1419) 비균일 scale과 회전의 shear도 버린다(1423-1454). `InverseTransformPosition`도 거의 0인 축의 역수를 0으로 둔다(1747-1768). float↔double 변환은 explicit 생성자다(1492-1503). Rocks는 이 경우들을 실패로 드러낸다. 멤버 선언 순서는 Rotation·Translation·Scale3D다(TransformVectorized.h:75-79, NET:2081·2085·2089·2101·2105·2109).
- UE 데이터 반입 메모(B9b2·반입 단계에 넘김): UE FTransform3f·3d는 immutable이라 태그 없이 UE 선언 순서(Rotation·Translation·Scale3D)로 이진 저장된다(CC:3338-3343·3415, NET:2076·2096). 반입은 그 순서로 읽어 멤버 이름으로 대응시킨다(Scale3D → scale — 위치 대응은 안 된다). UE는 3f↔3d 불일치 태그를 `WithSerializeFromMismatchedTag`로 변환하므로(PR:491) 반입 도구는 이를 `To…`·`RoundTo…`로 대신한다.
- 시험(Core `MathTransform3Tests.cpp`): `Transform3_PointOrderIsScaleRotateTranslate`·`Transform3_MatrixRoundTripKeepsTrs`·`Transform3_ComposeAndInverseMatchAffineProduct`·`Transform3_ShearIsUnsupportedAndZeroScaleIsInvalid`(float·double 둘 다), `Transform3_WideningConversionsAreExact`·`Transform3_NarrowingConversionsRoundToNearestEven`·`Transform3_NarrowingOverflowAndUnderflowAreVisible`·`Transform3_FloatAndDoubleBoundariesFollowComputePrecision`·`Transform3_ExtremeScalesInvertAndDecompose`(극단 scale 역변환·분해, float 1e20 왕복)·`Transform3_DecompositionAgreesAcrossPrecisions`, `Matrix4_PrecisionConversionIsExplicit`(MathMatrixTests.cpp).

구현(B9b2)에서 정한 점(Atomic 스키마·플래그·조회와 미러 — 차이 쓰기·override 단위·되돌리기는 A5, 되돌리기는 RCM 70행 "struct 통째 되돌리기" 후속과 함께):

- 런타임: `TypeFlags::Atomic = 16`(`MS/TypeSchema.h` — 3.1절의 뜻을 열거자 주석에 적었다). TypeRegistry는 받는 비트를 `KnownClassFlags`(Abstract·WorldOnly)와 `KnownStructFlags`(Atomic)로 나눴다: 클래스의 Atomic, struct의 Abstract·WorldOnly·예약 비트(4·8)·그 밖의 비트는 InvalidArgument다(Atomic과 함께여도). 지금까지 struct 레코드는 스키마 flags를 복사하지 않았으므로(늘 0이라 차이가 없었다) RegisterStruct가 flags를 레코드에 남기게 했다. `StructView::IsAtomic()`은 그 스키마 비트를 읽는다 — 등록이 계산하는 형질(`ContainsStrongReference` 등)이 아니라 선언 값이라 멤버 struct의 Atomic을 바깥으로 전파하지 않는다(3.1절 중첩 규칙: 바깥이 비Atomic이면 Atomic 멤버 경로에서 멈추고, 바깥이 Atomic이면 바깥이 통째를 정한다).
- MetaCompiler: `StructSpec.Atomic`(값 없는 지정자 — `Atomic=1`·중복은 RMC2000), `ClassModel.Atomic`과 `Flags`의 16. 생성 struct 스키마는 `TypeSchema{…, Guid{}, Flags}`로 flags를 싣는다(지금까지 `0u` 고정). CLASS 지정자 표에는 Atomic이 없어 `ROCKS_CLASS(Atomic)`은 지금의 "unsupported CLASS specifier"(RMC2000)다. 생성 `GeneratedType<S>`에 Atomic 상수는 두지 않았다(쓰는 곳이 없다 — B9k가 상속 대조에 필요하면 더한다).
- descriptor: struct `flags`의 쓰기 순서는 선언 플래그 Atomic 다음 생성 형질이다(Atomic → ContainsStrongReference → RequiresWorldOnlyOwner → ContainsReferenceArray). 읽기는 struct 항목만 Atomic을 받고(클래스 항목의 Atomic과 중복은 모르는·중복 flag RMC1000), import 모델의 Atomic이 된다. 형질과 달리 필드에서 계산할 수 없는 선언 값이라 LinkImported가 대조하지 않는다 — import descriptor의 Atomic은 대조 없이 믿는다. 지금은 MetaCompiler에서 import 모델의 Atomic을 쓰는 곳이 없고 런타임 스키마 flags는 소유 모듈의 생성 코드가 정하므로 영향이 없다. **B9k(Atomic 상속)나 A5가 의존 모듈에서 이 값을 쓰기 시작하면 생성 `GeneratedType<S>::Atomic` 상수와 의존 모듈 생성 코드의 static_assert 대조(예: `static_assert(GeneratedType<Base>::Atomic == …)`)를 함께 넣는다** — 형질의 "import descriptor flags를 믿지 않는다" 원칙과 같게 한다. Atomic 상속(12절)은 B9k가 SchemaValidator·TypeRegistry에 WorldOnly 상속처럼 더한다.
- 미러: `Transform3fBinding`(`Binds = "rocks::Transform3f"` → Clang 정규 철자 `rocks::Transform3<float>`, 멤버 `Vec3 translation`·`Quat rotation`·`Vec3 scale = Vec3::One()` — 2026-11-17부터 `Quat rotation`·`Vec3 translation`·`Vec3 scale`)과 `Transform3dBinding`(`rocks::Transform3<double>`, 같은 순서의 `Vec3d`·`Quatd`·`Vec3d` — 지금은 `Quatd`·`Vec3d`·`Vec3d`)을 Core 선언 순서로 더했고, 안정 ID는 `ids add`로 CoreTypeBindings 명세에 발급했다(타입 2·필드 6). 미러 선언마다 `Atomic`을 명시했다(16종 — `TransformBinding`만 없다). `TransformBinding` 멤버의 `SaveGame`은 필드 플래그 단계(B9h1)가 단다. Transform3 미러의 멤버 대조는 생성 `VerifyBinds`(이름·형식·개수·선언 순서)가 하고, 시험이 미러 선언과 Core 선언을 static_assert로 한 번 더 맞춘다.
- 3.3절 정정 문구(RCM 62·64·70행, RF 결정 22)는 이 문서를 넣을 때 이미 반영되어 있어 바꾸지 않았다.
- 시험: ObjectRuntime `AtomicStruct_RegisterStructAcceptsOnlyTheAtomicFlag`·`AtomicStruct_IsAtomicIsDeclaredPerStructAndNotPropagated`(클래스 필드의 struct view 포함)·`AtomicStruct_ClassRegistrationRejectsTheAtomicBit`·`AtomicStruct_CoreValueMirrorsAreAtomicExceptTransform`(CoreTypeBindings 모듈 등록 = 17종, 16종 Atomic, Transform 멤버 셋은 각각 Atomic)·`AtomicStruct_Transform3MirrorsMatchCoreTypes`(멤버 이름·대상 미러·크기·정렬 — 스키마 필드 순서는 필드 ID 순이라 선언 순서는 파일 머리의 static_assert와 생성 `VerifyBinds`가 고정한다, `AtomicStructTests.cpp`), ToolTests `Meta.StructSpecifiersAreRestricted`(Atomic 값·중복 행)·`Meta.ClassAtomicSpecifierIsUnknown`·`Meta.StructAtomicReachesDescriptorAndSchemaFlags`(descriptor flags 순서·Version과 함께·멤버에서 전파 없음·생성 스키마 16u)·`Meta.StructAtomicDescriptorRoundTrips`(Read → Write byte 동일, 의존 모듈 import, 클래스 Atomic·중복 Atomic RMC1000).

### 3.3 RCM·RF 정정 문구

- RCM 62행 끝: "Atomic struct(리플렉션 B9b)는 그 struct 필드 경로가 단위이며 멤버로 내려가지 않는다."
- RCM 64행 첫 문장: "struct 필드는 기본적으로 **멤버 단위**로 비교·저장한다(UE 태그 직렬화의 멤버별 비교와 같다). 단 `Atomic` struct는 **통째 단위**다: 멤버 하나라도 기준과 다르면 모든 멤버를 쓰고, override 단위·되돌리기도 그 struct 경로다. Core 값 타입 미러 17종 중 `Transform`(UE FTransform 대응)만 비Atomic이고 나머지는 Atomic이다. UE는 수학 타입을 native Serializer나 Immutable 이진 직렬화로 통째 쓰고, `FTransform`만 멤버 단위로 쓴다(리플렉션 B9 18.2절)."
- RCM 70행: "Atomic struct의 되돌리기는 통째다(구현은 struct 통째 되돌리기 후속과 함께)."
- RF 결정 22(1024행) 끝: "struct의 차이 단위는 Atomic 여부로 정한다(리플렉션 B9b)."

## 4. Name(B9c)

- C++ `rocks::Name`(세션 토큰 — CORE/Text/Name.h:10-28). 클래스 필드·struct 멤버·Array·StaticArray 원소·Map 키·값·Set 원소·Optional 내부.
- wire String(8). 값은 **표시 문자열**이다(번호 접미 포함, 예 `Socket_7`). None은 빈 문자열로 쓴다(표시 변형 `NONE`도 빈 문자열 — 결정적).
- 내용 규칙: 유효 UTF-8, NFC, NUL 없음, 길이는 UE 5.8과 같은 규칙 — 번호 접미(`SplitNameText`)를 뗀 base가 UTF-16 코드 단위로 1,023 이하(`MaxNameBaseUtf16Units`, 보충 문자는 2단위)다. UE `NAME_SIZE`는 null 포함 1,024 UTF-16 코드 단위이고(NameTypes.h:57), FName 생성은 번호를 먼저 떼고(`MakeDetectNumber` → `ParseNumberFromName`, UnrealNames.cpp:3414-3432·NameTypes.h:259-261) 남은 base 길이를 `NAME_SIZE`와 비교한다(UnrealNames.cpp:3024-3033 → 3271 `Len >= NAME_SIZE`). 그래서 UE 이름이 모두 들어가고 UE가 거부하는 이름은 Rocks도 거부한다. 이 규칙의 최대 표시는 3 byte 글자 1,023개 + `_2147483646` = 3,080 byte(`MaxNameFieldBytes`)이고, 그 byte를 넘는 입력은 UTF-8·NFC 판정 전에 거부한다. 쓰기·encode·decode 1단계가 같은 함수로 검사한다. NFC 판정은 Core Unicode를 쓰고 정규화는 하지 않는다(입력 계층인 ReflectionText가 NFC로 만든다 — OF 1.1절과 같은 분담).
- 비교: Core Name 규칙(ASCII만 대소문자 무시, 비ASCII는 byte 비교, UE 5.8 번호 접미 — CORE/Text/NamePool.h:35-39). UE FName도 정확히 ASCII만 접는다(18.3절). Map 키·Set 원소의 중복 판정도 이 규칙이다.
- 차이 저장의 같음은 표시 문자열 byte다. 대소문자만 바꾼 값은 "다름"으로 저장된다(의도한 편집이며 무해하다 — 사용자 결정 U7). UE는 `Identical`이 대소문자 무시라 저장하지 않는다.
- NamePool 위치: `RegistryOptions`에 `NamePool* names`를 더한다(빌림, Registry보다 오래 산다). Engine이 pool 하나를 만들어 에셋 Registry·World Registry에 같이 준다(전역 singleton 없음 — RCM 32행). Name 필드를 가진 타입을 pool 없는 Registry에 만들면 그 필드에는 None만 둘 수 있다: None이 아닌 토큰의 쓰기·저장과 None이 아닌 표시 문자열의 복원은 Unsupported다(기본 None은 pool이 필요 없다 — 구현(B9c2)에서 정한 점).
- 생성자 기본값: 생성자는 `Allocator&`만 받으므로 Name 필드의 C++ 기본값은 None뿐이다. 기본 이름이 필요한 값은 프로파일·클래스 기본값 레코드(A5)·도구가 채운다.
- Core 추가(B9c1 — `CORE/Text/NamePool.h`·`Name.h`):
  - `NamePool::TryFind(StringView) const -> Result<Name>`: intern하지 않는 조회(entry·예산 예약·할당 없음), 없으면 NotFound. 결과는 같은 입력을 `TryIntern`한 결과와 `==`다. byte가 같은 표시 entry가 있으면 그 토큰이고, 없으면 비교 identity와 **번호가 같은** 표시 가운데 가장 먼저 게시된 entry의 토큰(첫 표시)이다. 기본 None(빈 문자열·`None`·`_7`)은 언제나 기본 None 토큰이고, 번호 없는 None 표시 변형(`none`)은 byte가 같은 표시 entry가 없으면 기본 None 토큰이다. 잘못된 UTF-8은 InvalidArgument, 실행 중이 아니면 ShuttingDown이다(TryIntern과 같은 순서).
  - pool 없는 비교 `NameTextEquals(StringView, StringView) -> bool`과 base·번호 분해 `SplitNameText(StringView) -> NameTextParts{base, number}`. 1단계 Map<Name> 중복 판정과 `SamePropertyPath`가 쓴다. 해시는 지금 `TryMakeNameKey`(Name.h:144)를 쓴다.
- 쓰기 경로(필드 write·staged write·경로 쓰기)와 저장 encode는 토큰의 domain이 그 Registry pool인지 확인한다(다르면 WrongContext — 생성 thunk의 값 대입 자체는 검사하지 않는다, 아래 B9c2).
- GC 없음. Required 거부(RMC2202).
- 텍스트: 출력은 그대로, None은 `None`(UE 비Delimited 출력과 같다). 입력은 빈 값·`None`(대소문자 무시)을 None으로 받는다.

구현(B9c1)에서 정한 점(Core API만 — Name 종류·codec·2a intern은 B9c2):

- TryFind의 번호: Rocks pool entry는 번호 접미까지 담은 표시 원문이다. 그래서 base만 같고 번호가 같은 entry가 없으면 NotFound다("Actor"만 있을 때 "Actor_7"). 그런 토큰을 만들면 `Acquire`가 표시를 찾지 못해 StaleHandle이 된다. Map<Name> 키는 모두 그 pool에 intern된 이름이므로 키 조회 의미는 같다(NotFound = 그 키 없음). 번호 있는 None(`None_3`)도 entry가 있어야 찾는다. UE 기본 구성(`UE_FNAME_OUTLINE_NUMBER` 0)은 번호를 FName 밖에 두어 문자열 부분만 찾고, 번호를 entry에 넣는 구성은 접미까지 정확히 찾는다(NameTypes.h:213-222). Rocks는 뒤쪽과 같다.
- 첫 표시: 같은 비교 identity·번호의 표시 가운데 게시 순번이 가장 작은 entry다(비교 이름과 번호가 같은 표시는 한 bucket에 있고, id는 게시 순번이다). UE `FNamePool::Find`가 정확한 표시를 먼저 찾고 없으면 비교 entry(처음 저장된 표시)를 돌려주는 것과 같다(UnrealNames.cpp:1863-1876). 번호 없는 None 표시 변형은 정적 `None`이 첫 표시다.
- 잘못된 UTF-8은 NotFound가 아니라 InvalidArgument다(TryIntern·`TryMakeNameKey`와 같은 오류 — 손상 입력을 "없음"으로 숨기지 않는다).
- 동시성: gate 한 번 안에서 bucket 하나를 한 번 훑어(byte 일치를 만나면 바로, 아니면 첫 표시) 조회만 하므로 진행 중 연산 수를 늘리지 않고 allocator를 부르지 않는다. 게시 전인 병행 TryIntern의 이름은 NotFound다(후보 할당 중에 멈춘 intern으로 시험이 고정한다). allocator callback 안에서 불러도 gate 밖이라 교착하지 않는다.
- "번호 없음" 표지: `Name::GetNumber`·`NameTextParts::GetNumber`가 번호 없는 이름에 돌려주는 값을 이름 있는 상수 `Name::NoNumber`(= -1, UE `NAME_NO_NUMBER` 대응)로 두었다. 이 값은 형식 최댓값이 아니다 — 유효한 외부 번호가 0 이상이고 UE도 -1을 쓰므로 음수 하나를 표지로 쓴다.
- `NameTextEquals`는 bool을 돌려주고 UTF-8을 검사하지 않는다. 호출 자리(1단계 중복 판정·경로 비교)는 이미 유효 UTF-8·NFC를 검사한 값을 비교하고, 규칙이 ASCII byte(대소문자·`_`·숫자)만 보므로 잘못된 입력에도 정의된 답을 낸다. 같은 pool의 intern 토큰 `==`·`TryMakeNameKey` 같음과 일치한다(시험으로 고정). UE `FNameHelper::EqualsString`(UnrealNames.cpp:3148-3192 — 번호 접미 먼저, `_N`은 None, Strnicmp)과 같은 규칙을 토큰 없이 원문 둘에 적용한다.
- `SplitNameText`는 문법만 본다: `_7`은 base 빈 문자열·번호 7이다(Name 의미의 None 판정은 `NameTextEquals`·TryIntern 몫 — UE도 빈 base의 번호 이름은 None이다, UnrealNames.cpp:3025-3045). 번호 규칙은 UE 5.8 `ParseNumberFromName`(NameTypes.h:231-266)과 같다: 끝 숫자 1–10자리, 그 앞 `_`, 두 자리 이상이면 선행 0 없음, 값 < 2,147,483,647(외부 번호 0–2,147,483,646). UTF-8 검사는 없다(ASCII byte만 보므로 다중 byte 문자 중간에서 자르지 않는다). `NameLease::BaseView`도 같은 분해 함수를 쓴다.
- 시험(Core `NameLookupTests.cpp`): `NameFind_ReturnsPublishedTokenWithoutAllocating`(할당 시도 0·entry·예약 불변, 다른 번호·선행 0·NUL 접미 NotFound), `NameFind_FullPoolStillFindsAndReportsNotFound`, `NameFind_CaseVariantReturnsFirstPublishedDisplay`(기본·충돌 hash mask, 비ASCII byte 비교, embedded NUL), `NameFind_NoneRulesNeedNoEntry`, `NameFind_StateAndInvalidInputLeavePoolUnchanged`(오류 경로의 Stats 불변), `NameFind_ConcurrentWithInternSeesPublishedOrNotFound`(무작위 병행 스모크), `NameFind_PendingInternIsNotFoundUntilPublished`(후보 할당 안에서 멈춘 intern — 게시 전 NotFound·Stats 불변·callback 안 조회, 게시 전 대소문자 변형은 첫 표시), `NameTextEquals_FollowsPoolComparisonRules`(번호 경계·None·비ASCII), `NameTextEquals_AgreesWithInternFindAndKey`(원문 37개의 모든 쌍: 전체 pool에서 NameTextEquals·NameKey 같음 = intern `==`, 짝수 색인만 intern한 부분 pool에서 TryFind의 존재·`==`가 NameTextEquals와 같음 — 홀수 색인 변형이 첫 표시 경로를 탄다), `NameTextSplit_FollowsUe58NumberBounds`(직접 쓴 UE 경계값 표와 SplitNameText·intern 번호·`BaseView` 대조).

구현(B9c2)에서 정한 점(Name 종류·`RegistryOptions.names`·1단계 수집·2a intern — 성질 표 행은 1.3절):

- 공개 API: `Object/NameField.h`의 `MaxNameBaseUtf16Units`(1,023)·`MaxNameFieldBytes`(3,080 — base 규칙이 허용하는 최대 표시)·`ValidateNameFieldText(text, scratch)`(내용 규칙 하나 — byte 상한 → UTF-8 → NUL → base UTF-16 단위 → NFC 순, 모두 InvalidArgument, NFC 판정 할당 실패는 그 오류. 복원은 Archive reader가 String의 UTF-8을 먼저 본다 — 오류 코드는 같다)·`AcquireNameFieldText(pool, token, scratch) -> Result<NameLease>`(토큰 검사 + 저장할 표시 문자열 — None은 빈 lease)·`ValidateNameFieldToken`(같은 검사, lease를 바로 놓는다)·`IsNoneNameText`(= `NameTextEquals(text, "")`), `RegistryOptions::names`·`ObjectRegistry::Names()`, `FieldValue::name`, `FieldCodecContext::Names()`(저장 문맥이 그 Registry의 pool로 정한다), `FieldDecodeContext::CollectName`·`TakeName`(기본 Unsupported — 그래프 문맥만 구현), `StructView::ContainsName()`.
- 토큰 검사 순서: 구조(`Name::IsValid` 아님 InvalidArgument — pool 유무와 무관) → 기본 None(`NameKind::None`)이면 성공(pool 불필요) → pool 없음 Unsupported → pool `Acquire`(실행 중이 아니면 ShuttingDown — 초기화 전도 같다, 찾지 못하면 토큰 domain ≠ pool domain일 때 WrongContext·같을 때 StaleHandle) → 번호 없는 None 표시 변형("none")이면 빈 표시 → 표시 문자열의 내용 규칙(pool은 NUL·분해형·긴 원문도 intern하므로 InvalidArgument). 성공 경로는 pool gate를 Acquire·lease 반환에서만 잡는다(domain은 찾지 못했을 때만 `Stats`로 읽는다 — NamePool을 고치지 않았다). 검사 지점은 필드 write(`FieldWriteOperation` — 소프트 참조 규칙처럼 읽기 전용 정책 뒤, 수동 callback도 지키게), staged write(생성 `WriteGeneratedStagedField` — owner `GetForWrite`(접근·생존·검사 중 Busy) 뒤, 소프트 참조와 같은 순서), 경로 쓰기(PathRunner 6단계 `ValidateFieldWrite` 바로 뒤 — 실패 사유는 `WriteReason`: InvalidArgument는 InvalidValue, 그 밖은 None), 저장 encode(`WriteValueWire` — C++에서 직접 넣은 토큰을 다시 검사하고 표시 byte만큼 Spend — 청구가 검사 뒤인 것은 표시를 얻어야 길이를 알기 때문이다)다. `WriteTargetValue<Name>`는 토큰을 대입만 한다(검사는 호출 경로).
- **pool 없는 Registry의 None(스펙 보강)**: 4절 원문은 "그 필드의 쓰기·복원은 Unsupported"였다. 그대로 하면 생성자 기본값(None)만 가진 객체도 pool 없는 Registry에서 저장한 뒤 다시 열 수 없다(저장은 None을 빈 문자열로 쓰므로 pool이 필요 없다). 그래서 기본 None은 pool 없이 쓰기·저장·복원하고 None이 아닌 값만 Unsupported로 했다. None 표시 변형 토큰(`NoneDisplay` — 어느 pool의 entry)은 pool·domain 검사를 받는다.
- **2a의 None 문자열(스펙 보강)**: 4.1절의 "모두 intern"을 None 문자열(빈 문자열·`None` 대소문자 변형·빈 base의 번호 이름)은 intern하지 않고 기본 None 토큰으로 두는 것으로 좁혔다. 저장이 어느 None이든 빈 문자열이라 다시 저장한 byte가 같고, pool entry를 만들지 않으며, pool 없는 Registry도 None을 복원할 수 있다. 번호 있는 `None_3`은 None이 아니라 intern한다.
- 1단계: `ReadValueWire`가 표시 문자열을 view로 읽고 그 몫(byte)을 Spend한 뒤(소진된 예산으로 검사하지 않게 검사 전) 내용 규칙을 본다. 2단계(기록하지 않는 단계)는 내용을 다시 보지 않는다 — `TakeName`이 1단계 기록과 byte 같음을 보장하고, NFC 판정 할당이 2단계의 입력 실패 지점이 되지 않게 했다(Spend 규약대로 1단계는 두 배를 청구한다 — 보수적). `ResolveParsedName`이 기록하는 단계면 `CollectName`(값 하나에 한 번, None 문자열 포함 — 순서가 단순하다), 아니면 `TakeName`을 부른다(단일 값 필드·struct 멤버·배열 원소 공통). 그래프 1단계 문맥은 노드의 `names`(`StoredName{text, token}` — text는 입력·`node.migrated`·struct 마이그레이션 보관본을 빌린다)에 더하고 2a 몫 byte + `NameInternWork`(16)를 `Charge`로 한 번 청구한다(2단계는 intern하지 않으므로 두 배가 아니다). 2단계 적용 몫(`ReserveApply`)에는 Name 문자열 복사가 없다(토큰을 쓴다). 1단계는 ObjectRegistry·pool에 닿지 않는다(시험이 Validate 뒤 pool 통계 불변을 본다).
- 2a: `ObjectGraphStage::CreateObjects`가 사전 확인(`CheckCreatePreconditions`) 뒤·`CreateNodes` 전에 `InternNodeNames(allocator, registry.Names(), nodes)`를 부른다. 그래프 안에서 byte가 같은 표시 문자열은 첫 출현만 TryIntern하고 나머지는 그 토큰을 쓴다(중복 표 — 첫 출현 순이라 결정적, 표 할당 실패 OutOfMemory). `TryIntern`은 pool allocator callback(사용자 코드)을 부른다 — callback이 Registry에 재진입해 노드 이름을 점유하면 사전 확인이 무효가 되어 Create가 AlreadyExists로 실패하고 트랜잭션이 고정된다(계약 위반, 손상·부분 공개 없음 — GraphStage·ObjectGraph.h 주석). None이 아닌 값이 있는데 pool이 없으면 intern 전에 Unsupported, `TryIntern`의 실패(CapacityExceeded·OutOfMemory·ShuttingDown)는 그 오류다. 객체를 만들기 전이라 트랜잭션을 고정하지 않고 Stage만 실패 상태가 되며, 이미 intern한 entry는 pool에 남는다(OF 5.7절 2a 실패 목록). 사전 확인 실패면 intern하지 않는다(pool이 늘지 않는다).
- 2단계: `TakeName`은 기록 순번의 토큰을 주되 다시 읽은 표시 문자열이 기록과 byte가 다르거나 기록이 없으면 InvalidArgument(방문 순서 계약 위반)이고, `EndNode`가 노드의 기록을 모두 소비했는지 본다(struct 마이그레이션 보관본과 같은 방식). 2a 토큰은 그 Registry pool의 것이고 내용은 1단계가 검사했으므로 생성 decode는 staged write의 토큰 검사를 거치지 않는다(`DecodeGeneratedField`의 Name 갈래 — 2단계가 입력 때문에 실패하지 않게).
- 관찰 struct: 등록 형질 `containsName`(Name 멤버·`Array<Name>` 멤버, Transient 포함, 멤버 struct·원소 struct에서 전파)을 두고, 그래프 1단계가 `ObservedStructs`의 struct가 참조 또는 Name을 담으면 InvalidArgument로 거부한다(관찰 값은 1단계 임시 값이라 토큰이 없다). codec도 1단계 관찰 자리의 Name 멤버·원소를 InvalidArgument로 막는다(방어).
- 시험: ObjectRuntime `NameField_TextRulesFollowUeLengthAndRejectUtf8NulAndNonNfc`(base 1,023/1,024단위 — ASCII·3 byte 글자·보충 문자, 최대 번호 접미·번호가 아닌 접미, 3,080 byte 경계)·`NameField_TextChecksLengthBeforeNfcAndPropagateAllocationFailure`·`NameField_TokenChecksPoolDomainAndDisplay`(구조 오류와 pool 없음 순서, 초기화 전·종료 뒤 ShuttingDown)·`NameField_ValueConversionAndWire`·`NameField_DecodePhasesCollectThenTakeTokensInOrder`(2단계 재검사·청구 없음)·`NameField_CodecRejectsNameInObservationPositions`(NameFieldTests.cpp), ObjectSerialization `NameGraph_RoundTripKeepsDisplayNumberAndNone`(다른 pool로 복원·다시 저장 byte 같음·None entry 없음)·`NameGraph_RegistryWithoutPoolKeepsOnlyNone`·`NameGraph_WritesCheckPoolDomainAndContent`(필드·struct 멤버·배열 원소·원소 struct 안·staged·저장, 실패한 쓰기 뒤 값 불변)·`NameGraph_FieldWriteOperationChecksTokens`(등록 write 직접 호출)·`NameGraph_LoadRejectsInvalidNameText`·`NameGraph_NoneTextsLoadAsDefaultNoneWithoutEntries`(pool 있는·없는 Registry)·`NameGraph_InternFailureEndsLoadBeforeConstruction`(Validate 뒤 pool 불변, CapacityExceeded·생성자 미실행·트랜잭션 미고정·entry 남음)·`NameGraph_PreconditionFailureInternsNothing`·`NameGraph_MigratedRecordsKeepNameOrder`(노드·struct 마이그레이션 보관본)·`NameGraph_ValidateChargesInternWork`(같은 wire의 String 배열과 원소당·byte당 차이 = byte + 16, 1)·`NameGraph_ObservedStructsMustNotContainNames`(직접·원소 struct·일반 struct 멤버 전파·대조)(NameGraphTests.cpp·NameGraphLoadTests.cpp — 공용 도우미 NameGraphTestSupport.h, 생성 fixture `ReflectionTestFixtures/NameFieldFixture.h`), ToolTests `Meta.NameFieldsReachDescriptorAndGeneratedCode`·`Meta.NameRejectsRequired`.

### 4.1 복원의 intern

- 1단계는 Name 문자열을 검사하고 위치를 산출물에 차례로 기록한다. 2a(`CreateObjects` 사전 확인, Game 스레드)가 대상 Registry의 pool로 모두 intern해 노드별 토큰 표를 만든다(None 문자열은 intern하지 않고 기본 None이다 — 4절 "구현(B9c2)에서 정한 점"). 2단계는 같은 순서로 토큰을 소비한다(마이그레이션 보관본을 차례로 대조하는 지금 방식과 같다 — GraphApply.cpp:101-113). 순서가 어긋나면 InvalidArgument(계약 위반)다.
- 작업량: 1단계가 Name 수 × (byte + 상수)를 2a 몫으로 미리 청구한다(OF 5.4절 Od2 "사전 확인 비용은 1단계가 청구한 몫이 덮는다"와 같은 방식). 구현(B9c2)의 상수는 `NameInternWork` 16이다(값마다 중복 표 조회, 서로 다른 표시마다 TryIntern 한 번 — 해시·gate 1–2번·entry 할당). NamePool의 bucket은 이름 수를 따라 늘어 intern 비용이 평균 O(byte)이고 pool의 크기에 달려 있지 않다(GameNetworking 7.34절 "이름 표"). 그래프 안 같은 표시의 중복 intern은 하지 않는다.
- 실패: pool의 CapacityExceeded·OutOfMemory는 2a 실패로 로드를 끝낸다(생성자 실행 전). 손상이 아니므로 A1이 CorruptPackage로 바꾸지 않는다. 이미 intern한 entry는 남는다. pool entry는 pool 수명 자원이고 다시 쓰이므로 누수가 아니다(UE name table도 지우지 않는다). OF 5.7절 2a 실패 목록에 "Name pool 한도"를 더한다.
- 한 트랜잭션의 여러 Stage(SCC)는 각자 자기 2a에서 intern한다.
- 관찰 struct(`FieldCodecHooks::ObservedStructs` — 1단계 임시 값으로 넘긴다)는 Name을 (직간접으로) 담을 수 없다. 참조를 담는 struct와 같은 자리에서 InvalidArgument다(OR/FieldCodecHooks.h 관찰 규칙).

## 5. WeakObjectRef·ClassRef(B9d)

### 5.1 WeakObjectRef PROPERTY

- C++ `WeakObjectRef<T>`(OR/ObjectRefs.h:196-214, handle만 담는다). 클래스 필드·struct 멤버·Array·StaticArray 원소·Map 값. `FieldKind::Value`, `value.type` = 기대 대상(0 = Object).
- GC: 방문하지 않는다(지금도 생성 Trace가 WeakObjectRef를 방문하지 않는다 — RuntimeTypeOps.h:322-323). ReferenceObserver도 관찰하지 않고, 편의 복원의 도달 검사에도 넣지 않는다(OF 5.5절). 쓰기 장벽 없음.
- 쓰기 검증: 대상이 같은 Registry에서 살아 있고 기대 타입의 파생이어야 한다(`TypeRegistry::IsA`). null 허용.
- encode: 대상이 죽었거나 stale이면 null을 쓴다(진단 없음 — weak의 정상 상태).
- decode: 노드 번호면 그 객체 handle, 기대 타입 위반은 TypeMismatch(강한 참조와 같은 규칙. UE는 경고 후 null — 18.4절). 외부 번호(`0x80000000 | i`)는 writer가 쓰지 않으므로 InvalidArgument다.
- 같음(RCM 63행): non-null은 대상 정체성으로 비교한다.
- Required 거부(RMC2202). 런타임에 저절로 null이 되므로 "늘 non-null" 계약을 지킬 수 없다(UE weak 속성도 NonNullable이 될 수 없다 — PropertyWeakObjectPtr.cpp:56).
- 참조 wire는 문맥 매개변수(RF 6.1절)이므로 문맥에 `WriteWeakReference`·`ReadWeakReference`를 더한다(graph v2 = U32). `ExternalReferenceInfo`(OF 5.3절)에 `bool weak`를 더한다.
- 저장 단위: weak는 **같은 저장 단위(그래프) 안만** 보존한다. 셀 사이 entity 참조(SL 4.3절)는 World 단계의 영속 entity 참조가 맡는다.

저장 정책별 집합 밖 weak 처리(`GraphExternalPolicy` — Oe의 Reject·Admit·Include):

| 정책 | 집합 안 대상 | 집합 밖 대상 |
|---|---|---|
| Reject(기본) | localId | null + `ExternalReference` 진단(값 2 = weak null). 저장은 실패하지 않는다(강한 참조만 거부 대상) |
| Admit | localId | hook에 `weak = true`로 묻는다. weak는 같은 대상의 slot 캐시(강한 참조가 먼저 Import한 대상 포함)를 쓰지 않고 출현마다 묻는다. Null·Import면 null + 진단(값 2 — weak import는 없다), Reject면 진단(값 0) 뒤 InvalidArgument |
| Include(편의 저장) | 최종 집합 기준 localId | 값 위치(노드 Record offset)와 대상 handle을 기록해 두고, 모든 노드를 encode한 뒤 최종 집합에 있으면 localId, 없으면 0으로 제자리 덮어쓰고 그때 진단(값 2)한다. weak는 집합을 넓히지 않는다 |

- Include의 지연 덮어쓰기는 참조 wire가 U32 고정 폭이라 가능하다(Oe의 외부 번호 위치 표와 같은 방식 — GraphExternal.cpp:77-114). 그래서 노드 encode 순서가 결과를 바꾸지 않는다.
- 지연 항목은 (출력 위치, 대상 handle, objectIndex, 진단 경로 사본)이다. 경로 사본은 최대 `MaxPropertyPathSteps` 단계이고 1.6절 표기(삽입 순번)라 key를 복사하지 않는다. 그 메모리는 Oe 위치 표처럼 그래프 바이트 누계·작업량에 청구한다(GraphExternal.cpp:90-104). 진단은 모든 노드 encode가 끝난 뒤 기록 순서대로 한 번에 낸다(encode frame이 없어도 경로·objectIndex가 남는다).
- Admit hook 계약(OF 5.3절 예시 hook)에 `info.weak` 분기를 적는다. weak를 보지 않는 hook이 Import를 골라도 저장은 실패하지 않는다(위 표).
- 결정 21(RF 1023행): World의 parent·children을 리플렉션 WeakObjectRef로 옮길지는 World 단계가 정한다. 이 단계는 가능하게만 한다.

구현(B9d1)에서 정한 점:

- 문맥 API(`Object/FieldCodec.h`): `FieldEncodeContext::WriteWeakReference(out, target, expectation)`(Required 검사 없음 — 직렬화기 구현은 가상 `WriteWeakReferenceWire`)와 `FieldDecodeContext::ReadWeakReference(reader, expectation)`. 둘 다 기본 구현은 Unsupported라 weak를 모르는 문맥(시험 문맥 등)은 바꾸지 않아도 된다. wire tag는 강한 참조와 같은 `ReferenceWireType()`이다(`detail::FieldWireType`). `AdmitExternalReference`는 `weak` 인자를 받아 `ExternalReferenceInfo::weak`를 채우고, weak면 `required`는 늘 거짓·`slot`은 0이다(weak import는 없다).
- 생성 codec: `detail::WeakReferenceField<T>`(부분 특수화)가 `WeakObjectRef<T>`를 알아보고 `ScalarValueKind`가 WeakObjectReference를 준다. `StaticReferenceNative<WeakObjectRef<T>>` = `NativeTypeKey<T>`라 encode·decode가 정적 대상 타입도 기대 형식으로 넘긴다. `Array<WeakObjectRef<T>>`는 `Array<E>`(ValueArray, U32 원소 고정 폭)이고 Registry 컨테이너가 아니다. 생성 Trace는 weak 필드·원소를 방문하지 않는다(`IsReference`는 ObjectReference만, `TraceArrayField(Array<E>)`는 무동작).
- 저장(encode)의 "죽었거나 stale": null·비정규 null, 집합 노드의 생존 조회(`InspectLifecycle`)나 대상 타입 획득(`AcquireType`)이 StaleHandle·Destroyed(회수·재사용·논리 파괴·cutoff)면 진단·hook 질의 없이 0을 쓴다. 그 밖의 오류(다른 Registry의 handle WrongContext, 스레드·종료·재진입)는 그대로 실패한다 — weak가 잘못된 문맥을 가리키는 것은 정상 상태가 아니다(스펙에 없던 구분, 안전한 쪽). 산 대상은 강한 참조와 같이 정적 대상 타입·스키마 기대 타입 검사(TypeMismatch) 뒤 정책을 따른다. weak는 slot 캐시를 보지 않는다.
- Include 지연 덮어쓰기: encode 때 이미 집합 안인 대상은 바로 local ID를 쓰고(local ID는 한번 정해지면 바뀌지 않는다), 밖이면 자리값 0을 쓰고 지연 항목 `WeakDeferral{position, target, objectIndex, pathOffset, pathSteps}`를 기록한다(경로 사본은 따로 둔 경로 표 — 1.6절 표기라 key를 복사하지 않는다). 메모리는 Oe 위치 표와 한 누계로(`GraphEncodeContext::TableBytes` = 위치 표 + 지연 항목 + 경로 사본) 노드 앞까지의 출력 + 저장 표 ≤ `maxBytes`를 항목마다·노드 끝마다 보고, 항목·경로 byte와 표 성장의 원소 이동을 작업량에 청구한다. 위치는 필드 writer offset → 노드 Record offset으로만 바꾸고(외부 참조 위치 표와 같은 필드 끝 재배정), 모든 노드를 encode한 뒤·NodeTable과 출력 조립 전에 `ResolveWeakDeferrals`가 노드 Record에 제자리로 덮어쓴다(출력 offset까지 옮길 필요가 없다). 항목마다 작업량 2이고, 최종 집합 밖이면 0을 두고 그 항목의 objectIndex·경로(진단 `field` = 경로 마지막 단계, `objectType` = 그 노드 타입)로 진단(값 2)을 기록 순서대로 낸다. 지연 항목도 직렬화기가 준 필드 writer에만 쓸 수 있다(다른 writer InvalidArgument).
- 복원: 1단계 참조 token에 `weak` 표시를 더했다(`ReferenceToken::weak`). weak 값의 외부 참조 번호(`0x80000000 | i`)와 nodeCount 초과는 InvalidArgument, 노드 번호는 강한 참조와 같이 token으로 기록해 모든 노드를 해석한 뒤 기대 형식을 판정한다(TypeMismatch). 편의 복원의 도달 검사는 weak token을 따라가지 않는다. 2단계는 노드 handle을 대입하며(생성 decode thunk의 weak 갈래 — staged 쓰기의 대상 검사를 다시 하지 않는다, 2단계는 입력 때문에 실패하지 않는다), 2단계 몫은 강한 참조와 같이 참조 연결 1(배열은 non-null 원소 수)을 더해 1단계가 청구한다.
- 관찰 struct(스펙에 없던 규칙, Name과 같은 이유): 1단계에는 대상 노드 handle이 없어 weak 값이 늘 null로 보이므로, weak를 (직간접으로) 담는 struct는 `FieldCodecHooks::ObservedStructs`에 둘 수 없다(InvalidArgument). 등록 형질 `StructView::ContainsWeakReference`(중첩 struct 멤버·struct 원소 배열에서 전파, Transient 포함 — `ContainsStrongReference`와 무관해 `Array<S>`·SubstituteStruct 대상은 그대로)를 더했다.
- 쓰기 검증: `FieldWriteOperation`·`detail::ValidateFieldWrite`·경로 쓰기(5단계 lease)는 강한 참조와 같은 대상 검사(같은 Registry의 생존 객체 — 파괴 요청 Destroyed, 다른 Registry WrongContext — 와 스키마 기대 타입의 파생, null 허용)를 쓴다. 정적 대상 타입은 생성 write(`detail::ValidateWeakTarget` — RuntimeTypeOps.h), 경로 끝 지점(`PathCursor::CheckWeakTarget` — StaticTypeMismatch), staged 쓰기(`ConstructionContext::AcquireType` — 이 트랜잭션의 공개 전 객체도 받는다)가 본다. 쓰기 장벽·관찰자 기록은 없다(대입).
- 다른 Registry의 handle(리뷰 반영): 조회 API(`AcquireType`·`InspectLifecycle`)는 다른 Registry의 handle을 회수된 handle과 같은 StaleHandle로 알리므로, 저장 encode는 정책·hook 질의 전에 `ObjectRegistry::OwnsHandle`(domain 비교 — 새 공개 함수)로 먼저 갈라 WrongContext로 실패한다(세 정책 모두 — 조용한 null로 잃지 않는다). 쓰기(`FieldWriteOperation`·경로 쓰기·`detail::ValidateWeakTarget`·staged 쓰기)도 같은 판정으로 WrongContext다. 같은 Registry에서 죽은 대상만 null이다(staged 쓰기의 파괴 요청·회수 대상은 `ConstructionContext::AcquireType`의 StaleHandle).
- 표 성장(리뷰 반영): 지연 항목 표·경로 사본 표는 Array 성장 규칙(`ArrayGrowthCapacity` — 기하 성장)으로 늘고 표가 자랄 때만 기존 원소 이동을 청구한다(정확한 크기 예약은 항목마다 표 전체를 옮겨 작업량이 항목 수의 제곱이었다). 그래프 저장·복원의 다른 표(외부 위치 표·slot 표·노드 표·Name 기록·참조 token)는 이미 TryPushBack(기하 성장)이거나 루프 밖 한 번 예약이다.
- 리플렉션 읽기(read thunk·경로 읽기)는 대상이 회수된 뒤에도 저장된 handle을 그대로 돌려준다 — "회수 뒤 null"은 `TryPin`·Resolve를 거칠 때다. 그래서 RCM 63행의 같음 비교(A5 차이 저장·override 판정)는 죽은 handle을 null로 정규화한 뒤 비교해야 한다(둘 다 저장 결과는 0이다).
- Admit 정책에서 hook이 없거나 `AdmitExternalReference`를 재정의하지 않은 hook(기본 Reject)이면 집합 밖 weak 하나가 저장을 InvalidArgument로 실패시킨다(Reject 정책은 같은 입력을 null + 진단으로 통과시킨다 — weak에 가장 엄격한 쪽이 Admit 기본값이다). Admit hook은 `info.weak`를 보고 Null을 고른다(`FieldCodecHooks` 사용 예).
- 시험(ObjectSerialization): `WeakObjectRefGraph_RoundTripInsideTheGraph`·`WeakObjectRefGraph_RejectPolicyWritesNullAndReports`·`WeakObjectRefGraph_AdmitAsksEveryWeakOccurrenceWithoutSlotCache`·`WeakObjectRefGraph_IncludeOverwritesDeferredWeakIndependentOfNodeOrder`·`WeakObjectRefGraph_IncludeDeferralsAreChargedToGraphBytesAndWork`(같은 출력 byte에서 필요한 maxBytes가 항목 수에 정확히 선형)·`WeakObjectRefGraph_IncludeDeferralWorkIsLinearInEntries`(작업량 증분이 항목 수 두 배마다 1.5–2.5배, 기본 한도에서 12,000개 Include 저장)·`WeakObjectRefGraph_DeadTargetsEncodeNullAndTypeMismatchFails`(다른 Registry의 handle은 세 정책 모두 WrongContext·질의 0 포함 — WeakObjectRefGraphTests.cpp), `WeakObjectRefGraphLoad_RejectsExternalAndOutOfRangeNumbers`·`WeakObjectRefGraphLoad_ExpectedTypeViolationIsRejected`·`WeakObjectRefGraphLoad_WeakEdgesAreNotReachabilityOrGcEdges`(도달 검사 제외·GC가 weak만 남은 대상 회수)·`WeakObjectRefGraphLoad_ObservedStructsCannotHoldWeakReferences`(WeakObjectRefGraphLoadTests.cpp), `WeakObjectRefField_WritesCheckLiveTargetAndExpectedType`·`WeakObjectRefField_StagedWritesAcceptTransactionObjects`(WeakObjectRefFieldTests.cpp), fixture `ReflectionTestFixtures/WeakObjectRefFixture.h`.

### 5.2 ClassRef와 타입 도구 이름

- C++ 값 타입 `ClassRef<Base>`(ObjectRuntime `Object/ClassRef.h`): `TypeId id` 하나, 0 = null. `Base`는 리플렉션 클래스(아니면 RMC2003). 위치는 1.3절 표. SL `Class<T>`(SL 4.2절)가 이것이다.
- `value.type` = Base ID(필수 — 의존으로 붙잡지 않는다, 아래 "구현(B9d2)에서 정한 점"). wire Guid(7). `FieldValue.guid`.
- `ClassRef::Resolve(TypeRegistry&) -> Result<TypeLease>`: 등록·클래스·Base 파생을 다시 확인하고 lease를 준다. RCM 2단계의 등록 핸들(세대·revision 캐시 — RCM 30행)은 이 위에 RCM 2단계가 더한다.
- Required 허용(non-null).
- 검사 시점:

| 시점 | 검사 | 실패 |
|---|---|---|
| 쓰기(FieldValue·경로·텍스트) | 등록됨, 클래스(struct·enum 아님), `IsA(id, Base)`, Deprecated 아님(B9h2가 더한다) | InvalidArgument(미등록은 NotFound) |
| encode | 쓰기 검사에서 Deprecated만 뺀다(C++가 직접 넣은 값을 검사하되, 로드한 값을 다시 저장할 수 있게 한다 — UE도 Deprecated 클래스를 가리키는 클래스 참조 값을 저장한다. 저장 불가 판정은 객체의 클래스로 한다, SaveContext.cpp:136-148) | 저장 실패 |
| decode 1단계 | 등록·클래스·Base 파생(TypeRegistry 조회 — ObjectRegistry 접근 아님). Deprecated 클래스면 값은 유지하고 `DeprecatedType` 진단 | 새 정책 `unknownClass`: Reject(기본, NotFound) 또는 ReportAndNull(`UnknownClassReference` 진단 뒤 null). Map 키·Set 원소는 늘 Reject(1.7절) |
| 생성(RCM 3단계) | 추상·생성 가능성 | RCM 37행의 구분 오류 |

- 추상 클래스는 담을 수 있다(UE TSubclassOf도 담는다). 생성 가능성은 생성 때 따로 본다(RCM 37행).
- Base 판정은 schema 사슬의 `TypeRegistry::IsA`(TypeRegistry.h:120)를 쓴다. 영속 값이 TypeId이므로 판정도 TypeId 사슬로 한다. (구현: 쓰기·encode·decode는 스키마 Base ID의 schema 사슬과 정적 Base의 native 사슬을 함께 보고, `ClassRef::Resolve`는 Base가 불완전 타입일 수 있어 native 사슬만 본다 — 아래 "구현(B9d2)에서 정한 점".)
- **타입 도구 이름**: `asset-new <Type>`·`asset-list --type=<Type>`(AS 571·573행)·ClassRef 텍스트·InstancedStruct `_structType`·Sparks가 같은 이름 하나를 쓴다.
  - 문법: `[A-Za-z_][A-Za-z0-9_]*('.' [A-Za-z_][A-Za-z0-9_]*)*`(Sparks 모듈 경로 `Weapons.Sword` — SL 0절). `:`는 쓰지 않는다. `none`은 예약이다(대소문자 무시).
  - 기본값은 C++ 타입의 한정하지 않은 이름이다. 충돌하면 `ROCKS_CLASS(Name="…")`·`ROCKS_STRUCT(Name="…")`로 정한다.
  - 유일성: 대소문자 무시로 TypeRegistry 안에서 유일하다(등록 AlreadyExists). MetaCompiler는 모듈과 import 범위에서 RMC2203으로 먼저 잡는다.
  - TypeRegistry에 도구 이름 → TypeId 색인을 더한다(A0-Ob가 둔 TypeId·native 키 색인 자리 — OF 11절 N3).
- TypeId 텍스트: 입력은 32자 16진(rocksids.json 형식)과 36자 소문자 하이픈 형식을 모두 받고, 출력은 36자 하나다(같은 codec의 Guid·AssetId와 같다).

구현(B9d2)에서 정한 점(성질 표의 새 행은 1.3절):

- C++ 값 타입 `ClassRef<Base>`(`Object/ClassRef.h`): `TypeId` 하나, `Of<T>()`(T가 Base의 C++ 파생인지 static_assert — T의 생성 헤더가 보여야 한다)·`Id`·`IsNull`·`==`·`Resolve(TypeRegistry&)`(null InvalidArgument, 그 밖은 아래 판정 — Base 판정은 등록 base 사슬의 native 키라 같은 C++ 타입의 별칭 TypeId도 받는다). Base는 불완전 타입이어도 된다: 판정이 모두 `NativeTypeKey<Base>`(정적)와 스키마 Base ID(실행)로 하므로 생성 코드가 Base의 생성 헤더를 include하지 않는다(MetaCompiler의 생성 헤더 include는 Enum·Struct 대상만 — `ClassRef<Self>`나 파생 클래스를 Base로 두어도 include 순환이 없다).
- **Base는 의존으로 붙잡지 않는다**(스펙의 "의존 계수"에서 바꿨다): 등록 때 Base가 있어야 하면 `ClassRef<Self>`와 나중에 등록되는 파생 클래스를 Base로 둔 선언(UE `TSubclassOf`에서 흔하다)이 등록 순서 때문에 실패한다. 강한 참조의 기대 타입처럼 쓰기·저장·복원 때 조회하고, Base를 해제하면 그 뒤의 판정이 실패할 뿐이다(값은 남는다). `value.type` 0은 등록 InvalidArgument다(대상 ID 필수).
- 판정 규칙은 하나다(`detail::CheckClassReferenceLease` — 값 TypeId로 클래스 레코드를 연 결과, 스키마 Base ID, 정적 Base native): 미등록 NotFound, 클래스가 아닌 레코드(struct·enum — 조회의 TypeMismatch를 바꾼다)·Base 파생 위반 InvalidArgument, 추상 클래스 허용. 공개 조회는 `TypeRegistry::AcquireDerivedClass(type, base)`(base 0 InvalidArgument)다.
- 쓰기: `detail::ValidateClassReference`(`ObjectRegistry::AcquireRegisteredType`)를 값 내용 검사로 읽기 전용 정책 뒤에 부른다 — `FieldWriteOperation`은 실제 대상 스키마의 Base(원본 스키마의 Base가 다르면 그것도), 생성 write·staged write thunk는 정적 Base, 경로 쓰기는 검증 지점(PathRunner)이 스키마 Base로 보고 그 클래스 lease를 쥔 뒤 생성 thunk가 `PathCursor::CheckClassTarget`으로 정적 Base를 대조한다(StaticTypeMismatch). 실패한 쓰기는 값을 바꾸지 않는다.
- 문맥: `FieldCodecContext::AcquireClassReference(type, base)`(기본 Unsupported). 복원 1·2단계 문맥은 `TypeRegistry::Acquire`만 쓰고(ObjectRegistry 접근 아님 — 잠금으로 보호되어 worker 1단계에서도 부른다), 저장 문맥은 `AcquireRegisteredType`(소유 스레드)이다.
- encode: Required null 검사(`CheckRequired`) 뒤 non-null 값을 조회 1 Spend로 다시 판정하고 실패하면 저장이 실패한다(C++가 직접 넣은 값). Required 실효 값 검사 모드(2c)는 Required만 본다(조회 없음).
- decode(`detail::ResolveClassReference`): 1단계는 조회 1을 Spend(규약대로 2단계 몫까지 두 배)한 뒤 판정한다. 새 정책 `FieldDecodePolicy::unknownClass`(`UnknownClassPolicy::Reject` 기본·`ReportAndNull`)는 **미등록에만** 적용하고, 등록됐지만 클래스가 아니거나 Base의 파생이 아닌 값은 정책과 무관하게 InvalidArgument다(표의 "등록·클래스·Base 파생" 검사 중 정책 칸은 미등록만 적었다 — 값을 바꾸는 정책을 넓히지 않는 안전한 쪽). ReportAndNull은 진단 hook이 없으면 NotFound다(미선언 enum처럼 진단 없이 값을 바꾸지 않는다). 진단은 `FieldDiagnosticKind::UnknownClassReference`(valueType = 저장된 클래스 TypeId, path = 값 위치 — 배열 원소는 [f[i]], 원소 struct 멤버는 [f[i], m])다.
- 2단계(입력 때문에 실패하지 않는다)는 TypeRegistry를 다시 조회하지 않는다(조정자 결정 — 처음 구현의 ReportAndNull 재조회는 두 단계 사이 등록 변경 때 1단계가 판정하지 않은 비파생 ID를 객체에 남길 수 있었다, 리뷰 재현). 1단계가 null이 아닌 저장 값마다 판정(유지·null)을 방문 순서대로 기록하고(`FieldDecodeContext::CollectClassReference` — 그래프 복원은 노드의 `classes` 기록, 항목 byte를 1단계 작업량으로 청구), 2단계는 같은 순서로 `TakeClassReference`(저장 값 대조 — 어긋나면 계약 위반 InvalidArgument, 노드 끝에 기록이 남아도 InvalidArgument)로 받아 그대로 쓴다. 그래서 두 단계 사이에 등록이 바뀌어도 결과는 1단계 판정·진단과 같다(`ObjectGraphStage` 주석의 "등록 변경" 계약). Name의 1단계 수집·2단계 소비와 같은 구조다. 생성 decode는 staged write의 등록 검사(ObjectRegistry 조회)를 다시 하지 않는다. ClassRef 값은 1단계에서 정해지므로 관찰 struct(`ObservedStructs`) 제한이 없다. 기록을 지원하지 않는 decode 문맥(기본 구현 Unsupported)은 ClassRef를 복원할 수 없다.
- Deprecated 자리: 쓰기 거부와 decode의 `DeprecatedType` 진단은 B9h2가 이 판정 뒤에 더한다(encode는 허용 — 주석으로 자리만 두었다). ClassRef 텍스트(타입 도구 이름·TypeId 32·36자 입력)는 B9i3이다.
- **타입 도구 이름**: `TypeSchema::toolName`(끝 칸), 문법 판정 `IsTypeToolName`(Meta/TypeSchema.h — C# `TypeToolName.IsValid`와 같은 규칙, `none` 대소문자 무시 예약). TypeRegistry는 클래스·struct를 한 이름 공간으로 대소문자 무시 유일하게 등록하고(AlreadyExists — 실패한 등록은 상태 불변), ASCII 소문자로 접은 해시 색인으로 `AcquireByToolName`(빈 이름 InvalidArgument, 없으면 NotFound)을 준다. 색인 조회는 잠금 안이고 할당은 `mutating_` 아래 잠금 밖의 새 색인이며(ID·native 색인과 같은 규칙), 해제가 남긴 칸은 다음 등록이 정리한다. 빈 이름(수동 등록)은 색인에 넣지 않는다 — 같은 C++ 타입을 다른 TypeId로 등록하는 별칭 스키마는 생성 스키마를 복사하면 이름이 같아 AlreadyExists이므로 `toolName`을 비운다(별칭을 등록하는 기존 시험 ObjectGraphReviewTests·ReferenceSchemaReviewTests·ReadOnlyReviewTests를 그렇게 고쳤다). enum은 이 이름 공간에 넣지 않았다(대상은 asset 명령·ClassRef·InstancedStruct의 클래스·struct다 — Sparks가 enum을 타입 이름으로 쓰므로 20절 열린 문제로 남긴다). 대소문자 무시 해시는 Core 공용 `HashStringBytesIgnoringAsciiCase`(Core/Hash/TypeHash.h — Name pool bucket과 같은 함수)다.
- MetaCompiler: `ROCKS_CLASS(Name="…")`·`ROCKS_STRUCT(Name="…")`(형식 위반 RMC2203), 기본은 한정하지 않은 C++ 이름(같은 값의 Name은 지정하지 않은 것과 같다), 생성 스키마 `toolName`과 descriptor 클래스·struct 항목 `toolName`(실효 이름 — 읽기는 형식을 검사한다, RMC1000). 유일성(RMC2203)은 이 모듈의 타입끼리, 이 모듈 타입·import 타입 사이, import한 모듈끼리(`CompilerDriver.LoadImports` — 정규 이름 중복의 RMC2004와 같은 자리, 리뷰 반영) 모두 본다. 같은 정규 이름의 재선언은 RMC2004가 먼저다.
- 시험: ObjectRuntime `TypeToolName_RegistrationRulesAndLookup`·`TypeToolName_IndexSurvivesGrowthAndErasure`·`TypeToolName_ClassReferenceFieldRegistration`(TypeToolNameTests.cpp), ObjectSerialization `ClassRefGraph_RoundTripKeepsClassIds`·`ClassRefGraph_UnknownClassFollowsDecodePolicy`·`ClassRefGraph_DecodeRejectsNonClassAndBaseViolations`·`ClassRefGraph_SaveRechecksDirectValuesAndRequired`(struct 멤버 포함)·`ClassRefGraph_ApplyUsesValidateDecisionsDespiteRegistryChange`(Validate 뒤·ApplyFields 전에 미등록 ID를 무관한 클래스로 등록해도 1단계 판정대로 null — 명시적 순서)·`ClassRefGraph_DecodeChecksStaticBase`(ClassRefGraphTests.cpp — 정책 무관 InvalidArgument는 ReportAndNull·진단 hook에서도 진단 0으로 확인), `ClassRefField_WritesCheckRegistrationClassAndBase`·`ClassRefField_StagedWritesCheckClasses`·`ClassRefField_AliasSchemaChecksSourceAndStaticBase`·`ClassRef_ResolveAndGeneratedToolNames`(ClassRefFieldTests.cpp — 공용 도우미 ClassRefTestSupport.h, 생성 fixture `ReflectionTestFixtures/ClassRefFixture.h`), ToolTests `Meta.ClassReferenceFieldsReachDescriptorAndGeneratedCode`·`Meta.ClassReferenceBaseMustBeReflectedClass`·`Meta.TypeToolNameRules`(C++ 이름 `none` 포함)·`Meta.TypeToolNamesAreUniqueAcrossImports`·`Meta.TypeToolNamesAreUniqueAmongImportedModules`(descriptor toolName 형식 RMC1000 포함), Core `HashStringBytesIgnoringAsciiCaseIsFoldedFnv1a`.

## 6. Optional(B9e)

- C++ `Optional<T>`(CORE/Optional.h — 저장소 + `hasValue_`, :200-201). 클래스 필드·struct 멤버에만 둔다(원소·키·값이면 그 컨테이너 쪽 코드 RMC2304·2305·2307 — 15절, SL 4.2절 "타입 인자에는 `?`를 쓸 수 없다", SL 4.2절 "`?`는 중첩되지 않는다").
- 내부: Bool·정수·실수·Enum·Guid·AssetId·Digest·String·Name·값 struct(1.3절). 참조·컨테이너·Optional·InstancedStruct·Text는 거부한다.
- schema: `value = {Optional, 0}`, `element` = 내부 형식.
- wire Optional(14): present byte + (set이면) 내부 wire·payload. UE도 present 플래그 + 값의 같은 배치다(18.5절).
- **누락과 unset은 다르다**: 필드가 Record에 없으면 기준 값이다(생성자가 set으로 만들었으면 set). unset은 present = 0으로 쓴다.
- decode 2단계: set이면 `ObjectAllocator()`로 `Emplace`한다(String·allocator struct 내부). 할당만 실패한다.
- struct 재귀: C++ 불완전 타입으로 이미 막히지만 MetaCompiler 순환 DFS(RMC2302)가 Optional 간선도 따라간다.
- GC 없음. Required 거부.
- 경로: 단일 값 내부면 FieldValue(`kind` = 내부 종류, `present`)로 읽고 쓴다(present = false가 reset). struct 내부면 aggregate이고, 경로 연산 `EmplaceOptional`(기본 생성)·`ResetOptional`, 멤버 경로 `opt.member`는 set일 때만 쓴다(아니면 NotFound + 사유 `OptionalUnset`).
- 차이 단위(A5): Optional 필드 통째(present와 값이 한 단위).
- 텍스트: 명령행은 대입 종류 `Unset`(`--unset=<경로 목록>` — 10.4절)으로 unset하고, 값 표기는 내부 표기다. Optional<struct>를 기본값으로 set하려면 `opt={}`를 쓴다. JSON은 null = unset이다(UE JSON import는 null 필드를 건너뛰어 unset으로 되돌릴 수 없다 — 18.5절).

구현(B9e)에서 정한 점(성질 표 행은 1.3절):

- 스키마·descriptor: `FieldSchema{value = {Optional, 0}, element = 내부 형식, maxElements = 0}`. 등록(`ValidateFieldList`)은 value.type 0·내부 종류가 성질 표의 Optional 내부·maxElements 0을 보고, Required는 내부 종류와 무관하게 거부한다(InvalidArgument — unset이 정상 값이다). descriptor 필드는 배열처럼 `element`를 쓰고(`value`에는 type이 없다) 읽기가 내부 종류·maxElements 0·Required 없음을 검사한다(RMC1000). 상속 필드 대조는 지금의 element 비교 그대로다.
- `FieldValue::present`(기본 **true**): Optional 단일 값 필드는 `kind` = 내부 종류, `present` = set 여부다. 기본을 true로 둔 것은 스펙에 없던 결정이다 — Optional이 아닌 필드의 쓰기·읽기 코드가 이 칸을 몰라도 되고, unset은 명시적으로만 생긴다. unset 쓰기는 값 칸을 보지 않는다(enum ID 포함 — `ValidateFieldWrite`는 unset이면 내용 검사를 건너뛴다). Optional이 아닌 필드·배열 원소에 `present = false`를 쓰면 InvalidArgument다(`ValidateFieldWrite`·`WriteTargetValue`·생성 write thunk·`EncodeFieldWire` — 안전한 쪽). unset 읽기는 값 칸을 기본값으로 두고 enum이면 type에 그 enum ID를 싣는다(읽은 값을 그대로 다시 쓸 수 있게).
- 쓰기: 생성 thunk `detail::WriteOptionalValue`·`AssignOptionalValue`(Object/GeneratedFieldAccess.h). unset 자리에 새 String을 만들 때는 객체 allocator(`ObjectAllocator()` — 살아 있는 객체는 `ObjectRegistry`, staged·복원 2단계는 `ConstructionContext`, 1단계 관찰 임시 값은 `ObservationScratch`), set 자리는 그 값의 allocator로 만들고 할당 없는 Swap·이동으로 게시한다. 살아 있는 객체의 Optional<String> 쓰기는 String 필드와 같이 할당부터 게시까지 encode 고정을 쥔다. unset으로 되돌릴 때는 옛 값을 지역으로 옮긴 뒤 비우고(이동된 값의 소멸자는 allocator를 부르지 않는다) 고정을 푼 뒤 소멸한다. staged 쓰기의 Optional<Name>은 set일 때만 Name 필드와 같은 토큰 검사를 한다.
- codec: 사슬에 다섯째 조각 `Object/OptionalFieldCodec.h`를 두었다(ArrayFieldCodec 뒤, GeneratedFieldCodec 앞). 단일 값 내부는 `EncodeFieldWire`·`ParseFieldValue`가 Optional 필드를 직접 다루게 넓혔고(수동 함수표의 범용 codec `EncodeThroughFieldValue`·`DecodeThroughFieldValue`도 Optional<단일 값>을 그대로 쓴다) 내부 값 해석 본문을 `ParseValuePayload`로 뽑았다. 값 struct 내부는 `EncodeOptionalStruct`(EncodeStructRecord — 제외 멤버·Required 검사 모드·SubstituteStruct·필드 누계 규칙이 struct 필드와 같다)·`DecodeOptionalStruct`(`StructRecordSource`에 Record 내용 출처 `record`를 더했다 — 버전·마이그레이션 원본 byte·newerVersion·관찰 규칙이 struct 필드와 같다)다. 자리 표가 tag로 거르지 못하는 Optional 내부의 ClassRef·WeakObjectRef는 성질 표가 등록에서 막으므로 codec까지 오지 않는다.
- `FieldDecodeContext::OpenRecordBytes(record, expected, min, max)`(기본 Unsupported): 스펙의 "Span을 받는 OpenRecord판"이다. 같은 이름의 오버로드 대신 새 이름을 쓴 것은 파생 문맥이 한쪽만 override하면 다른 쪽이 가려지는(-Woverloaded-virtual) 일을 막기 위해서다. 그래프 1단계는 맨 위(없으면 객체) Record의 `OpenNestedRecord`와 필드 누계, 최상위면 2단계 몫(단독 reader의 Optional 내용 넘기기 + 단독 Record Open)으로 **Record byte의 두 배**를 미리 청구한다(1.2절 "뒤 단계 주의"). 2단계는 스택이 비면 단독 `RecordReader::Open`, 있으면 맨 위의 `OpenNestedRecord`다.
- 누락과 unset: Record에 없는 Optional 필드는 생성자 값 그대로이고, unset은 옛 값을 비운다. set으로 저장된 Optional<struct>의 빠진 멤버는 그 자리의 기준 값이다 — 자리가 unset이면 2단계가 먼저 기본 값(`S(Allocator&)` 또는 `S()` — `detail::MakeAllocatedValue`)을 만들고, 생성자가 이미 set으로 만든 자리면 그 값 위에 쓴다(struct 필드의 "누락 = 기준"과 같은 규칙, 스펙에 없던 세부). 2단계가 실패하는 것은 할당뿐이다.
- 경로(Object/PropertyPath.h): 단일 값 Optional은 최상위면 등록 read·write, struct 멤버면 `detail::PathOptionalValue`가 `present`로 읽고 쓰고 옛 값을 돌려준다(Optional<String> 옛 값은 previous의 allocator로 고정 아래 복사). Optional<값 struct>는 aggregate라 통째 읽기·쓰기가 `AggregateValue`이고, 새 연산 `PathEmplaceOptional`(기본 값 — 이미 set이면 기본 값으로 바꾼다, 스펙에 없던 세부)·`PathResetOptional`(이미 unset이면 무동작)을 더했다. set 여부 조회 `PathIsOptionalSet`(Result<bool> — Optional<struct>는 통째 PathRead가 AggregateValue이고 멤버가 없는 struct도 있으므로 B9i3 asset-info 출력의 `--unset=opt`/`opt={}` 선택과 CU4 Undo가 이것을 쓴다, 읽기라 ReadOnly를 막지 않는다)도 더했다. 세 연산은 끝이 Optional<값 struct>여야 하고(아니면 TypeMismatch 사유 `NotOptional` — 단일 값 Optional은 `present`로 쓴다) ReadOnly 전파는 `detail::ValidateOptionalEdit`가 본다. 멤버 경로 `opt.member`는 set일 때만 닿고 unset이면 NotFound + 사유 `OptionalUnset`이다(읽기·쓰기 모두 — 쓰기는 검증 지점이 thunk보다 먼저라 유효 플래그 ReadOnly인 자리면 ReadOnly가 먼저다). 문자열 경로는 Optional<struct> 뒤의 `.`를 받는다. 생성 thunk의 정적 대조 `PathCursor::CheckTarget`에 Optional 여부를 더해 스키마의 S 필드와 C++ `Optional<S>` 멤버의 혼동을 막는다.
- MetaCompiler: `FieldModel.Kind = "Optional"`·`ElementKind` = 내부 종류(`TargetKind`·`StructTarget`이 내부로 판정 — 깊이·순위·순환 DFS·생성 헤더 include·WorldOnly 소유자 형질이 Optional<struct> 간선을 따른다), `IsAggregate`(생성 함수표 모양). 위치 규칙: 배열 원소의 Optional은 RMC2304, 내부 형식 오류(중첩 Optional·배열·weak·소프트·클래스 참조·cv·지원하지 않는 형식·참조 struct)는 RMC2306, Required는 RMC2202다. 강한 참조 `Optional<ObjectRef<T>>`와 보통의 참조 struct 내부는 Core `Optional`의 noexcept 이동 static_assert로 Clang 단계가 먼저 실패한다. 그 진단은 `Array`와 같은 변환(CompilerDriver — 첫 error가 Core `Optional.h`·`Containers/Array.h`이고 그 note가 이 모듈 입력의 멤버 선언이며 그 내부가 강한 참조를 담을 때)으로 멤버 위치의 RMC2306(NATIVE 멤버는 RMC2205, PROPERTY·NATIVE가 둘 다면 RMC2204)이 된다(시험 `Meta.OptionalStaticAssertFailureIsReportedAtTheMember`). noexcept 이동을 직접 정의한 참조 struct는 static_assert를 지나 철자 해석 뒤 `CheckOptional`의 RMC2306에 닿는다. Map·Set 위치(RMC2305)는 그 컨테이너가 생기는 B9f2에서 더한다. 값 멤버 순환은 C++ 불완전 타입이 먼저 막으므로 RMC2302 시험은 Binds 미러가 자기 실제 타입을 Optional로 담는 경우로 했다.
- 읽기는 `present`를 늘 정한다: `CopyTargetValue`·`ParseValuePayload`가 값을 담으면 true로 두어(리뷰 반영) 재사용한 FieldValue에 앞선 unset 읽기의 false가 남지 않는다. Optional이 아닌 enum 자리에 다른 enum ID + `present = false`면 ID 검사(TypeMismatch)가 present 검사(InvalidArgument)보다 먼저다(`ValidateFieldWrite` 오류 순서).
- Required 거부: Optional 필드는 대상 종류(내부)로 Required를 판정하고 Optional 내부 종류 가운데 Required를 받는 종류가 없다는 성질 표 불변식을 `Meta/TypeSchema.h`의 static_assert(`NoOptionalInnerAcceptsRequired`)와 C# 표 시험이 고정한다(등록·descriptor의 Optional 전용 거부 절은 이 불변식 아래 죽은 절이라 지웠다). 원본 선언은 MetaCompiler가 Optional 전용 문구의 RMC2202로 먼저 거부한다.
- A5 주의: set Optional<struct>의 내부 멤버도 `DecodeStructRecord`가 멤버마다 `MarkPresent`를 부른다. 차이 단위는 "Optional 필드 통째"(위)이므로 A5가 override 집합을 채울 때 Optional 내부 멤버의 present를 그 Optional 필드 하나로 접어야 한다(지금 `NotePresent`는 무동작).
- 텍스트·JSON 표기(`--unset`·`opt={}`·null)는 ReflectionText(B9i3·B9i4)가 한다.
- 시험(ObjectSerialization): `OptionalGraph_RoundTripSetUnsetAndInnerKinds`·`OptionalGraph_MissingFieldKeepsConstructorValueAndUnsetResets`·`OptionalGraph_WireErrorsAreRejected`·`OptionalGraph_ApplyAllocationFailureRollsBack`(OptionalGraphTests.cpp), `OptionalField_FieldValueKindIsInnerAndPresentTracksSet`·`OptionalField_PathEmplaceResetAndUnsetMember`·`OptionalField_StagedWritesCheckNamesAndUseObjectAllocator`·`OptionalField_PathIsOptionalSetReportsSetState`·`OptionalField_ReadsResetPresentAndEnumIdComesFirst`·`OptionalField_ManualFunctionTableRoundTrip`(OptionalFieldTests.cpp), `OptionalGraph_TopLevelStructContentIsPrechargedTwice`(1단계 최소 작업량 증가가 최상위 Optional<struct>는 struct 안보다 내용 byte만큼 정확히 크다)·`OptionalGraph_InnerRecordMigrationUsesTheContentBytes`·`OptionalGraph_ObservedStructsSeeOptionalMembers`·`OptionalGraph_RequiredInsideOptionalStructFollowsSetState`·`OptionalGraph_RemainingInnerKindsRoundTrip`(OptionalGraphLoadTests.cpp — 공용 도우미 OptionalTestSupport.h, 생성 fixture `ReflectionTestFixtures/OptionalFixture.h`), ObjectRuntime `ValueKindProperties_OptionalInnerStructMustBeValueStruct`, ToolTests `Meta.OptionalFieldsReachDescriptorAndGeneratedCode`·`Meta.OptionalStructTraitStaticAssertIsChecked`·`Meta.OptionalInnerTypeRules`(cv 포함)·`Meta.OptionalStaticAssertFailureIsReportedAtTheMember`·`Meta.OptionalNestingDepthIsLimited`·`Meta.OptionalElementUsesContainerCode`·`Meta.OptionalRejectsRequired`·`Meta.OptionalStructCycleIsRejected`·`Meta.OptionalFieldsRoundTripThroughImportedDescriptors`, `Meta.ArrayDescriptorIsReadStrictly`의 Optional 변이.

## 7. Map·Set·ObjectRefMap(B9f)

### 7.1 Core 컨테이너(B9f1)

`Core/Containers/OrderedMap.h`에 `OrderedMap<K, V, Hasher, KeyEqual>`, `Core/Containers/OrderedSet.h`에 `OrderedSet<T, Hasher, KeyEqual>`을 둔다(사용자 결정 U6). 헤더 첫 주석에 "삽입 순서를 보존한다 — 키 정렬이 아니다"를 적는다. 지금 Core HashMap은 open addressing·tombstone이고 순서를 보존하지 않는다(Core/Containers/HashMap.h의 `HashMap::Erase`·`ForEach`·반복자 — 순회는 슬롯 순서).

- 구조: 조밀 항목 Array(삽입 순서) + open addressing 색인(u32 위치) + 죽은 항목 표시. 제거는 항목을 죽은 것으로 표시하고, 죽은 수가 산 수의 절반을 넘거나 성장할 때 압축한다(상환 O(1)).
- 같은 키 대입은 위치를 유지하고, 제거 뒤 다시 넣으면 끝에 붙는다(Sparks `m[k] = v` — SL 4.2절).
- 순서는 해시 값과 무관하다. 그래서 순회·직렬화가 해시 seed·플랫폼과 무관하게 결정적이다.
- API는 Core HashMap 규약을 따른다(Core/Containers/HashMap.h의 `HashMap` 공개 멤버, Docs/Implementation/HashCollections.ko.md): `explicit OrderedMap(Allocator&, Hasher = {}, KeyEqual = {})`, `Count`·`IsEmpty`·`Find`·`Contains`, `Insert -> Result<InsertOutcome>`(`AlreadyPresent`), `InsertOrAssign`, `FindOrAdd`, `Reserve`, `Compact`, `Erase`, `Clear`·`Reset`, `ForEach`·반복자. 할당은 `Result`, 예외 없음. Name 키는 Core `Hash<Name>`과 같은 필드(Core/Hash/TypeHash.h의 `SeededHash<Name>` — 아래 해시 항목)로 해시한다.

구현(B9f1)에서 정한 점:

- 항목 배열과 색인(칸 수 = 용량 × 2, 용량은 2의 거듭제곱)은 할당 한 번이다(저장소는 `Core/Containers/OrderedEntryTable.h`의 `detail::OrderedEntryTable<K, V>` — OrderedMap이 정책·순회 가드를 얹고 OrderedSet은 OrderedMap을 감싼다). 삭제는 항목을 죽은 것으로 표시하고 색인 칸을 삭제 칸으로 바꾸며, 빈 항목 자리는 다시 쓰지 않는다(UE sparse array의 free list 재사용이 순서를 깨는 지점 — 18.6절). 위치 상한은 2^31(색인 표지 `EmptySlot`·`DeletedSlot` 아래)이고 넘으면 Overflow다.
- 압축 시점: 끝의 죽은 항목은 그 `Erase`·`EraseIf`가 바로 뗀다. 죽은 수가 산 수의 절반을 넘으면 그 `Erase`·`EraseIf`가 제자리에서 앞으로 당긴다(할당 없음, 옮긴 항목의 색인 칸만 고침). 가득 찬 저장소에 넣을 때는 죽은 항목이 용량의 1/8 이상이면 제자리 압축, 아니면 두 배 성장하며 산 항목만 옮긴다(작은 죽은 수로 매 삽입마다 O(용량) 압축이 반복되지 않게). `Reserve`도 같은 상환 규칙이다: 용량은 되는데 끝자리가 모자라면 죽은 항목이 용량의 1/8 이상이거나 원소가 용량의 절반 미만일 때만 제자리 압축하고 아니면 두 배 성장한다("삭제 + `Reserve(Count() + 1)` + 삽입" 반복이 매번 O(n) 압축이 되지 않게 — B9f1 리뷰 반영. 매번 남은 용량 전부를 요구하는 `Reserve(Capacity())` 반복은 보장상 O(용량)이다). 색인의 삭제 칸이 1/4을 넘으면 삽입 때 색인만 제자리에서 다시 짓는다. `EraseIf`는 처음 칸 수/8개만 색인 칸을 하나씩 지우고 그 뒤는 항목만 죽은 것으로 표시한 뒤 색인을 한 번 다시 짓는다. 해시가 칸에 고르게 퍼지면(기본 `SeededHash`가 이 전제를 지킨다) 대량 삭제는 기대 O(n)이다. 모두 충돌하는 해시에서는 칸 찾기·색인 재구성·삽입이 사슬 길이만큼 들어 O(n²)을 막지 못한다. 모든 압축은 안정 압축이다.
- 실패할 수 있는 단계는 새 저장소 할당 하나뿐이라 실패한 Try 연산은 내용·순서·용량·포인터·반복자를 모두 보존한다. 제자리 압축은 실패하지 않는다.
- 포인터 무효화는 HashMap보다 넓은 쪽으로 정했다: 압축이 일어날 수 있는 `Erase`·`EraseIf` 뒤에는 모든 포인터를 무효로 본다(HashMap의 Erase는 지운 원소만). 대신 `Reserve(n)` 뒤 `Erase`·`EraseIf`·`Compact`·`Reset` 없이 Count()가 n이 될 때까지의 삽입은 할당·이동하지 않는다(HashMap은 삭제 표시 정리로 보장하지 않는다). `Capacity()`는 그 보장이 아니다(삭제가 섞이면 Count() < Capacity()여도 성장할 수 있다).
- 같음은 `operator==`(순서 포함, 값은 `Equal<V>`)와 `SequenceEquals(other, valueEqual)`이다. 리플렉션의 byte 같음(7.2절)은 B9f2가 codec으로 따로 한다.
- 해시(hash flooding 방어 — 조정자 결정 2026-11-16, B9f1 리뷰 A): 기본 해시 정책은 Core/Hash/TypeHash.h의 `SeededHash<K>`다. seed는 해시 계산 안에 들어간다(SipHash-2-4, 128비트 `HashSeed`). 정책 해시 뒤에 seed를 섞으면 FNV-1a의 64비트 전체 충돌이 그대로 남으므로 그 방식은 쓰지 않는다. 기본 seed는 `ProcessHashSeed()`(프로세스마다 OS 난수 한 번)이고, 시험·결정적 재현은 `SeededHash<K>(HashSeed{...})`를 넘긴다. 순서가 해시와 무관하므로 seed가 달라도 순회·직렬화·같음이 같다(결정성 비용 없음). 대상 키: 파일이 고를 수 있는 키 모두다. String·StringView(byte), Name(Hash<Name>과 같은 필드 — 번호 접미는 파일이 고르고 비교 id도 intern 순서로 어느 정도 고를 수 있다), 정수·enum·Guid도 포함한다(`MixHash`는 공개 전단사라 낮은 bit 충돌 집합을 바로 계산할 수 있다). AssetId·Digest256·SoftObjectRef·ClassRef 키의 `SeededHash` 특수화는 B9f2가 더한다(B9f2에서 구현: `SeededHash<Sha256Digest>`는 Core/Hash/TypeHash.h, `SeededHash<AssetId>`·`SeededHash<SoftObjectRef<T>>`·`SeededHash<ClassRef<Base>>`는 그 타입의 ObjectRuntime 헤더 — SoftObjectRef에는 키 같음 `operator==`(asset과 경로 byte)를 더했다. 대소문자 무시 seed 해시 `SipHash24IgnoringAsciiCase`도 Core/Hash/TypeHash.h에 더했다 — 1단계 Name 키 판정이 쓴다. `OrderedMap`·`OrderedSet::GetAllocator()`를 더했다 — 복원이 String 키·값 struct를 컨테이너 allocator로 만든다). HashMap·HashSet의 기본 정책은 바꾸지 않았다(충돌 공격 미보장 계약 유지). 범위: OrderedMap 단계만 막는다. 파일 키가 먼저 지나는 JsonDocument 멤버 색인(Json.h·Json.cpp, FNV)은 B9i1이 seed 해시로 바꾸고, NamePool bucket(Name.cpp, FNV·64 bucket 고정)은 A1 전 후속 과제다(B9f1 seed 리뷰 반영, 조정자 결정 2026-11-16). 길이가 정해진 키(정수·enum·Guid·Name)는 출력이 같은 word 경로 `SipHash24Words`를 쓴다. 범용 SipHash를 Core에 둔 이유: Crypto 모듈의 키 해시(libsodium SipHash-2-4, Docs/Design/Crypto.ko.md 4절)는 Core에 의존하는 상위 모듈이라 Core 컨테이너가 쓸 수 없다. 출력은 같은 SipHash-2-4다(논문 참조 벡터로 고정).
- HashSet의 집합 연산(`IntersectWith`·`DifferenceWith`·`TryUnion`)은 넣지 않았다(소비자가 생길 때 결과 순서 규칙과 함께). `InsertOutcome`·`FindOrAddResult`는 `Core/Containers/InsertOutcome.h`로, 주소 겹침 판정은 `Core/Containers/ContainerDetail.h`(`detail::AddressRangesOverlap`)로 옮겨 HashMap과 함께 쓴다(동작 불변). 순회 가드(`IterationGuard`·`EnterIteration`)는 클래스마다 friend 접근이 달라 아직 HashMap 것을 복제했다(후속 정리 후보).
- 시험(Core): `OrderedMap_IterationFollowsInsertionOrderNotHashOrder`·`OrderedMap_AssignKeepsPositionAndReinsertAppends`·`OrderedMap_EraseCompactsInPlaceAndKeepsOrder`·`OrderedMap_ReserveKeepsPointersStableUntilCount`·`OrderedMap_AllocationFailureLeavesMapUnchanged`·`OrderedMap_CollisionsAndMaskAliasedHashes`·`OrderedMap_InsertEraseChurnStaysWithoutAllocation`·`OrderedMap_ElementLifetimeAcrossCompactionAndMove`·`OrderedMap_TraversalGuardsStructuralChanges`·`OrderedMap_EqualityIncludesOrder`·`OrderedMap_EraseIfKeepsSurvivorOrder`·`OrderedMap_StringKeysAndHeterogeneousLookup`·`OrderedMap_RejectsArgumentsAliasingStorage`·`OrderedMap_MatchesReferenceModel`(OrderedMapTests.cpp), `OrderedMap_ReserveAfterEraseStaysAmortized`(이동 횟수)·`OrderedMap_BulkEraseIfWithCollidingHashesKeepsLookups`·`OrderedMap_CapacityLimitIsCheckedBeforeAllocation`·`OrderedMap_NameKeysUseComparisonIdentity`·`OrderedMap_OrderAndResultsDoNotDependOnSeed`(OrderedMapKeyAndCostTests.cpp), `SeededHash_SipHashMatchesReferenceVectors`·`SeededHash_EqualKeysAgreeAndSeedEntersTheHash`·`SeededHash_MaskCollisionsUnderOneSeedScatterUnderAnother`(SeededHashTests.cpp), `OrderedSet_AddKeepsInsertionOrder`·`OrderedSet_EraseIfCompactAndClear`·`OrderedSet_AllocationFailureLeavesSetUnchanged`·`OrderedSet_EqualityIncludesOrderAndMove`(OrderedSetTests.cpp), `StlCompatibility_OrderedContainersVisitInInsertionOrder`, 음성 대조 `Native.Fatal.ordered-map-iterator-modified`·`ordered-map-foreach-erase`·`ordered-set-iterator-modified`.

### 7.2 리플렉션 Map·Set(B9f2)

- PROPERTY: `OrderedMap<K,V>`·`OrderedSet<T>`. `HashMap`·`HashSet` PROPERTY는 RMC2305(순서 없는 컨테이너는 저장할 수 없다).
- 키·원소: 정수 8종·Bool·Enum·Guid·AssetId·Digest256·String·Name·SoftObjectRef·ClassRef. 값: 1.3절 Map 값 열(ObjectRef는 7.4절 ObjectRefMap).
- schema: Map은 `value = {Map, 0}`, `key`, `element` = 값, `maxElements`. Set은 `value = {Set, 0}`, `element`. 키 대상(Enum 레코드·ClassRef Base·Soft 기대 타입)은 1.1절 키 대상 칸에 둔다.
- wire Map(16)·Set(15)(1.2절). 순서 = 삽입 순서.
- decode: 1단계가 중복 키를 찾는다(임시 색인은 1단계 예산에 청구). String은 byte, Name은 seed 해시(base의 `SipHash24IgnoringAsciiCase`와 번호 — B9f2 구현, FNV 기반 `TryMakeNameKey` 해시는 섞지 않는다)와 `NameTextEquals`로 비교한다. 중복은 InvalidArgument. 키 위치는 값 대체 정책을 쓰지 않는다(1.7절). 2단계는 파일 순서대로 컨테이너를 만든다.
- 한도: `MaxElements`는 쓰기·encode에서 걸고, decode는 `MaxArrayElements`와 그래프 한도만 쓴다(RF 결정 13과 같다).
- Required: Map 값이 Soft·ClassRef면 값마다 non-null(배열과 같은 뜻). Set 원소가 Soft·ClassRef면 원소마다 non-null. 키에는 Required가 없다.
- GC: 값 컨테이너는 없다.
- 차이 단위(A5): 필드 통째(배열 규칙 — RCM 64행). UE는 Map·Set을 key·원소 단위로 차이 저장한다(18.7절). key·원소 단위 차이는 A5·prefab의 후보로 남긴다(RCM 64행 "안정 키 컨테이너에만 후속 허용" — Set도 포함). 같음은 삽입 순서까지 포함한 byte 비교다(순서는 Sparks 순회로 드러나는 상태다).
- 텍스트: 10.4절(명령행 `k:v` 목록, JSON 객체·배열).

구현(B9f2)에서 정한 점(성질 표 행은 1.3절, 키 대상 칸은 1.1절, 진단 경로는 1.6절):

- 스키마·descriptor: Map은 `FieldSchema{value = {Map, 0}, element = 값 형식, maxElements, key = 키 형식}`, Set은 `{value = {Set, 0}, element = 원소 형식, maxElements}`이고 Map이 아닌 필드의 `key`는 `{Opaque, 0}`이어야 한다(등록 InvalidArgument). maxElements는 배열과 같은 범위(1..`MaxArrayElements`, 기본 `DefaultMaxElements` — MaxElements 지정자는 배열·Map·Set에 쓴다)다. 키 대상 type은 Enum(필수)·ClassRef Base(필수)·Soft 기대 타입(선택)에만 쓴다. descriptor 필드에는 늘 `key` 칸이 있고(Map이 아니면 null) 읽기가 Map 키 종류·Map 값 종류(ObjectReference 거부)·Set 원소 종류·상한을 검사한다(RMC1000). 상속 필드 대조는 키 칸도 비교한다.
- 등록: 값 struct는 Optional 내부와 같이 참조 struct를 거부하고(InvalidArgument), Name 키·Name 원소(Set)·Name 값을 담은 struct는 `ContainsName`이라 관찰할 수 없다(Name 키도 센다 — 지금까지는 대상 종류만 셌다). Map 값의 ObjectReference는 B9f4(ObjectRefMap)까지 등록·`FieldWireType`·MetaCompiler(RMC2305 — "ObjectRefMap에 담아라")·descriptor가 거부했다(B9f4가 ObjectRefMap으로 열었다 — 7.4절, `OrderedMap<K, ObjectRef<T>>`은 계속 RMC2305).
- codec: 사슬에 여섯째 조각 `Object/MapFieldCodec.h`를 두었다(OptionalFieldCodec 뒤, GeneratedFieldCodec 앞 — `EncodeMapField`·`DecodeMapField`, `detail::MapField<T>` 형질은 Object/GeneratedFieldAccess.h). 기본 해시·같음 정책(`SeededHash`·`Equal`)인 컨테이너만 리플렉션한다(다른 정책은 MetaCompiler RMC2305, C++ 형질 `MapField`가 고르지 않는다). 저장은 삽입 순서(OrderedMap 순회)로 쓴다. 키·값·원소는 배열 원소와 같은 규칙으로 다시 검증하고(`WriteValueWire`·`ReadValueWire` — 값 struct는 u64 길이 + Record, `PrefixedRecordWriter`·`ReadPrefixedRecord` + `OpenRecordBytes`), Map 키는 Required를 보지 않는다(`WriteValueWire`의 `key` 인자 — Set 원소는 필드의 Required를 원소마다 본다). 배열 원소의 값 만들기는 `ParsedScalarValue` 하나로 모았다(배열·Map·Set 공용 — 동작 불변).
- 키 자리 정책: 미선언 enum 키·원소는 decode 정책과 무관하게 InvalidArgument, 미등록 클래스 ClassRef 키·원소는 `unknownClass`와 무관하게 NotFound다(`ReadValueWire`·`ResolveClassReference`의 `keyed` 인자). 그래서 2단계의 키는 1단계 키와 같고 2단계에서 중복이 생기지 않는다(B9a 리뷰 지적 — 대체 값으로 서로 다른 두 키가 같아지는 경우를 정책 거부로 없앴다).
- 키 중복: 파일 안 같은 키 둘은 손상이라 InvalidArgument다(1단계만 판정). 같음은 키 종류 규칙이다 — String·Digest·정수·Bool·enum·Guid·AssetId·ClassRef·Soft(asset + 경로 byte)는 값(= wire byte) 같음, Name은 `NameTextEquals`(ASCII 대소문자 무시·번호 접미·None 표기 셋). 판정 색인은 입력 byte를 빌리는 비교 키(`detail::KeyProbe` — String은 `StringView`, Soft는 asset + 경로 view, Name은 표시 문자열 view)의 `OrderedSet`이고 seed 해시(프로세스 seed — Name은 base의 대소문자 무시 SipHash와 번호를 seed 안에서 섞는다, FNV 키를 섞지 않는다)를 쓴다. 메모리는 `ObservationScratch`(1단계 전용 — byte를 작업량으로 한 번 청구하고 단일 할당 한도 `maxValueBytes`가 없다: 색인이 wire보다 클 수 있어 저장할 수 있던 컨테이너가 이 한도에 막히지 않게 한 결정, 스펙에 없던 세부)이고 count만큼 먼저 잡는다. 키마다 해시·비교 몫(키 byte + 1)을 Spend한다. 2단계의 `Insert`·`Add`가 AlreadyPresent면 계약 위반 InvalidArgument다.
- 복원 2단계: 적용·관찰 자리는 컨테이너를 비우고(Clear) count만큼 Reserve한 뒤 파일 순서대로 넣는다(삽입 순서 = 파일 순서). String·Soft 키·값과 값 struct(`S(Allocator&)` 또는 `S()`)는 컨테이너의 allocator(`GetAllocator()` — 적용이면 객체 allocator, 관찰이면 `ObservationScratch`)로 만든다. 값 struct는 키와 기본 값을 먼저 넣고(Reserve로 주소 고정) 그 자리에 해석하므로 Record에 없는 멤버는 원소 기본값이다. 최상위 Map<K, struct>의 값 Record는 `OpenRecordBytes`가 B9e와 같이 1단계에 2단계 몫(Record byte 두 배)을 선청구하고 2단계는 단독 Open이다. 2단계 몫(ReserveApply)은 컨테이너 저장소 `ReservedBytes(count)` + 항목 수 + 1 + 2 × 문자열·경로 byte + weak 연결 수다(아래 리뷰 반영). 2단계가 실패하는 것은 할당뿐이다.
- 한도: 저장의 MaxElements 초과는 그 필드 경로의 `ArrayTooLong` 진단(배열과 같은 진단을 쓴다 — 새 진단 종류를 두지 않았다) 뒤 CapacityExceeded다. 로드는 `MaxArrayElements`·그래프 원소 누계(항목마다 1)·작업량만 건다.
- 경로·FieldValue: Map·Set 필드는 aggregate라 read·write·writeStaged가 없다. 경로 통째 읽기·쓰기는 Unsupported(AggregateValue), index 단계는 TypeMismatch(NotArray), key 없이 그 아래로 들어가는 경로는 TypeMismatch(NotStruct)이고 등록된 write는 Unsupported다. B9f2에서는 생성 코드가 경로 thunk를 싣지 않았고 B9f3이 key 단계 thunk를 더했다(7.3절 "구현(B9f3)에서 정한 점").
- MetaCompiler: 철자 `rocks::OrderedMap<K, V>`·`rocks::OrderedSet<T>`(C# `MapRules.Split` — Clang이 기본 템플릿 인자를 출력해도 기본 정책이면 받는다)를 `FieldModel.Kind = "Map"·"Set"`, `KeyKind`·`KeyReference`·`KeyReferenceId`(Map 키)와 `ElementKind`(값·원소)로 푼다. 위치 규칙은 모두 RMC2305다: 키·원소가 성질 표의 Map 키·Set 원소가 아님(실수·강한·weak 참조·struct), 키·값·원소가 컨테이너·Optional·cv·지원하지 않는 형식, 강한 참조 값, 참조 struct 값(형질 계산 뒤 `CheckMap`), 기본이 아닌 해시·같음 정책, `rocks::HashMap`·`rocks::HashSet` PROPERTY. 강한 참조 키·값·참조 struct 값은 Core `OrderedMap`의 nothrow 이동 static_assert로 Clang이 먼저 실패할 수 있어 Array·Optional과 같은 변환(`ContainerInstantiationSite`가 OrderedMap.h·OrderedSet.h·OrderedEntryTable.h를 Map으로 표시)으로 멤버 위치의 RMC2305(NATIVE는 RMC2205, 둘 다면 RMC2204)가 된다. Array 원소 위치의 Map·Set은 RMC2304, Optional 내부는 RMC2306이다. Required는 대상 종류(값·원소)로 판정하고(RMC2202 문구에 Set·Map을 더했다) MaxElements는 배열·Map·Set에 쓴다. 생성 코드는 스키마에 키 형식을 싣고 키 enum의 생성 헤더를 include하며, 클래스 함수표는 codec·값 native 키·경로 thunk 없음·키 native 키, struct 멤버 함수표는 `detail::StructFieldOps`(경로 thunk 없음 — 값·키 native 키는 멤버 형식으로 채운다)이고 Map 값 struct의 생성 형질을 static_assert로 다시 확인한다(RMC2305). import descriptor의 Enum 키는 `LinkImported`가 import enum으로 잇는다.
- 리뷰 반영(B9f2): 2단계 몫의 컨테이너 메모리는 `OrderedMap`·`OrderedSet::ReservedBytes(count)`(빈 컨테이너의 `Reserve(count)`가 잡는 저장소 byte와 정확히 같다 — 항목의 hash·정렬 padding, 2의 거듭제곱 용량, 색인 칸 포함, Core 시험 `OrderedMap_ReservedBytesMatchesReserveAllocation`)로 청구한다(처음 식 "count × (키 + 값 + 생존 표시 + 색인 몫 16)"은 실제 할당의 1/1.2–1/3.4였다). 1단계 중복 색인과 적용·관찰 컨테이너의 예약 count는 키 값 영역으로 줄인다(`KeyDomainLimit` — bool 2, 8비트 정수 256, 16비트 정수 65,536, Flags가 아닌 enum은 선언 수 — 그보다 많은 항목은 중복으로 거부되므로 넣는 키 수가 이 상한을 넘지 않는다).
- 시험(ObjectSerialization): `MapGraph_RoundTripKeyKindsAndInsertionOrder`·`MapGraph_DuplicateKeysAreRejected`·`MapGraph_KeyPositionRejectsReplacementPolicies`·`MapGraph_MaxElementsLimitsSaveButNotLoad`·`MapGraph_WireErrorsAreRejected`·`MapGraph_DiagnosticPathsUseInsertionIndex`(MapGraphTests.cpp), `MapGraph_TopLevelStructValuesArePrechargedTwice`·`MapGraph_StructValueMissingMembersAreDefaults`·`MapGraph_ObservedStructsSeeMapMembers`(Name 키 Map을 담은 struct의 ContainsName 포함)·`MapGraph_ValueRecordMigrationUsesTheValueBytes`·`MapGraph_KeyDomainLimitsTheDuplicateIndexReservation`·`MapGraph_ApplyAllocationFailureRollsBack`·`MapField_PathAndFieldValueTreatMapsAsAggregates`(MapGraphLoadTests.cpp — 공용 도우미 MapTestSupport.h, 생성 fixture `ReflectionTestFixtures/MapFixture.h`), ObjectRuntime `MapFieldRegistry_ShapeRules`·`MapFieldRegistry_EnumKeyIsADependency`·`MapFieldRegistry_ValueStructMustHoldNoReferences`·`MapKeyHash_ObjectRuntimeKeysAgreeWithEquality`(MapFieldRegistryTests.cpp), Core `OrderedMap_ReservedBytesMatchesReserveAllocation`·`SeededHash_IgnoringAsciiCaseMatchesLoweredCopy`, ToolTests `Meta.MapFieldsReachDescriptorAndGeneratedCode`·`Meta.MapKeyKindsAreRestricted`·`Meta.MapNestingAndOptionalPositions`·`Meta.MapValuesHoldNoStrongReferences`·`Meta.UnorderedContainersAreRejected`·`Meta.MapElementPositionsUseContainerCode`·`Meta.MapInsideOptionalUsesOptionalCode`·`Meta.MapRequiredFollowsTheValueKind`·`Meta.MapPoliciesAndUnorderedSetsAreRejected`·`Meta.MapCvKeysAndValuesAreRejected`·`Meta.MapUnsupportedValueTypesAreRejected`·`Meta.MapFieldsRoundTripThroughImportedDescriptors`, `Meta.ArrayDescriptorIsReadStrictly`의 Map 변이, `Meta.ArrayInstantiationSiteParsesClangAndClangClDiagnostics`의 OrderedMap.h 행.

A5 `Downscale` 플랫폼별 값(AS 451행 계약):

- `PerPlatformFloat { float defaultValue; ROCKS_PROPERTY(EditorOnly) OrderedMap<Name, float> perPlatform; }`꼴 struct로 표현한다. UE FPerPlatformFloat와 같은 모양이다(PerPlatformProperties.h:224-239 — PerPlatform 맵은 editor 전용). 키는 TargetProfile id(AS 301행)이고, Name이라 대소문자 변형에 안전하다.
- Downscale은 텍스처 빌드 입력이라 쿠킹 데이터에 쓰이지 않는다. A5 처리기가 대상 프로파일 값으로 해석해 빌드에 쓴다. 쿠킹 데이터에 접어 넣을 필드가 생기면 B4 `SubstituteStruct`(struct 치환 hook — RF 6.1절, AS 220행)로 접는다. UE의 플랫폼 그룹 조회(PerPlatformProperties.h:82-108)는 TargetProfile 그룹이 생길 때 후속이다. struct 정의는 A5가 둔다.

### 7.3 경로 key 단계(B9f3)

- 1.5절 표현. Map 연산: `m[key]` 읽기·쓰기(삽입 또는 교체 — SL 4.2절), `Erase`, `Clear`, `Count`, `Contains`. 값이 struct면 `m[key].member`와 기본값 삽입·초기화 `InsertDefault`(텍스트 `m[k]={}`).
- Set 연산: `Insert`·`Erase`·`Contains`·`Clear`. 원소는 키라 멤버 경로가 없다. Set 원소는 `s[원소]` key 단계로 가리킨다.
- Name 키 조회는 `NamePool::TryFind`로 토큰을 얻는다. pool에 없는 이름이면 그 키도 없다(NotFound, 할당 없음).
- 쓰기 규칙은 B6과 같다: 할당은 게시 전, 게시는 무할당, 옛 값을 돌려준다(RF 결정 20).

구현(B9f3)에서 정한 점(표현은 1.5절, 진단 경로는 1.6절 — 교차검증 리뷰 반영 포함):

- 표현(MS/TypeSchema.h): `PathSelector`·`PathKey`·`PathStep{fieldId, index, selector}`·`PropertyPath{steps, keys}`는 1.5절 그대로다. `IsCanonicalPathStep(step, keyCount = 0)`은 None이면 index 0, Key면 index < keyCount이고 그 밖의 selector 값은 정규형이 아니다(진단 경로는 keys가 없으므로 keyCount 0). `SamePropertyPath`는 Key 단계를 keys 안 위치가 아니라 키 값으로 비교하고(종류와 wire byte, Name은 `NameTextEquals` — 형식이 맞지 않는 Name wire는 byte 비교) Name 비교 때문에 constexpr가 아니다. 진단 경로(`FieldCodecContext::BuildPath`)는 원소·Map 항목·Set 원소를 selector Index로 쓴다.
- key wire(OR/PathKey.h): 정규형은 그래프 저장의 ValueArray 원소와 같은 byte다(Bool 1 byte 0·1, UInt8·16·32는 U32, UInt64 U64, 부호 있는 정수·enum은 I64, Guid·AssetId·ClassRef 16 byte, String·Name은 u64 길이 + UTF-8, Digest256은 u64 길이 32 + 32 byte, Soft는 Guid + String). Name의 None은 저장 wire처럼 빈 문자열 하나다(`AppendPathKey`가 "None"·"NONE"·빈 base 번호 이름도 빈 문자열로 쓰고 `ReadPathKey`는 빈 문자열이 아닌 None 원문을 거부한다 — 리뷰 반영, Object/NameField.h의 저장 규칙). 비소유 값 `PathKeyValue`(kind별 칸 — Name은 표시 문자열)와 `AppendPathKey(value, Array<uint8>&)`(키 종류가 아니면·UTF-8·Soft 규칙 InvalidArgument, 좁은 정수 범위 밖 Overflow, 실패하면 out 불변)·`ReadPathKey(PathKey)`(정규형이 아니면 InvalidArgument)를 둔다. 문자열 경로 해석의 고정 버퍼용으로 `detail::PathKeyWireBytes`·`WritePathKeyWire`도 있다. 읽은 키 값(`PathReadKeys`의 FieldValue)의 wire는 `AppendValuePathKey(names, scratch, value, out)`가 만든다(Name은 pool 표시 문자열 — 2026-12-11 추가, ReflectionText 대입·JSON export와 Inspector Set·Map 행이 함께 쓴다, 실패하면 out 불변).
- 연산(OR/PropertyPath.h): Map 단일 값 항목은 `PathRead`·`PathWrite`(없으면 끝에 넣고 있으면 자리를 지키며 교체 — SL 4.2절 `m[k] = v`)다. 없던 키를 넣은 `PathWrite`의 previous는 kind = 값 종류, `present = false`이고(enum이면 type에 그 enum ID — Undo는 `PathEraseKey`) 교체면 옛 값이다. Map<K, 값 struct>는 멤버 경로 `m[k].member`와 `PathInsertKey`(InsertDefault — 기본 값을 끝에 넣거나 있으면 자리를 지키며 기본 값으로 바꾼다), Set은 `PathInsertKey`(이미 있으면 무동작)다. `PathInsertKey`는 `Result<bool>`(새로 넣었으면 true)이고 단일 값 Map에는 InvalidArgument(InvalidValue)다(값은 `PathWrite`로 넣는다). 지우기는 `PathEraseKey(…, removed)`, 조회는 `PathContains -> Result<bool>`(읽기 — 할당·고정 없음, ReadOnly를 막지 않는다)다. 원소 수·비우기는 배열과 같은 연산을 쓰도록 `PathArrayLength`·`PathClearArray`를 `PathCount`·`PathClear`(Array·Map·Set)로 이름을 바꿨다(하위호환 없음). Set 원소 key 단계의 값 읽기·쓰기는 TypeMismatch(NotMap)다.
- 없는 키의 `PathEraseKey`는 NotFound(KeyNotFound)다(조정자 결정 — 텍스트 `--erase=`의 오타가 조용히 지나가지 않게). UE는 `FScriptMapHelper::RemovePair`(UnrealType.h:5505)·`Map_Remove`(BlueprintMapLibrary.h:38)가 bool·개수를 돌려주고 없는 키는 오류가 아니다 — `PathInsertKey`의 "이미 있으면 false"와 비대칭인 이유가 이 오타 검출이다. 여러 에셋에 같은 `--erase`를 거는 일괄 편집이 관대함을 원하면 ReflectionText가 `PathContains`로 먼저 본다.
- 실패 사유(`PropertyPathError`)를 더했다: `NotKeyed`(Map·Set이 아닌 필드의 key 단계 — TypeMismatch), `KeyRequired`(key 연산의 끝이 key 단계가 아님 — InvalidArgument), `KeyNotFound`(NotFound), `InvalidKey`(키 종류 TypeMismatch, wire·텍스트 정규형·미선언 enum 키·Soft 규칙·문자열 경로 key byte 합계 InvalidArgument, hook 없이 텍스트로 쓸 수 없는 키 Unsupported, 새로 넣는 ClassRef 키의 미등록 NotFound·Base 위반 InvalidArgument), `NotMap`. 배열 연산의 index 요구는 selector Index, 원소 수·비우기는 selector None이어야 한다(그 밖은 IndexRequired·IndexNotAllowed).
- key 해석(실행기 `PathRunner::ResolveKey` — 단계 해석 안, 오류 순서의 "단계 순서의 해석"): 키 종류(Map은 `FieldSchema::key`, Set은 `element`)와 PathKey 종류 대조 → wire 정규형 → enum 키의 선언 값(등록 enum — 생성 thunk는 정적 `IsDeclared`도 본다) → Name 키의 pool 조회(`NamePool::TryFind` — 없으면 할당 없이 "어느 컨테이너에도 없음", pool 없는 Registry는 None만 있다)다.
- 넣기 준비(`PathCursor::PrepareInsertedKey` — 리뷰 반영): 생성 thunk가 먼저 조회하고 **키가 없을 때만** 고정 아래 부른다. ClassRef 키는 값과 같은 `CheckClassReferenceLease`(등록·스키마 Base 파생 — lease를 쥐고 thunk가 정적 Base를 `CheckKeyClass`로 대조), Name 키는 `ValidateNameFieldText` 뒤 그 표시 문자열을 `TryIntern`한다(같은 원문이면 entry를 다시 쓰고 대소문자 변형은 별도 표시 entry — 새 키의 저장 표시는 넣은 텍스트다, pool 없는 Registry에 None이 아닌 키는 Unsupported). 그래서 있는 키의 교체·이미 있는 Set 원소 넣기는 pool을 늘리지 않고(가득 찬 pool에서도 된다) 등록을 해제한 클래스 키의 값도 바꿀 수 있다(조회·지우기와 같이 등록을 보지 않는다). intern은 대상을 바꾸지 않으므로 뒤 단계가 실패해도 entry가 남는다(4절 2a와 같다). 고정 아래 하므로 intern·lease 할당 콜백의 재진입 쓰기는 Busy다.
- 검증: `ValidateFieldWrite`의 원소 모드가 Map 값도 받고(`target.element` — actual이 Array·Map), `ValidateArrayLength`·`ValidateArrayEdit`가 Map·Set을 받는다(ReadOnly는 바깥 struct에서 전파된다). Map 항목 넣기는 필드 MaxElements를 넘을 수 없다(CapacityExceeded(TooManyElements) — 교체는 길이를 바꾸지 않으므로 허용, Set도 같다).
- 게시(OR/GeneratedKeyedPathAccess.h `PathKeyedContainer`·`BeginKeyInsertion`·`ReserveForInsertion`·`InsertMapValue`·`InsertPathKey`·`ErasePathKey`): 넣기는 길이 검사 → 고정 → 넣기 준비 → 키·값을 컨테이너의 allocator로 만들기(String·Soft 키와 String 값·값 struct — 살아 있는 객체면 객체 allocator) → 새 저장소 준비(Core `OrderedMap::PrepareReserve(Count() + 1)` — 할당만, 컨테이너는 그대로) → owner 재확인 → 무할당·무실패 `CommitReserve`와 `Insert`·`Add`다. 저장소 준비 중 owner가 파괴되면 Destroyed이고 준비한 저장소만 반환한다(컨테이너의 내용·용량·항목 주소 불변 — 배열 경로와 같은 기준, 리뷰 반영. 처음 구현은 살아 있는 컨테이너의 `Reserve`를 게시 전 할당으로 봐서 용량·주소가 바뀌었다). 옛 저장소는 Core가 새 저장소를 게시한 뒤 반환하므로(아래 Core 항목) 그 해제 콜백은 게시된 컨테이너를 본다. Map<K, 값 struct> 초기화는 새 기본 값을 만든 뒤 옛 값을 지역으로 옮기고 이동 대입한다(값 struct는 nothrow 이동 대입 — static_assert). 지우기는 갈래와 removed 유무에 관계없이 Erase 전에 owner를 고정하고 게시 뒤 푼다(리뷰 반영 — 차단 결함): 값을 지역으로 옮긴 뒤 `Erase`하고 키는 Erase가 항목을 논리적으로 지운 뒤(산 표시·개수·색인 칸) 그 안에서 소멸한다(키는 해시 색인에 있어 미리 옮길 수 없다). 그 해제 콜백의 재진입 쓰기는 고정 때문에 Busy이고 재진입 읽기는 지운 뒤의 컨테이너를 본다(처음 구현은 고정 없이 지워 콜백의 재진입 넣기가 압축·성장으로 소멸 중인 키 자리를 옮겨 키 유실·해제 후 쓰기가 났다). 옛 값은 고정을 푼 뒤 소멸한다. removed·previous는 배열과 같은 allocator 규칙이고(Map의 String·Soft 값은 같은 allocator면 버퍼를 옮긴다) Set 원소는 키라 고정 아래 복사한다. 비우기는 고정 아래 컨테이너를 지역으로 옮겨 빈 컨테이너를 게시하고 고정을 푼 뒤 반환한다. 순회(ForEach·EraseIf·FindOrAddWith) 중인 컨테이너의 key 쓰기(교체 포함)·넣기·지우기·비우기는 Core의 Fatal에 닿기 전에 Busy로 거절한다(`IsIterating` — 리뷰 반영, 조회·읽기는 된다).
- Core 반환 순서와 2단계 예약(CORE/Containers/OrderedEntryTable.h·OrderedMap.h·OrderedSet.h — 리뷰 반영): `OrderedEntryTable`은 옛 저장소를 새 저장소와 멤버(항목·색인·용량·개수)를 게시한 **뒤에** 반환한다(성장 `Reallocate`·`Reset`/`Release`·`Compact`·`CommitReserve` — 처음 구현은 멤버를 바꾸기 전에 반환해 해제 콜백이 개수는 옛 값인데 항목은 모두 죽은 불일치 표를 봤다). `DestroyEntries`도 항목마다 논리적으로 지운 뒤 소멸한다. 그래서 컨테이너 계약에 예외를 하나 더했다: 저장소 반환·원소 소멸의 해제 콜백에서 같은 컨테이너를 **읽는** 것은 된다(쓰기는 여전히 계약 밖 — 경로 연산은 고정으로 Busy). 2단계 예약 `PrepareReserve(count) -> Result<Reservation>`(Reserve와 같은 판정 — 새 저장소가 필요하면 할당만, 제자리 압축이면 할당 없음, 순회 중 Busy, 실패하면 컨테이너 불변)·`CommitReserve(Reservation&)`(할당·실패 없음 — 다른 컨테이너의 예약이거나 준비 뒤 구조가 바뀌었거나 순회 중이면 Fatal)·`IsIterating()`을 OrderedMap·OrderedSet에 더했다. `Reservation`은 이동 전용이고 쓰지 않고 소멸하면 잡은 저장소만 반환한다. `Reserve`는 이 둘의 합성이다(동작 불변).
- 할당 없는 조회: String 키는 `StringView`, Name 키는 토큰, Soft 키는 새 `SoftObjectRefView`(OR/SoftObjectRef.h — asset과 경로 view, `SeededHash<SoftObjectRef<T>>`·`Equal<SoftObjectRef<T>>`의 view 오버로드와 `SeededHash<SoftObjectRefView>`)로 찾는다. 복원 1단계 중복 판정의 Soft 키(MapFieldCodec `KeyProbe`)도 같은 view를 쓰도록 `SoftKeyView`·`SoftKeyViewHash`를 지웠다(같은 해시 식 — 동작 불변).
- 생성 코드: MetaCompiler가 Map·Set 클래스 필드 함수표의 path 칸과 struct 멤버 `StructFieldOps`에 경로 thunk(`PathClassField`·`PathStructMember` — 대상 종류는 값·원소 종류)를 낸다(B9f2의 "경로 thunk 없음"을 바꿨다). `PathMember`가 `MapField` 형질로 `PathKeyedContainer`를 부르고, 정적 대조 `PathCursor::CheckTarget(target, wrapper)`는 컨테이너 종류(Array·Optional·Map·Set, 단일 값·struct는 Opaque)를 받도록 바꿨다(B9e의 bool 두 인자 대신 — 스키마 S 필드에 C++ `OrderedMap` 멤버가 오는 혼동도 막는다). Map 키 종류·키 enum ID는 `CheckKey`가 본다. key 단계 thunk는 GeneratedPathAccess.h 끝에서 include하는 새 헤더 OR/GeneratedKeyedPathAccess.h에 두었다(GeneratedPathAccess.h가 1,000행을 넘지 않게 — ObjectRegistry.h·ObjectRegistryContainers.h와 같은 짜임).
- 문자열 경로(`ParsePropertyPath`·`FormatPropertyPath`): Map·Set 필드 뒤 `[`는 key, Array 뒤는 index다. 따옴표·escape는 1.5절이다(사용자 결정 2026-11-16 — UE `ParseQuotedString`의 escape 가운데 다섯, `\'`·8진은 받지 않는다, 처음 구현의 "`\"`만 escape, `\`로 끝나는 따옴표 키는 표기 불가"를 바꿨다). 키 텍스트는 문맥 없이 되는 종류를 이 함수가 해석한다: String·Name 그대로(Name NFC 정규화는 입력 계층 — ReflectionText, None은 `None` — 빈 key `[]`도 None으로 읽는다), bool `true`·`false`·`on`·`off`(ASCII 대소문자 무시, 출력 true·false), 정수는 정규 10진만(`+`·앞자리 0·`-0` 거부 — index·출력과 같은 표기 하나, Core `TryParseInt64`·`TryParseUInt64`, 범위 밖 InvalidKey), enum은 열거자 도구 이름(`FindEnumerator` — 대소문자 무시·toolPrefix, 출력은 실효 도구 이름, 이름 있는 열거자가 아닌 값은 Format이 Unsupported), Flags enum은 10.4절 표기(입력 `A+B`·`A|B`, 0은 빈 값, 출력은 선언 순 `+` — 조정자 결정, 이름 있는 열거자 조합으로 나타낼 수 없는 비트는 Format이 Unsupported), Guid·AssetId는 `AssetId::TryParse`(36자 소문자 하나뿐 — RM 69행, 10.4절 표 — 대문자·32자 거부, 리뷰 반영), Digest256은 64자 소문자(`Sha256Digest::ParseHex` 전에 대문자를 거부한다)다. Soft·ClassRef 키는 resolver·TypeRegistry가 필요하므로 선택 인자 hook `PathKeyTextHook`(`ParseKeyText(keyType, text) -> Result<PathKeyValue>`·`FormatKeyText(keyType, value, String&)` — 리뷰 반영)이 해석·형식화한다. ReflectionText(B9i3)가 경로 문법을 다시 구현하지 않고 이 hook만 준다. hook이 없으면 Unsupported(InvalidKey), hook이 다른 키 종류를 돌려주면 TypeMismatch(InvalidKey), hook의 오류는 그 코드(InvalidKey)다. hook 키는 형식화에서 그 텍스트마다 할당이 더 있다(hook이 없으면 지금처럼 한 번).
- `PropertyPathBuffer`(리뷰 반영): key 칸(`keys`·key byte)을 private으로 감싸 `KeyCount()`·`Key(i)`로만 읽게 했다 — key는 `ParsePropertyPath`만 채우므로 바깥 wire가 들어올 수 없고 복사는 사본 버퍼로 옮긴다(공개 칸이던 처음 구현은 바깥 wire를 넣은 버퍼를 복사하면 범위 밖을 가리켰다). key byte 상한 `MaxPropertyPathKeyBytes` = 2 × (`MaxNameFieldBytes` 3,080 + 여백 `PathKeyTextPrefixBytes` 24) = 6,208은 한 경로의 key 합계다: 최대 길이 Name 키 둘(Map 값 struct 안의 Name 키 Map — A5 PerPlatform 모양을 담은 Map)이 들어간다(처음 구현의 4,096은 근거 없는 수였다). 키 텍스트는 그 key 자리 뒤 여백 너머에 풀고 그 자리에서 wire로 바꾸므로 별도 텍스트 버퍼가 없다(처음 구현의 4 KB 지역 버퍼를 없앴다). 크기: `PropertyPathBuffer` 약 7 KB, `ParsePropertyPath`는 실패 원자성 때문에 같은 크기의 지역 버퍼를 하나 더 쓰고, `PathCursor`(경로 연산마다 스택에 하나)는 단계 프레임 17개(키 값 포함) 약 3.4 KB다 — 작은 스택 worker에서 경로 연산·해석을 하면 그 몫을 잡는다(공개 주석에 적었다).
- B9f4 주의: ObjectRefMap의 key 경로 연산은 `PathKeyedContainer`에 Registry 컨테이너 갈래(배열의 ObjectRefArray 갈래처럼 고정 없이 Registry API)를 더한다. key 해석·검증 지점·넣기 준비·문자열 경로·hook은 그대로 쓴다.
- 시험(ObjectSerialization): `MapPath_KeyReadWriteAndEraseKeepOrder`·`MapPath_StructValuesInsertDefaultAndMemberPaths`·`MapPath_SetInsertEraseAndContains`·`MapPath_NameKeysLookupWithoutInterning`(pool 통계 불변)·`MapPath_ClassRefAndSoftKeys`·`MapPath_KeyAndShapeErrors`(ReadOnly 전파 포함 — fixture `MapLockedHolder`)·`MapPath_AllocationFailureLeavesContainerUnchanged`(MapPathTests.cpp), `MapPath_FlagsKeysUseCombinedNames`·`MapPath_RemovedAndPreviousCoverValueKinds`(String·Soft removed 이동·복사, previous enum type, ClassRef 값, Set MaxElements)·`MapPath_OptionalStructHoldsMaps`·`MapPath_ExistingKeysSkipInsertionPreparation`(가득 찬 pool, 등록 해제한 클래스 키)·`MapPath_IterationMakesKeyEditsBusy`·`MapPath_NameLookupAllocatesNothing`(세는 allocator 셋)·`MapPath_FullContainerAllocationFailureLeavesContainerUnchanged`(가득 찬 Map·Set·값 struct Map·Soft 키의 모든 할당 실패 지점 — 원소 수·용량·첫 항목 주소 불변)·`PropertyPath_MultipleKeysShareTheKeyByteLimit`·`PropertyPath_KeyTextHookParsesAndFormatsContextKeys`(MapPathEdgeTests.cpp — fixture `MapAccess`·`MapKeyLeaf`·`MapPathHolder`), `MapPathReentry_EraseKeyReleaseSeesErasedMapAndWritesAreBusy`·`MapPathReentry_GrowthReleaseSeesPublishedMap`·`MapPathReentry_InsertAllocationWritesAreBusy`·`MapPathReentry_OwnerDestroyedDuringReserveLeavesContainerUntouched`·`MapPathReentry_ClearReleaseSeesEmptyMap`(MapPathReentryTests.cpp — 명시 hook allocator, 고정·owner 재확인을 지우면 실패한다), `PathKey_WireMatchesElementBytesAndRejectsNonCanonical`·`PropertyPath_KeyTextQuotingAndRoundTrip`·`PropertyPath_SamePropertyPathComparesKeys`(MapPathKeyTests.cpp), `MapField_PathAndFieldValueTreatMapsAsAggregates`(경로 thunk가 생겼다), Core `OrderedMap_ReleaseCallbacksSeeThePublishedTable`·`OrderedMap_PrepareReserveSplitsAllocationFromCommit`(OrderedMapReserveTests.cpp), ToolTests `Meta.MapFieldsReachDescriptorAndGeneratedCode`(Map·Set 클래스 필드·Set·Map struct 멤버 경로 thunk의 대상 종류).

### 7.4 ObjectRefMap(B9f4)

사용자 결정 U3으로 B9에 포함한다.

- OrderedMap의 `Erase`·`EraseIf`는 제자리 압축으로 모든 항목 포인터를 무효화할 수 있다(7.1절). ObjectRefMap의 staged 맵·관찰자 기록·장벽 처리는 항목 포인터를 Erase 너머로 들고 있으면 안 된다(키나 순번으로 다시 찾는다).

- `ObjectRefMap<K, T>`: ObjectRefArray(OR/ObjectRefArray.h:14-61)처럼 저장소를 ObjectRegistry만 바꾼다. 키 종류는 7.2절과 같다. 값은 `ObjectRef<T>` 의미(null 허용 — null 값은 간선이 아니다).
- 변경 API(ObjectRegistry): `SetMapReference(owner, map, key, target)`(삽입 또는 교체), `EraseMapReference(owner, map, key)`, `ClearMapReferences(owner, map)`. non-null 대상은 삽입 장벽·shade(Marking 중), 대상 타입·생존·같은 Registry 검증, 관찰자 계수(편집은 Registry API, Commit·Discard는 trace — RuntimeTypeOps.h:391-397와 같은 규칙). 실패 시 내용 불변.
- staged API(그래프 로드): `ConstructionContext::AssignMapReferences(handle, ObjectRefMap<K,T>&, Span<const K>, Span<const ObjectHandle>)`. 소유자 검사·대상 규칙은 `AssignReferences`(RF 5.3절)와 같다.
- 생성 Trace가 값을 방문한다. Commit의 staged 간선 검증도 Trace로 값을 방문한다.
- Required: 값마다 non-null.
- 위치: 클래스 필드·인라인 struct 멤버(ObjectRefArray와 같다 — RF 4.3절). StructRefArray 원소 struct에는 둘 수 없다(RF 결정 15와 같은 이유).
- 경로 연산: `m[key]` 읽기·쓰기·`Erase`·`Clear`(7.3절, B6 쓰기 규칙). 대입 묶음 게시는 10.2절의 관찰자 예약을 거친다.
- AS 6.1절 관찰 대상 목록(AS 233행)에 ObjectRefMap 값을 더한다(21절).

구현(B9f4)에서 정한 점(UE 대조는 18.6절 끝 항목):

- 컨테이너(OR/ObjectRefMap.h): `ObjectRefMap<K, T = Object>`의 저장소는 `detail::ObjectRefMapStorage<K>` — Core `OrderedMap<K, ObjectHandle>`(기본 `SeededHash`·`Equal`)과 Registry 구조 변경 계수(`revision` — 넣기·지우기·비우기·통째 지정마다 증가, 값 교체는 항목 자리를 바꾸지 않으므로 세지 않는다)다. 읽기는 `Count`·`IsEmpty`·`Find`·`Contains`(조회 형식은 K, String 키의 `StringView`, Soft 키의 `SoftObjectRefView` — 할당 없음)·`View()`(삽입 순서 `OrderedMap` const 참조 — ForEach·반복자)·`GetAllocator`·`Trace`다. `Trace`는 const 반복자로 돌아 순회 표시를 세우지 않는다(worker trace에서도 컨테이너 상태를 쓰지 않는다). 복사·이동은 ObjectRefArray처럼 금지다. 값 null은 `ObjectHandle{}`로 정규화한다.
- Registry API(OR/ObjectRegistry.h·ObjectRegistryContainers.h, 본문 Private/ObjectRegistryMapEdges.cpp): 키 형식이 열린 집합이라 ObjectRefArray의 타입 없는 저장소(`ObjectRefArrayStorage`)처럼 표현할 수 없으므로, 비템플릿 본문(`SetMapEdge`·`EraseMapEdge`·`ClearMapEdges`·`AssignMapEdges`)이 잠금·검증·관찰자·삽입 장벽을 쥐고 키 형식별 조회·준비·게시는 가상 함수 편집 지점 `detail::ObjectRefMapEdit`(구현 `ObjectRefMapEditor<K, Q>`)에 맡긴다. 편집 객체는 Registry 템플릿 함수의 지역이라 호출이 돌아온 뒤(잠금 밖) 소멸한다.
- 넣기·교체(`SetMapReference`): 첫 잠금에서 owner(Alive·Borrow·저장소 안 위치·encode 고정 — ObjectRefArray와 같은 `CheckContainerOwnerLocked`)·순회 중 Busy·대상(타입·생존·같은 Registry)·키 조회·관찰자 계획을 본다. 있는 키는 같은 잠금 안에서 shade·교체·기록한다(할당 없음 — 관찰자 공간이 모자라면 ObjectRefArray처럼 잠금 밖 예약 뒤 한 번 더). 없는 키는 잠금 밖에서 관찰자 예약, 키 사본(컨테이너 allocator), `PrepareReserve(Count() + 1)`(할당만 — 컨테이너 불변)을 하고 다시 잠가 처음과 같은 검증과 구조 변경 계수를 대조한 뒤(바뀌었으면 Busy — 콜백의 넣기·지우기·비우기, 값 교체는 통과) 같은 잠금 안에서 shade·`CommitReserve`·무할당 `Insert`·기록을 한다. 그 사이 owner가 파괴 요청되면 StaleHandle(Registry API의 owner 규칙 — B9f3 경로 thunk의 Destroyed와 다르다)이고 준비한 것만 반환되어 컨테이너의 내용·용량·저장소 주소가 그대로다. 잘못된 호출(대상·owner·위치 오류)은 할당하지 않는다.
- 반환 시점(B9f3 리뷰의 해제 콜백 결함을 되풀이하지 않게): Registry는 잠금 안에서 사용자 allocator를 부르지 않으므로 Core에 두 가지를 더했다. `OrderedMap::CommitReserve`는 옛 저장소를 반환하지 않고 예약(`Reservation`)에 넘긴다(예약이 소멸할 때 반환 — "새 저장소를 게시한 뒤 반환"은 그대로이고 반환을 호출자가 고른 시점으로 미룰 수 있다, `Reserve`와 B9f3 경로 넣기는 동작 불변). `OrderedMap::EraseAndTake(key, taker)`는 항목을 논리적으로 지운 뒤 키·값을 소멸 전에 taker로 넘긴다. 편집 객체가 옛 저장소·지운 키·떼어 낸 옛 항목(비우기·통째 지정)·쓰지 않은 키 사본을 쥐었다가 호출이 돌아온 뒤 반환하므로 그 해제 콜백은 게시·기록을 마친 컨테이너를 보고 재진입한 편집도 그 상태에서 다시 판단된다. B9f3 경로처럼 지우기 동안 고정해 Busy를 만들 필요가 없다 — 그 고정의 목적(소멸 중인 키 자리를 콜백이 옮기지 못하게)을 소멸 전에 키를 꺼내는 것으로 지킨다.
- 지우기·비우기: owner는 Alive 또는 DestroyRequested(ObjectRefArray와 같다 — DestroyRequested owner의 변화는 기록하지 않는다). 지우기는 한 잠금 안(관찰자 예약 재시도는 계수가 바뀌었으면 Busy), 없는 키는 NotFound다. 비우기는 관찰자 Registry면 `ClearReferences`와 같이 처리 표시 아래 잠금 밖에서 떼어 낼 값의 쌍을 합쳐 예약한 뒤 한 잠금 안에서 떼어 내고 기록한다(아니면 바로 떼어 낸다 — 할당 없음).
- 항목 포인터는 잠금 하나 안에서만 쓰고 다시 잠그면 키로 다시 찾는다(위 첫 항목). 순회(`View().ForEach` — Core `IsIterating`) 중인 컨테이너의 편집은 Core의 Fatal에 닿기 전에 Busy다.
- staged(`ConstructionContext::AssignMapReferences(owner, map, keys, targets)` — keys 형식은 map에서 정해진다): keys·targets 길이가 다르거나 같은 키가 둘이면 InvalidArgument(새 컨테이너를 만들며 발견 — 컨테이너 불변), 그 밖의 규칙은 `AssignReferences`와 같다. 첫 잠금에서 owner(이 트랜잭션의 Reserved)·대상 검증 → 처리 표시 아래 잠금 밖에서 새 컨테이너(Reserve + 키 사본 — 순서는 keys 순서, 그동안의 Registry 재진입은 Busy) → 다시 잠가 재검증·생존 대상만 shade·게시(Reserved 대상은 Commit이 shade, 옛 항목은 호출이 돌아온 뒤 반환).
- GC·Commit·관찰자: 생성 Trace는 모든 Map 필드·멤버에 `detail::TraceMapField`(OrderedMap은 무동작, ObjectRefMap은 값 방문 — `TraceArrayField`와 같이 실제 C++ 타입이 오버로드를 고른다)를 부른다. 그래서 Collect·증분 Marking·Commit의 staged 간선 검증(`ValidateStagedEdge`)·Discard·관찰자 Commit 계수가 따로 코드 없이 값을 방문한다. 관찰자 계수는 RuntimeTypeOps.h의 규칙 그대로다: 편집은 Registry API(새 키 null → 대상, 교체 옛 → 새 — 옛 대상 키 먼저, 지우기 옛 → null, 비우기 쌍별 합), Commit·Discard는 Trace.
- 리플렉션: 스키마는 `{value = {Map, 0}, element = {ObjectReference, T의 ID — Object면 0}, key, maxElements}`이고 FieldKind::ObjectReference다. 등록·`FieldWireType`·descriptor 읽기·MetaCompiler가 Map 값 ObjectReference를 받는다(`OrderedMap<K, ObjectRef<T>>`은 여전히 RMC2305 — "ObjectRefMap에 담아라"). MetaCompiler 철자는 `rocks::ObjectRefMap<K, T>`(Clang이 기본 인자를 생략해 `ObjectRefMap<K>`로 내면 T는 rocks::Object, T는 ObjectRefArray<T>처럼 클래스여야 한다 — RMC2003)이고 키는 Map 키 위치 규칙(RMC2305) 그대로다. struct 멤버 ObjectRefMap은 그 struct를 참조 struct이자 Registry 컨테이너 담김(`ContainsReferenceArray` — 런타임 `containsReferenceArray`, MetaCompiler `IsRegistryContainer`)으로 만들어 StructRefArray 원소가 될 수 없다(RMC2304·등록 InvalidArgument — RF 결정 15). ObjectRefMap은 이동할 수 없어 Array 원소·Optional 내부·Map 값 위치는 컨테이너의 nothrow 이동 static_assert로 Clang이 먼저 실패하고, 그 실패를 위치 코드(RMC2304·RMC2306·RMC2305)로 바꾼다(ClangAstParser 강한 참조 템플릿에 ObjectRefMap을 더했다 — NATIVE 멤버는 RMC2205, NativeMemberTraits의 `NativeStrongReference`·`RegistryContainer`도 같다). Required는 값마다 non-null이다(성질 표 대상 종류 ObjectReference — 키에는 Required가 없다). policy `reflection-container-instantiation`에 ObjectRefMap을 더했다.
- codec(OR/MapFieldCodec.h — `MapField<ObjectRefMap<K, T>>`의 `Registry` 형질): Map wire(16)의 값 wire는 문맥 참조 wire(graph v2 U32 local ID, 0 = null)다. encode는 `View()` 삽입 순서로 키(Map 키 규칙)와 값(`WriteValueWire` — 대상 형식 {element.type, NativeTypeKey<T>()}과 Required)을 쓴다. decode 1단계는 키 규칙(7.2절 — 중복 거부 포함)과 값 `ReadValueWire`(대상 형식), 2단계는 키(Scratch로 만든 사본)·대상 handle을 Scratch 배열에 모아 `AssignMapReferences`를 한 번 부른다(ObjectRefArray의 `AssignReferences`와 같은 규칙 — 관찰 자리는 없다, 참조 struct는 관찰하지 않는다). 2단계 몫 = `OrderedMap::ReservedBytes(count)` + 항목마다 `sizeof(K) + sizeof(ObjectHandle)`(Scratch 사본) + 항목 수 + 1 + 2 × 문자열·경로 byte + 참조 수다.
- 경로(OR/GeneratedKeyedPathAccess.h `PathObjectRefMap` — `PathKeyedContainer`의 Registry 갈래): ObjectRefArray 갈래처럼 고정 없이 Registry API로 바꾼다. 없는 키 쓰기는 길이 검사(MaxElements — CapacityExceeded(TooManyElements)) → 넣기 준비(ClassRef 키 lease·Name 키 intern — 대상을 바꾸지 않으므로 고정 없이 한다) → 정적 키 검사 → `SetMapReference`이고 previous는 present = false, 교체면 previous는 Registry가 게시 잠금 안에서 실제로 덮어쓴 옛 handle이다(아래 리뷰 반영). 지우기의 removed는 지운 handle, `PathInsertKey`는 단일 값 Map과 같이 InvalidArgument(InvalidValue)다. 값 struct가 없으므로 중간 단계는 TypeMismatch(NotStruct)다.
- 리뷰 반영(B9f4): `SetMapReference`의 선택 인자 `MapReferenceWrite`(OR/ObjectRefMap.h)가 새 키의 항목 수 상한 `maxCount`(첫 판정과 잠금 밖 준비 뒤 게시 직전 재검증 모두 — 넘으면 CapacityExceeded, 있는 키의 교체는 걸지 않는다)를 받고, 성공하면 게시 잠금 안에서 실제로 덮어쓴 옛 값 `previous`와 키가 있었는지 `replaced`를 돌려준다. `EraseMapReference`의 선택 인자 `removed`도 실제로 지운 값이다. 경로 쓰기는 MaxElements를 `maxCount`로 넘기고(넣기 준비의 intern 콜백이 그 사이 키를 넣어도 상한을 넘지 않는다 — 상한 실패는 TooManyElements) previous·removed를 이 출력으로 채운다(처음 구현은 Registry 호출 전에 읽어 관찰자 예약·넣기 준비 콜백이 값을 바꾸면 실제로 덮어쓴 값과 달랐다). `EraseAndTake`의 공개 주석에 taker가 옮기지 않은 키·값은 Map 안에서 바로 소멸한다는 계약을 적었다. 시험 `ObjectRefMap_WriteReportsTheValueActuallyReplaced`·`ObjectRefMap_WriteLimitRejectsNewKeysAtTheLimit`(ObjectRefMapReentryTests.cpp).
- 10.2절 대입 묶음 게시의 관찰자 예약은 B9i2 몫이다(이번 단계는 단일 편집·비우기·staged 지정까지).
- 시험(Core): `OrderedMap_EraseAndTakeHandsOverTheErasedEntry`(OrderedMapReserveTests.cpp — `OrderedMap_ReleaseCallbacksSeeThePublishedTable`은 CommitReserve가 반환을 예약 소멸로 미루는 것으로 고쳤다). ObjectRuntime: `ObjectRefMap_SetEraseClearKeepInsertionOrder`·`ObjectRefMap_EditsValidateOwnerAndTargetLikeArrays`·`ObjectRefMap_EditsShadeDuringMarkingAndRejectCutoff`(증분 GC 단계별 — 검게 스캔된 owner의 새 키·성장·교체 shade, 지운 값의 다음 수집 회수, cutoff 뒤 StaleHandle)·`ObjectRefMap_IterationMakesEditsBusy`·`ConstructionContext_AssignMapReferencesStagedRules`(Commit 검증 포함)·`ConstructionContext_AssignMapReferencesShadesAliveTargetsDuringMarking`(ObjectRefMapTests.cpp), `ObjectRefMap_InsertionReentryRejudgesAfterRelock`(콜백의 넣기·지우기 Busy, 값 교체 통과, owner 파괴 요청 StaleHandle·주소 불변, 같은 String 키)·`ObjectRefMap_ReleaseCallbacksSeeThePublishedMap`(지운 키·성장 옛 저장소·비우기 옛 저장소의 해제 콜백)·`ObjectRefMap_EveryAllocationFailureLeavesMapUnchanged`(넣기·staged 지정의 모든 할당 실패 지점)·`ConstructionContext_AssignMapReferencesReentryIsBusy`·`ReferenceObserver_ObjectRefMapEditsFollowArrayRules`(편집·비우기·예약 실패·Commit·Discard 계수 — ObjectRefMapReentryTests.cpp, 공용 fixture ObjectRefMapTestSupport.h), `MapFieldRegistry_ObjectRefMapMemberMakesARegistryContainerStruct`(MapFieldRegistryTests.cpp — `MapFieldRegistry_ShapeRules`는 Map 값 ObjectReference를 FieldKind::ObjectReference일 때 받도록 고쳤다). ObjectSerialization: `ObjectRefMapGraph_ModuleRegistrationDescribesObjectRefMapFields`·`ObjectRefMapGraph_RoundTripKeysValuesOrderAndTrace`·`ObjectRefMapGraph_RequiredNullValueAndMaxElements`·`ObjectRefMapGraph_DuplicateKeysAndBadTargetsAreRejected`(ObjectRefMapGraphTests.cpp), `ObjectRefMapPath_KeyReadWriteEraseAndOrder`·`ObjectRefMapPath_IterationAndEncodePinMakeWritesBusy`(ObjectRefMapPathTests.cpp — 생성 fixture `ReflectionTestFixtures/ObjectRefMapFixture.h`). ToolTests: `Meta.ObjectRefMapFieldsReachDescriptorAndGeneratedCode`·`Meta.ObjectRefMapKeyKindsAreRestricted`·`Meta.ObjectRefMapContainerKeysAreRejected`·`Meta.ObjectRefMapTargetMustBeAClass`·`Meta.ObjectRefMapElementPositionsUseContainerCode`·`Meta.ObjectRefMapInsideOptionalUsesOptionalCode`·`Meta.ObjectRefMapInsideMapIsRejected`·`Meta.ObjectRefMapCannotLiveInStructRefArrayElements`·`Meta.NativeObjectRefMapIsRejected`, `Policy.RuntimeRejectsReflectionContainerInstantiation`의 ObjectRefMap 행.

## 8. 정적 배열(B9g)

- PROPERTY `T name[N]`. N은 1..`MaxStaticArrayElements`(65,535 — UE 생성 코드의 uint16 ArrayDim과 같은 상한, UObjectGlobals.h:3753). 다차원은 RMC2307.
- 원소: 1.3절 StaticArray 열. 원소가 소유 객체 저장소 안에 있으므로 `ObjectRef<T> refs[4]`와 참조 struct 원소도 Registry 컨테이너 없이 된다(SetReference의 주소 범위 검사를 통과한다 — RF 4.3절과 같은 이유). bool 원소도 허용한다.
- schema: `value = {StaticArray, 0}`, `element`, `maxElements = N`. ObjectRef 원소면 `FieldKind::ObjectReference`.
- wire: 단일 값 원소는 ValueArray, struct 원소는 RecordList, ObjectRef 원소는 ValueArray of U32. encode는 늘 N개를 쓴다.
- decode: count가 N이 아니면 InvalidArgument. N을 바꾸면 Version을 올리고 migrate한다(차원은 배치다. 조용한 잘림을 만들지 않는다).
- 경로: `[i]`(0..N-1) 읽기·쓰기·멤버. 삽입·삭제·비우기는 Unsupported. `MaxElements` 지정자는 RMC2202.
- GC: ObjectRef 원소마다 방문, 참조 struct 원소는 그 Trace.
- C 배열 ROCKS_NATIVE 멤버의 원소 struct(리뷰 반영): 생성 코드의 2차 확인(`!GeneratedType<S>::ContainsStrongReference`·WorldOnly 형질)은 직접 타입이 리플렉션 struct일 때만 냈으므로 `RefStruct cache[2]`를 놓쳤다(1차 AST 검사 RMC2205만 막았다). `StaticArrayProbe`가 C 배열 NATIVE 멤버의 모든 차원을 벗긴 원소 정규 철자(`NativeMemberModel.ElementSpelling`)를 얻고 그 원소 struct로 같은 static_assert를 낸다(시험 `Meta.NativeStaticArrayElementStructTraitIsChecked`). requires 탐지 형질은 쓰지 않는다. 2026-11-20(CLG1)부터 원소·크기는 정규 형식 탐침 실행이 같은 Clang 형판(`RocksStaticShape`·`RocksStaticBase`)으로 얻는다(`StaticArrayProbe`는 합쳐 없앴다 — [Clang 버전 지원](ClangVersionSupport.ko.md) 4.7절).
- NATIVE 형질: `NativeStrongReference<T[N]>`·`RegistryContainer<T[N]>` 특수화를 더하고(OR/NativeMemberTraits.h:16-70), MetaCompiler `StrongReferencePath`가 C 배열을 따라간다. 그래야 생성 static_assert가 배열 멤버에서도 강한 참조를 잡는다.
- Required: 참조·Soft·ClassRef 원소면 원소마다 non-null.
- 차이 단위(A5): 통째(배열 규칙). UE는 index마다 태그다(18.8절). 원소별 차이는 A5·prefab 후보다.
- 텍스트: 정확히 N개의 쉼표 목록, JSON 배열 길이 N.
- **배열 원소 확장**: Name(B9c2)·WeakObjectRef(B9d1)·ClassRef(B9d2)·Int8·Int16(B9a2)·InstancedStruct(B9j)·Text(B9l)는 각 종류 단계가 Array·StaticArray 원소와 Map 값까지 함께 넣는다(B9f·B9g보다 앞 단계면 B9f2·B9g가 그 종류의 Map 값·StaticArray 원소를 넣고, 뒤 단계면 그 종류 단계가 넣는다). B9g는 정적 배열과 "성질 표 = 실제 지원" 대조 시험을 맡고, 이 대조 시험은 뒤 종류 단계마다 행을 늘린다. RF 1036행의 "WeakObjectRef·클래스 참조·FName·FText 원소"가 이것으로 닫힌다.

구현(B9g)에서 정한 점:

- 값 종류 `StaticArray` = 27(`ValueKindCount` 28), 성질 표 행은 "Array 계열·Map·Set·StaticArray·Optional" 칸(단일·멤버·컨테이너만 ○, 늘 aggregate)이다. 상한은 `MaxStaticArrayElements` = `NumericLimits<uint16>::Max()`(MetaSchema)다. index 단계(`[i]`)를 받는 종류 판정 `ValueKindTakesIndex`(Array·StaticArray)를 MetaSchema에 두고 경로 실행기·문자열 경로·쓰기 검증(`ValidateFieldWrite`의 원소 모드)이 쓴다.
- C++: 부분 특수화 `StaticArrayField<E[N]>`(Object/GeneratedFieldAccess.h — `FieldValueKind`가 StaticArray), codec 사슬 일곱째 조각 Object/StaticArrayFieldCodec.h(`EncodeStaticArrayField`·`DecodeStaticArrayField`). 원소 쓰기는 배열과 같은 `EncodeArrayElements`(ArrayFieldCodec.h — Array·StaticArray 공용으로 나눴다)다. `MatchesSchema`는 `maxElements == N`까지 본다(어긋나면 TypeMismatch).
- decode: reader를 `MaxArrayElements`로 열고 count ≠ N이면 원소를 읽기 전에 InvalidArgument다(0도 같다). 2단계는 원소 자리에 제자리로 쓴다: 단일 값은 대입, String·Soft는 원소의 allocator로 `TryAssign`(실패는 할당뿐 — 그래프 rollback), ObjectRef 원소는 `SetStructMemberReference`(소유 객체 저장소 안 주소의 `SetReference` — StructRefArray 원소 안이면 `SetElementReference`), struct 원소는 `DecodeStructValue`다. 2단계 몫 선청구는 실제 2단계 일만 센다: 단일 값 원소는 원소 자리 쓰기 N + 문자열·경로 byte 2배 + 참조 연결 수(단일 값 필드와 같은 규칙)이고, 원소 메모리는 소유 저장소 안이라 배열의 N × sizeof(원소)를 청구하지 않는다. struct 원소는 멤버 codec이 원소마다 청구한다(struct 필드와 같다). 시험 `StaticArrayGraph_ApplyChargeIgnoresElementSize`가 고정한다. 관찰 struct의 Name·weak 원소 제한도 배열과 같다.
- 원소 struct 제한(스펙에 없던 결정): 정적 배열의 원소 struct는 Registry 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap — 중첩 포함)를 담지 않는다. 참조 struct 원소(단일 ObjectRef 멤버)는 받는다. 원소 안 Registry 컨테이너는 주소상 소유 저장소 안이지만 경로·복원·관찰 시험 범위를 넓히는 일이라 필요가 생길 때 연다. MetaCompiler RMC2307(`CheckStaticArray` — 원소 struct 형질 계산 뒤), import descriptor 검사, TypeRegistry `ResolveValueTypes`(InvalidArgument), 생성 static_assert(`!GeneratedType<S>::ContainsReferenceArray`)가 같이 본다.
- GC: 생성 Trace는 정적 배열 필드·멤버에 `detail::TraceArrayField(member, visitor)`를 내고 C 배열 오버로드(ArrayFieldCodec.h)가 ObjectRef 원소를 `Visit`, struct 원소는 원소마다 생성 Trace를 부른다(실제 C++ 타입이 오버로드를 고른다 — 배열과 같은 규칙). struct 형질: ObjectRef 원소·참조 struct 원소 정적 배열은 `ContainsStrongReference`이고 `ContainsReferenceArray`가 아니다.
- 경로: `[i]` 읽기·쓰기(ObjectRef 원소는 live `SetReference` — 옛 값 반환)·struct 원소 멤버(`a[i].m`, 원소 안 정적 배열 `a[i].b[j]`)·원소 수(`PathCount` = N). 삽입·삭제·비우기는 값·쓰기 검증보다 먼저 Unsupported이고 사유는 새 `PropertyPathError::FixedLength`다(생성 thunk `PathStaticArray`도 같은 사유로 방어한다). String 원소 쓰기는 B6 규칙(새 값 할당은 고정 아래 게시 전, 게시는 Swap — 무할당, 옛 값은 고정 해제 뒤 반환)을 그대로 쓴다.
- NATIVE 형질: `NativeStrongReference<T[N]>`·`NativeStrongReference<T[]>`·`RegistryContainer<T[N]>`(원소로 판정 — 배열을 가리키는 포인터 `ObjectRef<T>(*)[4]`와 다차원도 원소까지 내려간다). MetaCompiler `StrongReferencePath`는 이미 C 배열 철자를 따라가고 있었다(ClangAstParser.Traits.cs — 바꾸지 않았다).
- MetaCompiler 원소 철자(스펙에 없던 결정): Clang JSON은 배열 형식을 쓰인 그대로 낸다(배열은 sugar가 아니라 desugaredQualType이 없고 원소가 `int16`·`ObjectRef<Owner>`처럼 별칭·한정 없는 이름이다). 그래서 Binds 해석·NATIVE 탐침과 같은 방식으로 두 번째 Clang 실행(`StaticArrayProbe.cs` — 필드마다 `decltype(::Owner::field)`의 원소·N을 템플릿 인자로 받는 탐침 변수, ROCKS_GENERATED_BODY friend인 GeneratedType 특수화 안)으로 정규 철자 `원소[N]`(`FieldModel.CanonicalSpelling`)을 얻는다. C 배열 PROPERTY가 없는 모듈은 실행하지 않는다. → 2026-11-20(CLG1): 이 탐침은 정규 형식 탐침에 합쳤다([Clang 버전 지원](ClangVersionSupport.ko.md) 4.7절).
- MetaCompiler: `StaticArrayRules`(SchemaModel.cs — Clang 정규 철자 `T[N]`의 크기는 숫자로 나온다, 마지막 `[..]`를 떼므로 다차원은 원소가 다시 배열), `ResolveStaticArray`(SchemaValidator.cs). RMC2307 사례: N이 1..65,535 밖, 다차원, 원소가 컨테이너(배열·Map·Set·ObjectRefMap·HashMap·HashSet)·Optional·cv·지원하지 않는 형식, 성질 표의 정적 배열 원소가 아닌 종류, Registry 컨테이너를 담은 원소 struct. `ObjectRef<T>` 원소는 그대로 받는다(Registry 컨테이너 없이 — `FieldKind::ObjectReference`). `MaxElements` 지정자는 RMC2202(정적 배열은 `IsCounted`가 아니다), Required는 원소 종류(참조·Soft·ClassRef)로 판정한다. descriptor는 value `{"kind": "StaticArray"}`, element 원소 형식, maxElements = N이고 import는 원소 종류(성질 표 정적 배열 원소)·N 범위를 검사한다.
- 배열 원소 확장: 이 단계가 Name·WeakObjectRef·ClassRef·Int8·Int16의 정적 배열 원소를 열었다(fixture `FixedOwner`가 성질 표 정적 배열 원소 열의 모든 ○ 종류 22개를 담고 왕복한다).
- 성질 표 대조 시험: `ValueKindProperties_TypeRegistryFollowsTable`의 정적 배열 원소 자리(등록 성공 ⇔ `ValueKindCanBeStaticArrayElement`, struct 멤버·클래스 필드 모두)와 N 범위, `ValueKindProperties_MatchSpecTable`의 새 행, C# `Meta.ValueKindTableMatchesRuntime`의 StaticArray 칸(컨테이너 불변식), 대조 헤더 변이에 StaticArray의 StaticArrayElement 칸 뒤집기("C# 표에만 있는 종류" 변이는 아직 런타임에 없는 InstancedStruct로 바꿨다), 왕복 시험이 정적 배열 원소 열의 모든 ○ 칸을 실제로 등록·저장·복원한다. 다른 열(Map 키·값·Set 원소·Optional 내부)의 실제 왕복은 B9e·B9f2·B9f4 시험이 맡고, 뒤 종류 단계(InstancedStruct B9j·Text B9l)가 이 표·fixture에 행을 더한다.
- 텍스트 codec(정확히 N개의 쉼표 목록·JSON 배열 길이 N)은 B9i가 한다.
- 시험: ObjectSerialization `StaticArrayGraph_ModuleRegistrationDescribesStaticArrays`·`StaticArrayGraph_RoundTripEveryElementKindTraceAndCycle`·`StaticArrayGraph_SetReferenceAcceptsElementSlots`·`StaticArrayGraph_CountMismatchIsInvalidArgument`·`StaticArrayGraph_RequiredElementsMustBeNonNull`(저장 rejectMissingRequired — RequiredMissing `[f[i]]`·`[f[i].m]` 뒤 InvalidArgument)·`StaticArrayGraph_LoadReportsMissingRequiredElements`(로드 CheckRequiredFields의 `[f[i]]`·`[f[i].m]`)·`StaticArrayGraph_ApplyChargeIgnoresElementSize`(NATIVE 형질 static_assert 포함), `StaticArrayPath_IndexReadWriteAndMembers`·`StaticArrayPath_InsertRemoveClearAreUnsupported`·`StaticArrayPath_WriteReentryAndAllocationFailureKeepOldValue`, ToolTests `Meta.StaticArrayFieldsReachDescriptorAndGeneratedCode`·`Meta.StaticArrayShapesAreRestricted`(다차원·N 범위·Optional·컨테이너·cv·포인터·Registry 컨테이너 원소 struct — RMC2307)·`Meta.StaticArraySpecifiersFollowElementKind`(MaxElements·값 원소 Required·weak 원소 Required — RMC2202), fixture ReflectionTestFixtures/StaticArrayFixture.h.

## 9. 필드·클래스 플래그(B9h)

### 9.1 필드 플래그(B9h1)

| 지정자 | 비트 | 의미 | 쓰는 곳 |
|---|---|---|---|
| `DuplicateTransient` | 16 | 복제(에셋 복제·Tryout 복제) 저장과 복사 텍스트에서 뺀다 | A2 `asset-duplicate`(AS 97행), Tryout, ReflectionText Copy |
| `NonTryoutDuplicateTransient` | 32 | Tryout이 아닌 복제와 Tryout이 아닌 텍스트 출력에서 뺀다(예: 인스턴스 Guid) | A2, ReflectionText Edit·Copy |
| `SaveGame` | 64 | 세이브게임 저장은 이 플래그가 있는 필드·멤버만 쓴다 | 세이브게임 계층(후속) |
| `TextExportTransient` | 128 | 복사 텍스트에서 뺀다 | ReflectionText Copy |
| `TextMapMergeByKey` | 256 | JSON import가 그 Map을 키별로 병합한다(옵션 Replace여도 — Map 필드만, 아니면 RMC2202) | ReflectionText ImportJson |
| `Packed` | 524288 | 숫자 struct 배열을 객체 그래프에 묶어 저장한다([PackedStructArray](PackedStructArray.ko.md)). 전파하지 않는다 | 그래프 저장 |

- **복제 저장**: 복제 호출자가 `excludedFlags`를 정한다. 에셋 복제 = DuplicateTransient | NonTryoutDuplicateTransient, Tryout 복제 = DuplicateTransient. 복제본 로드는 정책 없이 읽는다(빠진 필드 = 기준). decode 정책은 지금 제외 필드가 Record에 있으면 거부한다. prefab은 원형 본문에 이 필드를 보존하고 spawn 복원이 건너뛰어야 하므로, PF2가 decode 정책 칸 `skippedFlags`(있으면 건너뛰고 생성자 값을 유지, Required 검사에서도 뺌)를 더한다([Prefab](Prefab/03-ArchetypeSpawnOverride.ko.md) 3.3절 7항, D20 — 2026-11-28). 전부 저장(RCM 65행)의 override 집합 기록에서도 이 필드들의 경로를 뺀다.
- **포함 필터** `includeFlags`(`FieldEncodePolicy`·`FieldDecodePolicy`, 0이면 끔): 0이 아니면 **필드·struct 멤버마다 자기 플래그**에 이 비트가 없으면 쓰지 않는다(UE처럼 멤버마다 표시 — 사용자 결정 U5, PR:1051-1055와 UT:543). SaveGame struct 필드의 멤버도 각각 SaveGame이어야 쓰인다. 배열 원소·Map 값·Optional 내부·InstancedStruct 내용의 struct 멤버에도 같은 규칙을 쓴다.
  - 예외: Atomic struct 안의 멤버에는 적용하지 않는다(통째). UE에서도 native Serializer 수학 타입은 멤버 플래그를 보지 않고(PR:53-68), immutable 수학 타입은 멤버가 모두 SaveGame이다(NET:2080-2088 등). 비Atomic `TransformBinding`은 멤버에 SaveGame을 단다(3.2절).
  - 로드 쪽 `includeFlags`: 포함 비트가 없는 필드·멤버가 파일에 있으면 InvalidArgument(excludedFlags와 대칭). 2c Required 검사도 포함 비트 밖의 최상위 필드·멤버를 뺀다(검사 문맥의 `IsExcluded`가 includeFlags를 멤버마다 적용한다 — GraphRequired.cpp:28 검사 정책에 includeFlags를 더한다).
  - RF 결정 22·RCM 65행의 "세이브게임은 전부 저장"은 "기준 차이 없이 모든 값"이라는 뜻이다. 필드 범위는 SaveGame이 정한다(21절에서 문구를 더한다).
- **Required와의 조합**: Required와 DuplicateTransient·NonTryoutDuplicateTransient를 함께 쓰면 RMC2202다. 복제본이 늘 null을 가져 패키지 저장(`rejectMissingRequired`)이 실패하기 때문이다.
- 2c Required 검사는 로드 정책의 excludedFlags에 든 필드를 지금처럼 뺀다(GraphRequired.cpp:28).

구현(B9h1)에서 정한 점:

- `FieldFlags`에 DuplicateTransient 16·NonTryoutDuplicateTransient 32·SaveGame 64·TextExportTransient 128을 더했다(TypeRegistry `KnownFieldFlags`, MetaCompiler 지정자·`FieldModel.Flags`, descriptor `flags`의 같은 이름). 네 플래그는 멤버로 전파하지 않는다(`PropagateFieldFlags`의 상속 집합은 EditorOnly·Transient·ReadOnly 그대로 — 제외된 struct 필드는 멤버까지 통째로 빠지고, 포함 필터는 멤버마다 자기 플래그를 본다).
- Required + DuplicateTransient·NonTryoutDuplicateTransient는 MetaCompiler RMC2202에 더해 TypeRegistry 등록도 InvalidArgument로 거부한다(수동 등록·import descriptor도 같은 규칙 — descriptor 읽기는 RMC1000).
- 포함 필터: `FieldEncodePolicy::includeFlags`·`FieldDecodePolicy::includeFlags`(0이면 끔). 판정은 `FieldCodecContext::IsOutsideInclude(includeFlags)` 하나다 — 지금 위치의 자기 플래그(`field.flags`)에 그 비트가 없으면 밖이고, 조상 위치의 struct가 Atomic이면 밖이 아니다. 저장·복원 문맥의 `ExcludesCurrent()`(= 유효 플래그 제외 || 포함 필터 밖)를 직렬화기(GraphSave·GraphRequired 최상위 필드)와 struct codec(EncodeStructRecord·DecodeStructRecord — 배열 원소·Map 값·Optional 내부의 struct 멤버도 같은 길)이 쓴다. 복원 최상위 필드는 위치에 들어가기 전에 같은 규칙(포함 비트가 없으면 InvalidArgument)을 본다(GraphLoad).
- 2c Required 검사 문맥(`RequiredCheckContext`)의 정책에 로드 정책의 includeFlags를 넘겨 포함 필터 밖의 최상위 필드·멤버를 검사하지 않는다.
- `TransformBinding`(비Atomic) 멤버 셋에 SaveGame을 달았다. Atomic 미러 16종은 멤버를 표시하지 않는다(통째).
- 복제·텍스트 호출자 API는 더하지 않았다: 복제는 호출자가 `excludedFlags`를 고르고(A2 `asset-duplicate`·Tryout), TextExportTransient·NonTryout 텍스트 제외는 텍스트 codec(B9i)이 쓴다. override 집합 기록의 경로 제외는 A5가 그 기록을 만들 때 같은 판정을 쓴다.
- includeFlags 로드는 그래프 복원이라 새 객체를 만든다 — 포함되지 않은 필드는 생성자 값(기준)이다. UE 세이브게임은 보통 기존 객체에 덮어써서 런타임 값을 남긴다. 기존 객체에 덮어쓰는 세이브게임 로드는 세이브게임 계층(후속)이 정한다.
- 시험: ObjectSerialization `FieldFlagGraph_SchemaCarriesFlagsAndRegistryRejectsRequiredDuplicate`·`FieldFlagGraph_DuplicatePoliciesChooseSavedFields`·`FieldFlagGraph_IncludeFlagsSaveAndLoadPerMember`·`FieldFlagGraph_RequiredCheckSkipsFieldsOutsideInclude`·`FieldFlagGraph_IncludeFlagsReachContainerStructMembers`(Map 값·Optional 내부·정적 배열 원소 — 묶음 리뷰 반영), ToolTests `Meta.FieldFlagSpecifiersReachDescriptorAndSchema`·`Meta.RequiredCannotBeDuplicateTransient`, fixture ReflectionTestFixtures/FieldFlagFixture.h.

### 9.2 클래스 플래그(B9h2)

| 지정자 | 비트·칸 | 의미 |
|---|---|---|
| `Transient` | TypeFlags 4, 상속 | 패키지 저장(저장 정책 Exclude) 때 이 클래스 객체를 뺀다. 로드는 되고 진단을 낸다 |
| `Deprecated` | TypeFlags 8, 상속 | 패키지 저장(저장 정책 Exclude) 때 이 클래스 객체를 뺀다(UE SavePackage와 같다 — 사용자 결정 U5). 로드는 되고 진단을 낸다 |
| `Within="T"` | TypeSchema.withinType | Outer가 T 또는 파생이어야 한다 |

**저장 규칙(Transient·Deprecated 공통 — 저장 불가 객체, 1.7절)**

UE에서 저장 불가 판정은 패키지 저장(SavePackage)의 규칙이다. 복제(StaticDuplicateObject)는 클래스 플래그로 거르지 않고, `FDuplicateDataWriter`는 객체 플래그 RF_DuplicateTransient·RF_NonPIEDuplicateTransient만 본다(DuplicateDataWriter.cpp:69-79). 그래서 처리를 저장 옵션으로 나눈다.

```cpp
enum class UnsaveablePolicy : uint8 {
    Exclude, // 패키지 저장(A1) — UE SavePackage와 같다. 기본값
    Keep     // 스냅샷·undo·Tryout 복제 — UE 복제와 같다. 저장 불가 객체도 다른 객체처럼 저장한다
};
// ObjectGraphSaveOptions::unsaveable = UnsaveablePolicy::Exclude
```

| 정책 | 저장 집합에 저장 불가 객체 | 그 객체를 가리키는 참조 | 편의 저장 Include |
|---|---|---|---|
| Exclude(기본) | InvalidArgument(저장 집합은 호출자가 정한다 — OF 5.1절, 호출자가 미리 거른다) | 강한·weak 모두 외부 정책과 무관하게 null + `ExternalReference` 진단(값 3 = Transient 클래스, 4 = Deprecated 클래스). Required 위치면 null에 Required 규칙(`rejectMissingRequired`) | 집합에 넣지 않고 null + 진단. root(노드 1)가 저장 불가면 InvalidArgument |
| Keep | 보통 노드로 저장 | 보통 참조 | 보통 대상 |

- 기본값을 Exclude로 둔 이유: 영속 산출물(패키지)이 실수로 저장 불가 객체를 담지 않게 하려는 것이다. 스냅샷·undo·Tryout 복제 호출자는 Keep을 명시한다.
- A1 export 집합 구성은 `CollectInners` 결과를 `IsUnsaveableObject`로 걸러 저장 불가 객체와 그 부분 트리를 뺀다. `CollectInners`(ObjectRegistry 공개 API) 자체는 바꾸지 않는다. UE도 저장 불가 Outer의 inner를 함께 뺀다(SaveContext.cpp:95-110).
- 로드: Transient·Deprecated 클래스 노드 모두 정상 로드하고 진단(`TransientType`·`DeprecatedType`)을 낸다. UE 로드 경고와 같다(LinkerLoad.cpp:6122-6131 Deprecated(편집기), 6146-6154 Transient(CDO·archetype 제외)). 그래서 클래스를 나중에 Transient로 바꿔도 기존 패키지를 열고 고칠 수 있다. Exclude로 다시 저장하면 그 객체와 그 참조는 빠진다. Keep으로 만든 스냅샷을 복원할 때도 같은 진단이 나며, 받을 hook이 없으면 하지 않는다.
- 생성: Transient·Deprecated 클래스의 C++ `NewObject`는 막지 않는다(UE도 막지 않는다). ClassRef 쓰기·텍스트 대입·편집기 후보(RCM 5단계)는 Deprecated 클래스를 거부한다. 이미 저장된 ClassRef 값은 그대로 로드(진단)·저장한다(5.2절).
- A5 클래스 기본값·prefab(archetype)의 Transient 클래스 템플릿 객체 예외(UE는 CDO·archetype을 뺀다 — UOG:3739-3743, LinkerLoad.cpp:6146)는 생기지 않는다(2026-11-28 닫음): 클래스 기본값도 prefab 원형도 객체가 아니라 데이터다. Transient·Deprecated 클래스는 원형 노드가 될 수 없고(prefab 저장이 `PrefabUnsaveableNode`로 거부), Within은 노드 Outer 검사로 그대로다([Prefab](Prefab/03-ArchetypeSpawnOverride.ko.md) 3.3절 7항).

**MetaCompiler 규칙**

- Deprecated가 아닌 타입의 PROPERTY가 Deprecated 클래스를 가리키면(`ObjectRef<D>`·`WeakObjectRef<D>`·`SoftObjectRef<D>`·`ClassRef<D>`와 그 컨테이너·Map 키·값) RMC2209다. UE도 Deprecated 클래스를 쓰는 비Deprecated 속성을 오류로 막는다(UhtProperty.cs:2612-2631, UhtObjectPropertyBase.cs:752-756). Rocks에는 필드 Deprecated가 없으므로 그 필드를 retire하고, 옛 데이터가 필요하면 Version과 migrate로 옮긴다. Deprecated 타입 자신의 필드와 NATIVE 멤버는 검사하지 않는다.
- Transient는 상속되고 끄는 지정자는 없다(UE `NonTransient` 대응 없음 — 20절 결정 15).

**Within**

- 지정하지 않으면 부모의 Within을 상속하고, 지정하면 부모 Within의 파생이어야 한다(RMC2208). 자기 자신을 Within으로 둘 수 있다(UE와 같다 — UhtClass.cs:1442).
- 값 해석: `Within="…"`의 철자는 Binds와 같은 방식으로 Clang이 정규 이름으로 푼다(`using rocksWithin_N = ::철자;` 확인 실행 — MC/CompilerDriver.cs:534-589와 같은 경로). 2026-11-20(CLG1)부터 별칭 desugar 대신 정규 형식 래퍼의 템플릿 인자를 읽는다([Clang 버전 지원](ClangVersionSupport.ko.md) 4.7절).
- 판정 위치: `OuterSummary`(OR/ObjectIdentity.h)에 Outer 타입(TypeId)을 더하고, 생성 정체성 규칙(`detail::CheckNewObjectIdentity` — Registry 생성·그래프 1단계·2a 사전 확인이 함께 쓰는 순수 함수, OR/ObjectIdentity.h)에 Within 단계를 더한다(패키지 규칙 다음). 실패는 InvalidArgument다.
  - 그래프 안 Outer(노드 k)는 노드 표로 타입을 알므로 1단계에서 판정한다(파일 손상).
  - outer 0(기준 Outer)은 2a가 실제 handle로 판정한다.
  - `OuterSummary::ForNewOutermost`에 새 outermost의 타입 칸을 더한다(A1 로더의 새 Package).
  - Outer 없는 객체에 Within이 있으면 InvalidArgument다(UE에서 Outer 없는 객체는 패키지뿐이다 — UOG:3481).
- Outer는 생성 뒤 바뀌지 않으므로(OF 1.1절) 생성 검사로 충분하다. UE는 Rename·PreSave에서도 검사한다(Obj.cpp:270·1622-1631).

구현(B9h2)에서 정한 점:

- `TypeFlags::Transient` 4·`Deprecated` 8과 저장 불가 비트 묶음 `UnsaveableTypeFlags`, `TypeSchema::withinType`(끝 칸)을 더했다. TypeRegistry는 base의 Transient·Deprecated를 빠뜨린 파생과 base에 Within이 있는데 0인 파생을 InvalidArgument로 거부하고(파생 관계 판정은 MetaCompiler RMC2208), struct의 withinType ≠ 0도 거부한다. MetaCompiler는 Within을 상속한 실효 값을 파생 스키마·descriptor(`within: {name, id}` 또는 null)에 싣는다.
- Within 판정(스펙에 없던 결정 — 타입 표현): `OuterSummary`에 TypeId 대신 비소유 `const TypeLease* type`(Outer 객체의 타입)을 더했다. 판정이 base 사슬(`TypeLease::IsA`)을 봐야 하기 때문이다. Registry 요약(`DescribeSlotLocked`)은 slot의 lease를 가리키고(생성은 `processing_` 동안이라 Outer가 회수되지 않는다), 그래프 1단계는 노드 lease를, 기준 Outer는 2a의 `DescribeOuter` 요약을 쓴다. type이 null이면(1단계의 기준 Outer 입력 요약) 판정을 미룬다. `ForNewOutermost(isPackage, type)`이 새 outermost의 타입을 받는다. 단계형 복원 1단계는 어느 스레드에서나 돌고 Registry에 닿지 않으므로 기준 Outer 요약의 type을 늘 비우고(NodeIdentityCheck — 묶음 리뷰 H2) 기준 Outer 노드의 Within은 CreateObjects(2a — 열린 트랜잭션이 GC를 막는다)와 실제 생성(processing_)이 판정한다(시험 `ClassFlagGraph_StageValidateDoesNotReadBaseOuterType`). `CheckNewObjectIdentity`의 순서는 패키지·대표 자식 규칙 다음(8a), 경로 길이 앞이다.
- 저장: `UnsaveablePolicy`(Exclude 기본·Keep)와 `ObjectGraphSaveOptions::unsaveable`, 공개 판정 `IsUnsaveableType(const TypeLease&)`(A1이 `CollectInners` 결과를 거른다). Exclude는 집합 노드(root 포함)가 저장 불가면 InvalidArgument, 그것을 가리키는 강한·weak 참조는 외부 정책보다 먼저 null + `ExternalReference` 진단(3·4)이고 강한 참조는 그 뒤 Required 규칙을 거친다(`GraphEncodeContext::WriteUnsaveable`). 대상 자신뿐 아니라 집합 밖 Outer 조상(집합 노드에서 멈춘다 — 조상마다 작업량 1) 중 하나라도 저장 불가면 같은 처리다(처음 만난 저장 불가 클래스로 3·4 — UE SavePackage가 저장 불가 Outer 아래 객체도 빼는 것과 같다, 묶음 리뷰 H1). 그래서 Include는 그 대상과 조상을 노드로 넣지 않고 Admit은 hook에 묻지 않아 import하지 않는다(시험 `ClassFlagGraph_UnsaveableAncestorsAreExcluded`·`ClassFlagGraph_LaterTransientPackageResavesWithoutObject`).
- 로드 진단: 새 `FieldDiagnosticKind::TransientType`·`DeprecatedType`(끝에 더했다). 노드는 1단계 `DecodeNode`가 Record를 열 때 objectType = 노드 타입으로 낸다. ClassRef 값은 `ResolveClassReference`가 `ParsedValue::deprecatedClass`를 표시하고 `ReportParsedValue`가 DeprecatedType(valueType = 그 클래스)을 낸다. encode는 Deprecated 값을 그대로 쓴다.
- ClassRef 쓰기 거부: `detail::CheckWritableClassReferenceLease`(= `CheckClassReferenceLease` + Deprecated InvalidArgument)를 `ValidateClassReference`(생성 write·staged write)·경로 키 넣기가 쓴다. 지금 값과 같은 값의 재기록은 받는다(묶음 리뷰 M3): `FieldWriteOperation`은 Deprecated 클래스면 등록된 read로 지금 값을 읽어 같을 때만 받고, 생성 live·staged write는 같은 값이면 아무것도 하지 않으며, 경로 값 쓰기는 생성 thunk의 `PathCursor::CheckClassTarget(staticNative, current)`가 그 자리의 지금 값과 대조한다(새 원소 삽입·Map 값 쓰기는 current 0이라 거부). decode·encode·`ClassRef::Resolve`·`AcquireDerivedClass`는 바꾸지 않았다(편집기 후보 목록의 Deprecated 제외는 RCM 5단계가 이 판정을 쓴다).
- TypeRegistry는 파생이 Within을 다시 정하면 그 Within이 base Within의 파생인지 등록된 레코드 사슬로 본다(자기 자신이면 base 사슬 — 묶음 리뷰 L2). Within 클래스가 아직 등록되지 않았으면(모듈 등록 순서) 판정하지 않고 MetaCompiler RMC2208에 맡긴다.
- Deprecated 클래스의 생성: 막지 않는다. UE 5.8 `StaticAllocateObject`는 CLASS_Abstract만 거부하고(UObjectGlobals.cpp:3269) CLASS_Deprecated는 패키지 저장의 저장 가능 판정에서만 쓴다(SaveContext.cpp:140-146) — Rocks도 생성은 받고 저장 정책 Exclude가 뺀다(묶음 리뷰 L3). `TypeRegistry::AcquireDerivedClass`는 조회라 Deprecated를 받는다 — 생성·편집기 후보로 쓰는 소비자는 Writable 판정으로 거른다(주석, 묶음 리뷰 L4).
- MetaCompiler: CLASS 지정자 `Transient`·`Deprecated`·`Within="…"`. Within 철자는 Binds와 같은 별칭 Clang 실행(`ResolveWithinAsync` — `using rocksWithin_N = ::철자;`)으로 정규 이름을 얻고, 리플렉션 클래스여야 하며(RMC2003, rocks::Object는 RMC2208) base Within이 있으면 그 클래스 또는 파생이어야 한다(RMC2208). Transient·Deprecated·Within은 상속된다. RMC2209는 Deprecated가 아닌 타입의 PROPERTY(클래스·struct)가 강한·weak·소프트 참조·ClassRef(컨테이너 원소·Map 값 포함)나 Soft·ClassRef Map 키로 Deprecated 클래스를 가리킬 때다(상속 플래그를 모두 정한 뒤 본다). descriptor class `flags`에 Transient·Deprecated를 싣는다.
- 시험: ObjectSerialization `ClassFlagGraph_SchemaFlagsInheritanceAndRegistry`·`ClassFlagGraph_ExcludeAndKeepPolicies`·`ClassFlagGraph_ClassRefWritesRejectDeprecatedAndDecodeReports`·`ClassFlagGraph_WithinOuterRule`, ToolTests `Meta.ClassFlagSpecifiersReachDescriptorAndSchema`·`Meta.DeprecatedClassReferencesAreRejected`(RMC2209)·`Meta.WithinMustNarrowBaseWithin`(RMC2208), fixture ReflectionTestFixtures/ClassFlagFixture.h.

## 10. 텍스트·JSON codec(B9i)

### 10.1 모듈과 용도

- 새 모듈 `ReflectionText`(Core/Source/Runtime, ObjectRuntime·Core 의존)를 리플렉션 공용 API로 둔다. RF 650행 "명령행 값 표기는 도구 계층"을 정정한다. ObjectRuntime 안에 두지 않는 이유는 JSON이 ObjectRuntime의 모든 사용자에게 끌려가지 않게 하려는 것이다.
- Core 공용 기능을 쓴다: JSON 읽기·쓰기(CORE/Text/Json.h), 정수·실수 파싱(CORE/Text/NumberText.h:28-41), 최단 실수 표기(Core `StringBuilder`의 `"{}"` — 이미 float·double 최단 왕복이다), Unicode NFC, 목록 분해(Core StringSplit).
- B9i1 Core 추가:
  - `JsonWriter::Float(float)`: Canonical 규칙의 단정도 최단 표기. 지금은 `Double`만 있어 float 필드가 넓힌 double 표기(0.1f → 0.10000000149011612)로 나간다. JSON 읽기는 `JsonValue::RawNumber()`를 `TryParseFloat`로 읽어 이중 반올림을 피한다.
  - `JsonValue::Position()`: 노드 시작 byte offset과 그로부터 계산한 line·column. 의미 오류(모르는 키·타입 불일치·범위)의 위치 보고에 쓴다.
  - Core StringSplit에 escape 인식 분해 옵션(`\,`·`\;`·`\:`). A2 명령행 파서와 공유한다.
  - JsonDocument 멤버 색인(Json.h·Json.cpp의 FNV `HashKeyBytes`)을 seed 해시(Core/Hash/TypeHash.h `SipHash24`·`SeededHash` 계열)로 바꾼다. 파일 키가 OrderedMap(7.1절)보다 먼저 이 색인을 지나므로 hash flooding 방어가 여기서도 필요하다(B9f1 seed 리뷰).
- **용도(`TextUse`)** — 기본 제외 플래그를 고른다. UE `ShouldPort`(PR:1161-1182)와 JsonObjectConverter(JsonObjectConverter.cpp:404-410)를 따른다.

| 용도 | 출력 제외 | 입력 제외 | 쓰는 곳 | UE 대응 |
|---|---|---|---|---|
| `Edit` | Transient · NonTryoutDuplicateTransient | Transient | `asset-set`·`asset-new` 입력, `asset-info` 기본 출력, 설정 JSON(TargetProfile·CookSettings) | 출력은 `ShouldPort`(Copy·Tryout 아님 — PR:1166-1170·1178-1182). 입력은 속성 편집처럼 `ShouldPort`를 거치지 않는다 |
| `Copy` | Edit 출력 + DuplicateTransient · TextExportTransient | 출력과 같다 | 복사·붙여넣기, 다른 에셋에 값 옮기기 | PPF_Copy(PR:1172-1176) |
| `TryoutCopy` | Transient · DuplicateTransient · TextExportTransient | 출력과 같다 | Tryout 세션의 복사 | PPF_Copy + PPF_DuplicateForPIE |
| `Report` | Transient | 입력에 쓰면 InvalidArgument | `asset-info --all`, 검증 보고 JSON | JsonObjectConverter 기본 SkipFlags |

- 입력 제외 필드에 값을 주면 진단 `ExcludedProperty`로 거부한다(엄격 — UE는 경고 후 건너뛴다, PR:1664-1667). Edit 입력은 NonTryoutDuplicateTransient·TextExportTransient 필드를 받는다(인스턴스 고유 값도 도구가 고칠 수 있다. UE에서 이 둘의 제외는 텍스트 출력 규칙이다).
- ReadOnly 필드: 살아 있는 객체 대상이면 진단 `ReadOnly`, staged 객체(생성 중 — `asset-new`) 대상이면 받는다(ReadOnly는 생성·복원의 staged write를 허용한다 — MS/TypeSchema.h FieldFlags 주석). 살아 있는 객체 대상이라도 값이 지금 값과 같은 ReadOnly 대입은 무동작으로 받고 override 경로에도 넣지 않는다(`asset-info` 출력의 재입력 — 10.4절).
- 숨김 열거자(`EnumeratorFlags::Hidden`): 입력은 진단 `HiddenEnumerator`로 거부한다(A5가 `InvalidSetting`으로 바꾼다 — AS 435행). 출력은 그대로 쓴다.

구현(B9i1)에서 정한 점:

- `JsonWriter::Float`: StringBuilder의 float `"{}"`(단정도 최단 왕복, 고정·과학 표기 경계는 double과 같은 −4 이상 16 미만)에 Double과 같은 `.0` 규칙을 붙인다. NaN·Inf는 InvalidArgument. Preserve 모드에서도 같은 표기다(원문 토큰이 없는 값이다). DOM에는 float 종류를 두지 않고 읽기 쪽 `TryGetFloat`도 더하지 않았다(소비자가 `TryParseFloat(RawNumber())` — 위 항목).
- `JsonValue::Position()`: 값 시작(문자열 `"`, 컨테이너 `{`·`[`, 숫자 첫 글자, 리터럴 첫 글자)의 `JsonPosition`이며 오류 위치와 같은 규칙이다(byteOffset은 BOM 포함 입력 byte, column은 BOM을 세지 않는다). 객체 멤버는 값의 위치만 있고 키 위치는 두지 않았다(모르는 키도 값 위치로 보고한다 — 보통 같은 줄). 저장: 노드와 나란한 `positions_`(byte offset·line·column uint32 셋)에 노드를 넣을 때 offset을 적고, 성공한 뒤 입력을 한 번 훑어 line·column을 채운다(노드는 전위 순서라 시작 위치가 줄지 않는다). 무효 값에서 부르면 다른 접근자처럼 Fatal이다.
- StringSplit escape: `SplitOptions::escapeCharacters`(escape할 수 있는 글자 목록, 비면 escape 없음 — 기본)를 더했다. 목록 글자 앞의 백슬래시만 escape 쌍이고 구분자 검색이 쌍을 건너뛰며, 조각에는 escape가 그대로 남는다(조각이 입력을 빌린 view라서). 푸는 함수 `TryAppendUnescaped(StringBuilderBase&, piece, list)`와 첫 구분자만 찾는 `TryFindUnescaped`(Map 항목의 첫 escape되지 않은 `:`)를 같이 더했다. 표(`,;:`)는 Core에 두지 않고 B9i3의 codec이 상수로 갖는다(Core는 범용 옵션만). 목록 글자는 ASCII 0x21–0x7E만 받는다(공백 escape는 trim과 어긋난다). 이 표에서는 백슬래시 자체를 escape할 수 없어 목록 원소가 백슬래시로 끝나면 바로 뒤 `,`와 붙어 `\,`가 된다(`C:\dir\,D:` — 마지막 원소가 아니면 쓸 수 없다). 10.4절 표대로 두었고, 필요해지면 목록에 백슬래시를 더해(`\\`) 푼다.
- 멤버 색인 seed 해시: `JsonDocument::MemberHash`가 `SeededHash<StringView>`(프로세스 seed, SipHash-2-4)를 갖고, 키 byte 해시에 객체 노드 번호를 `HashCombine`으로 섞는다(키 해시가 예측할 수 없으므로 객체 번호를 골라도 칸을 맞출 수 없다). writer의 중복 키 색인(`WrittenKeyHash`)도 같은 해시로 바꿨다 — `Value`로 입력 문서의 키를 그대로 옮겨 쓸 수 있기 때문이다. seed 주입 API는 두지 않았다(멤버 순서가 해시와 무관해 재현성 문제가 없다).
- 시험: Core `Json_ValuePositionsForSemanticErrors`·`Json_WriterFloatShortestSingle`·`Json_MemberIndexSeededAcrossObjects`, `StringSplit_EscapeAwareSplitFindAndUnescape`.

구현(B9i3a)에서 정한 점(모듈 골격·용도·진단 — 값 Format·Parse는 B9i3b, 대입 묶음은 B9i3c):

- 모듈: `Core/Source/Runtime/ReflectionText`(`ReflectionText.Build.cs` — `PublicDependencies` ObjectRuntime·Core), 공개 헤더 `<ReflectionText/TextUse.h>`·`TextDiagnostics.h`·`TextCodecOptions.h`, namespace `rocks::reflection_text`. 리플렉션 타입이 없어 `.rocksids.json`은 두지 않는다. 시험은 FoundationTests의 Object 계열 시험 모듈 목록에 넣었다(Foundation·EngineTests가 함께 돈다).
- 용도 판정 API: `TextOutputExcludedFlags(use)`(위 표), `TextInputExcludedFlags(use) -> Result<uint32>`(Report와 정의되지 않은 값은 InvalidArgument — 입력 진입점이 맨 앞에서 부른다), `IsTextOutputExcluded(use, flags)`, `ClassifyTextInput(use, flags) -> TextFieldInput { Accept, Excluded, ReadOnly }`. 제외가 ReadOnly보다 먼저다(Transient + ReadOnly는 Excluded). ReadOnly 결과의 수용(staged 대상·같은 값 무동작)은 대상과 값을 아는 대입 묶음이 정한다.
- 판정 입력은 그 위치의 유효 플래그(`PropagateFieldFlags`)다. Transient·ReadOnly는 전파로 멤버에 닿지만 DuplicateTransient·NonTryoutDuplicateTransient·TextExportTransient는 전파되지 않으므로(9.1절), codec은 경로·순회의 단계마다 판정하고 제외된 단계의 부분 트리에 들어가지 않는다 — 제외된 struct 필드는 멤버까지 통째로 빠진다(포함 필터처럼 멤버마다 보지 않는다).
- EditorOnly·SaveGame·Required는 텍스트 용도와 무관하다(스펙 표에 없는 결정 — 텍스트 codec은 도구·편집기 문맥에서 쓰고, UE `ShouldPort`도 CPF_EditorOnly를 보지 않는다 — Property.cpp:1153-1182).
- 진단: `TextDiagnosticCode`(10.2절의 11종, `TextDiagnosticCodeName`이 열거자 철자), 위치 `TextSource { kind: None·Assignment·Json; sourceIndex; JsonPosition }`(None은 옵션·묶음 전체 진단), 읽기 view `TextDiagnostic { code, source, path, message }`. 모음 `TextDiagnostics`는 진단 텍스트를 버퍼 하나에 복사하고(view는 다음 Add·Clear까지 유효), 한도까지 저장한 뒤 넘친 진단은 `Omitted()`로만 센다(Add는 성공, 포화 계수). `Full()`이면 codec이 남은 입력 해석을 멈춰도 된다. Add는 텍스트·레코드 버퍼를 먼저 모두 확보해 할당 실패에도 저장한 진단이 바뀌지 않는다. 모든 진단은 오류다(`HasErrors()` — 경고 종류 없음). 묶음이 모음을 가리키므로 복사·이동을 막았다.
- 한도의 자리: 스펙대로 `TextCodecOptions::maxDiagnostics`에 두고, 모음은 `SetLimit`으로 받는다(codec 진입점이 options 값으로 부른다 — 묶음의 Append도 같은 한도를 쓴다). `DefaultMaxTextDiagnostics`(256)는 TextDiagnostics.h에 둔다(TextCodecOptions.h가 include한다).
- 스펙의 "입력 byte·JSON 깊이·원소 수 한도"(스펙에 없던 결정 — 이름·기본값·오류): `maxInputBytes`(기본 64 MiB = Core `JsonReadOptions::maxInputBytes`, 한 codec 호출이 복사·해석하는 입력 텍스트 byte 합 — Prepare와 그 묶음 Append의 누계, 넘으면 CapacityExceeded), `maxJsonDepth`(기본 128 = `JsonReadOptions::maxDepth`, 넘으면 CapacityExceeded), `maxElements`(기본 `MaxArrayElements`, 값 텍스트 하나·JSON 배열·객체 하나의 원소 수 — 원소를 만들기 전에 진단 OutOfRange). `ValidateTextCodecOptions`가 use·mapMerge의 정의 여부와 한도(0 금지, maxElements ≤ MaxArrayElements)를 보고 InvalidArgument를 낸다. Report 용도는 옵션 검사에서 거부하지 않는다(출력에 쓴다). `names`와 대상 Registry pool의 일치는 대상을 아는 대입 묶음(B9i3c)이 본다. `TextReferenceResolver`는 전방 선언만 두었다(B9i3c).
- 시험: ReflectionText `TextUse_ExclusionTableMatchesSpec`·`TextUse_FixtureFieldsFollowUseTable`(FieldFlagFixture의 FlagHolder 생성 스키마)·`TextUse_InputClassificationOrderAndPropagation`·`TextCodecOptions_ValidateRanges`·`TextDiagnostics_CollectsInOrderWithSources`·`TextDiagnostics_LimitStoresFirstAndCountsOmitted`·`TextDiagnostics_FailuresLeaveCollectionUnchanged`(NFailAllocator — 텍스트·레코드 버퍼 할당 실패).

구현(B9i3b)에서 정한 점(명령행 표기 — 값 하나와 경로 하나의 Format·Parse, 대입 묶음은 B9i3c):

- API(`<ReflectionText/TextValue.h>`): 문맥 `TextCodecContext`(TypeRegistry·옵션·진단 모음·allocator·입력 byte 누계·Soft·ClassRef 경로 key hook `KeyHook()`), 자리 `TextSlot`(끝 필드·`TextSlotPart` Field·Element·MapValue·SetElement·값/키 enum·struct view·단계 플래그 합), 값 `TextValue`(모양 Empty·Single·StructDefault·List·Entries — `FieldValue` 하나 또는 원소·키/값 배열). 함수: `ResolveTextPath`·`DescribeTextPath`·`FormatTextPath`·`SplitTextAssignment`·`ParseTextValue`·`FormatTextValue`·`ParseTextScalar`·`FormatTextScalar`. 입력 함수는 `Result<bool>`이다 — false면 진단을 남겼고, Result 실패는 옵션·한도·할당 같은 호출 오류다.
- 공용 단일 값 표기: bool·정수 8종·enum(Flags 포함)·Guid·AssetId·Digest256·String·Name의 텍스트 규칙을 ObjectRuntime `Object/ValueText.h`(`ParseScalarText`·`AppendScalarText` — PropertyPathText.cpp의 key 텍스트 코드를 옮긴 것)로 모아 경로 key와 값이 하나를 쓴다. 경로 key의 동작은 바꾸지 않았다(실패는 모두 InvalidArgument). 그래서 값 정수도 key와 같은 정규 10진(앞자리 0·`+`·`-0` 거부)이다(스펙 표의 "10진"을 좁혔다 — 출력과 입력의 표기가 하나).
- 실수: 비유한 값은 소문자 `nan`·`inf`·`-inf`만 받는다(Core 해석이 받는 `NaN`·`infinity`·`+inf`는 거부). 출력은 StringBuilder `"{}"`(단정도·배정도 최단 왕복)이고 NaN은 부호·payload 없이 `nan` 하나다. 범위 밖 10진은 OutOfRange.
- Name: 입력을 NFC로 정규화하고 내용 규칙(`ValidateNameFieldText`)을 본 뒤 `options.names`에 intern한다 — 해석이 intern하므로 묶음이 뒤에 실패해도 pool 항목은 남는다(pool은 늘기만 한다). pool이 없으면 Unsupported. 경로의 Name key는 경로 해석이 정규화하지 않으므로(같은 문법의 String key는 정규화하면 안 된다) NFC가 아니면 InvalidValue다.
- 숨김 열거자는 값으로 판정한다: 보통 enum은 그 값의 열거자가 Hidden, Flags enum은 숨김이 아닌 열거자의 OR로 덮을 수 없는 비트가 남으면 HiddenEnumerator(값·Map 키·경로 key 모두).
- 참조: `none`은 대소문자 무시로 받고 `none`으로 쓴다. resolver가 있으면 null이 아닌 텍스트는 모두 resolver가 푼다(36자 AssetId 텍스트 포함). resolver가 없으면 Soft는 36자 AssetId(빈 객체 경로)만, Hard·Weak와 그 밖의 Soft는 Unsupported다. resolver 실패는 Unresolved(OutOfMemory는 호출 실패). resolver 인터페이스의 값은 스펙 자리표시(`ResolvedReference`·`ReferenceValue`) 대신 기존 `FieldValue`로 정했다(`Resolve(text, expected, kind, FieldValue&)`·`Format(kind, const FieldValue&, StringBuilderBase&)` — `<ReflectionText/TextReference.h>`). 출력 fallback: resolver가 쓰지 못하면 경로 없는 Soft는 36자 AssetId, 그 밖은 Unsupported.
- ClassRef: 입력은 `none`(대소문자 무시)·36자 소문자 하이픈·32자 소문자 16진(rocksids 형식 — 32자 16진은 도구 이름보다 TypeId로 먼저 읽는다)·타입 도구 이름(대소문자 무시)이고, 등록·클래스·Base 파생은 `CheckClassReferenceLease`로 본다(미등록 UnknownType, struct·비파생 InvalidValue). Deprecated는 여기서 거부하지 않는다 — 같은 값 재대입이 무동작이어야 하므로 쓰기 단계(B9i3c)가 지금 값과 대조한다(9.2절). 출력은 등록된 클래스면 타입 도구 이름, 등록되지 않았거나 이름이 없으면 36자 TypeId다(스펙 5.2절의 "출력 36자"는 TypeId 텍스트의 규칙으로 두고, 읽기 쉬운 도구 이름을 먼저 쓴다 — 둘 다 입력으로 받는다). 근거: UE 5.8 텍스트 export도 클래스 참조(FClassProperty는 FObjectPropertyBase 파생)를 GUID가 아니라 읽을 수 있는 클래스 경로로 쓴다 — `FObjectPropertyBase::ExportText_Internal`이 `GetExportPath`로 `/Script/Module.Class` 형태를 쓴다(PropertyBaseObject.cpp:213-217·267·314).
- 목록 출력 escape: `,`·`;`는 늘, Map 키의 `:`는 늘, 값·원소의 `:`는 원래 `\` 바로 뒤일 때만 escape한다(그 `\`가 escape 쌍이 되지 않게 — `p\:q` ↔ `p\\:q`). 쓸 수 없는 값은 Unsupported다: 원소 하나뿐인 빈 문자열(빈 목록과 같은 텍스트), 다음 구분자와 escape 쌍이 되는 `\`로 끝나는 원소·키(B9i1의 한계 — 마지막 원소는 된다). 목록 원소의 앞뒤 공백은 지우지 않는다(값을 바꾸지 않는다 — `1, 2`는 InvalidValue).
- 통째 값을 받지 않는 자리: struct 원소 Array·Map 값 struct Map은 빈 값(비우기)만, struct 원소 StaticArray는 통째 값이 없고(원소 경로), Set 원소 자리(`s[k]`)는 값이 없다(Unsupported — 넣기·지우기는 대입 묶음). `{}`는 struct 필드·Optional<struct>·struct 원소·Map 값 struct의 기본값(StructDefault)이다.
- 한도 셈법(10.1절 B9i3a 정의를 굳혔다): `maxInputBytes`는 문맥 하나로 해석한 경로·값 텍스트 byte 누계다(대입 묶음은 Prepare와 그 Append가 문맥 하나를 쓰므로 묶음 전체, JSON import는 문자열·키·숫자 토큰 byte — B9i4). 넘으면 그 호출이 CapacityExceeded이고 누계·진단은 바뀌지 않는다. `maxElements`는 목록 텍스트 하나의 원소 수로 원소를 만들기 전에 센다(OutOfRange). 필드 MaxElements 초과도 OutOfRange, StaticArray 원소 수 ≠ N은 InvalidValue다. `maxJsonDepth`는 B9i4가 쓴다.
- 오류 모으기: 목록은 원소마다 진단을 남기고 계속하며, 진단 모음이 차면(Full) 남은 원소를 읽지 않고 실패로 끝낸다(값은 Empty). 키 중복은 Name이 pool 비교 규칙(ASCII 대소문자 무시), 그 밖은 정규 텍스트(String은 byte)로 본다.
- 경로: `ResolveTextPath`는 `ParsePropertyPath`에 `KeyHook`을 주고 사유를 진단으로 바꾼다(UnknownProperty → UnknownProperty, Soft·ClassRef key의 hook 실패 → 그 종류, 그 밖 → InvalidValue). 용도 판정은 `TextSlot::flags`(경로 단계마다 자기 플래그의 OR — 조상의 DuplicateTransient 같은 전파되지 않는 플래그 포함)로 경로 전체에 한다: 입력 제외면 ExcludedProperty, 출력 제외면 `FormatTextPath`가 false. Report 용도의 입력은 InvalidArgument. 대입 분해 `SplitTextAssignment`는 `[...]` 안과 key 따옴표 안(`\"`·`\\` 건너뜀)의 `=`를 건너뛴다.
- fixture: ReflectionTestFixtures `TextFixture.h`(TextHolder — 단일 값 15종·참조 셋·ClassRef·목록·정적 배열·Set·Map 넷(String·enum·Name→struct·ClassRef·Soft 키)·Optional·struct·용도 제외 필드, 접두·숨김 열거자 enum, 숨김 비트 Flags enum, 도구 이름이 다른 ClassRef 대상).
- 시험: ReflectionText `TextValue_ScalarRoundTripAndBounds`·`TextValue_NonFiniteReals`·`TextValue_EnumAndFlags`·`TextValue_NameNormalizesAndInterns`·`TextValue_ReferencesUseResolver`·`TextValue_ClassRefText`·`TextValue_ListsEscapesAndCounts`·`TextValue_SetAndMapEntries`·`TextValue_StructOptionalAndElementSlots`, `TextPath_ResolvesSlotsAndKeys`·`TextPath_StrictnessDiagnostics`·`TextPath_UseExclusionCoversWholePath`·`TextPath_SplitAssignment`·`TextPath_InputAndDiagnosticLimits`.

### 10.2 대입 묶음 API

```cpp
namespace rocks::reflection_text {
enum class AssignmentKind : uint8 { Set, Unset, Erase };
struct TextAssignment {
    AssignmentKind kind = AssignmentKind::Set;
    StringView path;          // 도구 이름 경로(1.5절)
    StringView value;         // Set만
    uint32 sourceIndex = 0;   // 진단에 쓰는 입력 순번
};
// 대상: 살아 있는 객체(registry, access, handle) | staged 객체(ConstructionContext&, handle) | struct 값(가변 StructView)
class AssignmentTarget;
enum class MapMergeMode : uint8 { Replace, MergeByKey };
inline constexpr uint32 DefaultMaxTextDiagnostics = 256;
struct TextCodecOptions {
    TextUse use = TextUse::Edit;                      // 출력·입력 제외 플래그(10.1절)
    TextReferenceResolver* resolver = nullptr;        // 10.3절. 없으면 none·36자 AssetId만
    NamePool* names = nullptr;                        // Name intern·조회(대상 Registry의 pool과 같아야 한다)
    MapMergeMode mapMerge = MapMergeMode::Replace;    // JSON import(10.4절)
    uint32 maxDiagnostics = DefaultMaxTextDiagnostics;
    // 입력 byte·JSON 깊이·원소 수 한도
};
class PreparedAssignments {
public:
    // 앞 대입이 만든 상태 위에서 해석한다. 같은 경로 두 번은 DuplicateAssignment. 진단은 Prepare에 준
    // TextDiagnostics로 간다(그 객체는 PreparedAssignments보다 오래 살아야 한다). resolver도 여기서 부른다.
    Result<void> Append(const TextAssignment&) noexcept;
    // override 단위로 정규화한 경로(중복 없음): Atomic struct는 struct 경로, Map·Set·Array·StaticArray·
    // Optional·InstancedStruct는 필드 경로, 그 밖은 끝 경로.
    Span<const PropertyPath> OverridePaths() const noexcept;
    bool Touches(PropertyPath unit) const noexcept;
    // 한 번만. 성공하면 게시한 override 경로(값이 바뀌지 않은 대입 포함)와 옛 값을 돌려준다.
    Result<PublishedAssignments> Publish() noexcept;
};
Result<PreparedAssignments> PrepareAssignments(AssignmentTarget, Span<const TextAssignment>,
                                               const TextCodecOptions&, TextDiagnostics&) noexcept;
}
```

- **두 단계**: Prepare(해석·검증·할당·resolver 호출) → 들여다보기·덧붙이기(`Touches`·`Append`) → Publish. A5의 "같은 명령에서 SRGB를 주지 않았으면 SRGB off를 함께 저장"(AS 408행)은 `Touches(SRGB)`가 거짓이면 `Append("SRGB=off")`로 한다.
- **묶음 의미**:
  - 같은 경로를 두 번 대입하면 `DuplicateAssignment`다(AS 600행 "같은 옵션 두 번"과 같다). 다른 경로는 겹쳐도 된다(`m=a:1` 뒤 `m[a]=2`).
  - 뒤 대입은 앞 대입이 만든 상태 위에서 해석한다. 대입이 닿는 위치마다 아래 준비 단위를 만들고 대입을 차례로 그 단위에 적용한다. 그래서 `Inst=<타입>` 뒤의 `Inst.m=1`, `m[new]={}` 뒤의 `m[new].x=1`, `opt={}` 뒤의 `opt.m=1`이 된다.
  - Prepare는 경로·값 문자열을 복사한다(입력 `StringView`는 호출 동안만 빌린다).
- **준비 단위** — 참조 쓰기의 삽입 장벽·관찰자 기록·소유자 주소 범위 검사(RF 4.3절)를 우회하지 않는다:
  - 참조 없는 값 부분 트리(단일 값·값 struct·값 컨테이너·Optional·InstancedStruct·Text·Name·WeakObjectRef): 사본(`TryClone`)을 고치고 게시 때 옮긴다. 인라인 struct 필드가 참조 멤버를 섞어 가지면 struct 전체가 아니라 참조 없는 멤버마다 이 단위로 나눈다.
  - 단일 참조 위치(ObjectRef 필드, 인라인 struct의 ObjectRef 멤버, StaticArray의 ObjectRef 원소, StructRefArray 원소의 참조 멤버): (위치, 옛 대상, 새 대상) 간선 변경으로 두고, 게시 때 그 위치에 제자리로 쓰며 삽입 장벽·관찰자 기록을 적용한다.
  - Registry 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap): 새 버퍼와 간선 차이(더한 대상·뺀 대상)로 두고, 게시 때 버퍼를 바꾸고 더한 대상에 장벽을, 차이에 관찰자 기록을 적용한다.
  - Publish 2단계가 예약할 관찰자 키는 간선 변경·간선 차이에서 센다.
- **대상 고정**: Prepare와 Append는 묶음이 새로 가리키는 non-null Hard·Weak 대상을 `RootRef`(`TryPin`)로 붙잡고, Publish가 끝나거나 `PreparedAssignments`가 소멸할 때 놓는다. 준비 단위는 GC Trace 밖이라 붙잡지 않으면 그 사이 GC가 대상을 회수할 수 있다. 고정은 Discard를 막지 못하므로 Publish 2단계가 다시 확인한다.
- **Publish(살아 있는 객체)**:
  1. 소유자 Borrow를 얻고, Prepare 뒤 소유자가 바뀌지 않았는지 객체 변경 표지(`ObjectRegistry::MutationStamp(handle)` — 리플렉션 쓰기·Registry 참조 변경마다 증가)로 확인한다. 바뀌었으면 Busy, 소유자가 죽었으면 StaleHandle이고 아무것도 바뀌지 않는다.
  2. Registry 묶음 게시 구간(`ObjectRegistry::BeginBatchPublish`)에 들어간다. 구간 안에서는 그 Registry의 다른 변경·GC 단계·Discard가 Busy이고 콜백이 없다. 그 안에서 (가) 모든 새 대상(Hard·Weak)의 생존(Discard·회수 아님)·기대 타입·같은 Registry를 다시 확인하고, (나) 간선 변경에서 센 관찰자 키 공간을 예약한다(`ReferenceObserver::Reserve` — OR/ReferenceObserver.h:108-113. 처리 표시 아래 잠금 밖에서 예약한 뒤 다시 잠가 확인하는 지금 `ClearReferences` 방식 — OR/ObjectRegistry.h의 ObjectRefArray 공통 규칙 주석). 어느 것이든 실패하면(StaleHandle·TypeMismatch·OutOfMemory·CapacityExceeded) 아무것도 바뀌지 않는다.
  3. 준비 단위를 무할당으로 차례로 게시한다. 2에서 대상과 공간을 확인했고 구간 안에는 다른 변경·콜백이 없으므로 이 단계는 실패하지 않는다. 삽입 장벽의 shade는 미리 잡은 GC 작업 용량을 쓰는 무할당 연산이고, 그 용량이 모자라는 것은 불변식 위반이다(ORP/ObjectRegistryGc.cpp:79-83).
  4. 구간을 나온 뒤 옛 값·옛 버퍼를 반환하고 대상 고정을 놓는다.
  - 지금 `SetReference`·ObjectRefArray 변경은 게시 시점에 대상 검증(StaleHandle·TypeMismatch)·관찰자 예약 실패가 날 수 있다(OR/ObjectRegistry.h의 `SetReference` 주석과 ObjectRefArray 공통 규칙 주석). 이 실패를 2단계로 앞당기는 것이 B9i2 커밋의 선행 변경이다.
  - 계약: Prepare와 Publish 사이에 C++ 코드가 같은 객체의 값 필드를 직접 바꾸면 변경 표지에 잡히지 않고 게시가 그 값을 덮는다. 표지는 리플렉션 쓰기와 Registry 참조 변경만 올리며, 그 사이 직접 쓰기는 호출자 책임이다.
- **staged 객체**(`asset-new`): staged write로 게시하고 관찰자가 없다. 실패하면 호출자의 트랜잭션 rollback이 원자성을 준다.
- **struct 값**: 준비 사본을 대상 struct에 무할당으로 옮긴다(참조를 담는 struct 값은 대상이 될 수 없다 — 참조 struct는 객체 안에서만 쓴다).
- **진단**: `TextDiagnostic { code; uint32 sourceIndex 또는 JsonPosition; 경로 텍스트; 설명 }`. 코드: UnknownProperty·ExcludedProperty·ReadOnly·InvalidValue·OutOfRange·DuplicateKey·DuplicateAssignment·HiddenEnumerator·UnknownType·Unresolved(resolver 실패)·Unsupported(resolver 없음). Prepare는 한도(`maxDiagnostics`) 안에서 오류를 모두 모아 보고하고 아무것도 게시하지 않는다(사람이 고치는 설정 파일에 맞는 방식).

구현(B9i2)에서 정한 점(Registry 쪽 — `PreparedAssignments`·준비 단위 구성은 B9i3):

- 변경 표지 `ObjectRegistry::MutationStamp(access, owner) -> Result<uint64>`: 슬롯의 `mutations` 계수다. 오르는 곳은 쓰기용 Borrow(`ResolveForWrite` — 리플렉션 필드·경로 쓰기가 쓴다), live `SetReference`·`SetElementReference` 성공, live 컨테이너 변경의 owner 검사 통과(`CheckContainerOwnerLocked` — 뒤 단계가 실패해도 오른다, 보수적), 게시한 묶음의 End다. 그래서 Publish 1단계의 owner Borrow는 읽기 `Resolve`로 얻는다(`ResolveForWrite`는 표지를 올려 늘 Busy가 된다).
- 묶음 게시 구간 `ObjectRegistry::BeginBatchPublish(access, owner, expectedStamp, Span<BatchTargetCheck>, Span<BatchEdgeChange>) -> Result<ObjectBatchPublish>`(Object/ObjectBatchPublish.h): 새 대상(Hard·Weak, 기대 타입)과 강한 참조 위치의 간선 변경 목록(removed → added)을 받는다. 2단계의 오류는 스펙 목록에 InvalidArgument(owner Borrow 없음·null 대상·회수된 removed)와 Busy(encode 고정·다른 구간·예약 콜백 재진입)를 더했다. 다른 Registry의 대상은 StaleHandle이다(조회 API와 같은 규칙).
- 관찰자 묶음 예약: 간선 변경마다 `PlanEditLocked`(같은 패키지 쌍은 기록하지 않는 단일 간선 규칙)를 Registry allocator 집계(`EdgeTally`)에 합쳐 모자란 키만 예약하고, End가 집계를 한 번에 `Add`한다(원인 Edit). 게시 함수마다 기록하지 않는 이유: 컨테이너 교체는 그대로 남는 원소가 순 0 키를 만들어 예약을 넘길 수 있다. 대신 선언과 게시의 일치를 검사합(간선마다 added 해시 − removed 해시의 합)으로 End가 대조하고 다르면 Fatal이다.
- 준비 단위 게시(구간 안, 무할당·무실패 — owner 저장소 밖 위치·재확인하지 않은 대상·다른 allocator·순회 중 Map은 계약 위반 Fatal): 단일 참조 위치 `SetReference`(owner 저장소 안 ObjectRef — 인라인 struct 멤버·StaticArray 원소 포함), `SetElementReference`(StructRefArray 원소 블록 안 멤버), ObjectRefArray 버퍼 교체 `ReplaceReferences(array, PreparedReferenceArray&)`, ObjectRefMap 내용 교체 `ReplaceMapReferences(map, OrderedMap<K, ObjectHandle>&)`(revision 증가). 새 값마다 생존·타입 재확인과 Marking 중 shade(미리 잡은 GC 작업 용량 — 모자라면 Fatal)를 하고, 옛 버퍼·옛 Map은 준비물로 넘어가 구간을 나온 뒤 호출자가 반환한다. 값 부분 트리는 호출자가 구간 안에서 직접 옮긴다(Registry가 하는 일이 없다). StructRefArray의 원소 추가·삭제를 담은 버퍼 교체는 원소 블록 소유 규칙이 필요해 B9i3에서 그 단위를 구성할 때 정한다(지금은 원소 멤버 쓰기만).
- 아무것도 게시하지 않고 닫은 구간은 관찰자 기록·표지 증가가 없다(Prepare 뒤 할 일이 없을 때).
- 선행 변경(게시 시점 실패를 2단계로): 기존 단일 편집 API(`SetReference`·ObjectRefArray 변경)의 의미는 그대로 두고, 묶음 게시는 그 API를 부르지 않고 위 구간 API를 쓴다 — 실패할 수 있는 검사·예약은 모두 `BeginBatchPublish`에 있다. 그래서 따로 떼어 낼 기존 코드 변경은 표지 증가 지점뿐이다.
- 대상 고정은 새 API가 없다: 호출자가 기존 `TryPin`(RootRef)으로 고정하고, 고정이 GC 회수는 막지만 Discard는 막지 못함을 `BeginBatchPublish`의 재확인이 받는다.
- 시험: ObjectRuntime `BatchPublish_PublishesUnitsAndRecordsObserverOnce`·`BatchPublish_MutationStampTracksWrites`·`BatchPublish_RevalidationFailuresChangeNothing`·`BatchPublish_OpenSectionMakesRegistryBusy`·`BatchPublish_ObserverReservationFailuresChangeNothing`·`BatchPublish_ShadesNewTargetsDuringMarking`.

구현(B9i3c0)에서 정한 점(대입 묶음의 선행 기반 — 스펙이 전제한 "값 부분 트리의 사본(`TryClone`)과 게시 때 옮기기"를 할 타입 무관 값 연산이 ObjectRuntime에 없었다. B9i3c 착수 때 확인):

- UE 대응: `UScriptStruct::ICppStructOps`(Construct·Destruct·Copy — UE 5.8 CoreUObject/Public/UObject/Class.h:1779·1814·1834·1979)와 `FProperty::CopyCompleteValue`·`DestroyValue`·`InitializeValue`(UnrealType.h:915·1027·1110). UE의 struct 복사는 `STRUCT_CopyNative`면 C++ 복사, POD면 memcpy, 그 밖은 속성마다 복사다(Class.cpp:3697-3725 `CopyScriptStruct`).
- 값 연산 표 `RuntimeValueOps`(Object/ValueCopy.h): size·alignment·nativeType, `construct(storage, allocator)`(기본 값 — `T(Allocator&)` 또는 `T()`), `destroy`, `copy(destination, source, allocator) -> Result<void>`(깊은 복사), `swap(first, second)`(무할당 교환). `detail::ValueOpsOf<T>()`가 C++ 타입마다 정적 표를 준다(필드·멤버 값 — 경로 thunk가 멤버 형식으로 얻는다). 복사·교환할 수 없는 타입은 그 칸이 null이다.
- 깊은 복사 `detail::TryCopyValue(destination, source, allocator)`: 새 값을 allocator로 따로 다 만든 뒤 무할당 이동으로 destination에 넣는다 — 실패하면(OutOfMemory 등) destination·source 모두 그대로다. 종류: 단일 값·Name 토큰·WeakObjectRef·ClassRef 등 trivially copyable이면서 복사 생성·대입이 되는 타입(`IsPlainCopyV` — 복사·이동을 모두 지운 ObjectRef를 Clang 형질이 trivially copyable로 답하므로 둘을 함께 본다)은 대입, String·SoftObjectRef는 `TryClone`, Array·OrderedMap·OrderedSet·Optional·정적 배열은 원소마다, 생성 struct는 멤버마다(아래), 그 밖의 C++ 타입은 noexcept 복사 생성·대입이 있으면 C++ 복사, 없으면 지원하지 않음(Unsupported). ObjectRef·Registry 컨테이너는 복사할 수 없다(강한 참조는 대입 묶음의 간선 변경 단위 — 10.2절 준비 단위).
- 생성 struct: MetaCompiler는 struct의 모든 비정적 멤버에 PROPERTY 또는 NATIVE를 요구한다(ClangAstParser `FieldArguments` — 주석 없는 멤버 거부). 그래서 생성 `GeneratedType<S>::CopyValue`가 PROPERTY·NATIVE 멤버를 모두 멤버마다 복사하고(빠지는 멤버 없음 — NATIVE 멤버는 그 C++ 타입의 복사 의미), 한 멤버라도 복사할 수 없으면 `ValueCopyable`이 거짓이고 struct 복사가 없다(조용히 멤버를 빠뜨리지 않는다). Binds 미러는 실제 타입의 멤버마다다(VerifyBinds가 멤버 수·순서를 대조한다). trivially copyable struct는 대입 한 번이다. 생성 코드는 `detail::ValueCopy<S>` 특수화로 이 함수를 다른 타입의 복사에 잇는다.
- `RuntimeStructOps`에 `copy`(생성 `CopyValue` — 수동 함수표는 null이면 지원하지 않음)와 `swap`(MakeRuntimeStructOps — nothrow 이동 생성·대입이면 무할당 교환)을 더했다. construct·destroy는 그대로다.
- 수명·allocator: 복사본은 인자 allocator로 할당한다(살아 있는 객체에 옮길 값은 `ObjectRegistry::ObjectAllocator`). 교환은 버퍼 소유를 맞바꿀 뿐이라 옛 값은 교환한 상대가 들고, 그 소멸(반환)은 묶음 게시 구간을 나온 뒤에 한다(B9i2의 옛 버퍼 규칙과 같다).
- 시험: ObjectRuntime `ValueCopy_DeepCopiesEachKind`·`ValueCopy_FailureLeavesDestinationUnchanged`(NFailAllocator)·`ValueCopy_SwapDoesNotAllocate`(할당 계수)·`ValueCopy_GeneratedStructCopiesNativeMembers`.
- 경로 시작 위치 `PathTarget`(Object/PathTarget.h): 경로 연산 12개의 `ObjectHandle` 인자를 `const PathTarget&`로 바꿨다(ObjectHandle에서 암묵 변환 — 기존 호출 그대로). 종류: 게시된 객체(지금까지), `Staged(transaction, object)`, `Value(lease, view, storage, allocator)`(등록 struct 값 하나 — 첫 단계는 그 struct의 멤버), `Value(box)`(DetachedValue — 첫 단계는 상자에 담은 필드 자신, 분리한 경로의 마지막 단계부터 쓴다. 바깥에서 누적한 유효 플래그를 이어 받는다). UE에 대응하는 시작 위치 개념은 없고, UE는 `FProperty::ContainerPtrToValuePtr`로 컨테이너 주소에서 시작하는 것을 호출자가 정한다(UE 5.8 CoreUObject/Public/UObject/UnrealType.h:801). 분리된 값은 encode 고정·게시 직전 재확인이 없고(호출자 소유), 강한 참조 쓰기는 Unsupported(NoPathAccess)이며 Registry 컨테이너를 담은 struct(`ContainsReferenceArray`)는 시작 위치가 될 수 없다. 빈 자리 새 값(Optional 등)은 그 값의 allocator(`PathCursor::ValueAllocator`)로 만든다.
- staged 객체의 경로(중첩 포함): 타입·객체는 트랜잭션의 `AcquireType`·`Get`(쓰기 `GetForWrite`)이고 고정·재확인이 없다(공개 전 객체는 그 트랜잭션의 소유 스레드만 본다). 참조 멤버 쓰기는 트랜잭션의 `SetReference`·`SetElementReference`(staged 간선, 대상 lease도 트랜잭션의 AcquireType — 같은 트랜잭션의 공개 전 객체를 가리킬 수 있다), Registry 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap)의 변경은 Unsupported(NoPathAccess)다(트랜잭션의 Assign*을 직접 쓴다 — 읽기는 된다). 최상위 단일 값도 경로 thunk로 접근한다(등록된 read는 공개된 객체만). 다른 Registry의 트랜잭션은 WrongContext다. ReadOnly 필드도 staged에서는 경로로 쓴다(B9i3c1에서 풀었다 — 아래 "구현(B9i3c1)에서 정한 점").
- Detach·Attach(Object/DetachedPath.h): 필드·멤버 하나 단위다(끝 단계에 선택자가 있으면 InvalidArgument(IndexNotAllowed)). 모든 멤버 thunk가 거치는 `PathMember`가 끝 단계에서 `ValueOpsOf<Member>`로 처리한다(GeneratedDetachedPathAccess.h — 깊은 복사·교환이 모두 되는 형식만, 아니면 표를 만들지 않고 Unsupported(새 사유 `NotCopyable`)). `PathDetach`는 읽기 연산이다(읽기 Borrow — 변경 표지를 올리지 않는다, encode 고정 아래 상자 allocator로 복사하고 owner를 다시 확인한다 — 실패하면 원본·상자 모두 그대로). 상자는 시작 위치의 lease를 복제해 쥐어 필드 스키마 수명을 지킨다. `PathPrepareAttach`는 자리만 찾아 `PreparedAttach`에 둔다(읽기 Borrow, 상자 필드가 같은 스키마 레코드·같은 C++ 형식이어야 하고 ReadOnly면 Unsupported(ReadOnly)). 게시는 게시된 객체면 `PreparedAttach::Publish(ObjectBatchPublish&)`(구간 안 — `ObjectRegistry::PublishBatchValue`가 owner 저장소·StructRefArray 원소 블록 위치를 검사하고 게시를 기록해 End가 표지를 올린다, 무할당 swap), staged·분리된 값이면 `Publish()`(staged는 트랜잭션 `CheckOpen`)다. 옛 값은 상자가 받고 상자를 비울 때(구간 밖) 반환한다. 두 단계로 나눈 이유: 구간 안에서는 그 Registry의 Borrow·lease 획득이 Busy라 경로 해석을 할 수 없다. 같은 묶음의 자리들은 서로 겹치지 않아야 한다(대입 묶음의 override 단위 정규화가 보장한다).
- 최상위 단일 값 필드의 경로 thunk: MetaCompiler가 모든 클래스 필드에 `PathClassField`를 싣고(단일 값은 valueNativeType 칸 — enum이 아니면 nullptr — 뒤), 등록의 "단일 값 필드는 path null" 규칙을 풀었다. 게시된 객체의 최상위 단일 값 읽기·쓰기는 그래도 등록된 read·write 한 경로이고, thunk는 staged 경로와 Detach·Attach가 쓴다(String·Soft 값을 무할당으로 옮긴다).
- 시험: ObjectSerialization `DetachedPath_ReadWriteOnStructValueAndBox`·`DetachedPath_DetachEditAttachRoundTrip`(할당 계수로 Attach 무할당)·`DetachedPath_DetachFailureLeavesSourceUnchanged`(할당 실패 주입)·`DetachedPath_StagedNestedPaths`·`DetachedPath_ReentryDuringDetachAndAfterAttach`(Detach 할당 콜백의 쓰기 Busy, Attach 뒤 옛 값 해제 콜백은 새 값을 본다). 최상위 단일 값 thunk는 `GeneratedPath_ModuleRegistrationAttachesPathThunks`와 ToolTests `Meta.PathThunksReachStructAndArrayFields`가 본다.

구현(B9i3c1)에서 정한 점(API와 값 단위 — B9i3c를 둘로 나눴다. 참조 단위와 StructRefArray 원소 추가·삭제는 B9i3c2):

- API(`<ReflectionText/TextAssignments.h>`): 위 스케치대로 `AssignmentKind`·`TextAssignment`·`PreparedAssignments`(`Append`·`OverridePaths`·`Touches`·`Publish`)·`PrepareAssignments`다. 대상은 `AssignmentTarget::Live(registry, access, handle)`·`Staged(transaction, handle)`·`Value(registry, access, struct lease, storage, allocator)`(struct 값도 경로 연산 문맥이 필요해 Registry를 받는다. 강한 참조를 담은 struct 값은 Unsupported). 대상은 값 타입이고 Registry·트랜잭션·struct 값은 가리키기만 하지만 `ObjectAccessContext`는 값으로 복사해 든다 — 호출자가 값을 돌려주는 `Access()`(EditorPackageSet·World)를 그대로 넘기면 주소는 문장 끝에 사라진 임시를 가리킨다(2026-11-26: 처음엔 주소를 들어 Release에서 그 스택 자리가 다시 쓰여 asset-info·asset-set·임포트 설정 대입이 `WrongContext`로 실패했다 — Release Asset 시험 40개). 결과 `PublishedAssignments`는 override 경로와 게시 단위마다 단위 경로·옛 값(`DetachedValue` 상자 — Undo가 경로 연산으로 읽는다)을 담고 소멸 때 옛 값을 반환한다. 편의 함수 `MakeTextAssignment(text, sourceIndex, out)`가 `SplitTextAssignment`로 `<경로>=<값>`을 Set 대입으로 나눈다. `TypeRegistry`는 대상 Registry에서 얻는다(`ObjectRegistry::Types()`를 더했다). `options.names`가 없으면 대상 Registry의 pool을 쓰고, 다른 pool이면 InvalidArgument다.
- 결과 규칙: Prepare가 진단을 하나라도 남기면 `InvalidArgument`(내용은 진단 모음)이고 묶음을 돌려주지 않는다. 진단은 대입마다 계속 모으고 모음이 차면(`Full`) 남은 대입을 보지 않는다. `Append`가 진단을 남기면 InvalidArgument이고 그 묶음은 더 덧붙이거나 게시할 수 없다(대입이 사본에 일부만 적용됐을 수 있다). `Publish`는 성공·실패와 무관하게 한 번이다. 묶음 전체가 `TextCodecContext` 하나(입력 byte 누계·진단 한도)와 대상 타입 lease를 쥔다. 묶음은 입력 `StringView`를 보관하지 않는다(대입마다 곧바로 해석하고 진단은 텍스트를 복사한다).
- 준비 단위(값 단위): 경로를 위에서부터 보아 처음 만나는 참조 없는 필드·멤버(대상 형식이 ObjectReference가 아니고 담은 struct에 강한 참조가 없음 — `StructView::ContainsStrongReference`)가 단위다. 참조를 담은 인라인 struct만 멤버로 내려가므로(`mixed.weight`) 단위는 대입의 내용과 무관하게 경로 앞부분으로 정해지고 서로 겹치지 않는다. 처음 닿을 때 `PathDetach`로 상자에 떼고(Live·Staged는 `ObjectAllocator`, struct 값은 대상 allocator), 대입은 상자 기준 경로(`steps.Mid(k)`)로 적용한다. 강한 참조 자리(ObjectRef 필드·참조 멤버·Registry 컨테이너·참조 struct 통째)는 진단 Unsupported다(B9i3c2가 간선 변경 단위로 연다). 사본을 바꾸지 않은 단위(값이 같은 대입뿐)는 게시하지 않는다.
- 대입 종류별 적용(상자 위 경로 연산): Set의 단일 값은 PathWrite(Map에 없는 키는 넣기), 목록·항목 목록은 PathClear 뒤 차례로 PathInsertElement·PathInsertKey·PathWrite(StaticArray는 원소마다 PathWrite — 원소 수는 값 해석이 N과 대조), `{}`는 Optional<struct> PathEmplaceOptional·Map 값 struct PathInsertKey·Array<struct> 원소는 그 자리 PathRemoveElement + 기본 원소 PathInsertElement·struct 필드·멤버는 기본값(단위 자신이면 상자의 `DetachedValue::ResetToDefault`, 안쪽 struct면 상자에서 다시 떼어 기본값으로 바꿔 Attach — 새 ObjectRuntime API `ResetToDefault`). Unset은 Optional 필드만(단일 값 Optional은 present = false 쓰기, Optional<struct>는 PathResetOptional), Erase는 Map 항목·Set 원소(PathEraseKey)와 Array 원소(PathRemoveElement)만이고 그 밖은 InvalidValue다. 없는 키 Erase는 InvalidValue(key not found)다.
- 통째 대입 의미: Set 원소 자리 `s[k]`는 빈 값 Set 대입이 원소 넣기다(값이 있으면 InvalidValue — Set 원소는 값이 없다, 지우기는 Erase). struct 원소 Array·Map 값 struct Map의 통째 값은 빈 값(비우기 — PathClear)뿐이다(B9i3b 값 해석이 그 밖을 거부). struct 원소 StaticArray는 통째 값이 없고(원소 멤버 경로로 쓴다) 원소 `{}`(기본값으로 되돌리기)도 Unsupported다 — 길이가 고정이라 지우고 넣을 수 없고, 원소 하나를 떼는 경로 연산이 없다(필요해지면 원소 단위 Detach를 더한다).
- 같은 값 무동작: 단일 값 쓰기는 먼저 상자의 지금 값과 비교하고(실수는 bit 단위) 같으면 쓰지 않는다. 보통 자리는 override 경로에 넣고, ReadOnly 자리(경로 단계 플래그 합 `TextSlot::flags`에 ReadOnly — 조상 전파 포함)는 넣지 않는다. 그래서 Deprecated 클래스 ClassRef의 같은 값 재대입은 쓰기 단계에 닿지 않고 무동작이며, 다른 값으로 Deprecated 클래스를 쓰면 경로 쓰기가 거부해 InvalidValue다(9.2절 규칙과 같다). ReadOnly 자리의 다른 값·목록·`{}`·Unset·Erase·Set 원소 넣기는 진단 ReadOnly다.
- staged ReadOnly 허용: B9i3c0이 staged 경로 쓰기와 Attach에서 ReadOnly를 거부하던 것을 풀었다 — 경로 해석이 시작 위치가 staged 객체이거나 staged 객체에서 분리한 상자(`DetachedValue::IsFromStaged`)면 단계마다 유효 플래그에서 ReadOnly를 지운다(`PathCursor::AcceptsReadOnlyWrites`). 그래서 묶음은 Staged 대상에서 ReadOnly 판정을 하지 않는다(공개 전 객체의 초기값 — 17절 "staged 객체 대상의 ReadOnly 허용").
- override 경로 정규화: 경로를 위에서부터 보아 처음 만나는 컨테이너 필드(`ValueKindIsContainer` — Array·StaticArray·Map·Set·Optional)는 그 필드 경로, Atomic struct는 그 struct 경로, 그 밖은 끝 경로다. 그래서 override 경로에는 선택자·key가 없다. 같은 경로(필드 ID 사슬)는 한 번만 넣고, 접두 관계(`s`와 `s.x`)는 둘 다 둔다. `Touches(unit)`은 필드 ID 사슬이 한쪽의 앞부분이면 참이다(unit의 선택자·key는 보지 않는다).
- 같은 경로 두 번: 해석한 경로(`SamePropertyPath` — key는 wire, Name key는 pool 비교 규칙)가 앞 대입과 같으면 대입 종류와 무관하게 DuplicateAssignment다(`limit=2`와 `--unset=limit`도 같은 경로다). 앞 대입이 진단을 남겼어도 경로는 기록한다.
- 대상 고정: 값 해석 뒤 non-null Weak 값마다 `TryPin`으로 고정하고(살아 있지 않으면 진단 InvalidValue) Publish가 `BatchTargetCheck`(타입 미검사 — 쓰기 때 확인했다)로 다시 확인한 뒤 놓는다. Hard 대상은 B9i3c2다.
- Publish(값 단위): 바뀐 단위마다 `PathPrepareAttach`(읽기 Borrow) → Live는 owner 읽기 Borrow와 `BeginBatchPublish(Prepare 처음에 읽은 표지, Weak 대상)` → 구간 안 `PreparedAttach::Publish(batch)` → End. 변경 표지가 다르면 Busy, owner가 Discard·회수됐으면 StaleHandle(PathPrepareAttach·Resolve가 Discard된 owner에 내는 Destroyed를 BeginBatchPublish와 같은 StaleHandle로 바꾼다), 고정한 Weak 대상이 Discard되면 BeginBatchPublish가 StaleHandle이고 모두 객체가 그대로다. Staged·Value는 모든 자리를 찾은 뒤 `PreparedAttach::Publish()`를 차례로 부른다(Staged는 트랜잭션 오류가 첫 단위에서 난다).
- 경로 연산 실패의 진단 변환: 사유 ReadOnly → ReadOnly, TooManyElements·IndexOutOfRange·정수 Overflow → OutOfRange, AggregateValue·NoPathAccess·FixedLength·NotCopyable → Unsupported, 그 밖의 값·모양 사유 → InvalidValue. 호출 오류(OutOfMemory·Busy·StaleHandle·Destroyed·WrongThread·WrongContext·ShuttingDown)는 진단이 아니라 Prepare·Append의 실패다.
- 시험: ReflectionText `TextAssign_AppliesInOrderAndNormalizesOverrides`·`TextAssign_SplitKeepsEqualsInsideKeys`·`TextAssign_CollectsErrorsAndKeepsSameValues`·`TextAssign_PublishFailuresChangeNothing`·`TextAssign_AllocationFailureLeavesObjectUnchanged`·`TextAssign_StagedAcceptsReadOnlyAndStructValues`(fixture ReflectionTestFixtures `AssignFixture.h`).

구현(B9i3c2)에서 정한 점(단일 참조 위치 단위 — B9i3c2를 다시 나눴다. Registry 컨테이너(ObjectRefArray·ObjectRefMap) 단위, StructRefArray 원소 추가·삭제(원소 블록 소유 규칙), 참조 struct `{}`는 B9i3c3):

- 타입 무관 자리 찾기 `PathPrepareReference(registry, access, target, path, value, PreparedReference&)`(Object/DetachedPath.h): 텍스트 층은 C++ 형식을 모르므로 B9i2의 형식별 `ObjectBatchPublish::SetReference`·`SetElementReference`를 직접 부를 수 없다. 그래서 PathWrite와 같은 해석·검증(ReadOnly·기대 타입·대상 생존 — staged는 ReadOnly를 막지 않는다)을 Write 연산으로 하되, 참조 쓰기 단일 지점(`SetPathMemberReference`)이 값을 바꾸지 않고 자리 주소·C++ 대상 타입(`NativeTypeKey<T>`)·지금 대상·StructRefArray 원소 위치를 `PreparedReference`에 둔다. 게시는 형식별 함수 주소(`PreparedReference::PublishAt<T>` — 생성 thunk가 인스턴스화)로 구간 안 `PublishBatchReference(field, target, element)`를 부른다(기존 `PublishBatchReference`에 원소 위치 인자를 더했다 — 무할당·무실패, 위치 검사는 B9i2와 같다). 찾기는 읽기 Borrow라 변경 표지를 올리지 않고, 최상위 ObjectRef 필드도 등록된 write가 아니라 경로 thunk로 찾는다. 시작 위치가 분리된 값이면 Unsupported(NoPathAccess), 끝이 단일 참조 위치가 아니면(ObjectRefArray·ObjectRefMap 원소 포함) InvalidArgument(InvalidValue)다. UE는 대응 개념이 없다(UE의 `FObjectPropertyBase::SetObjectPropertyValue`는 곧바로 쓰고, 트랜잭션 기록은 `UObject::Modify`가 객체 통째로 한다 — UE 5.8 CoreUObject/Public/UObject/UnrealType.h:2899·Object.h:303).
- 준비 단위 판정: 경로를 위에서부터 보아 참조 없는 필드·멤버면 값 단위, 끝 단계가 ObjectRef 필드·멤버(선택자 없음)나 정적 배열의 ObjectRef 원소(index)면 참조 단위다. 참조를 담은 인라인 struct와 정적 배열·StructRefArray의 struct 원소(index)로는 내려간다 — 그래서 `items[0].weight` 같은 StructRefArray 원소 안 값 멤버도 값 단위다(단위 경로에 앞 단계 index가 남는다. 원소 추가·삭제가 없으므로 index가 묶음 안에서 바뀌지 않는다 — B9i3c3이 원소 추가·삭제를 열 때 다시 정한다). 그 밖(Registry 컨테이너·원소 통째·참조 struct 통째)은 진단 Unsupported다.
- 참조 단위 대입: Set만이다(Unset·Erase는 InvalidValue — "none"을 대입한다). 값은 단일 ObjectReference여야 하고(resolver), 지금 대상과 같으면 무동작(override 경로는 넣고 ReadOnly 자리는 넣지 않는다 — 값 단위와 같은 규칙), 다르면 ReadOnly 자리는 진단 ReadOnly, 아니면 새 대상을 고정하고 `PathPrepareReference`로 검증한 뒤(실패는 값 단위와 같은 진단 변환) (위치 경로, 새 대상) 단위로 둔다. override 경로는 값 단위와 같은 정규화다(`slots[1]` → `slots`, `items[0].link` → `items`).
- 대상 고정: Hard·Weak 새 대상 모두 값 해석 뒤 `TryPin`이다(10.2절 계약 그대로 — 살아 있지 않으면 진단 InvalidValue). Publish 2단계의 `BatchTargetCheck`는 Weak 고정이 생존만(nativeType nullptr), 참조 단위의 새 대상이 자리의 C++ 대상 타입(`PreparedReference::TargetType`)까지 본다.
- Publish(살아 있는 객체): 값 단위의 `PathPrepareAttach` 뒤 참조 단위마다 `PathPrepareReference`로 자리와 옛 대상을 다시 찾는다(Prepare 뒤의 대상 Discard는 여기서 StaleHandle — owner Destroyed와 같은 변환). 간선 변경은 단위마다 {옛 대상, 새 대상}이고 `BeginBatchPublish`가 관찰자 키를 예약한다. 구간 안에서 값 단위 swap 뒤 참조 단위 `PreparedReference::Publish(batch, target)`를 부른다. staged 대상은 값 단위 게시 뒤 참조 단위마다 PathWrite(트랜잭션의 staged 간선)다.
- 결과: `PublishedAssignments::ReferenceCount`·`ReferencePath`·`OldReference`(게시 전 대상 — 고정하지 않으므로 Undo는 생존을 다시 확인한다). 값 단위의 `UnitCount`와 따로 센다.
- 시험: ReflectionText `TextAssign_ReferenceUnitsPublishWithValues`(값·ObjectRef·정적 배열 원소·StructRefArray 원소 멤버를 섞은 묶음, 관찰자 기록 한 번)·`TextAssign_ReferenceUnitFailuresChangeNothing`(ReadOnly·Unset·참조 struct `{}` 진단, 같은 대상 무동작, 대상 고정의 GC 회수 방지, 대상 Discard면 StaleHandle)·`TextAssign_ReferencePublishAllocationFailuresChangeNothing`(관찰자 예약·Registry 할당 실패 주입). fixture `AssignHolder`에 `anchorLink`(ReadOnly ObjectRef)·`slots`(ObjectRef 정적 배열)·`items`(StructRefArray<AssignMixed>)를 더했다.

구현(B9i3c3)에서 정한 점(Registry 컨테이너 단위와 참조 struct `{}` — B9i3c3을 다시 나눴다. StructRefArray 원소 지우기·비우기와 원소 블록 소유 규칙은 B9i3c4):

- 준비 사본 `PreparedReferences`(Object/PreparedReferences.h)와 `PathTarget::WithReferences(stage)`: 텍스트 층은 컨테이너의 C++ 형식(`ObjectRefArray<T>`·`ObjectRefMap<K, T>`)을 모르므로 B9i2의 형식별 `ReplaceReferences`·`ReplaceMapReferences`를 직접 부를 수 없다. 그래서 시작 위치에 사본을 건 경로 연산이 ObjectRefArray·ObjectRefMap 끝 지점(원소·항목 포함)에 닿으면 객체 대신 사본을 읽고 바꾼다(생성 thunk `PathStagedReferenceArray`·`PathStagedReferenceMap` — Object/GeneratedStagedReferenceAccess.h). 검증은 보통 경로 연산 그대로다(ReadOnly·대상 스키마 타입·생존·키 해석·넣기 준비·원소 수 한도, C++ 대상 타입은 `CheckWeakTarget(NativeTypeKey<T>)`). 처음 닿는 연산이 컨테이너를 묶는다: 배열은 handle 목록 복사, Map은 컨테이너 allocator로 깊은 복사(게시의 무할당 교환이 같은 allocator를 요구한다). 객체는 읽기 Borrow로만 보므로 변경 표지를 올리지 않고, 게시된 객체는 복사를 encode 고정 아래 한다. 사본을 건 연산의 끝이 그 밖이거나 시작 위치가 분리된 값이면 InvalidArgument다. UE 대응: `FArrayProperty::ImportText_Internal`이 setter가 있는 배열을 임시 배열(`TempArrayStorage`)에 읽은 뒤 `SetValue_InContainer`로 한 번에 넣는 것과 같은 모양이다(UE 5.8 CoreUObject/Private/UObject/PropertyArray.cpp:1121-1149). UE에는 간선 장벽·관찰자 기록이 없다.
- 게시: `PreparePublish`(구간 밖 — 배열은 컨테이너 allocator의 `PreparedReferenceArray`, Map은 사본 그대로)가 새 handle 목록 `Current()`를 만든다. 간선 변경은 묶을 때의 내용 `Previous()`의 원소마다 {원소, null}, `Current()`의 원소마다 {null, 원소}다 — 그대로 남는 원소는 검사합과 관찰자 집계에서 상쇄된다(B9i2 규칙). 새 대상의 재확인 기대 타입은 컨테이너의 C++ 대상 타입(`TargetType()`)이다. 구간 안 `Publish(batch)`가 형식별 함수로 내용을 맞바꾸고, 옛 버퍼·옛 Map은 사본이 받아 묶음이 소멸할 때(구간 밖) 반환한다. 묶을 때의 내용이 게시 때도 그대로임은 변경 표지가 보증한다(리플렉션 쓰기·Registry 참조 변경이 표지를 올린다 — Prepare 뒤 컨테이너를 바꾸면 Busy). Publish 1단계는 사본을 건 원소 수 읽기로 owner 생존과 같은 컨테이너인지 다시 확인한다(Discard된 owner는 StaleHandle).
- staged 대상: 사본 게시가 트랜잭션의 `AssignReferences`·`AssignMapReferences`다(Map은 키 사본을 컨테이너 allocator로 만든다 — 실패하면 컨테이너는 그대로이고 호출자의 rollback이 원자성을 준다).
- 준비 단위 판정: ObjectRefArray·ObjectRefMap 필드·멤버(통째·원소·항목 — 끝 단계)는 컨테이너 단위이고 단위 경로는 컨테이너 경로(선택자 없음)다. 컨테이너보다 깊은 경로는 없다(원소가 참조). 대입은 값 단위와 같은 종류별 적용을 사본에 한다: 통째 목록·항목 목록(비우고 차례로 넣기)·빈 값(비우기), 원소·항목 쓰기(같은 대상이면 무동작), Erase(원소 지우기·항목 지우기 — 없는 키는 InvalidValue). override 경로는 컨테이너 필드 경로다. 사본을 바꾸지 않은 단위는 게시하지 않는다.
- 결과: `PublishedAssignments::ContainerCount`·`ContainerPath`·`OldReferences`(게시 전 handle — Map은 키 없이 항목 순서, 고정하지 않는다).
- 참조 struct `{}`: 참조를 담은 struct 자리(인라인 struct 필드·멤버, 정적 배열·StructRefArray의 struct 원소)는 통째로 떼어 낼 수 없으므로 멤버마다 기존 단위로 나눈다 — 값 멤버는 값 단위의 `ResetToDefault`, ObjectRef 멤버와 ObjectRef 정적 배열 원소는 null 참조 단위, ObjectRefArray·ObjectRefMap 멤버는 컨테이너 단위의 비우기, 참조 struct 멤버와 그 정적 배열 원소는 다시 나눈다. StructRefArray 원소 `{}`도 원소를 지우고 넣지 않고 제자리 멤버마다 되돌린다(원소 수·index가 바뀌지 않는다). 같은 참조 위치의 단위는 하나다: 뒤 대입(`mixed={}` 뒤 `mixed.link=/t`)은 그 단위의 새 대상을 바꾸고 같은-값 판정은 그 단위의 새 대상과 한다. ReadOnly 멤버(staged 대상 제외)는 값 멤버면 진단 ReadOnly, 참조가 이미 null이면 무동작이다. override 경로는 그 struct 경로 하나다. StructRefArray 멤버는 Unsupported였고 B9i3c4가 비우기로 열었다.
- 정적 배열 struct 원소 `{}`(값 단위 안 — B9i3c1의 Unsupported를 풀었다): 원소 단위 Detach를 더하지 않고, 상자 안에서 원소 struct의 멤버마다 떼어 기본값으로 바꿔 되돌린다(`pair[0]={}`).
- 진단 모으기: 멤버마다 나누는 적용은 그 대입의 진단만 보고 멈춘다(앞 대입의 진단이 뒤 대입의 진단 모으기를 막지 않는다).
- 남은 일(B9i3c4 — 아래 "구현(B9i3c4)에서 정한 점"에서 했다): StructRefArray 원소 지우기(Erase `items[i]`)·비우기(`items=`)와 원소 블록 소유 규칙(지운 블록은 구간 밖에서 소멸, 지운 원소의 참조는 간선 변경 {참조, null}), 같은 묶음 안 index 이동(원래 index로 옮겨 단위 경로를 정하고, 지운 원소 안의 단위는 버린다), staged 대상의 방법(트랜잭션 API는 통째 `AssignElements`뿐), 참조 struct `{}` 안의 StructRefArray 멤버. staged 대상에서 같은 트랜잭션의 공개 전 객체를 새 대상으로 대입하면 고정(`TryPin`)이 실패해 진단 InvalidValue다(공개 전 객체는 GC 대상이 아니므로 고정 규칙을 staged에 맞게 정한다).
- 시험: ReflectionText `TextAssign_ContainerUnitsPublishWithValues`(통째·원소·항목 대입과 관찰자 기록, 옛 handle)·`TextAssign_ContainerUnitFailuresChangeNothing`(범위 밖·없는 키 진단, Prepare 뒤 컨테이너 변경 Busy, 대상 고정의 GC 회수 방지, 대상 Discard면 StaleHandle, staged 대상)·`TextAssign_ReferenceStructResetSplitsIntoUnits`(참조 struct·StructRefArray 원소·정적 배열 원소 `{}`, 같은 참조 위치 한 단위, 관찰자 기록 한 번). fixture `AssignHolder`에 `group`(ObjectRefArray)·`named`(ObjectRefMap<String>)·`bundle`(값·ObjectRef·ObjectRefArray를 담은 참조 struct `AssignBundle`)을 더했다.

구현(B9i3c4)에서 정한 점(StructRefArray 원소 지우기·비우기 — B9i3c3의 남은 일):

- 준비물 `PreparedStructElements`(Object/PreparedStructElements.h)와 `PathPrepareStructElements(registry, access, target, path, out)`: 텍스트 층은 원소 struct의 C++ 형식을 모르므로 경로 끝의 StructRefArray(선택자 없음)를 원소 수 읽기(Length) 연산으로 찾아 타입 없는 저장소(`StructRefArrayStorage`)에 묶는다(생성 thunk가 `LocatesElements`면 원소 수 대신 묶는다 — 객체는 읽기 Borrow, 변경 표지를 올리지 않는다). 준비물은 지금 index → 묶을 때 index 표(`kept`, 오름차순)만 바꾸고(`RemoveAt`·`Clear` — 무할당) 원소 블록은 게시 때까지 그대로다. 끝이 값 struct 배열이면 InvalidArgument(InvalidValue), 분리된 값·사본을 건 시작 위치는 InvalidArgument다. 원소 trace는 등록 struct의 실행 정보(`AcquireStructByNative` — B9의 관찰자 원소 제거와 같은 규칙)로 얻어 lease를 쥔다.
- 원소 블록 소유 규칙: 게시 직전(구간 밖) 같은 경로로 다시 묶어 owner 생존·같은 배열·배열 변경 계수(`StructRefArrayStorage::revision`, 다르면 Busy)를 확인하고 지울 원소 안의 참조를 encode 고정 아래 trace로 모은다(`RemovedReferences` — 세고 잡은 뒤 담는다). 간선 변경은 그 참조마다 {참조, null}이다. `PreparePublish`가 떼어 낼 블록 목록을 잡고, 구간 안 `Publish(batch)`가 지울 블록을 목록으로 옮기며 trace로 검사합을 빼고(`NoteBatchRemoved` — End의 선언·게시 대조) 남은 블록 포인터를 앞으로 당긴다(색인 재할당 없음, revision 증가 — 무할당·무실패, 위반은 Fatal). 떼어 낸 블록은 End 뒤 `ReleaseRemoved`가 역순으로 소멸·반환한다(원소 소멸자·해제 콜백은 구간 밖). 삭제 장벽은 없다(live `RemoveElementAt`과 같다). Registry 쪽은 새 API 없이 `PreparedStructElements`를 ObjectRegistry·ConstructionContext의 friend로 둔다(ObjectRegistry.h 1000행 한도 — 선언 2행).
- 같은 묶음 안 index 이동: 다른 단위(값·참조 단위)는 원소를 묶을 때 index로 가리킨다. 대입 경로를 해석한 뒤 같은 배열의 원소 지우기 단위가 있으면 원소 index를 지금 index에서 묶을 때 index로 옮기고(지금 원소 수 밖이면 진단 OutOfRange), 같은 경로 두 번 검사·단위 경로·override도 옮긴 경로로 한다 — 그래서 `--erase items[0]`을 두 번 쓰면 앞 두 원소를 지운다. 원소를 지우거나 비우면 그 원소 안의 값·참조 단위를 버린다(그 원소의 간선은 {참조, null}로 선언되므로 어긋나지 않는다 — 버린 참조 단위의 대상 고정은 Publish까지 남는다). 게시 순서는 값 단위 → 참조 단위 → 컨테이너 → 원소 압축이다(앞 단위는 압축 전 index로 자리를 찾았다).
- 대입: `--erase items[i]`는 원소 지우기(없는 원소는 OutOfRange), `items=`(빈 값)는 비우기(이미 비었으면 무동작 — override는 넣는다, ReadOnly는 넣지 않는다), 그 밖의 통째 값·index 없는 지우기는 InvalidValue다. ReadOnly(staged 대상 제외)는 진단 ReadOnly다. override 경로는 배열 필드 경로다. 지운 원소가 없는 단위는 게시하지 않는다. 지운 원소는 `PublishedAssignments`에 남기지 않는다(옛 내용은 게시 뒤 소멸 — Undo는 B9i4 이후 필요해지면 정한다).
- 참조 struct `{}` 안의 StructRefArray 멤버는 같은 단위의 비우기다(`bundle={}` → `bundle.parts` 비우기).
- staged 대상: 트랜잭션의 `AssignElements`(통째 기본 원소)는 원소 내용을 잃으므로 쓰지 않고, `PreparedStructElements::Publish()`가 트랜잭션 문맥(`CheckStagedWrite`·owner·Reserved 규칙 `CheckContainerOwnerLocked`)으로 같은 압축을 하고 떼어 낸 원소를 처리 표시 아래 잠금 밖에서 소멸한다(`AssignElements`와 같은 규칙, 관찰자 기록 없음 — Commit이 trace로 센다). 실패하면 배열은 그대로이고 호출자의 rollback이 원자성을 준다.
- staged 고정 규칙: staged 대상의 새 Hard·Weak 대상이 `TryPin`에 실패해도 그 트랜잭션의 `AcquireType`이 되면(같은 트랜잭션의 공개 전 객체) 고정하지 않고 받는다 — 공개 전 객체는 GC 대상이 아니고, 게시의 staged 쓰기가 트랜잭션 규칙(이 트랜잭션의 Reserved)으로 다시 확인한다. 게시된 객체 대상에서는 그대로 진단 InvalidValue다.
- 시험: ReflectionText `TextAssign_ElementRemovalMovesIndicesAndRecordsObserver`(지우기 뒤 지금 index의 값·참조 대입, 지운 원소 안 단위 버림, 관찰자 기록 한 번)·`TextAssign_ElementClearAndStructResetEmptyArrays`(비운 배열·범위 밖·index 없는 지우기 진단, 같은 경로 문자열 지우기 두 번, `bundle={}`의 parts 비우기, 빈 배열 비우기 무동작)·`TextAssign_ElementRemovalFailuresChangeNothing`(Prepare 뒤 배열 변경 Busy, 할당 실패 주입, owner Discard StaleHandle)·`TextAssign_StagedElementRemovalAndPendingTargets`(staged 압축, 같은 트랜잭션의 공개 전 대상). 대입 시험의 공용 준비는 `Tests/TextAssignTestSupport.h`로 옮겼다. fixture `AssignBundle`에 `parts`(StructRefArray<AssignMixed>)를 더했다.

구현(B9i4)에서 정한 점(JSON export·import — 10.5절):

- API(`<ReflectionText/TextJson.h>`): `ExportJson(const AssignmentTarget&, JsonWriter&, const TextCodecOptions&) -> Result<void>`·`ImportJson(JsonValue, const AssignmentTarget&, const TextCodecOptions&, TextDiagnostics&) -> Result<PreparedAssignments>`. 스펙의 "대상"은 대입 묶음의 `AssignmentTarget`(Live·Staged·Value)을 그대로 쓴다. export는 객체 하나를 다 쓰고 `Finish`는 호출자가 한다(더 큰 문서 안에 넣을 수 있게). export는 진단 없이 Result 오류만 낸다(쓸 수 없는 값은 Unsupported — 명령행 FormatTextScalar와 같다).
- 키 열거 `PathReadKeys(registry, access, target, path, Array<FieldValue>& out)`(ObjectRuntime — 새 경로 연산 `ReadKeys`): 경로 연산에 Map·Set의 키를 얻는 길이 없어 더했다(UE 5.8은 `FScriptMapHelper` 반복자로 Map을 순회해 JSON 객체를 쓴다 — JsonObjectConverter.cpp:194-195). 읽기 Borrow + encode 고정 아래 모든 키를 새 목록에 복사하고 owner를 다시 확인한 뒤 out과 바꾼다(실패하면 out 그대로). ObjectRefMap도 같다. Map 값은 key 경로의 PathRead로 읽는다.
- 참조 배열 읽기 `PathReadReferences(registry, access, target, path, Array<ObjectHandle>& out)`(2026-12-22 — 새 경로 연산 `ReadReferences`, UiToolkit 53.7.4절 6항 a의 요청): ObjectRefArray 필드·멤버의 원소를 순서대로 한 번에 읽는다. 원소마다 PathRead를 부르면 경로 해석·lease·고정을 원소 수만큼 되풀이한다(1만 원소에 Debug 약 20 ms — UE는 `FScriptArrayHelper`로 배열을 한 번 풀고 원소를 바로 읽는다). 고정·owner 재확인·실패 시 out 불변 규칙은 PathReadKeys와 같고, null 원소는 `ObjectHandle{}`다. 준비 사본(`WithReferences`)이 걸리면 사본의 원소다. 고정은 게시된 객체만 지키므로(사본과 staged 배열은 out의 할당 콜백이 바꿀 수 있다) 자리를 잡은 뒤에 원소를 본다. 오류: index·key가 있으면 InvalidArgument(IndexNotAllowed), ObjectRefArray가 아니면 TypeMismatch(NotArray). 참조 정적 배열은 원소마다 읽는다.
- export 순회: 등록 스키마의 `fields` 순서(MetaCompiler가 낸 순서 — 클래스는 선언 순서와 다를 수 있다. 결정적이므로 왕복·차이 비교에는 지장이 없다), 출력 제외는 경로 단계 플래그 합(`TextSlot::flags` 규칙)으로 필드마다 본다. 배열 원소 수는 Array·ObjectRefArray·StructRefArray가 PathCount, StaticArray는 N이다. Optional<struct>는 `PathIsOptionalSet`, 단일 값 Optional은 `present`로 null을 쓴다. null 판정: Hard·Weak handle null, Soft는 AssetId 0이고 경로가 빈 것, ClassRef는 0. Flags enum은 명령행 표기 `A+B`를 나눈 배열이고, 실수 비유한 값은 명령행과 같은 소문자 문자열이다. Map 키는 명령행 키 텍스트(`FormatTextScalar`)다. 경로가 17단계를 넘는 스키마는 Unsupported다.
- import는 대입 묶음 위에 있다: JSON을 스키마와 함께 따라가며 struct(최상위 포함)는 멤버마다 내려가고, 그 밖의 자리는 미리 읽은 값(`TextValue`)을 실은 대입 하나로 묶음에 넣는다(내부 `ProcessResolvedAssignment` — 명령행 대입과 같은 준비 단위·ReadOnly·같은 값 무동작·참조 고정·override 경로·같은 경로 두 번 규칙). 그래서 원자성·Touches·Append·Publish가 명령행과 같다. 펼침: Optional null은 Unset, Optional<struct>는 `opt={}` 뒤 멤버 병합, struct 원소 Array는 `a=` 뒤 원소마다 `a[i]={}`와 멤버 병합, StaticArray<struct>는 원소마다 `a[i]={}`와 멤버 병합, ObjectRef 정적 배열은 원소마다 `a[i]=v`(통째 값 단위가 없다 — 원소마다 참조 단위), struct 값 Map(Replace)은 `m=` 뒤 항목마다 `m[k]={}`와 멤버 병합, 단일 값 Map(Replace)·Array·StaticArray·Set은 통째 값 대입 하나다. MergeByKey는 단일 값 항목이 `m[k]=v`, struct 값 항목은 준비 상태에 키가 있으면 멤버 병합만, 없으면 `m[k]={}` 뒤 병합이다(준비 상태 판정은 아래 "B9i 묶음 리뷰 반영에서 정한 점"). Map 하나의 병합은 옵션 `mapMerge`가 MergeByKey이거나 그 필드에 `TextMapMergeByKey` 플래그가 있으면 키별이다(플래그는 그 필드만 — 값 struct 안의 Map은 자기 플래그를 본다, 플래그를 끄는 옵션은 없다 — AssetSystem 10.3.1절, UE ini의 `*TextureLODGroups=Group` 배열 키 병합 선언과 같은 구조). `{}` 대입이 진단을 남기면 그 struct의 멤버는 보지 않는다.
- JSON 값 읽기(10.4절 표): bool은 JSON true·false만, 정수·실수는 JSON 수의 원문 토큰(`RawNumber`)을 명령행 해석(`ParseTextScalar` — 정수는 정규 10진, float는 단정도로 직접 읽어 이중 반올림 없음)으로 읽고 실수는 문자열 `"nan"`·`"inf"`·`"-inf"`만 더 받는다(숫자 문자열 `"1"`은 InvalidValue). enum·Guid·AssetId·Digest256·String·Name은 문자열, Flags enum은 이름 배열(이어 붙여 `A+B`로 해석 — 원소가 비거나 `+`·`|`를 담으면 InvalidValue), 참조·Soft·ClassRef는 문자열이나 null이다(명령행처럼 문자열 `"none"`도 null — 참조 null 전용 예약어). Map 키는 객체 키 텍스트를 키 형식의 명령행 해석으로 읽고, Set 원소·Map 키 중복은 명령행 목록과 같은 판정(`KeySet` — Name은 pool 비교, enum은 정규 이름)으로 DuplicateKey다.
- 엄격성과 위치: 객체 키는 필드 도구 이름을 대소문자 무시로 맞추고, 모르는 키는 UnknownProperty(경로 텍스트 = 부모 경로 + `.` + 키), 대소문자만 다른 두 번째 키는 DuplicateKey다. 입력 제외는 ExcludedProperty(용도 판정은 필드마다 단계 플래그 합으로 — 명령행 경로와 같다). JSON 종류 불일치는 InvalidValue다. 진단 위치는 그 JSON 값의 `JsonValue::Position()`(배열 원소는 원소 위치), path는 `FormatPropertyPath`의 경로 텍스트다(쓰지 못하는 key면 빈 텍스트).
- 한도: `maxJsonDepth`는 import가 들어가는 JSON 객체·배열 중첩(Flags 이름 배열 포함)이고 넘으면 CapacityExceeded, `maxInputBytes`는 객체 키·Map 키·문자열·숫자 토큰 byte 누계(null은 `none` 4 byte, Flags 이름 배열은 이름 byte만)에 import가 만드는 대입마다 1 byte를 더한 것이고(리뷰 반영 — 아래) 넘으면 CapacityExceeded, `maxElements`는 JSON 배열·객체 하나의 원소·멤버 수이고 넘으면 진단 OutOfRange다(배열·Map은 필드 MaxElements·StaticArray N과 함께 — 명령행 `CheckElementCount`를 공유한다). Report 용도의 import는 InvalidArgument다.
- 한계(대입 묶음이 아직 못 하는 일): 원소를 담은 StructRefArray JSON 배열은 진단 Unsupported였다(B9i5가 원소 추가로 풀었다). InstancedStruct·Text는 그 종류를 더하는 B9j·B9l이 JSON 표기를 더한다(`_structType`). Opaque 필드는 export Unsupported·import 진단 Unsupported다. `asset-info`의 `<경로>=<값>` 줄 출력(10.4절)과 A2 표기 시나리오는 B9i4 범위 밖으로 남겼다(A2가 맡는다 — 20절) — 그 왕복은 JSON 경로(export → 같은 객체 import, ReadOnly·Deprecated ClassRef 같은 값 무동작)로 시험했다.
- 함께 고친 곳: 10.4절 표의 `a[i]={}`(i = 길이면 끝에 기본 원소 추가)가 B9i3c1 구현에서 빠져 있었다(늘 지우고 넣어 i = 길이는 OutOfRange). 값 단위 적용이 원소 수를 읽어 i = 길이면 PathInsertElement만 하도록 고쳤다(JSON의 struct 원소 펼침이 이것을 쓴다).
- 공용화: 명령행 목록의 키 중복 판정(`KeySet`)·원소 수 검사(`CheckElementCount`)·스키마 범위(`SchemaScope`)·key wire(`AppendValueKeyWire`)를 ReflectionText 내부 공용으로 옮겼다(동작 불변). 대입 묶음 시작은 `BeginAssignments`로 나눠 `PrepareAssignments`와 `ImportJson`이 함께 쓴다.
- 시험: ReflectionText `TextJson_RoundTripsEveryKindInOrder`(TextHolder 모든 종류 — float 0.1 단정도 표기, uint64·int64 경계, Map·Set 삽입 순서, Flags 배열, null 참조, 같은 객체 재입력, staged 객체 import 뒤 같은 텍스트)·`TextJson_ImportMergesStructsAndReplacesContainers`(struct 병합·컨테이너 교체·Optional null·struct 원소 배열·정적 배열 struct·MergeByKey)·`TextJson_StrictDiagnosticsCarryJsonPositions`(대소문자 중복 키·모르는 키·종류 불일치·ReadOnly·Deprecated 클래스·원소 형식의 line·column과 경로, Deprecated 클래스 같은 값 재입력 무동작)·`TextJson_UseExclusionAndHiddenEnumerators`(Edit·Copy·TryoutCopy·Report 출력, 입력 제외·Report 입력, 숨김 열거자)·`TextJson_LimitsTargetsAndReadKeys`(깊이·입력 byte·원소 수 한도, struct 값 대상, staged ReadOnly, resolver 참조와 StructRefArray 원소, PathReadKeys 순서·오류).

B9i 묶음 리뷰 반영에서 정한 점(B9i3c0–c4·B9i4 리뷰의 중간 5·낮음 6):

- Append 실패는 종류와 무관하게 묶음을 실패로 표시한다: 진단뿐 아니라 호출 오류(OutOfMemory·Busy 등)도 그 뒤 Append·Publish를 InvalidArgument로 막는다. 값 단위 적용은 상자를 고친 뒤 실패할 수 있어(목록 대입의 비우기 뒤 넣기, 멤버마다 리셋) 반쯤 적용된 사본이 게시되면 안 되기 때문이다.
- 같은 값 무동작을 통째 값으로 넓혔다. 목록·항목 목록 대입(Array·StaticArray·Set·Map 통째)은 지금 내용과 원소·키·값을 순서대로 비교해 같으면 무동작이다(ReadOnly는 override 경로에서 빠지고, 그 밖은 override 경로에 넣는다). 그래서 Deprecated 클래스 ClassRef를 담은 Array·Set·Map의 같은 값 재대입도 받는다(20절 "Map 값 경로 쓰기 Deprecated" 결정).
- 값 단위의 ReadOnly 자리(staged 대상 제외)는 대입을 상자에 적용하되 override 경로에 넣지 않고 단위를 바뀐 것으로 치지 않으며, 그 자리를 단위의 대조 목록에 넣는다. 대조 자리는 경로가 처음 ReadOnly가 되는 필드·멤버 통째다(값 단위보다 위면 단위 통째 — 경로마다 하나라 서로 겹치지 않는다). 호출(PrepareAssignments·Append·ImportJson) 끝에 대조 자리마다 상자 값과 대상의 지금 값을 스키마를 따라 깊게 비교하고(단일 값은 SameValue — 실수는 bit, Optional<struct>는 set 여부, 배열은 원소 수와 원소, Map·Set은 삽입 순서의 키와 값, Opaque는 늘 다르다), 다르면 그 자리에 처음 닿은 대입 위치로 진단 ReadOnly를 남긴다. 그래서 `opt={}` 뒤 `opt.x=5`, `a=` 뒤 `a[i]={}`와 멤버 대입처럼 여러 대입이 함께 지금 값을 다시 만드는 왕복(export → 같은 객체 import, 10.1·10.4절)은 무동작이고, ReadOnly 진단은 대입 순서가 아니라 호출 끝에 단위 순서로 나온다. 깊은 비교는 새 값 연산(MetaCompiler 생성 같음 연산) 대신 경로 연산(PathRead·PathCount·PathReadKeys·PathIsOptionalSet)으로 했다 — 생성 코드를 늘리지 않고 export와 같은 순회를 쓴다. 상자의 ReadOnly 쓰기는 ObjectRuntime `DetachedValue::AcceptReadOnlyWrites`(새 API — staged 상자 표시 `IsFromStaged`를 `AcceptsReadOnlyWrites`로 바꿨다)로 연다. 강한 참조 자리(참조·컨테이너 단위)와 참조 struct `{}`의 ReadOnly는 지금처럼 같은 값만 무동작이다.
- MergeByKey의 키 판정은 준비 상태를 본다(`PreparedContains`): 그 자리의 값 단위가 이미 있으면 상자를, 없으면 대상을 묻고, 준비 상태에서 닿을 수 없는 자리(unset Optional·범위 밖 index·없는 바깥 키)는 키가 없는 것이다. 그래서 live 배열이 비었거나 Optional이 unset이어도 호출 오류가 아니고, 같은 import가 바깥 struct를 리셋해 사라진 키는 `{}` 뒤 병합이다.
- 작업량: 같은 경로 두 번 검사는 경로의 SipHash(seed — Core `SipHash24Words`, 프로세스 seed) 색인이다. 해시는 SamePropertyPath의 같음과 맞춘다(Name key는 Core Name 규칙 — 소문자 base와 번호, None 동치는 한 값). JSON import는 대입마다 1 byte를 maxInputBytes에 청구해 `{}`·bool처럼 문자열 byte가 없는 값도 센다(작은 입력이 큰 작업을 만들지 않는다). 단위 찾기(AcquireUnit 등)의 선형 탐색은 단위 수에 비례하고 단위 수는 필드·멤버 수로 묶여 그대로 둔다.
- 컨테이너 게시가 그대로 남는 원소까지 다시 확인하는 점(Discard된 대상이 남은 ObjectRefArray·ObjectRefMap은 다른 원소 하나만 고쳐도 StaleHandle — live 원소 하나 쓰기보다 엄격하다)은 이번에 바꾸지 않았다. 대입 묶음 쪽 검사 목록만 줄이면 구간 안 `PublishBatchArray`·`PublishBatchMap`이 모든 새 원소를 다시 확인하는 Fatal 가드(`PublishBatchTarget`)에 걸린다. 남는 원소를 구간 안에서 무할당으로 가려 내는 ObjectRuntime 묶음 게시 변경이 필요해 20절에 남긴다(B9i5에서 고쳤다 — 아래 "구현(B9i5)에서 정한 점").
- 고정은 만든 단위를 기록한다: 지운 원소 안 단위를 버리거나 참조 단위의 새 대상이 바뀌면(참조 struct `{}`의 null 포함) 그 고정을 놓고, 게시하지 않는 단위(값이 같은 대입뿐)의 고정도 놓는다. 컨테이너 단위의 고정은 GC만 막는다 — 새 내용의 원소는 모두 따로 확인하고, 사본에서 다시 빠진 대상은 확인하지 않는다. 값 단위 안에서 뒤 대입이 덮어쓴 Weak 값의 고정은 남는다(단위가 게시되면 함께 확인한다 — 쓰이지 않는 대상의 Discard가 게시를 막을 수 있다).
- staged 대상의 공개 전 객체 예외(TryPin이 StaleHandle이어도 트랜잭션 AcquireType이 되면 받는다)는 Discard된 공개 객체도 통과시키고 게시 때 실패한다 — 원자성은 호출자의 트랜잭션 rollback이 준다(바꾸지 않았다).
- 함께 고친 곳: JSON Flags 이름 배열은 이름 byte만 청구한다(이어 붙이는 `+` 제외). 대소문자만 다른 두 번째 키(DuplicateKey)는 경로 깊이 한계에서도 바깥 경로로 진단한다. 헤더 주석(강한 참조를 받는 단위, Publish의 확인 대상, staged 게시 실패 시점)을 고쳤다.
- 시험: ReflectionText `TextAssign_AppendCallErrorPoisonsBatch`(할당 실패 지점마다 Append 뒤 Append·Publish 거부와 객체 불변)·`TextAssign_WholeValuesKeepSameValues`(ReadOnly 목록·항목 목록·정적 배열·unset Optional·Optional<struct>·struct 원소 배열의 같은 값, Deprecated ClassRef 목록·Set·Map, 다른 값의 ReadOnly 진단과 위치, Append의 호출 끝 대조)·`TextJson_ReadOnlyWholeValuesRoundTrip`(export → 같은 객체 import 무동작과 같은 텍스트, ReadOnly를 바꾸는 JSON)·`TextJson_MergeByKeySeesPreparedState`(live 빈 배열·unset Optional·같은 import에서 리셋된 키)·`TextAssign_SamePathCheckIsLinear`(고정 seed 비교 수, Name key 동치, JSON 대입 청구)·`TextAssign_DiscardedUnitPinsLeaveChecks`(null로 바뀐 참조 단위와 비운 컨테이너의 고정 대상이 Discard돼도 게시). fixture `AssignWholeHolder`·`AssignShelf`.

구현(B9i5)에서 정한 점(StructRefArray 원소 추가와 컨테이너 게시의 남는 원소 — 20절 B9i 남은 일 두 줄):

- 원소 추가 대입: `items[i]={}`의 i가 묶음 안 지금 원소 수(앞 대입이 지우고 더한 뒤)와 같으면 끝에 기본 원소를 더한다(10.4절 표의 `a[i]={}` 규칙을 StructRefArray에 넓혔다). 값은 `{}`만이고(그 밖은 InvalidValue), 배열이 ReadOnly(staged 대상 제외)면 진단 ReadOnly, 필드 MaxElements·원소 수 한도는 명령행 목록과 같은 `CheckElementCount`다. i가 지금 원소 수보다 크면 OutOfRange, 작으면 지금처럼 제자리 멤버 리셋이다. 끝 아닌 자리의 삽입은 없다(경로 표기에 삽입이 없다 — UE 5.8 `FArrayProperty::ImportText_Internal`도 텍스트 원소를 차례로 끝에 더한다, PropertyArray.cpp:1121-1149). override 경로는 배열 필드 경로다.
- 원소 블록 소유: `PreparedStructElements::Append`(ObjectRuntime)가 Prepare 때 원소 블록을 배열의 allocator로 할당·기본 생성하고 게시나 Reset까지 준비물이 소유한다. 추가 원소의 묶을 때 index는 묶을 때 원소 수 이상인 id다(`kept` 표 끝에 붙어 오름차순이 유지된다). 그래서 B9i3c4의 index 이동이 그대로 추가 원소에도 맞는다: 뒤 대입의 지금 index는 `MapElementIndices`가 id로 옮기고, 같은 경로 두 번 검사·override도 id 경로로 한다(더한 원소의 `{}` 두 번은 DuplicateAssignment이고, 더한 원소의 지우기도 그 추가와 같은 id 경로라 DuplicateAssignment다 — 같은 묶음에서 버리려면 비우기 `items=`다). 비우기로 버린 추가 원소는 배열에 들어가지 않고 게시 뒤(구간 밖) 소멸한다.
- 추가 원소 안 대입: 값·참조 단위를 따로 두지 않고 블록 자체를 사본으로 쓴다 — `PreparedStructElements::AddedTarget(id)`가 블록에서 시작하는 struct 값 경로 위치(`PathTarget::WithAddedElement`)를 주고 대입은 그 위에서 바로 적용한다(Apply의 unit 없는 규칙 — ReadOnly 멤버는 기본값과 같은 대입만 무동작, 다르면 진단 ReadOnly). struct 값 시작 위치는 강한 참조 쓰기가 Unsupported였지만 게시 전 블록에서는 경로 실행기의 대상 검증(생존·스키마 기대 타입 — staged 배열이면 그 트랜잭션 규칙, 같은 트랜잭션의 공개 전 객체 포함) 뒤 `PathCursor::WriteAddedReference`가 정적 대상 타입을 대조하고 handle을 블록에 직접 쓴다(블록 밖 자리는 InvalidArgument). 새 대상은 지금처럼 고정하고, 고정 owner는 블록 주소다(그 원소를 지우거나 비우면 고정을 놓는다). JSON MergeByKey의 준비 상태 판정(`PreparedContains`)도 지금 index를 id로 옮겨 추가 원소 블록을 본다.
- 게시: 게시 직전 다시 묶기가 지운 원소의 참조(간선 {참조, null})와 남는 추가 원소 안의 참조(`AddedReferences` — 간선 {null, 참조}와 `BeginBatchPublish` 재확인 대상, 기대 타입은 쓸 때 대조했으므로 생존만)를 trace로 모은다. `PreparePublish`가 떼어 낼 블록 목록과, 게시 뒤 원소 수가 색인 용량을 넘으면 배열 allocator의 새 색인(Registry 성장 규칙 `GrownCapacity`, 모자라면 원소 수)을 할당한다 — 할당은 모두 구간 밖이다. 구간 안 `Publish(batch)`는 지울 블록을 목록으로 옮기고 남는 블록과 추가 블록을 차례로 놓는다(새 색인이면 옛 색인을 맞바꿔 두었다가 End 뒤 `ReleaseRemoved`가 반환한다). 추가 원소의 참조마다 trace로 `PublishBatchTarget`(재확인·삽입 장벽·검사합)을 부르므로 게시는 무할당·무실패이고, 선언 없이 들어간 대상은 Fatal이다. 묶을 때와 배열이 다르면(변경 계수·원소 수·용량) live는 Fatal(표지가 Begin에서 Busy로 먼저 막는다), staged는 Busy다. 게시 순서는 그대로 값 단위 → 참조 단위 → 컨테이너 → 원소 다시 짜기다.
- staged 대상: `PreparedStructElements::Publish()`가 트랜잭션 문맥에서 같은 다시 짜기를 한다(새 색인 할당은 잠금 전, 실패하면 배열 그대로). 추가 원소의 참조는 Commit의 staged 간선 검증(`ValidateStagedEdge` trace)이 검증하고 센다.
- 컨테이너 게시의 남는 원소(B9i 리뷰 L1): 계약은 "새로 들어오는 대상만 다시 확인하고 이미 게시된 간선은 확인하지 않는다"이다. 대입 묶음은 컨테이너 단위마다 묶을 때 내용과 새 내용의 handle 다중집합 차이만 선언한다(새로 들어오는 대상은 재확인과 {null, 대상}, 빠지는 대상은 {대상, null} — `PlanBatchPublish`, ReflectionText/Private/TextAssignPublishPlan.cpp). 그대로 남는 대상은 자리가 바뀌어도 선언·재확인하지 않는다. 구간 안 `PublishBatchArray`·`PublishBatchMap`은 새 원소를 지금처럼 재확인하되, 재확인에 실패한 원소는 컨테이너의 옛 내용에 있는지 찾아(무할당 — 배열은 옛 버퍼, Map은 옛 OrderedMap 값) 있으면 이미 게시된 간선으로 받고(장벽 없이 검사합만), 없으면 지금처럼 Fatal이다(`PublishBatchTarget`의 retained 인자). 근거: 남는 대상의 간선은 이미 owner의 그래프에 있고 묶음이 그 간선을 새로 만들지 않으므로, live 원소 하나 쓰기(`SetReferenceAt` — 다른 원소를 보지 않는다)와 같은 엄격성이면 충분하다. 다른 원소가 Discard된 대상을 가리켜도 게시가 StaleHandle로 막히지 않는다. 구간 안 비용은 새 원소 수에 비례하고, 재확인에 실패하는(죽은 대상이 남은) 원소마다 옛 내용을 한 번 훑는다. 관찰자 기록도 차이만이라 남는 간선은 기록되지 않는다(전에는 {원소, null}·{null, 원소}가 검사합에서 상쇄됐다).
- JSON import: 원소를 담은 StructRefArray JSON 배열의 Unsupported를 풀었다 — 다른 struct 원소 Array와 같이 `items=`(비우기) 뒤 원소마다 `items[i]={}`(추가)와 멤버 병합이다. 그래서 export → 같은 객체 import 왕복은 원소를 지우고 다시 더한다(같은 값이어도 원소 블록이 바뀐다). 원소 안 ReadOnly 멤버가 기본값이 아니면 그 왕복은 진단 ReadOnly다(추가 원소의 ReadOnly 멤버는 기본값과 같은 대입만 받는다 — 값 단위의 호출 끝 대조는 추가 원소에 넓히지 않았다).
- 시험: ReflectionText `TextAssign_ElementAppendPublishesAndRecordsObserver`(추가 원소의 값·참조 대입, 게시 전 객체 불변, 관찰자 기록, 범위 밖·두 번·추가 원소 지우기·값 진단)·`TextAssign_ElementAppendMixesWithRemovals`(지우기와 추가가 섞인 index 이동, 비우기로 버린 추가 원소의 참조 미기록과 비운 뒤 다시 추가)·`TextAssign_ElementAppendFailuresChangeNothing`(블록·참조 목록·새 색인 할당 실패 지점마다 OutOfMemory와 객체·관찰자 불변)·`TextAssign_StagedElementAppend`(staged 추가와 같은 트랜잭션의 공개 전 대상, Commit)·`TextAssign_ContainerPublishSkipsRetainedTargets`(Discard된 대상이 남은 ObjectRefArray·ObjectRefMap·StructRefArray의 다른 원소 변경·원소 추가 게시와 차이만의 관찰자 기록 — L1 회귀).

### 10.3 참조 resolver

```cpp
enum class TextReferenceKind : uint8 { Hard, Weak, Soft };
class TextReferenceResolver {
public:
    // Hard·Weak: 같은 Registry의 살아 있는 handle. Soft: AssetId와 객체 경로만(로드하지 않는다 — AS 6.2절).
    virtual Result<ResolvedReference> Resolve(StringView text, TypeId expected, TextReferenceKind) noexcept = 0;
    // handle·Soft → 논리 경로. 실패하면 codec이 36자 AssetId로 대신 쓴다.
    virtual Result<void> Format(const ReferenceValue&, StringBuilder<>& out) noexcept = 0;
};
```

- 호출 시점: Prepare·Append 안에서만, Borrow·encode 고정을 쥐지 않은 상태에서 부른다. 해석한 Hard·Weak 대상은 곧바로 고정한다(10.2절). Hard 해석이 대상 패키지 로드를 일으켜도 묶음 원자성과 무관하다.
- 실패는 진단 `Unresolved`로 옮긴다. resolver가 없으면 `none`과 36자 AssetId(빈 객체 경로 Soft)만 받고 non-null Hard·Weak는 `Unsupported`다.
- A1·A2가 논리 경로·AssetId로 구현한다.

### 10.4 표기

명령행 escape 표(codec 전체에 하나): 목록 구분자 `,`, 목록 안 `\,`·`\;`, Map 항목은 **처음 나오는 escape되지 않은 `:`에서 나눈다**(키 안의 `:`만 `\:` — 값 안의 `C:\x`는 escape 없이 쓴다), 경로 key 따옴표 안은 UE `ParseQuotedString`의 escape 가운데 `\\`·`\"`·`\n`·`\r`·`\t`(그 밖의 `\x`는 오류 — 1.5절, 사용자 결정 2026-11-16). 따옴표 밖의 그 밖의 `\`는 글자 그대로다(AS 13절 597행 규칙을 넓힌다). 대입 `<경로>=<값>`은 `[...]`와 따옴표 밖의 첫 `=`에서 나눈다(String 키 `a=b`는 key 따옴표로 쓴다 — 1.5절).

| 종류 | 명령행 | JSON |
|---|---|---|
| bool | `on`·`off`·`true`·`false`(출력 `true`·`false`) | true·false |
| 정수 8종 | 10진, 범위 검사 | 정수(int64·uint64 그대로 — Json 파서가 보존) |
| 실수 | 10진, 출력 최단 왕복, `nan`·`inf`·`-inf` | 수(float는 `JsonWriter::Float`), 비유한은 문자열 `"nan"`·`"inf"`·`"-inf"` |
| enum | 도구 이름(접두 선택, 대소문자 무시) | 같은 문자열 |
| Flags enum | `A+B`(입력은 `A|B`도 받는다), 0은 빈 값 | 이름 배열 `["A","B"]` |
| Guid·AssetId | 36자 소문자 | 문자열 |
| Digest256 | 64자 소문자 16진 | 문자열 |
| String | 그대로 | 문자열 |
| Name | 그대로(NFC로 정규화 후 intern), None 출력 `None` | 문자열 |
| ObjectRef·WeakObjectRef·Soft | resolver, null은 `none` | 문자열·null |
| ClassRef | 타입 도구 이름·TypeId, null은 `none` | 문자열·null |
| Array·StaticArray·Set | 쉼표 목록(빈 값 = 빈 배열) | 배열 |
| `Array<uint8>`(가변 바이트 배열 — 24절, CurveData CV4) | RFC 4648 Base64 하나(빈 값 = 빈 배열), 원소는 `a[i]=v` | Base64 문자열 |
| Map | `k:v` 쉼표 목록 | 객체(키 텍스트 표기, 삽입 순서) |
| Optional | 대입 종류 Unset(`--unset=<경로 목록>`), set은 내부 표기, struct 내부는 `opt={}` | null = unset |
| struct | 경로 대입 `<f>.<m>=v`, 기본값으로 `<f>={}` | 객체(키 = 필드 도구 이름) |
| struct 원소 컨테이너 | `a=`(비움), `a[i]={}`(i = 길이면 끝에 기본 원소 추가, 작으면 기본값으로 초기화), `m[k]={}`(기본값 삽입·초기화), 이어서 멤버 경로 | 배열·객체 |
| InstancedStruct | `<f>=<타입 도구 이름>`(형 바꾸기, 기본값), `<f>.<m>=v`, 비움은 `none` | `{"_structType": "<타입 도구 이름>", …}`, 비어 있음은 null(입력은 `{}`도 받는다) |
| Text | Invariant 원문(명령행은 Invariant만 — 사용자 결정 U7) | 문자열 = Invariant, 객체 `{"id","revision","source"}` = Localized, 객체 `{"key","source"}` = 코드 문구(CodeLiteral — 현지화 LZ1d), 조합 문구는 `{"format","args"}` 등 이력 객체(Localization 4.9절 LZ17), null = 비어 있음 |

- 명령행 대입 종류: `<경로>=<값>`(Set), `--unset=<경로 목록>`(Optional unset), `--erase=<경로 목록>`(Map 키·Set 원소 제거 — `Downscale.perPlatform[Android]`). 목록 옵션이라 "같은 옵션 두 번"에 걸리지 않는다. AS 13절 문법을 함께 고친다(21절).
- `none`은 참조·ClassRef·InstancedStruct의 null 전용이다. 논리 경로(`/`로 시작)·36자 AssetId·타입 도구 이름(`none` 예약)과 겹치지 않는다. enum 열거자 `None`·Name `None`과는 종류가 달라 모호하지 않다.
- JSON 객체 키는 필드 도구 이름이고 대소문자 무시로 맞춘다(경로 규칙 — RF 647행). 대소문자만 다른 두 키는 `DuplicateKey`다. 모르는 키는 `UnknownProperty`다(UE는 strict 모드에서도 모르는 키를 허용한다 — 18.10절).
- JSON import 의미(기존 값 위에 읽을 때):

| 종류 | 의미 |
|---|---|
| struct | 멤버 재귀 병합(없는 키는 지금 값 유지 — 누락 = 기준과 같은 뜻) |
| Array·StaticArray·Set·Optional·InstancedStruct·Text | 통째 교체 |
| Map | 기본 통째 교체. 옵션 `mapMerge = MergeByKey`면 JSON에 있는 키만 병합(struct 값은 재귀 병합)하고 없는 키는 유지한다 |

- A4 TargetProfile의 프로젝트 재정의(AS 301행)가 그룹 단위 덮기를 원하면 `OrderedMap<TextureGroup, LODGroup>` 모델과 `MergeByKey`를 쓴다(UE는 `*TextureLODGroups=Group` 배열 키 병합 — A4가 고른다).
- **`asset-info` 출력**: 기본은 Edit 용도의 `<경로>=<값>` 줄이다. 그 출력을 그대로 `asset-set`에 넣으면 값이 보존된다(값 보존 왕복 — ReadOnly 줄은 값이 같아 무동작이다, 10.1절). 다만 재입력한 대입은 값이 같아도 override 경로로 기록되므로(10.2절), 출력 재입력이 A5 뒤 기본값 전파를 끊는 문제는 A5가 기준 차이 출력과 함께 정한다(20절 열린 문제). struct 원소 컨테이너는 위 표의 `a=`·`a[i]={}`·`m[k]={}`·멤버 줄로 펼친다. `--json`은 ExportJson, `--all`은 Report 용도다.
  - 줄 출력 세부(A2c3a `ExportLines` — ReflectionText/TextLines.h): 필드는 등록 스키마의 `fields` 순서(export 순회와 같다 — 선언 순서와 다를 수 있다), Map 항목·Set 원소는 삽입 순서다. struct 원소 StaticArray는 비우기·`{}` 줄 없이 원소마다 멤버 줄이고, InstancedStruct 원소 Array·값 Map은 `a=` 뒤 `a[i]=<타입>`(`m[k]=<타입>`)과 멤버 줄이다. 강한 참조(ObjectRef) 원소의 StaticArray는 원소마다 `a[i]=v` 줄이다 — 대입 묶음에서 그 정적 배열 통째는 준비 단위가 없고 원소 자리가 참조 단위라서다(B9i 준비 단위). 줄바꿈(`\n`·`\r`)이 든 값 텍스트(String 값, 단일 값 Map의 String 키)는 줄로 쓸 수 없어 Unsupported다(`--json`을 쓴다 — 경로 key의 줄바꿈은 경로 표기가 `\n`으로 escape한다). Localized Text·resolver가 쓰지 못한 참조·이름 없는 enum 값·Opaque 필드·도구 이름 없는 struct(수동 등록)를 담은 InstancedStruct·경로 단계 상한(17)을 넘는 자리(C++ `Emplace`는 위치 깊이를 보지 않는다)도 Unsupported다. 숨김 열거자 값은 이름으로 쓰지만 그 줄의 재입력은 `HiddenEnumerator`로 거부된다(값 보존 왕복의 예외 — 입력 거부·출력 그대로는 위 숨김 열거자 규칙이다). InstancedStruct 뒤 멤버 경로는 대상 값의 지금 담긴 타입으로 쓴다(`FormatTextPath`가 문맥의 InstancedStruct resolver를 쓴다).
- 출력은 용도의 제외 플래그를 뺀 모든 필드다. 기준 차이 출력은 A5 레코드가 생긴 뒤 옵션으로 더한다(그때 Atomic struct는 통째, 아닌 struct는 멤버 단위).

### 10.5 JSON API

- `ExportJson(대상, JsonWriter&, options)`·`ImportJson(JsonValue, AssignmentTarget, options, diagnostics) -> Result<PreparedAssignments>`. import도 10.2절 묶음을 거친다(원자성·override 경로가 같다). 새 값(설정 struct·staged 객체)으로 읽는 경우는 실패하면 그 값을 버린다.

### 10.6 값 순회 VisitValues(2026-11-22 — AssetSystem 9.1절 A3a 요구)

- `VisitValues(대상, ValueVisitor&, options)`: ExportJson과 같은 스키마·경로 연산 순회(단일 값은 PathRead, 배열은 PathCount와 원소 경로, Map·Set은 PathReadKeys와 key 경로)로 필드 이름(실효 도구 이름)·FieldValue·컨테이너 시작(종류·원소 수)·끝을 선언 순서대로 visitor에 넘긴다. Map 항목·Set 원소는 저장 순서대로 넘기고 정렬은 소비자가 한다(에셋 너겟 키는 정규 인코딩 byte 사전순 — AssetSystem 9.1절 결정 2). Text·InstancedStruct·Opaque 등 ExportJson이 쓰지 못하는 종류는 같은 규칙으로 Unsupported다. 용도는 에셋 너겟 키의 리플렉션 값 기록(`WriteReflected`)이며 ExportJson 순회를 따로 복제하지 않기 위한 공용 경로다. visitor는 순회 중 대상을 바꾸지 않는다(계약 — 바꾸면 경로 연산 오류가 날 수 있다).

## 11. InstancedStruct(B9j)

- C++ 값 타입 `InstancedStruct<Base = void>`(ObjectRuntime `Object/InstancedStruct.h`): struct 타입 lease(값이 사는 동안 타입 등록을 붙잡는다), 할당한 값 블록, allocator. 이동 전용, `TryClone`. API: `Emplace(TypeLease, Allocator&)`(기본 생성), `Emplace<S>(Allocator&)`, `Reset`, `Type()`, `Get<S>()`(native 키 대조), `IsEmpty`.
- 값 주소 `Data()`(2026-12-11 추가 — Docs/Design/RocksStrata 31장 ST5g3b): 담긴 값의 주소(비면 null, 형은 `Type()`)다. 형을 실행 중에만 아는 호출자가 `RuntimeStructOps::copy`·`AssignmentTarget::Value`와 함께 쓴다(설정 화면이 config 값 사본을 넣고 JSON으로 내보낸다). 객체 필드면 쓰기 Borrow 동안만 쓴다.
- B9j는 `InstancedStruct<>`(제한 없음)를 연다. `InstancedStruct<Base>`는 12절(B9k).
- **담을 수 있는 struct**(쓰기·`Emplace`·decode가 등록 형질로 검사, `Emplace<S>`는 static_assert):
  - 강한 참조가 없다(`ContainsStrongReference` false). 값 블록이 소유 객체 밖이라 참조 쓰기 범위 검사를 통과할 수 없다(Array<S>와 같은 이유 — RF 4.3절).
  - Registry 컨테이너(ObjectRefArray·StructRefArray·ObjectRefMap)를 담지 않는다.
  - InstancedStruct를 (직간접으로) 담지 않는다(새 등록 형질 `ContainsInstancedStruct`).
  - Required 멤버가 없다(`ContainsRequired` false). 2c는 등록 형질로 검사할 최상위 필드를 고르는데 담긴 타입은 실행 중에 정해지기 때문이다(OF 4절 "구현에서 정한 점").
- **깊이**: InstancedStruct가 놓인 위치 깊이 p(그 필드를 감싼 struct 단계 수, 최상위 필드면 0)와 담긴 struct의 `Depth`(등록 값)의 합이 `MaxStructDepth`(16) 이하여야 한다. 쓰기·`SetInstancedType`·decode 1단계·encode가 검사하고, encode는 Fatal 대신 InvalidArgument로 끝낸다. 위의 "InstancedStruct를 담지 않는다" 규칙과 합쳐 codec 위치 프레임 1 + 16(MS/TypeSchema.h:61-62)과 `MaxPropertyPathSteps` 17, 진단 경로 버퍼(`BuildPath` 33단계)를 넘지 않는다. C++가 `Emplace`로 직접 넣은 깊이 위반은 encode에서 드러난다. RMC2303·RF 4.1·4.6절 깊이 규칙에 이 합을 더한다(21절).
- 위치: 클래스 필드·struct 멤버·Array·StaticArray 원소·Map 값(원소·값 자리 wire는 u64 길이 + 내용 — 1.2절).
- schema: `value = {InstancedStruct, Base ID 또는 0}`.
- wire InstancedStruct(17). struct 버전 마이그레이션은 중첩 struct와 같다(RF 4.4절).
- decode 1단계: Record schema로 struct 타입을 연다(`AcquireValueType`). 미등록은 새 정책 `unknownStructType`: Reject(기본) 또는 ReportAndClear(`UnknownStructType` 진단 뒤 비움). 담을 수 없는 struct·깊이 위반은 InvalidArgument. 2단계는 `ObjectAllocator()`로 값 블록을 만든다.
- GC 없음. Required 거부(RMC2202).
- 경로: `f` 연산 `SetInstancedType(TypeId)`(그 타입 기본값으로 교체)·`Clear`, 멤버 `f.member`는 지금 타입으로 해석한다. 문자열 경로 해석이 값의 타입에 의존하므로 `ParsePropertyPath`에 객체 문맥 판(registry, handle)을 더한다. `PathStep`은 그대로다(멤버 필드 ID가 전역 유일 Guid).
- 차이 단위(A5): 통째. 같은 타입이면 기준 대비 멤버 차이로 쓰는 UE 방식(18.11절)은 writer 선택이라 형식을 바꾸지 않고 뒤에 더할 수 있다.
- 소비자: Sparks 데이터 테이블 행 저장 `OrderedMap<Name, InstancedStruct<>>`(SL 15절 `@tableRow`), CU6·데이터 에셋.

구현(B9j)에서 정한 점:

- 값 종류 `InstancedStruct` = 28(`ValueKindCount` 29). 성질 표 행은 단일·멤버·Array 원소·StaticArray 원소·Map 값·대상 타입 있음(대상 ID 선택 — Base, 0 = 제한 없음)이고 통째 FieldValue가 아니다(늘 aggregate). Required·키·Set 원소·Optional 내부·InstancedStruct 내용은 ×다. B9j는 value.type = 0만 받는다: TypeRegistry는 InstancedStruct 대상 type ≠ 0을 자리와 무관하게 Unsupported로 거부한다(B9k가 Base 해석으로 연다). MetaCompiler는 Clang 정규 철자 `rocks::InstancedStruct<>`·`rocks::InstancedStruct<void>`를 대상 없는 값 종류로 푼다(`SchemaValidator.Scalars` — 그래서 `SourceValueKinds` = 성질 표 Array 원소 열이 그대로 성립하고 Required RMC2202·Optional 내부 RMC2306·키·Set 원소 RMC2305는 표 판정으로 난다). `InstancedStruct<Base>` 철자는 B9k까지 RMC2000(지원하지 않는 형식)이다.
- 값 타입 Object/InstancedStruct.h: TypeLease + 값 블록 + allocator, 이동 전용, `TryClone`·`Reset`·`IsEmpty`·`Type()`·`View()`·`Get<S>()`(native 키 대조). **스펙과 다른 점**: `Emplace<S>(Allocator&)`는 lease를 얻을 TypeRegistry가 필요해 `Emplace<S>(TypeRegistry&, Allocator&)`로 했다(`AcquireStructByNative`). lease 판 `Emplace(TypeLease, Allocator&)`는 lease를 소비한다. 둘 다 실패하면 값은 그대로다. `InstancedStruct<Base>`는 B9j에서 static_assert로 막는다.
- 담기 조건의 판정 하나 `detail::CheckInstancedStructContent`(Emplace·경로 형 바꾸기·decode 1단계·encode): 스펙의 넷(강한 참조·Registry 컨테이너·InstancedStruct·Required)에 **WorldOnly 소유자 요구(`RequiresWorldOnlyOwner`)를 더했다** — 담긴 타입은 실행 중에 정해지므로 소유 객체 클래스로 그 NATIVE 형질을 판정할 수 없다. 새 등록 형질 `StructView::ContainsInstancedStruct`(멤버·원소 배열·정적 배열·Map 값·중첩 struct에서 전파, Transient 포함)와 생성 형질 `GeneratedType<S>::ContainsInstancedStruct`·`ContainsRequired`(MetaCompiler가 같은 규칙으로 계산 — `Emplace<S>`의 static_assert가 쓴다)를 더했다. Registry 컨테이너는 강한 참조를 담으므로 `ContainsStrongReference`가 이미 막는다(`ContainsReferenceArray`도 함께 본다).
- 깊이 합 `detail::CheckInstancedStructDepth(position, view)`: codec의 위치 깊이는 `FieldCodecContext::PositionDepth()`(프레임 사슬 길이 − 1 — 배열 원소·Map 항목은 프레임을 더하지 않는다), 경로의 위치 깊이는 끝 단계 index(struct 값 시작 위치면 + 1)다. 상자(DetachedValue) 시작 위치는 분리할 때 기록한 원래 자리의 위치 깊이(`DetachedValue::position_` — 상자에서 다시 분리하면 이어 받는다)에서 센다(B9j–B9m 묶음 리뷰 S1 반영 — 처음 구현은 0으로 봐서 대입 묶음이 깊은 자리의 위반을 받은 뒤 저장이 실패했다).
- codec 사슬 넷째 조각 Object/InstancedStructFieldCodec.h(StructFieldCodec 다음, ArrayFieldCodec 앞): `EncodeInstancedStructField`·`EncodeInstancedStructElement`(PrefixedRecordWriter)·`DecodeInstancedStructField`·`DecodeInstancedStructElement`. 담긴 struct의 Record는 struct 필드와 같은 `EncodeStructRecord`·`DecodeStructValue`(Record 내용 출처 — `OpenRecordBytes`)로 쓰고 읽는다. 마이그레이션·Atomic 판정이 프레임의 structure 칸을 읽으므로 새 RAII `InstancedContentScope`가 InstancedStruct 필드 프레임의 structure를 담긴 struct view로 채운다(프레임을 더하지 않는다 — 진단 경로는 `[f]`·`[f[i]]`·`[f, m]`). Array·정적 배열·Map codec에 InstancedStruct 원소·값 갈래를 더했다(원소마다 u64 길이 + 내용, 관찰 자리는 InvalidArgument).
- decode 두 단계: 1단계는 문맥의 새 가상 `AcquireInstancedStructType`(그래프는 `TypeRegistry::AcquireValueType(id, Struct)` — 조회 몫 1 청구)으로 판정하고 `CollectInstancedStruct(stored, lease)`로 노드 기록(`LoadNode::instanced`)에 lease를 보관한다(미등록을 정책으로 비우면 빈 lease). 2단계는 `TakeInstancedStruct`로 그 lease를 값으로 **옮긴다**(TypeRegistry를 다시 조회하지 않고 lease 복제도 하지 않으므로 할당 말고는 실패하지 않는다 — 그래서 `ApplyNodeFields`는 노드 배열을 non-const로 받고 한 번만 부른다). 2단계는 자리가 같은 타입이면 그 값 위에(누락 멤버 = 지금 값), 다르면 그 타입 기본 값 위에 적용한다. 정책 `FieldDecodePolicy::unknownStructType`(`UnknownStructTypePolicy::Reject`·`ReportAndClear`)과 진단 `FieldDiagnosticKind::UnknownStructType`(valueType = 저장 struct ID)을 더했다. ReportAndClear는 진단 받을 곳이 없으면 InvalidArgument다(ClassRef ReportAndNull과 같다). struct가 아닌 레코드는 InvalidArgument다.
- 관찰 struct 제한: InstancedStruct를 담은 struct는 `ObservedStructs`에 둘 수 없다(InvalidArgument — 1단계 임시 값에 담긴 타입의 lease를 둘 곳이 없다). 담긴 struct 자신은 관찰할 수 있다(임시 값).
- GC: 생성 Trace는 InstancedStruct 필드를 방문하지 않는다(담긴 struct에 강한 참조가 없다). 값 연산 `ValueCopy<InstancedStruct<Base>>`는 TryClone이다(Detach·대입 묶음 상자).
- 경로: 새 연산 `PathSetInstancedType(…, TypeId)`·`PathClearInstanced`·`PathReadInstancedType`(-> `TypeLease`, 비어 있으면 빈 lease)과 사유 `PropertyPathError::NotInstanced`·`InstancedEmpty`, 검증 `detail::ValidateInstancedEdit`(ReadOnly). 멤버 단계 해석: 경로 실행기는 InstancedStruct 단계 뒤에 단계가 있으면 같은 시작 위치에서 그 단계까지의 앞부분을 조회 연산(QueryInstanced)으로 먼저 돌려 지금 타입의 lease를 쥐고 그 struct로 다음 단계를 푼다(`PathCursor::DescendInstanced`가 실행 때 같은 타입인지 대조). 담긴 struct는 InstancedStruct를 담지 않으므로 경로에 그런 단계는 하나뿐이다. Array 원소 삽입은 빈 값을 넣고(값을 주면 AggregateValue), Map `PathInsertKey`는 빈 값을 넣는다. 통째 읽기·쓰기는 AggregateValue다.
- 문자열 경로: `PathInstancedTypeResolver` hook을 `ParsePropertyPath`·`FormatPropertyPath`의 끝 인자로 더하고, 객체 문맥 판 `ParsePropertyPath(registry, access, target, text, …)`·`FormatPropertyPath(registry, access, target, path, …)`(게시·staged 객체·struct 값 — 상자는 Unsupported)가 경로 연산으로 구현한 resolver를 쓴다. lease 판에 resolver가 없으면 InstancedStruct 뒤 `.`은 NotStruct다.
- 텍스트(ReflectionText): 새 값 모양 `TextValueShape::InstancedType`(`f=<타입 도구 이름>` — `TypeRegistry::AcquireByToolName`, 대소문자 무시, struct가 아니면 InvalidValue / `f=none` 비우기). 대입 묶음은 InstancedStruct를 값 단위(상자 — TryClone)로 다루고 형 바꾸기를 상자에 적용한다. Map 값 자리는 항목이 없으면 빈 값을 먼저 넣고, Array 원소 자리는 index가 길이면 끝에 더한다. 멤버 대입 `f.m=v`의 경로는 문맥의 resolver(`TextCodecContext::SetInstancedTypes` — 대입 묶음은 준비 상태를 보는 `PreparedInstancedType`)로 풀어서 같은 묶음의 앞 형 바꾸기 위에서 해석된다. override 경로는 InstancedStruct에서 자른다(통째 단위). ReadOnly 호출 끝 대조는 담긴 타입과 멤버를 깊게 본다. JSON: export는 비어 있으면 null, 아니면 `{"_structType": "<타입 도구 이름>", 멤버...}`(도구 이름 없는 수동 등록 struct는 Unsupported), import는 null·`{}` 비우기, `_structType` 객체는 형 바꾸기 뒤 멤버 병합(통째 교체 — Map MergeByKey여도 그 항목은 교체), `_structType` 없는 비지 않은 객체는 InvalidValue다.
- 시험: ObjectRuntime `ValueKindProperties_*`의 새 행·Base ≠ 0 Unsupported·Required 거부, ObjectSerialization `InstancedStructGraph_RoundTripEmptyAndValues`·`InstancedStructGraph_FieldWireIsEmptyPayloadOrRecord`·`InstancedStructGraph_OldContentVersionIsMigrated`·`InstancedStructGraph_UnknownStructTypeFollowsDecodePolicy`·`InstancedStructGraph_UncontainableStructsAreRejected`·`InstancedStructGraph_DepthSumIsCheckedOnEncodeAndDecode`·`InstancedStructGraph_TypeLeaseKeepsRegistration`·`InstancedStructGraph_ObservedStructCannotHoldInstancedStruct`, `InstancedStructPath_SetTypeMembersAndClear`·`InstancedStructPath_ElementsMapValuesAndStructMembers`·`InstancedStructPath_SetTypeRejections`, ReflectionText `TextInstanced_CommandLineSetsTypesAndMembers`·`TextInstanced_RejectionsAreDiagnostics`·`TextInstanced_JsonRoundTripsStructType`, ToolTests `Meta.InstancedStructFieldsReachDescriptorAndGeneratedCode`(Emplace<S> static_assert 포함)·`Meta.InstancedStructRejectsRequired`·`Meta.InstancedStructOptionalInnerIsRejected`·`Meta.InstancedStructKeyPositionsAreRejected`, `Meta.ValueKindTable*`의 InstancedStruct 칸(대조 헤더 변이에 InstancedStruct MapKey 뒤집기 — "C# 표에만 있는 종류" 변이는 아직 런타임에 없는 Text로 바꿨다), fixture ReflectionTestFixtures/InstancedStructFixture.h.

## 12. struct 상속(B9k)

- `ROCKS_STRUCT() struct Derived : public Base { … }`. 리플렉션 base는 하나, public 비가상이다. 여러 단 상속을 허용한다.
- **필드 없는 비리플렉션 base**: 비정적 데이터 멤버가 (재귀적으로) 없고 virtual 함수·virtual base가 없는 C++ base(CRTP 도우미 등)는 개수와 무관하게 허용한다. UE는 USTRUCT가 아닌 base를 `#if CPP`로 UHT에서 숨겨 허용한다(UhtScriptStruct.cs:1100, PerPlatformProperties.h:225-229의 `TPerPlatformProperty`). Rocks MetaCompiler는 Clang AST로 모든 base를 보므로 숨기는 방법이 없고, 대신 "필드 없음"을 확인해 허용한다. 필드가 있는 비리플렉션 base는 RMC2301(그 필드가 리플렉션되지 않는다).
- Binds 미러는 base가 될 수 없고 base를 가질 수도 없다(RMC2301). 리플렉션 struct는 virtual 함수를 가질 수 없다(RMC2301 — 다형성은 InstancedStruct로).
- schema: struct의 `baseType` = Base ID. `fields`는 base 필드 + 자기 필드(펼침, owner 표시 — 클래스와 같다, RF 1.4절). 필드 ID는 base 소유 그대로다.
- Record: schema = 파생 ID, version = 파생 버전, base 필드 TLV가 그대로 들어간다(펼침 — RF 결정 4, UE와 같다). base 배치를 바꾸면 파생도 버전을 올린다(RF 2.2절 클래스 규칙, MetaCompiler는 강제하지 않는다).
- 형질: `ContainsStrongReference`·`RequiresWorldOnlyOwner`·`ContainsRequired`·`ContainsInstancedStruct`·`Depth`는 상속 필드까지 계산한다. Atomic은 base에서 상속되고 끌 수 없다.
- 생성 멤버 thunk: 지금 struct 멤버 thunk는 멤버 포인터의 소유 타입으로 `void*`를 캐스트한다(GeneratedFieldCodec.h의 `EncodeStructMember`·`DecodeStructMember`, GeneratedPathAccess.h:501-509). base 멤버면 파생 객체를 base로 잘못 캐스트할 수 있으므로(base 하위 객체가 offset 0이 아닐 때) struct 멤버 thunk도 소유 struct를 명시 인자로 받게 바꾼다(`EncodeStructMember<Derived, &Base::m>` 꼴 — 클래스 필드 thunk는 이미 소유자를 따로 받는다, GeneratedFieldAccess.h:317).
- 값 의미: 필드 타입이 Base면 정확히 Base 값이다. 다형성은 `InstancedStruct<Base>`로 한다.
- 도구 이름은 상속 포함 대소문자 무시 유일(RMC2203 — 클래스와 같다).
- `InstancedStruct<Base>`: `value.type` = Base ID. 담긴 타입이 Base 또는 파생이어야 한다(쓰기·decode 1단계, TypeRegistry의 struct 파생 조회 `IsStructA`를 새로 둔다). C++ `Emplace<S>`는 `static_assert(IsBaseOfV<Base, S>)`로 막는다(공용 형질은 ObjectRuntime·생성 코드가 함께 쓴다 — RuntimeTypeOps.h:406·457). Base가 InstancedStruct를 담으면 RMC2308.

구현(B9k)에서 정한 점:

- TypeRegistry: `RegisterStruct`가 `schema.baseType`을 받는다. 펼침 대조는 클래스 `Register`와 같은 `detail::ContainsInheritedFields`(안정 ID·종류·값·원소·키 형식·maxElements·플래그·실효 도구 이름)를 함께 쓴다. base는 등록된 struct여야 하고(미등록 NotFound, struct가 아니면 TypeMismatch), 자기 자신을 base로 둔 스키마와 Atomic base 아래의 Atomic이 아닌 파생은 InvalidArgument, base 필드를 같은 표현으로 담지 않은 파생은 TypeMismatch다. base 레코드를 `record->base`와 의존으로 붙잡는다(base의 Unregister는 Busy). 형질·깊이는 펼친 필드로 계산되고, 필드로 드러나지 않는 NATIVE 멤버의 WorldOnly 소유자 형질만 base 레코드에서 더한다.
- 파생 판정 `IsStructA`는 새로 두지 않았다: struct 레코드도 클래스처럼 `record->base` 사슬을 가지므로 기존 `TypeLease::IsA`(스키마 사슬)가 struct 파생 판정이다.
- **스펙과 다른 점(1) — Base 레코드 의존**: 필드 대상 해석(`ResolveValueTypes`)이 value.type ≠ 0인 InstancedStruct(필드·원소·Map 값)의 Base 레코드를 찾고(미등록 NotFound, struct가 아니거나 담을 수 없는 struct는 InvalidArgument) 그 필드의 대상 레코드로 의존을 붙잡는다. 그래서 `InstancedStruct<Base>` 자리를 가진 타입이 등록된 동안 Base의 Unregister는 Busy다(실행 중 판정은 Base ID만 대조하므로 Base 등록이 사라진 뒤 같은 ID가 다른 struct로 다시 등록되는 일을 막는다). 그 결과 `FieldStruct`(StructView·TypeLease)는 InstancedStruct<Base> 필드에 Base view를 돌려준다(B9j까지는 빈 view). codec 프레임의 structure 칸이 Base view가 되므로 `InstancedContentScope`는 들어올 때의 값을 저장했다가 나갈 때 되돌린다.
- 파생 판정 위치: lease 판 `Emplace(TypeLease, Allocator&)`(lease `IsA` — 위반 InvalidArgument), `Emplace<S>`(`static_assert(IsSameV<Base, void> || IsBaseOfV<Base, S>)`), 경로 형 바꾸기(InvalidArgument·`PropertyPathError::InvalidValue`), encode(수동 함수표·lease 판으로 넣은 값도 저장 때 다시 본다 — InvalidArgument), decode 1단계(미등록 정책과 무관하게 InvalidArgument). 텍스트 `f=<무관한 struct>`는 형 바꾸기 경로가 거부해 InvalidValue 진단이 된다(ReflectionText는 바꾸지 않았다). 스키마 대조(`MatchesSchema` — 필드·Array·StaticArray 원소·Map 값)는 `InstancedStructField<InstancedStruct<Base>>::BaseId()`(void면 0)를 쓴다.
- 생성 struct 멤버 thunk는 소유 struct를 첫 인자로 받는다: `StructFieldOps<Owner, &Owner::m>`·`PathStructMember<Owner, &Owner::m, Kind>`(안의 `EncodeStructMember`·`DecodeStructMember`도 같다). `void*`를 Owner로 캐스트한 뒤 멤버 포인터를 적용하므로 base 하위 객체 offset이 0이 아니어도 맞고, 멤버 포인터의 소유 타입이 Owner 자신이나 base인지 static_assert로 본다. 손으로 쓴 시험 함수표도 같은 꼴로 바꿨다.
- MetaCompiler: ClangAstParser가 struct base가 public 비가상인지, Binds 미러가 base를 갖지 않는지, `definitionData.isPolymorphic`(상속한 virtual 함수 포함)이 아닌지를 보고(모두 RMC2301) base 철자를 모은다. SchemaValidator가 철자를 이 모듈·import의 리플렉션 struct(둘러싼 이름공간 순으로 찾는다) 하나(`Base` — 둘 이상, Binds 미러, 리플렉션 클래스면 RMC2301)와 비리플렉션 base 목록(`EmptyBases`)으로 나누고, struct 필드를 base 먼저 만든다(base 필드 + 자기 필드 — import base는 descriptor의 상속 포함 전체 필드, Atomic은 base에서 `|=`). 형질은 펼친 필드로 계산하고 RequiresWorldOnlyOwner는 base에서도 상속한다. 등록 순위(Rank)에 base struct와 InstancedStruct Base를 넣었다. 상속 필드와의 도구 이름 충돌은 기존 RMC2203이 본다. 생성 스키마는 `baseType`에 base ID를 싣고, public 타입이 private base·private InstancedStruct Base를 쓰면 RMC2006이다.
- **스펙과 다른 점(2) — 비리플렉션 base의 "필드 없음"**: AST에서 base의 필드를 재귀로 세지 않고 AST(public 비가상)와 생성 `static_assert(::rocks::IsEmptyV<B> && !::rocks::IsPolymorphicV<B>, "... (RMC2301)")`로 본다(메타 계약 검사 Clang 실행에서 RMC3000으로 실패하고 메시지에 RMC2301이 들어간다). 빈 클래스 판정은 비정적 데이터 멤버·virtual 함수·virtual base가 (재귀적으로) 없는 것이므로 스펙 조건과 같다. 리플렉션 base는 `static_assert(::rocks::IsBaseOfV<Base, S>)`를 더한다.
- **스펙과 다른 점(3) — base 배치 변경과 버전**: base 배치를 바꾸면 파생도 버전을 올린다는 규칙은 MetaCompiler와 등록 모두 강제하지 않는다. 등록은 base 필드가 같은 ID·표현으로 펼쳐졌는지만 본다(옛 Record의 base 필드는 필드 ID로 이어지므로 추가·삭제는 버전 없이도 읽힌다 — 표현이 바뀐 필드만 마이그레이션이 필요하다).
- InstancedStruct<Base>: MetaCompiler는 `rocks::InstancedStruct<X>`를 대상 X인 InstancedStruct로 푼다. X가 리플렉션 struct가 아니면 RMC2308, 형질 계산 뒤 X가 담을 수 없는 struct(강한 참조·Registry 컨테이너·InstancedStruct·Required·WorldOnly 소유자 요구 — B9j 담기 조건과 같다)면 RMC2308, struct 멤버 자리에서 1 + X 깊이가 16을 넘으면 RMC2303이다(더 깊은 자리는 런타임 깊이 합 규칙이 본다). descriptor는 값·원소 `type`에 Base ID를 쓰고, import 필드의 InstancedStruct 대상은 struct로 잇는다(`LinkTarget`).
- descriptor: struct 항목에 `base`(리플렉션 base의 정규 이름, 없으면 "")를 더했다. 읽기는 base가 있는 struct 필드의 owner가 그 struct가 아니어도 받는다(상속 필드).
- 시험: ObjectSerialization `StructInheritance_SchemaFlattensBaseFields`·`StructInheritance_RegistrationChainAndTraits`·`StructInheritance_RegisterStructChecksBase`·`StructInheritanceGraph_RoundTrip`·`StructInheritancePath_BaseMembersAndInstancedBase`·`StructInheritanceGraph_InstancedBaseDecode`, ReflectionText `TextInstanced_BaseRestrictsTypes`, ToolTests `Meta.StructInheritanceFlattensBaseFields`(파생이 아닌 `Emplace<S>` static_assert 포함)·`Meta.StructBaseMustBePublicNonvirtual`·`Meta.StructHasOneReflectedBase`·`Meta.StructNonReflectedBaseMustBeEmpty`·`Meta.StructCannotDeriveFromClass`·`Meta.StructCannotHaveVirtualFunctions`·`Meta.BindsMirrorAndInheritanceAreExclusive`·`Meta.StructInheritedToolNamesAreUnique`·`Meta.InstancedStructBaseMustBeHoldableStruct`(옛 `Meta.StructCannotInherit`는 지웠다), fixture ReflectionTestFixtures/StructInheritanceFixture.h(같은 타입의 빈 base 하위 객체 둘이 주소를 나눠 갖게 해 모든 ABI에서 base 하위 객체 offset이 0이 아니다).

## 13. Text(B9l)

> 현지화 LZ7(2026-12-23, [현지화](Localization/README.ko.md) 4.9절 "LZ7 구현 규칙") 이후: Format·Integer 이력도 저장한다. wire Text(18)의 형태 4 Composed가 이력 byte(Localization `TextHistory.h`)를 담는다. encode는 `WriteTextHistory`, decode 1단계는 `CheckTextHistory`, 2단계는 `ReadTextHistory`다. 같음은 `Text::IsIdentical`이다. JSON·명령행 표기는 여전히 Unsupported다. 아래의 "Format·Integer는 Unsupported" 서술은 B9l 당시 기록이다.

> 현지화 LZ1d(2026-12-05, [현지화](Localization/README.ko.md) 4.9절) 이후: wire Text(18)에 형태 3 CodeLiteral(String 키 + String 저장 당시 원문 — 코드 문구 참조, textId·revision은 키에서 파생)이 있다. Loc으로 만든 값은 이 형태로 저장되고 읽을 때 키로 지금 원문을 찾는다. JSON은 `{"key", "source"}` 객체다.

> 현지화 LZ1a(2026-12-04, [현지화](Localization/README.ko.md) 4.7·4.8절) 이후: Text 노드는 프로세스 수명의 문구 allocator에 있다. `Text::DeepClone`과 Text 쓰기의 `valueAllocator` 의존은 없어졌고, 읽기·쓰기·Registry 사이 복사는 노드를 공유하는 `Clone`(빈 Text의 사본은 빈 Text)이다. `Text::Invariant(Allocator&, ...)`는 `Text::FromValue(StringView)`다. 아래의 DeepClone·allocator 수명 서술은 B9l 당시 기록이다.

- C++ `rocks::Text`(Core/Source/Runtime/Localization/Public/Localization/Text.h:28-59 — 불변 DAG, 이동 전용). 기본 생성은 비어 있음. 클래스 필드·struct 멤버·Array·StaticArray 원소·Map 값.
- ObjectRuntime이 Localization에 의존한다(Localization은 Core만 의존 — Localization.Build.cs. ObjectRuntime 의존 MetaSchema·Task·Serialization과 순환이 없다).
- Localization 추가:
  - `Text::TryGetPersistentForm(TextPersistentView&) -> Result<void>`: 비어 있음·Invariant·Localized면 형태와 뷰, Format·Integer면 Unsupported. 지금 Text는 형태를 조회하는 공개 API가 없다.
  - `Text::DeepClone(Allocator&) -> Result<Text>`: 대상 allocator로 노드를 새로 만든다. 지금 `Clone`은 노드를 공유하고 "각 allocator는 마지막 노드 반환까지 살아 있어야 한다"(Text.h:25).
- **allocator 수명**: decode는 `ObjectAllocator()`로 만든다. FieldValue로 읽어 내보낼 때와 Registry 사이 값 복사(에셋 Registry → World Registry)는 `DeepClone`으로 대상 allocator에 새로 만든다. 그래서 한 Registry의 allocator 노드를 다른 수명의 소유자가 쥐지 않는다.
- wire Text(18)(1.2절). Localized는 `TextId`(Guid — Catalog.h:10)·`sourceRevision`(u64)·fallback 원문. Localized의 textId·sourceRevision 0은 Serialization이 wire에서 InvalidArgument로 거부한다(1.2절 "구현(B9a3)에서 정한 점" — `Text::Localized`의 거부 규칙(Localization/Private/Text.cpp `Localized`)과 같은 규칙을 의존 없이 두 곳에 둔 것이므로, B9l 시험이 두 거부 집합이 같음을 대조한다).
- 한도: 원문은 `TextCreateLimits.maxSourceBytes`(1 MiB)와 `maxValueBytes`.
- encode: Format·Integer 이력은 Unsupported(경로와 함께 오류). 런타임에 만든 조합 문구는 저장 대상이 아니다. **(현지화 LZ7·LZ17이 바꿨다: 조합 문구는 이력을 wire 형태 4와 JSON 객체로 저장한다 — Localization 4.9절.)**
- 같음: wire byte. GC 없음. Required 거부.
- 경로: 단일 값(`FieldValue.text`, 읽기는 DeepClone).
- 영속 범위: 잎 형태 셋(비어 있음·Invariant·Localized — 현지화 LZ1d가 넷째 CodeLiteral을 이 규칙대로 형태 값 하나와 codec 함수로 더했다)과 형태 byte만 둔다. 새 형태(문자열 표 등)는 형태 값 하나와 codec 함수 하나로 더한다. 형식 지식은 Localization의 `TryGetPersistentForm`·생성 함수와 codec 한 곳에만 있다.
- TextId의 정체성(복제 때 유지·재발급, 누가 발급하는가)은 지역화 설계와 함께 정한다(20절 열린 문제).

구현(B9l)에서 정한 점:

- 값 종류 `Text` = 29(`ValueKindCount` 30). 성질 표 행은 단일·멤버·Array 원소·StaticArray 원소·Map 값·통째 FieldValue이고 키·Set 원소·Optional 내부·InstancedStruct 내용·Required는 ×다(C# 표 같은 행, MetaCompiler `Scalars["rocks::Text"]`). ObjectRuntime이 Localization에 의존한다(ObjectRuntime.Build.cs).
- Localization: `TextPersistentForm`(Empty 0·Invariant 1·Localized 2 — wire `TextWireForm`과 같은 값, codec이 static_assert로 맞춘다)·`TextPersistentView`(원문은 노드를 빌린다)·`Text::TryGetPersistentForm`·`Text::DeepClone(Allocator&, TextResolveLimits = {})`. **스펙과 다른 점(1)**: `Text::Integer`가 지금까지 Invariant 노드를 만들어 Invariant와 구별되지 않았으므로 내부 형태 `TextKind::Integer`를 더했다(해석은 Invariant와 같다) — 그래야 Integer encode Unsupported를 지킬 수 있다. DeepClone은 Format 이력까지 복사하고(공유 노드는 각각 만든다), 깊이(maxDepth, root = 1)·작업(maxWork — 노드 방문 + 복사 byte)은 ResolveText의 한도 구조체를 그대로 받는다(넘으면 CapacityExceeded, 64 초과 maxDepth InvalidArgument). 실패하면 만든 노드를 모두 반환한다.
- **스펙과 다른 점(2) — 이름 충돌**: ObjectRuntime 공개 헤더가 `Localization/Text.h`를 include하면서 Localization의 `rocks::TextDiagnostics`(ResolveText 진단)가 ReflectionText의 `reflection_text::TextDiagnostics`와 같은 이름 공간 가져오기에서 모호해졌다. Localization 쪽을 `TextResolveDiagnostics`로 바꿨다(하위호환 없음). 시험 파일의 지역 도우미 `Text(…)`·상수 `TextId`도 `rocks::Text`·`rocks::TextId`와 모호해져 `Chars`·`StringValue`·`MakeString`·`TextFieldId`로 바꿨다.
- FieldValue `Text text` 칸: 읽기(`CopyTargetValue`)는 멤버를 FieldValue의 allocator로 DeepClone한다. 쓰기(`WriteTargetValue`·`WriteGeneratedValue`)는 새 인자 `Allocator* valueAllocator`(살아 있는 객체·staged·복원 2단계는 Registry·트랜잭션의 `ObjectAllocator()`, 경로는 `PathCursor::ValueAllocator()`, 원소·Map 값 삽입은 컨테이너 allocator, 관찰 임시 값은 관찰 scratch)로 다시 DeepClone해 게시한다(valueAllocator가 없으면 Unsupported). 그래서 한 Registry allocator의 노드를 다른 수명의 소유자가 쥐지 않는다(Registry 사이 복사 = 읽기 + 쓰기). 대입 묶음 상자 복사 `ValueCopy<Text>`도 DeepClone이다.
- codec: `detail::WriteTextValue`(`TryGetPersistentForm` → 원문 > `TextCreateLimits{}.maxSourceBytes`(1 MiB)면 CapacityExceeded → `WriteTextWire`)를 단일 값 필드·struct 멤버·Array·정적 배열 원소·Map 값이 함께 쓴다(노드를 복사하지 않는다 — 생성 encode는 FieldValue를 거치지 않는다). Format·Integer는 Unsupported로 저장이 끝난다(현지화 LZ7·LZ17이 바꿨다 — 위 정정). decode는 `ReadValueWire`의 Text 칸이 `ReadTextWire`(형태·UTF-8·Localized 0 거부·maxValueBytes)에 원문 1 MiB 한도(CapacityExceeded)를 더하고 `ParsedValue`(형태·textId = guid·revision)에 남기며, 값은 `detail::MakeParsedText`로 2단계에서만 만든다(실패하면 할당 오류 — 그래프 rollback). 같음(대입 묶음 무동작 판정)은 영속 형태 byte다. GC 없음.
- 텍스트(ReflectionText): 명령행은 Invariant 원문만(사용자 결정 U7) — 입력 빈 텍스트는 비어 있음, 출력은 비어 있음이면 빈 텍스트이고 **Localized는 Unsupported**(Invariant로 바꿔 쓰면 정체성이 사라진다 — JSON을 쓴다). JSON은 비어 있음 null, Invariant 문자열(빈 문자열은 명령행과 같이 비어 있음으로 읽는다), Localized `{"id": "<36자 TextId>", "revision": <u64>, "source": "<fallback>"}`(정확히 세 키 — 모르는·빠진 키, id·revision 0, 잘못된 원문은 InvalidValue 진단).
- 시험: Localization `TextPersist_FormsAndUnsupportedHistories`·`TextPersist_LocalizedRejectsZeroIdentity`·`TextPersist_DeepCloneOutlivesSourceAllocator`·`TextPersist_DeepCloneLimitsAndAllocationFailure`, ObjectSerialization `TextGraph_FormsRoundTripInEveryPosition`·`TextGraph_LocalizedRejectionMatchesWireRules`(Text::Localized·WriteTextWire·ReadTextWire 거부 집합 대조)·`TextGraph_MetadataTextsAndSourceLimit`·`TextGraph_ApplyAllocationFailureRollsBack`·`TextGraph_FieldValueReadAndCrossRegistryCopyDeepClone`·`TextGraph_PathWritesEveryPosition`, ReflectionText `TextFieldText_CommandLineAssignsInvariant`·`TextFieldText_JsonRoundTripsForms`·`TextFieldText_RejectionsAndLocalizedCommandLineOutput`, ToolTests `Meta.TextFieldsReachDescriptorAndGeneratedCode`·`Meta.TextRejectsRequired`·`Meta.TextOptionalInnerIsRejected`·`Meta.TextKeyPositionsAreRejected`, 성질 표 시험의 Text 행(`ValueKindProperties_*`·C# 대조 변이 — "C# 표에만 있는 종류" 변이는 가상의 FutureKind로 바꿨다), fixture ReflectionTestFixtures/TextFieldFixture.h(TextFieldCaption·TextFieldHolder).

## 14. bitfield bool(B9m)

- **받는 형식**: `uint8 b : 1`·`uint16 b : 1`·`uint32 b : 1`·`uint64 b : 1`(폭 1, 부호 없는 정수)을 `ValueKind::Bool` PROPERTY로 받는다. **`bool b : 1`은 거부한다**(UE와 같다 — 사용자 결정 U5, UhtBoolProperty.cs:340-343). 폭이 1이 아니거나 부호 있는 정수·enum이면 RMC2207(UE도 폭 1만 — UhtPropertyParser.cs:1047-1053). UE UHT도 uint8·16·32·64 폭 1 bitfield를 모두 uint8 크기 bool로 받는다(UhtByteProperty.cs:252-262, UhtUInt32Property.cs:72-78, UhtBoolProperty.cs:31-44).
- **접근**: 멤버 포인터 대신 생성 접근자. `GeneratedType<Owner>`(`ROCKS_GENERATED_BODY`가 friend로 둔다 — MS/Annotations.h:87-89)에 `static bool Get_<name>(const Owner&) noexcept`·`static void Set_<name>(Owner&, bool) noexcept`를 낸다. read·write·writeStaged·encode·decode·경로·struct 멤버 thunk에 접근자 판(`detail::BitfieldFieldOps<Get, Set>`)을 둔다. 지금 thunk는 모두 `&::Owner::member` 멤버 포인터 기반이다(MC/CppEmitter.cs:271, GeneratedFieldCodec.h:1714).
- ByteOffset·ByteMask는 두지 않는다(RF 원칙 "raw offset 공개 없음"). 비트 배치는 컴파일러가 처리한다. UE는 0으로 채운 버퍼에 SetBit을 불러 바이트를 찾는다(PropertyBool.cpp:98-117).
- descriptor 필드 `"bitfield": true`: 의존 모듈이 상속 필드 thunk를 만들 때 base의 접근자를 부르기 위해서다. 런타임 `FieldSchema`는 바뀌지 않는다.
- wire Bool, 경로·텍스트·차이 저장은 bool과 같다.
- NATIVE bitfield: B9m 전에는 NATIVE·PROPERTY 모두 bitfield를 거부했다. NATIVE bitfield는 정수·`bool` 모두 허용하고(강한 참조를 담을 수 없다), 탐침은 쓰지 않는다(정수·bool 형식인지만 AST로 본다). 정수·bool이 아닌 NATIVE bitfield(enum 등)는 RMC2207이다(B9m 구현에서 정한 범위 — 그 밖의 RMC2207은 PROPERTY와 Binds 미러에만 건다. UHT도 UPROPERTY만 본다).
- Binds 미러 안 bitfield는 RMC2207이다(`VerifyBinds`가 `decltype(Real::m)`·`&Real::m`·구조적 바인딩을 쓴다 — CppEmitter.cs:434-461. Core 값 타입에는 bitfield가 없다).

구현(B9m)에서 정한 점:

- MetaCompiler: ClangAstParser가 PROPERTY bitfield를 규칙(Binds 미러 안이 아님 → 폭 = 1 → `bool` 아님 → Clang 정규 철자가 `unsigned char`·`unsigned short`·`unsigned int`·`unsigned long`·`unsigned long long`)으로 보고 통과하면 값 철자를 `bool`로 바꿔 `FieldModel.Bitfield`를 표시한다(위반은 모두 RMC2207, 폭은 FieldDecl 안 상수 식). 이름 없는 bitfield(패딩)는 지금처럼 거부한다. NATIVE bitfield는 정수·`bool`이면 받고(`NativeMemberModel.Bitfield` — enum 등 그 밖의 bitfield는 RMC2207) NativeMemberProbe에서 뺀다. descriptor 필드에 `"bitfield"`(bool, 늘 쓴다 — 읽기는 bool이 아니거나 Bool이 아닌 필드의 참이면 InvalidDescriptor)를 더했다.
- 생성 코드: 자기 bitfield 필드마다 `GeneratedType<Owner>`에 `static bool Get_<name>(const Owner&) noexcept`·`static void Set_<name>(Owner&, bool) noexcept`(상수 0·1 대입 — 좁히기 경고가 없다)를 낸다. 클래스 필드 함수표는 `detail::BitfieldFieldOps<Owner, Get, Set, ReadOnly>(id)`, struct 멤버는 `detail::BitfieldStructFieldOps<Owner, Get, Set>(id)`(새 헤더 Object/GeneratedBitfieldAccess.h — read·write·writeStaged·encode·decode·경로 thunk를 접근자 판으로 한 벌)이고, 상속 필드는 선언 타입(base — 다른 모듈이면 descriptor `bitfield`로 안다)의 접근자를 쓰며 그 생성 헤더를 include한다. 생성 struct 값 복사(CopyValue)는 PROPERTY·NATIVE bitfield를 참조 대신 대입한다.
- **스펙과 다른 점 — 함수표 이름**: 스펙의 `detail::BitfieldFieldOps<Get, Set>` 한 갈래 대신 클래스 필드(`BitfieldFieldOps<Owner, Get, Set, ReadOnly>` — Owner는 함수표를 내는 클래스, ReadOnly는 쓰기 Unsupported를 정적으로 고른다)와 struct 멤버(`BitfieldStructFieldOps<Owner, Get, Set>`) 둘로 나눴다(RuntimeFieldOps·RuntimeStructFieldOps가 다르다).
- 경로: bitfield 단계는 bool 사본으로 단일 값 끝 지점(PathValue — 읽기·쓰기 검증과 옛 값 게시가 bool과 같다)을 거친 뒤 값이 바뀌었으면 Set으로 되쓴다. Detach는 bool 사본을 상자로 복사하고, Attach(대입 묶음 값 단위 게시)는 bitfield를 가진 Owner 값 주소를 자리로 기록하며 bitfield 전용 값 연산(`BitfieldValueOps` — bool의 연산에서 swap만 접근자 교환으로 바꿨다, 크기·native 키는 bool과 같아 bool 상자와 대조된다)으로 게시한다. 그래서 텍스트 대입·JSON import도 bool과 같다(클래스 필드는 값 단위로, struct 멤버는 struct 값 단위 안에서).
- 시험: ObjectSerialization `BitfieldGraph_RoundTripEveryPosition`(형식 4종·클래스·private·상속·struct 멤버·Array<S> 원소, NATIVE bitfield는 저장하지 않음)·`BitfieldPath_WritesPreserveNeighbours`(이웃 비트 보존·ReadOnly·TypeMismatch)·`BitfieldSchema_IsBoolAndInherited`, ReflectionText `TextBitfield_CommandLineAssignsBits`·`TextBitfield_JsonRoundTrips`, ToolTests `Meta.BitfieldsReachDescriptorAndGeneratedCode`·`Meta.BitfieldPropertyRules`(`bool : 1`·폭 3·`int8 : 1`·enum)·`Meta.BitfieldInBindsMirror`·`Meta.NativeBitfieldMustBeInteger`·`Meta.ImportedBitfieldUsesBaseAccessors`(다른 모듈 base의 상속 bitfield — 옛 `Meta.Bitfields` 거부 시험은 지웠다), fixture ReflectionTestFixtures/BitfieldFixture.h.

## 15. 진단 코드

| 코드 | 판정 | 뜻 |
|---|---|---|
| RMC2202(확장) | MetaCompiler | 지정자-종류 불일치에 새 경우를 더한다: Required는 ClassRef와 그 컨테이너·참조 StaticArray·ObjectRefMap 값·Soft·ClassRef 원소 Set까지(WeakObjectRef·Name·Optional·InstancedStruct·Text는 거부), MaxElements는 Map·Set까지(StaticArray는 거부), Required + DuplicateTransient·NonTryoutDuplicateTransient 조합 거부. 타입 지정자를 다른 매크로에 쓰면 매크로별 지정자 표에 없으므로 지금의 "모르는 지정자" 오류다 |
| RMC2203(확장) | MetaCompiler | 타입 도구 이름의 형식·대소문자 무시 중복(모듈과 import 범위), `none` 예약 |
| RMC2207(새) | MetaCompiler | PROPERTY·Binds 미러의 bitfield 규칙 위반과 정수·bool이 아닌 NATIVE bitfield(NATIVE bitfield는 정수·bool 모두 허용 — B9m 구현): 폭 ≠ 1, `bool : 1`, 부호 있는 정수·enum·실수 bitfield, Binds 미러 안 bitfield |
| RMC2208(새) | MetaCompiler | `Within` 오류: 대상이 리플렉션 클래스가 아님, 부모 Within의 파생이 아님, 철자를 풀 수 없음 |
| RMC2209(새) | MetaCompiler | Deprecated가 아닌 타입의 필드가 Deprecated 클래스를 가리킴 |
| RMC2213(새, 2026-12-04 LP1) | MetaCompiler | `SoftObjectRef<T>`(컨테이너 원소·Map 값·Soft Map 키 포함)의 T가 WorldOnly 클래스(상속 포함) — World 객체 참조는 `SoftEntityId`([LevelPackage](LevelPackage/04-CookDuplicateReferences.ko.md) 4.3절) |
| RMC2214(새, 2026-12-19 StateTree SR2b1) | MetaCompiler | binding 용도 지정자 조합 위반: `BindInput`·`BindOutput`·`BindContext` 중 둘 이상, `BindOptional`이 `BindInput` 없이, EditorOnly 필드의 binding 지정자([StateTree](StateTree/07-PropertyBinding.ko.md) 7.3절 — 등록 `ValidBindingFieldFlags`와 같은 규칙) |
| RMC2215(새, 2026-12-31 PA4) | MetaCompiler | `Packed` 조건 위반: struct 원소의 `Array`가 아닌 필드, 원소(중첩 포함)에 숫자·bool·enum이 아닌 멤버, `Transient`·`EditorOnly`·`DuplicateTransient`·`NonTryoutDuplicateTransient` 멤버, 멤버 없는 struct, 구성 노드 4,096개 초과([PackedStructArray](PackedStructArray.ko.md) 2.2절 — 런타임 등록도 같은 규칙) |
| RMC2301(뜻 변경) | MetaCompiler | struct 상속 규칙 위반: 리플렉션 base 둘 이상, 필드 있는 비리플렉션 base, virtual·non-public base, virtual 함수, Binds 미러가 base이거나 base를 가짐 |
| RMC2303(확장) | MetaCompiler | 깊이 초과에 InstancedStruct<Base>의 위치 깊이 + Base 깊이를 더한다 |
| RMC2304(확장) | MetaCompiler | 배열 원소로 쓸 수 없는 형식에 Optional·Map·Set·StaticArray를 더한다 |
| RMC2305(새) | MetaCompiler | Map·Set 오류: 키·원소 종류, 직접 중첩, `HashMap`·`HashSet` PROPERTY(B9f2에서 구현: 키·값·원소의 Optional·cv·지원하지 않는 형식, 강한 참조 값 — ObjectRefMap은 B9f4, 참조 struct 값, 기본이 아닌 해시·같음 정책도 — 7.2절 "구현(B9f2)에서 정한 점") |
| RMC2306(새) | MetaCompiler | Optional 내부 형식 오류(중첩 Optional 포함 — B9e에서 구현: 배열·참조·cv·지원하지 않는 형식·참조 struct 내부도) |
| RMC2307(새) | MetaCompiler | 정적 배열 오류: 다차원, N 범위(1..65,535), 원소 형식 |
| RMC2308(새) | MetaCompiler | InstancedStruct 오류: Base가 리플렉션 struct가 아님, Base가 담을 수 없는 struct(11절 조건) |
| RMC2309(새 — CV3) | MetaCompiler | struct 검증 hook 오류(23절): `Validate`가 함수 템플릿·overload·비정적·consteval·시그니처(`Result<void> (const S&) noexcept`)가 다름·`ROCKS_GENERATED_BODY` 없는 private/protected, 숨은 friend `Validate`·`using …::Validate`, hook struct가 강한 참조·Registry 컨테이너를 담음, Binds 미러의 `Validate`(CurveData CV9까지) |
| RMC2401(확장) | MetaCompiler | enum underlying 8종을 받는다. uint64 열거자 값이 int64 최댓값을 넘음 |
| RMC2003(재사용) | MetaCompiler | WeakObjectRef·ClassRef 대상이 리플렉션 클래스가 아님(지금 참조 대상 진단 — MC/SchemaValidator.cs:273) |

한 사례에는 코드 하나다. 컨테이너 쪽 위치 규칙이 먼저다: Array 원소 위치에 쓸 수 없는 형식은 RMC2304, Map·Set의 키·값·원소 위치는 RMC2305, StaticArray 원소는 RMC2307이고, RMC2306은 Optional의 내부 형식에만 쓴다(예: `Array<Optional<T>>`는 RMC2304, `OrderedMap<K, Optional<V>>`는 RMC2305, `Array<OrderedMap<K,V>>`는 RMC2304, `Optional<Optional<T>>`는 RMC2306).

런타임 진단(`FieldDiagnosticKind`): `UnknownClassReference`(B9d2에서 구현)·`UnknownStructType`·`TransientType`·`DeprecatedType`을 더한다. `ExternalReference`의 값: 0 = 거부, 1 = 외부 null(Admit의 Null), 2 = weak 집합 밖 null(Admit의 Null·Import, Reject 정책, Include 최종 집합 밖), 3 = Transient 클래스 대상 null, 4 = Deprecated 클래스 대상 null(3·4는 저장 정책 Exclude).

## 16. 커밋 분할과 검증

메인 트리 구현 에이전트는 한 번에 하나다. 커밋마다 Debug·format·바뀐 영역 시험을 돌리고, Asan 등 전체 체인은 묶음 끝에 돈다(B9a1 직후, B9a–B9e 끝, B9f–B9h 끝, B9i 끝, B9j–B9m 끝 — B9a1은 생성 코드·TypeRegistry 전반의 동작 불변 리팩터라 직후에 한 번 더 돈다). 각 하위 단계는 구현 뒤 다수 서브에이전트 교차검증을 거친다. 규모: S < 800행, M 800–2,000행, L 2,000–4,000행(생성 코드·시험 포함 추정).

| 커밋 | 범위 | 선행 | 규모 |
|---|---|---|---|
| B9a1 | 종류 성질 표(MS constexpr·C# 표·ModuleDescriptor 검증), 대조 헤더 생성과 ToolTests 컴파일, TypeRegistry 범위 검사 제거 — 동작 불변 | A0-O 완료 | M |
| B9a2 | Int8·Int16, enum underlying 8종 | B9a1 | M |
| B9a3 | Serialization wire 14–18 reader·writer, ValueArray 원소 tag 확장, Record·ValueArray 시험 | B9a1 | M |
| B9b1 | Core Transform3f·Transform3d(API·변환·시험) | — | M |
| B9b2 | Atomic 지정자·TypeFlags·RegisterStruct mask·descriptor·`IsAtomic`, 미러 17종(Transform3f·3d 추가, 16종 Atomic, Transform 멤버 SaveGame은 B9h1 뒤) | B9a1, B9b1 | S |
| B9c1 | Core `NamePool::TryFind`·`NameTextEquals`·base·번호 분해 | — | S |
| B9c2 | Name 종류·`RegistryOptions.names`·1단계 수집·2a intern·작업량 청구·관찰 struct 제한·FieldValue·경로·Array 원소 | B9a3, B9c1 | L |
| B9d1 | WeakObjectRef PROPERTY·Array 원소·문맥 weak 참조·정책별 처리(Include 지연 덮어쓰기)·hook `weak` | B9a1, A0-Oe | L |
| B9d2 | ClassRef·타입 도구 이름(TypeSchema·지정자·TypeRegistry 색인)·`unknownClass` 정책·Array 원소 | B9a1 | M |
| B9e | Optional·`ObjectAllocator()` | B9a3(B9c2) | M |
| B9f1 | Core OrderedMap·OrderedSet(+ `SeededHash`) | — | L |
| B9f2 | Map·Set 종류·codec·`FieldSchema.key`·키 대상 칸·진단 경로 frame 일반화 | B9f1, B9c2, B9d1, B9d2 | L |
| B9f3 | 경로 key 단계(`PathSelector`·`PathKey`)·Map·Set 경로 연산 | B9f2 | L(계획은 M — 리뷰 반영의 Core 2단계 예약·key 텍스트 hook·시험 포함) |
| B9f4 | ObjectRefMap(Registry API·staged·Trace·관찰자) | B9f3 | L |
| B9g | 정적 배열·NATIVE 형질 배열 특수화·성질 표 대조 시험 | B9a3(원소 종류는 c·d 뒤) | M |
| B9h1 | 필드 플래그 4종·`includeFlags`(멤버마다)·Required 조합 거부·Transform 미러 멤버 SaveGame | B9a1, B9b2 | S |
| B9h2 | 클래스 Transient·Deprecated(저장 정책 `unsaveable`·로드 진단·RMC2209)·Within(`OuterSummary`·정체성 규칙)·ClassRef 쓰기의 Deprecated 거부와 decode 진단 | B9a1, B9d1, B9d2, A0-Oe | L |
| B9i1 | Core `JsonWriter::Float`·`JsonValue::Position`·StringSplit escape 옵션·JsonDocument 멤버 색인 seed 해시(`SeededHash` — 7.1절) | — | S |
| B9i2 | B6 확장: 객체 변경 표지·묶음 게시 구간(대상 재확인·관찰자 묶음 예약)·준비 단위 셋·대상 고정(ObjectRuntime 시험으로 원자성 고정) | B9f4 | M |
| B9i3a | ReflectionText 모듈 골격·용도(`TextUse` 출력·입력 제외)·진단 모음·codec 옵션 | B9a–B9h, B9i1, B9i2 | S |
| B9i3b | 명령행 표기(종류별 Format·Parse, escape 표) | B9i3a | M |
| B9i3c | 대입 묶음 API·준비 단위·resolver·Publish — c0 선행 기반(값 연산·PathTarget·Detach·Attach), c1 API와 값 단위, c2 단일 참조 위치 단위(간선 변경)·Hard 대상 고정, c3 Registry 컨테이너 단위·참조 struct `{}`, c4 StructRefArray 원소 지우기·비우기 | B9i3b | L |
| B9i4 | JSON export·import(객체·staged·struct 값, mapMerge) | B9i3c | L |
| B9i5 | StructRefArray 원소 추가(대입 묶음·JSON import)와 컨테이너 게시의 남는 원소 재확인 완화(B9i 리뷰 L1) | B9i4 | M |
| B9j | InstancedStruct<>·담기 조건·깊이 합·객체 문맥 경로 해석(구현 — 11절 "구현(B9j)에서 정한 점") | B9i4 | L |
| B9k | struct 상속·비리플렉션 빈 base·struct 멤버 thunk 소유자 인자·`InstancedStruct<Base>`(구현 — 12절 "구현(B9k)에서 정한 점") | B9j | L |
| B9l | Text·Localization `TryGetPersistentForm`·`DeepClone`(구현 — 13절 "구현(B9l)에서 정한 점") | B9i4 | M |
| B9m | bitfield bool(접근자 판 일곱 갈래 — 구현, 14절 "구현(B9m)에서 정한 점") | B9a1 | L |

Core 커밋(B9b1·B9c1·B9f1·B9i1)은 다른 단계와 독립이라 먼저 해도 된다(메인 트리 구현은 순차). 종류 단계는 B9i3 뒤라면 그 종류의 텍스트 표기를 같은 커밋에서, 앞이라면 B9i3·B9i4에서 넣는다.

## 17. 시험 목록

**B9a**: 성질 표 단위 시험(모든 종류 × 성질이 1.3절 표와 같음), 대조 헤더 양방향(C# 표를 바꿔 넣은 사례가 컴파일 실패), int8·int16 그래프 왕복·범위 밖 I64 거부, enum 8종 왕복, uint64 값 상한 RMC2401, 평범한 `char` 거부, 경로 쓰기 범위 검사, wire 14–18 reader의 잘림·count 사전 검사·원소 tag 거부·present byte 범위.

**B9b**: Transform3f·3d — 점·벡터·방향 변환, 역변환, `ToMatrix`·`TryFromMatrix` 왕복, shear Unsupported·0 scale InvalidArgument, 변환 함수(넓힘 정확·좁힘 반올림). Atomic — STRUCT에만(CLASS는 모르는 지정자), descriptor 왕복, RegisterStruct mask(클래스 비트 거부), 미러 16종 Atomic·Transform 비Atomic 등록, `IsAtomic`. A5 시험 목록에 넘길 것: Atomic 차이 쓰기·override 단위·Transform 멤버 단위·Atomic 되돌리기 통째(RCM 70행 "struct 통째 되돌리기" 후속과 함께).

**B9c**: Core `TryFind`(없으면 NotFound·할당 없음·표시 변형은 비교 토큰)·`NameTextEquals`(번호 접미·대소문자), 그래프 왕복(번호 접미·None·대소문자 표시 보존), pool 없는 Registry의 Unsupported, 다른 pool 토큰 WrongContext, NFC·UTF-8·길이(번호 접미를 뗀 base 1,023 UTF-16 단위 — UE와 같다)·NUL 거부, 2a intern의 CapacityExceeded(생성자 미실행·Registry 불변·이미 들어간 entry는 남음), 1단계 청구가 2a 몫을 덮음(작업량 한도 fixture), 관찰 struct의 Name 거부, Array<Name> 왕복, 경로 쓰기.

**B9d**: WeakObjectRef 왕복(집합 안), 정책별 표(Reject는 null·진단·성공, Admit의 Null·Import → null·진단(값 2)과 Reject, 강한 참조가 먼저 Import한 대상을 weak가 slot 캐시 없이 다시 물음, Include 지연 덮어쓰기 — 노드 순서를 바꿔도 같은 결과·지연 진단의 경로·objectIndex·메모리 청구), 죽은 대상 encode null, 외부 번호 decode 거부, 기대 타입 위반 decode 거부, Array<WeakObjectRef> 왕복, GC가 weak만 남은 대상을 회수, 도달 검사에서 weak 제외. ClassRef 왕복, 미등록(Reject·ReportAndNull), Base 위반, struct ID 넣기 거부, 추상 클래스 허용, Required null 저장 거부, 타입 도구 이름(기본·`Name=`·충돌 RMC2203·`none` 예약). 키 위치의 미등록 거부는 B9f, Deprecated ClassRef 로드 진단·재저장은 B9h, ClassRef 텍스트(TypeId 32·36자 입력)는 B9i 목록으로 옮겼다(B9d2 리뷰 반영).

**B9e**: set·unset·누락 세 경우 왕복(누락 → 생성자 값), Optional<String>·Optional<값 struct> 왕복과 2단계 할당 실패 rollback, 거부 내부 형식 RMC2306·Array 원소 위치는 컨테이너 쪽 코드(RMC2304), 순환 RMC2302, 경로 Emplace·Reset·set 여부 조회·unset 멤버 NotFound, FieldValue kind = 내부 종류. Map·Set 위치의 Optional(RMC2305)은 B9f, StaticArray 원소의 Optional(RMC2307)은 B9g 목록으로 옮겼다(B9e 구현 반영).

**B9f**: Core — 순서, 같은 키 대입 위치 유지, 제거 뒤 재삽입, 압축, Reserve, 할당 실패 무변경, 해시 충돌 mask. 리플렉션 — 키 종류별 왕복(Enum 키의 레코드 의존·native 대조), 순서 보존 왕복, 중복 키 decode 거부(String·Name 대소문자), 키 위치의 미선언 enum은 정책과 무관하게 거부, 잘린 payload·count 사전 검사, MaxElements 저장 거부·로드 허용, Name 키 2a intern, 값 struct 누락 멤버 = 원소 기본값, WeakObjectRef 값 왕복, 진단 경로가 삽입 순번, 거부 형식 RMC2305. 경로 — key 읽기·쓰기·Erase·옛 값, `InsertDefault`, 없는 Name 키 NotFound 할당 없음, `SamePropertyPath` key 비교, key 따옴표 문법. 키·값·원소 위치의 Optional(`OrderedMap<K, Optional<V>>`·`OrderedSet<Optional<T>>`·Optional 키)은 RMC2305(B9e에서 옮김). ObjectRefMap — Marking 중 staged 맵, Commit 간선 검증, 관찰자 계수, 장벽·shade, null 값, Required 값, 실패 시 불변. ClassRef 키·원소의 미등록 클래스는 decode 정책 `unknownClass`와 무관하게 거부(1.7절 — ReportAndNull이어도 NotFound).

**B9g**: 원소 종류별 정적 배열 왕복, ObjectRef 정적 배열의 GC·SetReference·순환 그래프, 참조 struct 정적 배열, NATIVE 형질의 배열 강한 참조 검출, count 불일치 InvalidArgument, 다차원·N 범위 RMC2307·Optional 원소 RMC2307(B9e에서 옮김), 경로 삽입 Unsupported, Required 원소, 성질 표 대조(모든 ○ 칸이 실제로 등록·왕복됨 — 뒤 단계마다 행 추가).

**B9h**: 필드 플래그 지정자, 복제 정책(에셋·Tryout)별 저장 집합, includeFlags 저장·로드 대칭(멤버마다, Atomic 통째, Transform 멤버), 2c의 includeFlags 밖 필드·멤버 제외, Required + DuplicateTransient RMC2202. 저장 정책 Exclude(저장 집합의 저장 불가 객체 거부, 참조 null + 진단 값 3·4, Required 위치 규칙, Include 제외, root 거부)와 Keep(스냅샷 왕복에 Transient·Deprecated 객체와 그 참조 보존), 부분 트리 저장 불가 판정, Transient·Deprecated 노드의 로드 진단과 Exclude 재저장에서 빠짐(클래스를 나중에 Transient로 바꾼 패키지를 열고 고침), RMC2209, ClassRef 쓰기의 Deprecated 거부, Within 생성 성공·실패·상속·RMC2208, 그래프 안 Outer의 1단계 Within, 기준 Outer의 2a Within, Outer 없는 객체. Deprecated 클래스를 가리키는 ClassRef 값의 로드 진단(`DeprecatedType`)과 재저장 성공(encode 허용 — 5.2절). includeFlags의 Map 값·Optional 내부·StaticArray 원소 struct 멤버 경로, 저장 불가 조상(Outer 사슬) 아래 객체의 참조(Include·Admit), 1단계가 기준 Outer 타입을 읽지 않음, Deprecated ClassRef 같은 값 재기록 허용(묶음 리뷰 반영 — 시험 이름은 9.1·9.2절 "구현에서 정한 점").

**B9i**: 종류별 명령행 Format·Parse 왕복(경계값·escape 표·Flags `+`·비유한 실수·Map 첫 `:`), JSON 왕복(모든 종류, Map 순서, float 단정도 표기), 용도별 제외(Edit·Copy·TryoutCopy·Report의 출력·입력 — Edit 입력의 NonTryoutDuplicateTransient·TextExportTransient 허용), 엄격성(모르는 키·대소문자 중복 키·입력 제외 필드·숨김 열거자·ReadOnly), 값이 같은 ReadOnly 대입 무동작(override 경로에 없음), 의미 오류의 JSON 위치, 오류를 모두 모아 보고, resolver 없음·있음(Hard·Weak·Soft 구분, Soft는 로드하지 않음, Append에서도 호출·진단), 대입 묶음(같은 경로 두 번 오류, 앞 대입 위 해석, `Touches`·`Append`, override 경로 정규화 — Atomic·컨테이너, 값 변화 없는 대입 포함, key 안 `=`의 대입 분해), 준비 단위(값·ObjectRef·ObjectRefArray 멤버가 섞인 인라인 struct의 단위별 게시와 장벽·관찰자 기록), Publish 원자성(변경 표지 Busy, **Prepare 뒤 대상 Discard·GC → Publish가 StaleHandle로 실패하고 객체 불변**, 대상 고정이 GC 회수를 막음, 관찰자 예약 실패 주입 시 객체 불변, 할당 실패 주입), staged 객체 대상의 ReadOnly 허용, StructRefArray 원소 지우기·비우기(같은 묶음 안 index 이동과 지운 원소 안 단위 버림, 지운 원소 참조의 관찰자 기록, 배열 변경 Busy·할당 실패 원자성, staged 압축과 같은 트랜잭션의 공개 전 대상), JSON import 의미(struct 병합·컨테이너 교체·mapMerge — MergeByKey는 준비 상태 기준), 통째 값의 같은 값 무동작과 ReadOnly 호출 끝 대조(ReadOnly 목록·항목 목록·정적 배열·Optional·struct 원소 배열·struct Map, Deprecated 클래스 ClassRef 목록·Set·Map — export → 같은 객체 import 왕복), Append 호출 오류 뒤 게시 거부, 같은 경로 검사의 선형 작업량. asset-info 출력 → asset-set 왕복과 A2 표기 시나리오(AS 13절 예 `SourceColorSettings.ColorSpace=sRGB`)는 asset-info 줄 출력을 만드는 A2가 시험한다(20절). ClassRef 텍스트(타입 도구 이름, TypeId 32자 16진·36자 하이픈 입력, 36자 출력, `none` null).

**B9j**: 왕복(비어 있음·값), 원소·Map 값 자리 wire, 마이그레이션, 미등록 타입 정책 2종, 담을 수 없는 struct(참조·Registry 컨테이너·InstancedStruct·Required) 거부, `Emplace`(등록 형질)·`Emplace<S>`(static_assert)가 InstancedStruct를 담은 struct를 거부, 깊이 합 초과가 쓰기·decode에서 InvalidArgument이고 깊은 위치에 C++가 직접 Emplace한 깊이 합 위반은 encode에서 Fatal 없이 InvalidArgument, Map 값 InstancedStruct 왕복, 타입 lease로 Unregister Busy, 경로 형 바꾸기·멤버 쓰기·객체 문맥 경로 해석, 텍스트·JSON `_structType`.

**B9k**: 상속 struct 왕복(base 필드 펼침, 필드 ID), 여러 단 상속, 필드 없는 비리플렉션 base 허용(base 하위 객체 offset이 0이 아닌 배치 포함), 도구 이름 충돌 RMC2203, RMC2301 사례(base 둘·virtual·필드 있는 비리플렉션 base·virtual 함수·Binds), 형질 상속(참조·Required·Atomic·깊이), 경로 쓰기 base 멤버, `InstancedStruct<Base>`의 파생 허용·무관 struct 거부(쓰기·decode), RMC2308.

**B9l**: 세 형태 왕복, `Text::Localized` 거부 집합(textId 0·sourceRevision 0) = `ReadTextWire`·`WriteTextWire` 거부 집합 대조(1.2절 B9a3 wire 규칙과 표류 방지), Format·Integer encode Unsupported, 원문 한도, 2단계 할당 실패 rollback, FieldValue 읽기·Registry 사이 복사의 DeepClone(원래 allocator 해제 뒤에도 유효), Array<Text>·Map 값 Text, 경로 쓰기, JSON 문자열·객체·null.

**B9m**: 형식 4종 왕복, `bool : 1` RMC2207, 이웃 비트 보존(같은 바이트의 다른 bitfield·일반 멤버), struct 멤버 bitfield·Array<S> 원소, 다른 모듈 파생의 상속 bitfield(descriptor `bitfield`), 경로 쓰기, RMC2207(폭 3, `int8 : 1`, Binds 안), NATIVE bitfield 허용.

## 18. UE 5.8 대조

### 18.0 UE 파일 위치

| 파일 | 위치 |
|---|---|
| `PropertyX.cpp`(PropertyMap·PropertySet·PropertyBool·PropertyArray·PropertyStruct·PropertyName·PropertyClass·PropertyBaseObject·PropertyWeakObjectPtr·PropertyOptional·PropertyTag·EnumProperty·TextProperty), LinkerSave.cpp, LinkerLoad.cpp, Obj.cpp, GarbageCollection.cpp | CUO/Private/UObject/ |
| PackageHarvester.cpp, SaveContext.cpp | CUO/Private/UObject/SavePackage/ |
| ArchiveUObject.cpp, DuplicateDataWriter.cpp | CUO/Private/Serialization/ |
| PropertyOptional.h, PerPlatformProperties.h, PerPlatformPropertiesImpl.inl, UObjectGlobals.h, LinkerLoad.h, PropertyPathName.h, OverriddenPropertySet.h | CUO/Public/UObject/ |
| InstancedStruct.h / InstancedStruct.cpp | CUO/Public/StructUtils/ / CUO/Private/StructUtils/ |
| SubScriptStructOf.h, SubclassOf.h | CUO/Public/Templates/ |
| Map.h, Set.h, SparseArray.h | Engine/Source/Runtime/Core/Public/Containers/ |
| Archive.h | Engine/Source/Runtime/Core/Public/Serialization/ |
| MathFwd.h | Engine/Source/Runtime/Core/Public/Math/ |
| NameTypes.h / UnrealNames.cpp | Engine/Source/Runtime/Core/Public/UObject/ / Engine/Source/Runtime/Core/Private/UObject/ |
| Text.cpp, TextHistory.cpp, TextHistory.h | Engine/Source/Runtime/Core/Private/Internationalization/ |
| JsonObjectConverter.cpp | Engine/Source/Runtime/JsonUtilities/Private/ |
| UhtMapProperty·UhtSetProperty·UhtArrayProperty·UhtOptionalProperty·UhtBoolProperty·UhtByteProperty·UhtUInt32Property·UhtStructProperty·UhtEnumProperty·UhtObjectPropertyBase(.cs) | UHT/Types/Properties/ |
| UhtProperty.cs, UhtScriptStruct.cs, UhtClass.cs, UhtEnum.cs | UHT/Types/ |
| UhtPropertyParser.cs | UHT/Parsers/ |
| UhtScriptStructSpecifiers.cs | UHT/Specifiers/ |

### 18.1 정수 폭

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| int8·int16 | FInt8Property UT:2267, FInt16Property UT:2301 | ValueKind Int8·Int16 | 같다 |
| enum underlying | 9개 토큰(Int 포함, UhtEnum.cs:41-93), 기본 Int32(UhtEnumProperty.cs:59) | 8종, 명시 필수 | underlying 명시(RF 3.4절) |
| enum 값 표현 | UEnum은 이름·값 쌍을 int64로 둔다(`SetEnums(TArray<TPair<FName, int64>>&, …)` CH:3166). int64 최댓값을 넘는 uint64 열거자는 거부하지 않고 생성 코드가 `(int64)` 변환으로 감싸 음수로 받는다(UhtHeaderCodeGeneratorCppFile.cs:712·738·756, 파서는 long으로 못 읽는 값을 미해석 -1로 둔다 — UhtEnumParser.cs:189-198) | `EnumeratorSchema::value` int64, uint64 열거자는 int64 최댓값 이하(RMC2401), Flags uint64는 비트 0–62 | 표현(int64)은 같다. 상한 초과 값은 거부한다 — 값이 조용히 음수로 바뀌는 것을 막고, Flags 판정 `value >= 0`·범위 표·I64 wire를 하나로 두기 위해서다(2절) |
| 저장 폭 | native 폭 | I64 | RF 결정 14(폭 확장의 wire 호환) |

### 18.2 Atomic·수학 타입

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 플래그 | `STRUCT_Atomic` "serialized as a single unit", `STRUCT_Immutable` 이진 직렬화(CH:1056-1060). `immutable`은 Atomic도 켠다(UhtScriptStructSpecifiers.cs:30·38). Immutable은 NoExportTypes 밖에서 오류(UhtScriptStruct.cs:1089-1094) | Atomic만 | Rocks는 이진 배치가 없다(RF 결정 10) |
| 태그 저장의 Atomic | 멤버마다 `Identical`로 쓸지 정하고(CC:2016-2018), 쓰는 멤버만 기준 없이 깊게 쓴다(CC:2026-2029). 1984행 주석과 달리 같은 멤버는 건너뛴다 | 모든 멤버(통째) | UE에서 "통째"는 native Serializer·Immutable 경로가 만든다. Rocks Atomic은 그 결과를 따른다(3.1절) |
| 수학 타입 | native Serializer(PR:53-68 FVector, PR:307-334 FLinearColor·FColor, PR:337-356 FQuat) 또는 Immutable 이진(CC:3338-3343·3404-3421). FTransform3f·3d는 serializer가 꺼져 있고(PR:485-495) immutable(NET:2076·2096) | 미러 16종 Atomic | 같은 결과(통째) |
| FTransform | `USTRUCT(noexport, …)` — immutable·atomic 아님(NET:2116), C++ 타입은 `TTransform<double>`(MathFwd.h:53), 멤버 Rotation·Translation·Scale3D가 각각 immutable이고 SaveGame(NET:2120·2124·2128) | `Transform`(혼합) 비Atomic, 멤버 SaveGame | 같다. Rocks Transform은 이동 double·회전·크기 float라 UE FTransform(전부 double)과 정밀도가 다르다(EIP 2.3절) |
| 비교 | `CompareScriptStruct`는 Atomic과 무관한 멤버별 비교(CC:3663-3694, PropertyStruct.cpp:139-142) | Record 전체 byte | RCM 63행 |
| 텍스트 | Atomic이면 모든 멤버 출력(CC:3548-3553) | 같다 | — |
| 상속 | `STRUCT_Inherit` = HasInstancedReference·Atomic(CH:1131, UhtScriptStruct.cs:980) | Atomic 상속 | 같다 |

### 18.3 Name

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 비교 | "case-insensitive, but case-preserving"(NameTypes.h:629), `==`는 ComparisonIndex + Number(NameTypes.h:808-811), ComparisonIndex 공유는 Strnicmp(UnrealNames.cpp:220-242) — ASCII만 접는다 | ASCII만 대소문자 무시 | 같다 |
| 번호 접미 | `ParseNumberFromName`: 끝 숫자 1–10자리, 앞 `_`, 선행 0 없음(한 자리 제외), 값 < MAX_int32(NameTypes.h:231-266). 빈 base면 번호를 버리고 None(UnrealNames.cpp:3025-3045) | `SplitNameText`·TryIntern 같은 규칙, 빈 base의 번호 이름은 None | 같다 |
| 조회 | `FNAME_Find`는 없으면 NAME_None(NameTypes.h:213-222), 정확한 표시 먼저·없으면 비교 entry(UnrealNames.cpp:1863-1876) | `TryFind`: 없으면 NotFound, 정확한 표시 먼저·없으면 같은 번호의 첫 표시 | 없음과 None을 구별한다(Result). 번호는 entry에 들어 있어 UE outline 번호 구성처럼 접미까지 찾는다 |
| 토큰 없는 비교 | `FNameHelper::EqualsString`(FName 대 문자열, UnrealNames.cpp:3148-3192) | `NameTextEquals`(문자열 대 문자열) | pool 없이 1단계에서 쓴다 |
| 저장 | 패키지 name map 인덱스(Display) + Number(LinkerSave.cpp:316-358, LinkerLoad.h:1150-1161) | Record 안 표시 문자열 | Record는 자기 완결 TLV. 패키지 name 표는 A1 후보 |
| 길이 | NAME_SIZE 1024 UTF-16 단위(null 포함, NameTypes.h:57) — 번호 접미를 뗀 base에 건다(MakeDetectNumber → ParseNumberFromName, UnrealNames.cpp:3414-3432·NameTypes.h:259-261 → 3024-3033 → 3271), 초과는 checkf 뒤 대체 이름(UnrealNames.cpp:3271-3285) | 같은 규칙(base 1,023 UTF-16 단위 — 최대 표시 3,080 byte), 초과는 InvalidArgument | 규칙은 같다(UE 이름이 모두 들어가고 UE가 거부하는 이름은 거부), 예외 대신 Result |
| 텍스트 | Delimited가 아니면 그대로(None은 `None`), Delimited면 None은 `""`(PropertyName.cpp:42-53) | 출력 그대로·None은 `None`, 입력은 빈 값·`None` | 같다(비Delimited) |
| 차이 판정 | 대소문자 무시 `Identical` | 표시 byte | RCM 63행(사용자 결정 U7) |

### 18.4 WeakObjectRef·ClassRef

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| weak 저장 | `Ar << Object`(ArchiveUObject.cpp:133-155). harvester가 수집하지 않으면 null(LinkerSave.cpp:240-250 — 저장 문맥이 그 객체의 상태를 캐시하지 않았으면 "런타임에 null이 된다"는 Error 로그를 남기므로 늘 조용하지는 않다. weak 대상이 보통 그 캐시에 있는지는 확인하지 않았다). 쿠킹이거나 같은 outermost의 다른 패키지(external actor)면 강한 참조처럼 import로 수집한다(PackageHarvester.cpp:1102-1122) | 같은 그래프 안만 보존, 밖은 null + 진단 | 편집기 저장은 같다. 쿠킹·외부 객체 패키지의 weak import는 World 외부 객체 패키지를 만들 때 정한다(20절 열린 문제) |
| weak GC | 참조 정보 없음(GarbageCollection.cpp:6833-6835, UT:3116-3121) | 방문 없음 | 같다 |
| weak 로드 검사 | `CheckValidObject` 불일치는 경고 후 null(PropertyWeakObjectPtr.cpp:98, PropertyBaseObject.cpp:913·953-983) | TypeMismatch | 강한 참조와 같은 규칙(잘못된 값은 로드에서 드러낸다) |
| weak NonNullable | 불가(PropertyWeakObjectPtr.cpp:56) | Required 거부 | 같다 |
| TSubclassOf 저장 | UClass 객체 참조: `TSubclassOf::Serialize`가 `TObjectPtr<UClass>`를 `Ar << Class`로 쓰고(SubclassOf.h:139-147), 속성 `FClassProperty`는 `FObjectProperty` 파생이라(UT:3465-3473) 객체 참조와 같은 import·export로 저장한다 | TypeId(Guid wire) | 영속 ID와 실행 핸들 구분(RCM 30행) |
| MetaClass 검사 | 텍스트 import만(`FClassProperty::ImportText_Internal`의 `IsChildOf(MetaClass)` — PropertyClass.cpp:100-144, 126행). 로드는 `FObjectProperty::SerializeItem`의 `CheckValidObject`가 속성 클래스(UClass)인지만 본다(PropertyObject.cpp:201-267, 223·267행 — 정의 PropertyBaseObject.cpp:913, 태그 형식 변환 경로 130·147행도 같다). 맞지 않는 값은 거부하지 않고 경고 뒤 null로 둔다(PropertyBaseObject.cpp:971-980) | 쓰기·encode·decode 모두 등록·클래스·Base 파생 | 잘못된 값은 로드에서 드러낸다 |
| 타입 이름 | 클래스 경로(`/Script/Module.Class`) | 타입 도구 이름 | AS 13절의 한정하지 않은 `<Type>`과 같게 |

### 18.5 Optional

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 레이아웃 | intrusive unset 또는 값 + bool(PropertyOptional.h:28-34·139-177) | Core Optional(값 + bool) | 메모리 배치를 리플렉션에 공개하지 않는다 |
| 저장 | `TryEnterField("Value", IsSet)`(PropertyOptional.cpp:203)는 바이너리에서 bool(4 byte)을 늘 쓰고 set이면 값을 잇는다. 태그는 기준과 다를 때만 쓴다 | present u8 + 값, 필드 누락 = 기준 | 같은 배치 |
| 위치 | TArray 원소·TMap 값 허용, 컨테이너 키 불가(UhtOptionalProperty.cs:57-58), 정적 배열 불가(UhtProperty.cs:2390-2393) | 필드·멤버만 | SL `?`가 비원소·비중첩(SL 482-483행) |
| 내부 | 거의 전부(객체·컨테이너 포함), struct 재귀 금지(UhtOptionalProperty.cs:204-209) | 단일 값·String·Name·값 struct | 참조는 이미 null이 있다 |
| 비교 | set 여부 뒤 내부 비교(PropertyOptional.cpp:172-193) | wire byte | RCM 63행 |
| 텍스트 | unset `()`, set `(Value)`(PropertyOptional.cpp:344-358) | 대입 종류 Unset | AS 13절 문법, `none` 충돌 회피 |
| JSON | export: unset이면 필드 생략·하위 위치는 null(JsonObjectConverter.cpp:354-366·440-447). import: null은 그 필드를 건너뛴다(1357행) — unset으로 되돌릴 수 없다 | null = unset | 다른 결정(JSON으로 unset을 표현한다) |

### 18.6 Map·Set

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 저장소·순서 | TSet 기반(Map.h:400), 기본 sparse set(Set.h:12-42, ContainerAllocationPolicies.h:1911-1913). 제거한 칸을 free list로 재사용해 순회가 삽입 순서가 아니다(SparseArray.h:117-141·191-209) | 삽입 순서 보존 | 결정성과 Sparks 순회 규칙 |
| 패키지 저장 | `DoIntraPropertyDelta`(기본 켜짐 — Archive.h:459-462·909)면 Map은 지울 키 + 다른 항목(PropertyMap.cpp:276-289·858-915), Set은 지울 원소 + 추가 원소(PropertySet.cpp:236-384). 복제는 끔(DuplicateDataWriter.cpp:43) | 통째(B9) | RCM 64행 배열 규칙과 같게(사용자 결정 U7). key·원소 차이는 후속 후보 |
| 비교 | 개수 + permutation(PropertyMap.cpp:233-254, PropertySet.cpp:190-210) | 순서 포함 byte | 순서가 상태다 |
| 키 제한 | `CanBeContainerKey`가 없는 Array·Map·Set·Optional·Text·Interface만 거부(UhtMapProperty.cs:316-319, UhtSetProperty.cs:243-246) | 실수·참조·struct 키도 거부 | NaN·-0, 객체 정체성 변동, struct 해시는 후속 |
| 중첩 | Map 값·Array 원소로 컨테이너 금지(UhtMapProperty.cs:335-338, UhtArrayProperty.cs:257-260) | 같다 | — |
| 이진 로드의 중복 키 | 빠른 경로는 중복을 지우지 않고 그대로 넣고(PropertyMap.cpp:741-785), 느린 경로는 `FindOrAdd`로 뒤 값이 이긴다(824-842) | InvalidArgument(1단계 — 손상으로 본다) | 파일 손상을 조용히 덮지 않는다. 키 자리 정책 거부와 함께 2단계에서 중복이 생기지 않는다(B9f2) |
| 텍스트 | Map `((k, v),(k, v))`, Set `(a,b)`(PropertyMap.cpp:1117-1154, PropertySet.cpp:593-621), import 중복 키는 첫 값 유지(PropertyMap.cpp:1262-1270), 실패하면 맵을 비운다(PropertyMap.cpp:1208-1213) | `k:v` 목록, 중복은 오류, 실패 시 불변 | AS 13절 쉼표 목록, 엄격·원자적 입력 |
| JSON | Map → 객체(키 문자열화, 첫 글자 소문자 표준화 — JsonObjectConverter.cpp:190-226·449-453), Set → 배열(175-189) | 객체(키 그대로)·배열 | 키 표기를 바꾸지 않는다(도구 이름·Name 그대로) |
| 경로 | key 값 기반 표기 없음(PropertyPathName.h:22-30·51-55, PropertyPathHelpers.cpp:111-118), key 식별은 override 노드만(OverriddenPropertySet.h:345) | `m[k]` | CU4 안정 주소 |
| 복제(네트워크) | Map·Set 복제 불가(UhtMapProperty.cs:321-324) | 해당 없음 | 네트워크 단계에서 다시 대조 |

- ObjectRefMap(B9f4 구현): UE `TMap<K, TObjectPtr<T>>`의 GC는 `FMapProperty::EmitReferenceInfo`(CoreUObject/Private/UObject/GarbageCollection.cpp:6907)가 키·값 쌍 schema(`EMemberType::StructSet`)로 강한 참조를 담은 키·값을 모두 방문한다. rocks는 키가 강한 참조일 수 없으므로(7.2절 키 자리 규칙) 값만 방문하고, 방문은 schema가 아니라 생성 Trace(`TraceMapField`)다. 증분 GC 장벽은 UE가 `TObjectPtr` 대입에서 `ConditionallyMarkAsReachable`(CoreUObject/Public/UObject/ObjectPtr.h:74-75 — `UE_OBJECT_PTR_GC_BARRIER`)로 하는 것과 같은 자리(값을 게시하는 쓰기)를 Registry API가 맡는다(shade 뒤 게시 — ObjectRefArray와 같다).

### 18.7 정적 배열

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 표현 | `FProperty::ArrayDim`(UT:178), 생성 코드 uint16(UObjectGlobals.h:3753) | 별도 종류 StaticArray, N ≤ 65,535 | 경로·codec 분기를 종류로 가른다 |
| 저장 | index마다 태그, index 0이 아니면 기록(CC:2002-2018, PropertyTag.cpp:464-466), 범위 밖은 경고(CC:1798-1801) | ValueArray 하나, 개수 불일치는 오류 | Record 크기·단순성, 조용한 잘림 없음 |
| 금지 | 컨테이너 정적 배열(UhtProperty.cs:2390-2393), bool 배열(:2395-2398) | 컨테이너 금지, bool 허용 | UE bool 금지는 bitfield bool 구조 때문. Rocks는 접근자 방식 |
| 텍스트 | struct 안 `Name[i]=v`(CC:3563-3589) | 쉼표 목록 | AS 13절 |

### 18.8 플래그

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| DuplicateTransient | 저장: PPF_Duplicate면 건너뜀(PR:1070). 텍스트: PPF_Copy면 제외(PR:1172-1176). OM:455, PM:204-207 | 복제 excludedFlags, Copy·TryoutCopy 제외 | 같다 |
| NonTryoutDuplicateTransient | 저장: 복제이고 UE PIE가 아니면 건너뜀(PR:1076). 텍스트: UE PIE가 아니면 늘 제외(PR:1178-1182). OM:481, PM:226-229 | 에셋 복제 제외, Edit·Copy 제외 | 같다 |
| TextExportTransient | PPF_Copy일 때만 제외(PR:1172-1176), OM:480, PM:211-214 | Copy·TryoutCopy 제외 | 같다 |
| SaveGame | SaveGame 아카이브는 속성마다 SaveGame만(PR:1051-1055), 이진 struct도 멤버마다(UT:543), 전파 집합에 없음(OM:509-513), OM:458, PM:372-375 | 멤버마다 includeFlags, Atomic struct는 통째 | 같다(Atomic 통째는 UE native Serializer 결과와 같다) |
| 텍스트 입력 | `ShouldPort` 거짓 속성은 경고 후 건너뜀(PR:1664-1667) | ExcludedProperty 오류 | 엄격한 입력 |
| 필드 Deprecated | 텍스트 출력에서 늘 제외(PR:1161-1164) | 해당 없음(ID retire) | — |

### 18.9 클래스 플래그

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| Transient 저장 | 인스턴스에 RF_Transient 강제(CDO·archetype 제외 — UOG:3739-3743). SavePackage는 RF_Transient로 판정(SaveContext.cpp:124-135, CLASS_Transient 직접 검사는 주석 — 137-139). 저장 불가 객체는 export·import에서 빠지고(PackageHarvester.cpp:754-759) 참조는 null(LinkerSave.cpp:240-250). 디스크에서 읽으면 경고 뒤 로드(CDO·archetype 제외 — LinkerLoad.cpp:6146-6154) | 패키지 저장(Exclude)은 같은 결과(A1이 export에서 거르고 참조 null + 진단), 로드는 진단 뒤 로드 | 그래프 저장 집합은 호출자가 정한다(OF 5.1절) |
| Deprecated 저장 | 저장 불가(SaveContext.cpp:136-148 — 객체의 클래스로 판정), 그 Outer 아래도 함께(SaveContext.cpp:95-110), 참조 null, 편집기 로드 경고(LinkerLoad.cpp:6122-6131), NewObject 검사 없음, NotPlaceable도 켬(CS:152-155) | 같다(Exclude는 저장 때 뺌, 참조 null + 진단, 로드 진단) | 사용자 결정 U5 |
| 복제 | `FDuplicateDataWriter`는 객체 플래그 RF_DuplicateTransient·RF_NonPIEDuplicateTransient만 거르고 클래스 플래그는 보지 않는다(DuplicateDataWriter.cpp:69-79). Transient 클래스는 RF_Transient만 받는다(UOG:3740) | 저장 정책 Keep(스냅샷·undo·Tryout 복제) | 같다 |
| Deprecated 클래스 참조 값 | 클래스 참조(UClass 객체)는 저장 불가 판정 대상이 아니라 그대로 저장한다 | ClassRef encode 허용, decode 진단, 쓰기·텍스트·편집기 후보는 거부 | 값 보존은 같다. 새로 고르는 경로만 막는다 |
| Deprecated 클래스를 쓰는 속성 | 비Deprecated 속성이면 UHT 오류(UhtProperty.cs:2612-2631, UhtObjectPropertyBase.cs:752-756) | RMC2209(필드 retire + migrate) | Rocks에 필드 Deprecated가 없다 |
| 상속 | CLASS_Inherit에 Transient·Deprecated(OM:292-293, CC:5177) | 같다 | — |
| NonTransient | 상속된 Transient를 끈다(CS:166-169) | 없음 | 20절 결정 15 |
| Within | 런타임 check(UOG:3480), 편집기는 경고·ensure 뒤 생성(UOG:3312-3323), Rename·PreSave 검사(Obj.cpp:270·1622-1631), 부모 Within 파생 규칙(UhtClass.cs:1424-1467), 자기 자신 허용(UhtClass.cs:1442), CDO·archetype·재인스턴스 예외(UOG:3314, Obj.cpp:1626) | 생성 InvalidArgument, Outer 없으면 거부 | Result 오류, Outer 불변 |

### 18.10 텍스트·JSON

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| API | `UScriptStruct::ExportText`·`ImportText`(CH:2443·2457), `ExportTextItem_Direct`·`ImportText_Direct`(UT:587·625) | ReflectionText 모듈 | 같은 자리(리플렉션 공용) |
| struct 형식 | `(Name=val,...)`(CC:3559-3623) | 경로 대입·JSON 객체 | AS 13절 명령행 문법 유지 |
| bool | `True`·`False`, import는 Yes·No·로컬라이즈 문자열도(PropertyBool.cpp:363·389-402) | `on`·`off`·`true`·`false` | AS 13절 |
| enum | 이름, ExternalEditor면 AuthoredName(EnumProperty.cpp:159-177) | 도구 이름 | RF 3.4절 |
| 객체 참조 | `None`, 경로(PropertyBaseObject.cpp:213-217·256-263) | resolver hook | A1·A2가 논리 경로를 정한다 |
| 배열 연산 | `.Add`·`.Remove`·`.RemoveIndex`·`.Empty`(PR:1672-1679) | 대입 종류 Erase·`a[i]={}`·`a=` | 경로 문법으로 같은 일을 한다 |
| 실패 | 부분 적용(CC:3465·3483-3529), 배열은 먼저 비움(PropertyArray.cpp:1172-1206), JSON은 첫 실패에서 되돌리지 않음(JsonObjectConverter.cpp:1357-1368) | Prepare 후 일괄 게시 | RF 원칙(쓰기 실패는 미게시) |
| 모르는 키 | 무시(PR:1658-1662). JSON `bStrictMode`는 누락 필드만 오류이고 모르는 키는 늘 허용(JsonObjectConverter.cpp:1341-1354·1371-1376) | UnknownProperty 오류 | 오타가 조용히 사라지지 않게 |
| JSON 필터 | SkipFlags 기본 Transient·Deprecated(JsonObjectConverter.cpp:404-410·429-436) | 용도별 제외(Report는 Transient) | 필드 Deprecated 없음 |
| InstancedStruct JSON | `_structType`(struct 경로)과 펼친 필드, 비면 `{}`(JsonObjectConverter.cpp:265-280) | `_structType`(타입 도구 이름), 비면 null(입력은 `{}`도) | 키 이름은 맞추고 값은 타입 도구 이름 |
| FText JSON | 기본 `ToString()`, 옵션이면 NSLOCTEXT(JsonObjectConverter.cpp:148-159) | 문자열·객체 | 지역화 형태를 보존한다 |

### 18.11 InstancedStruct·struct 상속

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 레이아웃 | `TObjectPtr<const UScriptStruct>` + 힙 메모리(InstancedStruct.h:270-271) | TypeLease + 블록 | 타입 수명을 lease로 지킨다 |
| 저장 | struct 참조 + SerialSize + 데이터, 같은 타입이면 그 기본값 대비(InstancedStruct.cpp:122-164·262-288) | Record(타입 ID 포함), 통째 | Record가 타입·길이를 담는다 |
| 미등록 타입 | 경고 후 건너뛰고 빔(InstancedStruct.cpp:233-249) | 기본 거부, 정책으로 비움 | RF 결정 9와 같은 꼴 |
| 객체 참조·중첩 | 허용 | 참조·InstancedStruct·Required 금지, 깊이 합 | 간선 모델과 고정 크기 frame 불변식 |
| Base 제한 | 메타데이터 BaseStruct, 로드 검사 없음(InstancedStruct.h:19-29). C++은 `std::is_base_of` + `checkf(IsChildOf)`(InstancedStruct.h:316-368), UHT가 BaseStruct 자동(UhtStructProperty.cs:616-636) | 쓰기·decode 검사, `static_assert(IsBaseOfV)` | 잘못된 데이터를 로드에서 드러낸다 |
| struct 상속 | `UStruct::SuperStruct`(CH:514), PropertyLink가 super 포함(CC:1036-1099, UT:7134-7144), USTRUCT base 하나(UhtScriptStruct.cs:1097-1101), 비USTRUCT base는 `#if CPP`로 숨김(:1100) | 펼침, 리플렉션 base 하나 + 필드 없는 비리플렉션 base | Clang이 모든 base를 본다 |
| TSubScriptStructOf | 있음(SubScriptStructOf.h:105) | 밖 | Sparks 데이터 테이블 단계 |

### 18.12 Text

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 저장 | Flags + HistoryType, Base 이력은 namespace·key·source(Text.cpp:950·962-988, TextHistory.cpp:905-912), 이력 종류 여럿(TextHistory.h:24-42) | 잎 넷(비어 있음 따로)과 조합 이력 형태 하나(Format·숫자·대소문자 — Localization 4.9절 LZ7) | 지역화 설계 범위를 최소로 |
| 식별·재발급 | namespace + key. 편집기 저장 때 패키지 namespace가 어긋나면 새 GUID 키를 발급하고(복제한 에셋의 키 충돌 방지), 키가 비어도 발급한다. 복제(PPF_Duplicate) 중에는 발급하지 않는다(TextHistory.cpp:868-893) | TextId(Guid), 재발급 규칙은 열린 문제 | Localization Catalog 설계 |
| invariant | HistoryType None + 문자열(Text.cpp:969·976-988) | 형태 1 | 같다 |
| 텍스트 | `INVTEXT`·`NSLOCTEXT`(Text.cpp:2052-2059, TextHistory.cpp:1151-1176) | 명령행 Invariant, JSON 문자열·객체 | AS 13절·JSON |
| 비교 | 문화 불변·지역화·빈 값·문자열 표 여부가 다르면 다름, 지역화는 identity(같은 포인터), 편집기(GIsEditor)·invariant면 표시 문자열 비교(TextProperty.cpp:63-121) | wire byte | RCM 63행 |
| Sparks | — | Text는 저장 불가(SL 15절) | B9l은 C++ 에셋 데이터(UI CU8)용 |

### 18.13 bitfield

| 항목 | UE 5.8 | Rocks | 다른 이유 |
|---|---|---|---|
| 접근 | FieldSize·ByteOffset·ByteMask·FieldMask(UT:2596-2603), mask 읽기·쓰기(UT:2682-2709) | 생성 접근자 | raw offset 비공개 |
| 생성 코드 | `X_SetBit(void*)`로 비트를 세우고(UhtBoolProperty.cs:322-332, params :220-233) 0 버퍼에서 바이트를 찾음(PropertyBool.cpp:98-117) | `Get_`·`Set_` 정적 함수 | 멤버 포인터 불가 문제를 다른 방식으로 |
| 형식 | 폭 1만(UhtPropertyParser.cs:1047-1053), uint8·16·32·64는 uint8 크기 bool(UhtByteProperty.cs:252-262, UhtUInt32Property.cs:72-78), `bool : 1` 거부(UhtBoolProperty.cs:340-343) | 같다 | 사용자 결정 U5 |

## 19. A 단계와 다른 소비자

| 소비 단계 | 쓰는 것 | 하위 단계 | 근거 |
|---|---|---|---|
| A1 | 저장 불가 객체(Transient·Deprecated)의 export 제외(`IsUnsaveableObject`)·참조 null(저장 정책 Exclude), 로드 진단 | B9h2 | AS 150·154행, 9.2절 |
| (CU4·Tryout·스냅샷) | 저장 불가 객체 보존(저장 정책 Keep) | B9h2 | 9.2절 |
| A1 | weak 참조 저장 정책(Admit의 Null) | B9d1 | OF 5.3절 |
| A1 | decode 정책 선택(`unknownClass`·`unknownStructType`) | B9d2·B9j | RF 결정 9와 같은 자리 |
| A1 | Tags 키 방식(플래그면 예약 비트 512) | (B9h 비트만) | AS 169행 |
| A2 | `asset-new`·`asset-set`·`asset-info` 값 표기, resolver, 대입 묶음(staged 대상 포함), 용도 | B9i3 | AS 571-574행 |
| A2 | `asset-duplicate`의 DuplicateTransient 계열 제외 | B9h1 | AS 97행 |
| A2 | Map 항목 대입·제거(`prop[k]=v`, `--erase`) | B9f3·B9i3 | 1.5·10.4절 |
| A2·A4 | 타입 도구 이름(`asset-new <Type>`, `--type`) | B9d2 | AS 571·573행 |
| A4 | TargetProfile·CookSettings JSON 로드(위치 진단, 재정의 병합) | B9i4 | AS 301-302행 |
| A5 | Atomic 차이 단위(미러 16종), Transform 멤버 단위, Atomic 되돌리기 통째(struct 통째 되돌리기 후속과 함께) | B9b | RCM 62·64·70행 |
| A5 | `Downscale` 플랫폼별 값(`OrderedMap<Name, float>`) | B9f2·B9c2 | AS 451행 |
| A5 | `OodleTextureSdkVersion`(UE FName, 계약) | B9c2 | AS 453행 |
| A5 | SRGB 함께 저장(묶음 들여다보기·덧붙이기), override 경로 기록 | B9i3 | AS 408행, RCM 62행 |
| A5 | 숨김 열거자 → InvalidSetting | B9i3 | AS 435행 |
| A6 | 검증 보고 출력(선택 — JsonWriter 직접 출력도 된다) | B9i4 | AS 1절 A6 |
| (World) | 부착 계층 영속화 재검토(결정 21), 외부 객체 패키지의 weak import | B9d1 | RF 1023행 |
| (Sparks) | `T?`(같은 저장 단위 안 weak)·`Map`·`Set`·`Class<T>`·`@tableRow`(`OrderedMap<Name, InstancedStruct<>>`), Tag → `tags::Tag`, TagSet → `tags::TagSet`(ScriptRuntime 18장 22.5절 — `Tag?`는 빈 `tags::Tag`), `Row<T>` → Name(`Row<T>?`는 None Name — Optional<Name>을 쓰지 않는다, SL 19절 SD19) | B9c·B9d·B9e·B9f·B9j | SL 311·481-484·495·1090·1115행 |
| (UI) | CU4 map key 경로(인코딩 가능한 key 단계), CU8 Text(DeepClone) | B9f3·B9l | UI 7절 CU4·CU8 행 |
| (Prefab) | override 단위 정규화(`OverridePaths` — Map·Set은 기록기가 key 단위를 직접 추출), 대입 묶음·분리 경로로 `ApplyPathWire`, decode 정책 `skippedFlags`(복제 제외 필드 건너뛰기) | B9i·B9h1 | [Prefab](Prefab/03-ArchetypeSpawnOverride.ko.md) 3.3·3.5절(PF2·PF4) |

AS 514행 MinMagFilter·MipFilter는 닫힌 값 집합이므로 enum(B3)으로 충분하다(Name 소비자가 아니다). B9j·B9k·B9l·B9m은 A 단계 소비자가 없지만 사용자 결정대로 A0-G 앞에서 끝낸다.

## 20. 결정 기록과 열린 문제

**사용자 결정**

| 번호 | 날짜 | 결정 |
|---|---|---|
| U1 | 2026-11-15 | 범위: 공백 분석의 B9a–B9l 전부 + bitfield bool(B9m). TLazyObjectPtr 제외. 분석 4절 항목(CU1·2·3·5·6·9, Replicated, Instanced, Config, CDO, 객체 단위 EditorOnly, Sparks 바인딩, custom Serialize)은 밖 |
| U2 | 2026-11-15 | 이름 "리플렉션 B9"(하위 단계 B9a… 순서 = 의존 순서), 위치 A0-O 직후·A0-G 앞, 기준 UE 5.8, 하위호환 없음 |
| U3 | 2026-11-15 | ObjectRefMap(B9f4)을 B9에 포함 |
| U4 | 2026-11-15 | Core Transform3f·Transform3d와 미러를 더하고 Atomic. 혼합 정밀도 `Transform`은 UE FTransform처럼 멤버 단위. 미러 17종 중 16종 Atomic |
| U5 | 2026-11-15 | UE와 같게: bitfield는 부호 없는 정수 4종(uint8·16·32·64)의 폭 1을 받고 `bool b : 1`은 거부, SaveGame은 멤버마다 표시, Deprecated 클래스 객체는 패키지 저장 때 뺀다 |
| U6 | 2026-11-15 | 컨테이너 이름 OrderedMap·OrderedSet(주석에 "삽입 순서 — 키 정렬 아님") |
| U7 | 2026-11-15 | Map·Set·정적 배열의 차이 단위는 B9에서 통째(key·원소 단위는 A5·prefab 후보), Name은 Core Name 규칙·차이 저장 같음은 표시 byte, 명령행 Text는 Invariant만 |

U5 경위(2026-11-15): 개정 지시의 "`uint8 b : 1`만"은 조정자가 선택지 설명에 잘못 쓴 문구였고, 사용자가 고른 기준은 "UE처럼"이다. UHT는 uint8·16·32·64 폭 1 bitfield를 모두 uint8 크기 bool로 받는다(UhtUInt32Property.cs:76-79 등 — 18.13절, 조정자 확인).

U5의 Deprecated 저장 범위: UE의 저장 불가 판정은 패키지 저장 규칙이고 복제는 클래스로 거르지 않으므로(18.9절), "저장 때 뺀다"는 패키지 저장(저장 정책 Exclude)에 적용하고 스냅샷·undo·Tryout 복제(Keep)는 보존한다(조정자 결정 2026-11-15).

**설계 결정(교차검증 반영, 권고안으로 진행)**

1. 종류 성질 표는 MetaSchema constexpr 하나이고, MetaCompiler가 생성하는 대조 헤더를 ToolTests가 컴파일해 C#·C++ 표를 양방향으로 대조한다(1.3절).
2. Rocks `Atomic`은 통째 단위이며 UE `immutable`·native 결과를 따른다. UE `Atomic`의 깊은 전체 쓰기에 대응하는 의미는 없다(3.1절).
3. Name 복원은 1단계 수집 → 2a 일괄 intern → 2단계 소비. pool 한도 실패는 2a 실패다(4.1절).
4. Name 길이 상한은 UE 5.8과 같은 규칙이다: 번호 접미를 뗀 base가 1,023 UTF-16 단위 이하(UE 이름 전부 수용 — 처음 확정안의 "UTF-8 3,072 byte"는 번호 접미를 빠뜨려 base 3,069 byte + `_2147483646`인 UE 이름을 거부했다. B9c2 리뷰 반영, 조정자 결정 2026-11-16).
5. WeakObjectRef는 같은 그래프 안만 보존하고, 정책별 처리는 5.1절 표다. Include는 지연 덮어쓰기로 순서와 무관하게 한다.
6. ClassRef의 영속 값은 TypeId, 검사는 쓰기·encode·decode 1단계, 미등록은 정책(키 위치는 늘 거부).
7. 타입 도구 이름 하나를 asset 명령·ClassRef·InstancedStruct·Sparks가 같이 쓴다(5.2절).
8. Optional wire는 전용 tag(present + 값), 위치는 필드·멤버만, 내부에서 참조 제외(6절).
9. Map·Set은 Core OrderedMap·OrderedSet, 키 제한(실수·참조·struct 제외), 순서 포함 byte 같음, 키 위치는 값 대체 정책 없음(7절, 1.7절).
10. 경로 key는 wire payload를 담는 `PathKey`, 문자열은 따옴표 없는 schema 해석(1.5절). 진단 경로는 삽입 순번(1.6절).
11. 정적 배열은 정확히 N, ObjectRef 원소 허용(8절).
12. 새 필드 플래그는 전파하지 않는다(UE와 같다). 포함 필터는 멤버마다이고 Atomic struct만 통째다(9.1절).
13. 저장 불가 객체(Transient·Deprecated와 부분 트리)는 저장 옵션 `unsaveable`로 다룬다. Exclude(기본, 패키지 저장)는 저장 집합에서 거부·참조 null + 진단이고 A1이 export에서 거른다. Keep(스냅샷·undo·Tryout 복제)은 보존한다. 로드는 Transient·Deprecated 노드 모두 진단 뒤 로드한다(9.2절, 조정자 결정 2026-11-15 — UE 5.8 동작).
14. Deprecated 클래스를 가리키는 필드는 RMC2209(필드 retire + migrate).
15. UE `NonTransient` 대응은 두지 않는다. Rocks의 다른 상속 플래그(WorldOnly)도 끄는 지정자가 없고, Transient 클래스는 런타임 도우미 타입이라 저장 가능한 파생 수요가 아직 없다. 필요해지면 형식 변경 없이 지정자로 더할 수 있다.
16. Within은 `OuterSummary` 타입 칸과 생성 정체성 규칙의 한 단계로 판정하고, 철자는 Binds처럼 Clang으로 푼다(9.2절).
17. ReflectionText는 새 모듈, 용도별 출력·입력 제외 플래그(UE `ShouldPort` 대응, Edit 입력은 Transient만 제외), 대입 묶음은 Prepare → 들여다보기·덧붙이기 → Publish. Prepare·Append가 새 대상을 고정하고, Publish는 변경 표지 확인 → 묶음 구간에서 대상 재확인·관찰자 묶음 예약 → 무할당 게시다. 그래서 게시 단계는 실패하지 않는다(10절, 조정자 결정 2026-11-15).
18. 명령행 대입 종류 Set·Unset·Erase, `none`은 참조·ClassRef·InstancedStruct null 전용, Flags는 `+`, escape 표는 하나(10.4절).
19. JSON import는 struct 병합·그 밖 통째 교체, Map은 선택 `MergeByKey`(10.4절).
20. InstancedStruct 내용은 참조·Registry 컨테이너·InstancedStruct·Required·WorldOnly 소유자 요구(`RequiresWorldOnlyOwner`)가 없는 struct, 위치 깊이 + 내용 깊이 ≤ 16(11절).
21. struct 상속은 펼침, 리플렉션 base 하나 + 필드 없는 비리플렉션 base, struct 멤버 thunk는 소유자 명시(12절).
22. Text는 잎 셋 + 형태 byte, Registry 경계·FieldValue 반출은 DeepClone(13절).
23. bitfield는 생성 접근자, offset 없음, NATIVE bitfield 허용(14절).
24. ClassRef의 Deprecated 거부는 쓰기·텍스트·편집기 후보에만 둔다. encode는 허용하고(로드한 값을 다시 저장할 수 있다) decode는 `DeprecatedType` 진단을 낸다(5.2절, 조정자 결정 2026-11-15 — UE도 클래스 참조 값을 저장한다).
25. 대입 묶음의 준비 단위는 셋(참조 없는 값 부분 트리, 단일 참조 위치의 간선 변경, Registry 컨테이너의 새 버퍼·간선 차이)이고, 게시는 간선마다 장벽·관찰자 기록을 적용한다(10.2절).
26. 값이 같은 ReadOnly 대입은 무동작이고 override 경로에 넣지 않는다. `asset-info` → `asset-set` 왕복은 값 보존을 뜻한다(10.1·10.4절).
27. Admit에서 weak는 slot 캐시를 쓰지 않고, hook의 Import 응답은 null + 진단으로 받는다(5.1절).

**열린 문제(이 단계 밖에서 정한다)**

- weak import(로드를 강제하지 않는 외부 weak): World 외부 객체 패키지(UE OFPA 대응)를 만들 때 필수다. UE는 같은 outermost의 다른 패키지와 쿠킹에서 weak 대상을 import로 보존한다(PackageHarvester.cpp:1106-1115). 요구 주체는 World·Sparks다.
- TextId 정체성: 복제 때 유지·재발급, 누가 발급하는가(UE는 편집기 저장 때 재발급 — TextHistory.cpp:868-893). 지역화 설계(gather 파이프라인)와 함께.
- Map·Set·정적 배열의 key·원소 단위 차이 저장(A5). prefab 몫은 닫았다(2026-11-28): prefab override에서 Map·Set은 key 단위(기록기가 `Publish`의 옛 값/새 값을 비교해 직접 뽑는다 — 10.2절 정규화는 그대로), 정적 배열은 통째다([Prefab](Prefab/03-ArchetypeSpawnOverride.ko.md) 3.5절, D4·D5·D16). A5 패키지 차이 단위는 A5에 남는다.
- 패키지 name 표(Name 문자열 중복 제거): A1이 크기를 재고 정한다.
- struct 키(생성 해시·같음)·실수 키: 소비자가 생길 때.
- InstancedStruct가 참조 struct를 담는 Registry 관리 변형, `TSubScriptStructOf` 대응(Sparks 데이터 테이블 단계), `SoftClassRef`(Sparks 단계).
- Text의 문자열 표·Format 이력 영속.
- ~~A5 클래스 기본값·prefab의 Transient·Within 템플릿 예외(UE CDO·archetype 예외).~~ 닫음(2026-11-28 — 9.2절, 원형이 객체가 아니라 예외가 없다).
- CU4의 소유형 경로(`OwnedPropertyPath`)와 Record 형식.
- "Sparks 저장 가능 대응 ⊆ 성질 표" 대조 시험(Sparks 단계).
- 타입 도구 이름 공간의 enum: B9d2는 클래스·struct만 넣었다. Sparks가 enum을 타입 이름으로 쓰므로 enum을 같은 이름 공간에 넣을지(넣으면 기존 클래스·struct 이름과 새 충돌이 생긴다)는 Sparks 바인딩 단계(CU8)가 정한다.
- reparent된 클래스: Base를 바꾼 뒤 옛 ClassRef 값은 Base 파생 위반이라 정책과 무관하게 로드가 실패한다. 고치는 경로(migrate 또는 A1 decode 정책 선택)는 A1이 정한다.
- 사용 중인 Registry 사이 값 복사 일반 API(Text DeepClone 외 Name 토큰 pool 일치 등)는 Tryout 복제 설계와 함께.
- `asset-info` 출력 재입력의 override 기록: 값이 같아도 override 경로로 기록되어 A5 뒤 기본값 전파가 끊긴다. A5가 기준 차이 출력과 함께 정한다(재입력 시 기준과 같은 값을 기록하지 않는 옵션 등).
- Sparks 필드·struct 멤버의 SaveGame 표시 주체: SL `@save`(SL 2.4절)는 영속 표시다. 결정 U5(멤버마다 표시)에서 Sparks struct 멤버를 누가 SaveGame으로 표시하는지는 Sparks 단계가 정한다.
- Tryout 복제에서 Transient 클래스 객체의 처리: B9는 Keep(보존)으로 정했다. Tryout이 그 객체를 다시 만드는 쪽을 원하면 Tryout 복제 설계에서 정한다.
- Deprecated 클래스 ClassRef 값의 같은 값 재기록(B9h2 묶음 리뷰): 쓰기는 Deprecated를 거부하지만 지금 값과 같은 값은 받는다(FieldValue 쓰기·생성 live·staged 쓰기는 무동작, 경로 원소·멤버 쓰기는 지금 값과 대조). 텍스트 대입 묶음(B9i)·undo·붙여넣기 재적용도 같은 규칙을 지켜야 한다 — B9i 시험 목록에 적었다. Map 값 경로 쓰기(`PathWrite`)는 지금 값을 보지 않아 Deprecated를 늘 거부한다. B9i는 쓰기 전에 지금 값과 비교해 같으면 쓰지 않는 쪽으로 정했다(B9i 묶음 리뷰 반영 — 단일 값 `m[k]=v`와 Array·Set·Map 통째 목록 모두, 10.2절). undo·붙여넣기(CU4)도 같은 방법을 쓴다.
- B9i가 남긴 일과 맡을 단계(B9i 묶음 리뷰 반영 2026-11-17):
  - `asset-info`의 `<경로>=<값>` 줄 출력(10.4절)과 그 출력 → `asset-set` 왕복·A2 표기 시나리오(AS 13절 `SourceColorSettings.ColorSpace=sRGB`) 시험 → A2(에셋 명령). 값 표기·경로 표기·대입 묶음·ReadOnly 호출 끝 대조는 B9i에 있다.
  - StructRefArray 원소 추가(대입 묶음의 `items[i]={}`·JSON import의 원소 배열) → B9i5에서 했다(10.2절 "구현(B9i5)에서 정한 점").
  - 컨테이너 단위 게시의 남는 원소 재확인 완화(B9i 리뷰 L1) → B9i5에서 했다(같은 곳 — 새로 들어오는 대상만 재확인).
  - 지운 StructRefArray 원소의 Undo 내용(PublishedAssignments가 지운 원소의 값·참조를 돌려주는 것 — 지금은 지운 원소 수와 index만 게시에 쓰고 내용을 남기지 않는다) → CU4(Undo).
- B9j가 남긴 일(맡을 단계):
  - `InstancedStruct<Base>`(Base 해석·파생 판정·RMC2308) → B9k에서 했다(12절 "구현(B9k)에서 정한 점" — 파생 판정은 `IsStructA` 대신 `TypeLease::IsA`).
  - 차이 저장(같은 타입이면 기준 대비 멤버 차이 — UE 방식, 11절)과 InstancedStruct 안 멤버의 override 경로(지금은 InstancedStruct에서 자른 통째 단위) → A5.
  - 상자(DetachedValue)에서 시작한 형 바꾸기의 깊이 합: 상자가 원래 자리의 위치 깊이를 기록하도록 고쳤다(B9j–B9m 묶음 리뷰 S1).
  - 객체 문맥 판 문자열 경로는 상자 시작 위치를 받지 않는다(Unsupported).
- B9k가 남긴 일(맡을 단계):
  - base 배치 변경 때 파생 버전 올림은 강제하지 않는다(12절 "구현(B9k)에서 정한 점"). 표현이 바뀐 base 필드의 마이그레이션 지원(파생마다 Migrate를 쓰지 않고 base 쪽 하나로)은 그런 소비자(Sparks 데이터 테이블 행 base)가 생길 때.
  - import struct의 `base`가 import 범위에 있는지는 descriptor 읽기에서 따로 대조하지 않는다(그 struct를 base로 쓰는 쪽은 import struct의 상속 포함 전체 필드를 쓰고, 런타임 등록이 base 레코드를 요구한다). 필요하면 descriptor 무결성 검사와 함께.
- B9l이 남긴 일(맡을 단계):
  - 명령행 출력의 Localized Text(지금 Unsupported — JSON으로만 나타낸다)와 `asset-info` 줄 출력의 Text 표기 → A2(에셋 명령).
  - Integer·Format 이력의 영속(문자열 표·Format 이력 영속은 위 항목) — 지금은 encode Unsupported.
- B9m이 남긴 일(맡을 단계):
  - bitfield bool의 Optional·배열·Map 자리는 C++에서 만들 수 없으므로 없다. 폭이 1보다 큰 정수 bitfield PROPERTY(UE도 받지 않는다)는 소비자가 생길 때.
  - 다른 모듈 파생의 상속 bitfield는 MetaCompiler 시험(`Meta.ImportedBitfieldUsesBaseAccessors` — 생성 헤더가 검증 컴파일을 통과)까지만 본다. 런타임 그래프 왕복은 두 리플렉션 모듈을 묶는 시험 fixture 구성이 필요해 그런 시험 모듈 구성이 생길 때 더한다.
- 경로 key 텍스트의 제어 문자: 따옴표 안 escape는 `\\`·`\"`·`\n`·`\r`·`\t`뿐이라(1.5절, 사용자 결정 2026-11-16) 그 밖의 제어 문자(0x00–0x1F 중 셋을 뺀 것, 0x7F)를 담은 String·Name 키는 문자열 경로로 쓸 수 없다(FormatPropertyPath Unsupported — PathKey로는 다룬다). UE에 없는 `\u` 표기를 둘지는 그런 키를 쓰는 소비자(asset-info 출력)가 생길 때 정한다.

## 21. 문서 반영 목록

**이 문서를 넣을 때 함께 고친 곳**(아직 구현하지 않은 내용은 "리플렉션 B9가 더한다·바꾼다"는 연결로 적었다)

| 문서 | 위치 | 고칠 내용 |
|---|---|---|
| RF | 3행 머리 | 리플렉션 B9 문서 연결 |
| RF | 2.1절(109행) | 타입 지정자 `Name="…"`·`Within="…"` 값 규칙(Clang 해석) |
| RF | 2.2절 표(113-120행) | Atomic·Transient·Deprecated·Within·타입 `Name` 행 또는 이 문서 연결 |
| RF | 2.3절 표(128-134행) | 필드 플래그 4종, Required 허용 범위(ClassRef 등)와 DuplicateTransient 조합 거부 |
| RF | 3.4절 185행 | enum underlying 8종(RMC2401 뜻 변경) |
| RF | 3.5절 194-217행 | ValueKind 목록·`FieldSchema.key`·등록 규칙·키 대상 |
| RF | 4.1절 242행, 4.6절 | 상속 금지 → 12절, 깊이 규칙에 InstancedStruct 합, struct 등록의 base·Atomic mask |
| RF | 5.1절 382행 | 배열 원소 종류에 Int8·Int16·Name·WeakObjectRef·ClassRef·InstancedStruct·Text |
| RF | 5.4절(397-403행) | wire 14–18, 원소 tag 허용 목록 |
| RF | 6.1·6.2·6.4절 | 참조 문맥의 weak 쓰기·읽기, 2a Name intern, 관찰 struct의 Name 제한, 진단 경로의 삽입 순번 |
| RF | 7절 647·650행, 7.1절 | `PathStep` 선택자·key 단계, "도구 계층" → ReflectionText, 대입 묶음 게시(`BeginBatchPublish` — 대상 고정·재확인·관찰자 예약·준비 단위), 새 종류 경로 연산 |
| RF | 10절 표(956-974행) | 15절 진단 |
| RF | 11절 | 리플렉션 B9 단계 연결 |
| RF | 12절 결정 4(1006행)·21(1023행)·22(1024행) | B9k로 열림, WeakObjectRef PROPERTY 가능(계층 결정은 World), struct 차이 단위는 Atomic, 세이브게임 "전부" = 기준 차이 없음·필드 범위는 SaveGame |
| RF | 12절 열린 문제 1032·1033·1036행 | TMap·TSet, FText·클래스 참조, 배열 기능(정적 배열·원소)을 지우고 이 문서로 연결. `ScriptName`·`SoftClassRef`·`EditFixedSize`·Instanced·overridable 배열은 남김 |
| RCM | 18행·81행(2단계) | `ClassRef<Base>` 영속 값 타입은 B9d, 등록 핸들 캐시는 2단계 |
| RCM | 62·64·70행 | 3.3절 정정 문구 |
| RCM | 65행 | 복제는 DuplicateTransient 계열을 뺀다(override 집합도), 세이브게임 필드 범위는 SaveGame |
| OF | 1.2·1.3절 | `RegistryOptions::names`(NamePool 빌림·수명), `ObjectAllocator()` |
| OF | 1.5절 정체성 규칙 6–9 | Within 단계, `OuterSummary` 타입 칸 |
| OF | 4절 | includeFlags(멤버마다)와 2c 제외 |
| OF | 5.2·5.3절 | 저장 옵션 `unsaveable`(Exclude·Keep), 정책별 weak 처리 표(Admit의 weak는 slot 캐시 없음·Import는 null), Include 지연 덮어쓰기(지연 항목·메모리 청구), `ExternalReferenceInfo::weak`와 예시 hook의 weak 분기, 저장 불가 객체 참조 null(진단 값 3·4) |
| OF | 5.4절 | Transient·Deprecated 노드 로드 진단·그래프 안 Within·Name 수집과 2a 몫 청구, 2a의 Name intern·기준 Outer Within |
| OF | 5.5절 | weak 간선은 도달 검사에 넣지 않음 |
| OF | 5.6절 | Set·Map·StaticArray 원소, Map 값·Optional·InstancedStruct Record의 누계 |
| OF | 5.7절 | 2a Name pool 한도, Transient·Deprecated·Within 오류 위치 |
| AS | 1절 단계 표 | A0-O와 A0-G 사이에 "리플렉션 B9" 행 |
| AS | 5.1절, 150·154행 | export 집합 구성이 `CollectInners` 결과를 `IsUnsaveableObject`로 거름(저장 정책 Exclude — `CollectInners`는 그대로), 패키지 안 weak 저장 규칙 |
| AS | 6.1절 233행 | 관찰 대상에 ObjectRefMap 값 |
| AS | 301-302행 | TargetProfile·CookSettings JSON은 ReflectionText(B9i), 재정의 병합 |
| AS | 451·453행 | Downscale은 Map + Name, OodleTextureSdkVersion은 Name 필드 |
| AS | 13절(571-600행) | 타입 도구 이름, `--unset`·`--erase` 목록 옵션, Map `k:v`(첫 `:`), Flags `+`, key 경로 문법, escape 표, asset-info 출력(`<경로>=<값>`·`--json`·`--all`) |
| SL | 20·482-484행 | 컨테이너 = OrderedMap·OrderedSet, `Class<T>` = ClassRef, 타입 도구 이름, 키 제한(실수 키 불가) |
| SL | 24·213·495행 | 객체 `T?` 필드 = 같은 저장 단위 안 WeakObjectRef, 셀 사이는 World 영속 참조 |
| SL | 1115·1198행 | 저장 가능 타입의 C++ 대응(Tag → `tags::Tag`, TagSet → `tags::TagSet`, Row<T> → Name, `?`는 None·빈 Tag) |
| UI | 7절 CU8 행 | 낡은 "bool·정수·실수·Guid·String·ObjectRef만" 서술 정정 — 반영 완료(UI 초안 2.0의 CU8 행이 이미 고친 서술이다) |
| UI | 7절 CU4 행 | map key 경로는 B9f3(인코딩 가능한 key 단계) |
| EIP | 2.3절(133-139행) | authoring LocalTransform은 `Transform`(혼합 — 2026-11-17부터 모든 성분 double), Transform3f·Transform3d는 같은 실패 규약의 단일 정밀도 값 타입 |
| EngineRuntime | 130·271행 | 부착 계층 "WeakObjectRef 뒤 저장 안 됨" → WeakObjectRef PROPERTY 가능, 결정은 World 단계 |
| CoreDataFoundations | Json 절 | `JsonWriter::Float`, `JsonValue::Position` |
| Implementation/ReflectionMetadata.ko.md(RM) | 지정자 표(85-100행 부근)·struct 절(141-145행)·descriptor 절(198-202행)·65·67행 | 새 지정자·descriptor 키·PROPERTY 거부 목록·상속 규칙(단계별 구현 때) |
| Implementation/Serialization.ko.md | 55행 부근 | 새 wire·ValueArray 원소 확장 |
| Implementation/HashCollections.ko.md | — | OrderedMap·OrderedSet |
| Implementation/Name.ko.md·NameTextImplementation.ko.md | Name.ko.md 35행 | "직렬화 연결은 별도 정의" → Name 필드 영속 규칙(4절), `TryFind`·`NameTextEquals` |
| Implementation/ObjectLifecycle.ko.md | 생성 규칙 | Within·저장 불가 클래스 |
| Implementation/FoundationStatus.ko.md | — | 리플렉션 B9 상태 |
| 코드 주석 | `CORE/Math/Transform.h` 머리, `TypeRegistry.h` struct 플래그 주석 | B9b1·B9b2 커밋에서 |

**다른 세션에 넘김(이 세션은 고치지 않는다)**

- Docs/Design/ShaderSystem 4·5·11절(나누기 전 98·101·268·653행): 고정 순서 "A0-B → A0-O → A0-G → A1–A6 → 화면 마일스톤"과 상태 서술에 리플렉션 B9(A0-O 다음, A0-G 앞)를 넣는다. 셰이더 세션 소유 문서다.

**조사 기록 정정**

- 이 단계 착수 전 공백 분석(저장소 밖 조사 문서)의 Atomic 서술 "CC:1984-1988 — 하나라도 다르면 멤버 전부"는 틀렸다(그 문서도 고쳤다). UE Atomic 태그 저장은 같은 멤버를 건너뛴다(CC:2016-2029). 수학 타입의 통째 저장은 native Serializer·Immutable 이진 경로가 만든다(18.2절).

## 22. 리뷰 반영 기록

교차검증 A(UE 대조)·B(Rocks 정합)·C(소비자)의 지적과 처리다. "반영"은 해당 절에 설계로 넣었다는 뜻이다.

| 지적 | 요지 | 처리 |
|---|---|---|
| A H1 | 텍스트 복사 출력의 DuplicateTransient·NonTryoutDuplicateTransient 제외 누락 | 반영: 용도별 제외(10.1절 표), 18.8절 |
| A M1 | Rocks Atomic ≠ UE Atomic | 반영: 3.1절 "UE Atomic과의 관계", 공백 분석 정정 기록(21절) |
| A M2 | Optional UE 저장 서술 오류, JSON null 차이 | 반영: 6절·18.5절 |
| A M3 | weak 외부 import의 실제 소비자(외부 객체 패키지·쿠킹) | 반영: 18.4절, 20절 열린 문제 |
| A M4 | TextId 재발급 규칙 누락 | 반영: 13절·18.12절, 20절 열린 문제 |
| A M5 | UE NonTransient | 반영: 대응 없음으로 결정(20절 결정 15), 18.9절 |
| A M6 | Deprecated 클래스를 쓰는 속성의 UHT 오류 | 반영: RMC2209(9.2절) |
| A M7 | Transient의 CDO·archetype 예외 | 반영: 9.2절(A5·prefab에서 다시 정함), 20절 |
| A L1 | FName은 정확히 ASCII만 | 반영: 4절·18.3절 |
| A L2 | NAME_SIZE는 UTF-16 단위 | 반영: 상한 3,072 byte(4절, 결정 4) — B9c2 리뷰에서 번호 접미를 뗀 base 1,023 UTF-16 단위(UE와 같은 규칙)로 바꿨다 |
| A L3 | Name None 출력 | 반영: `None` 출력(4절) |
| A L4 | weak 로드 불일치 정책 | 반영: InvalidArgument로 명시하고 차이 기록(5.1절·18.4절) |
| A L5 | 인용 정밀도 | 반영: 18절 인용 행 정정(CheckValidObject 913행, CC:3548-3553 등) |
| A L6 | Optional 위치 차이 | 반영: 18.5절 |
| A L7 | TSet도 원소 단위 차이 | 반영: 7.2절·18.6절 |
| A L8 | JSON 키 표준화·strict 모드 | 반영: 18.6·18.10절 |
| A L9 | Within 세부(직접 Outer, 자기 자신, 예외) | 반영: 9.2절·18.9절 |
| A L10 | 텍스트 배열 연산·Map import 실패 | 반영: 10.4절 연산 대응, 18.6·18.10절 |
| A L11 | InstancedStruct JSON `_structType` | 반영: 키 이름을 UE와 맞춤(10.4절) |
| A L12 | 비USTRUCT base `#if CPP` | 반영: 필드 없는 비리플렉션 base 허용(12절) |
| A L13 | FText 비교의 GIsEditor | 반영: 18.12절 |
| B H1 | InstancedStruct 동적 깊이 | 반영: 담긴 struct의 InstancedStruct 금지 + 깊이 합 검사, encode는 InvalidArgument(11절) |
| B H2 | 대입 묶음 게시 실패 | 반영: 변경 표지 → 관찰자 묶음 예약 → 무할당 게시, B9i2 선행 커밋(10.2절·16절). 대상 생존 재확인은 반영 확인 리뷰 H1에서 더함 |
| B H3 | Include에서 weak 결과가 순서에 좌우 | 반영: 지연 덮어쓰기와 정책별 표(5.1절) |
| B M1 | Name 2a 작업량·관찰 struct | 반영: 4.1절 |
| B M2 | Map 키 대상 칸 | 반영: 1.1절 키 대상, B9f2 |
| B M3 | 값 대체 정책으로 키 중복 | 반영: 키 위치는 늘 거부(1.7절) |
| B M4 | 원소·Map 값 자리 InstancedStruct wire | 반영: u64 길이 + 내용(1.2절) |
| B M5 | Within 판정 자리 | 반영: `OuterSummary` 타입·정체성 규칙(9.2절) |
| B M6 | 최단 실수 표기는 이미 Core에 있음 | 반영: B9i1 = `JsonWriter::Float`, 명령행은 StringBuilder `"{}"`(10.1절) |
| B M7 | InstancedStruct 안 Required | 반영: 담기 조건 `ContainsRequired` false(11절) |
| B M8 | descriptor 형식 변경 | 반영: 1.8절 |
| B M9 | 진단 경로의 Map 항목 | 반영: 삽입 순번(1.6절), frame 일반화(B9f2·B9g) |
| B M10 | struct 멤버 thunk 캐스트 | 반영: 소유자 명시 인자(12절) |
| B M11 | allocator 조회 API | 반영: `ObjectAllocator()`(1.7절, B9e) |
| B M12 | Optional FieldValue·aggregate | 반영: kind = 내부 종류 + present, 성질 표 "통째 FieldValue" 열(1.1·1.3절) |
| B L1 | `IsBaseOfV` 서술 오류 | 반영: `static_assert(IsBaseOfV)`(12절) |
| B L2 | UE weak 쿠킹 import | 반영: 18.4절 |
| B L3 | pool 없는 Name 비교 | 반영: `NameTextEquals`·분해 공개, `TryFind` 반환 규칙(4절) |
| B L4 | 세이브게임 로드의 2c | 반영: includeFlags 밖 필드 제외(9.1절) |
| B L5 | "세이브게임 전부 저장" 문구 충돌 | 반영: 9.1절, 21절(RF 결정 22·RCM 65행) |
| B L6 | RegisterStruct flags mask | 반영: 1.1·3.1절 |
| B L7 | ClassRef Deprecated 거부의 단계 | 반영: B9h2에 둠(5.2절·16절) |
| B L8 | 파생 조회는 `IsA`가 있음 | 반영: `IsA` 사용, 새 조회는 struct용 `IsStructA`만(5.2·12절) |
| B L9 | 정적 배열 NATIVE 형질 | 반영: 8절 |
| B L10 | Within 철자 해석 | 반영: Binds와 같은 Clang 해석(9.2절) |
| B L11 | ExternalReference 사유 칸 | 반영: 진단 값 0–4 정의(15절) |
| B L12 | Map `:`·escape | 반영: 첫 escape되지 않은 `:`, escape 표(10.4절), AS 13절 개정(21절) |
| B L13 | OrderedMap API 이름 | 반영: HashMap 규약(7.1절) |
| B L14 | ObjectRefMap 표 일관성 | 반영: U3으로 포함, 표가 전제와 맞음 |
| B 5절 | 대조 static_assert의 한계 | 반영: 대조 헤더 + ToolTests 양방향(1.3절), 대조 시험 행은 단계마다(8절) |
| B 7절 | Serialization 몫·대입 묶음 게시 분리·규모·전체 체인 | 반영: B9a3·B9i2 분리, B9c2·B9d1·B9m 규모 상향, B9a1 직후 전체 체인(16절) |
| B 8절 | 문서 목록 보완, ShaderSystem 소유 | 반영: 21절(다른 세션에 넘김 분리) |
| B 9절 | 범용 기능 중복 | 반영: StringSplit escape는 Core, NFC는 Core Unicode, `Hash<Name>`(10.1·7.1절) |
| B 참고 | Name 생성자 기본값 | 반영: 4절 |
| C H1 | 대입 API 두 단계 | 반영: 10.2절 |
| C H2 | ObjectRefMap 범위 | 사용자 결정 U3으로 닫힘(7.4절) |
| C H3 | Transform Atomic 근거 | 사용자 결정 U4로 대체(3.2절) |
| C M1 | JSON 재정의 병합 의미 | 반영: import 의미 표·`MergeByKey`(10.4절) |
| C M2 | JSON 의미 오류 위치 | 반영: `JsonValue::Position`, 진단 레코드, 오류 모두 모으기(10.1·10.2절) |
| C M3 | 명령행 `none` 겹침 | 반영: Unset 대입 종류·`--unset`, `none`은 null 전용(10.4절) |
| C M4 | ClassRef 텍스트 이름 | 반영: 타입 도구 이름, TypeId 32·36자 입력(5.2절) |
| C M5 | 경로 key 문법과 셸 | 반영: 따옴표 없는 key, escape 표 하나(1.5·10.4절) |
| C M6 | Name 소비자(OodleTextureSdkVersion), MinMagFilter는 enum | 반영: 19절, AS 514행 변경 삭제 |
| C M7 | 숨김 열거자 | 반영: `HiddenEnumerator`(10.1절) |
| C M8 | resolver 경계 | 반영: 10.3절 |
| C M9 | asset-info 출력·왕복 | 반영: 10.4절 |
| C M10 | PathKey 표현·CU4 | 반영: wire payload `PathKey`(1.5절) |
| C M11 | InstancedStruct 실행 중 깊이 | 반영: B H1과 함께(11절) |
| C M12 | Text allocator 수명 | 반영: `DeepClone`(13절) |
| C L1 | `@tableRow` 소비자는 B9j | 반영: 11절·19절, TSubScriptStructOf 제외 사유 정정(0절) |
| C L2 | SL Tag·TagSet·Row 대응 | 반영: 19절, 21절 SL 행 |
| C L3 | weak "같은 저장 단위" | 반영: 5.1절, 요구 주체 World·Sparks(20절) |
| C L4 | struct 멤버 SaveGame 거부 | 반영하지 않음: 사용자 결정 U5로 멤버마다 표시가 규칙이 되어 멤버 SaveGame이 정상 표기다 |
| C L5 | Required + DuplicateTransient | 반영: RMC2202(9.1절) |
| C L6 | Flags `|`와 셸 | 반영: 명령행 `+`, JSON 이름 배열(10.4절) |
| C L7 | Atomic 되돌리기 구현 시점 | 반영: RCM 70행 후속, B9b는 단위만(3.1절) |
| C L8 | TextExportTransient 입력 | 반영: Edit 입력은 받음, Copy만 거부(10.1절) |
| C L9 | struct 값 Map의 새 항목 | 반영: `m[k]={}`·`InsertDefault`(7.3·10.4절) |
| C L10 | 복제 override 집합 | 반영: 9.1절 |
| C L11 | A6는 선택 소비자 | 반영: 19절 |
| C L12 | 쿠킹 접기 수단 | 반영: `SubstituteStruct`, Downscale은 빌드 입력(7.2절) |
| C L13 | Sparks 컴파일러의 성질 표 사용 | 반영: 1.3절, 대조 시험은 Sparks 단계(20절) |
| 사용자 결정 U5(bitfield) | `uint8 b : 1`만 | 조정자 확인(2026-11-15): "uint8만"은 선택지 설명의 잘못된 문구였고 기준은 "UE처럼"이다. 부호 없는 정수 4종으로 확정(20절 U5 경위) |

**반영 확인 리뷰(1회)** — 차단 0·높음 1·중간 7·낮음 14와 조정자 결정(2026-11-15)의 처리다.

| 지적 | 요지 | 처리 |
|---|---|---|
| H1 | Prepare와 Publish 사이 대상 사망으로 게시 중 부분 적용 | 반영: Prepare·Append가 새 Hard·Weak 대상을 RootRef로 고정, Publish 2단계(묶음 구간 안)에서 모든 대상의 생존·기대 타입·Registry를 다시 확인한 뒤에만 게시. 그래서 3단계는 실패하지 않는다(10.2절). 시험 추가(17절 B9i) |
| M1 | 준비 사본의 참조 처리(장벽·관찰자·주소 검사 우회) | 반영: 준비 단위 셋(값 부분 트리·단일 참조 위치 간선 변경·Registry 컨테이너 새 버퍼와 간선 차이), 게시 때 간선마다 장벽·관찰자 기록, 키 예약은 간선 목록에서 셈(10.2절) |
| M2 | Include weak 지연 진단의 경로 보존 | 반영: 지연 항목에 objectIndex·경로 사본(≤ 17단계, 삽입 순번), 메모리를 그래프 바이트·작업량에 청구, 진단은 encode 뒤 기록 순서로(5.1절) |
| M3 | ClassRef encode의 Deprecated 거부로 재저장 불가 | 반영(조정자 결정): encode는 허용, decode에서 `DeprecatedType` 진단, 쓰기·텍스트·편집기 후보만 거부(5.2절, 18.9절) |
| M4 | 저장 불가 규칙을 모든 그래프 저장에 강제 | 반영(조정자 결정): 저장 옵션 `unsaveable` = Exclude(기본, 패키지 — UE SavePackage)·Keep(스냅샷·undo·Tryout 복제 — UE 복제는 클래스로 거르지 않음, DuplicateDataWriter.cpp:69-79)(9.2절) |
| M5 | asset-info → asset-set 왕복과 ReadOnly·override 기록 | 반영: 값이 같은 ReadOnly 대입은 무동작·override 경로 제외, 왕복은 "값 보존"으로 좁힘, 재입력의 override 기록은 A5 열린 문제(10.1·10.4·20절) |
| M6 | bitfield 결정 문구와 다름 | 조정자 결정으로 원고대로 확정(부호 없는 정수 4종, `bool b : 1` 거부). U5 경위를 20절에 기록 |
| M7 | Transient 노드 로드 거부는 복구 경로 없음 | 반영(조정자 결정): 로드하고 `TransientType` 진단, Exclude 재저장에서 빠짐(9.2절, 18.9절 — LinkerLoad.cpp:6146-6154) |
| L1 | Edit 입력의 NonTryoutDuplicateTransient 거부 | 반영: 출력·입력 제외를 나눔, Edit 입력은 Transient만 제외(10.1절) |
| L2 | 2c 제외 문구 "최상위" | 반영: "최상위 필드·멤버"(9.1절) |
| L3 | 진단 코드 겹침 | 반영: 컨테이너 쪽 위치 규칙 우선, 사례별 코드 하나(15절) |
| L4 | Admit의 weak Import·slot 캐시 | 반영: slot 캐시 없이 출현마다 질의, Import는 null + 진단, hook 계약에 weak 분기(5.1절) |
| L5 | resolver 호출 시점과 Append 진단 | 반영: Prepare·Append, Append 진단은 Prepare의 TextDiagnostics로(10.2·10.3절) |
| L6 | TextCodecOptions 내용·입력 수명 | 반영: 구조체 정의(use·resolver·names·mapMerge·maxDiagnostics), Prepare가 문자열 복사(10.2절) |
| L7 | Map 중복 규칙·판정 주체 | 반영: reader는 형식만, 중복은 codec 1단계가 Set·Map 모두(1.2절) |
| L8 | key 안 `=` | 반영: `=`를 따옴표 조건에, 대입은 `[...]`·따옴표 밖 첫 `=`에서 분해(1.5·10.4절) |
| L9 | `Mat4f` 이름 | 반영: `Mat4`(Matrix4.h:316-317)(3.2절) |
| L10 | B9j 시험 문구 | 반영: Emplace 거부와 깊은 위치 깊이 합 위반으로 고침(17절) |
| L11 | B9f 시험의 InstancedStruct·Text 값, 8절 문구 | 반영: 시험을 B9j·B9l로 옮기고 8절을 "Array·StaticArray 원소와 Map 값까지"로(8·17절) |
| L12 | B9f2·B9h2 선행에 B9d1 | 반영(16절) |
| L13 | RMC2207과 NATIVE | 반영: PROPERTY·Binds 미러에만, NATIVE는 정수·bool 모두 허용(14·15절) |
| L14 | 낡은 용어·위치·행 | 반영: PathWriteBatch → 대입 묶음 게시, FieldCodecHooks.h, LinkerLoad 6122-6131·6146-6154, `CollectInners`는 그대로이고 A1이 `IsUnsaveableObject`로 거름(1.6·4.1·9.2·18.9·21절) |
| 참고 1 | MutationStamp와 C++ 직접 쓰기 | 반영: 계약 한 줄(10.2절) |
| 참고 2 | Sparks SaveGame 표시 주체 | 반영: 20절 열린 문제 |

B9j–B9m 묶음 리뷰(2026-11-18 — 코드만 읽은 리뷰, 각 항목은 시험으로 먼저 재현한 뒤 고쳤다):

| 지적 | 요지 | 처리 |
|---|---|---|
| I1 | 파생 struct 깊은 복사가 base의 NATIVE 멤버를 기본값으로 되돌린다(생성 CopyValue가 파생 모델의 필드·자기 NATIVE만 복사) | 재현됨. 생성 CopyValue가 base 하위 객체를 `GeneratedType<Base>::CopyValue`로 먼저 복사하고 자기 멤버만 복사한다(import base도 base 생성 헤더의 CopyValue를 쓴다). 시험 `StructInheritance_DeepCopyKeepsBaseMembers`·`TextInstanced_DerivedUnitKeepsBaseNativeMembers` |
| I2 | Text 경로 쓰기(struct 멤버·원소·Map 값)가 고정 없이 DeepClone해 할당 콜백 재진입이 live 값을 바꿀 수 있다 | 재현됨(재진입 쓰기·원소 삭제가 Busy가 아니었다). `PathCursor::ReadTextValue`·`WriteTextValue`(String WriteText와 같은 순서 — 고정 → 새 값·옛 값 DeepClone → owner 재확인 → 노드 교환 → 고정 해제 → 옛 노드 반환). 시험 `TextGraph_PathWritesPinWhileAllocating` |
| I3 | InstancedStruct 내용 안 ReadOnly 멤버 대입이 진단 없이 InvalidArgument | 재현됨. 대입 묶음의 경로 해석·진단 경로를 묶음 resolver로 한다(`DescribeAssignmentPath`·`FormatAssignmentPath`, `DescribeTextPath`의 resolver 인자). 시험 `TextInstanced_ReadOnlyContentMembers` |
| S1 | 상자 위 형 바꾸기의 깊이 합이 상자 시작 위치 깊이를 0으로 본다 | 시험(`hosts[0].value`·`slots[1].value`에 깊이 16)으로는 재현되지 않았다 — 수정 없이도 InvalidValue로 거부되었다. 상자의 위치 깊이 계산은 코드상 리뷰 지적대로 0이었으므로 `DetachedValue`가 원래 자리의 위치 깊이를 기록하고 경로 실행기가 더하도록 고쳤고(11절 문장 수정), 같은 시험 `TextInstanced_BoxDepthSumUsesOriginalPosition`을 회귀 방지로 둔다 |
| S2 | JSON import 진단 경로가 InstancedStruct 내용 멤버에서 빈 문자열 | I3과 같은 `FormatAssignmentPath`로 고쳤다(같은 시험이 경로 `value.fixed`를 확인) |
| S3 | import base 범위 검사 | 고치지 않는다(조정자 결정 — 20절 B9k가 남긴 일) |
| S4 | base private 리플렉션 멤버를 파생 생성 코드가 접근 | 재현되지 않았다: `ROCKS_GENERATED_BODY`가 모든 `GeneratedType` 특수화를 friend로 두므로 base를 거친 이름 접근이 허용된다(fixture `InheritPrivateBase`·`InheritPrivateLeaf`가 컴파일되고 복사가 보존된다) |
| S5 | 14·15절 NATIVE bitfield 범위, 1.3절 표 아래·20절 결정 20의 WorldOnly 소유자 요구 | 반영 |
| B9i5 우려 | 더한 StructRefArray 원소 안 참조 중첩 struct `{}`가 Unsupported | 재현됨. 더한 원소 블록 안의 참조 struct는 멤버마다 되돌린다(강한 참조는 null 쓰기, 참조 struct 멤버는 재귀 — `Apply::ResetReferenceMembers`). 시험 `TextAssign_AddedElementNestedReferenceStructReset` |
| 시험 공백 | B9j 담기 거부(Registry 컨테이너·WorldOnly 소유자), B9k 상속 형질 Depth·ContainsInstancedStruct, B9m 다른 모듈 상속 bitfield 런타임 왕복 | 앞 둘은 시험을 더했다(`InstancedStructPath_RegistryContainerAndWorldOnlyContentRejected`, `StructInheritance_DeepCopyKeepsBaseMembers`와 static_assert). 셋째는 20절 B9m이 남긴 일에 적었다 |

## 23. struct 검증 hook(CurveData CV3)

[커브 데이터](CurveData/README.ko.md) 9.1절(D7)의 struct 검증 hook을 기반에 넣었다. 결정과 세부는 그 문서 17.2절 V1–V8이고 여기에는 기반 쪽 접점만 적는다.

- 선언: `ROCKS_STRUCT`의 `static Result<void> Validate(const S&) noexcept`. 모양 오류와 참조 struct는 RMC2309(15절). Binds 미러는 CV3에서 막아 두었다가 CV9에서 열었다 — 미러의 `static Validate(const 실제 타입&)`가 실제 타입의 hook이다(25절). 생성 특수화는 `HasValidateSelf`·`ValidateSelf`(base 사슬 다음 자기 hook)·`HasValidateTree`·`ValidateTree`(트리 전체)와 `detail::ValueValidate<S>` 특수화를 낸다.
- 표: `RuntimeStructOps::validate`(자기 수준)·`validateTree`(트리), `RuntimeValueOps::validateTree`. TypeRegistry는 `validate`가 있으면 강한 참조·Registry 컨테이너가 없고 `validateTree`·`copy`·`swap`이 있어야 등록한다.
- 부르는 곳: graph decode 2단계의 `DecodeStructValue` 끝(복원 전체 InvalidArgument), 대입 묶음·JSON import의 `Publish` 단계 0(추가 StructRefArray 원소)과 `PathPrepareAttach`(값 단위 상자 — 진단 `TextDiagnosticCode::InvalidStructValue`), 객체 시작 위치의 공개 경로 변경 연산(hook struct 자리를 상자로 분리·연산·검증·게시 — `PropertyPathError::StructValidation`), hook struct 안 자리에 상자를 놓는 `PathPrepareAttach`는 `PropertyPathError::InsideValidatedStruct`(Unsupported).
- 단계 리뷰 반영(CurveData 17.2절 V9–V12): struct 값 시작 위치(대입 묶음 Value 대상 — 설정·콘솔)도 `PathPrepareAttach`가 검증하고, 루트 struct의 hook은 Publish가 루트 사본으로 검증한다. hook 단계 탐색은 InstancedStruct 내용까지 본다. `PreparedStructElements::PreparePublish`·staged `Publish()`가 추가 원소를 한 번 검증한다. 상자 경로는 분류·검증 뒤 Borrow 직전에 고르고(staged는 쓰기 접근 판정을 먼저 — `PathSetInstancedType`도 같은 진입점), 값을 만드는 연산(넣기·키 넣기·Optional 만들기·형 바꾸기)도 hook 트리가 있으면 상자로 보낸다. 실패하면 출력 인자는 그대로, 바뀐 것이 없으면(이미 있는 키의 InsertKey) 게시하지 않고, staged는 `ConstructionContext::WriteCount()` 대조와 `CheckStagedWrite`로 재진입 변경·Required 검사 중 쓰기를 Busy로 막는다. MetaCompiler는 friend·using-declaration·consteval `Validate`를 RMC2309로 거부하고 `::`·별칭 철자를 받는다.
- 끄기(CurveData 17.8절 I7): `TextCodecOptions::validateStructHooks = false`면 대입 묶음·JSON import가 hook을 부르지 않는다(추가 원소 검증·루트 사본 검증·`PathPrepareAttach(…, validateHooks = false)`). 게시하지 않을 중간 값 — 설정 층 배열 연산 목록의 정규화 — 에만 쓰고 최종 값은 늘 hook을 거친다.
- 성질 표(1.3절)와의 관계: hook은 값 종류의 성질이 아니라 struct 형질이다. hook struct는 표의 "값 struct(강한 참조 없음)" 행에만 오고 "참조 struct" 행(StructRefArray 원소 등)에는 올 수 없다(참조 struct는 hook struct를 멤버로 담을 수 있다 — 그 멤버는 원소 decode·추가 원소 검증·경로 쓰기가 본다).

## 24. 바이트 배열 Bytes 블록(CurveData CV4)

[커브 데이터](CurveData/README.ko.md) D18을 기반에 넣었다. 결정과 세부는 그 문서 17.3절 B1–B7이고 여기에는 기반 쪽 접점만 적는다.

- wire: `Array<uint8>`(가변 배열·원소 UInt8) 필드·멤버는 ValueArray(원소당 U32 4 byte) 대신 `WireType::Bytes` 블록 하나(u64 길이 + byte)다. 필드 단위 wire 판정 `FieldWireType(const FieldSchema&)`가 `detail::IsByteArrayField`로 고른다(정적 배열 `uint8 x[N]`은 ValueArray 그대로). 저장은 `EncodeArrayField`의 `Array<uint8>` 가지, 로드는 `DecodeArrayField`의 `DecodeByteArray`다. 원소별 wire는 읽지 않는다(하위호환 없음).
- 한도: 블록 크기는 원문 String과 같이 archive 값 한도(maxValueBytes)로, 원소 수는 MaxArrayElements와 필드 MaxElements(저장만)로 막는다. 원소 누계에는 세지 않고 2단계 몫은 1 + 2 × byte 수다.
- 성질 표(1.3절): 새 값 종류를 두지 않았다(스키마는 `{Array, UInt8}` 그대로 — wire만 필드 단위로 다르다). 그래서 성질 표·C# `ValueKindTable`·descriptor는 바뀌지 않는다.
- 경로: 원소 경로(`bytes[3]`)와 원소 수·넣기·지우기는 그대로다.
- 텍스트(10.4절 표의 Array 행 예외): 통째 값은 명령행·JSON 모두 RFC 4648 Base64 문자열 하나(Core `Encoding/Base64.h`, 빈 문자열 = 빈 배열)이고 JSON 숫자 배열은 InvalidValue다. 원소 대입은 `bytes[i]=v` 그대로다.
- 소비자: `PackedTangentCurve::packed`(CurveData CV8 — `MaxElements = 1048576`, 정합 hook과 함께 쓴다).
- 단계 리뷰 반영(CurveData 17.3절 B8): 설정 층 배열 연산 객체는 byte 배열에서 InvalidArrayOperation이다. 텍스트 Base64 풀기는 길이·패딩으로 원소 수 한도를 먼저 본다. 상자 경로의 InsertKey "바뀐 것 없음"은 Set 원소만이고(Map 기존 키 초기화는 게시·검증), staged 재진입 누계는 분리 전에 잰다. `AddedTarget` 시작 위치의 변경 연산은 추가 원소 검증 표시를 내린다. MetaCompiler consteval 판정은 주석을 걷어낸 원문으로 한다.

## 25. Binds 확장 — enum 미러·private 멤버·미러 검증 hook(CurveData CV9)

[커브 데이터](CurveData/README.ko.md) 12.1절(D19)의 `InterpCurve` 미러를 위해 Binds(RF 4.5·4.6절)를 넓혔다. 결정과 세부는 그 문서 17.8절 I2–I4이고 여기에는 기반 쪽 접점만 적는다.

- **enum Binds**: `ROCKS_ENUM(Binds = "<실제 enum 철자>")`(CoreTypeBindings만 — 밖은 RMC2004). 철자는 struct와 같은 별칭 Clang 실행으로 정규화하고 대상이 enum이 아니면 RMC3000이다. 생성 코드는 실제 enum의 `GeneratedType`(스키마 이름은 미러 이름)을 내고 underlying과 미러 열거자마다 `static_cast<int64>(실제::이름) == 값`을 static_assert로 대조한다. 미러는 실제 enum의 열거자를 이름·값 1:1로 나열해야 한다 — MetaCompiler가 첫 Clang 실행의 AST(번역 단위의 정의된 enum 색인)에서 실제 열거자 목록을 읽어 대조하고, 빠지거나 값이 다르거나 실제 enum에 없는 열거자는 RMC2401이다(생성 static_assert는 미러 쪽 열거자만 본다). 실제 enum 형식의 필드(클래스 필드·미러 멤버·Map 키)는 미러로 풀리고 native 키는 실제 enum이다. descriptor enum 항목에 `binds` 칸이 생겼다(미러가 아니면 "").
- **private 멤버**: 실제 타입이 `template <class> friend struct ::rocks::GeneratedType;`을 선언하면(Core는 앞 선언만 한다) 미러가 private 멤버를 C++ 이름으로 나열할 수 있다. 대조 static_assert·구조적 바인딩(C++20 접근 가능 멤버 규칙)·멤버 포인터 thunk·깊은 복사·검증 트리가 모두 `GeneratedType` 특수화 안이라 생성 코드는 바뀌지 않았다. friend가 없는 private 멤버는 여전히 생성 코드 컴파일 실패다. 도구 이름은 `Name=`으로 준다.
- **미러 검증 hook**: 미러 struct의 `static Result<void> Validate(const 실제 타입&) noexcept`를 받는다(모양은 생성 static_assert가 대조한다 — 파서는 미러의 인자 철자를 보지 않는다). 생성 `ValidateSelf`·`ValidateTree`가 미러 함수를 부르고, 나머지 hook 규칙(23절)은 같다.
- 시험: ToolTests `Meta.BindsEnumMirrorPrivateMembersAndValidate`·`Meta.BindsEnumMustListEveryRealEnumerator`·`Meta.BindsEnumMismatchFailsToCompile`·`Meta.BindsEnumTargetMustBeAnEnum`·`Meta.BindsEnumIsAllowedOnlyInCoreTypeBindings`, Curves `InterpCurveReflection_*`, ObjectRuntime `AtomicStruct_CoreValueMirrorsAreAtomicExceptTransform`(CoreTypeBindings 등록 수 17 + 11).

## 26. 독립 struct Record(NodeGraph NG2a)

[노드 그래프](NodeGraph/05-Decisions.ko.md) GD23은 노드 속성·입력 기본값을 struct Record 바이트(InstancedStruct 내용과 같은 wire)로 보관한다. NodeGraphTools의 조각 텍스트(노드 그래프 9.2절)는 그 바이트를 리플렉션 텍스트(`ExportJson`·`ImportJson`, 10.5절)로 바꾸고, 도메인은 struct 값을 바이트로 만든다(`SetNodeProperties`). 지금 struct codec(`EncodeStructRecord`·`DecodeStructValue`)이 쓰는 문맥은 객체 그래프 저장·복원(ObjectSerialization Private) 안에만 있어서, 값 하나를 그래프 없이 쓰고 읽는 공개 API를 둔다. UE는 `FInstancedStruct::Serialize`가 담긴 struct를 객체 없이 아카이브에 직접 쓴다(CoreUObject `StructUtils/InstancedStruct.cpp:122` — 같은 타입 기본값이 없으면 기본 생성 임시 값을 기준으로 둔다) — 같은 역할을 Rocks wire 규칙으로 둔다.

**API**(ObjectSerialization `ObjectSerialization/StructRecord.h`).
- `SaveStructRecord(Allocator&, ObjectRegistry&, const ObjectAccessContext&, const TypeLease& type, const void* value, const StructRecordOptions& = {}) -> Result<Array<uint8>>`: struct 값 하나를 Record(header schema = struct ID, version = struct 버전, 멤버 TLV)로 쓴다.
- `LoadStructRecord(Allocator&, ObjectRegistry&, const ObjectAccessContext&, Span<const uint8> record, const TypeLease& type, void* value, const StructRecordOptions& = {}) -> Result<void>`: Record를 struct 값 하나로 읽는다. value는 그 타입의 살아 있는 값이다.
- `AcquireStructRecordType(TypeRegistry&, Span<const uint8> record) -> Result<TypeLease>`: Record header의 schema로 struct lease를 연다(`ReadRecordHeader` + `AcquireValueType(id, Struct)` — 미등록 NotFound, struct가 아니면 TypeMismatch, header 오류는 그 오류).
- `StructRecordOptions`: `ObjectGraphLimits limits`, `FieldEncodePolicy encodePolicy`, `FieldDecodePolicy decodePolicy`, `ObjectGraphMigration migrateStruct`·`void* migrationUser`(그래프 로드와 같은 struct 마이그레이션 override), `FieldCodecHooks* hooks`(진단·Soft 수집 — 없으면 진단이 필요한 정책은 그래프와 같이 InvalidArgument).

**규칙.**
- 바이트는 같은 값을 객체 그래프의 InstancedStruct 필드에 담아 저장했을 때의 내용 Record와 같다(같은 `EncodeStructRecord`, 시험으로 대조). 그래서 NodeGraph 바이트를 InstancedStruct로 옮기거나 그 반대가 바이트 복사다.
- 담을 수 있는 struct만 받는다: InstancedStruct 담기 조건(11절 `CheckInstancedStructContent` — 강한 참조·Registry 컨테이너·InstancedStruct·Required·WorldOnly 소유자 요구 없음)을 그대로 쓴다. 위반은 InvalidArgument, lease가 struct가 아니면 InvalidArgument다.
- weak 참조: 그래프 밖이라 대상을 쓸 곳이 없다. 저장은 그래프 저장의 집합 밖 Reject 규칙과 같다: 다른 Registry의 handle은 WrongContext, 파괴된 대상은 0, 살아 있는 대상은 기대 형식 검사(TypeMismatch) 뒤 `ExternalReference` 진단(값 2 — hooks가 있을 때) 뒤 0이다. 그래서 같은 값을 InstancedStruct에 담아 Reject 정책으로 저장한 바이트와 같다. 읽기는 0만 받는다(그 밖은 InvalidArgument). Soft 참조(경로)·ClassRef는 그래프와 같다(ClassRef 판정은 이 Registry의 TypeRegistry).
- 저장 문맥: 최상위에 합성 struct 필드 하나(`FieldSchema` — 값 종류 Struct, 대상 = 그 struct, 플래그 0)를 FieldScope로 세우고 그 안에서 `EncodeStructRecord`를 부른다. SubstituteStruct hook·제외 플래그(encodePolicy)·한도는 그래프 저장과 같다. 출력은 Record 하나이고 크기 한도는 `limits.maxValueBytes`다.
- 읽기는 그래프 복원과 같은 두 단계다.
  - 1단계(검증): 값에 닿지 않는다. 같은 합성 필드 위치에서 `DecodeStructValue(Record 내용 출처)`로 버전 판정·마이그레이션(override 먼저, 없으면 타입이 등록한 것)·멤버 검증을 하고 Name 표시 문자열·ClassRef 판정·마이그레이션 결과를 방문 순서대로 기록한다. 예산은 그래프 로드와 같이 2단계 몫까지 청구한다(Spend 두 배).
  - 2단계(적용): `ConstructionContext`(객체를 만들지 않는 트랜잭션 — 끝에 버린다)와 그 타입의 기본 생성 값(ObjectAllocator)에 같은 순서로 적용한다(Name은 이 Registry의 NamePool에 intern — pool이 없고 None이 아닌 Name이 있으면 Unsupported). 적용 뒤 struct 검증 hook이 돈다(DecodeStructValue).
  - 게시: 성공하면 새 값을 `RuntimeStructOps::swap`으로 value와 맞바꾸고 옛 값을 소멸한다. swap이 없는 struct는 Unsupported다. 실패하면 value는 그대로다(원자성).
  - Record에 없는 멤버는 **기본 생성 값**이다(그래프의 InstancedStruct 2단계는 같은 타입이면 지금 값 위에 적용하지만, 독립 값은 기준이 없으므로 기본값을 기준으로 둔다 — 텍스트·조각에서 읽은 값이 호출 전 내용에 좌우되지 않게).
- 스레드: 2단계가 ObjectRegistry 트랜잭션이므로 Registry 소유 스레드에서 부른다(1단계만 따로 노출하지 않는다 — 소비자가 생기면 더한다).

**구현(NG2a)에서 정한 점**(리뷰 1회 반영 — 필수 1·권장 4·참고 7).
- 합성 필드는 ID = struct ID, 값 종류 Struct, 이름 `value`, 플래그 0, 선언 타입 0이다. 진단·hook(SubstituteStruct·Soft)이 받는 경로는 이 필드에서 시작하고 objectType은 struct ID다.
- 2단계 트랜잭션은 1단계 직후, Name intern·값 블록 할당 전에 열고 `CheckOpen`으로 확인한다. 다른 스레드·문맥·종료 중이면 pool·객체 allocator에 닿기 전에 그 오류다. 트랜잭션은 Commit 없이 소멸한다(만든 객체가 없어 Rollback이 무동작).
- 예산: 1단계는 문맥 청구(Spend 두 배·Name·ClassRef·마이그레이션)와 reader 청구를 공유 예산에 하고, 끝에 reader 청구분(전체 증가 − 문맥 청구)을 한 번 더 청구해 2단계 reader 몫을 미리 덮는다(그래프 DecodeNode와 같다). 2단계는 같은 크기 한도·무제한 작업이다.
- 마이그레이션 결과 상한은 그래프 1단계와 같은 `maxBytes`·`maxMigrationBytes` 누계다.
- 옵션 검사: `maxValueBytes`·`maxTotalFields`가 0이면 InvalidArgument, 읽기 정책 `ReportAndDefault`(undeclared enum)·`LoadNewerSkippingUnknown`은 hooks가 없으면 데이터와 무관하게 InvalidArgument다(그래프 `CheckLoadOptions`와 같다). 빈 입력은 InvalidArgument다.
- 관찰(ObservedStructs)은 하지 않는다(값 하나라 관찰할 그래프 노드가 없다).
- 수명 문구: 새 값의 생성은 `construct(ObjectAllocator)`다 — `S(Allocator&)` 생성자가 없는 struct는 그 allocator를 쓰지 않을 수 있다. 멤버 Text 노드와 String 등 decode가 만드는 버퍼는 ObjectAllocator다.
- 시험하지 못한 것: Soft 참조 왕복(struct fixture에 Soft 멤버가 없다 — 클래스 fixture만 있다), swap 없는 struct의 Unsupported(그런 fixture가 없다), 다른 스레드 호출의 WrongThread(시험 기반 없음 — 코드 경로는 `CheckOpen` 하나).

**버린 대안.** (1) NodeGraphTools가 Record TLV를 스키마로 직접 JSON으로 옮기기: 리플렉션 텍스트 형식 지식이 두 벌이 된다. (2) 임시 객체 하나에 InstancedStruct 필드를 두고 객체 그래프로 저장·복원: 그래프 envelope를 손으로 만들고 벗겨야 하고 임시 클래스 등록이 필요하다. (3) 단일 단계 적용(검증 없이 임시 값에 바로 해석): 1단계에서만 하는 검사(관찰·예산 선청구·마이그레이션 기록)와 경로가 갈라진다.

**한계.** 강한 참조를 담은 struct는 독립 Record가 될 수 없다(그래프가 필요하다). 노드 속성 struct는 InstancedStruct 담기 조건 안에서 설계한다(노드 그래프 9.4절).

**시험(ObjectSerialization `StructRecord_*` 11개).** 왕복(스칼라·String·Name·Text·Array·Map·Set·Optional·중첩 struct·enum·EditorOnly 멤버·ClassRef), InstancedStruct 필드 내용과 바이트 일치, 담기 조건 위반 거부, weak 규칙(살아 있는 대상 진단 뒤 0·파괴 요청 대상 0·읽기 non-zero 거부), Name pool 없는 Registry의 Unsupported, 타입 등록 마이그레이션, 옛 버전 마이그레이션(타입 등록·override), newer 정책, 잘린·손상 Record와 다른 schema 거부, 실패 때 value 불변(할당 실패 주입 포함), 없는 멤버는 기본값, swap 없는 struct Unsupported, 한도(maxValueBytes·필드 수).

## 27. 배열 원소 복제 PathDuplicateElement(Strata ST6b3b4)

[Rocks Strata Inspector](RocksStrata/29-Inspector/README.ko.md) ST6b3b4의 원소 메뉴 Duplicate가 struct·InstancedStruct 원소도 복제하려면 원소를 깊게 복사해 넣는 경로 연산이 필요하다. 지금은 단일 값 원소만 "PathRead → PathInsertElement(값)"로 복제할 수 있다(`PathDetach`는 끝 단계에 선택자를 받지 않고, struct 원소의 PathInsertElement는 기본 값만 넣는다). UE 대응은 `FPropertyNode::DuplicateArrayEntry`(UE 5.8 `Editor/PropertyEditor/Private/PropertyNode.cpp:3993` — `InsertValues(Index)` 뒤 `CopyCompleteValue`로 원본 값을 새 자리에 복사)다.

**API**(ObjectRuntime `Object/PropertyPath.h`).
- `PathDuplicateElement(ObjectRegistry&, const ObjectAccessContext&, const PathTarget&, PropertyPath path, PropertyPathFailure* failure = nullptr) -> Result<void>`: path 끝(배열 원소 — index 단계)의 원소를 그 배열의 allocator로 깊게 복사해 바로 뒤(index + 1)에 넣는다. 결과 배열은 UE와 같다(같은 값 두 개가 index·index + 1에 있다).

**규칙.**
- 경로 실행기에서 새 연산 `PathOperation::Duplicate`다. 변경 연산(IsMutation)이고 구조 변경(`ValidateArrayEdit(Insert)` — 유효 플래그 ReadOnly는 Unsupported(ReadOnly))이며, 입력 값이 없다(값을 주는 진입점이 없다).
- 순서와 오류는 PathInsertElement와 같다(index·길이 검사가 복사 가능 판정보다 먼저 — 생성·런타임·Registry 컨테이너 경로 모두): 끝 단계에 index가 없으면 InvalidArgument(IndexRequired), 정적 배열 Unsupported(FixedLength), 원소가 없는 index(≥ 길이 — Insert와 달리 길이와 같은 index도 거부)는 InvalidArgument(IndexOutOfRange), 넣은 뒤 원소 수가 MaxElements를 넘으면 CapacityExceeded(TooManyElements).
- 복사는 `detail::TryCopyValue`(10.2절 ValueCopy 규칙)다. 고정(Pin) 아래 새 원소를 기본 값으로 만들고 원본에서 복사한 뒤 owner를 다시 확인하고, Insert와 같은 무할당 게시(용량 안 `TryEmplaceAt` 또는 새 버퍼로 옮기기 — 옛 버퍼는 게시 뒤 반환)를 한다. 복사가 실패하면(할당 실패) 대상은 그대로다.
- 복사할 수 없는 원소는 Unsupported(NotCopyable)다: 강한 참조·Registry 컨테이너를 담은 struct(StructRefArray 원소 — 원소 struct의 강한 참조 간선을 늘려야 하고, UE는 Instanced 하위 객체를 `DuplicateObject`로 새로 만든다 — Rocks의 강한 참조 struct 복제는 prefab·Instanced 하위 객체 단계 몫이다), 복사 함수가 없는 struct(`ValueCopy<S>::Supported` 거짓 — 복사 의미가 없는 NATIVE 멤버)와 그런 struct를 담은 InstancedStruct 원소.
- ObjectRefArray 원소는 같은 대상을 바로 뒤에 한 번 더 넣는다(`InsertReferenceAt(index + 1, 원본 대상)` — Registry가 간선을 늘린다. UE `CopyCompleteValue`도 Instanced가 아닌 포인터는 그대로 복사한다).
- 런타임 배열(`ErasedArray` — Sparks struct·enum 원소, 객체 밖 최상위 필드의 상자)도 같다: enum 원소는 값 복사, struct 원소는 `RuntimeValueOps::copy`로 고정 아래 임시 값에 복사한 뒤 넣는다. 게시 구간에는 실패할 수 있는 생성이 없다: 원소 생성이 실패할 수 있는 struct(`constructWith`)는 용량이 남아도 새 버퍼에 기본 원소를 게시 전에 모두 만들고(실패하면 새 버퍼만 버린다), owner 확인 뒤에는 교환만 한다(Insert도 같다 — 전에는 owner 확인 뒤 기본 원소 생성 실패가 Fatal이었다).
- 검증 hook: struct 원소 트리에 검증 hook이 있으면 Insert처럼 상자 경유(23절 — 컨테이너 필드를 분리해 상자 위에서 복제하고 붙일 때 검증)다. setter 필드·객체 밖 최상위 필드도 Insert처럼 상자 경유다(CN-D14·XF-D7).
- 준비 사본(`PathTarget::WithReferences`)·원소 준비물·참조 자리 찾기와는 함께 쓰지 않는다(InvalidArgument — Registry 컨테이너 연산이 아니다).
- 변경 통지는 Insert와 같다(게시된 객체의 최상위 필드 하나 — 통지 묶음 안). Undo는 호출자가 최상위 필드를 통째로 기록한다(편집 기록부 `TransactionRecorder` — Strata `EditContainer`).

**구현에서 정한 점.** `PathElementDuplicable(TypeRegistry&, const FieldSchema&) -> Result<bool>`을 함께 더했다(편집기 메뉴·명령이 연산 전에 거른다 — Array가 아니면 거짓, ObjectRefArray·강한 참조를 담은 struct 원소 거짓, 그 밖은 참). 생성 `Array<E>`는 삽입·복제가 게시 함수 `PlaceArrayElement`를 같이 쓰고, `ErasedArray`는 `PlaceElement`와 struct 원소 사본 임시 저장소(`ErasedArrayElementCopy` — 배열 allocator, 소멸 때 값 소멸·반환)를 쓴다. ObjectRefArray·StructRefArray thunk는 Duplicate에 NotCopyable을 낸다. 준비 사본(staged 참조)은 실행기 앞 단계가 InvalidArgument로 막아 thunk에 오지 않는다.

**시험(Foundation — ObjectSerialization).** `PathDuplicate_SingleValueElements`(정수 용량 안·String 용량 성장 — 새 버퍼·enum 끝 원소), `PathDuplicate_StructElementsAreDeepCopies`(String·Array 멤버 — 사본을 고쳐도 원본 그대로), `PathDuplicate_Rejections`(IndexRequired·IndexOutOfRange — 길이와 같은 index 포함·FixedLength·ReadOnly·TooManyElements·NotCopyable — ObjectRefArray·StructRefArray, 실패 뒤 그대로, `PathElementDuplicable` 판정), `PathDuplicate_AllocationFailureLeavesTargetUnchanged`(할당을 차례로 하나씩 실패 — 용량 안·성장), `ValidateHookPath_DuplicateElementValidates`(hook struct 원소 상자 경유 검증 `rr`, hook struct 안 배열 복제 거부 StructValidation, 정적 배열·StructRefArray), `InstancedStructPath_ElementsMapValuesAndStructMembers`(담긴 struct 깊은 사본), `ErasedExternalField_ArrayElements`(런타임 enum·struct 원소 — 객체 밖 필드 상자 경유, IndexOutOfRange). 변경 통지는 Insert와 같은 진입점 코드(`RunOperation`)라 따로 시험하지 않았다.

**리뷰 반영(1회 — 필수 1·권장 2·참고 다수).** (1) ObjectRefArray 원소 Duplicate를 막았던 것은 퇴보였다(이전 Strata 명령은 PathRead → PathInsertElement로 참조를 복제했다): 같은 대상을 한 번 더 넣게 고치고 `PathElementDuplicable`이 참이다. (2) `PathElementDuplicable`은 struct 원소의 복사 함수(`StructOps().copy`)도 본다(없으면 메뉴가 켜진 채 Transaction 안에서 실패했다). (3) 런타임 배열 게시 구간의 기본 원소 생성(실패하면 Fatal)을 게시 전으로 옮겼다(위 규칙). 참고 반영: 생성 경로의 오류 순서를 index·길이 먼저로 맞추고, InstancedStruct 내용 복사의 Unsupported에 사유 NotCopyable을 붙였다. 시험하지 못한 것: setter 필드·getter 필드·staged·struct 값·상자 시작 위치의 Duplicate(진입점 공용 코드 — Insert 시험이 덮는다), 런타임 배열의 할당 실패 주입(ErasedExternalField 시험 기반에 실패 주입 allocator가 없다), 다중 대상 EditContainer Duplicate, 변경 통지 횟수.

## 28. 매개변수 묶음 PropertyBag(B9n — StateTree SR0b)

[StateTree](StateTree/README.ko.md) 2장 `PropertyBag`(SR0a1·SR0a2 — ObjectRuntime 값 타입, 2026-12-16 push)을 리플렉션 필드와 에셋에 저장하는 값 종류다. UE `FInstancedPropertyBag` UPROPERTY에 대응한다. 묶음의 서술·배치·값 API는 StateTree 2장이 정하고, 이 절은 리플렉션 사슬(성질 표·MetaCompiler·등록·codec·경로·텍스트·소비자)만 정한다.

### 28.1 모양

- **값 종류** `ValueKind::PropertyBag` = 30(`ValueKindCount` 31). schema는 `value = {PropertyBag, 0}`이다(대상 타입 없음 — 담긴 struct는 값마다 서술에서 정해진다).
- **C++ 철자**: `rocks::PropertyBag`(ObjectRuntime `Object/PropertyBag.h`). MetaCompiler는 Clang 정규 철자 `rocks::PropertyBag`을 `SchemaValidator.Scalars`에서 이 종류로 푼다(그래서 `SourceValueKinds` = 성질 표 Array 원소 열이 그대로 성립한다).
- **성질 표 행**(1.3절 — InstancedStruct 행과 같다): 단일·멤버 ○, Array 원소 ○, StaticArray 원소 ○, Map 값 ○, Map 키·Set 원소·Optional 내부·InstancedStruct 내용 ×, Required ×, 대상 타입 없음, 통째 FieldValue ×(늘 aggregate). descriptor `fieldKind`는 Value다. Required는 RMC2202, Optional 내부는 RMC2306, 키·Set 원소는 RMC2305로 표 판정이 낸다.
- **등록 형질**: PropertyBag 필드·원소·Map 값은 `ContainsInstancedStruct`를 전파한다(생성 형질 `GeneratedType<S>::ContainsInstancedStruct`도 같다). 그래서 PropertyBag을 담은 struct는 InstancedStruct 내용·묶음 struct 멤버가 될 수 없고 `ObservedStructs`에 둘 수 없다(11절과 같은 이유). 묶음 struct 멤버는 InstancedStruct·PropertyBag을 담지 않으므로 한 경로에 묶음 단계는 하나뿐이다.
- **깊이**: 놓인 자리의 위치 깊이 + 묶음 struct 깊이(멤버 struct 깊이 + 1)가 `MaxStructDepth`(16) 이하다(11절 `CheckInstancedStructDepth`와 같은 판정 — encode·decode 1단계·경로 서술 바꾸기가 본다).
- **생성 코드**: `ValueCopy<PropertyBag>`은 `TryClone`(Detach·대입 묶음 상자), `ValueSame<PropertyBag>`은 Supported 거짓(InstancedStruct와 같다 — setter는 늘 대입·통지), 생성 Trace는 방문하지 않는다(강한 참조가 없다 — weak Object만).

### 28.2 wire(PropertyBag = 19)

Serialization `Serialization/PropertyBagWire.h`가 형식만 다룬다(서술의 뜻은 ObjectRuntime codec이 본다).

- 필드 값 자리 payload: u8 형식 버전, u32 서술 수, 서술마다 {Guid id, String 이름, u8 값 종류, Guid 값 type id, u8 컨테이너, u8 키 종류, Guid 키 type id}, 그다음 서술 수가 0이 아니면 Record 하나(schema = 배치 TypeId, schema version 1). 서술 수 0이면 Record가 없다(빈 묶음).
- 원소·Map 값 자리: u64 길이 + 같은 내용(InstancedStruct와 같은 prefix 규칙).
- 읽기 `ReadPropertyBagField(payload, maxDescs, Array<PropertyBagWireDesc>* descs)`·`ReadPropertyBagElement(elements, maxDescs, descs)` → `PropertyBagWire{uint8 version; uint32 descCount; Span<const uint8> record; Guid schema; uint32 schemaVersion}`. 서술은 descs 끝에 `PropertyBagWireDesc{id, name(원본 byte를 빌린다), valueType, valueTypeId, container, keyType, keyTypeId}`로 더한다(descs가 null이면 형식만 검사한다 — codec 2단계). 형식 검사: 버전·서술 수·서술 칸이 잘림, 서술 수에 비해 남은 byte가 모자람(서술 하나 최소 59 byte — 할당 전에 본다), 서술 수 0인데 byte가 남음, 원소 자리 내용이 길이 안에서 끝나지 않음은 CorruptData, 서술 뒤 내용이 Record 하나가 아니면 ReadRecordHeader의 오류, 원소 자리 길이가 maxValueBytes를 넘으면 CapacityExceeded다. 서술 수 상한은 호출자가 인자로 준다(Serialization은 ObjectRuntime을 모른다 — codec은 묶음 서술 상한 `MaxPropertyBagProperties` 4096을 준다). 넘으면 CapacityExceeded다. 실패하면 cursor는 호출 전 위치이고 descs는 부르기 전 길이다. 버전 byte의 뜻은 읽는 쪽(codec)이 본다.
- 쓰기 `PropertyBagWireWriter::Begin(out, prefixed, version, descCount)` → `AddDesc(PropertyBagWireDesc)` 서술 수만큼 → 서술 수가 0이 아니면 호출자가 `RecordWriter`로 Record 하나 → `End`(서술 수·Record header 검사, prefixed면 u64 길이를 채운다). 원소·Map 값 자리는 prefixed = 참이다. 오용(Begin의 수보다 많거나 적은 서술, 서술 사이에 쓴 다른 byte, 서술 0개 뒤 byte, Record가 아닌 내용, 두 번 End)은 InvalidArgument다. 실패한 writer의 out 내용은 정해지지 않는다(호출자가 버린다 — 그래프 저장은 실패하면 out 전체를 버린다).
- 1.2절 자리 표: PropertyBag(19)은 ValueArray 원소·Map 값 tag로 받고 Set 원소·Map 키·Optional 내부로는 받지 않는다(InstancedStruct와 같다).

### 28.3 codec 두 단계

codec 사슬 조각 `Object/PropertyBagFieldCodec.h`(InstancedStructFieldCodec 다음 — 같은 모양: `EncodePropertyBagField`·`EncodePropertyBagElement`·`DecodePropertyBagField`·`DecodePropertyBagElement`). 담긴 Record는 InstancedStruct와 같은 `EncodeStructRecord`·`DecodeStructValue`·`InstancedContentScope`로 쓰고 읽는다.

- **encode**: 비었으면 버전 + 서술 수 0. 아니면 배치 서술을 쓰고 Record를 쓴다. 깊이 합 위반은 InvalidArgument다.
- **decode 1단계**(그래프 Validate):
  1. 버전이 1이 아니면 CorruptData.
  2. 서술을 읽어 `PropertyBagPropertyDesc` 목록으로 만든다(뜻 검사는 4의 Acquire가 한다).
  3. 서술에서 TypeId를 다시 계산하고 Record schema와 다르면 CorruptData다(저장된 id를 믿지 않는다 — SRD12).
  4. 문맥의 새 가상 `AcquirePropertyBagLayout(descs)`로 배치 struct lease를 얻는다(그래프·부분 Record는 `TypeRegistry::PropertyBags().Acquire` — 조회 몫 1 + 서술 수를 청구한다. 새 배치 등록 메모리는 TypeRegistry 몫이라 로드 예산 밖이고 묶음 서술 상한 4096이 크기를 막는다). 서술이 가리키는 enum·struct·클래스가 등록되지 않았으면(NotFound — 사유 `TypeNotFound`) 정책 `unknownStructType`을 따른다: Reject면 실패, ReportAndClear면 진단 `UnknownStructType`(valueType = 묶음 배치 TypeId — Acquire는 어느 type id가 없는지 돌려주지 않고, 배치 ID가 그 묶음을 가리킨다) 뒤 빈 묶음으로 둔다. 서술 규칙 위반으로 Acquire가 낸 오류 — InvalidArgument(이름 규칙·종류 번호 범위·종류와 다른 레코드 `TypeKindMismatch`·담을 수 없는 struct·깊이 초과·키 종류·Name Map), AlreadyExists(같은 id·이름), TypeMismatch — 는 정책과 무관하게 CorruptData다(저장된 서술은 쓸 때 검사를 통과했으므로 위반은 손상이거나 등록 형식이 바뀐 것이다 — InstancedStruct의 담을 수 없는 struct decode와 같은 CorruptData). WrongThread 등 그 밖의 오류는 그대로다. 서술 수 상한 초과는 wire 단계(28.2절)가 먼저 CapacityExceeded로 막는다(다른 wire 한도와 같다 — Acquire의 CapacityExceeded에는 닿지 않는다).
  5. 깊이 합을 본다. lease를 노드 기록에 보관한다(InstancedStruct와 같은 `CollectInstancedStruct(TypeId, TypeLease)`·`LoadNode::instanced` 표를 배치 TypeId 열쇠로 같이 쓴다 — 따로 hook을 두지 않는다).
  6. Record를 배치 struct view로 검증한다(InstancedStruct 내용과 같은 길).
- **decode 2단계**(ApplyFields): `TakeInstancedStruct(배치 TypeId)`로 1단계 lease를 받아 묶음을 만든다(공개 `PropertyBag::EmplaceLayout(TypeLease, Allocator&)` — 배치 기본 값, 배치가 아닌 lease는 InvalidArgument) 뒤 Record를 적용한다. 자리에 같은 배치의 묶음이 있으면 그 값 위에 적용한다(누락 멤버 = 지금 값 — 묶음 struct는 버전이 하나라 누락은 손상 데이터에서만 생긴다).
- **스레드**: 배치 등록은 TypeRegistry 생성 스레드 전용이다(SRD13). 1단계가 생성 스레드 밖에서 돌고 배치가 아직 없으면 `WrongThread`(사유 `LayoutNotRegistered`)로 실패한다. 그래프 1단계를 부르는 곳(AssetRuntime PackageLoad·WorldBody·UiWidget WidgetTemplate)은 생성 스레드에서 부르고, 레벨 로더의 worker 검증만 밖에서 부른다. 로더는 배치가 없어 멈추면 `CollectGraphPropertyBags`로 본문의 서술을 모아 생성 스레드에서 등록한 뒤 다시 검증한다(LevelPackage 3.3절) — 시험이 생성 스레드 1단계의 등록과 다른 스레드 1단계의 WrongThread·등록된 배치 열기를 고정한다.
- **진단 경로**: 묶음 멤버는 `[f, member]`(member = 서술 id — InstancedStruct 멤버와 같다), 원소는 `[f[i], member]`.
- **Soft·외부 참조 수집**: 담긴 Record를 struct 경로로 decode하므로 Soft 수집 hook(`SoftReferenceInfo`)이 묶음 멤버에서도 그대로 온다(쿠킹 참조·로드 의존).
- **decode 문맥**: 배치 hook(`AcquirePropertyBagLayout`)은 InstancedStruct 판정 hook을 구현한 두 문맥이 같이 구현한다 — 그래프 Validate(GraphLoad)와 부분 Record 적용(PartialRecord — 프리팹 override·추가 노드). 그 밖 문맥은 InstancedStruct처럼 기본 Unsupported다.
- **ObjectRecord 걷기**: 참조 번호 다시 쓰기(`RewriteRecordReferences`·`RewriteUnitReferences` — 필드·원소·Map 값 자리)는 서술에서 배치 ID를 다시 계산해 Record schema와 맞춰 보고(다르면 CorruptData) 배치 struct로 내려간다 — 배치 struct는 일반 조회 `AcquireValueType`에서 숨김이므로 decode 1단계와 같은 배치 표 `Acquire`로 연다 — 결과가 그 배치를 쥔 값이 지금 살아 있는지에 달리지 않는다(프리팹 수집은 `unknownMembers`를 실패·폐기로 다룬다). 생성 스레드면 없을 때 등록하고, 서술 대상 미등록(`TypeNotFound`)과 생성 스레드 밖의 미등록 배치(`LayoutNotRegistered`)는 InstancedStruct처럼 풀 수 없는 자리 `unknownMembers`로 세며, 서술 규칙 위반은 codec과 같은 판정(`detail::PropertyBagDescriptorViolation`)으로 CorruptData다. 스키마 없는 걷기(Guid 다시 쓰기·`ScanWireNumbers`·`ScanWireSoftReferences`·`RewriteWireSoftReferences`)와 자리 자르기(`SliceSlotValue` — 원소·Map 값 u64 길이 + 내용)는 묶음 Record로 내려간다(InstancedStruct 내용과 같다). 서술을 읽는 도우미 `detail::CopyPropertyBagWireDescs`(PropertyBagFieldCodec.h)를 codec 1단계와 같이 쓴다.
- **함수·이벤트 frame**: 등록의 frame 칸 검사(TypeRegistryFunctions `ValidSlot`)는 PropertyBag 값과 원소·Map 값 자리의 InstancedStruct·PropertyBag을 거부한다(MetaCompiler `HoldsInstancedContent`와 같은 규칙 — 손 서술·Sparks 서술도 막는다. 원소 자리 InstancedStruct는 처음부터 빠져 있던 구멍이다).
- **경로 thunk(B9n3a 전의 상태 — 지금은 28.5절)**: fixture가 생성 경로 thunk를 인스턴스화하므로 B9n1·B9n2 동안 thunk는 PropertyBag 자리를 InstancedStruct처럼 수명만 다뤘다 — Array 원소 삽입·Map `PathInsertKey`는 빈 묶음을 넣고, 원소·Map 키 지우기는 됐다. 묶음으로 내려가기와 끝 단계 연산은 Unsupported(AggregateValue)였다. B9n3a가 내려가기·담긴 타입 조회·서술 연산을 더했고 통째 읽기·쓰기는 계속 Unsupported(AggregateValue)다(`PathPropertyBag` — 다른 연산으로 흘리지 않는다).

### 28.4 같음 `Identical`

ObjectSerialization `ObjectSerialization/PropertyBagIdentical.h`: `PropertyBagIdentical(Allocator& scratch, ObjectRegistry& registry, const ObjectAccessContext& access, const PropertyBag& left, const PropertyBag& right) -> Result<bool>`(UE `FInstancedPropertyBag::Identical`). ObjectRuntime에는 struct 값 같음이 없어 struct 멤버 비교에 Record(`SaveStructRecord` — Name 값·ClassRef 판정에 Registry가 필요하다)가 필요하므로 ObjectSerialization에 둔다(StateTree 2.12절).

- 둘 다 비었으면 참, 하나만 비었으면 거짓.
- 서술 같음: 수·순서와 각 서술의 id·종류·type id·컨테이너·키가 같고 이름은 `NameTextEquals`(ASCII 대소문자 무시 — UE FName 같음).
- 멤버 같음(서술마다): Bool·정수·enum은 값, 실수는 비트(`ValueSame`과 같다 — UE는 `==`라 NaN ≠ NaN, 0 = −0), String은 byte, Name은 `NameTextEquals`, Text는 `Text::IsIdentical`, Soft는 자산 ID와 경로, Class는 TypeId, weak는 handle, struct는 `SaveStructRecord` byte(struct 안 Set·Map은 저장 순서, Name은 철자를 본다 — Record 같음의 한계).
- 컨테이너: Array는 길이와 원소별, Set은 수가 같고 한쪽 원소가 모두 다른 쪽에 있음, Map은 수가 같고 한쪽 키마다 다른 쪽에 있고 값이 같음(순서 무관 — UE `FSetProperty::Identical`은 순서까지 본다).
- 오류: scratch 할당 실패 OutOfMemory, struct 멤버(단일·원소·Map 값)가 살아 있는 weak 대상을 담으면 Unsupported(Record는 그래프 밖 weak 값을 null로 쓰므로 비교할 수 없다 — 조용히 같다고 하지 않는다), 그 밖의 `SaveStructRecord` 오류(소유 스레드 밖 WrongThread 등)는 그대로다.

### 28.5 경로·텍스트·값 순회(B9n3)

- **경로 멤버 단계**: `f.<member>`는 InstancedStruct 멤버 단계와 같다(`PathCursor`가 묶음 단계에서 지금 배치 lease로 내려가 다음 단계를 푼다, FieldId = 서술 id). 멤버 쓰기는 경로 쓰기 규칙을 그대로 따르므로 weak Object 값은 `WriteTargetValue`가 대상 생존·형식을 본다(StateTree 2.8절 9).
- **연산**: `PathReadPropertyBagDescs(…, Array<PropertyBagPropertyDesc>& out)`(비었으면 0개), `PathSetPropertyBagDescs(…, Span<const PropertyBagPropertyDesc>, Array<Guid>* skipped = nullptr)`(새 배치를 얻어 id로 값을 옮긴다 — `MigrateTo`, 서술 0개면 비우기), 사유 `PropertyPathError::NotPropertyBag`, 검증은 ReadOnly·깊이 합. 새 배치 등록이 필요하면 생성 스레드에서만 된다(다른 스레드 WrongThread). 통째 읽기·쓰기는 AggregateValue, Array 원소 삽입·Map `PathInsertKey`는 빈 묶음을 넣는다.
- **문자열 경로**: InstancedStruct와 같은 resolver hook으로 멤버 이름(서술 이름, 대소문자 무시)을 푼다.
- **구현에서 정한 점(B9n3a — 2026-12-17)**:
  - 묶음 값은 안에 `InstancedStruct<>`(배치 struct)를 쥐므로 멤버 단계는 InstancedStruct와 같은 길(`ResolveInstancedStep` 앞부분 조회 → `DescendInstanced`)로 내려간다. 담긴 타입 조회 `PathReadInstancedType`은 묶음 끝에서 배치 struct lease를 돌려준다(묶음의 담긴 struct — 그래서 문자열 해석·`ResolvePathFields`·ReflectionText의 resolver가 바뀌지 않고 묶음 멤버를 푼다). 형 바꾸기·비우기(`PathSetInstancedType`·`PathClearInstanced`)는 InstancedStruct 끝만 받는다(묶음은 TypeMismatch(NotInstanced) — 묶음은 서술 연산으로 바꾼다).
  - 경로 연산 종류 `QueryPropertyBag`·`SetPropertyBagDescs`를 더한다. 끝이 묶음 값(필드·멤버·Array·정적 배열 원소·Map 값)이 아니면 TypeMismatch(NotPropertyBag)다.
  - `PathReadPropertyBagDescs`는 배치 lease를 조회한 뒤 배치의 서술을 out의 allocator로 복사해 out을 바꾼다(실패하면 out은 그대로, 할당 실패 OutOfMemory).
  - `PathSetPropertyBagDescs`의 검증 순서: 끝 종류 → ReadOnly(Unsupported(ReadOnly)) → 서술이 있으면 `TypeRegistry::PropertyBags().Acquire`(오류 코드는 그대로 — 서술 위반 InvalidArgument·AlreadyExists·TypeMismatch, 대상 미등록 NotFound, 생성 스레드 밖 새 배치 WrongThread — 사유 InvalidValue) → 깊이 합(`CheckInstancedStructDepth` — 사유 InvalidValue). thunk는 고정 아래 새 배치의 기본 값을 값 allocator로 만들고 `CopyMatchingValuesById`(MigrateTo와 같은 옮기기 규칙)로 옛 값을 옮긴 뒤 owner를 다시 확인하고 무할당 이동으로 게시한다(옛 값은 고정을 푼 뒤 소멸). 서술 0개면 비운다. 못 옮긴 id는 진입점이 skipped의 allocator로 만든 지역 목록에 받고 성공한 뒤에 skipped를 그 목록으로 바꾼다(더하기가 아니다 — 게시 뒤 할당 실패가 없고, 실패하면 skipped는 그대로다). 새 기본 값 트리에 검증 hook이 있으면 형 바꾸기처럼 hook 상자 경로로 간다.
  - 값 트리 검증 `ValueValidate<PropertyBag>`(B9n1에서 빠졌던 생성 코드 조각)을 더한다: InstancedStruct처럼 묶음 struct의 등록 validateTree를 부른다(묶음 멤버 struct의 검증 hook — 상자 붙이기·setter 경유·hook 상자 경로가 본다). 배치 struct(XF10 런타임 struct)는 늘 validateTree를 가지므로 객체 시작 위치의 서술 바꾸기는 늘 hook 상자 경로(그 자리 단위 분리 → 상자 위 연산·검증 → 게시)로 간다.
  - hook 상자 단위 당기기(CurveData V6 보강): 묶음 멤버의 hook struct는 묶음 내용(owner 저장소 밖 버퍼) 안이라 그 자리를 상자로 게시할 수 없다(묶음 게시가 저장소 밖 자리를 Fatal로 막는다). 실행기는 hook 단계 앞의 첫 저장소 경계(값 Array 원소·Map 값·InstancedStruct·PropertyBag 내용)를 단위로 당긴다 — 같은 구멍이던 `Array<hook 없는 struct{hook 멤버}>` 원소·hook 없는 struct를 담은 InstancedStruct 안의 hook 멤버 쓰기도 함께 고친다.
  - Array<PropertyBag> 원소 삽입은 값 없이 빈 묶음을 넣고(값을 주면 Unsupported(AggregateValue)), 원소 지우기에 removed를 주면 InvalidArgument(AggregateValue)다(InstancedStruct 원소와 같다 — 실행기의 값 없는 원소 판정에 묶음을 더한다).
- **ReflectionText 명령행**: 새 값 모양 `TextValueShape::PropertyBag` — `f=bag(<이름>:<형식>[=<값>],…)`가 서술을 통째로 바꾸고 단일 값을 대입한다(`f=bag()`는 비우기). 형식 철자는 `Bool`·`Int8`…`UInt64`·`Float32`·`Float64`·`String`·`Name`·`Text`·`Enum<도구 이름>`·`Struct<도구 이름>`·`Object<도구 이름>`·`SoftObject<도구 이름>`·`Class<도구 이름>`, 컨테이너는 `Array<T>`·`Set<T>`·`Map<K,T>`다. 같은 이름(대소문자 무시)의 서술이 이미 있으면 그 id를 이어 쓰고, 없으면 id를 이름에서 결정적으로 만든다(BLAKE3 `rocks.propertybag.id.v1` + 소문자 이름의 앞 16 byte — UE는 `NewGuid`. 같은 텍스트가 같은 byte가 되게 한다). 컨테이너 값과 멤버 하나는 `f.<이름>=v`(기존 값 문법)로 넣는다.
- **JSON**: export는 비었으면 null, 아니면 `{"descs": [{"id", "name", "type", "typeObject"?, "container"?, "keyType"?, "keyTypeObject"?}...], "values": {이름: 값...}}`(type 철자는 명령행과 같고 type object는 도구 이름). import는 null·`{}` 비우기, `descs`가 있으면 서술을 그대로(id 포함) 바꾼 뒤 `values`를 병합한다. 도구 이름 없는 형식은 Unsupported다.
- **값 순회(VisitValues)**: 묶음은 InstancedStruct처럼 비면 Absent, 아니면 배치 struct와 그 멤버를 방문한다. 그래서 묶음 Text 값이 현지화 수집(text-sync·text-check)에, Soft 값이 쿠킹 참조 수집에 잡힌다.
- **구현에서 정한 점(B9n3b — 2026-12-17)**:
  - 결정적 id는 ObjectRuntime 공용 `PropertyBagLayouts::IdFromName(StringView)`다. BLAKE3에 도메인 `rocks.propertybag.id.v1`과 ASCII 소문자로 바꾼 이름 byte를 넣고, 앞 16 byte를 TypeId와 같은 little-endian 두 칸으로 읽는다. Sparks·에디터도 같은 함수를 쓴다.
  - 값 모양: `TextValue`에 `descs`(서술 목록)를 더한다. `TextValueShape::PropertyBag`에서 `values[i]`는 `descs[i]`의 값이고, 값을 주지 않으면 `present = false`다. id가 0인 서술은 적용할 때 정한다: 지금 묶음에 같은 이름(ASCII 대소문자 무시)의 서술이 있으면 그 id, 없으면 `IdFromName`이다. 명령행은 `#<id>`가 없으면 0으로 읽고, JSON은 `id`가 없을 때만 0이다(명시한 0 id는 둘 다 InvalidValue — "없음"과 구별되지 않는다). 정한 id는 적용 단위의 지역 사본에 쓴다(입력 값은 바뀌지 않아 다른 대상에 다시 적용할 수 있다).
  - 명령행 문법: 값 텍스트가 `bag(`(대소문자 무시)로 시작해 `)`로 끝나야 묶음 값이다.
    - 안쪽 항목은 escape되지 않은 `,` 가운데 `<>` 밖의 것으로 나눈다(목록 escape 표). 항목은 `<이름>[#<id>]:<형식>[=<값>]`이다. 이름은 첫 `:`까지이고(그 안의 첫 `#` 뒤는 id) 목록 escape(`\,`·`\;`·`\:`)를 푼다. `#`은 이름 금지 문자라 모호하지 않다. id는 36자·32자 Guid 텍스트이고 0이 아니어야 한다. 형식은 `<>` 밖의 첫 `=`까지, 나머지가 값이다.
    - 형식 철자는 대소문자를 무시한다. 컨테이너는 한 겹만 받고, Map 키는 단일 형식이다.
    - `<>` 안의 대상은 ClassRef 텍스트처럼 도구 이름(`AcquireByToolName`) 또는 TypeId(36자 하이픈 또는 32자 rocksids 표기, 소문자)다. enum은 도구 이름 색인이 없으므로(`AcquireByToolName`은 클래스·struct만 연다) TypeId만 받는다. 출력은 도구 이름이 있으면 그 이름, 없으면(enum·수동 등록) TypeId다 — 그래서 묶음 서술은 늘 텍스트로 쓸 수 있다.
    - 진단:
      - 문법 오류, 모르는 철자, 컨테이너 안 컨테이너, 이름 규칙 위반(`IsPropertyBagNameValid`), 같은 이름 두 번, 형식 종류가 다른 도구 이름(Enum 자리의 struct 등): InvalidValue
      - 등록되지 않은 도구 이름: UnknownType
      - 컨테이너·Struct 형식에 값을 줌, 잘못된 `#<id>`: InvalidValue(멤버는 경로 `f.<이름>=v`로 쓴다)
      - 항목 수가 `maxElements`를 넘음: OutOfRange
    - 값은 그 형식의 단일 값 표기(`ParseTextScalar`)다. 서술 규칙 위반(담을 수 없는 struct·키 규칙 등)은 적용 때 `PathSetPropertyBagDescs`가 InvalidValue 진단으로 낸다. 같은 호출의 호출 오류(배치 등록의 OutOfMemory, 생성 스레드 밖 새 배치 WrongThread, ShuttingDown 등 — 경로 연산이 사유 InvalidValue를 붙여도)는 진단이 아니라 Prepare·Append의 실패다(10.2절 경로 연산 실패의 진단 변환).
    - 읽기가 실패하면(진단·오류 모두) 값은 빈 값으로 돌아온다.
  - 대입 묶음에서 묶음은 InstancedStruct처럼 값 단위(상자 — `ValueCopy<PropertyBag>`)이고 override 경로는 묶음에서 자른다. 적용 순서는 셋이다.
    1. 자리를 만든다. Map 값이 없으면 빈 값을 넣고, Array index가 길이와 같으면 끝에 더한다.
    2. id를 정하고 `PathSetPropertyBagDescs`를 부른다.
    3. 값마다 멤버 경로(끝 단계 + 서술 id)로 `PathWrite`한다.

    ReadOnly 호출 끝 대조는 배치 id와 멤버를 깊게 본다(InstancedStruct 대조와 같다). 멤버 대입 `f.m=v`는 준비 상태 resolver로 같은 묶음의 앞 서술 바꾸기 위에서 해석된다.
  - 줄 내보내기: 빈 묶음은 `f=bag()`이다. 비지 않으면 값 없는 `f=bag(<이름>[#<id>]:<형식>,…)` 한 줄 뒤에 멤버 줄을 쓴다(InstancedStruct의 타입 줄 + 멤버 줄과 같다). `FormatTextValue`는 묶음 모양의 값이 있는 항목을 `=<값>`과 함께 쓴다.
    - id는 `IdFromName(이름)`과 다를 때만 쓴다(C++ API·JSON·Sparks·UE 가져오기로 만든 id). 그래서 줄 복사·붙여넣기가 JSON처럼 서술 id(StateTree 바인딩이 가리키는 것)와 배치 TypeId를 보존한다. 쓰지 않은 id는 적용 대상의 같은 이름 규칙을 따르므로, 같은 이름의 다른 id를 가진 묶음에 붙이면 그 id를 이어 쓴다(새 객체·빈 묶음에서는 원래 id와 같다).
  - JSON:
    - 내보내기의 서술 객체 칸은 `id`(36자 소문자)·`name`·`type`(형식 철자의 종류 부분, 예: `Enum`)·`typeObject`(명령행 `<>` 안과 같은 도구 이름 또는 TypeId)·`container`(`Array`·`Set`·`Map`)·`keyType`·`keyTypeObject`다. 칸은 해당할 때만 쓴다.
    - `values`는 배치 struct의 멤버 객체다(키 = 서술 이름).
    - 가져오기:
      - null·`{}`는 비운다.
      - `descs`가 있으면 그 목록으로 서술을 바꾸고(통째 교체 — Map MergeByKey여도 그 항목은 교체), 준비 상태 resolver로 새 배치를 열어 `values`를 병합한다.
      - `descs` 없이 `values`만 있으면 지금 배치에 병합한다(빈 묶음이면 InvalidValue).
      - 모르는 칸, 0 id, 서술 수가 `maxElements`를 넘음(OutOfRange)은 진단이다(그 밖의 서술 진단은 명령행과 같다).
  - 값 순회: 비지 않은 묶음은 `Instanced(배치 TypeId, 빈 이름)` 뒤 배치 struct다. 기존 visitor 넷(Nugget 키 기록·bundle 태그·SetText·Outliner)은 이름을 쓰지 않는다. 키 기록은 배치 TypeId(서술에서 결정적)를 쓴다.

### 28.6 소비자(B9n4)

InstancedStruct 내용으로 내려가는 곳은 PropertyBag 값도 같은 방법으로 내려간다(내용 = 묶음의 배치 struct lease와 값 주소 — `PropertyBag::StructType()`·값 주소). 공용 판정은 종류 판정 `ValueKindHoldsContent(ValueKind)`(MetaSchema)이고 아래가 쓴다(주소 도우미를 두지 않는 까닭은 아래 B9n4 메모).

- weak 교체 `EditReplaceWeak`(ObjectRuntime)·World 엔티티 remap `WorldEntityRemap`(World — 레벨 배치 복제가 묶음 weak 값을 새 handle로 바꾼다).
- 클래스 기본값 되돌리기(`ClassDefaultsRevert`)·그래프 저장 집합(`GraphSaveSet`): 차이 단위는 묶음 통째(InstancedStruct와 같다).
- 에셋 bundle 태그(`AssetBundleTags`): 묶음 멤버 struct가 자기 bundle 목록을 가질 수 있으므로 InstancedStruct처럼 내려간다. bundle 메타 등록 검사(TypeRegistryEditorMeta의 담는 자리 `carries`)도 이때 PropertyBag을 더한다.
- Inspector: 묶음 편집기는 StateTree 편집 단계가 만든다. 그때까지 Inspector는 묶음 필드를 읽기 전용 요약("PropertyBag (n)")으로 보이고 편집을 막는다(조용히 숨기지 않는다).
- 그 밖에 `switch (ValueKind)`가 있는 곳은 새 열거자를 명시 갈래로 받는다(default로 흘려보내지 않는다).
- **구현에서 정한 점(B9n4 — 2026-12-17)**:
  - 나눔: B9n4a는 런타임 소비자(weak 교체·엔티티 remap·클래스 기본값 되돌리기·bundle·bundle 메타 검사와 MetaCompiler 규칙·공용 판정), B9n4b는 에디터(Inspector 읽기 전용 요약·컨테이너 명령)다.
  - 공용 판정은 주소가 아니라 종류 판정 `ValueKindHoldsContent(ValueKind)`(MetaSchema `TypeSchema.h` — InstancedStruct·PropertyBag)다. 소비자는 모두 경로 연산으로 내용에 들어가므로(`PathReadInstancedType`이 묶음에서 배치 lease를 준다) 주소 도우미는 쓰는 곳이 없어 두지 않는다. 경로 실행기·문자열 경로·ReflectionText의 사본 셋은 이것으로 바꾼다.
  - weak 교체·엔티티 remap: 묶음 값·원소·Map 값을 InstancedStruct 내용처럼 내려간다(배치 struct의 멤버 — 멤버 단계는 서술 id). 묶음 멤버의 Object(weak)·Array<Object>·Map 값 Object·Struct 멤버 안 weak·SoftEntityId struct 멤버가 대상이다.
  - 클래스 기본값 되돌리기: 기준 묶음은 늘 비어 있다(생성자는 TypeRegistry 없이 배치를 만들 수 없다 — InstancedStruct와 같은 까닭). 비지 않은 기준은 Unsupported, 연산은 새 종류 `RevertOperation::Kind::ClearPropertyBag`(= `PathSetPropertyBagDescs`에 빈 목록)이고, 판정은 지금 서술이 있으면 다르다. 컨테이너 재생은 묶음 원소·값을 받지 않는다(`IsRevertibleElement` 거짓 — InstancedStruct와 같다).
  - bundle: 필드 bundle 대상 판정(`FieldCarriesBundles`)·등록 검사(`TypeRegistryEditorMeta`의 `carries`)·MetaCompiler `AcceptsAssetBundles`(RMC2202)에 PropertyBag을 더한다. 수집은 값 순회의 `Instanced` 뒤 배치 struct 멤버로 내려간다(배치 struct 멤버의 struct 형식이 bundle 목록을 가질 수 있다). 목록 없는 묶음 필드도 bundle 대상 타입이다(멤버 struct가 자기 목록을 가질 수 있다). `LazyLoad`는 MetaCompiler에서 같은 판정(`AcceptsAssetBundles`)을 쓰므로 묶음 필드에도 붙고, 묶음 codec이 멤버를 `FieldScope`로 쓰므로 `effectiveFlags`로 멤버 SoftObject까지 전해진다(InstancedStruct와 같다).
  - Optional 내부는 성질 표상 PropertyBag이 올 수 없지만, 참조 다시 쓰기의 Optional 갈래는 InstancedStruct처럼 방어로 받는다.
  - 다른 객체 기준 되돌리기(`PlanRevertTo` — Prefab 13.8.2절)의 비지 않은 묶음은 B9n4에서는 Unsupported였다. 지금은 아래 B9n5가 재생한다.
  - **B9n5(비지 않은 묶음 기준으로 되돌리기 — 2026-12-31)**: prefab 인스턴스가 바꾼 StateTree 매개변수를 원형 값으로 되돌리는 데 쓴다. UE Reset to Default는 원본 값을 통째 복사하고, Rocks는 기준 값을 경로 연산으로 재생한다.
    - **계획**: 기준 묶음의 서술이 0개면 전처럼 `ClearPropertyBag` 하나다. 아니면 `ClearPropertyBag`, `SetPropertyBagDescs`(새 종류 — 기준 서술 목록을 연산이 소유한다), 배치 struct 멤버의 재생을 차례로 둔다. 비우기를 앞에 두는 까닭은 `PathSetPropertyBagDescs`가 같은 id의 옛 값을 옮기기 때문이다. 기준 Record에 없는 자리(struct 멤버 안 Transient)는 옛 값이 아니라 기본값이 된다.
    - **기준 읽기**: 형식 버전, 서술에서 다시 계산한 배치 ID와 Record schema의 일치, 서술 규칙을 decode 1단계와 같이 본다(어긋나면 CorruptData). 배치는 배치 표 `Acquire`로 연다. 서술 대상 타입이 등록되지 않았거나 생성 스레드 밖에서 배치가 없으면 Unsupported다.
    - **재생하지 못하는 멤버**: 멤버 재생 규칙은 struct와 같다. 참조·struct 원소 컨테이너와 비지 않은 InstancedStruct를 담은 멤버가 있으면 묶음 전체가 Unsupported이고 아무것도 쓰지 않는다. 단일 Object 멤버(weak)는 참조 resolver로 풀고, `SoftEntityId` struct 멤버는 Prefab 되돌리기가 인스턴스 파생 ID로 바꾼다.
    - **원자성**: 묶음의 연산은 컨테이너 묶음처럼 한 묶음이다. 그 자리만 상자에 분리해 재생하고 한 번 게시한다. 중간에 실패하면(할당 실패, 값 규칙, struct 검증 hook 거부) 객체는 서술까지 그대로다. 묶음 안의 참조는 모두 weak라 간선 변경은 없다. setter 필드는 전처럼 필드 상자 하나에 재생한 뒤 setter를 한 번 부른다.
    - **검증 hook이 있는 struct 안의 자리**: 묶음이나 컨테이너만 담은 상자는 바깥 struct의 hook을 볼 수 없어 게시가 거부된다(`InsideValidatedStruct`). 그래서 hook이 있는 가장 바깥 struct의 자리를 상자에 담는다(경로 쓰기 `RunThroughHookBox`와 같은 단위). 컨테이너 묶음도 전에는 이 자리에서 Unsupported였고 함께 고친다. 자리를 정하는 방법은 아래 B9n6이다.
    - **클래스 기본값 되돌리기**(`PlanRevert`)는 기준이 늘 비어 있으므로 비지 않은 기준을 계속 Unsupported로 둔다. `RevertWouldChange`는 새 종류를 참으로 본다(기준 묶음 비교를 하지 않는다).
  - **B9n6(검증 hook이 있는 struct 되돌리기 — 2026-12-31)**: 전에는 struct 멤버를 하나씩 객체에 쓰고 쓸 때마다 hook을 불렀다. 기준 값이 올바른데 중간 값이 거부될 수 있었다(low ≤ high인 struct를 {0,0}에서 {5,10}으로 되돌리면 {5,0}에서 거부). 사용자는 그 struct를 되돌리지 못했고, prefab 제자리 갱신은 다시 spawn했다. 경로 쓰기 하나를 상자에서 검증하는 규칙(23절)은 그대로다.
    - **규칙**: 같은 가장 바깥 hook struct의 이어진 연산은 그 struct 자리의 상자 하나에 재생하고, 상자 값 트리를 한 번 검증해 게시한다. 컨테이너·PropertyBag 묶음이 그 안에 있으면 바깥 상자에 함께 들어간다.
    - **자리**: 계획이 연산마다 `boxSteps`(상자에 담을 자리까지의 단계 수, 없으면 0)를 적는다. 보통은 가장 바깥 hook struct이고, struct 필드·멤버와 `Optional<struct>`가 그 자리다(비우고 만드는 연산도 같은 상자다). 객체 밖 필드(ExternalFieldStorage XF-D7)와 setter 없는 getter 필드(CN-D25)는 경로 실행기가 최상위 값째로만 분리하고 붙이므로 hook과 상관없이 최상위 필드(1)다. 그래서 객체 밖 필드 안쪽의 컨테이너·PropertyBag 되돌리기도 된다(전에는 Unsupported). PropertyBag 안 멤버의 hook은 묶음 상자가 이미 담으므로 묶음 규칙을 따른다.
    - **연속 보장**: `PlanRevertTo`와 `PlanRevert`는 struct를 깊이 우선으로 펼치므로 한 계획에서 같은 struct의 연산은 늘 이어진다. Prefab 계획기는 같은 최상위 필드의 단위를 스키마 순서(제자리 갱신)나 필드 ID 사슬 순서(직접 되돌리기)로 이어 붙이고, 두 순서 모두 같은 struct의 단위가 이웃한다. 이어지지 않은 연산은 따로 묶고 따로 검증한다(순서를 바꾸지 않는다).
    - **통지**: 상자를 게시할 때마다 최상위 필드를 한 번 알린다(struct 멤버 수와 무관). 묶이지 않는 연산은 전처럼 연산마다 알린다.
    - **실패**: 게시 전에 실패하면(할당 실패, hook 거부, 값 규칙) 그 struct는 그대로다. 같은 계획에서 앞서 게시한 연산과 다른 struct는 게시된 채로 남는다(계획 전체는 원자적이지 않다 — setter 필드만 전체가 원자적이다). `ApplyRevertCounted`의 적용 수에는 실패한 struct의 연산이 들어가지 않는다.
    - **그대로인 것**: 멤버 하나만 되돌려 최종 값이 hook을 어기면 InvalidArgument다. 기준 값 자체가 hook을 어겨도 InvalidArgument이고 값은 그대로다. prefab 제자리 갱신은 이때 전처럼 되돌린 뒤 다시 spawn한다.
  - **B9n7(값 통째 되돌리기 — 2027-01-01)**: 컨테이너·InstancedStruct·PropertyBag은 기준 payload를 상자에 통째로 decode한다([값 통째 되돌리기](WholeValueRevert.ko.md)). 위 B9n5의 재생 연산(`ClearPropertyBag`·`SetPropertyBagDescs`)과 "재생하지 못하는 멤버" 규칙을 대신한다: struct 원소 배열, weak 참조 원소, 비지 않은 InstancedStruct를 담은 묶음도 되돌린다. 상자 자리와 통지는 B9n6 그대로다. 담긴 형식이 등록되지 않은 값은 계속 Unsupported이고, 강한 참조를 담은 컨테이너는 B9n8이다.
  - **B9n4c(후속 — SR0b4a 다음)**: 배치 TypeId는 서술만으로 정해져 revision을 모른다. Sparks enum·struct·클래스가 `RegisterRevision`된 뒤 같은 서술로 Acquire하면 lease 0으로 남은 옛 배치(멤버 lease가 retired 레코드)를 다시 쓴다. 고칠 점: Acquire가 재사용할 배치의 멤버 lease 중 retired가 있으면 그 배치를 쓰지 않고 배치 struct를 `RegisterRevision`으로 새 revision으로 올린다 — 새 묶음은 새 멤버 모양을 쓰고, 옛 묶음이 살아 있으면 옛 배치로 남으며, lease 0이면 옛 레코드가 바로 회수된다. 시험: Sparks struct revision 뒤 같은 서술 묶음이 새 revision 배치를 쓰고, 옛 묶음은 옛 배치로 남는다.
    - 구현에서 정한 점(SR0b4c):
      - 판정: 배치가 쥔 멤버 값 형식·Map 키 형식 lease(`typeLeases_`·`keyLeases_`) 중 하나라도 `IsCurrent()`가 거짓이면 낡은 배치다. 멤버 struct 안쪽 형식의 revision은 host가 그 struct도 다시 등록하므로(TR-D7) 바로 멤버만 본다.
      - 생성 스레드 `Acquire`: 찾은 현재 기록이 낡았으면 lease와 상관없이 새 배치를 `RegisterRevision(옛 token, …)`으로 등록하고 옛 기록은 retired 표지를 둔 채 표에 남는다(옛 묶음의 lease가 옛 레코드를 붙잡고, 그 함수표가 옛 배치를 가리킨다 — lease 0이면 `RegisterRevision` 끝의 `CollectRetired`가 옛 레코드를 바로 회수하고 이어지는 `Collect`가 배치를 뺀다). 기록마다 TR-D1 revision 번호(처음 1, 올리면 옛 번호 + 1)를 둔다. 현재 기록이 `Collect`로 거둬진 뒤(예: 멤버 형식 `RevertRevision`의 재시도) 같은 서술의 새 등록은 revision 1부터 다시 세므로 옛 retired 기록과 번호가 겹칠 수 있다 — 그래서 retired 기록은 번호가 아니라 레코드로 가린다(아래 `Collect`).
      - 기록 찾기는 retired가 아닌 기록만 본다(같은 TypeId의 현재 기록은 하나다). retired 표지와 낡음 판정(`HoldsRetiredType`)은 별개다 — 멤버 형식을 `RevertRevision`으로 되돌리면 retired 배치의 멤버가 다시 현재가 되어 낡지 않지만, 그 배치는 retired라 새 묶음이 쓰지 않는다(새 묶음은 현재 기록을 쓰거나 새로 등록한다).
      - `Collect`: 현재 기록은 지금처럼 `Unregister`를 시도한다. retired 기록이 있을 때만(표가 retired 수를 센다 — 대부분의 Collect는 이 갈래를 돌지 않는다) `CollectRetired`를 한 번 부른 뒤(Busy면 이번에는 회수 없이 진행) 기록 token의 레코드가 TypeRegistry 목록에 없는 것(`HoldsRecord` — generation으로 가린다, PropertyBagLayouts만 쓰는 private 조회)만 표에서 빼고 배치를 해제한다(레코드가 먼저 해제되고 배치는 그 뒤 — 등록이 살아 있는 동안 배치가 산다는 XF10 계약 그대로). 거둔 수에 retired 기록도 센다.
      - 생성 스레드 밖 `Acquire`: lease로 연 배치가 낡았으면 WrongThread·`LayoutNotRegistered`다(새 배치는 생성 스레드만 만든다 — 처음 등록과 같다). host reload 직후에는 생성 스레드가 같은 서술을 한 번 다시 열 때까지 worker가 그 서술의 묶음을 만들지 못한다(이미 만든 묶음은 옛 배치로 계속 쓴다).
      - `Count()`는 retired 기록을 포함한다(Shutdown은 Collect 뒤 남은 기록이 있으면 Busy).
      - 시험: struct·enum 멤버 revision 뒤 재사용 안 함(lease 0 → 배치 revision 2, 옛 기록 바로 회수, Count 그대로), 옛 묶음이 살아 있으면 새 revision 배치와 옛 배치가 공존(옛 값 읽기·새 값의 새 멤버 모양), 옛 묶음을 놓고 Collect하면 retired 기록 회수, Shutdown, 생성 스레드 밖의 낡은 배치 WrongThread, Map 키 enum revision, retired 기록을 레코드로 가림(옛 묶음이 쥔 rev 1 배치와 거둔 뒤 새로 등록한 rev 1 배치가 공존하다 옛 묶음을 놓으면 옛 배치만 빠짐), 그리고 B9n4a의 `RevertRevision` Busy 재시도(lease 0 배치가 현재 revision을 붙잡은 채 되돌리기 성공).
  - **B9n4b(에디터 — SR0b4b) 구현에서 정한 점**:
    - Inspector 행: PropertyBag 필드(struct 멤버 포함)·Array 원소·Map 값은 값 행(Value 마디)이다. 묶음 행은 필드 메타와 상관없이 늘 읽기 전용이고(지을 때 `readOnly` — 쓰기·기본값 되돌리기·붙여넣기가 모두 막힌다) 자식(멤버) 행이 없다. 묶음 편집기는 StateTree 편집 단계가 만든다. 지금까지는 `IsShownField`가 묶음 필드를 조용히 숨겼다 — 이 단계가 고친다.
    - 값 칸: 기본 공장 표의 `ValueKind::PropertyBag` → `MakePropertyBagValue`. 읽기 전용 글자 `Loc("Inspector.PropertyBag.Summary", "PropertyBag ({Count})")`(Count = 서술 수, 빈 묶음 0)이고, 대상마다 배치(서술 목록)가 다르면 "Multiple Values"다. 폭은 글자 칸 폭(`PropertyGridTextValueWidth`)이다.
    - 값 읽기: 묶음은 aggregate라 FieldValue로 읽지 않는다. 원본의 값 다시 읽기(`ReadValues`)가 묶음 값 행은 대상마다 `PathReadInstancedType`(묶음 끝에서 배치 lease — 빈 묶음은 빈 lease)으로 배치 TypeId와 서술 수를 읽어 행 글자(검색 글자 겸)와 다름을 정한다. 읽기 실패는 다른 값 행과 같이 unreadable이고 경고 묶음에 든다.
    - 컨테이너 명령(`EditContainer`): Array·Map의 묶음 원소·값은 aggregate다(넣기·Map Add는 빈 묶음 — aggregate 판정을 `ValueKindHoldsContent`로 넓힌다). 복제는 묶음을 복사한다(`PathElementDuplicable`이 참 — 묶음 Object 멤버는 weak이라 강한 참조가 없다). 지우기·비우기·옮기기는 그대로다. 컨테이너 머리 행은 묶음 원소여도 읽기 전용이 아니다(원소 행만 읽기 전용).
    - 시험(EditorTests): 묶음 필드·원소·Map 값 행이 보이고 읽기 전용, 요약 글자(서술 수·빈 묶음·대상마다 다름), 다른 쪽 편집 뒤 다시 읽기, 값 칸 공장, 원소 넣기(빈 묶음)·복제(서술·값 복사)·지우기와 되돌리기.
    - 한 행 다시 읽기(`ReadOne` — 끌기·Ratio·Rotation 갱신)도 묶음 행은 같은 배치 읽기 갈래다(지금은 읽기 전용이라 닿지 않지만 경로가 늘면 값 읽기 실패 경고가 나지 않게).
    - 후속(StateTree 편집 단계): 묶음 행 복사·붙여넣기(UE `FInstancedPropertyBag` 행 Copy — B9n3b 줄 형식 `bag(...)` + 멤버 줄을 쓴다). 지금은 복사 대상 종류가 아니고 읽기 전용이라 둘 다 막힌다.
  - 모듈 해제: lease 0인 배치도 멤버 struct·enum·클래스를 의존으로 붙잡으므로, 묶음을 모두 놓은 뒤에도 그 모듈의 `ModuleRegistration::Unregister`가 Busy였다(B9n4a 시험에서 발견 — 묶음을 쓴 World·에셋 시험의 모듈 해제). `TypeRegistry::Unregister`·`RevertRevision`은 한 번 시도가 Busy이고 배치 표가 비지 않았으면 `PropertyBags().Collect()`로 lease 0 배치를 거두고, 거둔 것이 있으면 한 번 다시 한다(생성 스레드 — 같은 조건, 거둔 것이 없으면 처음 Busy 그대로, Collect 안의 배치 해제가 다시 들어오면 Collect 재진입 표지로 0). 매 호출마다 표 전체를 돌지 않는다. 묶음이 남아 lease가 있는 배치는 그대로 남고 해제는 Busy다(SRD13과 같다).

### 28.7 나눔

표는 실행 순서다(B9n4c는 B9n4b보다 먼저 한다).

| 단계 | 내용 | StateTree |
|---|---|---|
| B9n1 | 값 종류·성질 표(C++·C#·대조 헤더)·MetaCompiler 철자·descriptor·등록(형질 전파·깊이)·생성 코드(ValueCopy·ValueSame·Trace)·fixture. codec 조각이 생기기 전에는 encode·decode가 PropertyBag 필드를 Unsupported로 끝낸다(시험으로 고정) | SR0b1 |
| B9n2 | Serialization wire 19(형식 시험 먼저)·codec 두 단계·문맥 hook(`AcquirePropertyBagLayout` — 판정 기록은 InstancedStruct의 `CollectInstancedStruct`·`TakeInstancedStruct`를 같이 쓴다)·`PropertyBagIdentical`·그래프 왕복 시험 | SR0b2 |
| B9n3a | 경로 멤버 단계·서술 연산·문자열 resolver | SR0b3a |
| B9n3b | ReflectionText 명령행·JSON·값 순회 | SR0b3b |
| B9n4a | 런타임 소비자(28.6절) | SR0b4a |
| B9n4c | 타입 revision 뒤 배치 재사용(28.6절 B9n4c) | SR0b4c |
| B9n4b | 에디터 소비자 — Inspector 요약·컨테이너 명령(28.6절) | SR0b4b |
| B9n5 | 비지 않은 묶음 기준으로 되돌리기(28.6절 B9n5) | — |
| B9n6 | 검증 hook이 있는 struct를 상자 하나로 되돌리기(28.6절 B9n6) | B9n5 |
| B9n7 | struct 배열 등 상자에 담을 수 있는 모든 값을 통째로 되돌리기([값 통째 되돌리기](WholeValueRevert.ko.md)) | B9n6 |
| B9n8 | 강한 참조를 담은 컨테이너·정적 배열 되돌리기(같은 문서 5절 — 구현 전) | B9n7 |

MetaCompiler(C#)를 바꾸는 B9n1은 착수 때 MetaCompiler 세션에 알린다.

구현에서 정한 점(2026-12-16): B9n1과 B9n2를 한 단계(SR0b1+SR0b2)로 묶었다. 원소 codec 갈래(Array·StaticArray·Map 값)가 InstancedStruct와 같은 도우미(`InstancedContentField`·`EncodeContentElement`·`DecodeContentElement`)를 같이 쓰므로, codec 전 Unsupported 갈래를 따로 두면 바로 지울 코드가 생긴다. 같은 까닭으로 fixture가 부르는 생성 경로 thunk의 PropertyBag 갈래(28.3절 끝 — B9n3 전 Unsupported)도 이 단계에 넣었다.

### 28.8 시험

- B9n1: ObjectRuntime `ValueKindProperties_*`의 새 행, Required·Optional 내부·키 거부, 등록 형질 전파(PropertyBag을 담은 struct의 InstancedStruct 내용·묶음 struct 멤버 거부), 깊이 합. ToolTests `Meta.PropertyBagFieldsReachDescriptorAndGeneratedCode`·`Meta.PropertyBagRejectsRequired`·`Meta.PropertyBagOptionalInnerIsRejected`·`Meta.PropertyBagKeyPositionsAreRejected`, `Meta.ValueKindTable*`의 PropertyBag 칸. fixture ReflectionTestFixtures/PropertyBagFixture.h.
- B9n2: Serialization `PropertyBagWire_*`(필드·원소 자리 byte 대조와 읽기, 모든 잘림·서술 수 상한·모자란 byte·서술 0개 뒤 byte·Record 아님·maxValueBytes와 cursor·서술 목록 불변, writer 오용)와 1.2절 자리 표 시험(WireSlot·KeyedWire·OptionalWire·ValueArray)의 새 칸, ObjectSerialization `PropertyBagGraph_*` — 모든 종류·컨테이너·자리(필드·Array 원소·StaticArray 원소·Map 값·struct 멤버) 왕복과 다시 저장 byte 같음(같은 그래프 weak 값 포함), 필드 wire 손 조립 대조(버전 byte·빈 묶음), 모르는 버전·Record schema 불일치·깨진 서술(빈 이름·같은 id·모르는 종류·종류 불일치·담을 수 없는 struct·깊이 초과) CorruptData, 미등록 enum Reject·ReportAndClear(진단 경로), 깊이 합, 다른 스레드 1단계 WrongThread·등록된 배치 열기, lease가 등록을 붙잡음, Soft 수집 경로, `PropertyBagIdentical_*`(비어 있음·서술 이름 대소문자·id·종류·수, 값 하나씩의 차이, 삽입 순서만 다른 Set·Map, 대소문자만 다른 Name, NaN·−0 비트, weak handle과 struct Record의 weak 한계). fixture에 `PropertyBagWeakPoint`(weak 멤버 struct)를 더한다. 리뷰 반영: `PropertyBagGraph_ObjectRecordWalksBags`(다섯 자리 weak 번호 다시 쓰기 byte 대조, 배치 없는 TypeRegistry의 생성 스레드 등록·같은 결과와 다른 스레드의 풀 수 없는 자리, 미등록 enum 서술의 풀 수 없는 자리, 서술 이름을 바꾼 schema 불일치 CorruptData·버퍼 불변, 스키마 없는 번호 훑기)·`PropertyBagGraph_SchemaLessWalksReachBagRecords`(네 자리 Soft 값 훑기·바꾸기와 Guid 바꾸기)·`PropertyBagGraph_PartialRecordAppliesBags`(묶음 필드·묶음 배열 단위 적용과 weak resolve)·`PropertyBagGraph_HostStructIsNotInstancedContent`(B9n1의 내용 거부 — `CheckInstancedStructContent`·`Emplace`), `FunctionCall_RegistrationRejectsBadTables`의 frame 칸 InstancedStruct·PropertyBag(값·원소).
- B9n3a: ObjectSerialization `PropertyBagPath_*`(모든 자리의 멤버 읽기·쓰기·문자열 경로 왕복, 통째·형 바꾸기 거부와 원소 삽입·지우기 규칙, 서술 읽기·바꾸기·건너뛴 id·실패 때 불변, 원소·Map 값 자리의 없는 키·범위 밖 index, 묶음 아님·ReadOnly(서술 바꾸기와 멤버 쓰기)·깊이 합, weak 대상 검사, 모든 자리의 묶음 멤버 hook struct와 묶음 Array 멤버 원소의 hook, 생성 스레드 밖 새 배치 WrongThread), `ValidateHookPath_HookBehindStorageBoundary`(값 Array 원소·Map 값·InstancedStruct 내용 뒤의 hook).
- B9n3b: ReflectionText `TextPropertyBag_*`(명령행 서술·값, 결정적 id, 거부 진단, JSON 왕복), 값 순회의 Text·Soft.
- B9n4: weak 교체·remap이 묶음 weak 값을 바꿈, 차이 단위, bundle 태그, Inspector 읽기 전용 표시.
- B9n5: ObjectSerialization `ClassDefaultsRevert_PropertyBagBaseline`(서술·수·문자열·배열·struct·weak 멤버를 기준과 같게, 옛 서술은 남지 않음, struct 멤버 자리의 묶음, 계획 연산 순서), `ClassDefaultsRevert_PropertyBagBaselineIsAtomic`(할당 실패마다와 멤버 struct hook 거부에서 서술·값 불변), `ClassDefaultsRevert_PropertyBagBaselineRejections`(struct 원소 배열 Unsupported, 잘린 payload CorruptData, 클래스 기본값 경로), `ClassDefaultsRevert_ContainerInsideValidatedStruct`(hook struct 안 배열의 되돌리기와 거부). PrefabEditor `PrefabOverride_PropertyBagRoundTrip`(수집 → 적용 → 되돌리기 → 빈 수집), `PrefabInPlace_PropertyBag`(원형 묶음이 바뀌면 다시 spawn하지 않고 제자리에서 갱신).
- B9n6: ObjectSerialization `ClassDefaultsRevert_ValidatedStruct`({0,0} → {5,10}과 {5,10} → {20,30} 같은 양방향, 중첩 hook struct, `Optional<struct>`, 계획의 `boxSteps`, 멤버 하나만 되돌리면 전처럼 거부), `ClassDefaultsRevert_ValidatedStructIsAtomic`(기준이 hook을 어기면 거부와 값 불변, 할당 실패마다 불변, 앞서 게시한 다른 struct는 남음), `ExternalFieldRevert_NestedValidatedStruct`(객체 밖 필드의 hook struct 멤버는 최상위 값째 한 번에 넣음). PrefabEditor `PrefabInPlace_ValidatedStruct`(다시 spawn하지 않고 통지 한 번), `PrefabOverride_RevertValidatedStruct`(사용자가 struct를 통째로 되돌리기, 멤버 하나는 전처럼 거부). 시험 타입은 ReflectionTestFixtures `ValidSpan`, WorldTestFixtures `PrefabRange`·`PrefabRangeComponent`다.

### 28.9 UE 대조

- UE `FInstancedPropertyBag`은 USTRUCT라 UPROPERTY 철자가 그 struct 이름이다. Rocks는 값 종류 하나로 두고(묶음 struct가 서술에서 만들어지므로 InstancedStruct와 다른 wire가 필요하다 — SRD11), 놓일 수 있는 자리는 InstancedStruct와 같다.
- UE 직렬화(`FInstancedPropertyBag::Serialize`)는 bag struct 서술(`UPropertyBag` 객체 참조)과 값을 쓰고 custom version으로 관리한다. Rocks는 서술을 값 wire에 직접 쓰고 버전 byte를 둔다(SRD12).
- UE `Identical`은 UScriptStruct 비교(속성별 `Identical`)다. Rocks의 차이는 28.4절(실수 비트, Set·Map 순서 무관).
