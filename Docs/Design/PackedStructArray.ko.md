# 숫자 struct 배열 묶음 저장 설계

개정 1(초안, 교차 검증 전), 2026-12-31. 구현하지 않았다.

숫자 필드로만 된 struct의 배열을 원소마다 태그형 Record로 쓰지 않고, 원소의 필드 구성을 한 번만 적은 뒤 값을 이어 붙여 저장한다. 특정 컴포넌트의 예외가 아니라 리플렉션 배열 codec의 공용 길이다. 바탕 문서는 [리플렉션·빌드 보강](ReflectionFoundations.ko.md)(아래 RF) 4.4·5.4–5.6절이다.

## 1. 문제

### 1.1 지금 모습

`InstancedStaticMeshComponent::perInstanceSmData_`는 `Array<InstancedStaticMeshInstanceData>`다. 원소는 `Transform` 하나(double 10개, 80 byte)이고, 저장하면 원소마다 Record 5개와 필드 14개가 된다.

| 항목 | 원소 하나 |
|---|---|
| 값 | 80 byte |
| 저장 byte(`RecordList` 항목 길이 8 포함) | 700 byte |
| 필드 누계(`maxTotalFields`) | 14 |

막히는 순서는 다음과 같다. 코드의 상수로 계산한 값이며 실행으로 재지 않았다.

| 순서 | 한도 | 이 배열의 원소 수 |
|---|---|---|
| 1 | 필드의 `MaxElements`(지정하지 않아 기본 65,536) | 65,536 |
| 2 | 레벨 필드 값 `MaxLevelValueBytes`(64 MiB) | 95,869 |
| 3 | 배열 공통 상한 `MaxArrayElements`(1,048,576) | 1,048,576 |
| 4 | 레벨 필드 누계 `MaxLevelTotalFields`(1 << 24) | 레벨 전체에서 1,198,372 |
| 5 | 레벨 본문 `MaxLevelBodyBytes`(1 GiB) | 레벨 전체에서 약 153만 |

곧 인스턴스를 여러 컴포넌트로 나눠도 레벨 하나에 약 120만 개가 끝이고, 컴포넌트 하나는 65,536개에서 먼저 막힌다. 1은 숫자만 올리면 풀리지만 2와 4는 저장 형식을 바꿔야 풀린다.

custom data(`Array<float>`)는 이미 `ValueArray`라 원소당 4 byte다. 여기서는 1과 3만 문제다.

### 1.2 UE 5.8

`UInstancedStaticMeshComponent::Serialize`는 두 배열을 `BulkSerialize`로 쓴다(`InstancedStaticMesh.cpp` 3604–3605행). `TArray::BulkSerialize`는 원소 크기(int32)를 적고, 배열을 메모리 그대로 한 덩어리로 읽고 쓴다(`Array.h` 1832행부터). 필드 구성은 적지 않는다. 그래서 원소 struct가 바뀌면 코드가 버전 분기로 옛 형식을 읽어야 한다(같은 호출의 `LARGE_WORLD_COORDINATES` 인자가 그 예다).

### 1.3 이미 있는 길

| 길 | 쓸 수 있나 |
|---|---|
| `BulkDataRef`(메시·애니메이션·오디오) | 아니다. 패키지 export의 bulk 표를 가리킨다. 레벨 본문의 노드는 export가 아니고 본문 전체가 bulk 하나다. prefab 본문·세이브게임·복제 그래프에도 bulk 표가 없다 |
| `Array<uint8>`의 `Bytes` wire(`PackedTangentCurve`) | 아니다. 소유 타입이 형식을 직접 정해 인코딩한다. 편집·override·이관에서 원소 필드를 볼 수 없다 |
| 값 그래프(`SaveValueGraph`) | 아니다. 필드 codec이 같아 같은 `RecordList`가 나온다 |
| `ValueArray`(wire 13) | 아니다. 원소가 단일 값이다. struct 원소는 RF 12절 열린 문제로 남겨 두었다 |

