# 6. 복제 — 구현 규칙

[표지](README.ko.md) · [6. 복제](06-Replication.ko.md)

6장의 설계를 구현하며 정한 규칙이다. 절 번호는 6장에서 이어진다.

## 6.16 NW5 구현 규칙

NW5는 네 단계로 나눈다. 단계마다 시험과 진단을 함께 끝낸다.

| 단계 | 내용 | 진단 |
| --- | --- | --- |
| NW5a | 모듈 `NetReplication`. 필드 직렬화기(6.3절 표), 양자화 상태, `NetSchema`와 해시. schema는 시험이 손으로 만든 서술에서 만든다 | `net.quantize.clamped` 계수와 경고 |
| NW5b | 메타 컴파일러 지정자(6.2절 표)와 `FieldSchema::net`, 등록된 타입에서 `NetSchema` 만들기, 타입 지정자 | `net.schema [타입]` |
| NW5c | 변경 표시(6.4절)와 `NetStateStore`(6.5절), 양자화 패스(한 스레드 — 병렬은 NW9) | `net.repl.*`의 dirty·양자화 계수 |
| NW5d | 놓친 표시 찾기(d1), 표준 타입 가운데 저장소만으로 되는 `NetArray`·`NetList`·`NetMap`·`NetSet`의 컨테이너와 메타 컴파일러(d2), 키 단위 상태와 delta(d3) | `net.repl.missed_dirty` |

`NetTimer`·`NetStopwatch`는 tick 시계가 생기는 NW11, `NetTransform`은 객체 등록부가 생기는 NW6에서 한다. RPC 표는 NW7에서 schema에 더한다.

**의존 방향.** 복제 지정자는 데이터로만 싣는다: `FieldSchema::net`(`const FieldNetMeta*`, 복제 필드가 아니면 null, 등록이 깊게 복사)이 조건·그룹·범위·정밀도·양자화 방식·상한·`Predicted`를 담는다. `NetReplication`이 등록된 타입(`TypeLease`)을 읽어 `NetSchema`를 만든다. 그래서 복제 필드가 있는 모듈(World·Gameplay·게임)은 `NetReplication`에 의존하지 않고, Sparks 타입도 같은 `FieldSchema`를 거쳐 같은 길을 쓴다(NWD15).

- 값은 `RuntimeFieldOps::storage`가 준 멤버 주소에서 읽는다. `Replicated` 필드는 종류와 무관하게 `storage`가 필수다(없으면 등록 InvalidArgument — `Notify`의 참조·컨테이너 필드와 같은 규칙). 생성 코드가 채운다. 필드마다 직렬화 함수를 생성하지 않는다.
- `OnReplicated` 함수는 `RuntimeFieldOps::onReplicated` thunk로 싣는다(`Apply`와 같은 방식 — 오버로드·기반 함수·모양 검사 동일). 이전 값을 받는 모양이면 thunk가 상자의 이전 값을 넘긴다. 부르는 것은 NW6(7.11절)이다.

**`NetSchema`.** 타입 등록 revision마다 하나를 처음 필요할 때 만든다. 필드 번호는 기반의 필드가 앞, 자기 필드가 선언 순서로 뒤다(`Notify` 번호와 같은 배치 — CN-D2). 만들 수 없는 필드(지원하지 않는 종류, 상한 초과)는 등록 때가 아니라 schema를 만들 때 필드 이름과 함께 실패한다. 메타 컴파일러가 아는 것은 컴파일 때 먼저 막는다.

- 양자화 상태는 필드마다 고정 크기·정렬된 칸이다. 가변 길이 값(`String`·`Text`·컨테이너)의 칸은 블록 handle이다. 객체 하나의 상태는 64 KiB까지다.
- 입력은 **값 모양** `NetValueShape`(종류, 대상 타입, 지정자, 멤버·원소의 모양, 멤버 주소 함수, 컨테이너 연산)의 나무다. NW5b가 등록된 타입에서 이 나무를 만들고, 시험은 손으로 만든다. 그래서 schema 만들기와 직렬화기는 등록부를 모른다.
- 컨테이너는 형식을 모르고 다룬다: `RuntimeContainerOps`(ObjectRuntime, `<Object/ContainerValueOps.h>`)가 원소 수, 순회, 새 내용으로 통째 바꾸기를 준다. 원소를 모두 만든 뒤에 바꾸므로 실패하면 이전 내용이 남는다.
- 값의 최대 bit 수는 객체 참조와 이름을 56 bit(`NetMaxReferenceBits`)로, 에셋과 클래스를 154 bit(`NetMaxIdReferenceBits` — 번호와 128 bit ID를 함께 싣는 정의의 크기)로 센다. codec은 번호로 실을 때 56 bit 안에 들어야 한다. 이름의 정의는 글자를 함께 실으므로 이 수를 넘을 수 있고, 그래서 패킷 조립은 최대 bit 수를 절대 상한으로 쓰지 않는다. 16,384 bit 상한은 원소가 하나뿐인 `Optional`에는 걸지 않는다.
- 읽기가 실패하면 할당 실패여도 reader는 실패 상태가 된다. 값 중간에 멈췄으므로 뒤 필드를 읽을 수 없다.
- 객체 참조·이름·에셋·클래스의 상태는 이 프로세스의 값(`Name`, ID. 객체 참조는 `NetObjectId`와 부분 번호 — 6.17절)이고, wire로 바꾸는 것은 `NetReferenceCodec`이 한다. 토큰 표와 객체 번호는 NW6에서 생기므로 그 구현도 NW6이다. NW5는 인터페이스와 시험용 구현만 둔다.
- `Text`는 6.3절의 wire byte로 상태에 두고 byte로 비교한다. 같은 이력은 같은 byte다.
- 해시의 정규 표현은 little-endian byte 열이다: 형식 번호, 타입 ID, 필드마다 (필드 ID, 직렬화기 번호, 종류·대상 타입 ID, 범위·정밀도의 비트, 방식, bit 수, 상한, 조건, 그룹 이름, `Predicted`, `NetSplit`). struct는 멤버를 같은 방식으로 잇는다.

**등록된 타입에서 schema 만들기**(NW5b).

