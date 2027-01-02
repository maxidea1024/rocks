# 6. 복제

[표지](README.ko.md)

권한 측(서버)의 객체 상태를 클라이언트로 옮기는 구조다. 어느 연결에 무엇을 언제 보낼지는 7장이 정한다.

## 6.1 복제 객체와 ID

- 복제 단위는 **루트 복제 객체**(대개 Actor)와 그에 딸린 **subobject**(컴포넌트, 소유한 객체 — 6.7절)다. 범위·우선순위·생성·파괴는 루트 단위로 정한다.
- 등록: Actor의 복제 설정이 켜져 있으면 권한 측 `BeginPlay` 앞에서 `NetObjectRegistry`에 등록되고 `EndPlay`에서 풀린다. 게임 코드가 직접 부를 일은 드물다. 시작한 뒤에 바꾸는 함수는 `Actor`에 있다(6.23절).

```cpp
ROCKS_STRUCT()
struct ActorReplication {                  // Actor::replication. 편집 가능한 설정
    bool enabled = false;                  // UE bReplicates
    NetFilterKind filter = NetFilterKind::Spatial;   // Spatial · Always · OwnerOnly · Custom (7.1절)
    float cullDistance = 15000.f;          // cm. UE NetCullDistanceSquared의 제곱근(기본 15,000)
    float priority = 1.f;                  // UE NetPriority
    uint8 minInterval = 1;                 // 송신의 평균 간격(tick, 7.19절). UE NetUpdateFrequency 대응
    bool distanceInterval = true;          // 멀면 더 드물게 보낸다(7.19절)
    Name filterName;                       // filter가 Custom일 때 등록한 필터의 이름(7.20절)
    uint32 filterData = 0;                 // 필터가 볼 값(팀 번호 등)
    bool requireLoadedCell = false;        // 그 자리의 셀을 올린 연결에만 보낸다(7.20절)
    bool replicateTransform = true;        // UE bReplicateMovement
    bool keepWhenOutOfScope = false;       // 범위를 벗어나도 클라이언트에서 지우지 않는다(레벨 배치 객체는 항상 참)
    bool createOnClients = true;           // enabled가 꺼져 있을 때만 뜻이 있다. 복제하는 Actor와 한 prefab으로
                                           // 실행 중에 만들면 클라이언트에도 만든다(6.59절의 딸린 Actor)
};
```

