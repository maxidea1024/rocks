# 7c. 사용자 필터·우선순위·의존·셀의 API와 구현

[표지](README.ko.md)

[7.20절](07b-InterestDesign.ko.md)의 동작을 어떤 API로 내놓고 어떻게 구현하는지 정한다(NW8e). 동작 규칙은 7.20절에만 적는다.

## 7.25 필터의 API

```cpp
// 필터가 받는 연결이다.
struct NetFilterConnection {
    uint32 connectionId = 0;        // NetPlayer::ConnectionId
    uint32 filterData = 0;          // NetHost::SetFilterData로 정한 값(팀 번호 등)
    Span<const Vec3d> views;        // 그 연결의 시점(7.16절). 비어 있을 수 있다
};

// 필터가 받는 객체다.
struct NetFilterObject {
    ObjectHandle actor;             // 게임이 만든 표에서 찾는 데만 쓴다. 객체를 열지 않는다
    uint32 filterData = 0;          // ActorReplication::filterData
    bool hasPlace = false;          // 루트가 없으면 거짓이다
    Vec3d place;                    // 루트의 월드 자리. 판정을 빌려 쓰는 것(7.26절)은 판정하는 것의 자리다
};

class NetFilter {
public:
    virtual bool Allows(const NetFilterConnection&, const NetFilterObject&) const noexcept = 0;
    virtual uint32 SlicePasses() const noexcept { return 1; }       // 1–64
    virtual bool UsesLeaveDelay() const noexcept { return false; }
};

// NetHost
Result<void> AddFilter(Name name, const NetFilter& filter) noexcept;
Result<void> AddFilter(Name name, const NetFilter&& filter) = delete;   // 임시 객체를 막는다
void RemoveFilter(Name name) noexcept;
Result<void> SetFilterData(uint32 connectionId, uint32 data) noexcept;

// Actor (서버에서만. 오류는 SetReplicated와 같다)
Result<void> SetReplicationFilter(NetFilterKind filter, Name filterName = {}) noexcept;
Result<void> SetReplicationFilterData(uint32 filterData) noexcept;
```

- **`NetHost`가 필터의 표를 갖는다.** 서버를 열기 전에도 더할 수 있고 World가 바뀌어도 남는다. `NetHost`는 새 `NetServerReplication`을 만들 때 표를 모두 넘긴다. 넘기다 메모리가 없으면 World를 여는 일이 실패한다. 필터 객체는 뺄 때까지 게임이 살려 둔다. 복제에는 포인터만 있다.
- `AddFilter`의 오류: 빈 이름이거나 `SlicePasses`가 1–64 밖이면 `InvalidArgument`, 이미 있으면 `AlreadyExists`, `OutOfMemory`. `NetHost`와 지금의 복제 두 곳에 더하다 실패하면 앞의 것도 되돌린다.
- **`RemoveFilter`는 실패하지 않는다.** 돌아오면 포인터를 다시 쓰지 않으므로 바로 지워도 된다. 쓰던 객체는 등록되지 않은 이름을 쓰는 것이 된다. 없는 이름이면 아무것도 하지 않는다. `Busy`로 거절하면, 필터를 가진 게임 모듈이 끝날 때 Actor가 남아 있어 포인터가 매달린다.
- `SlicePasses`와 `UsesLeaveDelay`는 더할 때 한 번 읽는다. 도중에 바뀌면 판정하지 않는 객체가 생긴다. 단위는 tick이 아니라 송신 패스다. `net.send.rate`가 tick rate와 다르면 둘이 다르다.
- 연결 쪽 값은 접속마다 하나이고 처음은 0이다. 접속이 끝날 때까지 남는다. 지금은 World를 바꾸면 접속을 모두 닫으므로 다음 World로 건너가는 접속이 없다. 접속을 남긴 채 옮기는 일(NW16)이 생기면 값도 함께 남는다. 아직 World에 들지 않은 접속자에게도 정할 수 있다. `NetSessionPlayer`에 적어 두고(세션은 읽지 않는다) 연결을 복제에 더할 때 넘긴다. 접속과 수명이 같아 지울 자리가 따로 없다. 없는 접속자면 `NotFound`다. 재접속(5.7절)은 새 접속이다. 값을 옮기는 일은 NW16이 플레이어를 이을 때 한다.
- **같은 값을 다시 정해도 다시 묻는다**(연결과 객체 모두). 32 bit로 모자라면 자료를 게임의 표에 두고 값은 그 번호로 쓴다. 표의 내용만 바뀐 것을 엔진은 모르므로 같은 번호를 다시 정해 알린다.
- `SetReplicationFilter`는 `filterData`를 그대로 둔다. 인자로 받고 기본값을 두면, 필터를 껐다 켜는 코드가 팀을 0으로 만든다. 주석의 예는 "0은 정하지 않음이고 거절한다"로 쓴다. 연결의 처음 값도 0이라 `a == b`만 보는 필터는 잊은 것끼리 서로 보인다.

