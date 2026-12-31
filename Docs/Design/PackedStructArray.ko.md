# 숫자 struct 배열 묶음 저장 설계

개정 7(UE처럼 필드를 지정하는 방식), 2026-12-31. PA4(쓰기)와 PA5의 측정 장면·큰 레벨 시험을 구현했다. 측정이 남았다.

struct 배열은 원소마다 태그형 Record로 저장하는 것이 기본이다. 소유 타입이 `Packed`로 지정한 숫자 struct 배열만 원소의 필드 구성을 한 번 적은 뒤 값을 이어 붙여 저장한다. UE의 `BulkSerialize`에 대응한다. 바탕 문서는 [리플렉션·빌드 보강](ReflectionFoundations.ko.md)(아래 RF) 4.4·5.4–5.6절이다.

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

곧 인스턴스를 여러 컴포넌트로 나눠도 레벨 하나에 약 120만 개가 끝이고, 컴포넌트 하나는 65,536개에서 먼저 막힌다. 1과 3은 숫자만 올리면 풀리지만 2와 4는 저장 형식을 바꿔야 풀린다.

custom data(`Array<float>`)는 이미 `ValueArray`라 원소당 4 byte다. 여기서는 1과 3만 문제다.

### 1.2 UE 5.8

`UInstancedStaticMeshComponent::Serialize`는 두 배열을 `BulkSerialize`로 쓴다(`InstancedStaticMesh.cpp` 3604–3605행 저장, 3583–3586행 읽기). `TArray::BulkSerialize`(`Array.h` 1832행)는 원소 크기를 먼저 적는다. 쿠킹 저장, 읽기, transaction에서는 배열 메모리를 한 덩어리로 다루고, 쿠킹이 아닌 저장과 byte swap에서는 원소마다 직렬화한다. 필드 구성은 적지 않아 읽을 때 원소 크기가 다르면 오류다. 원소 struct가 바뀌면 코드가 옛 형식을 따로 읽는다(같은 파일 3564–3572행).

이 저장은 **소유 타입이 고른 배열에만** 쓰인다. 필드에 `SkipSerialization`을 달아 보통 저장에서 빼고(`InstancedStaticMeshComponent.h` 167행) `Serialize`에서 직접 부른다. 스킨 메시 인스턴스의 custom data도 같다(`InstancedSkinnedMeshComponent.cpp` 208행). 식생의 에디터 인스턴스는 조금 다르다. undo에서만 `BulkSerialize`를 쓰고, 저장할 때는 소유 타입이 원소마다 태그 없이 직접 직렬화한다(`InstancedFoliage.cpp` 510–517행). 지정하지 않은 struct 배열은 원소마다 태그로 저장한다(`UScriptStruct::SerializeItem`의 `SerializeTaggedProperties`, `Class.cpp` 3420행). 직접 직렬화하거나 binary로 정한 struct와 쿠킹의 unversioned 저장은 따로다.

### 1.3 이미 있는 길

| 길 | 쓸 수 있나 |
|---|---|
| `BulkDataRef`(메시·애니메이션·오디오) | 아니다. 패키지 export의 bulk 표를 가리킨다. 레벨 본문의 노드는 export가 아니고 본문 전체가 bulk 하나다. prefab 본문·세이브게임·복제 그래프에도 bulk 표가 없다 |
| `Array<uint8>`의 `Bytes` wire(`PackedTangentCurve`) | 아니다. 소유 타입이 형식을 직접 정해 인코딩한다. 편집·override·이관에서 원소 필드를 볼 수 없다 |
| 값 조각 저장(`SaveStructRecord`·`EncodeObjectRecord`) | 아니다. 필드 codec이 같아 같은 `RecordList`가 나온다 |
| `ValueArray`(wire 13) | 아니다. 원소가 단일 값이다. struct 원소는 RF 12절 열린 문제로 남겨 두었다 |

공용 길이 없으므로 새로 만든다.

### 1.4 앞선 결정과의 관계

RF 결정 10은 "struct 값은 용량보다 유연성을 택해 모두 태그형 중첩 Record로 저장한다. 고정 배치는 쓰지 않는다"(2026-11-13 사용자 결정)이고, 결정 16은 struct 배열도 같다고 정했다. 예외를 둘지 물은 데 대해 사용자는 "언리얼 방식을 따라"라고 정했다(2026-12-31). 그래서 태그형을 기본으로 두고, **소유 타입이 지정한 배열만** 예외로 한다.

- 지키는 것: 지정하지 않은 struct 값과 배열의 byte는 바뀌지 않는다. 지정한 배열도 필드 ID와 wire를 파일에 적으므로 필드를 더하고 빼고 순서를 바꿔도 읽는다.
- 바뀌는 것: 지정한 배열은 원소 하나의 byte만 떼어 내면 온전한 Record가 아니다. 필요하면 원소 하나를 Record로 펼치는 함수를 쓴다(4.5절).
- UE와 다른 것: UE는 원소 크기만 적고, 원소 struct가 바뀌면 소유 타입의 코드가 옛 형식을 읽는다. 여기서는 배열마다 필드 구성(인스턴스 배열은 409 byte)을 적는다. 결정 10의 유연성을 지키고, prefab 비교와 struct 이관이 소유 타입의 코드 없이 되게 하려는 것이다.

## 2. 대상

### 2.1 어디서 쓰나

묶음은 **형식 버전이 있는 객체 그래프를 쓸 때만** 쓴다. `SaveObjectGraph`와 `SaveObjectGraphSet`이 여기에 든다. 레벨·prefab 본문, 에셋 패키지, 위젯, 세이브게임, 구조 undo와 복제가 이 길이다.

그래프 밖에서 필드 값 byte를 만드는 곳은 지금처럼 `RecordList`로 쓴다.

| 곳 | 저장되는 자리 |
|---|---|
| `EncodeObjectRecord` | prefab override 값, 메시 묶기, 시뮬레이션 변경, 버튼 기록, 월드 저장 필드 |
| `SaveStructRecord` | 노드 그래프·머티리얼·사운드·Plume 노드 속성, 어빌리티 상태, 지형 브러시, 파라미터 해시 |
| 클래스 기본값 레코드 | 지문, 되돌리기 |

이 자리들은 형식 버전이 없어 옛 빌드가 새 byte를 거부할 수 없고, byte를 그대로 비교하거나 해시한다. 원소도 적다. 묶지 않으면 옛 byte와 새 byte가 같으므로 비교·해시·지문이 바뀌지 않는다(PA-D10).

