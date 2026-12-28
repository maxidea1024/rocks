# 6. AR3 — root motion

클립 재생 구간의 root 이동을 뽑는다. UE `UAnimSequence::ExtractRootMotion`·`ExtractRootMotionFromRange`(`E/Private/Animation/AnimSequence.cpp:1564–1650`), `FAnimationRuntime::AdvanceTime`(`E/Private/Animation/AnimationRuntime.cpp:1562`), `FRootMotionMovementParams`(`E/Classes/Animation/AnimationAsset.h:680–770`)에 대응한다. root 고정(pose 쪽)은 AR2(5.2절 4)다. additive 클립의 차이값 root와 scale 보정(UE `IsValidAdditive` 분기)은 AR4b(7.6.4절)다.

## 6.1 구간 이동 `ExtractRootMotionFromRange`

```cpp
Transform3f ExtractRootMotionFromRange(const ClipBinding& binding, const ClipPlayback& playback,
                                       double startSeconds, double endSeconds,
                                       const ClipPoseContext& context,
                                       const AdditiveClipInput* additive = nullptr) noexcept;
```

1. root 값: 시작·끝 시간의 root 트랙 표본(`SampleClipPlayback` — `context.interpolation`, 리타깃 없음 — UE `ExtractRootTrackTransform`을 RequiredBones 없이 부른 것). root 트랙이 없으면 둘 다 스켈레톤 기준 root다(UE: 스켈레톤 ref skeleton의 root — 메시 기준이 아니다).
2. `context.rootMotion.useNormalizedScale`이면 두 값의 scale을 1로 둔다(UE 기본 경로).
3. component 공간으로: rootToComponent = 스켈레톤 기준 root의 역(UE `FTransform::Inverse` — scale 성분이 하나라도 |s| > 1e-8이면 `InverseFast`: 회전 = 켤레, scale = SafeReciprocal(s, 1e-8), 이동 = −(켤레.RotateVector(scale⁻¹ · 이동)), 아니면 항등). 시작' = `MultiplyDiscardShear(rootToComponent, 시작)`, 끝' = `MultiplyDiscardShear(rootToComponent, 끝)`(UE `RootToComponent * Start`).
4. 결과 = 끝'.`RelativeToDiscardShear`(시작')(UE `EndTransform.GetRelativeTransform(StartTransform)`).

- 시작'과 끝'은 `ExtractRootTransform(binding, playback, seconds, context, additive)`이 따로 준다. 클립의 한 순간에 메시 컴포넌트가 따라간 변환이다. Motion Warping이 구간의 끝에서 본이 root에서 얼마나 떨어져 있는지 구할 때 쓴다(MotionWarping 4.2절).
- 스켈레톤 기준 root(float)와 rootToComponent는 `ClipBinding`이 만들 때 둔다(`RootReference()`).
- `rootMotion.enable`은 보지 않는다(UE와 같다 — 부르는 쪽이 본다).
- additive 클립은 `additive` 인자로 넘긴다(7.6.4절): root 표본을 기준 root에 대한 차이값으로 바꾸고, `useNormalizedScale`이 꺼져 있으면 scale에 1을 더한다(UE `AnimSequence.cpp:1639–1643`).

## 6.2 재생 이동 `ExtractRootMotion`

```cpp
Transform3f ExtractRootMotion(const ClipBinding& binding, const ClipPlayback& playback,
                              const ClipPoseContext& context, double deltaSeconds,
                              bool looping, const AdditiveClipInput* additive = nullptr) noexcept;
```

`context.seconds`(이번 재생 시작 위치)에서 `deltaSeconds`만큼 움직인 동안의 root 이동이다(UE `ExtractRootMotion` — `DeltaTimeRecord.Delta`·`bLooping`).

1. delta가 0이면 항등이다.
2. 길이 L = `playback.Length()`. 이전 = 현재 = 시작 위치, 남은 이동 = delta.
3. 반복: 현재 += 남은 이동을 [0, L]로 자른다(UE `AdvanceTime(false, …)` — 넘으면 끝남). 조각 `ExtractRootMotionFromRange(이전, 현재)`를 누적한다. 끝남이고 `looping`이면 남은 이동 −= (현재 − 이전), 이전 = 현재 = (역재생이면 L, 아니면 0)으로 하고 계속한다. 아니면 멈춘다.
4. 누적(6.3절)의 변환을 돌려준다.

- UE와 다른 점(UE는 아래 경우 끝나지 않는다 — ensure만): L = 0이고 `looping`이면 실제 이동이 0이라 남은 이동이 줄지 않는다. Rocks는 L ≤ 0이면 항등이다(키 하나 클립 — 움직임이 없다). 시작 위치가 이동 방향의 반대쪽 범위 밖이면(예: 앞으로 재생인데 음수 위치) 첫 조각이 남은 이동을 늘린다. Rocks는 시작 위치를 먼저 [0, L]로 자른다(길이가 다른 클립으로 바꾼 직후 위치가 L을 넘을 수 있다). delta가 유한하지 않거나 L에 비해 너무 커서 남은 이동이 줄지 않으면 끝나지 않는다. Rocks는 유한하지 않은 delta를 계약 위반(`ROCKS_ASSERT`, 항등)으로, 조각 수를 상한 `RootMotionMaxLoopPieces` = 1024로 막는다(넘으면 `ROCKS_ASSERT`, 거기서 멈춤).
- 시간 정밀도: UE는 위치를 float로 다룬다. Rocks는 double이다(표본 시간 선택은 `SampleClipPlayback` 규칙 그대로).
- 반복 넘김 수는 |delta| / L에 비례한다(호출자가 넘기는 delta는 프레임 시간이다).
- `ClipTravel`을 받는 형태도 있다(Rocks 추가 — 8.1절의 "지나간 구간을 받는 형태"). 온전한 바퀴의 이동은 한 번만 뽑아 바퀴 수만큼 누적한다. `context.seconds`는 보지 않는다.

## 6.3 누적 `RootMotionAccumulator`

UE `FRootMotionMovementParams`의 `Set`·`Accumulate`·`GetRootMotionTransform`이다. 가중 누적(`AccumulateWithBlend`·`MakeUpToFullWeight`)·부분 꺼내기(`Consume`)·이동 배율은 7.8절(AR4d)이다.

- 상태: `HasRootMotion()`, `Transform()`(없으면 항등).
- `Accumulate(t)`: 처음이면 t, 아니면 `MultiplyDiscardShear(t, 누적)`(UE `InTransform * RootMotionTransform` — 새 조각을 먼저, 이전 누적을 나중에). 매번 scale을 1로 둔다(UE `RootMotionScale` = (1, 1, 1)).
- `Reset()`: 조각 없음·가중 0·변환 항등으로 되돌린다(UE `Clear()`는 변환을 지우지 않는다 — Rocks는 지운 뒤 읽어도 항등이다).

## 6.4 시험

- 구간: 손 계산 이동(전진·회전 root), root 트랙 없음 → 항등, 스켈레톤 기준 root가 항등이 아님(rootToComponent 적용), 정규화 scale 켬·끔.
- 재생: delta 0, 앞으로·역재생, 끝 넘김(반복 끔 → 끝에서 멈춤, 반복 켬 → 넘김 누적 = 두 조각), 여러 번 넘김, 길이 0 클립, 범위 밖 시작 위치(앞·역 — 잘린 위치와 같은 결과).
- 연결: 기준 root scale ≠ 1(역 scale이 이동에 곱해짐), scale 0(역 = 항등).
- 누적: 첫 조각 그대로, 둘째부터 순서(회전 + 이동 비가환), scale 1.