**쓰는 이의 계약.** 헤더의 주석에 적는다.

- `Allows`는 송신 패스와 진단에서만 불린다. 그 밖의 게임 스레드 코드에서는 필터가 보는 자기 표를 고쳐도 된다.
- `Allows`는 상태를 바꾸지 않는다. NW9부터 여러 worker가 함께 부른다. 물리 질의처럼 게임 스레드만 되는 일도 하지 않는다. 시야는 World의 Tick에서 나눠 구해 표에 적고, `Allows`는 표를 읽는다. 표를 읽는 필터는 `SlicePasses`를 1로 둔다. 조각은 `Allows`의 계산이 비쌀 때만 쓴다.
- 부르는 동안 복제나 관심의 바꾸는 함수, `NetHost`에서 그룹·의존·시점·필터·우선순위를 바꾸는 함수나 `TryKick`을 부르면 `platform::Fatal`이다. `NetHost`의 함수도 같은 표시를 본다. World에 들지 않은 접속의 `SetFilterData`나 `AddView`는 복제를 지나지 않기 때문이다. `Weigh`도 같다.

**바로 반영한다.** 두 `Set…` 함수는 `ActorNoticeKind::ReplicationChanged`로 알리고, 받은 자리에서 설정과 다시 물을 표시를 고친다. 다음 `Prepare`까지 미루면 숨긴 직후에 부른 `AllClients` RPC가 옛 연결에 간다. 묻는 것은 다음 `JudgePass`다. 값이 그대로면 setter가 알리지 않으므로, `SetReplicationFilterData`는 값이 같을 때 새 종류 `ReplicationFilterRepeated`를 스스로 알린다.

**그룹은 설정이 아니다.** 등록한 Actor의 설정을 다시 적을 때 그룹은 복제에 있는 것을 그대로 둔다. `ServerReplication()->SetObjectGroup`으로 바로 정한 그룹이 필터 값을 바꿀 때 풀리면 감춘 것이 모두에게 간다.

**이름의 항목.** 복제는 이름마다 항목 하나(이름, 필터, 오류를 알렸는지)를 둔다. 등록되지 않은 이름도 쓰는 객체가 생기면 만든다. 만든 항목은 World가 끝날 때까지 지우지 않는다. 이름의 수는 게임의 코드와 에셋이 정하므로 늘어나지 않는다. 빈 이름도 이름 하나다.

- 항목을 만들 메모리가 없으면 그 객체는 필터가 없는 것으로 둔다. 소유자에게만 간다. 앞의 설정을 그대로 두면 감추려던 것이 계속 간다. 함수는 `OutOfMemory`를 돌려주고, `NetWorldReplication`은 `sweep_`을 켜 다음 `Prepare`가 다시 한다.

## 7.26 필터의 판정

연결마다 `allowed` bitmap(객체 자리마다 1 bit)을 둔다. 객체의 자리와 연결을 더할 때 미리 잡으므로 판정은 실패하지 않는다. `Fill`과 같은 때에 지운다(7.13절).