**읽기는 어디서나 둘 다 받는다.** 그래프에서 꺼낸 값이 그래프 밖 경로로 해석되는 일이 있기 때문이다(prefab 원형 노드의 값을 인스턴스에 적용하기, 되돌리기).

문맥 함수 `FieldEncodeContext::PacksStructArrays()`가 이것을 정한다. 기본은 거짓이고 그래프 저장 문맥만 저장 옵션 `packStructArrays`(기본 참)를 돌려준다.

### 2.2 어떤 배열인가

네이티브 타입의 `Array<S>` 필드에 `ROCKS_PROPERTY(Packed)`를 단다. 원소 단위로 복제하는 `NetArray<S>`와 `NetList<S>`도 저장은 `Array`와 같으므로 달 수 있다. MetaCompiler가 다음을 검사하고 어긋나면 오류로 끝낸다. 조건에 맞지 않는 배열이 조용히 태그형으로 돌아가는 일은 없다.

1. S의 필드가 모두 숫자 잎이거나 같은 조건을 만족하는 중첩 struct다. 숫자 잎은 `Bool`, 정수(8–64비트), `Enum`, `Float32`, `Float64`다.
2. S와 중첩 struct에 `Transient`, `EditorOnly`, `DuplicateTransient`, `NonTryoutDuplicateTransient` 필드가 없다. UE의 `BulkSerialize`도 모든 멤버를 쓰는 struct만 받는다. 구성이 에디터와 쿠킹에서 같아진다.
3. 숫자 잎이 하나 이상이다. 저장할 값이 없는 struct는 원소 수를 byte로 검사할 수 없다.
4. 구성 노드(3.1절)가 `MaxPackedLayoutNodes`(4,096) 이하이고 깊이가 `MaxStructDepth`(16) 이하다.

실행 스키마에는 `FieldFlags::Packed`(524288)로 싣는다. 저장은 필드 자신의 `flags`만 보고 안쪽 멤버로 전파하지 않는다.

`Array`가 아닌 필드(단일 값, 정적 배열, Map, Set, Optional, 숫자 배열)와 이벤트 필드, 함수 칸에는 달 수 없다. 참조 필드에만 다는 지정자(`Subobject` 등)와도 함께 쓸 수 없다. 런타임의 타입 등록도 같은 검사를 한다. 스크립트 타입의 필드에는 지정자를 두지 않는다. UE 블루프린트도 `BulkSerialize`를 고를 수 없다. 네이티브 필드를 물려받은 스크립트 클래스는 네이티브 codec을 그대로 쓴다.

`Guid`·`AssetId`·`ClassReference`·`Digest256`은 폭이 고정이지만 받지 않는다. prefab과 복제가 저장 byte에서 Guid를 찾아 바꾸는데, Guid 걷기는 모르는 wire를 조용히 지나친다. 묶음 안에 Guid를 두면 참조가 옛 대상을 가리킨 채 남는다.

이 조건 때문에 저장 도중 struct를 보거나 바꾸는 hook(`SubstituteStruct`, `ObserveStruct`)이 묶음과 만나지 않는다. 지금 hook이 다루는 타입은 `SoftEntityId`(Guid), `BulkDataRef`(해시), 플랫폼별 값(EditorOnly 표)뿐이고 셋 다 조건에 맞지 않는다. 앞으로 숫자뿐인 타입을 다루는 hook이 생기면 이 절을 함께 고친다.

원소가 0개면 지금처럼 `RecordList`(4 byte)다. 포함 필터(세이브게임)가 S의 멤버를 하나라도 빼는 저장에서도 `RecordList`로 쓴다. 이 경우를 빼면 구성은 타입마다 하나다.

처음 지정하는 필드는 `InstancedStaticMeshComponent::perInstanceSmData_` 하나다. `perInstanceSmCustomData_`는 이미 이어 붙은 `ValueArray`다. 식생처럼 인스턴스를 많이 담는 다른 필드는 그 필드의 소유자가 단다.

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

값은 원소(행) 단위로 붙인다. 필드(열) 단위로 모으는 배치와 견주었다. 인스턴스 100,000개를 만들어 Zstd 수준 3으로 압축한 값이다(지금 형식은 20,000개, Record 머리를 흉내 낸 byte). 엔진 출력이 아니라 배치만 비교한 모의 측정이다.

| 장면 | 지금 형식 | 행 우선 | 열 우선 |
|---|---|---|---|
| 흩뿌린 식생(double) | 71.2 | 62.8 | 60.6 |
| 흩뿌린 식생(float에서 온 double) | 45.2 | 38.6 | 34.6 |
| 격자 | 1.7 | 0.8 | 0.0 |

단위는 인스턴스마다 압축 byte다. 압축하지 않으면 지금 700, 묶음은 어느 쪽이든 80이다.

식생 두 장면에서 열 우선이 약 3.5–10% 더 작다. 행 우선은 메모리 배치와 순서가 같아 이웃한 double을 한 번에 복사할 수 있고 원소 하나를 읽기 쉽다. UE도 행 순서다. 행 우선으로 정한다(PA-D3).

이 표가 뜻하는 바도 적어 둔다. 압축된 패키지의 디스크 크기는 식생 장면에서 약 12–15%만 준다. 큰 이득은 푼 byte(8.75배)와 필드 누계다. 시간과 메모리는 8절에서 잰다.

### 3.3 그래프 형식 버전과 옛 파일

- 옛 파일: 필드마다 wire tag가 있으므로 `RecordList`(11)와 `PackedRecords`(20)를 둘 다 읽는다. 다시 저장하면 묶음이 된다.
- 옛 빌드가 새 파일을 여는 경우: 옛 빌드는 tag 20을 "형이 바뀐 필드"로 본다. 기본 정책은 읽기 실패이고 에디터는 읽기 전용으로 연다. 세이브게임은 그 필드를 건너뛰고 읽으므로 다시 저장하면 값을 잃는다. 이를 막으려고 `ObjectGraphFormatVersion`을 4로 올리고 reader는 3과 4를 받는다. 옛 빌드는 4를 `Unsupported`로 거부한다.
- 그래프 writer는 **wire 20이 든 그래프만 4로 적고, 나머지는 3으로 적는다**. 지정한 배열이 없는 패키지는 byte가 바뀌지 않는다. 차이 저장에서 썼다가 걷어 낸 필드는 세지 않는다. 판정은 노드를 모두 인코딩한 뒤이고 헤더는 그 뒤에 쓴다.
- 클래스 기본값 지문은 `ObjectGraphFormatVersion`을 입력으로 쓴다(`ClassDefaults.cpp` 276행). 지문 전용 상수 `ClassDefaultsFormatVersion`(3)으로 떼어 낸다. 기본값 레코드는 묶지 않으므로(2.1절) 지문은 하나도 바뀌지 않는다.
- `PackageFormatVersion`은 그대로 4다. 컨테이너 모양은 바뀌지 않는다.