- `FieldSchema::net`은 클래스 필드에서는 `Replicated`일 때만, struct 멤버에서는 `Net…` 지정자가 하나라도 있을 때만 null이 아니다. 별도의 필드 flag는 두지 않는다. 등록은 이 블록을 깊게 복사하고 상속 필드가 기반의 블록과 다르면 TypeMismatch다.
- 필드 번호의 "선언 순서"는 `FieldNetMeta::order`(선언한 클래스 안에서 `Replicated` 필드의 순서)가 준다. 필드 표는 안정 ID 순이라 순서를 따로 싣는다. 기반이 앞이라는 것은 기반 사슬의 어느 schema에 처음 나오는지로 정한다. 통지 순서(7.11절)가 소스의 선언 순서로 읽히게 하려는 것이다.
- 번호는 등록이 계산해 둔다: `TypeLease::NetFieldCount()`·`NetFieldIndex(id)`·`NetFieldAt(번호)`(`Notify` 번호와 같은 방식). 변경 표시(NW5c)와 schema가 같은 번호를 쓴다.
- struct 멤버는 struct schema의 표 순서(안정 ID 순)로 펼친다. 멤버 순서는 통지에 보이지 않는다.
- 컨테이너 연산은 `RuntimeFieldOps::container`·`RuntimeStructFieldOps::container`로 싣는다. 생성 코드가 `Replicated` 필드와 모든 struct 컨테이너 멤버에 채운다. Registry 컨테이너(`ObjectRefArray`·`ObjectRefMap`·`StructRefArray`)와 강한 참조는 Registry를 거쳐 써야 하므로 연산이 따로 있다(6.17절).
- 수학 타입은 `CoreTypeBindings`의 안정 타입 ID로 알아본다. native 형식 키는 모듈을 DLL로 나누는 빌드에서 모듈마다 다르므로 쓰지 않는다. struct의 `EditorOnly` 멤버는 에디터 데이터가 없는 빌드와 배치가 같도록 싣지 않는다.
- 리플렉션 `MaxElements`가 기본 상한보다 작으면 그것이 상한이다. `NetMaxCount`가 `MaxElements`보다 크면 오류다.
- 문자열(`String`·`Text`)을 담은 컨테이너는 원소마다 기본 1,024 byte로 세므로 `NetMaxElementBytes`가 없으면 원소 둘에서 16,384 bit 상한을 넘는다. 그래서 문자열 컨테이너는 사실상 `NetMaxCount`와 `NetMaxElementBytes`를 함께 적는다. schema 만들기의 오류 문구가 이 지정자를 알려 준다. 키와 값이 모두 문자열인 `Map`은 둘에 같은 상한을 쓴다. struct 원소 안의 문자열은 그 struct 멤버의 `NetMaxCount`를 따른다.
- 자기 자신을 담는 struct(`Array<Self>`)와 bit 멤버가 있는 struct는 Unsupported다.
- `NetTypeSchema`가 `TypeLease`, `NetSchema`, 필드마다의 `storage`·`onReplicated` 함수를 함께 갖는다. `NetSchemaCache`는 타입 등록 revision마다 하나를 만들어 둔다. 옛 revision의 것은 쓰는 쪽이 놓을 때까지 산다. 캐시는 만들지 못한 타입도 lease와 함께 기억한다. 등록이 풀렸다 다시 되면 revision 번호가 다시 1이라, lease 없이는 옛 오류를 새 타입의 것으로 착각하기 때문이다. 그래서 모듈을 내리기 전에는 `Clear`를 부른다. `Trim`은 새 revision으로 바뀐 타입의 것만 놓는다.

**지정자 규칙**(메타 컴파일러 오류). 메타 컴파일러는 헤더 하나만 보고 정할 수 있는 것을 막고, 다른 타입의 내용까지 봐야 하는 것(struct 멤버의 종류, 크기 상한)은 schema 만들기가 막는다.

| 번호 | 내용 |
| --- | --- |
| RMC3500 | 지정자의 값이 틀림: 모르는 `NetCondition`·`NetQuantize`, `NetRange`의 문법·빈 범위, 0 이하의 `NetPrecision`, 범위 밖 `NetBits`·`NetMaxCount`·`NetMaxElementBytes`, 식별자가 아닌 `NetGroup`·`OnReplicated` |
| RMC3501 | 자리가 틀림: `Replicated` 없는 `Net…` 지정자, struct 멤버의 `Replicated` 등 필드 단위 지정자, `EditorOnly`·이벤트·bitfield·`Subobject` 필드 |
| RMC3502 | 지원하지 않는 종류이거나 타입에 맞지 않는 지정자, 타입 폭을 벗어난 `NetRange`, 칸 수 2^32 초과, `MaxElements`보다 큰 `NetMaxCount`, 문자열을 담지 않은 필드의 `NetMaxElementBytes` |
| RMC3503 | 함께 쓸 수 없는 지정자(`Predicted`와 `SkipOwner` 등, `NetSplit`과 값 지정자), `Vec3`·`Transform` 같은 수학 타입의 `NetSplit`(값 하나로 줄이므로 멤버로 나누지 않는다) |
| RMC3504 | `OnReplicated` 함수의 모양. 이전 값을 값으로 받는 모양은 복사할 수 있는 타입에만 쓴다(`String`·컨테이너는 `const T&`). `const NetElementChanges<C>&`는 원소 단위 컨테이너 필드에만 쓴다(6.20절) |
| RMC3505 | 클래스의 복제 필드 수(기반 포함)가 256을 넘음, 그룹이 8개를 넘음 |
| RMC3506 | `NetArray`·`NetList`·`NetMap`·`NetSet`의 자리: `Replicated` 클래스 필드에만 쓴다. struct 멤버와 `Replicated`가 없는 필드는 거부한다(중첩과 강한 참조 원소는 보통 컨테이너의 오류 그대로다 — RMC2304·2305) |
| RMC3507 | 이전 값을 받는 `OnReplicated`(이전 값, `NetElementChanges`)를 복사할 수 없는 값에 씀: 강한 참조를 담은 필드와 컨테이너. 이전 대상이 이미 회수됐을 수 있다 |
| RMC3508 | 입력 struct(`ROCKS_STRUCT(NetInput)`, 9.19절)에 둘 수 없는 것: 문자열·컨테이너·이름·에셋·강한 참조, 다른 입력 struct, 값이 하나도 없음. 담은 struct 안까지 본다 |

- 나머지 지정자는 `Replicated`와 함께만 쓴다. `Replicated`는 클래스 필드에만 쓴다. struct 멤버에는 `NetRange`·`NetPrecision`·`NetQuantize`·`NetBits`·`NetMaxCount`·`NetMaxElementBytes`만 쓸 수 있고, 그 struct를 복제할 때 적용된다.
- `EditorOnly`·이벤트·bitfield·`Digest256`·`InstancedStruct`·`PropertyBag` 필드에는 쓸 수 없다. `Transient`와는 함께 쓸 수 있다(저장하지 않지만 복제하는 값).
- `NetRange`는 정수·실수 필드와 그 원소에, `NetPrecision`은 실수·벡터에 쓴다. 정수의 `NetRange`는 타입 폭 안이어야 하고, 실수의 `NetRange`는 `NetPrecision`과 함께 쓴다. 실수의 칸 수가 2^32를 넘으면 오류다.
- `NetCondition`은 하나만 쓴다. `NetGroup`과는 함께 쓸 수 있다(둘 다 맞아야 보낸다). `Predicted`는 조종 연결이 받아야 하므로 `SkipOwner`·`InitialOnly`·`NetGroup`과 함께 쓸 수 없다.

**변경 표시.** hot 레코드의 남은 bit 하나를 `netWatched`로 쓴다. 이 bit는 복제 등록부가 켜고 끈다.

- Registry는 `NetReplication`을 모른다. `NetDirtySink`(ObjectRuntime, `<Object/NetDirtySink.h>`) 하나를 `ObjectRegistry::SetNetDirtySink`로 걸고, 객체마다 `WatchNetDirty`·`UnwatchNetDirty`로 bit를 켜고 끈다. 거는 규칙은 회수 관찰자와 같다(켠 객체가 남아 있으면 바꾸기·떼기는 Busy). bit가 꺼진 객체의 비용은 bit 검사 하나다.
- sink가 받는 것은 셋이다: 필드 변경(handle, 복제 번호), 회수(handle — 회수 직전, bit를 끈 뒤), 타입 revision 교체(handle — 복제 번호가 달라졌을 수 있다).
- 표시를 세우는 자리: 생성 setter(대입이 일어났을 때만), `SetAndNotify`·`NotifyChanged`, 리플렉션·경로 쓰기, Registry 참조·컨테이너 API, `ROCKS_NET_DIRTY(field)`(`Object::MarkNetDirty<&C::field>()`). 쓰기 지점은 `Notify` 통지와 같고 통지 구독자 유무와 무관하게 돈다. 통지가 Busy로 실패해도(처리 표시 안) 값은 이미 바뀌었으므로 표시는 세운다.
- 필드 번호는 `TypeLease::NetFieldIndex(id)`가 준다. setter는 상수 ID를 넘기고 번호 조회는 bit가 켜진 객체에서만 한다.
- 켜진 객체의 필드를 소유 스레드가 아닌 곳에서 쓰면 Fatal이다. 목록이 깨지는 것보다 낫다. worker에서 고치는 시스템은 `NetDirtyBatch`(NW9)를 쓴다.
- 등록된 뒤 복제를 멈추거나 객체가 회수되면 bit를 먼저 끈다.