공용 길이 없으므로 새로 만든다.

### 1.4 앞선 결정과의 관계

RF 결정 10은 "struct 값은 용량보다 유연성을 택해 모두 태그형 중첩 Record로 저장한다. 고정 배치는 쓰지 않는다"(2026-11-13 사용자 결정)이고, 결정 16은 struct 배열도 같다고 정했다. 이 설계는 **배열의 숫자 struct 원소에 한해** 두 결정을 고친다.

- 지키는 것: 필드 ID와 wire를 파일에 적으므로 필드를 더하고 빼고 순서를 바꿔도 읽는다. 버전과 이관도 그대로다. UE처럼 메모리 배치를 저장하지 않는다.
- 바뀌는 것: 배열 원소 하나의 byte만 떼어 내면 온전한 Record가 아니다. 필요하면 원소 하나를 Record로 펼치는 함수를 쓴다(4.4절).
- 단일 struct 필드, Map·Optional의 struct 값, 정적 배열은 바꾸지 않는다.

## 2. 대상

원소 struct S가 다음을 모두 만족하는 `Array<S>`(스크립트 타입의 같은 배열 포함)가 대상이다.

1. 저장할 멤버가 모두 숫자 잎이거나, 같은 조건을 만족하는 중첩 struct다. 숫자 잎은 `Bool`, 정수(8–64비트), `Enum`, `Float32`, `Float64`다.
2. 숫자 잎이 하나 이상이다. 저장할 값이 없는 struct는 원소 수를 byte로 검사할 수 없다.
3. 구성 노드(3.1절)가 `MaxPackedLayoutNodes`(4,096) 이하이고 깊이가 `MaxStructDepth`(16) 이하다.

저장할 멤버는 지금과 같이 그 저장 구성에서 빠지는 멤버(`Transient`, 쿠킹의 `EditorOnly`)를 뺀 것이다. EditorOnly 문자열 하나만 숫자가 아닌 struct는 에디터 패키지에서 `RecordList`, 쿠킹에서 묶음이 된다.

`Guid`·`AssetId`·`ClassReference`·`Digest256`은 폭이 고정이지만 대상이 아니다. prefab·복제·Soft 참조 수집이 저장 byte에서 Guid를 찾아 바꾸므로(`ScanWireGuids`, `RewriteWireValueGuids`) 묶음 안에 두면 그 도구를 모두 원소 단위로 돌려야 한다. `BulkDataRef`는 `ContentHash`를 담아 자연히 대상이 아니다.

판정 입력은 스키마와 저장 구성뿐이다. 멤버 주소 함수의 유무처럼 구현에 달린 것은 보지 않는다. 같은 값이면 네이티브 타입이든 스크립트 타입이든 같은 byte가 나와야 한다.

원소가 0개면 지금처럼 `RecordList`(4 byte)다. 1개부터 묶음이다. 빈 배열이 대부분인 기본값 레코드와 지문이 바뀌지 않는다.

## 3. 형식

### 3.1 wire 20 `PackedRecords`

`WireType::PackedRecords = 20`을 더한다. 필드 값 자리에만 온다. 컨테이너 안 자리(`WireSlot`)는 받지 않는다. 모두 little endian이다.

| 순서 | 내용 | 크기 |
|---|---|---|
| 1 | 형식 번호(1) | u8 |
| 2 | 원소 수(1 이상) | u32 |
| 3 | 구성 노드 수 N | u32 |
| 4 | 원소 struct: ID, 버전, 자식 수 | 16 + 4 + 4 |
| 5 | 구성 노드 N개(앞순서) | 노드마다 20 또는 44 |
| 6 | 값: 원소마다 숫자 잎을 노드 순서로 이어 붙인다 | 원소 수 × 행 크기 |