기준과 다른 값만 저장하는 차이 저장은 묶은 값을 태그형 기본값 레코드와 견주게 된다. `OmitCurrent`는 byte가 다르고 **지금 값을 쓰는 동안 묶음이 하나라도 들어갔으면** 바깥 tag와 무관하게 `SameWireValue`(4.5절)로 견준다. Map이나 Atomic struct 안의 배열처럼 바깥 tag가 같은 값도 여기에 든다. 견주지 않으면 기본값과 같은 값이 저장되어, 나중에 클래스 기본값을 바꿔도 따라가지 않는다. 원소 수가 다르면 바로 다르다고 답한다.

### 3.4 쿠킹 키와 재쿠킹 범위

쿠킹 결과의 byte가 달라지므로 `CookerVersion`을 4에서 5로 올린다. 이 값은 대상마다의 쿠킹 키에 들어가므로 **모든 프로젝트의 쿠킹 패키지를 한 번 다시 만든다**. build key에는 들어가지 않아 자기 키를 가진 셰이더·텍스처 너겟은 다시 만들지 않는다.

올리지 않아도 옛 쿠킹 결과를 읽을 수는 있다. 그러나 같은 키에 두 가지 byte가 생겨 "같은 입력이면 같은 쿠킹 byte"가 깨지고, 콘텐츠 해시로 만드는 패치가 기계마다 달라진다. 바뀌는 것은 인스턴스가 든 레벨과 prefab뿐이지만, 키는 어떤 패키지에 지정한 배열이 들었는지 알 수 없어 그것만 골라 다시 쿠킹하지 못한다.

앞으로 다른 필드에 `Packed`를 달거나 뗄 때도 쿠킹 byte가 바뀐다. 사람이 `CookerVersion`을 올리는 것을 잊지 않도록, 쿠킹 키에 드는 타입 표 지문(`HashTypeTable`)에 `Packed` 필드의 (타입 ID, 필드 ID) 목록을 넣는다. 타입 목록 뒤에 덧붙이고, 지정한 필드가 하나도 없으면 아무것도 덧붙이지 않아 지금과 같은 지문이다.

에디터 패키지는 다시 만들지 않는다. TestContent의 쿠킹 결과는 다시 만든다. 레벨 콘텐츠 해시는 본문 byte의 해시라 버전을 올리지 않아도 바뀐다.

## 4. 저장과 읽기

### 4.1 저장

갈라지는 자리는 `EncodeArrayField`(생성 타입) 하나다. 스크립트 타입의 배열(`ErasedExternalArray.cpp`)과 정적 배열은 늘 `RecordList`로 쓴다.

1. 필드에 `Packed`가 없거나, 문맥이 묶기를 쓰지 않거나, 원소가 0개면 지금 길이다.
2. 원소 struct의 구성을 만든다. 배열마다 한 번이다. 멤버를 `FieldScope`로 돌며 `ExcludesCurrent`를 묻는다.
3. 빠지는 멤버가 있으면(2.2절의 포함 필터) 지금 길이다.
4. 필드 누계에 노드 수를 한 번(`AddFields(N)`), 원소 누계에 원소 수를 더한다(`AddElements`).
5. 머리를 쓰고, 원소 순서로 잎의 값을 쓴다. 잎의 순서가 태그형과 같으므로 잘못된 값의 진단도 같은 순서로 나온다.

값 쓰기는 기본이 **잎마다 멤버 함수(`encode`) 부르기**다. 잎의 필드 payload는 묶음의 값과 같은 byte라 그대로 이어 붙는다. 범위 검사와 enum 판정, `[f[i]]` 경로 진단이 지금과 같다.

그 위에 **구간 복사**를 둔다. 메모리와 wire의 표현이 같은 잎(`float`, `double`, `uint32`, `uint64`, `int64`)은 메모리에서 붙어 있는 동안 모았다가 한 번에 복사한다. 구간은 원소 경계에서 끊지 않으므로, 원소 안과 사이에 다른 잎이나 빈 byte가 없으면 배열 전체가 복사 한 번이다. 인스턴스 배열이 그렇다. bool은 메모리 값이 0·1이 아닐 수 있으므로 복사하지 않는다. 두 길의 byte는 같아야 한다.

`MaxElements`를 넘으면 지금처럼 `ArrayTooLong` 뒤 `CapacityExceeded`다. 참조가 없으므로 Required 검사와 참조만 저장 모드는 이 필드를 지금처럼 건너뛴다.

### 4.2 읽기

두 단계(검증, 적용)가 같은 순서로 읽는다.

1. 머리를 검사한다(4.4절).
2. 구성 노드를 지금 스키마와 맞춘다. 배열마다 한 번이고 규칙은 Record와 같다.
   - 모르는 필드는 `UnknownField` 진단 뒤 그 열을 건너뛴다. 에디터 데이터 없는 빌드의 EditorOnly 멤버는 진단 없이 건너뛴다.
   - 저장된 `Transient`, 형이 바뀐 필드(`retypedField` 정책), 더 높은 struct 버전(`newerVersion` 정책)은 지금 정책을 따른다.
   - 이 데이터에 없어야 하는 플래그의 멤버는 `CorruptData`다.
   - 실효 플래그가 `skippedFlags`에 걸리는 열(예: 복제할 때의 `DuplicateTransient`)은 검증만 하고 적용하지 않는다. 이관한 원소에서도 값을 검증한다.
   - 참조(강한·약한) 멤버에 놓인 숫자 잎은 tag가 같아도 형이 바뀐 필드다. 그래프의 참조도 U32로 저장하지만, 참조 번호를 바꾸는 걷기는 묶음의 잎을 보지 않는다. 숫자 멤버를 참조로 바꾼 파일은 태그형과 달리 번호로 해석하지 않는다.
   - 구성에 없는 멤버는 원소 기본 생성 값으로 남는다. 0으로 채우지 않는다(`Transform`의 scale 기본값은 1이다).
   - 건너뛰는 열 아래의 struct 노드는 버전을 보지 않는다. 이관도 `Unsupported`도 일으키지 않는다.
