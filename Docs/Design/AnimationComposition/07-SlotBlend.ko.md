# 7. 슬롯 블렌드

## 7.1 슬롯 하나의 결과

`EvaluateAnimationSlot`은 바탕 pose와 그 슬롯을 쓰는 재생들을 받아 새 pose를 낸다. 규칙은 UE와 같다.

1. 그 슬롯을 쓰는 모든 재생의 가중을 더한다. 가산 재생도 넣는다. 합이 1을 넘으면 모든 가중을 합으로 나눈다.
2. 바탕 pose의 가중은 1에서 가산이 아닌 재생의 가중 합을 뺀 값이다. 바탕과 가산이 아닌 재생을 이 가중으로 블렌드한다.
3. 가산 재생을 시작한 순서대로 그 위에 더한다.
4. 커브도 같은 가중으로 블렌드한다. 한 재생 안에서 컴포지션과 클립에 같은 이름의 커브가 있으면 컴포지션의 값을 쓴다.

예를 들어 가산 재생과 가산이 아닌 재생의 가중이 모두 1이면 각각 0.5가 되고 바탕도 0.5가 된다.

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

`BranchFilter`는 지금 리플렉션 타입이 아니므로 ACM6에서 저장 가능하게 만든다.
