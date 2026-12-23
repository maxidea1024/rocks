# 6. 복제

[표지](README.ko.md)

권한 측(서버)의 객체 상태를 클라이언트로 옮기는 구조다. 어느 연결에 무엇을 언제 보낼지는 7장이 정한다.

## 6.1 복제 객체와 ID

- 복제 단위는 **루트 복제 객체**(대개 Actor)와 그에 딸린 **subobject**(컴포넌트, 소유한 객체 — 6.7절)다. 범위·우선순위·생성·파괴는 루트 단위로 정한다.
- 등록: Actor의 복제 설정이 켜져 있으면 권한 측 `BeginPlay` 앞에서 `NetObjectRegistry`에 등록되고 `EndPlay`에서 풀린다. 게임 코드가 직접 부를 일은 드물다.

```cpp
ROCKS_STRUCT()
struct ActorReplication {                  // Actor::replication. 편집 가능한 설정
    bool enabled = false;                  // UE bReplicates
    NetFilterKind filter = NetFilterKind::Spatial;   // Spatial · Always · OwnerOnly · Custom (7.1절)
    float cullDistance = 15000.f;          // cm. UE NetCullDistanceSquared의 제곱근(기본 15,000)
    float priority = 1.f;                  // UE NetPriority
    uint8 minInterval = 1;                 // 송신 사이 최소 tick 수(7.7절). UE NetUpdateFrequency 대응
    bool replicateTransform = true;        // UE bReplicateMovement
    bool keepWhenOutOfScope = false;       // 범위를 벗어나도 클라이언트에서 지우지 않는다(레벨 배치 객체는 항상 참)
};
```

- `NetObjectId`는 32 bit다: slot index 24 bit + generation 8 bit. 내부 64 bit 형식의 상위 bit는 서버 식별자 자리로 비워 둔다(1.2절). wire에서 index는 `ceil(log2(net.repl.max_objects))` bit 고정 길이다(기본 17 bit). generation은 생성 레코드와 **객체 참조**(필드 값, RPC 인자, 클라이언트 → 서버 `Rpc` frame의 대상)에 싣는다. 갱신·파괴 레코드의 대상 지정은 index만 싣는다(연결별 상태 기계가 대상을 보장한다 — 6.6절).
- slot은 파괴가 그 객체를 알던 모든 연결에서 확정된 뒤에만, 가장 오래 비어 있던 것부터 다시 쓴다. 그래도 그 객체를 범위에 둔 적이 없는 연결이 옛 index를 미해결 참조로 쥐고 있을 수 있고, 클라이언트가 보낸 RPC가 날아오는 중일 수 있다. 그래서 참조는 generation을 함께 싣고, 받는 쪽은 generation이 다르면 "그 객체가 아니다"로 처리한다(참조는 미해결로 두고, RPC는 버린다 — 위반이 아니다). generation은 월드 전환에서도 0으로 돌아가지 않는다(5.5절).
- **레벨 배치 객체는 생성 레코드 없이 묶는다.** 레벨 패키지(또는 스트리밍 셀)마다 복제되는 배치 객체를 안정 ID 순으로 늘어놓는다. 쿠킹한 표는 없고, 양쪽이 레벨을 로드한 뒤 저마다 같은 순서로 만든다(6.17절). 서버는 패키지를 로드하면 연속한 slot 구간을 배정하고, 클라이언트가 그 패키지를 로드했다고 알리면 `LevelBlock`(패키지 ID, 패키지 해시, 시작 index, 개수, generation, 이미 파괴된 배치 객체의 bitmap)을 제어 흐름으로 보낸다. 클라이언트는 자기가 로드한 객체를 같은 순서로 그 구간에 묶고 bitmap에 든 것은 파괴한다.
  - 서버는 `LevelBlock` 메시지가 **확정된 뒤에만** 그 block의 객체를 그 연결의 범위 후보로 푼다. 그 전에는 그 객체의 레코드가 나가지 않는다(schema를 모르는 레코드가 먼저 도착하는 일이 없다).
  - block의 slot은 block이 내려갈 때까지 다시 쓰지 않는다. 파괴된 배치 객체의 slot은 비워 둔다.
  - block을 연 뒤의 파괴는 그 block을 연 모든 연결에 파괴 레코드로 간다. 범위에 든 적이 없는 연결도 받는다(클라이언트는 레벨을 로드하면서 그 객체를 이미 갖고 있다).
  - 클라이언트가 셀을 내려도 그 block의 index → schema 표는 서버의 `LevelBlockClosed`를 받을 때까지 남긴다(7.4절).
- 동적 객체(실행 중 spawn)는 생성 레코드로 만든다(6.6절).

## 6.2 schema

복제 schema는 한 타입의 복제 필드와 RPC를 설명하는 정적 데이터다. C++ 타입은 메타 컴파일러가, Sparks 타입은 Sparks 컴파일러가 만든다. 실행부는 하나다(descriptor를 읽는 직렬화기 — NWD15).

필드 지정자(C++ — 리플렉션 문서 개정 요청, 11.5절):

| 지정자 | 뜻 | UE 대응 |
| --- | --- | --- |
| `Replicated` | 복제 필드 | `Replicated` |
| `OnReplicated = "함수"` | 클라이언트에서 값이 바뀐 뒤 호출. 인자 없음 또는 이전 값 하나 | `ReplicatedUsing`(RepNotify) |
| `NetCondition = "OwnerOnly" \| "SkipOwner" \| "InitialOnly"` | 6.10절 | `COND_*` |
| `NetGroup = "이름"` | 그 그룹에 든 연결에만 보낸다(6.10절) | 없음(UE `COND_NetGroup`은 subobject 전용이고 필드에는 쓸 수 없다 — `CoreNetTypes.h:34`) |
| `NetRange = "min..max"` | 정수·실수의 범위. bit 수와 수신 검증에 쓴다 | 없음(손으로 쓴 NetSerialize) |
| `NetPrecision = 값` | 실수·벡터의 양자화 단위 | `FVector_NetQuantize*` |
| `NetQuantize = "Full" \| "Direction"` | 타입별 방식 선택(6.3절) | 타입별 NetSerializer |
| `NetBits = N` | 회전 성분(4–20)과 방향 성분(4–20)의 bit 수 | 없음 |
| `Predicted` | 예측 대상 필드(9.4절). 예측 정밀도로 저장한다(6.3절) | NetworkPrediction sync state |
| `NetMaxCount = N` | 컨테이너의 원소 수, 문자열의 byte 수 상한 | 없음 |
| `NetMaxElementBytes = N` | 컨테이너에 든 문자열 하나(`Map`의 키 포함)의 byte 상한 | 없음 |
| `NetSplit` | struct 필드의 멤버마다 변경 bit를 준다 | 없음(UE는 멤버 단위 비교) |

```cpp
ROCKS_PROPERTY(Replicated, OnReplicated = "OnOpenChanged")
bool open = false;
ROCKS_SETTER(SetOpen, open)

ROCKS_PROPERTY(Replicated, NetCondition = "OwnerOnly", NetRange = "0..100")
int32 charge = 0;
ROCKS_SETTER(SetCharge, charge)
```

Sparks는 `@net`·`@net(OwnerOnly)` 등 같은 뜻의 속성을 쓴다(Sparks 14장 개정 요청).

schema 내용:

- 필드 표: 안정 필드 ID(리플렉션의 필드 ID, Sparks는 FieldId), 직렬화기 ID와 인자, 조건 종류, 그룹, 변경 bit 번호, 양자화 상태 안의 offset·크기, `OnReplicated` 함수, `Predicted` 여부, 최대 bit 수.
- RPC 표(8장): 번호, 안정 함수 ID, 방향, 전달 종류, 인자 직렬화기, 빈도 제한.
- 조건별 필드 mask(소유자용·비소유자용·초기 전용)와 그룹별 mask. 미리 계산해 둔다.
- 양자화 상태 크기, 필드 수, delta 사용 여부(`NetDelta` 타입 지정자 — 7.8절).
- **schema 해시**: 위 내용의 정규 표현을 BLAKE3로 해시한 값. 접속 검증(5.2절)이 쓴다. 타입·필드·RPC는 이름이 아니라 안정 ID로 들어간다. 이름만 바꾼 빌드끼리는 해시가 같아 서로 붙는다(wire는 번호와 배치만 쓴다). 순서·타입·직렬화기 인자·조건·그룹·`Predicted`가 바뀌면 해시가 바뀐다. `OnReplicated` 함수, 빈도 제한(서버가 집행하는 값이라 서버만 고쳐 배포할 수 있어야 한다 — 8.5절), 진단용 설명은 해시에 넣지 않는다.
- 진단용 설명(필드 이름, 타입 이름) — 개발 빌드와 캡처 파일에 쓴다(10.10절).