3. 원소 메모리를 예약하고 기본 생성한 뒤 값을 옮긴다. 기본은 잎마다 멤버 함수(`decode`)에 그 잎의 byte를 필드 값으로 넘기는 것이다. byte가 필드 payload 안에 있으므로 지금의 reader 규칙 안이다. 4.1절의 구간은 복사한다. 검증 단계는 할당하지 않고, 구간 복사할 열은 값 검사가 없어 읽지 않는다.
   배열 자신이 건너뛰는 필드면 다른 버전의 구성을 이관하지 않고 형식만 본다. 쓰지 않을 값이다.
4. 적용 단계는 원소마다 struct 검증 hook(`validate`)을 부른다. 구성에 있고 실제로 적용한 struct 노드만, 안쪽 먼저 부른다(지금과 같다). hook이 없으면 부르지 않는다.

구성에 대한 진단은 배열마다 한 번이고 경로는 배열 필드다(지금은 원소마다 `[f[i]]`로 나온다). 값 위반의 진단은 원소 번호를 그대로 가진다.

present 알림(`MarkPresent`)은 배열 필드 자신에만 보낸다. 원소 안의 멤버에는 보내지 않는다. 관찰 hook이 원소 struct를 관찰하면 `Unsupported`로 거부한다. 관찰은 원소마다 Record를 넘기는 약속이라 값을 조용히 빠뜨리지 않게 한다. 멤버 주소 함수(`address`)가 없는 중첩 struct 멤버도 `Unsupported`다. 생성 코드는 늘 채운다.

읽기는 필드의 `Packed`를 보지 않는다. 참조를 가진 struct의 배열(`StructRefArray`)도 저장된 묶음을 읽는다. 지정자를 뗐거나 S에 문자열 멤버가 늘어 더는 지정할 수 없는 배열도 저장된 묶음을 위 규칙으로 읽는다. 정적 배열 필드가 묶음을 만나면 "형이 바뀐 필드"로 다룬다. 스크립트 타입의 `Array<S>`는 스키마가 네이티브와 같아 wire만으로 가릴 수 없다. 스크립트 배열은 묶음을 쓰지 않으므로 손상된 파일에서만 만나며, decode가 정책과 무관하게 `TypeMismatch`로 끝낸다. 지정한 배열을 정적 배열로 바꾸려면 UE처럼 소유 타입이 옛 값을 옮겨야 한다.

### 4.3 이관

구성 안의 struct 버전이 지금보다 낮으면 이관한다. 이관 함수(로드 옵션의 `migrateStruct`, 다음으로 타입의 `migrate`)는 지금처럼 온전한 Record 하나를 받는다.

1. 검증 단계에서 원소를 하나씩 Record로 펼쳐 이관한다. 바깥 struct 먼저, 그 결과의 안쪽 struct 나중이다.
2. 결과를 **지금 버전의 필드 값 하나**로 다시 모은다. 이관 함수는 모든 필드를 쓸 의무가 없어 결과의 필드 구성이 원소마다 다를 수 있다. 모든 결과의 구성이 같고 잎이 숫자뿐이면 묶음, 아니면 `RecordList`로 모은다. 타입이 아니라 결과 byte로 판단한다. 첫 원소의 결과로 구성을 정하고, 다른 구성이 나오면 처음부터 다시 이관해 `RecordList`로 모은다(이관은 순수 함수다). 펼친 Record와 이관 결과는 원소마다 버린다.
3. 모은 값은 필드 하나짜리 Record로 감싸 보관한다. 두 단계 모두 그 Record를 연 뒤 안의 필드를 보통 필드처럼 읽는다. 적용 단계는 원소의 이관을 다시 부르지 않고 검증 단계의 기록만 같은 순서로 꺼낸다. 어느 길을 탈지는 저장된 버전만으로 정하므로 두 단계가 어긋나지 않는다.

감싸는 까닭은 reader가 부모 입력 밖의 byte를 거부하기 때문이다(`RecordReader::OpenValue`). 펼친 Record와 감싼 Record는 모두 지금의 `OpenRecordBytes`로 열 수 없다.

문맥에 셋을 더하고 `GraphLoad`·`GraphApply`, `StructRecord`, `PartialRecord`의 문맥이 구현한다.

- `OpenPackedSpace()`: 입력 밖 Record를 여는 데 쓸 allocator와 한도(`PackedDecodeSpace`)를 준다. 펼친 Record는 이것으로 `RecordReader::Open`을 부른다. 수명은 호출이 끝날 때까지다.
- `MigrateDetached(...)`: 결과를 보관하지 않는 이관이다. `MigrateStruct`는 이것을 부른 뒤 결과를 보관한다.
- `KeepMigratedField(...)`: 모은 값 하나를 지금의 이관 기록과 같은 순서 줄에 넣는다. 적용 단계는 `MigrateStruct`로 꺼낸다.

이관 보관 한도(`maxMigrationBytes`)에는 모은 값의 크기만 센다. 원소마다 Record를 보관하면 인스턴스 약 9.7만 개에서 64 MiB를 넘어, struct 버전을 한 번 올리는 것만으로 큰 레벨이 열리지 않는다. 펼친 Record의 필드는 누계에 세지 않는다. 작업량은 원소마다 `노드 수 + 행 크기`를 센다. 펼친 byte를 그대로 세면 레벨에 담을 수 있는 가장 큰 배열에서 작업량 한도를 넘는다.

이관 함수가 없으면 지금처럼 `Unsupported`다.

### 4.4 손상된 입력

모두 할당과 원소 읽기 전에 검사하고, 어긋나면 `CorruptData`다.

- 형식 번호가 1이 아니면 `Unsupported`다(새 형식일 수 있다).
- 원소 수 0, 노드 수 0, 노드 수가 `MaxPackedLayoutNodes` 초과, 노드 수 × 20이 남은 byte 초과.
- 자식 수를 따라 내려간 나무가 노드 수와 정확히 맞지 않음, 깊이 16 초과, 자식 없는 struct 노드.
- 0인 필드 ID·struct ID·struct 버전, 같은 부모 안의 중복 필드 ID, 잎에 올 수 없는 tag.
- 행 크기(잎 폭의 합) 0, `원소 수 × 행 크기`의 넘침, 그 값이 남은 byte와 다름.
- Bool 값이 0·1이 아님(검증 단계에서 그 열만 훑는다).

정수 범위와 선언되지 않은 enum 값은 지금의 단일 값 규칙을 따른다. 원소 struct나 중첩 struct의 ID가 지금 형식과 다르면 지금처럼 `TypeMismatch`다.

