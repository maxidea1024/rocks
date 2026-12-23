# 7. 슬롯 블렌드

## 7.1 슬롯 하나의 결과

```cpp
struct AnimationSlotPlayback {
    const AnimationCompositionData* composition = nullptr;
    const AnimationCompositionBinding* binding = nullptr;   // 메시 하나와의 연결
    uint32 track = 0;                // 이 슬롯을 쓰는 트랙
    float position = 0.0f;           // 타임라인 위치
    bool atSectionEnd = false;       // 위치가 지금 섹션의 끝과 같은지
    float weight = 0.0f;
};

Result<void> EvaluateAnimationSlot(
    const PoseSkeleton& bones, const RequiredBones& required,
    Span<const AnimationSlotPlayback> playbacks, bool extractRootMotion,
    Span<const Transform3f> source, const CurveSet& sourceCurves,
    Span<Transform3f> out, CurveSet& outCurves, AnimationSlotScratch& scratch) noexcept;
```

`EvaluateAnimationSlot`은 바탕 pose와 그 슬롯을 쓰는 재생들을 받아 새 pose를 낸다. 규칙은 UE와 같다.

1. 그 슬롯을 쓰는 모든 재생의 가중을 더한다. 가산 재생도 넣는다. 합이 1을 넘으면 모든 가중을 합으로 나눈다.
2. 바탕 pose의 가중은 1에서 가산이 아닌 재생의 가중 합을 뺀 값이다. 바탕과 가산이 아닌 재생을 이 가중으로 블렌드한다.
3. 가산 재생을 시작한 순서대로 그 위에 더한다. `playbacks`는 시작한 순서로 준다.
4. 커브도 같은 가중으로 블렌드한다. 한 재생 안에서 컴포지션과 클립에 같은 이름의 커브가 있으면 컴포지션의 값을 쓴다. 컴포지션의 커브는 타임라인 위치에서 읽으므로 짧은 트랙이 끝난 뒤에도 계속 변한다.

예를 들어 가산 재생과 가산이 아닌 재생의 가중이 모두 1이면 각각 0.5가 되고 바탕도 0.5가 된다.

가중의 합이 0.00001 이하면 바탕을 그대로 복사한다. 가중이 그 이하인 재생은 합에만 넣고 평가하지 않는다. 가산이 아닌 재생이 모두 그러면 바탕을 복사하고, 바탕의 가중이 그러면 바탕을 읽지 않는다.

**위치에서 클립 시간 찾기.** `FindAnimationCompositionClip(track, position, atSectionEnd)`이 세그먼트, 반복, 클립 시간을 준다. 두 세그먼트나 두 반복이 만나는 시간에는 뒤의 것을 쓰고, `atSectionEnd`면 앞의 것을 쓴다(4.2절). 재생 위치가 float이므로 경계도 float로 바꿔 비교한다. 그러지 않으면 세그먼트가 바뀌는 자리에서 시작하는 섹션의 첫 프레임에 앞 세그먼트의 마지막 pose가 나올 수 있다. 트랙이 끝난 뒤에는 마지막 세그먼트의 끝이다. 세그먼트가 없는 트랙은 그 슬롯을 쓰지 않는 것으로 보고, 가중의 합에도 넣지 않는다. UE와 같다.

`atSectionEnd`는 위치가 지금 섹션의 끝과 같을 때 참이다. 끝에 머물러 있을 때만이 아니다. 경과 시간은 아직 섹션 안인데 float로 바꾼 위치가 섹션 끝이 되는 프레임이 있고, 역재생은 섹션 끝에서 들어간다. 이때 뒤 세그먼트를 쓰면 다음 동작의 첫 pose가 한 프레임 보인다. 역재생으로 섹션의 시작에 멈춘 경우는 거짓이다. 그 자리는 이 섹션에 있는 세그먼트의 시작이기 때문이다.

**root 고정.** `extractRootMotion`이 참이면 `rootMotion.enable`을 켠 클립의 root를 고정한다. `RootMotionMode`가 `None`이 아닐 때 켠다(8.3절).

**버퍼.** 재생마다 필요한 pose와 커브는 `AnimationSlotScratch`에 둔다. 컴포넌트가 하나를 계속 쓰면 프레임마다 할당하지 않는다. `source`와 `out`은 다른 버퍼다. 가지 마스크를 쓰는 레이어(7.2절)는 둘 다 필요하기 때문이다. 필요 본의 평가 목록 밖 칸은 건드리지 않는다.

**유효하지 않은 가산.** 기준 클립이 비어 있는 가산 클립은 pose를 바꾸지 않는다(4.3절). 평가 함수는 매번 알리지 않는다. 재생하는 쪽이 로드가 끝났을 때 `IsValidAdditive`로 보고 한 번 Warning을 낸다.

`BlendPoses`, `AccumulateAdditive`, `EvaluateClipPose`, `EvaluateAdditiveClipPose`를 그대로 쓴다. 새로 만드는 것은 가중 계산과 세그먼트 찾기다.

## 7.2 그래프가 없을 때의 슬롯 레이어

컴포넌트의 `slotLayers`가 슬롯을 어떤 순서로, 어느 본에 덮을지 정한다.

```cpp
struct AnimationSlotLayer {
    Name slot;
    Array<BranchFilter> branches;    // 비어 있으면 온몸
};
```

- 기본값은 온몸을 덮는 `DefaultSlot` 레이어 하나다.
- 상체만 재생하려면 `UpperBody` 레이어를 만들고 `branches`에 척추 본을 넣는다. 가지 마스크는 `AnimationRuntime`에 이미 있다.
- 바탕은 단일 클립 결과이고, 클립이 없으면 참조 pose다.
- 재생한 컴포지션의 슬롯이 어느 레이어에도 없으면 시간, 이벤트, 통지는 정상으로 진행하고 pose만 바뀌지 않는다. 처음 한 번 Warning을 낸다.
- 애니메이션 그래프를 쓰는 컴포넌트는 `slotLayers`를 읽지 않는다. 그래프의 슬롯 노드가 `EvaluateAnimationSlot`을 부른다.

`BranchFilter`는 지금 리플렉션 타입이 아니므로 ACM6b에서 저장 가능하게 만든다.