규칙:

- 상속: 파생 타입 schema는 기반의 필드 뒤에 자기 필드를 잇는다. 컴포넌트·subobject는 자기 schema를 갖는다.
- 필드 수 상한은 schema당 256(변경 mask 4 word)이다. 넘으면 메타 컴파일러 오류다. 컨테이너 원소는 필드 하나의 내부에서 따로 센다(6.12절).
- struct 필드는 멤버를 펼쳐 한 필드의 하위 직렬화기로 만든다. 변경 bit는 최상위 필드 단위다. 큰 struct는 `NetSplit` 지정자로 멤버마다 변경 bit를 줄 수 있다.
- Sparks hot reload로 schema가 바뀌면(12장 R4) 권한 측은 그 타입의 상태 저장소 chunk를 새 schema로 다시 만들고, 접속 중인 클라이언트에는 개발 빌드에서만 제어 흐름으로 새 schema를 보낸다. 배포 빌드에는 실행 중 schema 교체가 없다.

## 6.3 양자화

값은 **양자화 상태**(고정 크기 내부 표현)로 바뀐 뒤 그 상태에서 bit로 쓰인다. 변경 비교와 delta는 양자화 상태끼리 한다.

| 타입 | 기본 | 선택 |
| --- | --- | --- |
| `bool` | 1 bit | |
| 정수 | 타입 폭의 가변 길이(8 bit 타입은 8 bit 그대로) | `NetRange`가 있으면 `ceil(log2(max − min + 1))` bit |
| enum | 최대 값의 bit 수(음수 열거자가 있으면 가장 작은 값부터의 폭). 선언하지 않은 값은 받지 않는다 | |
| `float`·`double` | 그대로(32·64 bit) | `NetRange` + `NetPrecision`이면 고정 소수, `NetPrecision`만 있으면 그 단위 정수의 가변 길이 |
| `Vec3`·`Vec3d` | 그대로(성분마다 32·64 bit) | `NetPrecision = 1`(위치·속도의 권장값 — 1 cm, 1 cm/s)이면 성분마다 그 단위 정수의 가변 길이. `NetQuantize = Direction`이면 octahedral 2 × 12 bit(`NetBits`로 바꾼다) |
| `Quat`·`Quatd` | smallest-three, 성분 10 bit(32 bit) | `NetBits`(4–20), `NetQuantize = Full` |
| `Rotator` | 축마다 16 bit(0인 축은 1 bit) | `NetQuantize = Full` |
| `Transform` | 멤버마다 위 규칙(회전 32 bit, 위치·크기 그대로). 필드의 `NetPrecision`은 위치에, `NetBits`는 회전에 적용한다 | |
| 그 밖의 struct | 멤버를 선언 순서로 펼친다 | 멤버의 지정자 |
| 객체 참조 | `NetObjectId` index 또는 에셋 토큰(6.9절) | |
| `Name`·태그 | 토큰 | |
| `String` | 길이 + UTF-8. 기본 상한 1,024 byte | `NetMaxCount` |
| `Text` | 푼 글자가 아니라 이력(아래). 기본 상한 1,024 byte | `NetMaxCount` |
| 컨테이너 | 6.12절 | |

- **벡터는 지정하지 않으면 줄이지 않는다**(NWD63). 1 cm 단위를 기본으로 하면 크기·정규화된 방향·색처럼 1보다 작은 값이 뜻인 `Vec3`가 조용히 0이나 1이 된다. 위치·속도는 `NetPrecision = 1`을 달고, 표준 타입 `NetTransform`은 스스로 1 cm를 쓴다. `net.schema`는 필드마다 최대 bit 수를 보여 주고, 줄이지 않은 벡터에 표시를 단다.
- 유한하지 않은 실수(무한대·NaN)는 어느 방식에서도 보내지 않는다. 권한 측은 0(무한대는 가장 큰 유한 값, 범위에 0이 없으면 가까운 끝)으로 자르고, 받는 쪽은 위반으로 본다. -0은 0으로 싣는다.
- **되돌린 값을 다시 양자화하면 같은 상태다.** 예측은 매 스텝 상태로 되돌린 값에서 이어 가므로(9.4절), 이것이 깨지면 멈춘 객체가 계속 바뀐 것으로 보인다. 크기가 같은 성분이 있는 회전(90° 회전 등)은 표기가 둘 이상이라 하나로 모은다. 방향은 정팔면체 바깥 변의 두 점을 하나로 모으고 다른 쪽은 위반이다.
- 회전은 `NetQuantize = Full`이어도 단위 quaternion이다. 권한 측은 정규화하고(안 되면 항등 회전), 받는 쪽은 길이가 1에서 벗어난 값을 위반으로 본다.
- `Predicted`와 `NetRange`를 함께 쓰면 상태에는 줄이지 않고 담지만 범위는 똑같이 지킨다. `float` 필드의 끝은 그 값을 `float`로 반올림한 값까지다(`0.1f`는 0.1보다 크다).
- 새 상태는 `NetSchema::InitializeState`가 채운다: 0, 항등 회전, +X 방향, 첫 열거자, 빈 문자열·컨테이너, 0이 범위에 없으면 가까운 끝. 한 번도 양자화하지 못한 필드를 실어도 받는 쪽이 위반으로 보지 않는다.
- 상한을 넘은 `String`·`Text`·컨테이너는 자르지 않는다. 그 필드의 양자화가 `CapacityExceeded`로 실패하고 상태는 이전 값에 머문다(`net.quantize.rejected`, 개발 빌드 경고).
- 범위를 벗어난 값을 권한 측이 쓰면 범위로 자르고 개발 빌드에서 경고한다(`net.quantize.clamped`). 수신 측은 범위 밖 bit 패턴을 위반으로 처리한다(2.8절).
- **`Text`는 이력째 보낸다.** 푼 글자를 보내면 받는 쪽이 자기 언어로 다시 풀 수 없다. 내용은 리플렉션 codec이 쓰는 wire `Text`(18, `<Serialization/TextWire.h>`)와 같다: 잎 문구는 비어 있음·Invariant·Localized·코드 문구(키 + 원문), 조합 문구(Format·Integer)는 `WriteTextHistory`의 byte다(Localization 4.9절 "LZ7 구현 규칙").
  - 상한은 이력 전체의 byte 수다. 상한을 넘거나 쓰기가 Unsupported인 메타데이터 문구면 권한 측이 그 필드를 보내지 않고 개발 빌드에서 필드 이름과 함께 경고한다. 문구를 자르거나 푼 글자로 바꿔 보내지 않는다.
  - 수신 측은 상한을 먼저 보고 `CheckTextHistory`로 검사한 뒤 만든다. 문법 위반(CorruptData)과 한도 초과(CapacityExceeded)는 위반이다(2.8절).
  - 상대 빌드에 없는 코드 문구 키는 위반이 아니다. 함께 온 원문을 보인다. 이때 "빠진 키" 알림 기록을 쓰지 않는 읽기 `<Localization/ReceivedText.h>`를 쓴다(6.16절) — 상대가 지어낸 키로 기록 1,024개가 차면 진짜 빠진 키가 가려진다.
  - 변경 판정은 이력 byte의 비교다(6.16절). `Text::IsIdentical`과 같은 답이다.
- 양자화한 결과가 이전과 같으면 변경으로 치지 않는다(6.5절). 정밀도보다 작은 떨림은 대역을 쓰지 않는다.
- **`Predicted` 필드는 예측 정밀도로 저장한다.** `NetPrecision`이 있는 벡터는 1/1024 단위(지정한 값이 더 작으면 그 값), 회전은 성분 20 bit(`Rotator`는 그대로), 그 밖의 실수·벡터는 그대로 둔다. 양쪽이 스텝 끝마다 이 정밀도로 맞추고 이어 가므로(9.4절) 정밀도가 거칠면 느린 움직임이 반올림에 먹힌다(1 cm 단위라면 60 Hz에서 초속 30 cm 아래의 이동이 매 tick 0이 된다). wire는 받는 연결에 따라 다르다: 조종 연결에는 예측 정밀도 그대로, 그 밖의 연결에는 필드에 지정한 방식으로 다시 줄여서 쓴다.
- 사용자 타입은 `NetSerializer` 특수화로 직렬화기를 더한다(양자화 상태 타입, 양자화·역양자화, 쓰기·읽기, 같음 비교, 선택적으로 delta 쓰기·읽기). 손으로 쓴 직렬화는 이 한 가지 모양뿐이다.