- `NetObjectId`는 32 bit다: slot index 24 bit + generation 8 bit. 내부 64 bit 형식의 상위 bit는 서버 식별자 자리로 비워 둔다(1.2절). wire에서 index는 `ceil(log2(net.repl.max_objects))` bit 고정 길이다(기본 17 bit). generation은 생성 레코드와 **객체 참조**(필드 값, RPC 인자, 클라이언트 → 서버 `Rpc` frame의 대상)에 싣는다. 갱신·파괴 레코드의 대상 지정은 index만 싣는다(연결별 상태 기계가 대상을 보장한다 — 6.6절).
- slot은 파괴가 그 객체를 알던 모든 연결에서 확정된 뒤에만, 가장 오래 비어 있던 것부터 다시 쓴다. 그래도 그 객체를 범위에 둔 적이 없는 연결이 옛 index를 미해결 참조로 쥐고 있을 수 있고, 클라이언트가 보낸 RPC가 날아오는 중일 수 있다. 그래서 참조는 generation을 함께 싣고, 받는 쪽은 generation이 다르면 "그 객체가 아니다"로 처리한다(참조는 미해결로 두고, RPC는 버린다 — 위반이 아니다). generation은 월드 전환에서도 0으로 돌아가지 않는다(5.5절).
- **레벨 배치 객체는 생성 레코드 없이 묶는다.** 레벨 패키지(또는 스트리밍 셀)마다 복제되는 배치 객체를 안정 ID 순으로 늘어놓는다. 쿠킹한 표는 없고, 양쪽이 레벨을 로드한 뒤 저마다 같은 순서로 만든다. 서버는 레벨을 로드하면 slot을 배정하고, 클라이언트가 그 레벨을 로드했다고 알리면(`LevelReport`) 명단의 수와 해시를 견준 뒤 `LevelBlock`(번호의 구간, 이미 끝난 객체)을 제어 흐름으로 보낸다. 클라이언트는 자기가 로드한 객체를 같은 순서로 묶고 끝난 것은 없애거나 놓는다. 정확한 규칙은 6.49–6.60절이다.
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
| `NetQuantize = "Full" \| "Direction" \| "Scale"` | 타입별 방식 선택(6.3절) | 타입별 NetSerializer |
| `NetBits = N` | 회전 성분(4–20)과 방향 성분(4–20)의 bit 수 | 없음 |
| `Predicted` | 예측 대상 필드(9.4절). 예측 정밀도로 저장한다(6.3절) | NetworkPrediction sync state |
| `NetAtViewTime` | 서버만 옮기는 객체의 화면과 시각을 맞춰야 하는 필드(발사 중, 자세). 새 값을 실은 tick을 화면에 보일 때 객체에 쓰고 `OnReplicated`도 그때 부른다(9.25절). `InitialOnly`와 함께 쓸 수 없다 | 없음 |
| `NetMaxCount = N` | 컨테이너의 원소 수, 문자열의 byte 수 상한 | 없음 |
| `NetMaxElementBytes = N` | 컨테이너에 든 문자열 하나(`Map`의 키 포함)의 byte 상한 | 없음 |
| `NetSplit` | struct 필드의 멤버마다 변경 bit를 준다 | 없음(UE는 멤버 단위 비교) |
| `NetDelta` | struct 필드를 통째로 적용하되 상대가 이미 가진 멤버는 싣지 않는다(7.72절, NW10) | 없음 |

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
- 양자화 상태 크기, 필드 수, `NetDelta` 필드의 단위(7.72절).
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
| enum | 선언한 값을 작은 것부터 센 순번(값의 수에 드는 bit, 7.71절). flag 묶음은 선언한 bit의 합까지의 범위. 선언하지 않은 값은 받지 않는다 | |
| `float`·`double` | 그대로(32·64 bit) | `NetRange` + `NetPrecision`이면 고정 소수, `NetPrecision`만 있으면 그 단위 정수의 가변 길이 |
| `Vec3`·`Vec3d` | 그대로(성분마다 32·64 bit) | `NetPrecision = 1`(위치·속도의 권장값 — 1 cm, 1 cm/s)이면 성분마다 그 단위 정수의 가변 길이. `NetQuantize = Direction`이면 octahedral 2 × 12 bit(`NetBits`로 바꾼다). `NetQuantize = Scale`이면 모두 1일 때 1 bit(6.28절) |
| `Quat`·`Quatd` | smallest-three, 성분 10 bit(33 bit). 수직축으로만 도는 회전은 12 bit(7.76절) | `NetBits`(4–20), `NetQuantize = Full` |
| `Rotator` | 축마다 16 bit(0인 축은 1 bit) | `NetQuantize = Full` |
| `Transform` | 멤버마다 위 규칙(회전 12·33 bit, 위치·크기 그대로). 필드의 `NetPrecision`은 위치에, `NetBits`는 회전에 적용한다 | |
| 그 밖의 struct | 멤버를 선언 순서로 펼친다 | 멤버의 지정자 |
| 객체 참조 | `NetObjectId`와 부분 번호(6.9절) | |
| `Name`·태그 | 토큰 | |
| `String` | 길이 + UTF-8. 기본 상한 1,024 byte | `NetMaxCount` |
| `Text` | 푼 글자가 아니라 이력(아래). 기본 상한 1,024 byte | `NetMaxCount` |
| 컨테이너 | 6.12절 | |

