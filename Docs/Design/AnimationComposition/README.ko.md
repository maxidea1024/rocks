# 애니메이션 컴포지션

기준일: 2026-12-25, 개정 40(`AnimationBlendMode`의 새 이름 — 2.4절). 단계는 ACM1–ACM11([11장](11-StagesTests.ko.md)), 결정은 ACD1–ACD8([12장](12-Decisions.ko.md))이다.

애니메이션 컴포지션(`AnimationComposition`)은 클립 여러 개를 이어 붙이고 이름 있는 섹션으로 나눈 에셋이다. 게임 코드가 이것을 재생하고, 섹션을 옮기고, 정지한다. UE 5.8의 Animation Montage에 대응하며 기능 범위도 같다.

바탕이 되는 문서:

- [메시·스켈레톤·애니메이션 에셋](../MeshAnimationAssets/README.ko.md): 스켈레톤, 클립, 슬롯 그룹
- [애니메이션 런타임](../AnimationRuntime/README.ko.md): 클립 평가, 블렌드, 이벤트, root motion 함수
- [엔진 런타임](../EngineRuntime/38-SkinnedMeshComponents.ko.md) 38장: `SkeletalMeshComponent`와 단일 클립 재생
- [게임 네트워킹](../GameNetworking/09-Prediction.ko.md) 9.15절: 재생 동기화(NW20이 이 설계를 쓴다)

UE 근거는 5.8.4 소스다. 경로는 `Engine/Source/Runtime/Engine/` 아래다.

| 내용 | 위치 |
|---|---|
| 재생, 정지, 섹션 이동, 자동 블렌드 아웃 | `Private/Animation/AnimMontage.cpp`(`FAnimMontageInstance`, `FMontageSubStepper`) |
| 그룹 규칙과 하나뿐인 root motion 재생 | `Private/Animation/AnimInstance.cpp`(`Montage_PlayInternal`, `ClearMontageInstanceReferences`) |
| 슬롯 가중과 블렌드 | `Private/Animation/AnimInstanceProxy.cpp`(`GetSlotWeight`, `SlotEvaluatePose`) |
| 세그먼트 평가 | `Private/Animation/AnimCompositeBase.cpp`(`FAnimTrack`) |
| 트랙별 이벤트 거르기 | `Private/Animation/AnimNotifyQueue.cpp`(`ApplyMontageNotifies`) |

## 목차

- [1. 요약](01-Summary.ko.md)
- [2. 용어](02-Terms.ko.md)
- [3. 범위](03-Scope.ko.md)
- [4. 에셋](04-Asset.ko.md)
- [5. 타임라인 계산](05-Timeline.ko.md)
- [6. 재생](06-Playback.ko.md)
- [7. 슬롯 블렌드](07-SlotBlend.ko.md)
- [8. 이벤트와 root motion](08-EventsRootMotion.ko.md)
- [9. UE와 다른 점](09-UeDifferences.ko.md)
- [10. 편집기](10-Editor.ko.md)
- [11. 단계와 시험](11-StagesTests.ko.md)
- [12. 결정](12-Decisions.ko.md)

## 개정 기록