최상위 필드의 묶음은 `OpenRecordList`와 같이 payload byte를 예산에 먼저 청구한다. 원소 수는 `MaxArrayElements`와 남은 원소 누계로도 막는다. 메모리로 부푸는 비율은 `sizeof(S) / 행 크기`다. `RecordList`는 원소마다 최소 52 byte라 부푸는 정도가 작았지만, 묶음은 1 byte 열 하나로 된 파일이 큰 struct를 1,600만 개 만들 수 있다. `원소 수 × sizeof(S)`가 문맥의 전체 byte 한도의 4배를 넘으면 할당 전에 `CapacityExceeded`다. 이관할 묶음은 이관 함수를 부르기 전에 남은 원소 누계와 이 비율을 먼저 본다. 4배는 작은 struct가 커진 정상 파일을 막지 않기 위한 여유다.

### 4.5 펼치기와 비교

Serialization에 `PackedRecordsReader`와 `PackedRecordsWriter`를 둔다. reader의 `WriteItemRecord(index, out)`는 원소 하나를 태그형 Record로 쓴다. 필드 순서와 값은 같은 구성으로 저장한 `RecordList` 항목과 같은 byte다. 한 번에 원소 하나만 펼쳐 메모리는 Record 하나 크기다. 이관, 비교, 걷기가 이것을 쓴다.

ObjectSerialization에 `SameWireValue(wireA, a, wireB, b)`를 둔다. 값이 같은가를 답한다. byte와 tag가 모두 같으면 참이다. 다르면 컨테이너 안(Record, `RecordList`, Map, Optional, InstancedStruct, PropertyBag)까지 나란히 내려가며 견주고, 11과 20이 만나면 원소마다 펼쳐 견준다. 바깥 tag가 같고 안쪽 배열만 다른 형식인 값도 같다고 답해야 한다.

그래프에서 꺼낸 byte를 그래프 밖에 저장하는 곳은 지금 없다(prefab 이월은 옛 override 레코드만 복사한다). 그런 곳이 생기면 값 안의 묶음을 `RecordList`로 펼쳐 저장해야 한다.

### 4.6 wire를 확인하는 곳

한 tag와 비교하던 곳은 `FieldAcceptsWire(field, wire)`를 쓴다. struct 원소의 네이티브 가변 배열은 11과 20을 받는다.

| 파일 | 자리 |
|---|---|
| `FieldValueParse.h` | `SkipRetypedField` |
| `ArrayFieldCodec.h` | 배열 decode의 wire 확인과 struct 배열 decode |
| `StructFieldCodec.h`, `GraphSave.cpp` 629행 | 멤버·필드가 쓴 wire 재확인 |
| `PartialRecord.cpp` 888행, `ObjectRecord.cpp` 1079행 | 필드 단위의 wire 대조 |
| `GraphLoad`, `GraphApply`, `StructRecord`, `PartialRecord` | `OpenRecordList` 옆에 `OpenPackedRecords` 추가. `ClassDefaultsRevert`의 문맥은 지금처럼 `Unsupported` |

이벤트 바인딩도 `RecordList`를 쓰지만(`GraphEvents.cpp`) 이 설계와 무관하다. 함께 바꾸지 않는다.

## 5. 한도

| 한도 | 지금 | 바꿈 |
|---|---|---|
| 필드 누계 | 원소마다 TLV 수 | 묶음은 배열마다 노드 수 한 번 |
| 원소 누계 | 원소 수 | 같다 |
| `MaxArrayElements` | 1,048,576 | 1 << 24 |
| `MaxElements` 기본 | 65,536 | 같다 |
| `MaxLevelValueBytes`(이관 보관 한도도 이 값을 쓴다) | 64 MiB | 256 MiB |
| `LevelSaveChecks.cpp`의 `CheckMaxValueBytes` | 64 MiB | 256 MiB(레벨과 같은 값이어야 저장 검증이 막지 않는다) |

`MaxArrayElements`는 종류를 가리지 않고 올린다. custom data 같은 숫자 배열에도 필요하고, 종류마다 다르게 두면 등록 검사, MetaCompiler, 경로 쓰기, PropertyBag, 스크립트, 텍스트 codec이 모두 종류를 구분해야 한다. 어떤 배열이든 원소마다 최소 byte가 있어 필드 값 byte 한도가 실제 상한이다. 상수를 따로 적어 둔 MetaCompiler `SchemaModel.cs`의 `ArrayRules`도 함께 고친다.

`MaxArrayElements`를 필드의 `MaxElements = 1048576`과 같은 값으로 여기고 쓰는 두 곳은 1 MiB 상수로 고정한다. 그대로 두면 앞 단계는 통과하고 저장에서 실패한다.

- `SaveData.cpp`의 `MaxWorldStatePartBytes`: 세이브게임의 월드 상태를 나누는 조각 크기다. 1 MiB를 넘는 월드 상태를 저장할 수 없게 된다.
- `PackedTangentCurve.cpp` 511행: 압축 커브의 최대 byte다.

`perInstanceSmData_`에 `Packed`와 `MaxElements = 16777216`을, `perInstanceSmCustomData_`에 `MaxElements = 16777216`을 단다. UE는 상한이 없다.

바뀐 뒤 필드 하나(컴포넌트 하나)에 담을 수 있는 인스턴스 수다. custom data는 뺐다.

| 저장하는 곳 | 필드 값 한도 | 지금 | 바뀐 뒤 |
|---|---|---|---|
| 레벨 | 256 MiB | 65,536 | 3,355,438 |
| 일반 에셋·세이브게임(기본 그래프 한도) | 64 MiB | 65,536 | 838,855 |
| prefab 본문 | 16 MiB | 23,967 | 209,710 |
| prefab override 값(묶지 않는다) | 1 MiB | 1,497 | 1,497 |

레벨 전체는 본문 1 GiB로 약 1,340만, 원소 누계 1 << 26으로 약 6,700만이므로 약 1,340만이 끝이다. custom data는 레벨에서 `Array<float>` 하나에 float 16,777,216개까지다(인스턴스마다 4개면 약 419만 인스턴스). 일반 에셋·세이브게임·prefab은 그래프의 원소 누계 한도로 4,194,304개까지다.

값 byte는 파일에 실제로 있어야 하고 본문 상한 1 GiB는 그대로라, 레벨 필드 값 한도를 올려도 작은 손상 파일이 큰 할당을 일으키지 않는다(부풀림은 4.4절이 막는다).

