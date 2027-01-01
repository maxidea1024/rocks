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

- `Allows`는 송신 패스에서만 불린다. 진단은 저장한 답을 적는다(7.31절). 그 밖의 게임 스레드 코드에서는 필터가 보는 자기 표를 고쳐도 된다.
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

## 7.31 진단과 통계(NW8f)

7.21절이 정한 것을 어디에 두고 어떻게 구하는지다. 규칙은 넷이다.

- **진단은 판정이 쓰는 함수를 부른다.** 판정 함수가 수를 세면 그 줄을 부르는 쪽으로 옮겨 `const`로 만든다. 전체 판정(`WantAll`)과 바로 하는 판정(`WantOne`)은 원래 다른 길이므로, 둘과 진단이 같은 답을 낸다는 것은 7.32절의 시험이 지킨다.
- **부르는 것만으로 상태가 바뀌지 않는다.** 부르기 전과 뒤에 같은 패킷이 나간다.
- **게임의 코드를 부르지 않는다**(6.42절). 필터는 저장한 답을 적는다. 저장하지 않는 `NetPrioritizer`의 값은 적지 않는다. `Allows`와 `Weigh`는 송신 패스에서만 불린다. 그 안에서 진단을 부르면 "판정하는 중"이라고만 적고, 복제를 바꾸거나 다른 연결의 상태를 읽으면 Fatal이다. 반쯤 고친 상태를 읽지 않게 한다.
- **평소에는 객체마다의 일을 더하지 않는다.** 필터에 물은 수만 예외다. 나머지는 패스나 연결마다 몇 번이고, 까닭·순위·칸의 분포는 부를 때 구한다.

### 까닭

`NetInterest`가 답한다. 자리와 시점은 마지막 송신 패스가 읽은 것이다.

```cpp
struct NetInterestWhy {
    // 마지막 판정의 결과다. 묶음이 없는 것도 앞의 것이 남아 뜻이 있다.
    bool isNear = false;
    bool isLeaving = false;
    uint32 leavingMs = 0;
    // 다음 판정이 정한다. 묶음이나 반경이 바뀌었고 아직 격자에 없을 수 있다. 아래는 비어 있다.
    bool isPending = false;
    uint32 root = 0;        // 0이면 묶음이 없다. 아래는 비어 있다
    bool isEverywhere = false; // 자리를 모른다
    double reach = 0.0;     // cm
    uint32 widest = 0;      // 반경을 정한 구성원
    bool isKept = false;    // 이미 가까워 1.1배까지 남는다
    double distances[NetMaxInterestViews] = {}; // 시점마다(cm)
    bool isInRange = false;
    uint32 owned = 0;       // 이 연결이 소유한 구성원
    uint32 pinned = 0;      // 고정한 객체
    uint32 source = 0;      // 끌어온 원본과
    uint32 target = 0;      // 끌려온 구성원
    uint32 shutSource = 0;  // 끌어오는 것이 없을 때, 끌어오려 했지만
    uint32 shutTarget = 0;  // 이 구성원의 문이 닫혀 있던 의존
    bool isBlocked = false; // 셀이 막는다
    bool isWanted = false;  // 지금 판정하면 원한다
};
NetInterestWhy Explain(uint32 connection, uint32 index, const NetInterestGates& gates) const noexcept;
```

- 고정(`FindPinned`), 소유(`FindOwned`), 의존(`FindBringer`)을 찾는 함수는 참·거짓이 아니라 찾은 것의 번호를 답한다. 판정과 진단이 함께 쓴다. `FindBringer`는 대상의 문(그룹, 레벨의 번호)이 닫혀 끌어오지 못한 첫 의존도 알려 준다. `candidates`는 부르는 쪽이 센다. `Explain`은 중간에 끊지 않고 칸을 모두 채운다. `isWanted`는 (고정 또는 소유) 또는 ((거리 또는 의존) 그리고 막지 않음)이다.
- `isPending`은 뿌리가 `InStale`이나 `InChanged`이거나 격자에 없는 것이다(`IsReachKnown`이 거짓). 격자의 빈 자리에는 앞에 그 번호를 쓰던 것의 값이 남아 있어 읽으면 안 된다.
- `isWanted`와 `isNear`가 다를 수 있다. 들어오는 것은 늦어도 다음 전체 판정에서, 나가는 것은 떠남 지연이 지난 뒤의 전체 판정에서 바뀐다. 의존은 원본의 마지막 판정을 보므로, 이번에 범위가 바뀔 `Spatial` 원본의 대상은 어느 쪽으로든 다를 수 있다.