- **벡터는 지정하지 않으면 줄이지 않는다**(NWD63). 1 cm 단위를 기본으로 하면 크기·정규화된 방향·색처럼 1보다 작은 값이 뜻인 `Vec3`가 조용히 0이나 1이 된다. 위치·속도는 `NetPrecision = 1`을 달고, 표준 타입 `NetTransform`은 스스로 0.1 cm를 쓴다(NWD73). `net.schema`는 필드마다 최대 bit 수를 보여 주고, 줄이지 않은 벡터에 표시를 단다.
- 유한하지 않은 실수(무한대·NaN)는 어느 방식에서도 보내지 않는다. 권한 측은 0(무한대는 가장 큰 유한 값, 범위에 0이 없으면 가까운 끝)으로 자르고, 받는 쪽은 위반으로 본다. -0은 0으로 싣는다.
- **되돌린 값을 다시 양자화하면 같은 상태다.** 예측은 매 스텝 상태로 되돌린 값에서 이어 가므로(9.4절), 이것이 깨지면 멈춘 객체가 계속 바뀐 것으로 보인다. 크기가 같은 성분이 있는 회전(90° 회전 등)은 표기가 둘 이상이라 하나로 모은다. 방향은 정팔면체 바깥 변의 두 점을 하나로 모으고 다른 쪽은 위반이다.
- 회전은 `NetQuantize = Full`이어도 단위 quaternion이다. 권한 측은 정규화하고(안 되면 항등 회전), 받는 쪽은 길이가 1에서 벗어난 값을 위반으로 본다.
- `Predicted`와 `NetRange`를 함께 쓰면 상태에는 줄이지 않고 담지만 범위는 똑같이 지킨다. `float` 필드의 끝은 그 값을 `float`로 반올림한 값까지다(`0.1f`는 0.1보다 크다).
- 새 상태는 `NetSchema::InitializeState`가 채운다: 0, 항등 회전, +X 방향, 크기 1, 첫 열거자, 빈 문자열·컨테이너, 0이 범위에 없으면 가까운 끝. 한 번도 양자화하지 못한 필드를 실어도 받는 쪽이 위반으로 보지 않는다.
- 상한을 넘은 `String`·`Text`·컨테이너는 자르지 않는다. 그 필드의 양자화가 `CapacityExceeded`로 실패하고 상태는 이전 값에 머문다(`net.quantize.rejected`, 개발 빌드 경고).
- 범위를 벗어난 값을 권한 측이 쓰면 범위로 자르고 개발 빌드에서 경고한다(`net.quantize.clamped`). 수신 측은 범위 밖 bit 패턴을 위반으로 처리한다(2.8절).
- **`Text`는 이력째 보낸다.** 푼 글자를 보내면 받는 쪽이 자기 언어로 다시 풀 수 없다. 내용은 리플렉션 codec이 쓰는 wire `Text`(18, `<Serialization/TextWire.h>`)와 같다: 잎 문구는 비어 있음·Invariant·Localized·코드 문구(키 + 원문), 조합 문구(Format·숫자·대소문자 이력)는 `WriteTextHistory`의 byte다(Localization 4.9절 "LZ7 구현 규칙").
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
- 권한이 없는 쪽의 쓰기는 dirty를 세우지 않는다. `Predicted`가 아닌 복제 필드를 클라이언트가 쓰는 것은 `net.debug.warn_client_write`가 찾는다(6.45절).
- 위치: 루트의 배치(상대 값·부모·socket·절대 플래그)를 쓰는 자리가 움직인 Actor의 표시를 세우고 송신 패스가 그것만 읽는다(6.29절). 권한 측 이동 코드는 따로 할 일이 없다. 공간 dirty는 7장이 정한다.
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

1. dirty bitmap에서 객체를 자리 순서로 모은다.
2. 객체의 dirty 필드만 게임 객체에서 읽어 양자화하고, 이전 양자화 값과 다르면 값을 바꾼다. 숫자와 변환, 그리고 번호의 표가 이미 아는 참조·이름처럼 표를 고치지도 할당하지도 않는 값은 객체 64개씩 worker가 나눠 하고, 나머지는 게임 스레드가 한다(7.37절).
3. 게임 스레드가 자리 순서로 바뀐 필드의 변경 순번을 이번 패스의 순번으로 쓰고, 객체의 필드 dirty mask를 지우고, 하나라도 바뀐 객체를 "이번 패스에 바뀐 객체" 목록에 넣는다.

- 이 구간에는 게임 스레드가 게임 객체를 바꾸지 않는다(2.4절). 연결 작업은 이후 저장소만 읽는다.
- **연결이 무엇을 보내야 하는지는 변경 순번으로 정한다.** 연결은 범위 안 객체마다 "여기까지 보냈다"(`sentRev`)와 "여기까지 확정됐다"(`ackedRev`)를 갖고, 보낼 필드는 `변경 순번 > sentRev`인 것이다(7.10절). 연결별·객체별 변경 mask 사본이 없다. 순번은 송신 패스마다 오르므로 일시정지 중이거나 고정 스텝이 없는 frame에 바뀐 값도 다음 패스의 순번을 받아 나간다.
- 메모리(11.4절 규모 목표 기준 추정): 객체 10만 × (상태 평균 64 byte + 필드 평균 16개 × 4 byte + 머리 24 byte) ≈ 15 MB. 연결 수와 무관하다. 연결마다 드는 것은 범위 bitmap, 객체 레코드(7.5절), 송신 기록(3.4절)으로 연결당 0.3–0.5 MiB다.
- 클라이언트도 같은 저장소를 둔다. 받은 값의 양자화 상태를 보관하고(delta 기준, 보간 입력, desync 검사), 거기서 게임 객체로 역양자화한다.