`Packed`를 떼면 큰 배열은 다시 저장할 때 원소마다 Record가 되어 필드 값 한도에 걸릴 수 있다. 이때의 `CapacityExceeded` 진단은 지금처럼 필드 경로와 원소 수를 알린다.

## 6. 다른 기능에 미치는 영향

### 6.1 편집과 undo

- 원소 하나 고치기: 경로 쓰기는 메모리의 배열을 바꾼다. 저장 형식과 무관하다.
- 편집 기록: 값 기록은 값을 복사하거나 바꿔 든다. 구조 기록(Actor 삭제·생성의 undo, 복제)은 레벨과 같은 한도의 그래프를 쓰므로 함께 작아진다. 버튼 기록과 시뮬레이션 변경은 레코드를 견주지만 2.1절에 따라 묶지 않으므로 그대로다.
- 원소 하나만 저장하는 차이 저장은 하지 않는다. 배열은 지금처럼 통째로 기준과 비교한다.

### 6.2 prefab

배열 override는 통째 단위다(Prefab D4). override 값은 묶지 않으므로 저장 byte와 1 MiB 한도가 그대로다.

prefab 본문은 그래프라 묶인다. 원형 노드의 레코드는 본문 byte를 그대로 가리키므로, 원형(묶음)과 인스턴스(태그형)를 견주는 자리가 생긴다. byte 비교와 그 앞의 tag 비교를 `SameWireValue`로 바꾼다.

| 파일 | 자리 |
|---|---|
| `PrefabOverrideCollect.cpp` | `CompareUnit`, `CompareKeys`의 Map 값 |
| `PrefabInPlaceUpdate.cpp` | `CompareUnit`, `CompareKeys`의 Map 값 |

하나라도 빠지면 바꾸지 않은 배열이 override로 굳어 이후 원형의 변경을 받지 못한다. `PrefabOverrideMigrate.cpp` 532·610행은 양쪽이 모두 override 값이라 섞이지 않고, `PrefabRevertPlanner.cpp`와 `PrefabInheritedText.cpp`는 struct 배열의 byte를 보지 않는다.

원형에서 바뀐 struct 배열을 받는 인스턴스는 저장 형식과 상관없이 다시 spawn한다. 되돌리기 재생이 struct 원소 배열을 받지 않기 때문이다(Prefab 16장 C3). 묶음이 바꾸는 동작이 아니다.

`contentRevision`은 본문 byte의 해시다. 복제와 문구 재발급은 본문을 다시 인코딩해 저장된 해시와 다르면 낡은 것으로 보고 멈춘다(`PrefabAssetHooks.cpp` 1316행, `PrefabTextReissue.cpp` 372행). 옛 본문을 새 형식으로 다시 인코딩하면 늘 다르다. 저장된 본문의 그래프 버전이 3이면 `packStructArrays`를 끄고 인코딩해 견준다. 복제가 만드는 새 본문과 새 해시는 묶는다. 문구 재발급은 제자리 고침이라 새 본문과 새 해시도 원본의 형식을 따른다(레벨의 재발급도 같다). 형식을 바꾸면 고른 문구 id가 본문에 없을 때도 byte가 달라져 파일을 다시 쓴다. 묶을 배열이 없는 본문도 버전 3이지만, 묶지 않아도 같은 byte라 판정이 틀리지 않는다. `ComputePrefabNormalizedRevision`·`EncodePrefabBody`·`EncodeWorldBody`가 옵션 `packStructArrays`를 받고, 본문의 버전은 `PrefabBodyPacksArrays`(`ReadGraphFormatVersion`)가 읽는다.

본문이 버전 4인데 저장한 뒤 어느 필드의 `Packed`를 달거나 떼면 다시 인코딩한 byte가 달라져 낡은 것으로 본다. 클래스에 필드를 더했을 때와 같은 동작이고, 오류도 "다시 저장하라"로 같다. 판정을 위해 필드마다의 형식을 따로 기억하지 않는다.

### 6.3 저장 byte를 직접 걷는 함수

`ObjectRecord.cpp`의 걷기 함수에 새 wire를 모두 가르친다. 지금 모르는 wire를 다루는 방식이 셋으로 갈린다.

| 함수 | 모르는 wire를 만나면(지금) | 묶음에서 할 일 |
|---|---|---|
| `ScanWire*`, `RewriteWire*` | `opaque`로 센다. 부르는 쪽 대부분은 이를 실패나 "읽지 못함"으로 다룬다 | 찾을 값(참조 번호, Guid, Soft, 문구)이 없다. 머리를 검사하고 지나간다. `opaque`로 세지 않는다 |
| Guid 바꾸기 | 조용히 지나친다 | 같다. 대상에서 Guid를 뺐으므로 맞다 |
| 참조 바꾸기·찾기(스키마를 따라 걷는다) | `TypeMismatch` | 배열을 걷기 전에 묶음이면 머리만 검사하고 돌아간다. 원소를 `RecordList`로 읽으면 안 된다 |
| `ScanWireRecords` | `opaque` | 부르는 쪽이 "이 타입을 보는가"를 답하는 함수 `wants(user, type)`을 인자로 더한다. 답이 참인 struct의 Record만 넘기고(태그형도 같다), 없으면 모두 넘긴다. 구성에 참인 타입이 있을 때만 원소를 하나씩 펼쳐 넘긴다. 유일한 호출자 `LevelRecordTags.cpp`는 hook 표로 답한다 |
| `RewriteWireRecords` | `opaque` | prefab override 값에만 쓰이고 그 값은 묶지 않는다. 그래도 만나면 `opaque`이고, `opaque`를 보지 않던 `PrefabPlatformValues.cpp`를 실패로 고쳤다. struct가 들 수 없는 `Bytes`는 `ScanWireRecords`처럼 세지 않는다 |

머리 검사가 실패하면 지금의 다른 wire처럼 `CorruptData`다.

### 6.4 네트워크 복제와 세이브게임

- 복제는 자기 모양 표로 값을 쓴다. 이 codec을 쓰지 않으므로 바뀌는 것이 없다. 두 인스턴스 필드는 복제 대상도 아니다. 접속할 때 견주는 스키마 요약은 기본값 지문을 쓰는데 지문은 바뀌지 않는다.
- 세이브게임은 그래프로 저장한다. 옛 세이브를 읽고, 새 세이브는 묶음이 든 그래프만 버전 4다. 월드 저장의 필드 조각은 묶지 않는다.

## 7. 시험

모두 결정적인 단언이다. 양성·음성을 함께 둔다.