**범위와 레코드가 맞는가**는 `NetServerReplication::MatchesScope(connection, id)`가 참·거짓으로 답한다. `net.why`와 시험이 함께 쓴다. `Live`인 객체만 본다. 끝내는 중인 것은 받던 연결이 마지막 값을 받으므로 언제나 맞다.

| | 맞는 레코드 |
| --- | --- |
| 범위 안 | `Creating`이나 `Present`이고 멈추지 않음. 레벨에 놓인 것이면 `None`과 `Binding`도(번호가 아직 열리지 않았다) |
| 범위 밖 | `None`, `Destroying`, `Binding`, 멈춘 것 |

**최근에 들고 난 것.** 연결마다 256개의 고리에 적는다: 패스, 객체 번호, 들었는지 났는지, 까닭(판정, 셀, 필터의 답, 필터의 등록이 없어짐, 문). 끝난 것은 적지 않는다. "언제 왜 나갔나"는 지금의 상태로 답할 수 없다. 적는 자리는 둘이다. 판정의 결과를 반영하는 곳과 `Rescope`다. `Enter`나 `Leave`의 앞뒤로 받는 중(`Creating`이나 `Present`이고 멈추지 않음)인지가 바뀐 때만 적는다. 등록이나 접속 때문에 처음 드는 것(객체가 자리 잡지 않았거나 연결이 첫 판정 앞이다)과 레벨의 번호가 열리고 닫혀 들고 나는 것은 적지 않는다. 자리는 접속을 더할 때 잡는다. 4 KB다.

### 명령

객체를 찾는 규칙은 `net.object`와 같고 함수 하나로 묶는다. 연결 번호가 있어도 World를 아직 받지 않는 연결이면 그렇게 적는다.

**`net.why <객체> [연결]`.** 연결을 주지 않으면 연결마다 결론만 한 줄씩 적는다. 주면 다음을 모두 적는다.

```text
#4821.0 Door "Door_12" -> connection 3 (server pass 91822)
  level        ok (not placed in one)
  group        ok (none)
  filter       Spatial
  owned        no (owner 1)
  group root   #4821.0, radius 15000 cm (set by #4821.0)
  pinned       no
  distance     too far, limit 15000 cm: 18240 cm from view 0
  depends      nothing in scope brings it
  cells        not required
  recent       left 12 passes ago: judged by distance, owner, pins and dependencies
  => out of scope: too far: 18240 cm from view 0, limit 15000 cm
  record       None
  view 0       (120, 40, 90) from the pawn it plays
```