## 6.6 생성과 파괴

연결마다 객체의 상태는 `없음 → 생성 전송 중 → 있음 → 파괴 전송 중 → 없음`이다. `keepWhenOutOfScope` 객체는 `있음 ⇄ 멈춤`을 오간다.

- **생성 레코드**: `NetObjectId`(index + generation), schema 번호, 만들 것(타입 토큰 또는 prefab 에셋 토큰), 소유 연결 여부, 역할(6.14절), 전체 초기 상태(`InitialOnly` 필드 포함), 기본 subobject의 초기 상태.
- 생성은 상태처럼 다룬다: 레코드가 실린 패킷이 손실되면 다시 싣고, 확정되면 "있음"이 된다. 확정 전에는 그 객체의 갱신 레코드를 보내지 않는다(생성 레코드가 늘 최신 전체 상태를 싣는다).
- 받는 쪽은 생성을 멱등으로 처리한다: 같은 index·generation의 생성 레코드가 다시 오면 spawn하지 않고 전체 상태 갱신으로 적용한다(손실로 판정된 패킷과 다시 보낸 패킷이 둘 다 도착한 경우). generation이 다르면 옛 객체를 파괴하고 새로 만든다(`net.repl.create_replaced` — 정상 흐름에서는 나지 않는다).
- **생성 전송 중에 권한 측에서 파괴되면**: 생성 레코드가 한 번이라도 나갔으면 "파괴 전송 중"으로 넘어가 파괴 레코드를 확정될 때까지 보낸다(나간 생성이 도착했을 수 있다). 한 번도 나가지 않았으면 바로 "없음"이다.
- 순서: 보내는 쪽은 부모와 자식의 순서를 맞추지 않는다. 받는 쪽이 자식을 만들어 두고 부모가 끝난 뒤에 끝낸다(NWD75, 6.31절).
- 클라이언트 처리: 지연 spawn → 초기 상태 적용 → spawn 완료 → 초기 통지 → (World가 BeginPlay를 지났으면) BeginPlay. **초기 통지**는 기본값과 다른 필드의 `OnReplicated`만 부른다(UE와 같은 순서다 — `EN/Private/DataChannel.cpp:3518, 3537`). 반영 hook과 변경 통지는 내지 않는다: 값이 spawn 완료 전에 들어가 있어 컴포넌트가 그 값으로 초기화되고, 새 객체에는 구독자가 없다. Sparks의 `Changed`도 그래서 초기 상태에는 가지 않는다(Sparks 14.3절). 정확한 자리는 7.11절 3단계다. 만들기를 끝내지 못한 객체(`OnAwake` 실패)는 버리고 다시 만들지 않는다. 레코드는 읽어서 버린다. `OnAwake`가 받은 값을 덮으면 다시 쓰고 통지까지 낸다(6.19절 "첫 값").
- **파괴 레코드**: index, 사유(`Destroyed`·`OutOfScope`·`Detached`). 확정될 때까지 다시 싣는다. 받는 쪽은 모르는 index의 파괴 레코드를 무시한다(멱등 — 생성이 끝내 도착하지 않았거나 파괴가 두 번 온 경우. `net.repl.destroy_unknown`). 파괴 레코드는 길이가 고정이라 대상을 몰라도 건너뛸 수 있다.
  - `Destroyed`: 클라이언트도 파괴한다.
  - `OutOfScope`: 동적 객체는 클라이언트에서 지운다. `keepWhenOutOfScope`(레벨 배치 객체 포함)면 이 레코드를 보내지 않는다. 클라이언트 객체는 마지막 상태로 남고, 서버는 그 연결의 객체 레코드를 지우지 않고 **멈춤** 상태로 둔다(`sentRev`·`ackedRev`·객체 흐름 순번 유지). 다시 범위에 들면 생성 레코드 없이 그 사이의 변경만 보낸다. 멈춤 중에 서버에서 파괴되면 범위와 무관하게 `Destroyed` 레코드를 보낸다(클라이언트에 주인 없는 객체가 남지 않게).
  - `Detached`: 클라이언트 객체는 남고 갱신만 끊긴다.
