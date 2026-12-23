# 8. 이벤트와 root motion

## 8.1 이벤트

```cpp
Result<void> ExtractAnimationCompositionEvents(
    const AnimationCompositionData& composition, Span<const AnimationCompositionRange> ranges,
    Array<AnimationCompositionEventHit>& out) noexcept;
```

컴포지션 자체의 이벤트와 모든 슬롯 트랙의 클립 이벤트를 함께 뽑는다. 결과에는 이벤트가 어디서 왔는지(자체 또는 트랙·세그먼트·클립)와 일어난 경과 시간이 들어간다.

**언제 나는가**

- 클립 이벤트는 세그먼트의 시작, 배율, 반복을 적용한 타임라인 시간으로 뽑는다. 클립 안의 경계 규칙은 `ExtractClipEvents`를 그대로 따른다.
- 섹션 시작과 같은 시간에 놓인 자체 이벤트는 바로 앞에 놓인 섹션에 속한다. 그 섹션으로 바로 이동하면 나지 않는다. 역재생에서도 같다. 0초의 이벤트는 첫 섹션에 속한다. UE와 같다.
- 끊긴 재생은 새 이벤트를 내지 않는다. 이미 시작한 구간 이벤트의 끝은 낸다. 스스로 블렌드 아웃 중인 재생은 이벤트를 계속 낸다.

**어떤 순서로 부르는가**

- 확률, 가중, LOD, 전용 서버로 거르는 일은 기존 `QueueClipEvents`가 한다. 가중은 프레임 앞뒤 값 중 큰 것을 쓴다.
- 재생마다 `ClipEventStateTracker`를 하나씩 둔다. 같은 클립을 두 재생이 쓰면 이벤트도 따로 난다. 한 재생의 두 트랙이 같은 클립을 쓰면 구간 이벤트는 하나로 합친다.
- 한 재생 안에서는 기존 순서대로 일반 이벤트, 구간 이벤트의 끝, 시작, 진행 순으로 부른다. 일반 이벤트끼리는 일어난 시간 순서다. 같은 시간이면 자체 이벤트, 트랙, 세그먼트, 이벤트 번호 순이다.
- 게임 코드는 기존 `clipEvent`로 받는다. `SkeletalMeshClipEvent`에 핸들을 더하고, 단일 클립 재생에서는 빈 핸들이다.

구간 이벤트가 한 프레임 안에 끝났다가 다시 시작하면 끊기지 않고 이어진 것으로 본다. 단일 클립의 반복 재생과 같고 UE와도 같다. 매번 정확히 구분해야 하는 판정은 일반 이벤트나 즉시 이벤트를 쓴다.

## 8.2 즉시 이벤트

즉시 이벤트는 콤보처럼 "이 시점까지 입력이 있으면 다음 섹션으로"를 판단할 때 쓴다. 처리기가 섹션을 옮기면 그 프레임의 남은 시간이 새 섹션에서 흐른다.

- 같은 시간에 여럿이면 이벤트 번호 순으로 모두 부른다. 앞 처리기가 위치를 옮기거나 재생을 정지하면 나머지는 부르지 않는다.
- 구간 이벤트도 즉시 이벤트로 쓸 수 있다. 시작과 끝을 닿는 순간에 부르고, 진행은 프레임마다 한 번 부른다. 진행 중에 재생이 끊기면 끝을 바로 부른다.
- 순수 함수는 처리기를 부를 수 없으므로 네트워크 예측은 처리기가 바꾼 시점을 새 시작으로 삼아 다시 계산한다.

## 8.3 root motion

```cpp
Transform3f ExtractAnimationCompositionRootMotion(
    const AnimationCompositionData& composition, const AnimationCompositionBinding& binding,
    Span<const AnimationCompositionRange> ranges) noexcept;
```

첫 슬롯 트랙의 세그먼트에서만 뽑는다. 클립의 `rootMotion.enable`이 꺼진 세그먼트는 움직임이 없다. 컴포넌트의 `RootMotionMode`가 쓰는 방식을 정한다.

| 값 | 뜻 | UE |
|---|---|---|
| `None` | 뽑지 않는다. root 본의 움직임이 pose에 남는다 | `NoRootMotionExtraction` |
| `Discard` | pose에서 빼고 버린다 | `IgnoreRootMotion` |
| `Everything` | 단일 클립과 컴포지션에서 뽑아 가중대로 블렌드한다 | `RootMotionFromEverything` |
| `AnimationCompositionsOnly`(기본) | 컴포지션에서만 뽑고 가중을 곱하지 않는다 | `RootMotionFromMontagesOnly` |