- `=>` 줄이 결론이다. 막은 것이 여럿이면 모두 적는다(`too far: …; cell "Town_3_4" is not loaded there`). 하나만 고치고 되는 줄 알지 않게 한다. 레벨이 그곳에서 열리지 않은 것은 범위 밖이어도 적는다. 막지 않는 것은 적지 않는다. 끌어오는 것이 이 객체의 문에 막혔으면 적는 것은 그 문이고 거리가 아니다(`depends` 줄이 끌어오려는 것과 닫힌 대상을 적는다). 그룹이 막으면 다음 판정에 든다고 하지 않는다. 범위 안이면 까닭이다(`in scope: kept by the leave delay, 120 ms left`, `in scope: brought by #12.0`). `MatchesScope`가 거짓이면 `BUG: the record does not match`를 붙인다.
- 막는 것은 `BlocksOf`, 받는 까닭은 `ReasonOf` 하나가 답한다. `net.why`와 `net.scope`와 `net.object`의 괄호 안(6.42절)이 함께 쓴다.
- 지금 판정하면 범위와 다를 것도 까닭으로 적는다: 막는 것이 없는데 아직 판정하지 않음(`it comes in at the next full judgement`), 받고 있는데 이제 멀다(`near when it was judged last, but not any more: …`), 떠나는 중인데 다시 가깝다(`…, but it would stay if it were judged now`). 첫 판정 앞의 연결에는 필터가 거절했다고 하지 않고 아직 묻지 않았다고 한다.
- `Spatial`이 아니면 묶음과 거리의 줄을 적지 않는다.
- 끝내는 중이면 받던 연결에만 마지막 값과 끝을 보낸다고 적고, 판정의 줄 없이 송신만 적는다.
- `Custom`은 이름, 지금 받는지, 그것이 어디서 왔는지를 적는다: 필터의 답, 떠남 지연 중(남은 시간), 필터를 바꾸기 전에 받고 있던 것, 자리를 기다림, 아직 묻지 않음, 등록되지 않은 이름, 빌려 온 답(`judgeAs`). 다음에 물을 때까지의 패스는 `AskFilter`의 식을 함수로 떼어 함께 쓴다.
- 셀은 목록의 레벨마다 이름과 상태를 적는다: 갖고 있음, 닫는 중, 보고하지 않음. 뒤의 둘에 기다리는 중이면 남은 시간을 붙이고 "이미 가까운 것만 남긴다"고 적는다. 서버가 내보내지 않은 레벨은 "세지 않음"이다. 목록이 아직 없으면 그것을 적는다.
- 범위 안이면 송신을 이어 적는다. 레코드의 상태와 회차, 갈래(Destroy·Required·Rest·Large), 간격과 차례까지 남은 패스, 기다린 패스, 엔진의 점수(`NetPrioritizer`가 있으면 있다고만), 미룬 것이면 그 종류다. 보낼 것이 있는데 갈래에 없으면 까닭을 적는다. `CanSend`를 까닭을 답하는 함수로 바꾸고 `CanSend`는 그 답이 없음인지만 본다: 확정한 것뿐임, 메시지의 확인을 기다림, 생성이나 파괴의 결말을 기다림, 회차를 다 써 옛 패킷의 결말을 기다림(`held`), 막힘(`blocked`), RPC만 남아 구성의 확정을 기다림, 손대지 않은 레벨 객체의 RPC가 다음 패스가 담을 상태를 기다림, 레벨의 번호가 확인되기를 기다림. 갈래에 있어도 첫 상태를 담지 못했거나 큰 레코드가 대기열의 자리를 기다리면 덧붙인다.
- 연결의 줄 하나: 마지막으로 줄을 세운 것이 몇 패스 앞인지, 그때 차례가 온 것과 남은 것의 수. 0패스 앞이 아니면 그 뒤로 보내지 못한 것이므로(예산이 없거나 전송 장부가 찼다) `net.conn`을 보라고 적는다. 접속한 뒤 한 번도 세우지 않았으면 그렇게 적는다. 대역을 쓰는 것은 `net.top objects <연결>`이 답한다.
- 시점마다 그것이 어디서 왔는지(시점 대상, 떠나는 시점 대상, Pawn, 게임이 정한 자리, 마지막 자리, `AddView`)와 고정한 까닭은 `NetServerViews`만 안다. `NetHost`가 이어 적는다. 시점을 만들 때 까닭을 함께 적어 둔다.
- 서버는 확정했는데 화면에 없으면 받는 쪽의 일이다. 확정한 것이면 끝에 `net.object`를 그 클라이언트에서 보라고 적는다.

**`net.scope <연결>`.** 그 연결이 받는 것의 목록이다. 객체를 아직 모를 때 여기서 시작한다. 타입마다 받는 수와 까닭(거리, 소유, 고정, 의존, `Always`, 필터, 떠나는 중)의 수, 막힌 것의 까닭마다의 수(닫힌 레벨도 든다), 보낼 것 가운데 가장 오래 기다린 스물(번호, 이름, 기다린 패스, 간격), 최근에 들고 난 것 스물이다.