- `StopReplication(keepOnClients)`: 권한 측이 복제를 끊는다. `keepOnClients`면 클라이언트 객체는 남고 갱신만 끊긴다(UE `TearOff`). 지금 값을 마지막으로 보내고 그것이 확정된 뒤 `Detached`를 보낸다. 그 객체를 멈춰 둔 연결에는 값 없이 `Detached`만 보낸다(범위 밖의 값은 보내지 않는다). 남은 객체의 역할은 `Observing` 그대로이고 `IsNetDetached()`가 참이다. `HasAuthority()`는 거짓이다(6.14절 — UE와 다르다). 클라이언트가 그 객체에서 할 뒷정리는 `OnNetDetached` hook에 쓴다.
- **에셋 대기**(클라이언트): 생성 레코드가 가리키는 에셋(prefab처럼 spawn에 필요한 것)이 아직 로드되지 않았으면 비동기 로드를 걸고 그 객체를 "에셋 대기"로 둔다. schema는 정적 표에 있으므로 그 객체의 레코드는 계속 읽을 수 있다. 그동안 상태는 저장소에만 쌓고, 붙어 온 신뢰 RPC는 루트의 대기열(8.15절)에 둔다. 비신뢰는 버린다. 로드가 끝나면 다음 `NetReceive`에서 그 frame에 생긴 객체와 같은 틀로 처리한다(7.11절 3단계): 지연 spawn → 저장소의 최신 상태 쓰기 → spawn 완료 → 초기 통지 → BeginPlay → 대기 RPC 실행(쌓인 상태 전체가 초기 적용이다. BeginPlay와 RPC는 묶음이 끝난 뒤의 시작 처리에서 돈다 — 6.19절). `net.repl.asset_wait_warn`(기본 5 s)을 넘기면 에셋 이름과 함께 경고하고 계속 기다린다(`net.repl.asset_waiting`). 로드가 실패하면 오류를 남기고, 그 객체를 만들지 않은 채 레코드만 읽어서 버린다.
- 큰 초기 상태는 3.7절의 길로 간다.

## 6.7 subobject

- 루트 객체의 컴포넌트와 소유 객체 중 복제 필드나 RPC가 있는 것이 subobject다. component는 저절로 더하고, component가 아닌 소유 객체는 게임이 이름을 대어 더한다(`ActorReplication::AddSubobject` — 6.23절). 루트의 레코드 안에 하위 레코드로 실린다(subobject 번호 + 필드들).
- 기본 subobject(archetype·prefab에 있던 것)는 양쪽이 같은 순서로 갖고 있으므로 번호로 바로 묶는다. 순서는 archetype의 안정 순서다(schema 해시에 포함).
- 실행 중에 더하고 빼는 것은 **구성**으로 싣는다: 남은 기본 subobject의 mask와, 더한 것의 목록(16 bit 직렬 번호, schema)이다. 받는 쪽은 자기 목록과 견주어 없는 것을 만들고 남는 것을 없앤다. 더함과 뺌을 따로 보내지 않으므로 레코드를 잃거나 겹쳐 받아도 마지막 구성과 같아진다(NWD66).
- 뺀 기본 subobject의 자리는 비워 두고 다시 쓰지 않는다. 다시 붙이면 더한 것으로 간다. 한 타입의 부분이 모두 빠지면 그 타입에만 있던 필드 그룹 설정(6.10절)도 지운다. 부분(루트 포함)은 256개까지다.
- 상태 저장소에서는 subobject도 자기 schema의 chunk에 칸을 갖고 루트가 목록을 든다. dirty는 루트로 전파된다(루트가 "바뀐 객체" 목록에 든다).
- 붙은 Actor(attachment)는 subobject가 아니라 별도 루트다. 부모 참조와 상대 transform을 복제한다(6.28절). 부모를 받지 않는 연결이 있으면 월드 위치로 보낸다(6.30절). 관심 격자에서는 부모와 한 묶음으로 함께 들고 난다(7.15절).

## 6.8 소유

- 루트 객체는 소유 연결을 0개 또는 1개 갖는다. Actor의 Owner 사슬을 따라 올라가 PlayerController에 닿으면 그 연결이 소유자다(UE와 같다). `SetOwner`가 바뀌면 등록부가 소유 연결을 다시 계산한다.
- 소유는 조건(6.10절), 서버 RPC 허용(8.2절), 필터(`OwnerOnly` — PlayerController), 우선순위 가산(7.6절)에 쓰인다.
- 소유가 바뀌면 옛 소유 연결과 새 소유 연결에서 그 객체의 보이는 필드가 달라진다. 6.10절의 "보이는 필드가 바뀔 때" 규칙을 따르고 역할 레코드(6.14절)를 함께 보낸다.