**상태 저장소와 양자화 패스**(NW5c). 두 부분으로 나눈다.

- `NetStateStore`는 값만 안다: schema마다 pool, pool마다 객체 64개짜리 chunk. 칸은 `NetStateRef`(pool 번호, 칸 번호)로 가리킨다. chunk는 쓰는 칸 bit, dirty 객체 bit, 상태, 필드 변경 순번, 객체별 필드 dirty mask·상태 변경 순번·생성 순번을 갖는다. 클라이언트는 이 부분만 쓴다.
- `NetStateCapture`는 권한 쪽이다: `NetDirtySink`를 구현해 표시를 저장소의 dirty로 옮기고, `Capture(순번)`이 dirty 객체의 필드를 양자화한다. 객체를 등록하면 모든 필드가 dirty이고, 첫 패스에서는 값이 schema의 처음 상태와 같아도 바뀐 것으로 친다(받는 쪽 객체의 기본값은 그 상태와 다를 수 있다). 레벨에 배치된 객체는 저장된 값과 견줘 같으면 순번 0으로 둔다(6.55절).
- dirty를 mask로 두는 단위는 schema 필드다. `NetSplit` 필드 하나를 표시하면 그 멤버 전부가 dirty다.
- 패스의 순번은 부를 때마다 커야 한다. 0은 쓰지 않는다. 결과는 바뀐 객체 목록(chunk 순서)과 계수다.
- 한 필드의 양자화가 실패하면 이전 상태가 남는다. 할당 실패면 dirty를 남겨 다음 패스에 다시 하고(새 객체는 모든 필드를 담은 패스에서 생긴 것으로 친다), 그 밖(상한 초과 등)은 값이 다시 바뀔 때까지 두고 센다(`net.quantize.rejected`).
- 파괴 요청됐지만 아직 해제하지 않은 객체는 양자화하지 않는다(마지막 상태가 남는다).
- 빈 pool은 `ReleaseEmptyPools`가 놓는다. pool이 schema를, schema가 타입 lease를 쥐므로 모듈을 내리기 전에 부른다.
- 타입 revision이 바뀐 객체는 새 schema의 칸으로 옮기고 새로 생긴 객체처럼 다룬다(모든 필드가 다음 패스에서 바뀐 것이 된다). 새 schema를 만들 수 없으면 등록을 풀고 오류를 남긴다. 객체 안 필드의 복제 지정자가 다른 판으로 바꾸는 것은 Registry가 `TypeMismatch`로 거절하므로, 복제 번호가 달라지는 것은 객체 밖 필드(Sparks)를 복제하는 NW15부터다.
- 계수: `net.repl.objects`(gauge), `net.repl.dirty_objects`, `net.repl.quantized`(양자화한 필드), `net.repl.quantized_shared`(그 가운데 worker가 할 수 있던 것 — 7.37절), `net.repl.unchanged_after_quantize`.

**놓친 표시 찾기**(NW5d1). 양자화한 결과를 비교하므로 정밀도보다 작은 차이는 알리지 않는다.

- `NetStateCapture::VerifyDirty(portion, context)`가 등록 객체의 1/portion을 살피고 다음 호출은 그 뒤를 잇는다. `Capture` 다음에 부른다. dirty로 남은 필드(할당 실패로 미룬 것), 첫 패스를 기다리는 객체, 파괴 요청된 객체, 지금 값을 양자화할 수 없는 필드는 건너뛴다.
- 비교는 `NetSchema::Matches`가 한다. 상태를 바꾸지 않고 잘림·거절 계수와 경고도 내지 않는다.
- CVar `net.debug.verify_dirty`는 이 함수를 tick마다 부르는 송신 단계와 함께 NW6에서 등록한다. 그전에는 시험이 직접 부른다.

**원소 단위 컨테이너**(NW5d2). `<Object/NetContainers.h>`(ObjectRuntime)에 둔다. 게임 모듈이 `NetReplication`에 의존하지 않게 하는 것이다(NWD15).

- 저장·편집·경로·Details는 보통 컨테이너와 같다. 각각 `Array<T>`·`OrderedMap<K, V>`·`OrderedSet<T>`에서 파생해 기존 codec을 그대로 쓰고, 리플렉션 종류도 `Array`·`Map`·`Set`이다. ID는 저장하지 않는다.
- 파생 타입은 기반의 쓰는 함수를 가리고, 고치는 연산이 스스로 변경을 표시한다. 원소를 제자리에서 고칠 때는 `TryModify(자리, 함수)`를 쓴다. 읽기는 `const` 원소만 준다.
- 통째 대입(이동)과 `RuntimeContainerOps::replace`도 표시한다. 그래서 서버가 받은 상태를 객체에 써도 다른 연결로 나간다. 대입은 내용만 옮기고 묶인 곳은 그대로다.
- 표시할 곳(Registry, handle, 필드 ID)은 `WatchNetDirty`가 `RuntimeContainerOps::bind`로 묶는다. 묶이지 않은 컨테이너(복제하지 않는 객체, 지역 변수)의 연산은 표시 없이 동작한다. 표시는 `MarkNetWritten`을 거치므로 `netWatched`와 스레드 검사가 같다.
- `NetArray`·`NetList`는 원소와 나란한 `uint32` ID 배열을 갖는다. codec·편집이 기반 `Array`를 통해 내용을 통째로 바꿔 개수가 어긋나면 다음에 쓰거나 읽을 때 ID를 맞춘다. 이 경로는 리플렉션 쓰기라 필드 표시는 이미 섰다. ID를 다 쓰면 전체에 새 번호를 준다. 이 일은 연산이 성공한 뒤에만 한다. 받은 ID가 0이거나 3·2^30보다 크면 객체에 쓰지 않고 InvalidArgument다(정상 서버의 ID는 2^31에 원소 수를 더한 것을 넘지 않는다).

**키 단위 상태**(NW5d3).