- 개정 1(2026-12-23): 첫 설계. 리뷰를 거쳐 사용자가 이름과 결정 ACD1–ACD6을 확정했다.
- 개정 2(2026-12-23): ACM1 구현에서 정한 것. 클립 참조를 `clips`에 모음(ACD7), 저장은 막지 않음(ACD8), 기본값을 `InitializeAnimationComposition`이 채움, 블렌드·이벤트·커브 검증과 시간 허용 오차, 클립의 Build 의존(4.1, 4.3절). 세그먼트 시작은 클립 길이보다 작아야 하고, 길이는 float로도 0보다 커야 함(4.3절).
- 개정 3(2026-12-23): ACM2를 타임라인(ACM2a)과 재생 자료(ACM2b)로 나눔. 섹션을 떠나는 시간을 구하는 식, 시간 범위는 `from`을 넣고 `to`를 뺌, Custom 블렌드 곡선을 키 범위에 맞춰 읽음(5장). 섹션 시작은 float로 바꾼 길이와 비교함(4.3절). 리뷰 반영: 시간 범위에 섹션에 들어온 시간·위치와 떠나는 시간을 더함(5.2절), 즉시 이벤트의 새 시작점(8.2절), 길이를 넘은 이벤트(8.1절), 끝남은 시간으로 판단(6.4절), 배율의 곱 검사(6.1절).
- 개정 4(2026-12-23): 재생 자료를 만드는 규칙(4.5절). 검증에 가산 클립의 기준 클립 스켈레톤과 Custom 블렌드 커브의 키 수를 더하고, 기준 클립과 블렌드 커브를 Build 의존에 넣음(4.3절).
- 개정 5(2026-12-23): ACM3 규칙. 이벤트를 타임라인 위치로 바꿔 비교하고 경계의 이벤트를 바로 앞·바로 뒤로 구분, 같은 위치의 순서, 움직이지 않은 프레임의 구간 이벤트(8.1절), root motion 조각(8.3절). `ExtractAnimationCompositionEvents`가 시작점을 받음. ACM2b 리뷰 반영: 기준 클립의 Build 의존은 클립이 선언(4.3절), 맞춘 구간 이벤트의 끝(4.5절), root motion이 있는지는 모든 트랙을 봄(6.3절).
- 개정 6(2026-12-23): ACM4 규칙(7.1절). `EvaluateAnimationSlot`의 입력, 위치에서 클립 시간 찾기, 작은 가중, 작업 버퍼, 유효하지 않은 가산의 알림.
- 개정 7(2026-12-23): ACM3 리뷰 반영. 구간 이벤트의 끝과 섹션 시작의 반올림, 쓰는 범위 밖 이벤트의 반올림, 역재생으로 멈춘 구간(8.1절), UE의 반복 세그먼트 역방향(9장).
- 개정 8(2026-12-23): ACM5 규칙. 재생기의 구조와 꺼내 가는 방식(6.8절), 모든 재생을 같은 시각까지 진행(6.6절), 끝나는 시각과 통지 순서(6.4·6.7절), 멈춘 재생의 구간 이벤트(9장).
- 개정 9(2026-12-23): ACM4 리뷰 반영(7.1절). 세그먼트가 없는 트랙은 슬롯을 쓰지 않음, 섹션 끝의 pose(`atSectionEnd`), 반복 세그먼트로 끝나는 짧은 트랙(9장).
- 개정 10(2026-12-23): ACM5 구현 중 고친 것. 이벤트를 거르는 가중은 프레임에 지나온 가장 큰 값(8.1절), 즉시 구간 이벤트를 벗어난 이동의 순서(8.2절).
- 개정 11(2026-12-23): ACM6 설계. 컴포넌트가 재생 자료를 갖는 방식, 시작하는 조건과 `NotStarted`의 이유, 처리기를 부르는 규칙(6.9절). ACM6을 ACM6a–ACM6e로 나눔(11.1절).
- 개정 12(2026-12-23): ACM5 리뷰 반영. 이벤트에 닿은 시각의 반올림, 같은 시각에 되풀이되는 처리의 한도(6.6절), 옮길 때 남은 `SectionChanged`(6.8절), 즉시 구간 이벤트의 끝과 다시 시작, 바로 앞·바로 뒤의 순서(8.2절), 내부 이름(2.3절).
- 개정 13(2026-12-23): ACM6a 구현 전에 정한 것. 커브 덮어쓰기는 `AssetId`로 받음, 상태 조회 값, `PreloadAnimationComposition`(6.1절). 메시를 로드하지 못한 컴포넌트, 항목을 놓는 규칙, 기다리는 재생의 그룹 정지, 한 번에 내는 통지의 한도, 모두 끝남 통지의 조건(6.9절).
- 개정 14(2026-12-23): 늦게 시작한 재생은 먼저 요청한 재생만 끊음(6.3절), 기다리는 재생의 root motion 규칙(6.9절).
- 개정 15(2026-12-24): ACM6a 리뷰 반영(6.9절). 메시를 바꿀 때의 통지는 물리까지 바꾼 뒤에 내고 처리기가 요청한 재생은 남김, 항목은 새 항목을 만든 뒤에 놓음, 기다리는 동안 진행할 수 없게 된 컴포넌트, 받는 쪽이 여럿일 때의 `Started`. UE 설명 정정(6.8, 6.9, 9장).
- 개정 16(2026-12-24): ACM6b 규칙(7.2절). 슬롯 레이어의 본 마스크와 블렌드 방식, 비어 있는 `slotLayers`의 뜻, 단일 클립이 없을 때의 pose, 커브, 레이어가 없는 슬롯과 유효하지 않은 가산의 Warning. `BranchFilter`를 `Animation` 모듈로 옮김.
- 개정 17(2026-12-24): ACM6b 리뷰 반영(7.2절). 본에 연결한 커브와 연결하지 않은 커브의 규칙, 같은 에셋을 다시 넣을 때의 Warning, leader pose를 따르기 시작한 프레임, 단일 노드를 끝낼 때의 평가 조건.
- 개정 18(2026-12-24): ACM6c 규칙(6.10절). 클립 하나로 만드는 재생 자료, 소수 반복, 오류를 알리는 때, 항목을 컴포지션과 함께 쓰는 방식. `AnimationCompositionClip`이 클립 데이터를 공유 포인터로 갖는다(4.5절). `PreloadSlotClip`을 더한다.
- 개정 19(2026-12-24): ACM6d 규칙(8.4절). World가 전용 서버인지 아는 방법, `visibilityBasedPoseTick` 다섯 값이 보이지 않을 때 하는 일, 필요한 본만 계산하는 `EvaluateAnimationBones`(이름을 바꿈).
- 개정 20(2026-12-24): ACM6c 리뷰 반영. 레이어가 없는 슬롯의 Warning은 에셋과 슬롯마다 한 번(7.2절), `blendOutTriggerTime`은 실제 재생 시간(6.1절).
- 개정 21(2026-12-24): ACM6e 규칙(6.11절). Sparks에 보이는 함수와 이벤트, 문자열로 받는 이름, `AnimationCompositionHandle`을 `Animation` 모듈로 옮김.
- 개정 22(2026-12-24): ACM6d 리뷰 반영(8.4절). 따르는 컴포넌트는 값과 상관없이 leader의 pose를 복사함, 물리로 섞은 pose를 되돌리면 body도 옮김, `SetPosition`은 pose를 계산하지 않음, delta가 0인 Tick, LOD에서 뺀 본.
- 개정 23(2026-12-24): ACM7 규칙(8.3절). 단일 클립의 root 고정, `Everything`의 레이어별 가중, Actor를 움직이는 컴포넌트를 정하는 방법(`IRootMotionProvider`), 이동이 시간을 진행시킨 프레임의 Tick, Character가 아닌 Actor, `OnlyTickPoseWhenRendered`의 예외.
- 개정 24(2026-12-24): ACM6e 리뷰 반영(6.11절). Sparks 처리기는 이벤트를 내는 순간이 아니라 다음 스크립트 단계에 돈다. 즉시 이벤트의 설명과 예를 고치고 9장에 차이를 적음. 이름 pool이 없는 World.
- 개정 25(2026-12-24): ACM7 구현에서 정한 규칙(8.3.1절, 8.3.2절). `FindRootMotionProvider`의 `before`와 `AdvanceRootMotion` 도우미, 이벤트 처리기 안의 호출, 진행하는 동안 끝난 재생, 붙지 않은 메시의 첫 프레임.
- 개정 26(2026-12-24): ACM7 리뷰 반영(8.3.1절, 8.3.2절, 8.4절, 9장). 컴포넌트가 이동보다 먼저 Tick한 프레임에도 시간은 한 번만 흐름, 이동 뒤에 leader를 따르게 됐을 때의 이벤트, 보이지 않는 root motion 재생을 끝까지 진행함, 끝에 머문 단일 클립, Tick 간격과 `pauseAnims`의 주의점.
- 개정 27(2026-12-24): ACM7 재확인 리뷰 반영(8.3.2절, 9장). `AdvanceRootMotion`은 World의 Tick 안에서만 부름, 메시가 먼저 Tick한 프레임의 첫 호출과 UE와의 차이, 앞선 메시의 재생이 끝난 프레임의 예외.
- 개정 28(2026-12-24): ACM8 규칙(7.2절). 가려진 바탕과 앞 레이어를 평가하지 않음, 가지 레이어는 가지와 조상 본만 계산함.
- 개정 29(2026-12-24): ACM8 리뷰 반영(9장). 온몸이 가려진 동안에도 단일 클립의 시간이 흐르는 점을 UE와의 차이로 적음.
- 개정 30(2026-12-24): ACM9를 ACM9a–ACM9d로 나눔(11.1절). 상세는 UnrealExchange 21장.
- 개정 31(2026-12-24): ACM9d에서 편집기 전용 필드 `eventTracks`를 더함(4.1절).
- 개정 32(2026-12-24): ACM11a 설계. 스켈레톤의 본별 블렌드 프로필과 슬롯의 본별 블렌드(7.3절), 관성 블렌드와 `PoseInertializer`(7.4절). ACM11a를 a1(본별 블렌드), a2(관성 블렌드), a3(임포트)로 나눈다.
- 개정 33(2026-12-24): ACM11a1 구현에서 정한 것(7.3절). 프로필은 블렌드가 끝나면 쓰지 않음(개정 32의 "재생이 끝날 때까지 남는다"는 틀렸다), 가중이 0인 재생의 평가, 커브의 바탕 가중과 0에 가까운 합(9장), 없는 프로필의 오류.
- 개정 34(2026-12-24): ACM11a1 리뷰 반영. 도중에 바뀐 블렌드를 단계로 기억해 본의 가중을 잇고(7.3절), 이미 내려가는 재생을 다시 끊을 때 곡선도 그대로 둠(6.4절). UE와의 차이 둘을 9장에 더함.
- 개정 35(2026-12-24): ACM11a2 구현에서 정한 것(7.4절). 스스로 블렌드 아웃할 때의 요청 시간, 그룹마다 마지막 요청, 다시 끊을 때와 이어받을 때의 `mode`, `PoseInertializer`의 인자와 `Seed`, 커브의 속도(9장).
- 개정 36(2026-12-24): ACM11a3. UE의 블렌드 프로필과 블렌드 방식을 옮긴다. 상세는 UnrealExchange 21.8절. 다른 스켈레톤의 프로필은 옮기지 않는다(9장).
- 개정 37(2026-12-24): ACM11a2 리뷰 반영. 보이지 않을 때도 관성 블렌드를 끝까지 하고(8.4절), leader pose를 떼거나 단일 클립이 바뀐 뒤의 시작 자세와 속도를 정하고(7.4절), UE와 다른 점 셋을 고쳤다(9장).
- 개정 38(2026-12-24): ACM11b 시간 늘이기. 새 5.5절, `timeStretchCurve`(4.1·4.3절), 구운 표식(4.5절), `AnimationCompositionStart::stretch`(5.1절), 네트워킹에서 쓰는 법(8.5절), UE와 다른 점 여섯(9장). leader pose를 따르는 동안 기다리던 관성 블렌드 요청은 남긴다(7.4절).
- 개정 39(2026-12-24): 첫 묶음 시험에서 찾은 결함을 고쳤다. 파괴를 기다리는 컴포넌트는 새 재생을 받지 않고 기다리던 재생도 시작하지 않는다(6.9절). 규칙을 어긴 컴포지션의 임포트는 경고 코드 `AnimationCompositionNotPlayable`을 낸다(4.3절). 전에는 오류 코드를 경고로 내려다 임포트가 실패했다.
- 개정 40(2026-12-25): [애니메이션 블렌드](../AnimationBlend/README.ko.md) 에셋과 헷갈리지 않게 `AnimationBlendMode`를 `CompositionBlendMode`로 바꾸기로 했다(2.4절). 코드는 애니메이션 블렌드의 AB1에서 바꾼다.