- **`allowed`에는 필터의 답만 적는다.** 문은 `소유하거나 allowed`다. 소유나 그룹 때문에 지금 답이 쓰이지 않아도 묻는다. 소유를 잃거나 그룹에 드는 순간 답이 있어야 한다.
- 판정은 `JudgePass`의 맨 앞이다. 차례는 `Custom` 결과, 막힌 필수 객체의 경고(7.18절), 거리와 의존이다. 경고를 먼저 하면 이번 패스에 열릴 것을 막혔다고 알린다. 필수 객체의 답이 "아니오"로 바뀐 연결에는 `checksRequired`를 켠다. 보고 있던 대상이 숨을 때다.
- 이번 패스에 묻는 객체는 `(패스 + 연결 번호 + 객체 번호) % SlicePasses == 0`인 것이다. 패스는 `JudgePass`마다 오르는 수다. `revision_`은 한계에서 멈추므로 쓰지 않는다. 다음은 조각과 무관하게 묻는다.
  - **다시 물을 객체**(모든 연결에): 등록, `Custom`으로 바뀜, 필터의 이름이 바뀜, `filterData`를 정함, 그 이름의 필터가 더해지거나 빠짐.
  - 순간이동한 객체(`MovedActor::teleported`)와 `hasPlace`가 바뀐 객체.
  - 그 연결의 모든 객체: 첫 판정, 연결 쪽 값을 정함, 시점이 뜀(`HasJumped`). 가진 셀이 바뀌어 처음부터 판정하는 것(`ForceFull`)은 들지 않는다. 셀은 필터의 답과 무관하고, 걷는 동안 셀이 들고 날 때마다 모두에게 물으면 조각으로 나눈 까닭이 없어진다.
  - 떠남 지연이 지난 (연결, 객체).
- 필터가 없으면(등록되지 않은 이름) 모든 연결에 "아니오"로 답한 것으로 치고 그 패스에 닫는다. 조각도 지연도 없다. 판정은 받은 것이다.
- 답이 바뀌면 `NetInterest`의 `marked` bit를 켠다. 거리의 판정이 켠 것과 함께 반영 단계가 `Enter`나 `Leave`로 옮긴다. 들이고 내보내는 길은 하나다. 문이 열리면 `NoteOpened`도 부른다. 그래야 의존 대상이 같은 패스에 간다. 떠나기를 그만둔 것에는 부르지 않는다. 대상을 내보내는 것은 전체 판정뿐이고, 거기서 원본을 다시 본다.

**쥐는 RPC.** 다시 물을 객체는 판정받을 때까지 `IsJudged`가 거짓이다(`NetInterest`의 `Rejudged`). 연결 쪽 값을 정하면 어느 연결이든 다음 `JudgePass`까지 `NetRpcOutbox::IsJudged`가 모든 `Custom` 객체에 거짓을 답한다. 받을 연결은 호출마다 한 번에 정하므로 연결 하나만 미룰 수 없다. 쥔 것은 같은 프레임에 풀리므로 늦지 않는다. `NetInterest`의 `isJudged`(연결)는 건드리지 않는다. 거짓으로 되돌리면 초기 동기화와 `Inherit`이 새 연결로 안다. 순간이동은 `Capture`가 알기 때문에 그 프레임의 RPC를 쥐지 못한다. `Spatial`과 같다.

- `Rejudged`를 켜고 끄는 일은 "이미 그러면 아무것도 하지 않는" 함수 하나로 한다. 지금 `SetSpatial(true)`는 이미 켜졌는지 보지 않고 센다. 한 프레임에 `Always`→`Custom`→`Spatial`로 바꾸면 두 번 센다. `Spatial`→`Custom`은 `SetSpatial(false)`가 표시를 지운 뒤에 켠다.

**자리를 읽기 전에는 묻지 않는다.** `Custom`으로 등록하거나 바꾸면 "자리를 기다림"을 켜고 그 Actor를 움직인 것으로 적는다. `NetInterestSource`가 자리를 읽거나 루트가 없음을 확인하면 끈다. 켜져 있는 동안은 묻지 않고, 판정받지 않은 것으로 남으며, `EndPass`도 자리 잡게 하지 않는다. 움직인 것을 꺼내다 메모리가 없으면 이렇게 된다. 자리를 모르는 채 물으면 "예"라고 답하는 필터가 감춘 것을 내보낸다.

- `Custom`은 월드 자리를 `SetPlace`로 적는다. `NetInterest`는 묶음의 뿌리가 아닌 것의 자리를 적어 두기만 한다. 루트를 잃으면 `Placed`를 지운다. `Spatial`은 지금처럼 마지막 자리를 쓴다. 유한하지 않은 자리면 앞의 것을 둔다.
- 부모가 있고 루트가 `absoluteLocation`이 아닌 `Custom`은 부모가 움직일 때도 자리를 읽는다(`NeedsParentMoves`). 부모가 복제하는 `Always` 열차여도 그렇다. `Attached`로 가는 것은 스스로 움직인 것으로 적히지 않아, 처음 탄 자리로 끝없이 답하게 된다. 다른 것의 판정을 쓰는 객체(아래)는 뺀다.
- `Custom`끼리는 묶음을 만들지 않는다.