- 직렬화기 `KeyedMap`(`NetMap`과, ID를 키로 하는 `NetArray`·`NetList`)과 `KeyedSet`을 더한다. 칸은 원소 블록(보통 `Map`·`Set`과 같은 배치, 키 순 정렬)과 이력 블록 둘이다. 이력은 원소마다의 변경 순번, 지운 키의 묘비와 순번, 바닥 순번이다. 이력은 권한 쪽만 갖고 상태 비교·`checksum`에 들지 않는다.
- 양자화는 새 원소 블록을 만든 뒤 옛 것과 키 순으로 합친다. 새 키와 값이 달라진 키는 이번 패스의 순번을 받고, 사라진 키는 묘비가 된다. 다시 생긴 키의 묘비는 지운다. 필요한 할당을 모두 마친 뒤에 바꾸므로 실패하면 이전 상태와 이력이 남는다. 순번은 `NetValueContext::revision`으로 받는다.
- 묘비가 상한 max(16, 원소 수)를 넘으면 새 것부터 상한의 절반만 남기고 바닥 순번을 버린 것 가운데 가장 큰 순번으로 올린다. 같은 순번의 묘비는 함께 버린다. 그래서 한꺼번에 비운 컨테이너는 묘비 없이 빈 전체로 나간다. 바닥 순번 이하의 묘비는 합칠 때 버린다. 남기면 다음 정리가 바닥을 도로 내려, 필드 문을 열며 올린 바닥(6.17절)이 사라진다.
- `NetSchema::WriteSince(필드, 상태, since)`: 앞 bit가 전체와 delta를 가른다. `since`가 0이거나 바닥 순번보다 작으면 전체, 아니면 순번이 `since`보다 큰 원소와 묘비만 싣는다. 실을 원소와 묘비를 더한 수가 전체 원소 수보다 적을 때만 delta를 쓴다. 두 번 써 보지 않고 정하며, 필드의 최대 bit 수가 전체의 최대에 지운 키의 수 하나를 더한 것으로 묶인다. 보통 형식에는 `Write`와 같은 bit이다.
- delta는 원소를 통째로 싣고 여러 번 적용해도 결과가 같다. 모르는 키의 묘비는 무시한다. 그래서 FishNet식 연산 순번과, 공백을 봤을 때 전체를 다시 달라는 요청이 필요 없다. 잃은 레코드는 `sentRev`를 되돌리는 보통 규칙(6.5·7.9절)이 다시 보낸다.
- 받은 원소 수가 상한을 넘거나 키 순서가 틀리면 CorruptData다. 한 키가 바뀐 원소와 지운 키에 함께 있어도 같다. 이름·에셋·클래스 키도 같다. 이쪽에 없는 에셋이나 클래스라도 상태는 받은 ID를 그대로 가지므로 순서가 바뀌거나 겹치지 않는다.
- delta를 적용한 결과가 상한을 넘는 것은 위반이 아니다. 지웠다는 앞 레코드를 잃으면 받는 쪽에 옛 원소가 남아 있고, 손실이 확정되기 전에 나간 다음 delta가 새 원소를 더하기 때문이다. 넘는 만큼 새 키를 뒤에서부터 받지 않는다. `ackedRev`은 잃은 구간을 앞지르지 않으므로(7.10절) 확정된 지점부터 다시 보낸 레코드가 상태를 맞춘다.
- 쿠킹된 값(`Baseline`)과 받는 쪽은 순번 0으로 양자화해 이력이 없다. 이력이 없으면 모든 원소의 순번이 0이다.
- 필드 자체로만 쓴다. struct 멤버이거나 `NetSplit`으로 나뉜 멤버면 schema 생성도 Unsupported다(메타 컴파일러는 RMC3506).
- 원소 하나의 상한은 16,384 bit, 필드 전체의 상한은 2,097,152 bit(256 KiB)다. 패킷을 넘는 것은 3.7절의 길로 간다.
- 원소별 변경은 받은 값을 객체에 쓰는 NW6d1에서 `NetElementChanges`로 준다(6.20절).

**시험**: 형식마다 경계값·왕복·범위 밖 비트 거부·잘린 입력, 같은 값의 byte가 항상 같음, 정밀도별 최대 오차, schema 해시의 바뀌는 조건과 바뀌지 않는 조건 전부, 지정자 규칙마다 통과·거부, 쓰기 경로마다 표시(등록 전·후, 같은 값, 실패한 쓰기), 저장소의 칸 재사용과 순번, 할당 실패 때 이전 상태 유지, `VerifyDirty`가 직접 대입을 찾음, 원소 단위 컨테이너의 연산마다 표시, 임의의 연산 열과 임의의 `since`에서 delta를 적용한 상태가 전체를 받은 상태와 같음(묘비를 버린 뒤 포함), 7.10절의 확정·손실 규칙으로 레코드를 잃어도 위반 없이 같아짐.

**받은 Text 읽기**(Localization LZ7c, c7f8fced4, `<Localization/ReceivedText.h>`, Localization 04장 4.9절).

- 잎 코드 문구는 `ReadReceivedCodeText(key, receivedSource)`, 조합 이력은 `ReadReceivedTextHistory(bytes)`로 읽는다. 쓰기는 `WriteTextHistory`다. 모르는 키를 로그에도 알린 키 기록에도 남기지 않는다.
- 받은 byte를 리플렉션 codec(wire Text)의 복원에 넘기지 않는다. 그 복원은 저장된 데이터용이라 빠진 키를 기록한다. struct 멤버·배열의 Text도 NW5의 필드 직렬화기가 원소마다 위 함수로 읽는다(codec 복원이 꼭 필요하면 Localization에 "받은 값" 문맥 표시를 요청).
- 받은 문구를 `Text::Format`의 pattern으로 쓰지 않는다(인자 불일치가 Fatal).
- Invariant 잎은 크기와 UTF-8을 먼저 검사한 뒤 `Text::FromValue`에 넘긴다(어긴 글자는 Fatal).

## 6.17 NW6 구현 규칙

여섯 단계로 나눈다. 앞의 셋은 World를 모르고 `NetReplication`에서 끝난다. 뒤의 셋이 `NetGame`에서 엔진과 잇는다.

| 단계 | 내용 | 진단 |
| --- | --- | --- |
| NW6a | 등록부와 `NetObjectId`, 연결별 객체 레코드의 상태 기계(6.6절), `State` frame 쓰기·읽기, 확정·손실(7.10절), 소유와 조건 mask, 필터 `Always`·`OwnerOnly`. 처음부터 객체 하나가 부분(루트 + 기본 subobject) 여럿을 가진다 | `record_guards`, 타입별 레코드 수와 byte, `create_replaced`·`destroy_unknown` |
| NW6b | 그룹, 필드 문, 역할 변경, `StopReplication`, 멈춤 상태, 큰 레코드(3.7절), 실행 중 더하고 빼는 subobject | `net.repl.large_records`·`oversize`·`detached`, `checksum` |
| NW6c | 참조와 토큰: `NetReferenceCodec` 구현, 토큰 표, 미해결 참조. 이어서 강한 참조와 Registry 컨테이너의 연산 | 토큰·미해결 참조 통계 |
| NW6d | World 연결: `ActorReplication`, 등록·해제, 지연 spawn, 7.11절의 적용 순서와 통지, 원소별 통지, 소유 사슬, 객체 단위 `HasAuthority`(엔진 런타임 44.9절), `NetTransform` | `net.object`, `net.top`, `net.debug.verify_dirty` |
| NW6e | 레벨 배치 객체와 `LevelBlock` | block 통계 |
| NW6f | GameState·PlayerController·PlayerState·Pawn, `hasBegunPlay`로 World 시작, 초기 동기화와 `PlayerStart`, 접속 때의 콘텐츠 해시와 schema별 해시. 받은 Controller와 Pawn을 이쪽이 없애거나(`PawnPendingDestroy`, `PlayerController::OnFrameworkEndPlay`) PlayerState를 이쪽에서 만드는 길을 막는다. 받은 PlayerController가 `Player`와 이어지면 서버와 같이 `NotifyReceivedPlayer`와 `GameInstanceSubsystem::OnPlayerJoined`를 부른다 | 접속 구간별 시간, 해시 불일치의 타입 이름 |

**나눔.** `NetServerReplication`(권한 쪽)과 `NetClientReplication`(받는 쪽)을 둔다. 세션을 모르고, 세션 쪽이 frame의 bit와 패킷 결말을 넘긴다. 객체를 만들고 없애는 일은 `NetObjectHost`(인터페이스)가 한다. `NetGame`은 World로, 시험은 Registry만으로 구현한다. 그래서 수렴 불변식 시험(11.4절)이 World 없이 돈다.

**번호.**

- slot 0은 null이다. 쓰는 index는 1부터다.
- index의 bit 폭은 `State` frame 머리에 5 bit로 싣는다. 서버의 `net.repl.max_objects`를 클라이언트가 따로 알 필요가 없다. 받는 쪽은 24를 넘는 폭을 위반으로 본다.
- schema 번호는 복제 타입을 안정 타입 ID 순으로 늘어놓은 표의 자리다. 양쪽 표가 같다는 것은 NW6f의 해시가 보장한다. 그전 단계의 시험은 같은 표를 양쪽에 준다.

**송신 기록의 회차.** 결말은 레코드를 쓴 뒤 한참 지나 온다. 그 사이에 객체가 그 연결에서 사라졌다가 다시 들어왔으면 옛 결말이 새 레코드의 상태를 바꾼다. 그래서 `NetPacketItem::id` 28 bit를 index 24 bit와 **회차** 4 bit로 나눈다. 회차가 다른 결말은 버린다. 종류는 생성·갱신·파괴·토큰 정의다.