구성 노드는 필드 ID(16)와 wire tag(u32)다. tag가 `Record`면 struct ID(16), 버전(u32), 자식 수(u32)가 이어지고 그 자식이 바로 뒤에 온다. 잎의 tag는 `Bool`·`U32`·`U64`·`I64`·`F32`·`F64`만이다.

잎의 폭은 단일 값과 같다(Bool 1, U32·F32 4, U64·I64·F64 8 byte). `uint8`은 4 byte, `int32`와 enum은 8 byte다. 정수 폭을 넓히는 변경이 wire 호환으로 남는 RF 결정 14를 그대로 따른다.

인스턴스 배열은 노드 14개, 머리 409 byte, 행 80 byte다. 원소가 하나여도 700 byte보다 작다.

### 3.2 행 우선으로 쓰는 까닭

값은 원소(행) 단위로 붙인다. 필드(열) 단위로 모으는 배치와 견주었다. 인스턴스 100,000개를 만들어 Zstd 수준 3으로 압축한 값이다(지금 형식은 20,000개, Record 머리를 흉내 낸 byte). 실제 엔진 출력이 아니라 배치만 비교한 모의 측정이다.

| 장면 | 지금 형식 | 행 우선 | 열 우선 |
|---|---|---|---|
| 흩뿌린 식생(double) | 71.2 | 62.8 | 60.6 |
| 흩뿌린 식생(float에서 온 double) | 45.2 | 38.6 | 34.6 |
| 격자 | 1.7 | 0.8 | 0.0 |

단위는 인스턴스마다 압축 byte다. 압축하지 않으면 지금 700, 묶음은 어느 쪽이든 80이다.

열 우선이 4–10% 더 작지만, 행 우선은 메모리 배치와 순서가 같아 이웃한 double을 한 번에 복사할 수 있고 원소 하나를 읽기 쉽다. UE도 행 순서다. 행 우선으로 정한다(PA-D3).

이 표가 뜻하는 바도 적어 둔다. 압축된 패키지의 디스크 크기는 약 12–15%만 준다. 큰 이득은 푼 byte(8.75배), 필드 누계, 인코딩·해석 시간, 메모리다.

### 3.3 그래프 형식 버전과 옛 파일

- 옛 파일: 필드마다 wire tag가 있으므로 `RecordList`(11)와 `PackedRecords`(20)를 둘 다 읽는다. 재저장할 필요가 없다. 다시 저장하면 묶음이 된다.
- 옛 빌드가 새 파일을 여는 경우: 옛 빌드는 tag 20을 "형이 바뀐 필드"로 본다. 그 정책이 `SkipAndReport`면 배열을 비운 채 열고, 그대로 저장하면 인스턴스를 잃는다. 이를 막으려고 `ObjectGraphFormatVersion`을 4로 올리고 reader는 3과 4를 받는다. 옛 빌드는 4를 `Unsupported`로 거부한다.
- 그래프 writer는 **wire 20을 실제로 쓴 그래프만 4로 적고, 나머지는 3으로 적는다**. 숫자 struct 배열이 없는 패키지는 byte가 바뀌지 않는다. 차이 저장에서 썼다가 걷어 낸 필드는 세지 않는다.
- 클래스 기본값 지문은 `ObjectGraphFormatVersion`을 입력으로 쓴다(`ClassDefaults.cpp` 276행). 이 상수를 지문 전용 `ClassDefaultsFormatVersion`(3)으로 떼어 지문이 한꺼번에 바뀌지 않게 한다. 기본값에 비어 있지 않은 숫자 struct 배열을 둔 타입만 지문이 바뀐다.
- `PackageFormatVersion`은 그대로 4다. 컨테이너 모양은 바뀌지 않는다.
- 그래프 밖에서 필드 값 byte를 따로 저장하는 곳(prefab override 값, 노드 속성 레코드)에는 그래프 버전이 없다. 6.2절에서 다룬다.

### 3.4 쿠킹 키와 재쿠킹 범위