**`net.grid`.** 층마다 칸의 크기, 묶음의 수, 쓰는 칸의 수, 가장 몰린 칸의 수. 층을 통틀어 몰린 칸 열 개(가운데 좌표, 수, 하나의 이름). 묶음의 반경을 정한 구성원의 타입 가운데 넓은 열 개와 그 묶음의 수. 뿌리의 타입이 아니다. 넓은 것이 붙은 부속이면 뿌리의 타입을 고쳐도 줄지 않는다. 다음 패스에 격자에 넣을 묶음의 수. 자리를 모르는 묶음과 묶음이 없는 `Spatial`의 수와 앞의 열 개. 반경이 가장 큰 칸에 맞게 줄어든 묶음의 수. 연결마다 시점의 둘레 아홉 칸에 든 묶음의 수. `NetInterest`는 이름을 모르므로 방문 함수로 주고 글은 `NetServerReplication`이 쓴다. 칸을 세려면 (층, 칸)으로 정렬할 임시 자리가 필요하다. 객체 65,536개면 1 MiB쯤이다. 없으면 `OutOfMemory`이고 상태는 그대로다.

**`net.filters`.** 이름, 등록되었는지, 쓰는 객체의 수, 조각, 지금까지 물은 수와 마지막 패스에 물은 수, 한 번에 걸린 시간. 시간은 `AskFilter`의 loop 하나(객체 하나와 모든 연결)를 재되 필터마다 61번에 한 번만 잰다. 2의 거듭제곱이면 조각과 맞물려 늘 같은 객체를 잰다.

**`net.object`**에는 뿌리·층·반경의 한 줄과 연결마다 `near`·`leaving`만 더한다. 나머지는 `net.why`에 있다.

새 명령 넷은 `net.server.exec`의 허용 목록(보기만 하는 것)에 넣는다. 클라이언트에서 부르면 서버만 안다고 답하고 그 길을 알려 준다. 객체를 찾는 일과 표시 이름은 `NetGame`의 `NetObjectLookup`에 있다. 여러 객체를 적는 글은 `NetObjectLabels`로 이름을 하나씩 묻는다.

### 통계

| 이름(`net.` 생략) | 종류·범위 | 뜻 |
| --- | --- | --- |
| `interest.cell_moves`(처음 놓은 것은 넣지 않음)·`candidates`·`instant`·`instant_deferred`·`full`·`full_forced` | counter, H | `NetInterestCounts`. `Judge` 바로 뒤에 한 번 더한다. `NetInterestCounts`는 `Judge`마다 0부터다 |
| `interest.everywhere` | gauge, H | 자리를 모르는 묶음. 격자가 센다 |
| `interest.scope_size` | gauge, C | 받는 중인 `Live` 객체 |
| `interest.leave_pending` | gauge, C | 떠나는 중인 `Live` 객체. 소유한 것은 필터가 거절해도 나가지 않으므로 넣지 않는다 |
| `interest.entered`·`left` | counter, C | 최근 고리에 적은 수. 접속·등록·끝남·레벨의 내림은 들지 않으므로 둘의 차가 `scope_size`의 변화와 같지는 않다 |
| `priority.unsent_passes` | gauge, C | 마지막으로 줄을 세운 뒤의 패스. 0이면 아래의 셋이 이번 패스의 값이다. 예산이 없거나 전송 장부가 차면 `WriteFrames`가 불리지 않아 셋이 그만큼 묵는다. 이번에 막혔는지는 보낸 뒤에야 알므로 `NetSessionServer::Send` 뒤에 넣는다 |
| `priority.pending`·`starved`·`max_wait_ticks` | gauge, C | 마지막으로 줄을 세운 때의, 차례가 온 `Rest`의 수와 오래 기다린 수와 가장 오래 기다린 패스 |
| `priority.deferred` | counter, C | 미룬 것을 맨 앞에 실어 나간 패킷. 미룬 차례였어도 그것이 들지 않았으면 세지 않는다 |
| `lod.skipped` | counter, C | 차례가 아니라 넘긴 (객체, 패스). 필수 객체도 센다. 한 패스에 줄을 다시 세워도 한 번만 센다 |