**떠남 지연**(`UsesLeaveDelay`): 지금 필터가 "예"라고 답했던 연결에서 "아니오"로 바뀌면 `allowed`를 둔 채 `NetInterest`의 `leaving` bit와 때를 적는다. 지연이 지나면 조각과 무관하게 다시 묻고, 여전히 "아니오"면 닫는다. 그 전에 "예"가 오면 표시를 지운다.

- **필터가 정해지거나 바뀐 뒤의 첫 답이 "아니오"면 지연 없이 닫는다.** 물려받은 것은 지금 필터의 "예"가 아니다. 주면, 만든 프레임에 감춘 객체가 모두에게 한 번 간다.
- **떠나는 중인 의존 원본은 대상을 끌어오지 않는다.** 떠나는 중은 `leaving`이고 소유하지 않은 것이다. 소유자는 답과 무관하게 계속 받는다. 고칠 자리는 `Spatial`이 아닌 원본의 문만 보는 셋(`WantAll`의 의존 순회, `WantOne`, `IsBrought`)이다. `WantTargets`는 고치지 않는다. 이미 원하는 것이 된 `Spatial`만 돌고, 다시 원하게 된 것의 bit는 그 뒤의 `AdmitWanted`가 지운다. 거기서 bit를 보면 돌아온 원본의 대상이 나갔다 다시 만들어진다.

**필터를 바꿀 때.**

- `allowed`는 지금 받는 연결의 것을 이어받는다: 바꾸기 앞에 자리 잡은 객체이고 그 연결이 한 번은 판정받았으며 `Reaches`가 참인 것이다. `Inherit`과 같은 조건이다. `Spatial`에서 바뀌면 가까움까지 본 결과이므로 `SetSpatial(false)`가 bit를 지우기 전에 읽는다. `Custom`에서 `Spatial`로 바뀌면 `allowed`까지 본 결과를 `Inherit`에 넘긴다.
- `leaving`은 지운다. `Custom`에서 다른 것으로 바뀔 때와 이름만 바뀔 때도 그렇다. `SetSpatial`은 `Spatial`인지가 그대로면 바로 돌아가므로 따로 지운다.
- `SetAudience`의 "바뀜"은 필터, 이름, `filterData`, `judgeAs`를 모두 견준다. 이끄는 것이 없는 딸린 것은 이 길로만 설정이 바뀐다.

**함께 판정하는 것.** 자리에 `judgeAs`(판정을 빌려 오는 객체의 `NetObjectId`)를 둔다. 스스로 정하는 객체는 자기다.

- 딸린 것은 이끄는 것의 `judgeAs`를 쓴다(`CopyAudience`). 이끄는 것이 메모리가 없어 필터의 이름을 적지 못한 것이면 딸린 것도 적지 못한 것으로 두고 `OutOfMemory`를 돌려준다. 빈 이름을 베끼면 그런 필터가 없다는 틀린 오류가 남는다.
- **붙은 `Custom`은 바로 위의 것과 필터의 이름과 `filterData`가 같으면 그것의 `judgeAs`를 쓴다.** "바로 위의 것"은 7.15절의 뿌리와 같은 방법으로 올라가 처음 만나는, 스스로 복제하는 Actor다. 저마다 물으면 자리와 조각이 달라 답이 갈리고, 손에 든 무기가 `World` 배치로 떨어진다. 값이 다르면 스스로 정한다.
- 판정은 두 바퀴다. 스스로 정하는 것을 모두 묻고, 이어서 나머지가 빌려 온다. 베끼는 것은 `allowed`, `leaving`, 때다. 답이 바뀌면 묻는 것과 똑같이 `marked`와 `NoteOpened`를 켠다.
- 빌려 줄 것이 등록되지 않았거나(`IsRegistered`), 스스로 정하지 않거나, 이름과 값이 다르면 `allowed`를 그대로 두고 `leaving`을 지운다. generation만 보면 끝내는 중인 것을 놓친다. 이런 일은 `FollowAudiences`가 다시 구하기 전뿐이다.
- `judgeAs`나 필터의 설정이 바뀐 것에 붙은 것은 모두 다시 구한다(`MarkAttachedTo`). 배치도 다시 쓴다.

**`IsSeenWith`**: 부모가 `Custom`이면 자식이 다음일 때 참이다(7.15절의 표). 그룹과 `keepWhenOutOfScope`는 앞에서 본다.