## 6.4 변경 통지

**변경은 쓰는 쪽이 알린다. 값 비교로 찾는 경로는 없다(NWD4).**

- setter가 있는 `Replicated` 필드는 생성 setter(`ROCKS_SETTER` — [변경 통지](../ChangeNotification.ko.md) 3.2절)로 쓴다. setter의 "비교 → 대입 → 반영 → 통지" 끝에 복제 dirty 표시가 더해진다. 리플렉션 쓰기·편집 쓰기·Sparks host 쓰기도 setter를 거친다(CN-D14).
- setter를 둘 수 없는 필드(Registry 참조 필드 — `ObjectRef`·`ObjectRefArray`·`ObjectRefMap`·`StructRefArray`)와 setter를 달지 않은 `Replicated` 필드는 변경 통지의 중앙 쓰기 지점(CN-D10 — Registry 참조 API, 리플렉션·경로 쓰기)이 복제 dirty를 세운다. setter 끝과 이 지점 양쪽에 hook을 요청한다(11.5절).
- 위 경로를 거치지 않고 클래스 안에서 직접 대입한 경우와 컨테이너를 제자리에서 고친 경우는 `MarkNetDirty(필드)`를 부른다(생성 매크로 `ROCKS_NET_DIRTY(field)`). 컨테이너 표준 타입(6.12절)은 연산이 스스로 표시한다.
- Sparks는 `@net` 필드에 쓰는 자리마다 컴파일러가 표시를 넣는다.
- dirty 표시의 빠른 경로: 객체 hot 레코드의 `netWatched` bit 검사(꺼져 있으면 끝) → handle → 저장소 칸 배열 → chunk의 dirty 객체 bit와 그 객체의 필드 dirty mask에 OR. 잠금이 없고 게임 스레드에서만 부른다.
- worker에서 많은 객체를 고치는 시스템(군중·대량 이동)은 `NetDirtyBatch`(worker별 목록)에 모았다가 `NetSend` 단계 첫머리에 합친다.
- 권한이 없는 쪽의 쓰기는 dirty를 세우지 않는다. `Predicted`가 아닌 복제 필드를 클라이언트가 쓰면 개발 빌드에서 경고한다(다음 복제로 덮인다).
- 위치: Actor의 월드 transform이 바뀌면 씬의 transform 변경 전파가 복제 dirty와 공간 dirty를 함께 세운다. 권한 측 이동 코드는 따로 할 일이 없다.
- 클라이언트가 받은 값을 객체에 쓰는 경로는 7.11절이 정한다(setter의 검증과 dirty 표시를 거치지 않는다).

**놓친 통지 찾기**(개발 도구, 10.11절): `net.debug.verify_dirty N`을 켜면 tick마다 등록 객체의 1/N을 돌아가며 다시 양자화해서 상태 저장소와 비교한다. dirty 표시 없이 값이 달라진 필드를 찾으면 타입·필드·객체와 함께 오류를 낸다(같은 타입의 같은 필드는 한 번, 횟수는 `net.repl.missed_dirty`가 센다). 이 검사는 복제를 구동하지 않고 진단만 한다. 값도 dirty도 바꾸지 않는다.

## 6.5 상태 저장소

`NetStateStore`는 복제 객체의 양자화 상태를 게임 객체 밖에 둔 것이다.

- schema마다 chunk 목록을 둔다. chunk 하나는 객체 64개분의 배열 묶음이다:
  - 양자화 상태 `stateSize × 64`
  - 필드별 **변경 순번** `uint32 × fieldCount × 64` — 그 필드의 양자화 값이 마지막으로 바뀐 복제 순번(2.5절). 0은 "쿠킹된 값 그대로"다
  - 객체별: 필드 dirty mask, 상태 변경 순번(필드 변경 순번의 최댓값), 생성 순번, flag
- 가변 길이 값(문자열·컨테이너)은 chunk 밖 블록에 두고 상태에는 handle을 둔다.
- 등록부는 `NetObjectId` index → (schema, chunk, 칸)을 안다.

`NetSend` 단계의 **양자화 패스**(7.9절 2단계):

1. dirty bitmap에서 객체를 모아 chunk별로 묶는다.
2. chunk 단위 작업으로 병렬 실행: 객체의 dirty 필드만 게임 객체에서 읽어 양자화하고, 이전 양자화 값과 다르면 값을 바꾸고 그 필드의 변경 순번을 이번 패스의 순번으로 쓴다. 같으면 건너뛴다.
3. 객체의 필드 dirty mask를 지우고, 하나라도 바뀐 객체는 "이번 패스에 바뀐 객체" 목록에 넣는다.

- 이 구간에는 게임 스레드가 게임 객체를 바꾸지 않는다(2.4절). 연결 작업은 이후 저장소만 읽는다.
- **연결이 무엇을 보내야 하는지는 변경 순번으로 정한다.** 연결은 범위 안 객체마다 "여기까지 보냈다"(`sentRev`)와 "여기까지 확정됐다"(`ackedRev`)를 갖고, 보낼 필드는 `변경 순번 > sentRev`인 것이다(7.10절). 연결별·객체별 변경 mask 사본이 없다. 순번은 송신 패스마다 오르므로 일시정지 중이거나 고정 스텝이 없는 frame에 바뀐 값도 다음 패스의 순번을 받아 나간다.
- 메모리(11.4절 규모 목표 기준 추정): 객체 10만 × (상태 평균 64 byte + 필드 평균 16개 × 4 byte + 머리 24 byte) ≈ 15 MB. 연결 수와 무관하다. 연결마다 드는 것은 범위 bitmap, 객체 레코드(7.5절), 송신 기록(3.4절)으로 연결당 0.3–0.5 MiB다.
- 클라이언트도 같은 저장소를 둔다. 받은 값의 양자화 상태를 보관하고(delta 기준, 보간 입력, desync 검사), 거기서 게임 객체로 역양자화한다.

## 6.6 생성과 파괴

연결마다 객체의 상태는 `없음 → 생성 전송 중 → 있음 → 파괴 전송 중 → 없음`이다. `keepWhenOutOfScope` 객체는 `있음 ⇄ 멈춤`을 오간다.

- **생성 레코드**: `NetObjectId`(index + generation), schema 번호, 만들 것(타입 토큰 또는 prefab 에셋 토큰), 부모·붙은 대상(있으면), 소유 연결 여부, 역할(6.14절), 전체 초기 상태(`InitialOnly` 필드 포함), 기본 subobject의 초기 상태.
- 생성은 상태처럼 다룬다: 레코드가 실린 패킷이 손실되면 다시 싣고, 확정되면 "있음"이 된다. 확정 전에는 그 객체의 갱신 레코드를 보내지 않는다(생성 레코드가 늘 최신 전체 상태를 싣는다).
- 받는 쪽은 생성을 멱등으로 처리한다: 같은 index·generation의 생성 레코드가 다시 오면 spawn하지 않고 전체 상태 갱신으로 적용한다(손실로 판정된 패킷과 다시 보낸 패킷이 둘 다 도착한 경우). generation이 다르면 옛 객체를 파괴하고 새로 만든다(`net.repl.create_replaced` — 정상 흐름에서는 나지 않는다).
- **생성 전송 중에 권한 측에서 파괴되면**: 생성 레코드가 한 번이라도 나갔으면 "파괴 전송 중"으로 넘어가 파괴 레코드를 확정될 때까지 보낸다(나간 생성이 도착했을 수 있다). 한 번도 나가지 않았으면 바로 "없음"이다.
- 순서: 부모가 자식보다 먼저다. 한 패킷 안에서도, 패킷 사이에서도 부모가 "있음"이 아니면 자식의 생성을 싣지 않는다.
- 클라이언트 처리: 지연 spawn → 초기 상태 적용 → spawn 완료 → 초기 통지 → (World가 BeginPlay를 지났으면) BeginPlay. **초기 통지**는 기본값과 다른 필드의 `OnReplicated`만 부른다(UE와 같은 순서다 — `EN/Private/DataChannel.cpp:3518, 3537`). 반영 hook과 변경 통지는 내지 않는다: 값이 spawn 완료 전에 들어가 있어 컴포넌트가 그 값으로 초기화되고, 새 객체에는 구독자가 없다. Sparks의 `Changed`도 그래서 초기 상태에는 가지 않는다(Sparks 14.3절). 정확한 자리는 7.11절 3단계다.
- **파괴 레코드**: index, 사유(`Destroyed`·`OutOfScope`). 확정될 때까지 다시 싣는다. 받는 쪽은 모르는 index의 파괴 레코드를 무시한다(멱등 — 생성이 끝내 도착하지 않았거나 파괴가 두 번 온 경우. `net.repl.destroy_unknown`). 파괴 레코드는 길이가 고정이라 대상을 몰라도 건너뛸 수 있다.
  - `Destroyed`: 클라이언트도 파괴한다.
  - `OutOfScope`: 동적 객체는 클라이언트에서 지운다. `keepWhenOutOfScope`(레벨 배치 객체 포함)면 이 레코드를 보내지 않는다. 클라이언트 객체는 마지막 상태로 남고, 서버는 그 연결의 객체 레코드를 지우지 않고 **멈춤** 상태로 둔다(`sentRev`·`ackedRev`·객체 흐름 순번 유지). 다시 범위에 들면 생성 레코드 없이 그 사이의 변경만 보낸다. 멈춤 중에 서버에서 파괴되면 범위와 무관하게 `Destroyed` 레코드를 보낸다(클라이언트에 주인 없는 객체가 남지 않게).