- 형식: 손으로 만든 golden byte(인스턴스 하나, 중첩, bool·정수·enum·bit 멤버). 잎마다 쓰기와 구간 복사의 byte가 같음. 메모리 값이 무엇이든 저장한 bool은 0이나 1.
- 지정자(MetaCompiler와 런타임 등록 둘 다): Guid·문자열·참조·컨테이너 멤버, 네 플래그의 멤버, 빈 struct, 노드 4,097개, 중첩 안쪽의 위반, `Array`가 아닌 필드, 함수 칸은 오류. 다른 모듈의 struct를 원소로 쓰는 경우.
- 쓰는 조건: 지정하지 않은 같은 모양의 배열과 원소 0개, 포함 필터가 멤버를 뺀 저장은 바꾸기 전과 같은 byte의 `RecordList`. Atomic 면제로 멤버가 모두 남으면 묶음. 에디터와 쿠킹의 구성이 같음.
- 쓰는 곳: `EncodeObjectRecord`·`SaveStructRecord`·기본값 레코드의 byte가 바꾸기 전과 같음. 모든 등록 타입의 기본값 지문이 바꾸기 전 고정값과 같음.
- 왕복과 옛 파일: 고정해 둔 버전 3 그래프 읽기, 다시 저장하면 버전 4, 묶음이 없으면 버전 3과 같은 byte, 버전 5는 `Unsupported`.
- 차이 저장: 비어 있지 않은 기본값과 같으면 생략(필드 바로 아래, Map·Optional·Atomic struct 안의 배열), 원소 하나·원소 수가 다르면 저장.
- 스키마 변화: 멤버 추가(기본값이 0이 아닌 멤버)·삭제·순서 바꿈·형 바꿈(정책 둘), `Packed`를 떼고 문자열 멤버를 더함, 정적 배열로 바꾸면 형이 바뀐 필드로 다룸(정책 둘), 스크립트 배열이 묶음을 만나면 `TypeMismatch`(정책 둘), 버전 높음(정책 둘).
- 플래그: `Packed`를 떼고 멤버에 `Transient`·`EditorOnly`·`DuplicateTransient`를 단 뒤 옛 묶음 읽기. 복제에서는 `DuplicateTransient` 멤버만 기본값.
- 쿠킹 키: 필드에 `Packed`를 달면 타입 표 지문이 바뀌고, 지정한 필드가 없으면 바꾸기 전과 같음.
- 이관: 바깥만·안쪽만·둘 다 낮음, 이관 없음, 건너뛴 열 아래의 낮은 버전, 결과가 대상이 아닌 형식, 일부 원소에만 필드를 쓰는 이관, 다른 struct 안에 든 배열, 레벨 한도의 가장 큰 배열이 이관·작업량 한도 안에 듦. 그래프·`StructRecord`·`PartialRecord` 세 문맥에서 같은 결과.
- 손상: 4.4절의 항목마다 하나, 모든 자리에서 자르기, 원소 수만 크게 바꾼 머리와 1 byte 열·큰 struct가 할당 없이 실패.
- 할당 실패: 저장·검증·적용·이관의 모든 할당 자리에서 실패해도 값과 그래프가 그대로.
- 걷기 함수마다 묶음이 섞인 레코드에서 `opaque`가 0. `SameWireValue`의 11·20 섞임(같음·값 하나 다름·원소 수 다름)과 컨테이너 안쪽에서 섞임. `WriteItemRecord` 결과가 태그형 저장의 항목과 같은 byte.
- prefab: 버전 3 본문의 원형과 인스턴스를 견주어 override가 생기지 않음(배열, Map 안의 배열). 버전 3 본문의 복제와 문구 재발급이 낡음으로 판정되지 않음. 원형 갱신이 인스턴스에 전파됨.
- 한도: 필드 누계가 노드 수만큼만 늘어남, `MaxElements`·`MaxArrayElements`·값 byte의 경계. 1 MiB를 넘는 월드 상태 저장. 지금 `MaxArrayElements`까지 채우는 시험(`GraphLimitTests`, `ArrayGraphTests`, `BytesGraphTests`, `PropertyBagContainerTests`)은 필요한 수를 명시한 상수로 바꾼다.
- 레벨: 인스턴스 1,300,000개를 컴포넌트 여럿에 나눈 레벨과 컴포넌트 하나에 넣은 레벨의 저장 검증·저장·열기. 레벨 한도로 `MaxArrayElements`까지 찬 배열의 이관은, 엔진 struct의 버전을 시험에서 올릴 수 없으므로 원소 수와 한도를 똑같이 1/1024로 줄여 Core에서 본다. 청구가 원소 수에 비례해 줄인 비율과 무관하다.

## 8. 측정

`Programs/LevelBench`에 인스턴스 장면을 더한다(`--instances N[xC]`: 인스턴스 합 N, 컴포넌트 C개). 저장 옵션 `packStructArrays`를 꺼서 **같은 실행 파일로 앞뒤를** 잰다.

| 장면 | 인스턴스 | 앞 형식 |
|---|---|---|
| 컴포넌트 하나 | 1,000 / 60,000 / 1,000,000 / 3,000,000 | 앞의 둘만 가능 |
| 컴포넌트 100개 | 합 1,000,000 | 가능 |

재는 값은 인코딩, 저장 검증, 해석(Validate), 편입(Commit) 시간, 최대 할당, 푼 byte, Zstd byte, 압축·해제 시간이다. 구간마다 다섯 번 재어 최솟값을 쓴다.

받아들이는 기준은 다음과 같다. 푼 byte는 원소당 81 byte 이하(1,000개 이상). 인코딩과 Validate는 앞 형식의 1/5 이하. 1,000개 장면이 어느 구간에서도 느려지지 않음. 기준에 못 미치면 구간을 나눠 원인을 찾는다.

## 9. 결정