쿠킹 결과의 byte가 달라지므로 `CookerVersion`을 5로 올린다. 이 값은 모든 쿠킹 키의 공통 머리에 들어가 **모든 프로젝트의 쿠킹 패키지를 한 번 다시 만든다**. 셰이더·텍스처처럼 자기 키를 가진 너겟은 다시 만들지 않는다.

올리지 않아도 옛 쿠킹 결과를 읽을 수는 있다. 그러나 같은 키에 두 가지 byte가 생겨 "같은 입력이면 같은 쿠킹 byte"가 깨지고, 콘텐츠 해시로 만드는 패치가 기계마다 달라진다. 레벨만 다시 쿠킹하는 방법도 버렸다. 대상 배열은 에셋에도 있어 어떤 패키지가 바뀌는지 키가 알 수 없다.

에디터 패키지는 다시 만들지 않는다. TestContent의 쿠킹 결과는 다시 만든다.

## 4. 저장과 읽기

### 4.1 저장

`EncodeArrayElements`의 struct 가지가 갈라진다. 스크립트 타입의 `ErasedExternalArray`도 같은 함수를 부른다.

1. 원소 struct의 구성을 만든다. 배열마다 한 번이다. 멤버를 `FieldScope`로 돌며 `ExcludesCurrent`를 지금과 같이 묻는다.
2. 대상이 아니면 지금의 `RecordList`로 쓴다.
3. 필드 누계에 노드 수를 한 번 더하고(`AddFields(N)`) 원소 누계에 원소 수를 더한다(`AddElements`).
4. 머리를 쓰고 값을 쓴다.

값 쓰기는 두 길이다. 결과 byte는 같아야 한다.

- **빠른 길**: 모든 잎의 멤버 함수표에 `address`(bit 멤버는 `readBit`)가 있고 `SubstituteStruct`가 필요 없을 때다. 원소 안의 잎 위치를 첫 원소에서 구하고, 메모리 폭과 wire 폭이 같으며 붙어 있는 잎을 하나로 묶어 복사한다. 인스턴스 배열은 80 byte 복사 하나로 줄고, 원소 사이에 빈 byte가 없으면 배열 전체가 복사 한 번이다.
- **느린 길**: 그 밖이다. 원소를 임시 버퍼에 `EncodeStructRecord`로 쓴 뒤 잎의 payload만 행에 옮긴다. 임시 Record의 필드는 누계에 세지 않는다.

`SubstituteStruct`는 저장 도중 struct 값을 바꾸는 hook이다. 원소마다 부르면 빠른 길을 쓸 수 없으므로 `FieldCodecHooks`에 "이 타입을 바꾸는가"를 묻는 함수 `SubstitutesStruct(TypeId)`를 더한다. 기본은 참이라 재정의하지 않은 hook은 느린 길로 지금과 같이 동작한다. 엔진의 hook(PackageWriter, WorldBody, LevelBody, PrefabBody, LevelSaveChecks, PrefabInstanceRespawn)은 바꾸는 타입만 참으로 답한다.

검사는 지금과 같다. enum은 선언한 값만 받고(비어 있지 않은 enum 열마다 `EnumValueSet` 한 번), 위반하면 `[f[i]]` 경로로 진단한다. `MaxElements`를 넘으면 `ArrayTooLong` 뒤 `CapacityExceeded`다. 참조가 없으므로 Required 검사와 참조만 저장 모드는 이 필드를 지금처럼 건너뛴다.

### 4.2 읽기

두 단계(검증, 적용)가 같은 순서로 읽는다.

1. 머리를 검사한다(4.3절).
2. 구성 노드를 지금 스키마와 맞춘다. 배열마다 한 번이고 규칙은 Record와 같다.
   - 모르는 필드는 `UnknownField` 진단 뒤 그 열을 건너뛴다. 에디터 데이터 없는 빌드의 EditorOnly 멤버는 진단 없이 건너뛴다.
   - 저장된 `Transient`, 형이 바뀐 필드(`retypedField` 정책), 더 높은 struct 버전(`newerVersion` 정책)은 지금 정책을 따른다.
   - 이 데이터에 없어야 하는 플래그의 멤버는 `CorruptData`다.
   - 구성에 없는 멤버는 기본 생성 값으로 남는다.