- 회차는 앞서 보낸 레코드와 끊을 때마다 오른다: 생성 전송을 시작할 때, 파괴 전송을 시작할 때, 소유·그룹이 바뀌어 처음부터 다시 보낼 때.
- 회차 16개를 결말을 모르는 채 다 쓰면 그 객체는 옛 결말이 모두 올 때까지 그 연결에 아무것도 보내지 않는다. 한 바퀴 돌아 같은 번호가 되면 옛 결말을 구별할 수 없다. RTT 안에 소유가 열여섯 번 바뀌는 경우뿐이다.
- 연결 번호는 뺀 뒤에 다시 쓴다. 뺀 연결의 결말은 넣지 않는다. 같은 연결을 다른 World의 복제에 이어 더하면 앞선 패킷의 결말은 번호로 가려 버린다(5.5절).

**상태의 이동.**

- 생성과 파괴는 하나만 보내 놓고 결말을 기다린다. 손실이면 그때의 최신 상태로 다시 보낸다. 갱신은 생성이 확정된 뒤부터 겹쳐 보낸다.
- 파괴를 보내는 중에 다시 범위에 들면 확인을 기다리지 않고 생성을 보낸다. 받는 쪽은 패킷을 번호 순으로만 처리하므로, 파괴가 도착했으면 새로 만들고 사라졌으면 있던 객체에 전체 상태를 쓴다.
- 자리는 그 객체를 아는 연결이 모두 파괴를 확인한 뒤에 놓는다. 놓은 자리는 오래된 것부터 다시 쓰고 generation을 올린다. 빈 자리가 1,024개 모이기 전에는 새 자리를 먼저 쓴다. 옛 번호를 쥔 참조가 새 객체를 만나는 일이 드물어진다.
- 등록을 풀지 않고 회수됐거나, 처음 상태를 담기 전에 파괴 요청됐거나, 타입을 다시 읽지 못해 상태를 잃은 객체는 정리한다. 루트면 등록을 풀고 subobject면 그 부분만 뺀다. 때는 송신 패스에서 값을 담기 전과 담은 뒤, 그리고 `Register`·`AddSubobject`·`StopReplication`의 처음이다. 패스를 기다리면 잃은 부분 하나 때문에 `StopReplication`이 객체 전체를 없애거나, 잃은 객체의 자리 때문에 등록이 실패한다. 파괴 요청만 받은 객체는 등록을 풀 때가 아직 남아 있으므로 오류를 남기지 않는다. GC가 버리기로 한 객체는 아직 회수하지 않았어도 오류를 남긴다(`ObjectRegistry::InspectLifecycle`). 파괴를 요청했더라도 회수되기 전에 등록을 풀어야 하기 때문이다. 나머지는 남긴다. 레코드를 쓰다가 알아채는 방식은 쓰지 않는다. 모든 연결이 확정한 객체는 다시 쓸 일이 없어 클라이언트에 끝없이 남는다. 잃은 것이 있을 때만 자리를 훑으므로 평소의 비용은 없다.
- 회수된 객체의 Registry 자리는 다음 패스 전에 다른 객체가 다시 쓸 수 있다. 같은 복제 객체에 새로 더한 부분일 수도 있다. 그래서 Registry 자리로 찾는 색인은 그 자리를 지금 담고 있는 객체가 없을 때만 지운다.
- 송신 패스의 순번은 양자화가 중간에 실패해도 쓴 것으로 친다. 그 앞의 객체는 이미 그 순번으로 담겼으므로 되돌리면 그 변경이 나가지 않는다.

**레코드 쓰기.**

- 객체 레코드는 `State` frame 하나에 이어 쓴다. 쓰다가 넘치면 `NetBitMark`로 그 레코드만 되돌리고 frame을 닫는다. 장부에는 다 쓴 레코드만 적는다(`Track`).
- 새 객체인지는 순번보다 **`NetStateStore::Creation`을 먼저** 본다. 할당 실패로 첫 패스가 미뤄진 객체는 순번이 0이 아니면서 생성이 끝나지 않았을 수 있다. 그런 객체는 어느 연결에도 아직 싣지 않는다.
- 생성 레코드는 보이는 필드를 모두, 갱신 레코드는 `변경 순번 > sentRev`이고 보이는 필드를 싣는다. 원소 단위 컨테이너는 `WriteSince(sentRev)`로 쓴다.
- `InitialOnly` 필드는 from이 0인 레코드에 싣는다. 생성 레코드가 없는 레벨 배치 객체도 첫 레코드로 받는다. 필드 문을 닫았다가 연 `InitialOnly` 필드는 이미 받은 연결에 다시 가지 않는다. 그 뒤에 처음부터 받는 연결에는 간다.
- 한 패킷에 들어가지 않는 레코드는 신뢰 메시지로 보낸다(3.7절). 그 frame의 첫 레코드이고 `NetGuaranteedContentBytes`(1,104 byte — 본문에서 Ack·Open·Pong의 최대와 frame 머리를 뺀 것) 이상 비어 있었는데도 넘칠 때만 그렇게 본다. 실제 패킷은 거의 언제나 Ack로 시작하므로 frame 수로 판단하지 않는다. 덜 비어 있었으면 신뢰 메시지가 앞을 채운 것이므로 다음 패킷에서 다시 본다. 메시지에도 들어가지 않는 객체가 있는 연결은 상태를 모두 확인한 것(`IsSettled`)으로 치지 않는다. 그 객체는 값이 바뀌거나 필드를 끄거나 범위에 다시 들면 다시 본다. 멈춘 동안에는 세지 않는다.
- 패킷 하나의 항목 한도(256개)에 닿으면 다음 패킷으로 이어 간다. 장부가 찼을 때만 그 송신을 끝낸다.
- 역할은 `ackedRev`이 0인 동안, 구성은 바뀐 순번이 `ackedRev`보다 큰 동안 모든 갱신에 싣는다. 받는 쪽이 레코드의 뒤를 읽는 데 쓰므로 앞 레코드의 도착에 기대지 않는다.
- 실행 중에 더한 부분은 더한 것이 확정될 때까지 그 부분만 처음부터 싣는다. 잃은 레코드에만 그 부분이 있었을 수 있다.
- 우선순위가 생기는 NW8d 전에는 파괴, 필수 객체, 나머지의 순서로 싣는다(그 뒤는 7.18절). 보낼 객체의 bitmap과 멈춘 index를 셋이 따로 갖고, 저마다 멈춘 곳부터 차례로 싣는다. 같은 순서 안에서는 굶는 객체가 없다.

**상태에 두는 참조.** 양쪽의 상태가 같은 값이어야 수렴을 비교할 수 있다. 그래서 객체 참조의 상태는 이 프로세스의 handle이 아니라 `NetObjectReference`(번호와 부분)다. 부분은 0이 루트, 1–255가 기본 subobject의 자리, 그 위가 실행 중에 더한 것의 직렬 번호다.