- 관심의 것은 `Replicate`가 판정 뒤에 연결마다 넣는다. 송신에 달리지 않는다. 우선순위의 것은 `WriteFrames` 뒤에 넣는다. `NetServerReplication`은 counter를 연결을 더한 때부터의 누적으로 답하고, `NetServerHost`가 앞에 넣은 값과의 차를 더한다. 읽어도 바뀌지 않으므로 진단이 함께 쓴다.
- `scope_size`와 `leave_pending`은 한 패스에 연결 하나씩 돌아가며 레코드를 훑어 센다. 상태를 바꾸는 자리가 아홉이라 하나만 빠뜨려도 끝내 틀린 수가 된다. 접속이 100이면 100패스에 한 번 새 값이다.
- World를 바꾸면 gauge는 0으로 되돌리고 counter는 이어진다.
- 사용자 필터는 이름이 실행 중에 정해지므로 통계에 넣지 않는다(`rpc.<이름>`과 같다). `priority.whole_packets`도 두지 않는다. 송신 규칙 안쪽의 수이고 연결이 정한다. 단계마다의 시간은 NW9의 `tick.stage.*`가 잰다.
- 연결의 이벤트 이력에 `ScopeChanged`(들어온 수, 나간 수)를 더한다. 1초마다 보고, 그동안의 합이 100을 넘으면 적는다. 붐비는 곳을 지날 때 다른 사건을 밀어내지 않게 한다. `NetConnection`에 공개 함수 `NoteScopeChange`를 둔다. 모르는 종류를 만난 옛 도구가 손상된 파일이라고 하지 않게 `CaptureFormatVersion`을 올린다.

**그리기는 NW13으로 미룬다.** 게임 서버는 전용 서버뿐이라 화면이 없다. `net.debug.draw_grid`와 `net.debug.draw_scope`는 서버의 디버그 도형을 `Developer` 연결에 보내는 길(10.12절)과 함께 만든다. 그때까지 `net.scope`와 `net.grid`의 글로 본다.

## 7.32 NW8f의 단계

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| NW8f1 | 최근에 들고 난 것, `MatchesScope`, 통계, 이벤트 | 표의 줄마다 정한 배치의 값: 들고 남, 멈췄다 돌아옴, 이미 멈춘 것에 다시 온 `Leave`, 등록·접속·끝남이 들지 않음, 떠나는 중에 끝난 것, 256개를 넘김, 차례가 아닌 것, 한 패스에 줄을 두 번 세움, 예산이 없는 패스가 이어짐, World 전환. `scope_size`를 훑어 센 수와 견줌 |
| NW8f2 | `Explain`, 명령 넷, `net.object`의 줄 | 막는 까닭과 가깝게 하는 까닭마다 하나씩, 막은 것이 둘인 것, 셀의 상태마다, 보내지 않는 까닭마다, 끝내는 중, 묶음이 바뀐 직후(앞에 그 번호를 쓰던 것의 자리를 읽지 않음), `Allows` 안에서 부름, 받지 않는 연결. 부르기와 부르지 않기로 같은 seed를 돌린 패킷이 byte까지 같음. 할당 실패. `NetInterest`의 무작위 시험에서 전체 판정을 한 연결은 `Judge` 직후 묶음이 있는 모든 객체에서 `isWanted == (isNear && !isLeaving)`. 바로 하는 판정만 한 패스에는 `isWanted`가 거짓인데 가까운 것만 있을 수 있음 |
| NW8f3 | 전체 무작위 시험 | 아래 |

**전체 무작위 시험.** 이동, 순간이동, 붙임, 소유, 그룹, 필터, 의존, 셀, 시점과 고정, 등록과 끝남, 접속과 끊김, 신뢰 RPC, 손실과 순서 바뀜, 느린 회선, 할당 실패를 섞고 10·20·60 Hz로 돌린다. 기대값은 엔진의 판정을 쓰지 않는다. 자리·소유·그룹·필터의 답·셀·의존만으로 따로 셈한다. 같은 bit를 읽어 견주면 판정이 틀려도 함께 틀려 통과한다.

패스마다 본다.