- `StopReplication(keepOnClients)`: 권한 측이 복제를 끊는다. `keepOnClients`면 클라이언트 객체는 남고 갱신만 끊긴다(UE `TearOff`). 남은 객체의 역할은 `Observing` 그대로이고 `IsNetDetached()`가 참이다. `HasAuthority()`는 거짓이다(6.14절 — UE와 다르다). 클라이언트가 그 객체에서 할 뒷정리는 `OnNetDetached` hook에 쓴다.
- **에셋 대기**(클라이언트): 생성 레코드가 가리키는 에셋(prefab처럼 spawn에 필요한 것)이 아직 로드되지 않았으면 비동기 로드를 걸고 그 객체를 "에셋 대기"로 둔다. schema는 정적 표에 있으므로 그 객체의 레코드는 계속 읽을 수 있다. 그동안 상태는 저장소에만 쌓고, 붙어 온 RPC는 객체별 대기열(상한 32개 — 넘으면 비신뢰부터 버린다)에 둔다. 로드가 끝나면 다음 `NetReceive`에서 그 frame에 생긴 객체와 같은 틀로 처리한다(7.11절 3단계): 지연 spawn → 저장소의 최신 상태 쓰기 → spawn 완료 → 초기 통지 → BeginPlay → 대기 RPC 실행(쌓인 상태 전체가 초기 적용이다). `net.repl.asset_wait_warn`(기본 5 s)을 넘기면 에셋 이름과 함께 경고하고 계속 기다린다(`net.repl.asset_waiting`). 로드가 실패하면 오류를 남기고, 그 객체를 만들지 않은 채 레코드만 읽어서 버린다.
- 큰 초기 상태는 3.7절의 길로 간다.

## 6.7 subobject

- 루트 객체의 컴포넌트와 소유 객체 중 복제 필드나 RPC가 있는 것이 subobject다. 루트의 레코드 안에 하위 레코드로 실린다(subobject 번호 + 필드들).
- 기본 subobject(archetype·prefab에 있던 것)는 양쪽이 같은 순서로 갖고 있으므로 번호로 바로 묶는다. 순서는 archetype의 안정 순서다(schema 해시에 포함).
- 실행 중 더한 subobject는 루트 레코드 안의 하위 생성 레코드(번호, schema, 타입 토큰, 초기 상태)로 만든다. 뺀 것은 하위 파괴 레코드다.
- 상태 저장소에서는 subobject도 자기 schema의 chunk에 칸을 갖고 루트가 목록을 든다. dirty는 루트로 전파된다(루트가 "바뀐 객체" 목록에 든다).
- 붙은 Actor(attachment)는 subobject가 아니라 별도 루트다. 부모 참조와 상대 transform을 복제하고, 관심 격자에서는 부모를 따라간다(7.2절).

## 6.8 소유

- 루트 객체는 소유 연결을 0개 또는 1개 갖는다. Actor의 Owner 사슬을 따라 올라가 PlayerController에 닿으면 그 연결이 소유자다(UE와 같다). `SetOwner`가 바뀌면 등록부가 소유 연결을 다시 계산한다.
- 소유는 조건(6.10절), 서버 RPC 허용(8.2절), 필터(`OwnerOnly` — PlayerController), 우선순위 가산(7.6절)에 쓰인다.
- 소유가 바뀌면 옛 소유 연결과 새 소유 연결에서 그 객체의 보이는 필드가 달라진다. 6.10절의 "보이는 필드가 바뀔 때" 규칙을 따르고 역할 레코드(6.14절)를 함께 보낸다.

## 6.9 참조와 토큰

- **객체 참조 필드**: 대상이 복제 객체면 `NetObjectId`(index + generation), 에셋이면 에셋 토큰, 없으면 null bit다. 복제되지도 않고 에셋도 아닌 객체는 참조로 보낼 수 없다(null로 가고 개발 빌드 경고).
- 받는 쪽에 대상이 아직 없으면(범위 밖, 생성 전) 필드는 null로 두고 **미해결 참조**로 기억한다. 같은 index와 generation의 객체가 생기면 필드를 채우고 그 필드의 통지를 다시 낸다(7.11절 3단계의 5, 적용 종류 `Update`). 대상이 범위를 벗어나면 null이 된다(약한 참조 의미).
- **토큰 테이블**: 이름·태그·에셋 경로·타입 이름을 번호로 바꾼다.
  - 정적 토큰: 쿠킹이 만든 표(복제 타입 — 안정 타입 ID로, 쿠킹된 에셋, 태그 사전). 양쪽이 같고 해시를 접속 때 확인한다. **표는 쿠킹 대상(클라이언트·서버)과 무관한 입력으로 만든다**: 빌드별 본문 제거(8.6절)와 대상별 에셋 제외를 적용하기 전의 목록이다. 대상마다 따로 만들면 서버만 쓰는 에셋이 빠진 클라이언트 표가 서버 표와 달라져 정상 빌드끼리 `ContentMismatch`가 된다. 표에 항목이 있다고 그 에셋이 그 패키지에 실리는 것은 아니다. **그 패키지에 실리지 않는 에셋의 항목은 경로 문자열 대신 경로 해시(BLAKE3 앞 16 byte)만 둔다.** 번호 매김과 manifest 해시는 경로 해시로 계산하므로 양쪽 표의 번호가 같고, 클라이언트 패키지에 서버 전용 에셋의 이름이 실리지 않는다(8.6절의 목적과 같다). 입력은 프로젝트가 쿠킹하는 전체(모든 플랫폼과 추가 콘텐츠의 합집합)다. 추가 콘텐츠별로 표를 나누는 것은 쿠킹 쪽 설계에서 정한다(11.5절). 받은 에셋 토큰이 자기 패키지에 없는 에셋이면 null로 두고 센다(`net.repl.token_unresolved`, 개발 빌드 경고).
  - 동적 토큰: 실행 중 처음 쓰이는 문자열. 권한 측이 번호를 매기고, 그 번호를 쓰는 패킷에 정의(`Tokens` frame)를 함께 싣는다. 정의가 확정될 때까지 그 번호를 쓰는 패킷마다 다시 싣는다. 정의는 패킷의 끝에 쓰고(레코드를 쓰면서 모은다. 레코드를 쓸 때 그 레코드가 새로 요구하는 정의의 자리를 함께 예약한다) 받는 쪽은 그 패킷의 `Tokens` frame을 다른 frame보다 먼저 적용한다. 클라이언트 → 서버 방향은 동적 토큰을 만들 수 없다(문자열을 그대로 보낸다. 서버 메모리를 클라이언트가 늘리지 못하게).
  - 표가 상한(`net.repl.max_tokens`)에 닿으면 새 문자열은 토큰 없이 문자열 그대로 싣는다(토큰 자리 앞의 1 bit가 번호인지 문자열인지를 가른다. `net.repl.tokens_full`). 표는 월드 전환 때 비운다.
  - 통계: 테이블 크기, 정의 전송 byte, 미해결 참조 수.

## 6.10 조건과 그룹

필드가 어느 연결에 가는지를 정한다. 객체가 어느 연결의 범위에 드는지는 7장이다.