- `Custom`이고 `judgeAs`가 같으며, 소유자가 없거나 부모와 같다. 자식에게만 소유자가 있으면 그 연결은 부모 없이 받는다.
- `OwnerOnly`이고 소유자가 부모와 같으며 0이 아니다. 소유자는 필터의 예외다.

**오류.** 등록되지 않은 이름은 이름마다 한 번 적는다: 이름, 처음 쓴 객체의 타입, "소유 연결에만 보낸다". 판정할 때 적는다. 같은 프레임에 등록하면 적지 않는다. 필터가 더해지면 알린 표시를 지운다. 필수 객체의 경고는 막은 것을 `filter "Team"`처럼 적는다.

## 7.27 우선순위의 API

```cpp
struct NetPriorityObject {
    NetFilterObject object;     // Spatial의 구성원이면 place는 뿌리의 것이다. Always와 OwnerOnly는 hasPlace가 거짓이다
    double engineWeight = 1.0;  // 엔진의 식이 낸 답(0.01–100). 여기에 곱해 답하면 배율이 된다
    float priority = 1.0f;      // ActorReplication::priority
    float distance = 0.0f;      // 반경에 대한 비(0–1). 거리로 거르지 않는 것은 0이다
    bool isOwned = false;
    bool isNew = false;         // 아직 만들지 않았다
    bool hasReliableRpc = false;
};

class NetPrioritizer {
public:
    virtual double Weigh(const NetFilterConnection&, const NetPriorityObject&) const noexcept = 0;
};

// NetHost. null이면 엔진의 식이다. 뺄 때까지 살아 있어야 한다. World가 바뀌어도 남는다
void SetPrioritizer(const NetPrioritizer* prioritizer) noexcept;
```

- `Weigh`의 답이 7.18절의 식에서 `wait` 앞의 것을 대신한다. 0.01–100으로 자른다. NaN과 무한대면 `engineWeight`를 쓰고 오류를 한 번 남긴다. 다른 것으로 바꾸면 다시 한 번이다.
- 나머지 객체(`Rest`)에만 부른다. 필수 객체와 파괴는 점수로 정하지 않는다. 송신 차례가 아닌 객체에도 부르지 않는다. 한 연결의 줄을 세울 때마다 부르므로 한 패스에 여러 번일 수 있다.
- 부르는 동안의 제약은 필터와 같다. 주기(7.19절)는 바꾸지 못한다.

## 7.28 의존의 API

```cpp
// NetHost
Result<void> AddDependency(ObjectHandle source, ObjectHandle target) noexcept;
void RemoveDependency(ObjectHandle source, ObjectHandle target) noexcept;
```

- 오류: `ServerReplication`이 null이면 `NotReady`, 살아 있는 Actor가 아니거나 파괴를 요청한 것이면 `NotFound`(`SetActorGroup`과 같다), 둘이 같으면 `InvalidArgument`, 원본의 열일곱째면 `CapacityExceeded`, `OutOfMemory`. 이미 있으면 성공이다.
- `NetWorldReplication`의 한 부분인 `NetActorDependencies`가 Actor handle의 쌍으로 적어 둔다. 원본에서 대상으로, 대상에서 원본으로 가는 표가 둘이다. 둘째에 넣다 실패하면 첫째를 되돌린다. 16개는 이 표에서 센다. 등록하지 않은 대상도 센다. 나중에 등록될 때 넘치면 알릴 곳이 없다.
- **없어진 Actor의 쌍을 지우는 때는 셋이다**: 끝남 알림, 원본의 16개가 찬 채 더할 때, 모두의 수가 한계에 닿은 채 더할 때. 시작하기 전에 없어진 Actor에는 알림이 오지 않으므로 뒤의 둘이 훑어 지운다. 찬 원본이면 그 원본의 16개만, 한계에 닿았으면 표 전체다. 한계는 64에서 시작하고 훑을 때마다 남은 것의 두 배(적어도 64)로 다시 정한다. 그래서 없어진 것이 끝없이 쌓이지 않고, 훑는 비용은 더한 수에 비례한다.
- 둘 다 등록되어 있으면(`Find`가 유효하다) `NetInterest`에 넘긴다. 등록하는 길은 넷(`Register`, `StartPlaced`, `AddLate`, `RegisterCompanion`)이고 모두 함수 하나를 부른다. 그 함수가 객체가 든 쌍을 보고 상대도 등록되어 있으면 넘긴다. 등록을 풀면 `NetInterest::Drop`이 자기 것을 지운다. `RemoveDependency`는 표와 `NetInterest` 양쪽에서 지운다.
- 넘기다 메모리가 없거나, 파괴를 요청해 여기서는 지웠지만 아직 등록되어 있는 것이 자리를 차지하고 있으면 표시해 두고 다음 `Prepare`가 다시 한다. 그동안 대상은 거리로만 간다.
- World가 끝나면 모두 없어진다. 셀이 다시 올라오거나 Actor를 다시 만들면 handle이 바뀌므로 다시 더해야 한다. 주석에 적는다.
- **주석의 예는 "파티원은 멀어도 보인다"로 한다.** 원본은 자기 PlayerController다. 자기 Pawn으로 하면 나를 보는 적에게도 파티원이 간다. PlayerController는 주인에게만 가므로 새지 않는다.
- 시점의 공개 API(`AddView`)는 NW8c에서 끝났다.