- 필드가 가리키는 대상마다 **사용 기록**(`NetReferenceIndex`: 대상 → 그것을 쓰는 (상태, 필드))을 둔다. 필드를 양자화하거나 객체에 쓸 때마다 새로 적는다. 기록할 메모리가 없으면 그 필드를 표시한 채로 두고 다음에 다시 한다.
- 권한 쪽은 양자화할 때 handle을 번호로 바꾼다. 대상이 아직 등록되지 않았으면 null이다. 대상이 등록되거나 더해지면 사용 기록을 따라 그 필드를 표시한다. BeginPlay 순서 때문에 참조가 비는 일이 없다.
- 받는 쪽은 상태에 번호를 그대로 두고 객체에 쓸 때 handle로 바꾼다. 대상이 없으면 null을 쓴다. 대상의 객체나 부분이 생기거나 없어지면 상태를 다시 읽지 않고 그 필드만 다시 쓴다.
- 대상의 복제가 끝나면(`Unregister`·`RemoveSubobject`·`StopReplication`) 권한 쪽도 그 필드를 표시해 null로 만든다. 번호를 남기면 나중에 들어온 연결이 없는 대상을 기다리고, 자리와 generation이 한 바퀴 돌았을 때 다른 객체를 가리킨다. `StopReplication`으로 남긴 객체를 가리키던 참조도 받는 쪽에서 null이 된다.
- 그 필드의 지금 값을 보낼 수 없어(원소가 상한을 넘음, 보낼 수 없는 이름) 전의 상태가 남아 있어도, 상태 안에서 끝난 대상의 번호는 null로 바꾸고 순번을 올린다. 원소 단위 컨테이너는 전체를 다시 싣는다. 이력이 없는 컨테이너(`Baseline`으로 담은 것)는 바닥 순번을 둘 곳이 없다. 그래서 등록은 `Baseline`을 쓰지 않는다. 배치 객체도 `Spawned`로 등록하고 자리의 순번만 0으로 둔다(6.55절).
- 사용 기록의 갱신은 그 객체가 가진 참조의 수에 비례한다. 참조가 수백 개인 컨테이너의 대상이 하나씩 도착하면 도착마다 그 컨테이너를 다시 쓴다. NW9b에서 재니 기록 한 번이 원소 64개에 1.4 µs, 650개에 17 µs이고, 650개가 하나씩 모두 도착해도 합이 11 ms다(최적화한 작은 빌드. 650은 필드 하나의 상한 16,384 bit에 참조가 드는 수의 어림이다). 그런 일은 객체가 처음 올 때 한 번이므로 목록을 나누지 않는다.

**강한 참조와 Registry 컨테이너.** `ObjectRef`·`ObjectRefArray`·`ObjectRefMap`·`StructRefArray`는 `ObjectRegistry`를 거쳐야만 쓸 수 있다(GC 장벽, 소유자 검사). 상태와 wire는 약한 참조와 같다. 다른 것은 받는 쪽이 객체에 쓰는 길뿐이다.

- 쓰는 연산은 소유 객체를 함께 받는다(`RuntimeReferenceOwner`: Registry, 접근 문맥, 소유 객체, `StructRefArray` 원소 안이면 그 자리). 참조 하나는 `RuntimeFieldOps::assignReference`·`RuntimeStructFieldOps::assignReference`, 컨테이너는 `RuntimeContainerOps::replaceOwned`다. 생성 코드가 채운다. 손으로 쓴 함수표에 없으면 schema 만들기가 Unsupported다. handle을 그냥 덮어쓰면 GC가 대상을 놓친다.
- 고정 배열의 강한 참조 원소와, 강한 참조를 담아 옮길 수 없는 struct 원소도 `replaceOwned`가 제자리에 쓴다.
- `ObjectRefArray`는 한 번에 바꾼다. 실패하면 이전 내용이 남는다. `ObjectRefMap`은 바뀐 키만 쓰고 없어진 키를 지운다. 할당이 필요한 준비를 먼저 하지만, 키를 넣다가 실패하면 앞의 키는 바뀌어 있다. `StructRefArray`는 원소를 다시 쓰므로 주소가 유지된다. 모자란 원소를 먼저 더하고, 값을 쓰고, 남는 원소를 뒤에서 지운다. 중간에 실패한 필드는 표시가 남아 다음에 다시 쓴다.
- 이미 같은 값이면 쓰지 않는다. Registry의 쓰기는 `Notify` 구독자를 바로 부르기 때문이다.
- 대상의 타입은 객체에 쓰기 전에 스키마의 기대 타입과 맞춰 본다(약한 참조도 같다). 맞지 않으면 대상이 없는 것으로 친다. null로 쓰고 `net.repl.apply_rejected`를 센다. 컨테이너의 다른 원소는 그대로 쓴다. 게임이 먼저 없앤 대상도 null이다.
- Registry가 `Busy`(저장 중인 객체 등)면 할당 실패처럼 다음에 다시 쓴다. 강한 참조만이 아니라 모든 필드가 그렇다. 객체는 쓰기용으로 빌리고(`ResolveForWrite`), 빌리지 못하면 그 객체의 표시를 모두 남긴다. 저장하는 쪽이 읽던 문자열을 받은 값이 해제하지 않게 하려는 것이다. 대상을 찾는 일이 `Busy`여도 null로 쓰지 않고 미룬다.
- 받은 클래스는 객체에 쓰기 전에 검사한다(등록됨, 기대 Base의 파생). 틀리면 null로 쓰고 `net.repl.apply_rejected`를 세고 오류를 남긴다. 폐기된 클래스는 받는다. 서버의 저장된 값에 남아 있을 수 있고, 여기서만 거절하면 양쪽이 어긋난다.
- 거절된 클래스가 Map의 키나 Set의 원소면 그 원소만 뺀다. null 키로 쓰면 다른 원소와 겹친다. 나머지 원소는 그대로 쓴다. 그 클래스를 뒤에 등록해도 필드를 다시 쓰지 않는다. 서버가 그 필드를 다시 보낼 때 맞춰진다.
- 거절 로그는 받는 쪽 하나가 까닭(클래스, 참조의 타입, 그 밖의 값)마다 64번까지만 남긴다. 한 까닭이 많아도 다른 까닭의 첫 오류는 남는다. 상대가 같은 값을 되풀이해 보내 로그를 채우지 못한다. 통계는 계속 센다.
- 통지는 frame이나 큰 레코드 메시지 하나를 다 쓴 뒤에 6.19절의 순서로 낸다. Registry의 통지 묶음(`BeginNotifyGroup`)은 쓰지 않는다. 쓰는 동안의 통지는 끄고, 알리는 데 드는 메모리는 쓰기 전에 잡는다. 잡지 못하면 쓰지 않고 미룬다.
- `ObjectRefMap`은 키가 같은지를 Map의 규칙으로 본다. 대소문자만 다른 `Name` 키로 바뀌고 대상이 그대로면 받는 쪽에는 앞의 표기가 남는다. 찾기의 결과는 같다. 보통 Map은 통째로 바꾸므로 표기까지 맞는다.
- World 객체는 에셋을 강한 참조로 잡을 수 없다([에셋 시스템](../AssetSystem/06-AssetTypes.ko.md) 6.3절). 복제할 에셋은 `SoftObjectRef`다. 언리얼에서 `UPROPERTY(Replicated)`로 에셋 포인터를 두던 자리가 이것이다.

**토큰.** wire 형식은 다음과 같다.

```text
token     := form(2) ...      Null 0 · Known 1 · Define 2 · Literal 3
Known     := number(varuint)
Define    := number(varuint) content
Literal   := content
content   := 이름이면 길이(varuint) UTF-8, 에셋·클래스면 128 bit
objectRef := null(1) | 1 index generation(8) hasPart(1) [added(1) (serial(16) 또는 base(8))]
```