| 번호 | 결정 |
|---|---|
| PA-D1 | struct 배열의 기본은 태그형 그대로다. 지정한 숫자 struct 배열만 묶는다. RF 결정 10·16을 그 범위에서 고친다(사용자 결정 2026-12-31 "언리얼 방식을 따라") |
| PA-D2 | 필드의 소유 타입이 `Packed`로 지정한다. 조건에 맞지 않으면 컴파일 오류다. 개정 3까지의 자동 판정은 UE와 달라 버렸다 |
| PA-D3 | 행 우선(3.2절) |
| PA-D4 | 잎의 폭은 단일 값의 wire와 같다. `int32`가 8 byte가 되지만 폭 확장 호환을 지킨다 |
| PA-D5 | 원소 0개는 `RecordList` |
| PA-D6 | 그래프 버전 4는 묶음이 든 그래프만. reader는 3과 4 |
| PA-D7 | `CookerVersion`을 올려 전체를 한 번 다시 쿠킹한다. 이후의 지정 변경은 타입 표 지문이 키에 반영한다 |
| PA-D8 | Guid는 대상이 아니다 |
| PA-D9 | 레벨 필드 값 한도를 256 MiB로 올린다 |
| PA-D10 | 형식 버전이 있는 그래프에서만 쓴다. 그래프 밖 조각과 기본값 레코드는 태그형 그대로 두고, 읽기는 어디서나 둘 다 받는다 |
| PA-D11 | `MaxArrayElements`는 종류를 가리지 않고 1 << 24로 올린다 |
| PA-D12 | 이관 결과는 배열 하나의 필드 값으로 다시 모은다 |

## 10. 단계

| 단계 | 내용 |
|---|---|
| PA1 | Serialization: wire 20, `PackedRecordsReader`·`Writer`, `WriteItemRecord`, 손상 시험 |
| PA2 | 읽기: `FieldAcceptsWire`, 네 문맥의 `OpenPackedRecords`, 이관용 문맥 함수, 배열 decode, 이관, 걷기 함수, `SameWireValue`와 prefab의 비교 자리, 그래프 버전 3·4, 지문 상수 분리 |
| PA3 | 한도: `MaxArrayElements`, 레벨·저장 검증 상수, 인스턴스 필드의 `MaxElements` |
| PA4 | 쓰기: `Packed` 지정자(MetaCompiler, descriptor, 런타임 등록), `PacksStructArrays`, 배열 인코딩, 인스턴스 필드 지정, `contentRevision` 견주기, `CookerVersion`과 타입 표 지문, TestContent 재쿠킹, 레벨 시험 |
| PA5 | LevelBench 장면과 측정, 문서의 수치 갱신 |

읽기를 먼저 넣고 쓰기를 마지막에 켠다. PA1–PA4는 한 묶음으로 올린다. MetaSchema와 ObjectRuntime의 공용 헤더가 바뀌어 거의 모든 모듈이 다시 컴파일된다.

구현이 끝나면 RF 5.4·5.5절과 결정 10·16, LevelPackage 2.6절, 엔진 런타임 43.2절을 고친다.

## 11. 열린 문제

- prefab 인스턴스에서 인스턴스 목록을 override하면 1 MiB 한도로 1,497개까지다. 지금과 같다. 늘리려면 override 데이터에 형식 버전을 두거나 한도를 올려야 한다.
- 배열 상한을 넓히면 경로로 배열을 늘리는 도구와 스크립트 API도 그만큼 받는다. 편집 화면이 원소 수백만 개를 펼치는 문제는 여기서 다루지 않는다.
- 인스턴스 변환을 float로 줄이지 않는다. UE도 double 행렬로 저장한다.

## 12. 변경 이력

- 개정 7(2026-12-31): PA4 리뷰를 반영했다. `NetArray`·`NetList`도 묶는다(2.2절). 문구 재발급은 원본의 형식을 지키고, 저장 뒤 지정을 바꾸면 낡은 본문으로 본다(6.2절). 레벨의 이관 한도 시험을 줄인 한도로 바꾸고(7절) LevelBench 인자를 적었다(8절).
- 개정 6(2026-12-31): PA4를 구현하며 달라진 점을 적었다. 원소 순서로 쓰고 구간을 원소 경계 너머로 잇는다(4.1절). 타입 표 지문은 목록 뒤에 덧붙인다(3.4절). 본문의 버전을 읽는 함수 이름을 적었다(6.2절). 지정자 오류 코드는 RMC2215, descriptor는 29판이다(2.2절).
- 개정 5(2026-12-31): PA2를 구현하며 달라진 점을 적었다. 이관용 문맥 함수의 이름과 나누는 방식(4.3절), 관찰 struct와 present 알림의 규칙(4.2절), `wants`가 태그형에도 적용됨, `RewriteWireRecords`가 `Bytes`를 `opaque`로 세지 않음(6.3절).
- 개정 4(2026-12-31): 사용자 결정 "언리얼 방식을 따라"를 반영했다. 숫자 struct 배열을 모두 자동으로 묶던 것을 소유 타입이 `Packed`로 지정한 필드만 묶게 바꿨다(PA-D1·D2). 그 결과 저장·관찰 hook의 `WantsStruct`, 스크립트 타입의 중첩 값 주소 함수, 스크립트·정적 배열의 묶음 읽기, 구성마다 달라지는 대상 판정이 필요 없어져 뺐다. 바뀐 부분을 다시 확인해 쿠킹 키, 플래그 비트, 스크립트 배열의 읽기, 걷기 함수의 인자, UE 식생 설명을 바로잡았다.
- 개정 3(2026-12-31): 개정 2의 바뀐 부분을 다시 확인한 결과를 반영했다.
  - 모은 이관 값을 Record로 감싸 연다. 구성이 원소마다 다르면 `RecordList`로 모은다. 문맥 함수 셋을 정했다.
  - 런타임 struct의 중첩 값은 위치 숫자가 아니라 주소 함수로 찾는다.
  - 차이 저장의 비교를 컨테이너 안쪽 배열까지 넓혔다.
  - `MaxArrayElements`를 올릴 때 1 MiB로 남겨야 하는 두 곳과 고칠 시험을 적었다.
  - prefab에서 견주는 자리를 실제로 섞이는 곳만 남겼다.
- 개정 2(2026-12-31): 교차 검증(독립 설계, 반례, 사실 확인)을 반영했다.
  - 쓰는 곳을 그래프로 좁혔다(PA-D10). 개정 1은 모든 필드 값을 묶어 노드 속성 읽기가 실패하고, prefab override와 기본값 지문이 바뀌었다.
  - 이관 결과를 다시 모은다(PA-D12). 개정 1은 struct 버전을 올리면 약 9.7만 개를 넘는 배열을 열 수 없었다.
  - 임시 Record로 도는 느린 길을 없애고 잎마다 멤버 함수를 부른다. 개정 1의 길은 입력 밖 byte라 reader가 거부했다.
  - `skippedFlags`, 플랫폼별 값의 쿠킹, 정적 배열, 메모리 부풀림, bool 정규화 규칙을 더했다.
  - UE 설명, wire를 확인하는 곳의 목록, prefab·저장 검증 한도를 바로잡았다.
- 개정 1(2026-12-31): 첫 초안.
