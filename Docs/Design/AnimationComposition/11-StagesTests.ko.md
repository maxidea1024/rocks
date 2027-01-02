# 11. 단계와 시험

## 11.1 단계

| 단계 | 내용 | 앞서 필요한 것 |
|---|---|---|
| ACM1 | 에셋 타입, 검증, 리플렉션 ID, 저장·쿠킹(쿠킹 처리기와 Build 의존), 항상 있는 기본 슬롯, `ClipEvent::immediate`, `AnimationSlotGroup` 이름 바꾸기. `Animation`이 `CurveAssets`를 참조하게 한다 | 없음 |
| ACM2a | 타임라인(5장): 위치, 시간 범위, 끝에 닿는 시간, 재생 가중 | ACM1 |
| ACM2b | 재생 자료(4.5절) | ACM2a |
| ACM3 | 이벤트와 root motion 뽑기 | ACM2b |
| ACM4 | 슬롯 블렌드 | ACM2b |
| ACM5 | `AnimationCompositionPlayer`: 그룹 규칙, 정지, 이동, 즉시 이벤트, 통지 순서 | ACM3, ACM4 |
| ACM6a | `SkeletalMeshComponent` 연결(6.9절): API, 로드와 대기, 시간 진행, 이벤트와 통지, 2.4절 이름 바꾸기 | ACM5 |
| ACM6b | 슬롯 레이어(7.2절)와 pose. `BranchFilter`를 저장할 수 있게 만든다 | ACM6a |
| ACM6c | `PlayClipInSlot`(6.10절) | ACM6b |
| ACM6d | 전용 서버(8.4절): `World::IsDedicatedServer`, 보이지 않을 때의 진행 방식, `triggerOnDedicatedServer`, `EvaluateAnimationBones` | ACM6b |
| ACM6e | Sparks 노출(6.11절) | ACM6c |
| ACM7 | root motion(8.3절): `RootMotionMode`, 레이어를 지나는 가중, `IRootMotionProvider`, `CharacterMovement`(EngineRuntime 35.16절), 그 밖의 Actor | ACM6d |
| ACM8 | 필요한 것만 평가(7.2절): 가려진 바탕과 레이어 건너뛰기, 가지 레이어는 가지와 조상 본만 | ACM6b |
| ACM9a | UnrealExchange([21장](../UnrealExchange/21-AnimationComposition.ko.md)): 스켈레톤 슬롯 그룹 임포트 | ACM1 |
| ACM9b | `CurveFloat` 추출과 임포트 | 없음 |
| ACM9c | UE 플러그인의 AnimMontage 추출 | 없음 |
| ACM9d | 컴포지션 임포트 서비스와 교환 임포터 | ACM9a–c |
| ACM10a | 편집 계산(`AnimationCompositionDraft`), 연결 방법 필드와 임포트, 재생 옵션 `autoBlendOut`([13.4·13.7절](13-EditorDetail/README.ko.md)) | ACM6b |
| ACM10b | `TrackLaneView`의 확장(13.5절) | UiToolkit UH7f |
| ACM10c–ACM10f | Strata 편집기: 타임라인, 미리 보기, 이벤트와 커브, Slot Manager(13.1절) | ACM10a, ACM10b, 애니메이션 그래프의 AG9b·AG9c |
| ACM11a1 | 본별 블렌드(7.3절): 스켈레톤의 `blendProfiles`, 블렌드의 `boneProfile`, 본별 슬롯 블렌드 | ACM6b |
| ACM11a2 | 관성 블렌드(7.4절): `PoseInertializer`, 블렌드의 `mode`, 컴포넌트 연결 | ACM11a1 |
| ACM11a3 | UE의 Blend Profile과 `BlendModeIn`·`BlendModeOut`·`BlendProfileIn`·`BlendProfileOut` 임포트(UnrealExchange 21.8절) | ACM11a1, ACM11a2, ACM9d |
| ACM11b | 시간 늘이기(5.5절, UE Time Stretch Curve): `timeStretchCurve`, 굽기, `AnimationCompositionStretch`, 재생기 연결, 임포트 | ACM5, ACM9d |
| ACM11c1 | 동기 그룹과 마커: `syncGroup`, `syncSlot`, 블렌드 아웃하는 컴포지션이 그래프의 동기 그룹을 이끈다 | [애니메이션 그래프](../AnimationGraph/11-StagesTests.ko.md)의 동기 그룹(AG6). AG6의 4단계로 함께 한다 |
| ACM11c2 | 컴포지션끼리 맞추기(6.12절, UE `MontageSync_Follow`): 재생기의 따르기 계산, 컴포넌트의 관계와 Tick 간선, Sparks 함수 | ACM11c1 |
| ACM11d1–ACM11d4 | 파생 컴포지션: 부모의 구성을 쓰고 클립만 바꾸기(UE Child Montage). 나눈 단계와 시험은 [14장](14-ChildComposition.ko.md)에 있다 | ACM10 |
| ACM12a | 움직임이 나온 재생 읽기(8.6절): `AnimationCompositionRootMotionSource`, `RootMotionSources` | ACM7 |
| ACM12b | 한 순간의 본 변환(8.7절): `ExtractAnimationCompositionBoneTransform` | ACM3 |
| ACM12c | 이벤트의 설정(8.8절): `ClipEventSettings`, `ClipEvent::settings`, 복사하는 곳, 쿠킹 | ACM10a |