- 상대가 아는지는 패킷의 결말로 안다. 정의마다 장부에 항목(`NetPacketItem`, 종류 `Token`)을 하나 적고, 도착하면 그 연결의 bitmap에 표시한다. 손실이면 할 일이 없다. 큰 레코드의 메시지는 정의한 번호를 메시지 기록에 두고 상대가 처리하면 표시한다.
- 되돌린 레코드의 정의는 없던 것이 된다. 그 레코드가 정의한 번호를 뒤의 레코드가 안다고 쓰면 안 되므로 레코드마다 정의 목록의 자리를 적어 두고 함께 되돌린다.
- 장부의 항목 자리가 모자라면 정의 대신 내용만 싣는다(`Literal`). 항목 때문에 레코드가 실패하는 길을 만들지 않는다. 표가 찼을 때와 메모리가 없을 때도 같다.
- 표는 World와 함께 새로 만든다. 항목의 id는 번호다. 앞 World에서 보낸 정의의 결말은 패킷 번호로 가려 버린다(5.5절).
- 받는 쪽은 정의를 자기 표에 적는다. 같은 번호의 정의가 다시 오면 내용이 같아야 한다. 정의한 적이 없는 번호, 다른 종류로 쓴 번호, 0이나 65,535를 넘는 번호, null인 내용은 위반이다. 이름은 `ValidateNameFieldText`를 통과해야 한다. 메모리가 없으면 `Retry`다.
- 받은 이름은 프로세스가 함께 쓰는 이름 표(`NamePool`)에 들어가고, 표는 넣은 이름을 놓지 않는다. 그래서 상대 때문에 새로 넣는 이름의 수를 `NetClientReplicationDesc::maxNewNames`(기본 16,384)로 묶는다. 표기까지 같은 이름이 이미 있으면 세지 않는다. 월드를 바꿔도 다시 세지 않는다. 이 상한을 넘거나 표가 찼으면 `CapacityExceeded`이고 연결을 닫는다. 다시 읽어도 같으므로 `Retry`로 답하면 그 연결이 영영 멈춘다.
- 이름이 든 레코드가 처음 가는 연결에는 글자를 함께 싣는다. 그 레코드가 신뢰 메시지 상한(256 KiB)을 넘으면 정의도 도착하지 못해 그 객체가 가지 않는다(`net.repl.oversize`와 오류 로그). 원소 1,024개면 이름의 평균이 약 250 byte를 넘을 때다. 에셋·클래스는 schema를 만들 때 정의 크기로 세어 막는다.
- 이름 키를 늘어놓을 때는 이름마다 글자를 한 번만 얻어 정렬한다(`NetReferenceCodec::TextOf`). 비교마다 찾으면 그때마다 이름 표의 잠금을 쥔다. 병합과 순서 검사는 원소마다 한두 번 찾는다. 이름 표는 이름이 많아도 찾는 시간이 같게 고쳤다(NW9b, 7.34절의 "이름 표").
- 이름은 표기까지 같은 것만 같은 토큰이다. 받는 쪽도 같은 표기를 본다.
- `checksum`의 꼬리에는 송신 기록의 회차 4 bit도 싣는다. 소유·조종·그룹이 바뀌면 같은 순번 안에서도 처음부터 다시 보낸다. 받는 쪽이 순번만 보면, 그 레코드를 잃고도 앞서 받은 같은 순번 때문에 다 받은 줄 알고 어긋났다고 알린다.
- `checksum`은 번호에 기대지 않는다. 이름은 `NameKey` 12 byte, 에셋과 클래스는 128 bit로 더한다.

**필드 문과 원소 단위 컨테이너.** 닫힌 필드도 상태와 원소 순번은 계속 갱신한다. 닫힌 동안 들어온 연결은 그 필드를 받은 적이 없는데 `sentRev`은 앞서 있으므로, 다시 연 뒤 `WriteSince(sentRev)`로 쓰면 오래된 원소가 빠진다. 그래서 문을 열 때 그 컨테이너의 바닥 순번을 다음 패스의 순번으로 올린다. 그러면 모든 연결이 전체를 받는다. 이력 블록은 이미 있으므로 메모리가 들지 않고 실패하지 않는다. 보이는 필드가 바뀌는 다른 경우(소유, 그룹)는 `sentRev`이 0이 되므로 저절로 전체다.

**받는 쪽.**

- 레코드는 상태 저장소에 먼저 쓰고 객체에는 frame 끝에서 쓴다. 메모리가 없어 레코드 하나를 읽지 못하면 그 뒤를 버리지만, 이미 읽은 레코드의 적용과 통지는 한다. 객체와 저장소가 어긋난 채 남지 않게 하려는 것이다. 틀린 레코드면 그 묶음은 객체에 쓰지 않고 연결을 닫는다(6.19절 "거절된 뒤").
- frame 끝에서 새 객체를 모두 만든 뒤 값을 쓰고, 그다음에 spawn을 끝낸다. 한 frame의 객체가 서로를 가리켜도 대상이 있다. 값을 다 쓰지 못한 객체는 spawn을 끝내지 않고 다음 수신 단계로 미룬다. 실행 중에 더한 부분은 처음 상태가 든 레코드를 끝까지 읽은 뒤에 만든다.
- 처음 받은 필드는 상태가 바뀌지 않았어도 객체에 쓴다. 받는 쪽 객체의 기본값이 schema의 처음 상태와 다를 수 있다.
- `State` frame의 순번이 지난 frame보다 작으면 위반이다. 큰 레코드 메시지는 다른 흐름으로 오므로 frame과 견주지 않는다. 대신 레코드마다 그 객체의 저장소보다 옛 순번이면 위반이다(메시지가 처리될 때까지 그 객체의 다른 레코드를 보내지 않으므로 올바른 상대는 걸리지 않는다). index의 폭이 첫 frame과 다르거나 index가 받는 쪽의 상한(`NetClientReplicationDesc::maxObjects`, 기본 1,048,576) 이상이어도 위반이다. 상대가 보낸 번호로 이쪽 메모리를 끝없이 잡지 못하게 한다. 서버의 `net.repl.max_objects`를 이보다 키우면 받는 쪽도 함께 키운다.
- frame을 읽다가 메모리가 모자라면 `Retry`로 답한다. ACK하면 서버가 받은 것으로 알아 그 객체가 영구히 어긋난다.
- 상태에 썼는데 객체에 쓰지 못하면(할당 실패) 그 필드를 남겨 두고 다음 `NetReceive`에서 다시 쓴다(`net.repl.apply_retry`). 할당 실패가 아닌 오류(변조한 원소 ID 등)는 다시 써도 같으므로 오류를 남기고 그 값을 버린다(`net.repl.apply_rejected`).
- `NetObjectHost`의 함수와 필드 통지를 받은 코드가 그 `NetClientReplication`을 바꾸거나 없애면 Fatal이다. 읽던 레코드와 대기열이 조용히 깨지는 것보다 낫다. 읽는 함수는 불러도 된다. 권한 쪽도 같다. `NetMessageSender`가 `SendLargeRecords` 안에서 그 `NetServerReplication`을 바꾸면 Fatal이다. 연결이 닫혔다고 그 안에서 `RemoveConnection`을 부르면 쓰던 연결의 메모리가 없어진다.
- `NetObjectHost`가 없애거나 놓으라는 객체는 저장하는 중(고정)일 수 있다. 그때 할 수 없는 일은 host가 스스로 미룬다. 이 함수들은 실패를 돌려주지 않는다.
- 같은 객체를 5 s 동안 만들거나 쓰거나 옮기지 못하면 경고를 한 번 남긴다(6.32절의 "기다림의 진단"). 시각은 수신 단계(`ApplyPending`)가 잰다. 한 단계에서 함께 걸린 객체는 까닭마다 수와 대표 하나만 적는다. 누가 고정을 놓지 않거나, 메모리가 계속 모자라거나, 붙을 부모가 오지 않는 것이다. 시도는 계속한다.
- 만들 메모리가 없거나 `Busy`면 그 객체를 남겨 두고 다음 `NetReceive`에서 다시 만든다. 다른 까닭으로 생성에 실패하면(타입 생성 오류, 부분의 타입이 알린 것과 다름) 오류를 남기고 레코드만 읽어 버린다. 에셋 로드 실패와 같은 길이다(6.6절).

**World 연결에서 정한 것.**

