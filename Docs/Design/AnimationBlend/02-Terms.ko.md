# 2. 용어

## 2.1 이름

| 한국어 | 코드 | 뜻 | UE 5.8 |
|---|---|---|---|
| 애니메이션 블렌드 | `AnimationBlend` | 에셋 | `UBlendSpace`, `UBlendSpace1D`, `UAimOffsetBlendSpace`, `UAimOffsetBlendSpace1D` |
| 축 | `AnimationBlendAxis` | 입력 하나의 이름, 범위, 완화 | `FBlendParameter`, `FInterpolationParameter` |
| 표본 | `AnimationBlendSample` | 축 위의 점에 놓은 클립 | `FBlendSample` |
| 입력 | `input` | 게임이 주는 축 값 | `BlendInput`, `BlendSpacePosition` |
| 표본 가중 | `AnimationBlendWeight` | 지금 입력에서 표본이 차지하는 비율 | `FBlendSampleData` |
| 재생 자료 | `AnimationBlendData` | 로드할 때 한 번 만드는 읽기 전용 자료 | `FBlendSpaceData`와 표본 |
| 재생기 | `AnimationBlendPlayer` | 블렌드 하나를 재생하는 상태 | `FAnimTickRecord`가 가리키는 상태들 |
| 재생 위치 | `Position()` | 블렌드가 지금 있는 곳. 처음이 0, 끝이 1 | 정규화한 `TimeAccumulator` |
| 멈춘 표본 | `useSingleFrame` | 한 장만 쓰는 표본. 길이가 0인 클립도 같다 | `bUseSingleFrameForBlending` |
| 이끄는 표본 | `leader` | 마커를 맞출 때 기준이 되는 표본 | Leader |
| 배율 | `rateScale` | 재생 속도에 곱하는 값 | `RateScale` |
| 완화 | `AnimationBlendSmoothing` | 값이 목표로 부드럽게 따라가는 것 | Smoothing, Interpolation |
| 대각선 | `AnimationBlendDiagonal` | 직사각형을 삼각형 둘로 나누는 방향 | `EPreferredTriangulationDirection` |
| 속도를 맞출 축 | `AnimationBlendRateAxis` | 재생 속도를 입력에 맞출 축 | `EBlendSpaceAxis` |
| 이벤트 방식 | `AnimationBlendEventMode` | 이벤트를 낼 표본 | `ENotifyTriggerMode` |
| 본별 속도 | `AnimationBlendBoneSpeed` | 본 하나와 그 자손의 가중 속도 | `FPerBoneInterpolation` |

`AnimationBlend`라는 이름은 [UiToolkit 16장](../UiToolkit/16-Gallery.ko.md)의 대응표가 정했다.

## 2.2 헷갈리기 쉬운 말

| 말 | 겹치는 것 | 규칙 |
|---|---|---|
| 블렌드 | 컴포지션의 블렌드 인·아웃, pose를 섞는 계산 | 에셋은 "애니메이션 블렌드"라고 쓴다. 이 문서 안에서만 "블렌드"로 줄인다 |
| `AnimationBlendMode` | 컴포지션의 블렌드 방식(`Standard`, `Inertial`) | 이 에셋의 타입처럼 보인다. `CompositionBlendMode`로 바꾼다(ABD1) |
| 표본 | 클립을 시간으로 읽는 표본(쿠킹의 sample) | 코드 이름은 `AnimationBlendSample`로 구분한다 |
| 위치 | 표본의 위치(축 값), 재생 위치(0에서 1), 컴포넌트의 위치 | 재생하는 곳은 "재생 위치", 축 위의 점은 "표본의 위치"라고 쓴다 |
| 가중 | 컴포지션의 재생 가중, 본 마스크의 가중 | 여기서는 "표본 가중"이라고 쓴다 |