## 6.9 참조와 토큰

- **객체 참조 필드**: 대상이 복제 객체나 그 부분이면 `NetObjectId`와 부분 번호, 아니면 null bit다. 복제되지 않는 객체는 참조로 보낼 수 없다. null로 가고, 복제 표에 없는 타입이면 타입마다 한 번 경고한다.
- 받는 쪽에 대상이 아직 없으면(범위 밖, 생성 전) 필드는 null로 두고 **미해결 참조**로 기억한다. 같은 index와 generation의 객체가 생기면 필드를 채우고 그 필드의 통지를 다시 낸다(7.11절 3단계의 5, 적용 종류 `Update`). 대상이 범위를 벗어나거나 없어지면 다시 null이 된다. 강한 참조도 같다.
- **토큰 테이블**: 이름·태그, 에셋 ID, 클래스 ID를 번호로 바꾼다. 서버에 하나 있고 모든 연결이 함께 쓴다. 번호는 권한 쪽이 처음 쓰는 값에 차례로 매긴다(1–65,535, 종류를 나누지 않는다). 연결마다 상대가 아는 번호의 bitmap을 둔다.
  - **정의는 쓰는 자리에 바로 싣는다**(NWD69). 상대가 아는 것이 확정되기 전에는 패킷마다 처음 쓰는 자리에 번호와 내용을, 그 뒤에는 번호만 싣는다. 잃으면 다음에 쓸 때 다시 정의한다.
  - **쿠킹이 만드는 정적 표는 두지 않는다**(NWD68). 에셋과 클래스는 16 byte ID이고 연결마다 한 번 간다. 에셋 500개면 약 9 KB다(계산값). 서버만 쓰는 에셋의 경로가 클라이언트에 새지도 않는다.
  - 클라이언트 → 서버 방향은 번호를 만들 수 없다. 값을 그대로 보내고, 서버는 이름을 찾기만 한다(서버 메모리를 클라이언트가 늘리지 못하게. NW7).
  - 표가 상한(`net.repl.max_tokens`)에 닿으면 새 값은 번호 없이 그대로 싣는다(`net.repl.tokens_full`). 표는 월드 번호가 바뀔 때 비운다.
  - 통계: 테이블 크기, 정의에 쓴 byte, 미해결 참조 수.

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
- **필드 문**(UE `COND_Custom`·`COND_Dynamic` 대응): 권한 측이 객체의 필드 하나를 실행 중 켜고 끈다(`SetFieldReplicated(객체, 필드, bool)`). 끄면 바로 멈춘다. 꺼진 동안에도 상태와 변경 순번은 따라가고, 켜면 다음 송신 패스가 그 필드의 변경 순번을 자기 순번으로 찍는다(꺼진 동안 바뀐 값이 나간다).
- **복제 그룹**(`NetGroup`): 이름으로 만들고 연결을 넣고 뺀다(팀, 파티, 관전자, 기록 연결). 쓰임 둘:
  - 필드 그룹: `NetGroup = Team` 필드는 그 객체의 `Team` 그룹 인스턴스(객체가 지정 — 예: 자기 팀)에 든 연결에만 간다. schema당 필드 그룹은 8개까지다. 인스턴스를 정하지 않은 동안은 아무에게도 가지 않는다.
  - 객체 그룹: 객체를 그룹에 넣으면 그 그룹에 든 연결만 범위에 들 수 있다(7.1절의 그룹 필터). 객체 하나는 그룹 하나에만 든다. 여럿이 볼 객체면 그 연결들이 든 그룹을 만든다.
  - 쓰는 객체가 남은 그룹은 지울 수 없다(`Busy`).
- UE의 replay 조건 5개는 없다. 기록 연결을 그룹으로 다룬다(5.10절).
- **보이는 필드가 바뀔 때**(소유 변경, 필드 그룹 가입·탈퇴): 그 (연결, 객체)의 `sentRev`·`ackedRev`를 0으로 되돌린다. 다음 레코드가 그 연결에 보이는 필드 가운데 변경 순번이 0보다 큰 것을 모두 싣는다. 새로 보이게 된 필드만 골라 보내는 장부를 연결마다 두지 않는 대신 드문 사건에서 한 번 더 보낸다. `NetDelta` 기준도 이때 없는 것으로 친다. 더는 보이지 않게 된 필드는 클라이언트에 마지막 값으로 남는다(UE와 같다).