`AnimationCompositionsOnly`에서는 활성인 재생만 캐릭터를 움직인다. 6.3절 규칙 때문에 그런 재생은 많아야 하나다. 블렌드 아웃을 시작하면, 스스로 시작한 것이든 끊긴 것이든, 바로 움직임을 멈춘다. 가중이 없으므로 시간을 어떻게 나눠도 결과가 같다.

`Everything`은 가중이 시간에 따라 변해서 프레임 길이에 따라 결과가 조금 달라진다. 같은 결과가 필요하면 고정 tick마다 한 번씩 뽑는다. 네트워크 예측이 이렇게 한다.

캐릭터에서는 `CharacterMovement`가 이동 직전에 애니메이션 시간을 진행시키고 모인 root motion을 가져간다. 지금 "root motion 없음"으로 비워 둔 분기(CR19)를 이때 채운다. 다른 Actor에서는 컴포넌트가 Actor의 transform에 바로 적용한다.

## 8.4 전용 서버

- 시간만 진행하면 섹션, 이벤트, root motion, 통지가 모두 나온다. pose는 계산하지 않는다. `OnlyTickAnimationCompositionsWhenNotRendered`가 이 방식이다.
- 지금 `VisibilityBasedPoseTick`은 값과 상관없이 항상 pose를 계산한다. 화면에 보이는지를 렌더러(RS12)가 아직 알려 주지 않기 때문이다. 전용 서버는 렌더링하지 않으므로 항상 "보이지 않음"이다. 그래서 서버 쪽은 RS12를 기다리지 않고 ACM6에서 구현한다. `triggerOnDedicatedServer`로 이벤트를 거르는 연결도 이때 한다.
- 무기 판정처럼 특정 본의 위치가 필요하면 본 목록을 주고 `EvaluateAnimationCompositionBones`를 부른다. 그 본과 조상 본만 계산한다.
- 전용 서버라고 해서 방식을 몰래 바꾸지 않는다. 컴포넌트 설정이 정한다.

## 8.5 네트워킹 요구와 대응

[게임 네트워킹](../GameNetworking/09-Prediction.ko.md) 9.15절의 재생 동기화에 필요한 여덟 가지와 대응하는 절이다.

| 요구 | 이 문서 |
|---|---|
| 1. 임의 위치·섹션에서 시작, 위치·배율 변경, 이벤트 선택 | 6.1, 6.5 |
| 2. 시간으로 섹션·위치·끝 구하기 | 5.1 |
| 3. pose 없이 이벤트·root motion 뽑기 | 5.2, 8.1, 8.3 |
| 4. 재생 가중도 시간으로 구하기 | 5.4. 이어받기는 6.1 |
| 5. 전용 서버는 시간만 진행 | 8.4 |
| 6. 재생마다 다른 번호 | 6.1 |
| 7. 섹션·슬롯의 안정된 식별자 | 이름이 정본이다. 에셋을 다시 저장해도 뜻이 같다 |
| 8. 블렌드 아웃 시간을 정해 정지하기 | 6.1, 6.4 |

9.15절과 맞춘 것은 다음과 같다(게임 네트워킹 개정 21부터).

- 동시 재생 상한은 활성 재생으로 세어 4개다. 이 제한은 네트워크로 보내는 재생에만 있다.
- 재생 기록은 재생 중에 바꾼 섹션 연결을 8개까지 담는다. 이 제한도 네트워크로 보내는 재생에만 있다.
- 예측 이동은 고정 tick마다 root motion을 한 번씩 뽑는다.
- 재생 기록은 마지막으로 시작한 블렌드의 종류(블렌드 인, 자동 블렌드 아웃, 끊김), 시작 tick, 그때의 가중, 실제로 걸리는 시간, 곡선 종류를 담는다. 늦게 접속한 쪽은 이 값을 `resume`으로 넘겨 같은 가중을 얻는다. 기록에는 커브 에셋이 없으므로, 곡선이 Custom인데 커브가 비어 있으면 컴포지션 에셋에 있는 같은 방향의 커브를 쓴다. 에셋에도 없으면 오류다. 재생할 때 따로 넘긴 커브는 네트워크로 보내지 않는다.
- 가중은 시작 가중, 지난 시간, 블렌드 시간, 곡선만으로 정해진다. 서버와 클라이언트가 같은 값을 얻도록 양쪽 모두 전송용으로 줄인 시작 가중(16비트)으로 계산한다.