- **문이 닫힌 것은 그 패스에 범위에서 빠진다.** 감춘 것이 새지 않는다는 약속이다. `Custom`은 필터가 아니라고 답하고 떠남 지연이 지난 때부터다.
- 가까워야 할 까닭(반경 안, 소유, 고정, 의존)과 열린 문과 셀이 `refine_ms`와 한 패스보다 오래 이어졌으면 범위 안이다.
- 1.1배 밖이고 다른 까닭이 없는 채로 한도보다 오래 있었으면 범위 밖이다. 한도는 아래에 있다. 의존은 사슬의 길이만큼 더 준다.
- 까닭이 없어졌어도 떠남 지연이 지나기 전에는 남아 있다. 받던 것은 1.1배 안에 있는 동안 남아 있다.
- 받지 않던 것은 반경과 1.1배 사이에서 들지 않는다. 셀이 없으면 새로 올린 셀을 기다려 주는 동안에도 들지 않는다.
- 연결이나 객체의 필터 값을 바꾸면 조각의 차례와 무관하게 그 패스에 묻는다. 필터의 이름을 바꾸면 떠남 지연도 없다.
- `MatchesScope`가 모든 짝에서 참이다. `net.why`의 결론이 그것과 어긋나지 않는다.
- `net.why`가 적은 막는 까닭이 자리·문·필터·셀로 따로 셈한 것과 같다. 막는 것은 모두 있고 막지 않는 것은 없다. 레벨에 놓인 구성원은 레벨과 그룹으로 견준다. 셈의 끝자리나 필터의 차례 때문에 어느 쪽인지 알 수 없는 것은 넘긴다.
- 바꾸고 아직 판정하지 않은 때(콘솔이 도는 때다)에 진단을 모두 불러도 결론이 레코드와 맞고 까닭이 비지 않는다.
- `IsSeenWith`가 참인 짝은 자식을 받는 중인 연결이 부모도 받는 중이다. 부모의 번호가 아직 가는 중인 것과 끝내는 중인 자식은 뺀다(7.15절).
- 계속 범위 안이던 짝은 다시 만들지 않는다.
- 신뢰 RPC는 부른 때부터 받을 때까지 범위 안이던 짝에서 객체마다 부른 순서대로 한 번씩이다. 나머지는 많아야 한 번이고 버린 까닭이 세어진다.

변경과 손실을 멈춘 뒤 본다.

- 셈한 패스 안에 모든 연결이 `IsSettled`다. 셈은 밀린 byte와 회선의 속도와 가장 긴 간격으로 한다.
- 두 쪽의 `DescribeState`가 같다.

같은 seed를 두 번 돌리면 패킷이 byte까지 같다. 한쪽만 진단을 모두 불러도 같다.

**기대값의 규칙.** 모형이 엔진과 어긋날 때마다 7.12–7.30절로 가려 정한 것이다.

- 전체 판정은 n = `refine_ms` ÷ tick을 반올림한 패스마다 한 번이고 적어도 1이다. 까닭이 생긴 것은 n패스 안에 든다. 까닭이 없어진 것은 n + n × ⌈(`leave_delay_ms` + 1) ÷ (n × tick)⌉패스 안에 난다. 나가는 것은 전체 판정에서만 정하므로 떠나기를 시작하는 데 한 바퀴, 지연이 지난 뒤의 전체 판정까지가 나머지다.
- 의존의 대상도 자기 문이 열려 있어야 묶음을 데려온다. 고정과 소유는 문과 무관하게 묶음을 원하고, 문이 닫힌 구성원만 빠진다.
- 서로 끌어오는 고리와 한 묶음 안에서 끌어오는 것은 까닭이 되지 않는다. 다른 까닭이 없으면 제때 나간다. 스스로 까닭이 있는 원본에서 넓혀 가는 가장 작은 고정점이다.
- 까닭을 잃은 원본도 다음 전체 판정까지는 가깝다. 그동안 더한 의존은 대상을 데려온다.
- 소유하면 그 자리에서 든다. 패스 사이에 소유했다 넘겨도 떠남은 그때부터 센다.
- 가깝던 것이 묶음에 들면 묶음 전체가 가까워지고 떠남을 다시 센다.
- 뿌리까지의 거리는 100 cm로 올림한다(7.15절). 바깥 경계는 그만큼 넉넉하다.