| 조건 | 가는 연결 | UE 대응 |
| --- | --- | --- |
| (없음) | 범위에 든 모든 연결 | `COND_None` |
| `OwnerOnly` | 소유 연결 | `COND_OwnerOnly`·`COND_AutonomousOnly` |
| `SkipOwner` | 소유 연결 말고 전부 | `COND_SkipOwner`·`COND_SimulatedOnly` |
| `InitialOnly` | 생성 레코드에만 실린다 | `COND_InitialOnly` |
| `NetGroup = 이름` | 그 그룹에 든 연결 | `COND_NetGroup` |

- 조건 평가는 mask 연산이다: `보낼 필드 = 바뀐 필드 & 연결 종류 mask(소유자·비소유자) & ~(들지 않은 그룹의 mask 합)`. schema가 mask를 미리 갖고 있다.
- **필드 문**(UE `COND_Custom`·`COND_Dynamic` 대응): 권한 측이 객체의 필드 하나를 실행 중 켜고 끈다(`SetFieldReplicated(객체, 필드, bool)`). 꺼진 필드는 변경 순번을 올리지 않는다. 켤 때 그 필드의 변경 순번을 지금 순번으로 찍는다(꺼진 동안 바뀐 값이 다음 송신에 나간다).
- **복제 그룹**(`NetGroup`): 이름으로 만들고 연결을 넣고 뺀다(팀, 파티, 관전자, 기록 연결). 쓰임 둘:
  - 필드 그룹: `NetGroup = Team` 필드는 그 객체의 `Team` 그룹 인스턴스(객체가 지정 — 예: 자기 팀)에 든 연결에만 간다. schema당 필드 그룹은 8개까지다.
  - 객체 그룹: 객체를 그룹에 넣으면 그 그룹에 든 연결만 범위에 들 수 있다(7.1절의 그룹 필터).
- UE의 replay 조건 5개는 없다. 기록 연결을 그룹으로 다룬다(5.10절).
- **보이는 필드가 바뀔 때**(소유 변경, 필드 그룹 가입·탈퇴): 그 (연결, 객체)의 `sentRev`·`ackedRev`를 0으로 되돌린다. 다음 레코드가 그 연결에 보이는 필드 가운데 변경 순번이 0보다 큰 것을 모두 싣는다. 새로 보이게 된 필드만 골라 보내는 장부를 연결마다 두지 않는 대신 드문 사건에서 한 번 더 보낸다. `NetDelta` 기준도 이때 없는 것으로 친다. 더는 보이지 않게 된 필드는 클라이언트에 마지막 값으로 남는다(UE와 같다).

## 6.11 조용한 객체

- 명시적 휴면 상태(UE dormancy)를 두지 않는다(NWD9). 이 구조에서 바뀌지 않는 객체의 비용은 다음뿐이기 때문이다:
  - 양자화 패스: dirty 객체만 돈다. 0.
  - 연결 작업: 연결은 "보낼 것이 있는 객체" 목록만 본다(7.6절). 바뀌지 않은 객체는 목록에 없다. 0.
  - 범위 유지: 움직이지 않는 객체는 격자 칸이 바뀌지 않는다. 연결의 시점이 칸을 옮길 때만 후보 계산에 든다.
- UE에서 휴면이 하던 "초기 상태를 다시 보내지 않기"는 변경 순번이 한다: 레벨 배치 객체의 필드가 쿠킹된 값 그대로면 변경 순번이 0이고 보낼 것이 없다.
- 게임 코드의 `FlushNetDormancy` 같은 호출이 없다. 값을 바꾸면 간다.
- 범위를 드나드는 `keepWhenOutOfScope` 객체는 멈춤 상태가 보낸 위치를 기억하므로(6.6절) 다시 들어올 때 전체 상태를 다시 받지 않는다.

## 6.12 표준 복제 타입

| 타입 | 동작 | 참고 |
| --- | --- | --- |
| `NetArray<T>` | 원소마다 안정 ID를 갖는다. 추가·삭제·변경을 원소 단위로 보낸다. 순서는 보장하지 않는다(정렬 키를 원소에 둔다). 빼기는 마지막 원소와 바꾼다. 원소별 `OnAdded`·`OnChanged`·`OnRemoved` | UE Fast Array |
| `NetList<T>` | 순서 있는 배열. ID가 순서대로 커지고 받는 쪽은 ID 순으로 놓는다. 뒤에 붙이기·빼기·한 칸 쓰기는 그 원소만 보낸다. 중간 삽입은 뒤 원소들이 새 ID를 받아 다시 나간다 | FishNet SyncList(연산 기록 방식은 쓰지 않는다 — 6.16절) |
| `NetMap<K, V>`·`NetSet<T>` | 키가 곧 ID다 | FishNet SyncDictionary·SyncHashSet |
| `NetTimer` | 시작 tick·길이·멈춤 여부만 복제한다. 남은 시간은 양쪽이 tick 시계로 계산한다 | FishNet SyncTimer |
| `NetStopwatch` | 시작 tick·멈춘 시점 | FishNet SyncStopwatch |
| `NetTransform` | 위치·회전·(선택) 속도·붙은 부모와 상대 transform. Actor의 `replicateTransform`이 켜지면 루트에 자동으로 붙는다 | UE ReplicatedMovement |

- 컨테이너의 변경 bit는 필드 하나지만 상태 저장소가 원소마다 변경 순번을 두어 연결마다 `sentRev` 뒤에 바뀐 원소만 보낸다. 원소 상한은 `NetMaxCount`(기본 1,024)다. 구조와 규칙은 6.16절에 있다.
- **보통 컨테이너 필드**(`Array<T>`·`Map<K, V>`·`Set<T>`에 `Replicated`를 단 것)는 필드 전체 직렬화기를 쓴다: 원소 수 + 원소들. 원소 하나만 바뀌어도 필드 전체를 다시 보낸다. `Map`·`Set`은 키의 양자화 값 순서로 정렬해서 쓴다(양쪽의 양자화 상태가 같은 byte가 되어 비교와 `checksum` 검사가 성립한다). 받는 쪽 컨테이너의 순회 순서는 그 컨테이너의 규칙을 따른다. 원소 상한의 기본은 64다(`NetMaxCount`로 바꾼다). 원소에는 필드의 `NetRange`·`NetPrecision`·`NetQuantize`·`NetBits`가 적용되고, 원소가 문자열이면 그 상한은 문자열의 기본값이다(다르게 하려면 struct 멤버로 감싼다). 필드의 최대 직렬화 크기(`NetMaxCount` × 원소 최대 bit. 토큰은 번호 크기로 센다)가 16,384 bit(2 KiB, 고정)를 넘으면 schema 생성이 오류를 낸다(상한을 줄이거나 위 표의 타입을 쓴다). 여러 필드가 함께 바뀌어 레코드가 패킷을 넘으면 3.7절의 길로 간다. 제자리에서 고친 뒤에는 `ROCKS_NET_DIRTY`가 필요하다(6.4절). 작은 목록에 쓰고, 크거나 자주 바뀌는 목록은 위 표의 타입을 쓴다.
- `NetTimer`류는 값이 흐르는 동안 대역을 쓰지 않는다. 연산(시작·멈춤·재개)이 있을 때만 필드가 바뀐다.

## 6.13 초기 동기화

- 새 연결(또는 새로 범위에 든 객체)은 `sentRev = 0`에서 시작한다. 동적 객체는 생성 레코드(전체 상태)를, 레벨 배치 객체는 변경 순번이 0보다 큰 필드만 받는다.
- 한꺼번에 보내지 않고 우선순위와 예산을 그대로 따른다(7.6절). 초기 동기화 중인 연결은 `rate`의 상한을 `net.rate.initial_boost`배(기본 2 — 128,000 byte/s)로 본다.
- 순서 보장: GameState → 그 연결의 PlayerController·PlayerState → 나머지. 앞의 셋은 우선순위와 무관하게 먼저 싣는다.
- 완료 판정과 `PlayerStart`는 5.6절.

## 6.14 역할

```cpp
enum class NetRole : uint8 {
    None,          // 복제되지 않는 객체, 또는 단독 실행
    Authority,     // 상태를 정하는 쪽. 서버의 모든 복제 객체. 단독 실행의 모든 객체도 권한이 있다
    Controlling,   // 이 클라이언트가 조종하고 예측하는 객체(UE AutonomousProxy)
    Observing,     // 서버 상태를 받아 보여 주기만 하는 객체(UE SimulatedProxy)
};
```