ACM6b가 끝나면 게임 코드에서 컴포지션을 재생할 수 있다. 네트워킹 NW20은 ACM7까지 필요하다. ACM11의 데이터 필드는 그 단계에서 더한다. 쓰지 않는 필드를 먼저 만들지 않는다. ACM9는 옮기지 못한 설정을 항목별로 경고한다.

## 11.2 시험

- **나눠도 같은 결과:** 같은 시간을 1번, 7번, 1000번으로 나눠 진행해 섹션, 위치, 일반 이벤트 목록, 가중 없는 root motion, 끝에 닿은 시간이 같은지 본다. 정방향·역방향, 자기 반복, 여러 섹션 반복, 배율 변경을 모두 돈다.
- **검증 규칙마다** 통과하는 예와 실패하는 예를 하나 이상 둔다.
- **경계:** 섹션 시작에 놓인 이벤트(정방향·역방향), 0초와 끝의 이벤트, 세그먼트 경계, 블렌드보다 짧은 마지막 섹션, 길이가 다른 트랙.
- **배율 0과 일시정지:** 위치와 끝은 그대로이고 가중만 변하는지, 배율 부호를 바꿔도 위치가 이어지는지 본다.
- **동시 재생:** 연속 재생, 끊긴 재생의 가중, 다른 그룹 동시 재생, 다른 그룹의 root motion 재생, 옛 핸들과 다른 컴포넌트의 핸들.
- **슬롯 블렌드:** 가산과 가산이 아닌 재생을 섞은 가중을 UE 식의 값과 비교한다.
- **슬롯 레이어:** 온몸과 가지 마스크, 레이어 순서, 비어 있는 목록, 단일 클립 위와 참조 pose 위, 재생이 끝난 뒤의 pose, 커브, 본에 연결한 커브, 메시와 LOD와 `slotLayers`를 바꾼 뒤의 마스크, 없는 본, 가려진 바탕과 앞 레이어, 레이어가 없는 슬롯, 저장과 로드, 할당 실패와 프레임마다의 할당.
- **본별 블렌드:** 두 방식과 `scale` 0, 0.5, 1, 2에서 블렌드 인, 블렌드 인 도중의 정지, 다 끝난 뒤의 정지를 UE 식의 값과 비교한다. 프로필이 있는 재생과 없는 재생의 혼합, 가산 재생, 바탕이 없는 슬롯, 가지 레이어, 스켈레톤에 없는 본, 커브와 root motion이 바뀌지 않는지를 본다.
- **관성 블렌드:** 다항식이 시작의 값과 속도를 지키고 0을 지나치지 않는지, 같은 pose로 바꾸면 아무것도 바뀌지 않는지, 재생과 정지, 연달아 끊기, 본별 시간, 텔레포트, 컴포넌트의 회전, 붙은 Actor의 변경, LOD와 메시의 변경, 시간이 흐르지 않은 평가, 재생이 모두 끝난 뒤, 이어받은 재생, 레이어가 없는 슬롯을 본다.
- **시간 늘이기:** 굽기의 규칙마다, 구간의 빠르기를 손으로 구한 값과 비교(한계 안과 밖, 역재생, 배율 0과 1), 위치를 옮겼다가 되돌리기, 나눠도 같은 결과(반복과 역재생), 재생 중의 배율 변경과 일시정지, 이벤트와 자동 블렌드 아웃의 시각, 이어받기, 할당 실패, 재임포트의 보존과 교체를 본다.
- **이벤트 구분:** 같은 클립을 두 재생이 쓸 때와 한 재생의 두 트랙이 쓸 때.
- **전용 서버:** 다섯 값마다 컴포지션 시간, 단일 클립 시간, pose가 표(8.4절)대로인지 전용 서버와 아닌 World에서 본다. 마지막 재생이 끝난 프레임의 pose, 단일 클립의 구간 이벤트가 끝나는지, leader를 따르는 컴포넌트의 본, 래그돌을 끈 뒤와 일부만 시뮬레이션할 때의 body, `triggerOnDedicatedServer` 거르기. `EvaluateAnimationBones`는 보이는 컴포넌트가 계산한 pose와 본마다 같은지, 가상 본과 숨긴 본, 이벤트 처리기 안에서 부르기, 오류, 다시 부를 때의 할당을 본다.
- **root motion(컴포넌트):** 네 값마다 pose의 root와 움직임, `Everything`의 가중을 손으로 구한 값과 비교(온몸, 가지, 가산, 덮는 레이어가 없는 슬롯, 단일 클립), 일시정지와 끝에 머문 재생, 한 프레임에 여러 번 진행, 진행한 프레임의 Tick이 시간을 두 번 진행하지 않는지, 이벤트와 통지의 순서와 횟수, 스스로 진행한 프레임의 움직임이 한 번만 이어지는지, 이동보다 먼저 Tick한 프레임, 이동 뒤에 leader를 따르게 된 프레임, `OnlyTickPoseWhenRendered`, leader를 따르는 컴포넌트를 본다.
- **root motion(Actor):** 떨어져 있거나 돌아간 메시, scale, 부모에 붙은 Actor, 물리 시뮬레이션 중인 root, 옮길 수 없는 root, 메시가 둘인 Actor, 처리기가 파괴한 Actor.
- **root motion(캐릭터):** EngineRuntime 35.16절의 시험.
- **통지:** 모든 끝나는 경로에서 마지막 통지가 정확히 한 번 나오고 순서가 맞는지 본다. 처리기 안에서 재생, 정지, 컴포넌트 파괴를 부른다.
- **로드:** 로드 중 정지, 로드 중 새 재생, 로드 실패.
- **클립을 슬롯에 재생하기:** 정수·소수·1보다 작은 반복, 음수 `rateScale`, 시작 위치, 블렌드와 자동 블렌드 아웃, 없는 슬롯, 잘못된 설정, 로드를 기다린 재생, 한 클립의 여러 재생이 항목과 클립 데이터를 나눠 쓰는지, 컴포지션과 같은 그룹 규칙, 할당 실패.
- **Sparks:** 생성된 schema로 재생, 조작, 조회, 세 이벤트를 쓰는 스크립트가 진단 없이 컴파일되는지 본다. 스크립트용 함수를 리플렉션으로 불러 C++ 함수와 같은 결과와 오류인지, 빈 문자열, 없는 이름, 이벤트의 문자열과 순서, C++ 처리기가 파괴한 컴포넌트, 할당 실패를 본다. 실제 스크립트 세션이 있는 World에서 처리기가 도는 때, 처리기에서 다음 섹션을 정하기와 옮기기, 컴포넌트를 파괴한 뒤의 `Ended`를 본다.
- **이어받기:** 재생 중간의 상태로 시작한 재생이 처음부터 재생한 것과 위치와 가중이 같은지 본다.
- **할당 실패:** 모든 할당 위치에서 실패시켜 재생 상태가 그대로인지 본다.
- **UE 비교:** 같은 AnimMontage를 UE 5.8에서 고정 60 Hz로 재생한 위치, 가중, root motion을 기준값으로 저장해 비교한다. 9장의 다른 점은 허용 차이를 따로 적는다.
- **움직임이 나온 재생:** 항목을 이어 붙인 값이 돌려준 움직임과 같은지, `ranges`에서 다시 뽑은 값이 `motion`과 같은지를 정방향, 역방향, 반복, 즉시 이벤트로 나뉜 진행, 도중에 시작한 블렌드 아웃에서 본다. 갖고 있던 움직임과 함께 돌려줄 때 같은 재생의 두 항목과 순서, 끝난 재생의 소유 참조, 처리기가 정지한 뒤의 목록, 등록 해제, 이동이 0인 진행, 네 `rootMotionMode`, 할당 실패를 본다.
- **한 순간의 본 변환:** 재생을 그 위치에 놓고 `EvaluateAnimationBones`로 구한 값과 같은지 본다(재생 하나, 가중 1, root motion을 끈 컴포넌트). 세그먼트 경계의 두 쪽, 트랙이 끝난 뒤, 빈 트랙, 리타깃, 가상 본, 가산 클립, `forceRootLock`, 틀린 인자, 다시 부를 때의 할당을 본다.
- **이벤트의 설정:** 저장과 로드, 쿠킹, 재생 자료의 사본이 원본과 떨어져 있는지, 처리기가 읽는 값, 모르는 타입의 로드 실패, 편집 초안의 복사·되돌리기·붙여넣기, 다시 임포트, 할당 실패, 자료가 남아 있을 때의 타입 등록 해제를 본다.
- **컴포지션끼리 맞추기(6.12절):**
  - 프레임 길이를 불규칙하게 바꾸고 정방향, 역재생, 반복, 시간 늘이기를 섞어도 프레임마다 위치가 값까지 같고, 이벤트 목록과 root motion의 합이 혼자 재생한 것과 같은지 본다.
  - leader를 일시정지하거나 끝에 머물게 한 동안 이벤트와 움직임이 없는지, leader의 즉시 이벤트 처리기가 프레임 도중에 일시정지하거나 섹션, 배율, 연결을 바꿔도 앞뒤의 이벤트가 모두 나오는지 본다.
  - follower의 즉시 이벤트가 구간의 가운데, 섹션의 경계, 나뉜 구간의 경계에서 한 번씩 나오는지 본다.
  - 두 에셋의 `rateScale`, 섹션 이름, 길이가 다를 때, 블렌드 아웃의 시작과 취소, leader의 끝과 정지, 64개를 넘게 밀린 구간을 본다.
  - follower를 먼저 진행해도 합이 같은지, 같은 재생기에서 시작한 순서가 반대일 때와 셋을 이은 관계를 본다.
  - 컴포넌트에서 오류마다 상태가 그대로인지, 로드를 기다리는 leader와 follower, leader 교체, `pauseAnims` 뒤의 재개, 컴포넌트의 파괴를 본다.
  - 걸리고 떼는 Tick 간선, leader pose와 그래프의 간선이 남는 것, 캐릭터 이동이 가져가는 root motion이 leader와 같은 프레임인지, 간선이 순환할 때를 본다.