## 7.29 셀의 구현

**자리에서 셀을 찾는 질의.** World에 등록형 인터페이스 하나를 둔다. `SetStreamingBlocker`와 같은 모양이다.

```cpp
class IStreamingCellLocator {
public:
    // place의 발밑에 있을 수 있는 셀 가운데 지금 올라 있는 것의 Level을 out 끝에 더한다. place는
    // 유한해야 한다. 오류는 할당 실패뿐이고, 그때는 더한 것을 모두 뺀다.
    virtual Result<void> AppendCellLevelsAt(const Vec3d& place, Array<ObjectHandle>& out) const noexcept = 0;
};

// World. 하나만 둔다. null이면 뗀다. 이미 있으면 AlreadyExists
Result<void> SetStreamingCellLocator(IStreamingCellLocator* locator) noexcept;
Result<void> AppendStreamingCellLevels(const Vec3d& place, Array<ObjectHandle>& out) const noexcept;  // 없으면 아무것도 더하지 않는다
```

- `WorldStreamingSubsystem`이 구현하고, World에 달릴 때 달고 떨어질 때 뗀다. 셀의 표가 없는 동안에는 아무것도 더하지 않는다. `StreamingCellIndex::FindCellsUnder`가 반지름 0이고 높이를 보지 않는 범위로 `FindCells`를 부른 뒤 아래의 규칙으로 거르고, 그 가운데 `CellLevel`이 있는 것만 더한다.
- **주 격자(번호 0)의 셀만 본다.** 다른 격자는 로드 범위가 다르다. 수풀처럼 가까이서만 올리는 격자를 세면 멀리 있는 NPC가 끝내 보이지 않고, 걷는 NPC는 수풀 셀을 지날 때마다 깜빡인다. 지형처럼 더 멀리서 올리는 격자는 세지 않아도 먼저 올라와 있다.
- **셀은 격자 칸(`cellBounds`)이 아니라 내용 상자(`contentBounds`)로 고른다.** 큰 건물은 자기 칸 밖으로 나가 있다. 2D 격자면 높이를 보지 않는다. 3D 격자면 `min.z ≤ 자리.z`이고 `자리.z − max.z ≤ 1,000 cm`인 것이다. Actor의 원점은 대개 바닥보다 위라 상자 안만 보면 하나도 찾지 못하고, 높이를 버리면 다른 층까지 모두 올려야 한다. 1,000 cm는 점프와 계단이 넘지 않는 높이다.
- 내용 상자가 겹치면 여럿이다. 모두 있어야 한다. 바닥이 그 가운데 어느 것에 있는지 알 수 없다.
- 자리와 무관한 셀(`spatial`이 거짓)은 찾지 않는다. `clientOnlyVisible` 셀은 전용 서버가 올리지 않으므로 빠진다.

**뿌리마다의 목록.** `HasCells`가 판정 중에 불리므로 그 전에 목록을 만든다. 판정은 읽기만 한다.