3. 원소 수만큼 메모리를 예약하고 값을 옮긴다. 검증 단계는 할당하지 않고 bool·enum·좁은 정수 열만 훑는다. float·double 열은 지금도 값 검사가 없어 훑지 않는다.
4. 적용 단계는 원소마다 struct 검증 hook(`validate`)을 부른다. 순서는 안쪽 struct 먼저, 원소 나중으로 지금과 같다. hook이 없으면 부르지 않는다.

진단은 배열마다 한 번이고 경로는 배열 필드다(지금은 원소마다 `[f[i]]`로 나온다). 값 위반의 진단은 원소 번호를 그대로 가진다.

다음이면 느린 길로 간다. 원소 하나를 Record로 펼쳐(4.4절) 기존 `DecodeStructValue`에 넘긴다.

- 구성 안의 struct 버전이 지금보다 낮고 이관 함수가 있다. 이관 함수는 지금처럼 온전한 Record 하나를 받는다. 낮은데 이관 함수가 없으면 지금처럼 `Unsupported`다.
- 관찰 대상 struct(`ObserveStruct`)가 구성에 있다.
- 잎의 멤버 함수표에 `address`나 `writeBit`가 없다.

지금 스키마가 더는 대상이 아니어도(문자열 멤버가 늘었다) 저장된 묶음은 위 규칙으로 읽는다. 반대로 옛 `RecordList`도 지금 길로 읽는다.

wire가 같은지 보는 곳은 한 tag와 비교하지 않고 `FieldAcceptsWire(field, wire)`를 쓴다. struct 원소 배열은 11과 20을 받는다. 대상은 `SkipRetypedField`, `EncodeStructRecord`의 멤버 재확인, `GraphSave.cpp` 629행, `GraphValues.cpp` 58행, `PartialRecord.cpp` 888행, `ObjectRecord.cpp` 1079행이다.

### 4.3 손상된 입력

모두 할당과 원소 읽기 전에 검사하고, 어긋나면 `CorruptData`다.

- 형식 번호가 1이 아니면 `Unsupported`다(새 형식일 수 있다).
- 원소 수 0, 노드 수 0, 노드 수가 `MaxPackedLayoutNodes` 초과, 노드 수 × 20이 남은 byte 초과.
- 자식 수를 따라 내려간 나무가 노드 수와 정확히 맞지 않음, 깊이 16 초과, 자식 없는 struct 노드.
- 0인 필드 ID·struct ID·struct 버전, 같은 부모 안의 중복 필드 ID, 잎에 올 수 없는 tag.
- 행 크기(잎 폭의 합) 0, `원소 수 × 행 크기`의 넘침, 그 값이 남은 byte와 다름.
- Bool 값이 0·1이 아님.

정수 범위와 선언되지 않은 enum 값은 지금의 단일 값 규칙을 따른다(enum은 `unknownEnum` 정책). 원소 struct ID가 지금 형식과 다르면 지금처럼 `TypeMismatch`다.

원소 수는 `MaxPackedElements`와 남은 원소 누계로도 막는다(`CapacityExceeded`). 메모리로 부푸는 비율은 `sizeof(S) / 행 크기`다. 옛 파일의 구성이 1 byte 열 하나뿐이고 지금 struct가 크면 크게 부풀 수 있으므로 지금처럼 `ReserveApply`가 `원소 수 × sizeof(S)`를 적용 전에 청구한다.

### 4.4 원소 하나를 Record로 펼치기

