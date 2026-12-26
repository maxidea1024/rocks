# 애니메이션 블렌드

기준일: 2026-12-26, 개정 10(10장 — 편집기의 AB8a 구현). 단계는 AB1–AB8([8장](08-StagesTests.ko.md)), 결정은 ABD1–ABD19([9장](09-Decisions.ko.md))이다.

애니메이션 블렌드(`AnimationBlend`)는 클립을 축 위의 점에 놓고, 입력 값에 가까운 클립들을 섞어 재생하는 에셋이다. 속도와 방향으로 걷기와 달리기를 섞는 것이 대표적인 쓰임이다. UE 5.8의 Blend Space(1D, 2D, Aim Offset)에 대응한다.

바탕이 되는 문서:

- [애니메이션 런타임](../AnimationRuntime/README.ko.md): 클립 평가, 블렌드, 이벤트, 동기 마커, root motion 함수
- [애니메이션 컴포지션](../AnimationComposition/README.ko.md): 블렌드 위에 덮는 재생
- [애니메이션 그래프](../AnimationGraph/README.ko.md): 블렌드를 노드로 쓰는 그래프(설계)
- [엔진 런타임](../EngineRuntime/38-SkinnedMeshComponents.ko.md) 38.10절: `SkeletalMeshComponent`의 단일 재생

UE 근거는 5.8.4 소스다. 경로는 `Engine/Source/Runtime/Engine/` 아래다.

| 내용 | 위치 |
|---|---|
| 에셋, 시간 진행, 표본 찾기, 가중 완화 | `Private/Animation/BlendSpace.cpp` |
| 삼각 분할과 격자 | `Private/Animation/BlendSpaceHelpers.cpp`, `BlendSpace1DHelpers.cpp` |
| 입력 완화 | `Private/Animation/AnimInterpFilter.cpp`(`FFIRFilterTimeBased`) |
| 단일 재생 | `Private/Animation/AnimSingleNodeInstanceProxy.cpp` |

## 목차

- [1. 요약과 범위](01-Summary.ko.md)
- [2. 용어](02-Terms.ko.md)
- [3. 에셋](03-Asset.ko.md)
- [4. 표본 찾기](04-Sampling.ko.md)
- [5. 완화](05-Smoothing.ko.md)
- [6. 재생](06-Playback.ko.md)
- [7. UE와 다른 점](07-UeDifferences.ko.md)
- [8. 단계와 시험](08-StagesTests.ko.md)
- [9. 결정](09-Decisions.ko.md)
- [10. 편집기 세부](10-EditorDetail.ko.md)

## 개정 기록

- 개정 10(2026-12-26): AB8a를 구현했다. 문제를 모을 때 건너뛰는 규칙(10.3.5절)과 초안의 세부를 적었다: 이미 겹친 짝과 그대로 둔 칸은 보지 않는다, 0칸인 축은 넓힐 수 없다, 범위 밖의 표본은 눈금에 붙이기에서 빠진다(10.3.2, 10.3.3절). 편집기 전용 필드의 임포트는 [Unreal 교환 23장](../UnrealExchange/23-AnimationBlend.ko.md)에 있다.
- 개정 9(2026-12-26): 편집기 설계의 리뷰를 반영했다(10장). 분석은 원본에서 만든 자료로 하고(ABD19), 눈금에 붙이기는 바뀌는 것이 없을 때까지 되풀이한다. 범위 밖과 감싸는 축, 무효한 축을 연 때, 여럿을 놓을 때의 자리를 정했다. 멈춘 동안에도 완화가 진행하므로 완화를 다시 시작하는 함수를 없앴다.
- 개정 8(2026-12-26): 편집기(AB8)의 세부 설계를 더했다(10장). 편집 계산, 클립 분석, 격자 화면, 미리 보기를 여섯 단계로 나눴다. 편집기 전용 필드(3.1절)와 결정 ABD12–ABD18(9장)을 더했다.
- 개정 7(2026-12-25): 나눈 진행의 규칙을 더했다(6.1절).
- 개정 6(2026-12-25): AB7을 구현했다. 교환 형식과 임포터의 규칙은 [Unreal 교환 23장](../UnrealExchange/23-AnimationBlend.ko.md)에 있다. 단계표에 상태를 적었다(8.1절). 그래프 문서를 이었다(1장).
- 개정 5(2026-12-25): AB6의 리뷰를 반영했다. 끝에서 `IsPlaying()`을 끄는 것은 컴포넌트의 몫이고, 다시 재생해도 앞서 지나온 구간의 이벤트가 남으며, `OverrideAnimationData`는 입력을 0으로 되돌린다(6.1, 6.6절). 본별 프로필의 `BlendMask` 방식을 더했다(5.2절). 가산 에셋의 경고 차이를 적었다(7장).
- 개정 4(2026-12-25): AB5의 리뷰를 반영했다. 반복하지 않는 재생에서 끝을 지난 표본의 마커 좌표, 반복 여부가 바뀔 때, 본별 가중만 남은 표본, `matchMarkerPhases`가 뛰는 순간의 이벤트를 정했다(6.2, 6.3절). AB6을 구현하며 컴포넌트의 규칙을 정했다. 시작 입력, 끝난 뒤의 `IsPlaying()`, 멈춘 뒤의 완화, root 고정이다(6.6절). UE와 다른 점을 더했다(7장).
- 개정 3(2026-12-25): AB5를 구현하며 고쳤다. 지난 마커를 이름으로 따라가는 대신 마커 좌표를 쓴다. 겹친 마커, 반복하지 않는 재생의 처음과 끝, `matchMarkerPhases`의 시작 시간과 뛰는 때, `SetPosition`에서 다시 맞추기를 정했다(6.2절). 짧은 프레임의 입력을 합치는 방법(5.1절), 완화를 시작하는 기준(5.2절), 두 비율을 함께 곱하는 방법(5.3절)을 고쳤다. UE와 다른 점을 더했다(7장).
- 개정 2(2026-12-25): AB1부터 AB4까지 구현하며 고쳤다. 축 이름은 `Name`, 본별 속도의 기본값은 6, `axes`의 기본값은 비어 있음, 한 장의 시간과 축 폭의 규칙(3장). 직선 판정, 삼각형을 조금 벗어난 입력, 옮겨 가기가 돌 때의 처리(4장). 중간 계산은 double(5장, 6.1절). 천천히 나타나는 표본(5.2절). 이동량 대신 지나간 구간을 남긴다(6.1절). 자세와 커브의 평가를 나눈다(6.5절). UE보다 엄격한 규칙(7장).
- 개정 1(2026-12-25): 첫 설계.