- `HasAuthority()`(지금의 `GameplayWorldSubsystem::HasAuthority`를 객체 단위로 넓힌다): 권한 World(서버, 단독 실행)에서는 참이다. **클라이언트 World에서는 로컬 묶음만 참이다(NWD57).** 로컬 묶음은 서버에서 복제로 받은 것이 아니고, 루트 Actor와 그 component·소유 객체 어디에도 **복제 클래스**(복제 필드나 RPC가 있는 클래스 사슬)가 없는 묶음이다. 판정의 단위는 루트 Actor다: 묶음에 복제 클래스가 하나라도 있으면 Actor와 모든 component가 함께 거짓이다(복제 클래스 component 안에서 `Owner.HasAuthority()`를 물어도 자기와 같은 답이 나온다). 그래서 클라이언트 World에 있는 복제 클래스의 instance는 언제나 거짓이다: `StopReplication(keepOnClients)`로 남은 객체, 클라이언트가 로컬로 spawn한 복제 클래스 instance, 로컬 Actor에 붙인 복제 클래스 component(붙는 순간 그 Actor도 거짓이 된다)가 모두 그렇다. 뒤의 둘은 `IsNetLocal()`이 참이고 개발 빌드가 한 번 경고한다(`net.repl.local_replicated_class` — 오류로 막지는 않는다. 복제되지 않을 뿐 동작은 한다). 답이 타입 구성으로 정해지므로 권한 구역을 클래스 단위로 빼는 빌드(8.6절)와 빼지 않는 빌드의 동작이 같다. 클라이언트에서 권한 구역이 돌아야 하는 로컬 객체(미리보기, 연출)는 복제 클래스가 섞이지 않은 묶음으로 만든다.
- `Controlling`은 서버가 정한다: 연결의 PlayerController가 Possess한 Pawn과, 게임이 그 연결에 조종을 맡긴 객체. 생성 레코드와 역할 변경 레코드로 알린다.
- UE의 `RemoteRole`은 두지 않는다. 서버에서 "이 객체를 조종하는 연결"은 `NetObjectRegistry::ControllerOf(객체)`로 얻는다.

## 6.15 한도

| 항목 | 기본값 | CVar |
| --- | --- | --- |
| 복제 객체 수(루트 + subobject) | 131,072 | `net.repl.max_objects`(세션 시작 때 고정. bitmap 크기가 여기서 나온다) |
| schema당 필드 | 256 | 고정 |
| 루트당 subobject | 255 | 고정 |
| 복제 그룹 | 4,096 | `net.repl.max_groups` |
| 문자열 필드 | 1,024 byte | 필드별 `NetMaxCount` |
| 컨테이너에 든 문자열 하나 | 1,024 byte | 필드별 `NetMaxElementBytes` |
| 컨테이너 원소 | 보통 컨테이너 64, 원소 단위 delta 타입(6.12절) 1,024 | 필드별 `NetMaxCount` |
| 동적 토큰 | 65,536 | `net.repl.max_tokens` |

한도에 닿으면 등록·추가가 실패하고(`CapacityExceeded`) 로그와 카운터에 남는다. 조용히 다른 동작으로 바꾸지 않는다.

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
- 값의 최대 bit 수는 참조를 48 bit(`NetMaxReferenceBits`)로 센다. codec은 번호로 실을 때 이 안에 들어야 한다. 토큰 표가 차서 글자를 싣는 예외는 넘을 수 있으므로 패킷 조립은 최대 bit 수를 절대 상한으로 쓰지 않는다. 16,384 bit 상한은 원소가 하나뿐인 `Optional`에는 걸지 않는다.
- 읽기가 실패하면 할당 실패여도 reader는 실패 상태가 된다. 값 중간에 멈췄으므로 뒤 필드를 읽을 수 없다.
- 객체 참조·이름·에셋·클래스의 상태는 이 프로세스의 값(핸들, `Name`, ID — 객체 참조는 NW6c에서 `NetObjectId`로 바꾼다, 6.17절)이고, wire로 바꾸는 것은 `NetReferenceCodec`이 한다. 토큰 표와 객체 번호는 NW6에서 생기므로 그 구현도 NW6이다. NW5는 인터페이스와 시험용 구현만 둔다.
- `Text`는 6.3절의 wire byte로 상태에 두고 byte로 비교한다. 같은 이력은 같은 byte다.
- 해시의 정규 표현은 little-endian byte 열이다: 형식 번호, 타입 ID, 필드마다 (필드 ID, 직렬화기 번호, 종류·대상 타입 ID, 범위·정밀도의 비트, 방식, bit 수, 상한, 조건, 그룹 이름, `Predicted`, `NetSplit`). struct는 멤버를 같은 방식으로 잇는다.

**등록된 타입에서 schema 만들기**(NW5b).