Serialization에 `PackedRecordsReader`와 `PackedRecordsWriter`를 둔다. reader는 원소 i를 태그형 Record byte로 쓰는 `WriteItemRecord(index, out)`을 준다. 필드 순서와 값은 그 구성으로 저장했을 때의 `RecordList` 항목과 같은 byte다. 이관, 관찰, 도구의 걷기, 값 비교가 이것 하나를 쓴다. 한 번에 원소 하나만 펼쳐 메모리는 Record 하나 크기다.

## 5. 한도

| 한도 | 지금 | 바꿈 |
|---|---|---|
| 필드 누계 | 원소마다 TLV 수 | 묶음은 배열마다 노드 수 한 번 |
| 원소 누계 | 원소 수 | 같다 |
| `MaxArrayElements`(1,048,576) | 모든 배열 | 원소 폭이 고정이 아닌 배열과 `RecordList`는 그대로다. 고정 폭 단일 값 `ValueArray`와 `PackedRecords`는 새 상수 `MaxPackedElements`(1 << 24) |
| `MaxElements` 지정 상한 | 1,048,576 | 고정 폭 단일 값이나 struct 원소면 1 << 24. MetaCompiler(`ArrayRules`), 등록 검사, codec이 같은 규칙 |
| `MaxElements` 기본 | 65,536 | 같다 |
| `MaxLevelValueBytes` | 64 MiB | 256 MiB. 이관 버퍼 한도(`maxMigrationBytes`)는 64 MiB 그대로 |

`InstancedStaticMeshComponent`의 `perInstanceSmData_`와 `perInstanceSmCustomData_`에 `MaxElements = 16777216`을 단다. UE는 상한이 없다.

바뀐 뒤의 끝은 다음과 같다.

| 한도 | 인스턴스 수 |
|---|---|
| 컴포넌트 하나(필드 값 256 MiB) | 3,355,438 |
| 레벨 전체(본문 1 GiB) | 약 1,340만 |
| 레벨 전체(원소 누계 1 << 26) | 약 6,700만(custom data 없을 때) |

`MaxLevelValueBytes`를 올려도 손상 입력의 위험은 늘지 않는다. 값 byte는 파일에 실제로 있어야 하고 본문 상한 1 GiB는 그대로다.

한도에 걸린 저장은 지금처럼 어느 한도인지 진단한다.

## 6. 다른 기능에 미치는 영향

### 6.1 편집과 undo

- 원소 하나 고치기: 경로 쓰기는 메모리의 배열을 바꾼다. 저장 형식과 무관하다.
- 편집 기록: Transaction은 값을 복사하거나 바꿔 든다. 값 기록은 이 wire를 쓰지 않는다. 구조 기록(Actor 삭제·생성의 undo, 복제)은 레벨과 같은 한도의 그래프를 쓰므로 함께 작아지고 빨라진다.
- 원소 하나만 저장하는 차이 저장은 하지 않는다. 배열은 지금처럼 통째로 기준과 비교한다. byte가 같으면 저장하지 않는다.

### 6.2 prefab

배열 override는 통째 단위다(Prefab D4). 단위는 그대로이고 byte만 바뀐다.

override 값 byte는 prefab 데이터에 저장되고 새로 인코딩한 값과 비교된다. 옛 데이터의 `RecordList`와 새 `PackedRecords`가 같은 값인데 다르다고 나오면 되돌리기 표시와 전파 판정이 틀린다. ObjectSerialization에 `SameWireValue(wire, payload, wire, payload)`를 둔다. tag가 같으면 byte 비교이고, 11과 20이 섞였으면 원소마다 펼쳐 비교한다. 저장된 값과 새 값을 견주는 모든 곳이 이 함수를 쓴다.

노드 속성 레코드(`NodePropertyWriter::WriteRecords`)는 `RecordList`를 직접 만든다. 원소 struct의 스키마 하나만 알아 중첩 struct의 판정을 할 수 없으므로 그대로 둔다. 읽는 쪽이 둘 다 받고, 비교는 `SameWireValue`가 맡는다.

### 6.3 저장 byte를 직접 걷는 함수