- 등록은 권한 쪽 Actor가 놀이를 시작하기 직전, 해제는 정리 직전이다. World의 Actor 관찰자(`World::AddActorObserver` — 엔진 런타임 44.13절)가 알리는 `Starting`과 `Ending`이다.
- 클라이언트의 spawn은 `SpawnActorDeferred` → 상태 쓰기 → `FinishSpawning`이다. `SpawnParams::entityGuid`는 비워 둔다. 동적 객체는 `NetObjectId`로 충분하고, 128 bit를 객체마다 싣지 않는다.
- 레벨 배치 객체의 순서는 `World::GetEntityId`의 순서다. 쿠킹이 따로 표를 만들지 않아도 양쪽이 같은 레벨을 로드하면 같다. 개수와 명단의 해시를 클라이언트가 `LevelReport`에 싣고 서버가 견줘, 다르면 접속을 닫는다(6.50·6.51절).
- 레벨과 셀이 들어오고 나가는 것은 `World::AddLevelListener`로 안다. 들어온 것은 `LevelChange::AdoptionFinished`(배치된 prefab을 펼치고 참조를 되살린 뒤, 새 Actor의 BeginPlay 전. 월드 스트리밍 쪽이 NW6e 전에 더한다)에서, 나가는 것은 `LevelChange::Removing`(Actor 파괴를 큐에 넣기 전)에서 다룬다. `Adopted`는 prefab을 펼치기 전이라 쓰지 않는다. World를 통째로 정리할 때는 `Removing`이 오지 않으므로 따로 비운다. 셀 번호는 `World::GetLevelStreamingCell`이다.

**복제를 끝내는 길(NW6b).** 연결의 상태마다 다르게 끝난다.

| 연결의 상태 | `Unregister` | `StopReplication(keepOnClients)` |
| --- | --- | --- |
| 생성을 한 번도 보내지 않음 | 바로 없음 | 바로 없음 |
| 생성 전송 중·있음 | `Destroyed` | 마지막 값이 확정된 뒤 `Detached` |
| 멈춤 | `Destroyed` | 값 없이 `Detached` |
| 파괴 전송 중 | 그대로 | 그대로 |

- 마지막 값은 다음 패스의 순번을 받는다. 이번 패스를 이미 보낸 연결에도 나가게 하려는 것이다. 게임은 `StopReplication`이 돌아오면 객체를 없애도 된다. 서버는 상태의 사본만 쥔다.
- 마지막 값이 확정되기 전에 필드 그룹의 구성원이 바뀌면 그 연결에 처음부터 다시 보낸다(6.10절과 같다). 새로 든 연결은 그 필드까지 받고, 빠진 연결은 더 받지 않는다. 객체 그룹의 변경은 끝내는 중인 객체에 영향이 없다. 이미 아는 연결만 마지막 값을 받는다.
- 마지막 값이 메시지에도 들어가지 않으면 값 없이 `Detached`를 보낸다(생성이 확정되지 않았으면 `Destroyed`).
- 이미 파괴를 요청한 객체면 마지막으로 담은 값이 간다. 회수된 부분과 처음 상태를 다 담지 못한 부분(담기 전에 파괴를 요청했거나 메모리가 없다)은 빼고 나머지를 남긴다. 그런 부분을 보내면 객체에 없던 기본값이 받는 쪽에 남는다. 루트가 그러면 `Unregister`로 끝낸다.
- 멈춤 상태로 들어갈 때 생성 레코드가 사라졌을 수도 있다. 멈춘 동안에는 다시 보내지 않고, 다시 범위에 들면 생성부터 이어 간다. 만든 적이 없는 객체의 `Detached`를 받으면 `Destroyed`처럼 무시한다.
- 떼어 낸 객체의 필드는 떼어 낼 때의 값으로 남는다. 그때 대상이 없던 참조는 null이고, 뒤에 대상이 와도 채우지 않는다. 받는 쪽은 그 객체를 더 복제하지 않는다.
- 떼어 낸 객체의 번호는 서버가 다시 쓸 때까지 받는 쪽에서 그 객체와 부분을 가리킨다(언리얼도 떼어 낸 Actor의 NetGUID를 남긴다). 서로 가리키는 객체를 함께 끝내도 `Detached`가 같은 frame에 온다는 보장이 없다. 보낼 마지막 값이 있는 쪽은 한 왕복 늦다. 번호를 바로 잊으면 남는 참조가 패킷의 시점과 손실에 달린다.
- 그래서 규칙은 권한 쪽의 순서 하나다. `StopReplication`을 부를 때 대상이 아직 등록돼 있었으면 그 참조는 남고, 대상이 먼저 등록에서 빠졌으면 null이다. 둘 다 남기려면 가리키는 쪽을 먼저 끝낸다. 계속 복제하는 객체가 떼어 낸 것을 가리키면 서버가 null을 보내 준다. 받는 쪽이 스스로 null로 바꾸지 않는다. 그래서 다시 보내지 않는 필드(`InitialOnly`, 꺼진 필드, 빠진 그룹의 필드)는 떼어 낸 객체를 계속 가리킨다. 객체는 양쪽에 살아 있고 서버의 필드도 그대로다. 늦게 들어온 연결에는 null이 간다.
- 서버는 끝낸 자리를 끝낸 순서로만 다시 쓴다. 먼저 끝낸 객체의 마지막 값이 손실로 늦어지는 동안 대상의 번호를 새 객체에 쓰면, 늦게 닿은 값이 대상을 잃는다.
- 떼어 낸 객체를 그사이 게임이 없앴으면 null이다. 번호를 다시 쓴 객체가 올 때까지도 받은 참조를 객체에 쓰지 못했으면(고정, 메모리) 그 참조는 null이 된다. 새 객체를 가리키지 않는다.
- 아직 만들지 못했거나 마지막 값을 다 쓰지 못한 객체의 `Detached`를 받으면 떼어 내기를 적어 두고 레코드는 받은 것으로 한다. 상태는 받는 쪽 저장소에 있으므로 서버가 버려도 된다. 다 쓴 뒤에 떼어 낸다. `Retry`로 답하면 그 객체 하나 때문에 frame의 다른 객체가 모두 멈추고, 다시 보낸 frame도 같은 곳에서 멈춘다. 떼어 내기 전에 같은 번호의 생성이 오거나 `Clear`를 부르면 더 기다릴 수 없다. 그 자리에서 한 번 더 만들고 써 본다. 막던 것이 그사이 풀렸으면 보통처럼 떼어 낸다. 서로를 가리킬 수 있으므로 함께 기다리던 것을 모두 만들고, 모두 쓴 뒤에 놓는다. 그래도 남으면 그때까지 쓴 값으로 떼어 내고 오류를 남긴다(`net.repl.detached_unfinished`).
- 떼어 내기를 기다리는 자리에 온 파괴 레코드는 무시하고 센다(`net.repl.destroy_ignored`). 서버는 `Detached`를 확인받은 뒤 그 번호를 새 객체에 다시 쓴다. 새 객체의 생성을 잃고 파괴만 오면, 파괴에는 generation이 없으므로 남겨야 할 앞 객체를 없애게 된다.

**시험**: 수렴 불변식(임의 연산 열 × 손실·지연·순서 바뀜·중복), 상태 기계의 모든 이동과 그때의 손실, 옛 회차의 결말, 생성 전송 중의 파괴, slot 재사용과 옛 참조, 레코드가 패킷 끝에 걸리는 모든 자리, 조건·그룹·필드 문의 조합, 서로 가리키는 객체의 도착 순서, 대상이 먼저·나중·같은 frame에 오거나 사라졌다 다시 오는 참조, 토큰 정의의 손실·중복·되돌림·표 가득·연결 재사용·월드 전환, 할당 실패, 변조한 frame(모르는 index·schema·폭·토큰), 통지의 순서.