## 6.11 조용한 객체

- 명시적 휴면 상태(UE dormancy)를 두지 않는다(NWD9). 이 구조에서 바뀌지 않는 객체의 비용은 다음뿐이기 때문이다:
  - 양자화 패스: dirty 객체만 돈다. 0.
  - 연결 작업: 연결은 "보낼 것이 있는 객체" 목록만 본다(7.6절). 바뀌지 않은 객체는 목록에 없다. 0.
  - 범위 유지: 움직이지 않는 객체는 격자 칸이 바뀌지 않는다. 연결의 전체 판정(7.17절)에서만 거리를 잰다.
- UE에서 휴면이 하던 "초기 상태를 다시 보내지 않기"는 변경 순번이 한다: 레벨 배치 객체가 저장된 값 그대로면 변경 순번이 0이고 보낼 것이 없다(6.55절. 단위는 객체다).
- 게임 코드의 `FlushNetDormancy` 같은 호출이 없다. 값을 바꾸면 간다.
- 범위를 드나드는 `keepWhenOutOfScope` 객체는 멈춤 상태가 보낸 위치를 기억하므로(6.6절) 다시 들어올 때 전체 상태를 다시 받지 않는다.

## 6.12 표준 복제 타입

| 타입 | 동작 | 참고 |
| --- | --- | --- |
| `NetArray<T>` | 원소마다 안정 ID를 갖는다. 추가·삭제·변경을 원소 단위로 보낸다. 순서는 보장하지 않는다(정렬 키를 원소에 둔다). 빼기는 마지막 원소와 바꾼다. 원소별 변경은 `NetElementChanges`로 한 번에 받는다(6.20절 — `NetList`·`NetMap`·`NetSet`도 같다) | UE Fast Array |
| `NetList<T>` | 순서 있는 배열. ID가 순서대로 커지고 받는 쪽은 ID 순으로 놓는다. 뒤에 붙이기·빼기·한 칸 쓰기는 그 원소만 보낸다. 중간 삽입은 뒤 원소들이 새 ID를 받아 다시 나간다 | FishNet SyncList(연산 기록 방식은 쓰지 않는다 — 6.16절) |
| `NetMap<K, V>`·`NetSet<T>` | 키가 곧 ID다 | FishNet SyncDictionary·SyncHashSet |
| `NetTimer` | 시작 tick·길이·멈춤 여부만 복제한다. 남은 시간은 양쪽이 tick 시계로 계산한다 | FishNet SyncTimer |
| `NetStopwatch` | 시작 tick·멈춘 시점 | FishNet SyncStopwatch |
| `NetTransform` | 위치·회전·크기·속도와 붙은 부모. 복제하는 Actor마다 엔진이 붙인다. `replicateTransform`을 끄면 처음 자리만 보낸다(6.28절) | UE `ReplicatedMovement`·`AttachmentReplication` |

- 컨테이너의 변경 bit는 필드 하나지만 상태 저장소가 원소마다 변경 순번을 두어 연결마다 `sentRev` 뒤에 바뀐 원소만 보낸다. 원소 상한은 `NetMaxCount`(기본 1,024)다. 구조와 규칙은 6.16절에 있다.
- **보통 컨테이너 필드**(`Array<T>`·`Map<K, V>`·`Set<T>`에 `Replicated`를 단 것)는 필드 전체 직렬화기를 쓴다: 원소 수 + 원소들. 원소 하나만 바뀌어도 필드 전체를 다시 보낸다. `Map`·`Set`은 키의 양자화 값 순서로 정렬해서 쓴다(양쪽의 양자화 상태가 같은 byte가 되어 비교와 `checksum` 검사가 성립한다). 받는 쪽 컨테이너의 순회 순서는 그 컨테이너의 규칙을 따른다. 원소 상한의 기본은 64다(`NetMaxCount`로 바꾼다). 원소에는 필드의 `NetRange`·`NetPrecision`·`NetQuantize`·`NetBits`가 적용되고, 원소가 문자열이면 그 상한은 문자열의 기본값이다(다르게 하려면 struct 멤버로 감싼다). 필드의 최대 직렬화 크기(`NetMaxCount` × 원소 최대 bit. 토큰은 번호 크기로 센다)가 16,384 bit(2 KiB, 고정)를 넘으면 schema 생성이 오류를 낸다(상한을 줄이거나 위 표의 타입을 쓴다). 여러 필드가 함께 바뀌어 레코드가 패킷을 넘으면 3.7절의 길로 간다. 제자리에서 고친 뒤에는 `ROCKS_NET_DIRTY`가 필요하다(6.4절). 작은 목록에 쓰고, 크거나 자주 바뀌는 목록은 위 표의 타입을 쓴다.
- `NetTimer`류는 값이 흐르는 동안 대역을 쓰지 않는다. 연산(시작·멈춤·재개)이 있을 때만 필드가 바뀐다.