`ObjectRecord.cpp`의 걷기 함수는 모르는 wire를 `opaque`로 세고, 부르는 쪽은 그러면 보수적으로 실패하거나 "읽지 못함"을 남긴다. 새 wire를 모두 가르친다.

| 함수 | 묶음에서 할 일 |
|---|---|
| Guid 바꾸기·찾기 | 값에 Guid가 없다. 머리를 검사하고 지나간다 |
| 참조 번호 바꾸기·찾기(`RewriteRecordReferences`, `VisitRecordReferenceSlots`) | 참조가 없다. 지나간다 |
| `ScanWireNumbers` | 지나간다. `RecordList`일 때는 `uint32` 멤버도 참조 후보로 셌지만 묶음에는 참조가 들어갈 수 없다 |
| Soft 참조·문구 | 없다. 지나간다 |
| `ScanWireRecords`(등록한 struct 종류를 찾는 태그) | 부르는 쪽이 "이 타입을 보는가"를 답하는 함수를 준다. 구성에 그 타입이 있을 때만 원소를 펼쳐 넘긴다 |
| `RewriteWireRecords`(플랫폼별 값) | 구성에 바꿀 타입이 있으면 `opaque`로 센다. 플랫폼별 값 타입은 플랫폼 이름을 담아 묶음의 대상이 아니다 |

머리 검사가 실패하면 지금의 다른 wire처럼 `CorruptData`다.

### 6.4 네트워크 복제와 세이브게임

- 복제는 자기 모양 표로 값을 쓴다. NetReplication은 ObjectSerialization을 쓰지 않으므로 바뀌는 것이 없다. 두 인스턴스 필드는 복제 대상도 아니다.
- 접속할 때 견주는 스키마 요약은 클래스 기본값 지문을 쓴다. 지문이 바뀌는 타입(3.3절)이 있으면 옛 빌드와 새 빌드가 서로 접속하지 못한다. 서버와 클라이언트를 같은 빌드로 내보내는 지금 규칙 안이다.
- 세이브게임은 그래프로 저장한다. 옛 세이브를 읽고, 새 세이브는 묶음을 쓴 그래프만 버전 4다.

## 7. 시험

모두 결정적인 단언이다. 양성·음성을 함께 둔다.

- 형식: 손으로 만든 golden byte(인스턴스 하나, 중첩, bool·정수·enum·bit 멤버). 빠른 길과 느린 길의 byte가 같음. 같은 스키마의 네이티브 struct와 스크립트 struct의 byte가 같음.
- 대상 판정: Guid·문자열·참조·컨테이너·빈 struct·노드 4,097개는 `RecordList`. EditorOnly 문자열이 있는 struct는 에디터와 쿠킹이 다름. 원소 0개는 `RecordList`.
- 왕복과 옛 파일: 고정해 둔 버전 3 그래프 읽기, 다시 저장하면 버전 4, 묶음이 없으면 버전 3과 같은 byte.
- 스키마 변화: 멤버 추가·삭제·순서 바꿈·형 바꿈(정책 둘), 문자열 멤버가 늘어 대상이 아니게 됨, 버전 낮음(이관 있음·없음·안쪽 struct만 낮음), 버전 높음(정책 둘).
- 손상: 4.3절의 항목마다 하나, 모든 자리에서 자르기, 원소 수만 크게 바꾼 머리가 할당 없이 실패.
- 할당 실패: 저장·검증·적용의 모든 할당 자리에서 실패해도 값과 그래프가 그대로.
- 한도: 필드 누계가 노드 수만큼만 늘어남, `MaxElements`·`MaxPackedElements`·값 byte의 경계.
- 걷기 함수마다 묶음이 섞인 레코드에서 `opaque`가 0. `SameWireValue`의 11·20 섞임(같음·값 하나 다름·원소 수 다름).
- prefab: 옛 형식 override가 든 데이터를 열어 다름으로 나오지 않음.
- 레벨: 인스턴스 1,300,000개를 컴포넌트 여럿에 나눈 레벨과 컴포넌트 하나에 넣은 레벨의 저장·열기.