- 목록은 복제의 자리에 둔다(`NetServerReplication::SetCells`): 구한 자리, 구한 때의 레벨 판(version), 레벨들. 등록을 풀 때 함께 지운다. 셋을 떨어뜨려 두면 껐다 켠 Actor가 "바뀐 것이 없다"가 되어 끝내 목록을 얻지 못한다.
- 레벨은 번호가 아니라 번호와 serial(`NetServerLevelId`)로 적는다. 번호는 바로 다시 쓰인다. `HasCells`는 지금 내보낸 그 레벨이 아니면 세지 않는다.
- 구하는 때는 `Capture`에서 `NetInterestSource::Finish` 뒤, `JudgePass` 앞이다. 자리는 World가 아니라 `NetInterest::PlaceOf(뿌리)`다. 판정이 쓰는 마지막 유한한 자리와 같아야 한다.
- 패스마다 `RequiresCell`이 켜진 자리를 bitmap으로 훑는다. bitmap은 자리를 늘릴 때 미리 잡고 `SetRequiresCell`과 `Drop`만 고친다. 그 가운데 지금 뿌리이고 자리를 알며, 목록이 없거나 자리나 판이 다른 것을 다시 구한다(`VisitStaleCells`). 목록이 없으면 견주지 않고 구한다.
- 레벨의 판은 `NetServerLevels`가 `Publish`와 `Remove`에서 올린다. 셀이 올라오고 내려가는 것이 목록에 드러나는 때가 그 둘이다.
- Level은 `World::GetLevelNetKey`와 `NetServerLevels::Find`로 레벨 번호가 된다. 내보낸(`published`) 것만 센다.
- 할당에 실패하면 앞의 목록을 두고 다음 패스에 다시 한다. **앞의 목록이 없으면 그 묶음은 판정받지 않은 것으로 남긴다.** 새로 들어오는 것을 막고 이미 가까운 것은 두며, `EndPass`가 자리 잡게 하지 않아 신뢰 RPC를 쥔다. 빈 목록으로 치면 바닥이 없는 연결에 보낸다.

**기다리는 중.** `NetServerLevels`가 연결마다 레벨 자리마다의 표시를, 레벨마다 켠 때 하나를 둔다. 표시는 `Publish`에서 모든 연결에 한꺼번에 켜지고 뒤에 온 연결에는 없으므로 때는 레벨마다 하나면 된다. 표시의 자리는 `TryAdd`와 접속을 더할 때 잡는다.

- `Publish`는 시각을 모른다. 갖고 있지 않은 연결의 표시를 켜고 때를 "아직 적지 않음"으로 둔다. `JudgePass`가 판정 앞에서 때를 적고, 이어서 `cell_wait_ms`가 지난 레벨의 표시를 모두 끈다. 0이면 같은 패스에 꺼져 기다리지 않는다. 층을 켜면 그 셀을 올릴 때까지 객체가 사라진다.
- `Remove`는 모든 연결의 표시를 지운다. 자리를 다시 써도 남지 않는다.
- `HasCells(연결, 뿌리, 이미 가까움)`: 목록의 레벨마다 연결의 항목을 본다. 항목이 있고 언로드를 보고하지 않았으며 `Closing`이 아니면 갖고 있다. 갖고 있지 않으면, 이미 가깝고 기다리는 중일 때만 지나간다.
- **가진 셀이 바뀌면 그 연결은 다음 판정에 전체 판정을 한다**(`ForceFull`): 로드와 언로드의 보고, `Remove`, 시한이 지남. 한 패스의 여럿은 한 번이 된다. `Publish`에는 하지 않는다. 이미 가까운 것은 기다려 주므로 바뀌지 않고, 새로 들어오는 것은 들어올 때 본다. 셀을 요구하는 객체가 하나도 없거나, 서버가 내보내지 않은 레벨의 보고나 뺌이면 하지 않는다. 언로드를 기다리면 바닥이 없는 채로 `refine_ms`만큼 더 간다.
- **초기 집합은 그 판정 뒤에 찍힌다.** 보고는 `Capture` 앞에서 읽고 `NetServerStart::Advance`는 `JudgePass` 뒤에 돈다. 첫 판정에서는 보고한 셀이 없어 이런 객체가 모두 막힌다. 보고한 패스에 다시 판정하지 않으면, 플레이어가 둘레의 NPC 없이 시작한다.
- 서버가 셀을 내렸다가 다시 올리는 사이에는 그 셀을 세지 않는다. 그 셀을 가진 적 없는 연결도 이때 객체를 받고, 다시 올리면 기다리는 중이 되어 `cell_wait_ms`까지 남는다. 받아들인다. 서버에도 바닥이 없던 동안이다.
- 가깝던 것이 걸어서 갖고 있지 않은 셀로 들어가면 다음 전체 판정(길어야 `refine_ms`)에 나간다. 기다리는 중인 셀이면 남는다.
- 가까움은 문과 따로 정하므로(7.13절), 그룹에 막혀 받지 않던 것도 거리가 맞으면 "이미 가까움"이다. 기다리는 동안 문이 열리면 셀을 올리기 전인 연결에도 온다. 받아들인다. 그 연결에 남겨 둔 옆의 것과 모습이 같고, 길어야 `cell_wait_ms`다. 막으려면 문이 열릴 때마다 셀을 따로 물어야 해서 들어오는 길이 둘이 된다.