- `FieldSchema::net`은 클래스 필드에서는 `Replicated`일 때만, struct 멤버에서는 `Net…` 지정자가 하나라도 있을 때만 null이 아니다. 별도의 필드 flag는 두지 않는다. 등록은 이 블록을 깊게 복사하고 상속 필드가 기반의 블록과 다르면 TypeMismatch다.
- 필드 번호의 "선언 순서"는 `FieldNetMeta::order`(선언한 클래스 안에서 `Replicated` 필드의 순서)가 준다. 필드 표는 안정 ID 순이라 순서를 따로 싣는다. 기반이 앞이라는 것은 기반 사슬의 어느 schema에 처음 나오는지로 정한다. 통지 순서(7.11절)가 소스의 선언 순서로 읽히게 하려는 것이다.
- 번호는 등록이 계산해 둔다: `TypeLease::NetFieldCount()`·`NetFieldIndex(id)`·`NetFieldAt(번호)`(`Notify` 번호와 같은 방식). 변경 표시(NW5c)와 schema가 같은 번호를 쓴다.
- struct 멤버는 struct schema의 표 순서(안정 ID 순)로 펼친다. 멤버 순서는 통지에 보이지 않는다.
- 컨테이너 연산은 `RuntimeFieldOps::container`·`RuntimeStructFieldOps::container`로 싣는다. 생성 코드가 `Replicated` 필드와 모든 struct 컨테이너 멤버에 채운다. Registry 컨테이너(`ObjectRefArray`·`ObjectRefMap`·`StructRefArray`)와 강한 참조는 Registry를 거쳐 써야 하므로 NW6에서 더한다. 그전까지는 schema 만들기가 Unsupported다.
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
| RMC3504 | `OnReplicated` 함수의 모양. 이전 값을 값으로 받는 모양은 복사할 수 있는 타입에만 쓴다(`String`·컨테이너는 `const T&`) |
| RMC3505 | 클래스의 복제 필드 수(기반 포함)가 256을 넘음, 그룹이 8개를 넘음 |
| RMC3506 | `NetArray`·`NetList`·`NetMap`·`NetSet`의 자리: `Replicated` 클래스 필드에만 쓴다. struct 멤버와 `Replicated`가 없는 필드는 거부한다(중첩과 강한 참조 원소는 보통 컨테이너의 오류 그대로다 — RMC2304·2305) |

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
- `NetStateCapture`는 권한 쪽이다: `NetDirtySink`를 구현해 표시를 저장소의 dirty로 옮기고, `Capture(순번)`이 dirty 객체의 필드를 양자화한다. 객체를 등록하면 모든 필드가 dirty이고, 첫 패스에서는 값이 schema의 처음 상태와 같아도 바뀐 것으로 친다(받는 쪽 객체의 기본값은 그 상태와 다를 수 있다). 레벨에 배치된 객체는 `Baseline`으로 등록한다: 그 자리에서 양자화해 순번 0(쿠킹된 값 그대로)으로 둔다.
- dirty를 mask로 두는 단위는 schema 필드다. `NetSplit` 필드 하나를 표시하면 그 멤버 전부가 dirty다.
- 패스의 순번은 부를 때마다 커야 한다. 0은 쓰지 않는다. 결과는 바뀐 객체 목록(chunk 순서)과 계수다.
- 한 필드의 양자화가 실패하면 이전 상태가 남는다. 할당 실패면 dirty를 남겨 다음 패스에 다시 하고(새 객체는 모든 필드를 담은 패스에서 생긴 것으로 친다), 그 밖(상한 초과 등)은 값이 다시 바뀔 때까지 두고 센다(`net.quantize.rejected`).
- 파괴 요청됐지만 아직 해제하지 않은 객체는 양자화하지 않는다(마지막 상태가 남는다).
- 빈 pool은 `ReleaseEmptyPools`가 놓는다. pool이 schema를, schema가 타입 lease를 쥐므로 모듈을 내리기 전에 부른다.
- 타입 revision이 바뀐 객체는 새 schema의 칸으로 옮기고 새로 생긴 객체처럼 다룬다(모든 필드가 다음 패스에서 바뀐 것이 된다). 새 schema를 만들 수 없으면 등록을 풀고 오류를 남긴다. 객체 안 필드의 복제 지정자가 다른 판으로 바꾸는 것은 Registry가 `TypeMismatch`로 거절하므로, 복제 번호가 달라지는 것은 객체 밖 필드(Sparks)를 복제하는 NW15부터다.
- 계수: `net.repl.objects`(gauge), `net.repl.dirty_objects`, `net.repl.quantized`(양자화한 필드), `net.repl.unchanged_after_quantize`.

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
- 묘비가 상한 max(16, 원소 수)를 넘으면 새 것부터 상한의 절반만 남기고 바닥 순번을 버린 것 가운데 가장 큰 순번으로 올린다. 같은 순번의 묘비는 함께 버린다. 그래서 한꺼번에 비운 컨테이너는 묘비 없이 빈 전체로 나간다.
- `NetSchema::WriteSince(필드, 상태, since)`: 앞 bit가 전체와 delta를 가른다. `since`가 0이거나 바닥 순번보다 작으면 전체, 아니면 순번이 `since`보다 큰 원소와 묘비만 싣는다. 실을 원소와 묘비를 더한 수가 전체 원소 수보다 적을 때만 delta를 쓴다. 두 번 써 보지 않고 정하며, 필드의 최대 bit 수가 전체의 최대에 지운 키의 수 하나를 더한 것으로 묶인다. 보통 형식에는 `Write`와 같은 bit이다.
- delta는 원소를 통째로 싣고 여러 번 적용해도 결과가 같다. 모르는 키의 묘비는 무시한다. 그래서 FishNet식 연산 순번과, 공백을 봤을 때 전체를 다시 달라는 요청이 필요 없다. 잃은 레코드는 `sentRev`를 되돌리는 보통 규칙(6.5·7.9절)이 다시 보낸다.
- 받은 원소 수가 상한을 넘거나 키 순서가 틀리면 CorruptData다. 한 키가 바뀐 원소와 지운 키에 함께 있어도 같다. 이쪽에 없는 에셋·클래스 키는 모두 null이 되어 겹치므로 순서와 겹침을 위반으로 보지 않는다(내용이 다른 빌드는 접속할 때 막는다 — 5.2절).
- delta를 적용한 결과가 상한을 넘는 것은 위반이 아니다. 지웠다는 앞 레코드를 잃으면 받는 쪽에 옛 원소가 남아 있고, 손실이 확정되기 전에 나간 다음 delta가 새 원소를 더하기 때문이다. 넘는 만큼 새 키를 뒤에서부터 받지 않는다. `ackedRev`은 잃은 구간을 앞지르지 않으므로(7.10절) 확정된 지점부터 다시 보낸 레코드가 상태를 맞춘다.
- 쿠킹된 값(`Baseline`)과 받는 쪽은 순번 0으로 양자화해 이력이 없다. 이력이 없으면 모든 원소의 순번이 0이다.
- 필드 자체로만 쓴다. struct 멤버이거나 `NetSplit`으로 나뉜 멤버면 schema 생성도 Unsupported다(메타 컴파일러는 RMC3506).
- 원소 하나의 상한은 16,384 bit, 필드 전체의 상한은 2,097,152 bit(256 KiB)다. 패킷을 넘는 것은 3.7절의 길로 간다.
- 원소별 `OnAdded`·`OnChanged`·`OnRemoved`는 받은 값을 객체에 쓰는 NW6(7.11절)에서 한다.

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
| NW6b | 그룹, 필드 문, 역할 레코드, `StopReplication`, 멈춤 상태, 큰 레코드(3.7절), 실행 중 더하고 빼는 subobject | `net.repl.oversize`, `checksum` |
| NW6c | 참조와 토큰: `NetReferenceCodec` 구현, `Tokens` frame, 미해결 참조, 강한 참조와 Registry 컨테이너의 연산 | 토큰·미해결 참조 통계 |
| NW6d | World 연결: `ActorReplication`, 등록·해제, 지연 spawn, 7.11절의 적용 순서와 통지, 원소별 통지, 소유 사슬, 객체 단위 `HasAuthority`(엔진 런타임 44.9절), `NetTransform` | `net.object`, `net.top`, `net.debug.verify_dirty` |
| NW6e | 레벨 배치 객체와 `LevelBlock` | block 통계 |
| NW6f | GameState·PlayerController·PlayerState·Pawn, `hasBegunPlay`로 World 시작, 초기 동기화와 `PlayerStart`, 접속 때의 콘텐츠 해시와 schema별 해시 | 접속 구간별 시간, 해시 불일치의 타입 이름 |

**나눔.** `NetServerReplication`(권한 쪽)과 `NetClientReplication`(받는 쪽)을 둔다. 세션을 모르고, 세션 쪽이 frame의 bit와 패킷 결말을 넘긴다. 객체를 만들고 없애는 일은 `NetObjectHost`(인터페이스)가 한다. `NetGame`은 World로, 시험은 Registry만으로 구현한다. 그래서 수렴 불변식 시험(11.4절)이 World 없이 돈다.

**번호.**

- slot 0은 null이다. 쓰는 index는 1부터다.
- index의 bit 폭은 `State` frame 머리에 5 bit로 싣는다. 서버의 `net.repl.max_objects`를 클라이언트가 따로 알 필요가 없다. 받는 쪽은 24를 넘는 폭을 위반으로 본다.
- schema 번호는 복제 타입을 안정 타입 ID 순으로 늘어놓은 표의 자리다. 양쪽 표가 같다는 것은 NW6f의 해시가 보장한다. 그전 단계의 시험은 같은 표를 양쪽에 준다.

**송신 기록의 회차.** 결말은 레코드를 쓴 뒤 한참 지나 온다. 그 사이에 객체가 그 연결에서 사라졌다가 다시 들어왔으면 옛 결말이 새 레코드의 상태를 바꾼다. 그래서 `NetPacketItem::id` 28 bit를 index 24 bit와 **회차** 4 bit로 나눈다. 회차가 다른 결말은 버린다. 종류는 생성·갱신·파괴·토큰 정의다.

- 회차는 앞서 보낸 레코드와 끊을 때마다 오른다: 생성 전송을 시작할 때, 파괴 전송을 시작할 때, 소유·그룹이 바뀌어 처음부터 다시 보낼 때.
- 회차 16개를 결말을 모르는 채 다 쓰면 그 객체는 옛 결말이 모두 올 때까지 그 연결에 아무것도 보내지 않는다. 한 바퀴 돌아 같은 번호가 되면 옛 결말을 구별할 수 없다. RTT 안에 소유가 열여섯 번 바뀌는 경우뿐이다.
- 연결 번호는 뺀 뒤에 다시 쓴다. 뺀 연결의 결말은 넣지 않는다.

**상태의 이동.**

- 생성과 파괴는 하나만 보내 놓고 결말을 기다린다. 손실이면 그때의 최신 상태로 다시 보낸다. 갱신은 생성이 확정된 뒤부터 겹쳐 보낸다.
- 파괴를 보내는 중에 다시 범위에 들면 확인을 기다리지 않고 생성을 보낸다. 받는 쪽은 패킷을 번호 순으로만 처리하므로, 파괴가 도착했으면 새로 만들고 사라졌으면 있던 객체에 전체 상태를 쓴다.
- 자리는 그 객체를 아는 연결이 모두 파괴를 확인한 뒤에 놓는다. 놓은 자리는 오래된 것부터 다시 쓰고 generation을 올린다. 빈 자리가 1,024개 모이기 전에는 새 자리를 먼저 쓴다. 옛 번호를 쥔 참조가 새 객체를 만나는 일이 드물어진다.
- 등록을 풀지 않고 회수됐거나 타입을 다시 읽지 못해 상태를 잃은 객체는 레코드를 쓰다가 알아챈다. 오류를 남기고 등록을 푼다.
- 송신 패스의 순번은 양자화가 중간에 실패해도 쓴 것으로 친다. 그 앞의 객체는 이미 그 순번으로 담겼으므로 되돌리면 그 변경이 나가지 않는다.