## 8. 측정

`Programs/LevelBench`에 인스턴스 장면을 더한다. 저장 옵션 `packStructArrays`(기본 참, 시험·측정용)를 꺼서 **같은 실행 파일로 앞뒤를** 잰다.

| 장면 | 인스턴스 | 앞 형식 |
|---|---|---|
| 컴포넌트 하나 | 1,000 / 60,000 / 1,000,000 / 3,000,000 | 앞의 둘만 가능 |
| 컴포넌트 100개 | 합 1,000,000 | 가능 |

재는 값은 인코딩, 저장 검증, 해석(Validate), 편입(Commit) 시간, 최대 할당, 푼 byte, Zstd byte, 압축·해제 시간이다. 구간마다 다섯 번 재어 최솟값을 쓴다.

받아들이는 기준은 다음과 같다. 푼 byte는 원소당 81 byte 이하(1,000개 이상). 인코딩과 Validate는 앞 형식의 1/5 이하. 1,000개 장면이 어느 구간에서도 느려지지 않음. 기준에 못 미치면 구간을 나눠 원인을 찾는다.

## 9. 결정

| 번호 | 결정 |
|---|---|
| PA-D1 | 배열의 숫자 struct 원소만 묶는다. RF 결정 10·16을 그 범위에서 고친다 |
| PA-D2 | 지정자로 켜지 않고 스키마로 판정한다. 켜는 것을 잊은 배열이 남지 않고, 읽기는 둘 다 받으므로 끄는 이유가 없다 |
| PA-D3 | 행 우선(3.2절) |
| PA-D4 | 잎의 폭은 단일 값의 wire와 같다. `int32`가 8 byte가 되지만 폭 확장 호환을 지킨다 |
| PA-D5 | 원소 0개는 `RecordList` |
| PA-D6 | 그래프 버전 4는 묶음을 쓴 그래프만. reader는 3과 4 |
| PA-D7 | `CookerVersion`을 올려 전체를 한 번 다시 쿠킹한다 |
| PA-D8 | Guid는 대상이 아니다 |
| PA-D9 | 레벨 필드 값 한도를 256 MiB로 올린다 |

## 10. 단계

| 단계 | 내용 |
|---|---|
| PA1 | Serialization: wire 20, `PackedRecordsReader`·`Writer`, `WriteItemRecord`, 손상 시험 |
| PA2 | ObjectRuntime: 대상 판정, 저장·읽기의 두 길, `SubstitutesStruct`, 한도 상수, MetaCompiler 규칙, 스크립트 배열 |
| PA3 | ObjectSerialization: 그래프 버전, 지문 상수 분리, wire 확인, 걷기 함수, `SameWireValue`와 쓰는 곳 |
| PA4 | 레벨 한도, 인스턴스 필드의 `MaxElements`, `CookerVersion`, TestContent 재쿠킹, 레벨 시험 |
| PA5 | LevelBench 장면과 측정, 문서의 수치 갱신 |

PA1–PA4는 한 묶음으로 올린다. 중간 상태에서는 새 wire를 모르는 걷기 함수가 남기 때문이다. MetaSchema와 ObjectRuntime의 공용 헤더가 바뀌어 거의 모든 모듈이 다시 컴파일된다.

구현이 끝나면 RF 5.4·5.5절과 결정 10·16, LevelPackage 2.6절, 엔진 런타임 43.2절을 고친다.

## 11. 열린 문제

- 고정 폭 배열의 상한을 넓히면(`MaxPackedElements`) 경로로 배열을 늘리는 도구와 스크립트 API도 그만큼 받는다. 편집 화면이 원소 수백만 개를 펼치는 문제는 여기서 다루지 않는다.
- 인스턴스 변환을 float로 줄이는 것은 하지 않는다. UE도 double 행렬로 저장한다.