## 6.13 초기 동기화

- 새 연결(또는 새로 범위에 든 객체)은 `sentRev = 0`에서 시작한다. 동적 객체는 생성 레코드(전체 상태)를, 레벨 배치 객체는 손댄 것만 전체 상태를 갱신 레코드로 받는다(6.55절).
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

- `HasAuthority()`(지금의 `GameplayWorldSubsystem::HasAuthority`를 객체 단위로 넓힌다): 권한 World(서버, 단독 실행)에서는 참이다. **클라이언트 World에서는 로컬 묶음만 참이다(NWD57).** 로컬 묶음은 서버에서 복제로 받은 것이 아니고, 루트 Actor와 그 component 어디에도 **복제 클래스**(복제 필드나 RPC가 있는 클래스 사슬. 모든 Actor·component가 갖는 `Actor`·`Component` 자신의 복제 필드는 세지 않는다 — 6.22절)가 없는 묶음이다. 판정의 단위는 루트 Actor다: 묶음에 복제 클래스가 하나라도 있으면 Actor와 모든 component가 함께 거짓이다(복제 클래스 component 안에서 `Owner.HasAuthority()`를 물어도 자기와 같은 답이 나온다). 그래서 클라이언트 World에 있는 복제 클래스의 instance는 언제나 거짓이다: `StopReplication(keepOnClients)`로 남은 객체, 클라이언트가 로컬로 spawn한 복제 클래스 instance, 로컬 Actor에 붙인 복제 클래스 component(붙는 순간 그 Actor도 거짓이 된다)가 모두 그렇다. 뒤의 둘은 `IsNetLocal()`이 참이고 개발 빌드가 한 번 경고한다(`net.repl.local_replicated_class` — 오류로 막지는 않는다. 복제되지 않을 뿐 동작은 한다). 답이 타입 구성으로 정해지므로 권한 구역을 클래스 단위로 빼는 빌드(8.6절)와 빼지 않는 빌드의 동작이 같다. 클라이언트에서 권한 구역이 돌아야 하는 로컬 객체(미리보기, 연출)는 복제 클래스가 섞이지 않은 묶음으로 만든다.
- `Controlling`은 서버가 정한다: 연결의 PlayerController가 Possess한 Pawn과, 게임이 그 연결에 조종을 맡긴 객체. 생성 레코드로 알리고, 바뀌면 그 연결에 처음부터 다시 보내는 갱신 레코드에 새 역할을 싣는다. 역할은 확정될 때까지 모든 갱신에 실린다.
- UE의 `RemoteRole`은 두지 않는다. 서버에서 "이 객체를 조종하는 연결"은 `NetObjectRegistry::ControllerOf(객체)`로 얻는다.

## 6.15 한도

| 항목 | 기본값 | CVar |
| --- | --- | --- |
| 복제 객체 수(루트 + subobject) | 131,072 | `net.repl.max_objects`(World를 열 때 고정. 1,048,576까지 — 6.40절. bitmap 크기가 여기서 나온다) |
| schema당 필드 | 256 | 고정 |
| 루트당 subobject | 255 | 고정 |
| 복제 그룹 | 4,096 | `net.repl.max_groups` |
| 문자열 필드 | 1,024 byte | 필드별 `NetMaxCount` |
| 컨테이너에 든 문자열 하나 | 1,024 byte | 필드별 `NetMaxElementBytes` |
| 컨테이너 원소 | 보통 컨테이너 64, 원소 단위 delta 타입(6.12절) 1,024 | 필드별 `NetMaxCount` |
| 토큰 | 65,535 | `net.repl.max_tokens` |
| 받은 새 이름(연결) | 16,384 | `net.repl.max_new_names`(클라이언트. 넘으면 연결을 닫는다 — 6.17절) |

한도에 닿으면 등록·추가가 실패하고(`CapacityExceeded`) 로그와 카운터에 남는다. 조용히 다른 동작으로 바꾸지 않는다.