## 7.30 NW8e의 단계

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| NW8e1 | 필터(7.25·7.26절), 우선순위(7.27절), `Actor`의 두 함수, 연결 쪽 값 | 아래 |
| NW8e2 | 의존(7.28절) | 원본·대상의 필터 짝. 등록 전, 한쪽만 등록, 껐다 켬, 어느 쪽이든 파괴, 시작 전에 없어진 대상 16개 뒤에 더함, 파괴를 요청한 Actor, 레벨에 놓인 것과 레벨의 언로드, 열일곱째, 두 표와 넘기기의 할당 실패, 딸린 것이 원본이나 대상, 넘긴 뒤의 `RemoveDependency`, 원본이 PlayerController일 때 다른 연결에 새지 않음, World 전환 |
| NW8e3 | 셀(7.29절) | 7.22절의 셀 장면. 더해서: 내용 상자가 겹친 두 셀, 칸 밖으로 나간 건물 위, 2D와 3D 격자(원점이 상자 위 90 cm, 다른 층), 다른 격자의 셀, 자리와 무관한 셀, 뿌리가 바뀐 패스, 껐다 켠 뿌리, 목록의 할당 실패(앞의 목록이 있음과 없음, 그동안의 신뢰 RPC, 번호가 다시 쓰임), 기다리는 시간 0, 한 프레임에 내렸다 올린 레벨, 시한이 다른 두 레벨, 접속하고 첫 판정 뒤에 온 셀 보고와 초기 집합, 언로드 보고의 패스에 나감 |

NW8e1의 시험은 7.22절의 필터·우선순위 장면에 다음을 더한다.

- 단순한 계산과 견주는 무작위: 필터 셋, 조각 1·3·64, 지연 켬과 끔, 등록·해제·이름·값·소유·그룹·붙이기·접속을 섞는다.
- 조각 64에서 조각과 무관하게 묻는 것이 저마다 그 패스에 반영됨(같은 값을 다시 정한 것도).
- 필터 사이의 모든 전환에서 계속 받을 연결의 회차와 신뢰 RPC가 그대로. 한 프레임에 `Always`→`Custom`→`Spatial`, `Custom`→`Always`→`Custom`.
- 감춘 것이 한 번도 가지 않음: 만든 프레임에 지연 있는 필터로 바꿈, 접속한 프레임에 바꿈, 없는 이름으로 바꿈, 첫 자리 읽기의 할당 실패, 이름 항목의 할당 실패(다음 패스에 회복).
- 쓰는 중에 필터를 뺐다 다시 더함(필터 객체는 뺀 직후에 지운다).
- RPC: 숨긴 직후의 `AllClients`가 옛 연결에 가지 않음. 드러내는 프레임과 연결 값을 바꾼 프레임의 신뢰 RPC가 새 연결에서 한 번 돎.
- 이끄는 것과 딸린 것, `Custom` Pawn과 같은 필터의 무기가 모든 패스에서 같은 연결에 감. 값이 다른 무기와 `Spatial` 무기. 실행 중에 붙이고 뗌, 부모의 이름이나 값을 바꿈, 세 단계로 붙음, 소유자가 다른 무기. 이끄는 것이 없어진 프레임과 번호의 재사용.
- `Always` 열차를 탄 `Custom`의 자리가 따라감. 루트를 잃음.
- 의존: 떠나는 중인 `Custom` 원본, 소유한 원본의 답이 "아니오", 조각 64와 지연, 떠나던 `Spatial` 원본이 대상의 지연이 끝나는 패스에 돌아옴.
- 보고 있던 대상이 필터로 숨으면 경고가 한 번 옴.
- World를 바꾼 뒤에도 필터가 남음. 연결 쪽 값은 접속마다 0부터임. 첫 판정 전에 정한 연결 쪽 값이 첫 패스부터 쓰임. `Allows`와 `Weigh` 안에서 바꾸면 끝냄.