**레코드 쓰기.**

- 객체 레코드는 `State` frame 하나에 이어 쓴다. 쓰다가 넘치면 `NetBitMark`로 그 레코드만 되돌리고 frame을 닫는다. 장부에는 다 쓴 레코드만 적는다(`Track`).
- 새 객체인지는 순번보다 **`NetStateStore::Creation`을 먼저** 본다. 할당 실패로 첫 패스가 미뤄진 객체는 순번이 0이 아니면서 생성이 끝나지 않았을 수 있다. 그런 객체는 어느 연결에도 아직 싣지 않는다.
- 생성 레코드는 보이는 필드를 모두, 갱신 레코드는 `변경 순번 > sentRev`이고 보이는 필드를 싣는다. 원소 단위 컨테이너는 `WriteSince(sentRev)`로 쓴다.
- `InitialOnly` 필드는 from이 0인 레코드에 싣는다. 생성 레코드가 없는 레벨 배치 객체도 첫 레코드로 받는다.
- 한 패킷에 들어가지 않는 레코드는 NW6b가 길을 만들기 전까지 오류를 남기고 보내지 않는다(`net.repl.oversize`). 그 frame의 첫 레코드이고 `NetGuaranteedContentBytes`(1,104 byte — 본문에서 Ack·Open·Pong의 최대와 frame 머리를 뺀 것) 이상 비어 있었는데도 넘칠 때만 그렇게 본다. 실제 패킷은 거의 언제나 Ack로 시작하므로 frame 수로 판단하지 않는다. 덜 비어 있었으면 신뢰 메시지가 앞을 채운 것이므로 다음 패킷에서 다시 본다. 보내지 못한 객체가 있는 연결은 상태를 모두 확인한 것(`IsSettled`)으로 치지 않는다.
- 패킷 하나의 항목 한도(256개)에 닿으면 다음 패킷으로 이어 간다. 장부가 찼을 때만 그 송신을 끝낸다.
- 그룹 필드는 NW6b까지 아무에게도 보내지 않는다.
- 우선순위가 생기는 NW8 전에는 파괴, 필수 객체, 나머지의 순서로 싣는다. 보낼 객체의 bitmap과 멈춘 index를 셋이 따로 갖고, 저마다 멈춘 곳부터 차례로 싣는다. 같은 순서 안에서는 굶는 객체가 없다.

**상태에 두는 참조.** 양쪽의 상태가 같은 값이어야 수렴을 비교할 수 있다. 그래서 객체 참조의 상태는 이 프로세스의 handle이 아니라 `NetObjectId`다(6.16절의 "handle을 둔다"를 고친다).

- 권한 쪽은 양자화할 때 handle을 번호로 바꾼다. 대상이 살아 있지만 아직 등록되지 않았으면 null로 두고 (대상, 객체, 필드)를 기억했다가 등록되는 순간 그 필드를 표시한다. BeginPlay 순서 때문에 참조가 비는 일이 없다.
- 받는 쪽은 상태에 번호를 그대로 두고 객체에 쓸 때 handle로 바꾼다. 대상이 없으면 null을 쓰고 미해결로 기억한다. 대상이 생기면 상태를 다시 읽지 않고 그 필드만 다시 쓴다. 대상이 사라질 때도 같다.
- 약한 참조의 대상이 권한 쪽에서 파괴돼도 필드가 바뀐 것은 아니므로 번호는 남는다. 받는 쪽은 대상이 없으니 null로 보인다.

**필드 문과 원소 단위 컨테이너.** 닫힌 필드도 상태와 원소 순번은 계속 갱신한다. 닫힌 동안 들어온 연결은 그 필드를 받은 적이 없는데 `sentRev`은 앞서 있으므로, 다시 연 뒤 `WriteSince(sentRev)`로 쓰면 오래된 원소가 빠진다. 그래서 문을 열 때 그 컨테이너의 바닥 순번을 지금 순번으로 올린다. 그러면 모든 연결이 전체를 받는다. 보이는 필드가 바뀌는 다른 경우(소유, 그룹)는 `sentRev`이 0이 되므로 저절로 전체다.

**받는 쪽.**

- 레코드는 상태 저장소에 먼저 쓰고 객체에는 frame 끝에서 쓴다. 한 레코드가 실패하면 그 뒤를 버리지만, 이미 받은 레코드의 적용과 통지는 한다. 객체와 저장소가 어긋난 채 남지 않게 하려는 것이다.
- frame 끝에서 새 객체를 모두 만든 뒤 값을 쓰고, 그다음에 spawn을 끝낸다. 한 frame의 객체가 서로를 가리켜도 대상이 있다. 값을 다 쓰지 못한 객체는 spawn을 끝내지 않고 다음 수신 단계로 미룬다.
- 처음 받은 필드는 상태가 바뀌지 않았어도 객체에 쓴다. 받는 쪽 객체의 기본값이 schema의 처음 상태와 다를 수 있다.
- 받은 순번이 지난 frame보다 작으면 위반이다. index의 폭이 첫 frame과 다르거나 index가 받는 쪽의 상한(`NetClientReplicationDesc::maxObjects`, 기본 1,048,576) 이상이어도 위반이다. 상대가 보낸 번호로 이쪽 메모리를 끝없이 잡지 못하게 한다. 서버의 `net.repl.max_objects`를 이보다 키우면 받는 쪽도 함께 키운다.
- frame을 읽다가 메모리가 모자라면 `Retry`로 답한다. ACK하면 서버가 받은 것으로 알아 그 객체가 영구히 어긋난다.
- 상태에 썼는데 객체에 쓰지 못하면(할당 실패) 그 필드를 남겨 두고 다음 `NetReceive`에서 다시 쓴다(`net.repl.apply_retry`). 할당 실패가 아닌 오류(변조한 원소 ID 등)는 다시 써도 같으므로 오류를 남기고 그 값을 버린다(`net.repl.apply_rejected`).
- 만들 메모리가 없으면 그 객체를 남겨 두고 다음 `NetReceive`에서 다시 만든다. 다른 까닭으로 생성에 실패하면(타입 생성 오류, 부분의 타입이 알린 것과 다름) 오류를 남기고 레코드만 읽어 버린다. 에셋 로드 실패와 같은 길이다(6.6절).

**World 연결에서 정한 것.**

- 등록은 권한 쪽 Actor가 놀이를 시작하기 직전, 해제는 정리 직전이다. `ActorPlayObserver`는 지금 시작 뒤(`Started`)와 정리 앞(`Ending`)만 알린다. 시작 앞 알림 `Starting`을 더한다. World의 관찰자 자리는 하나이고 AI perception이 쓰고 있으므로 여럿을 받게 넓힌다.
- 클라이언트의 spawn은 `SpawnActorDeferred` → 상태 쓰기 → `FinishSpawning`이다. `SpawnParams::entityGuid`는 비워 둔다. 동적 객체는 `NetObjectId`로 충분하고, 128 bit를 객체마다 싣지 않는다.
- 레벨 배치 객체의 순서는 `World::GetEntityId`의 순서다. 쿠킹이 따로 표를 만들지 않아도 양쪽이 같은 레벨을 로드하면 같다. 개수와 ID 열의 해시를 `LevelBlock`에 실어 다르면 접속을 닫는다.
- 레벨과 셀이 들어오고 나가는 것은 `World::AddLevelListener`로 안다. 들어온 것은 `LevelChange::AdoptionFinished`(배치된 prefab을 펼치고 참조를 되살린 뒤, 새 Actor의 BeginPlay 전. 월드 스트리밍 쪽이 NW6e 전에 더한다)에서, 나가는 것은 `LevelChange::Removing`(Actor 파괴를 큐에 넣기 전)에서 다룬다. `Adopted`는 prefab을 펼치기 전이라 쓰지 않는다. World를 통째로 정리할 때는 `Removing`이 오지 않으므로 따로 비운다. 셀 번호는 `World::GetLevelStreamingCell`이다.

**시험**: 수렴 불변식(임의 연산 열 × 손실·지연·순서 바뀜·중복), 상태 기계의 모든 이동과 그때의 손실, 옛 회차의 결말, 생성 전송 중의 파괴, slot 재사용과 옛 참조, 레코드가 패킷 끝에 걸리는 모든 자리, 조건·그룹·필드 문의 조합, 서로 가리키는 객체의 도착 순서, 할당 실패, 변조한 frame(모르는 index·schema·폭), 통지의 순서.
