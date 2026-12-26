# Motion Warping

기준일: 2026-12-27, 개정 1. 상태: 설계. 구현한 단계는 없다.

애니메이션의 root motion을 고쳐 캐릭터가 정한 자리와 방향에 정확히 닿게 한다. UE `MotionWarping` 플러그인(베타)에 해당한다. [컴포넌트 카탈로그](../ComponentCatalog/09-Plugins.ko.md)의 선행 CR42와 묶음 CM22의 `MotionWarpingComponent`, `AttributeBasedRootMotionComponent`를 정한다.

예: 담을 넘는 애니메이션은 1m 앞의 높이 1m인 담에 맞춰 만들었다. 게임에서는 담이 1.4m 앞에 있고 높이가 1.2m다. 손을 짚는 순간까지의 구간을 "담 위"라는 목표에 맞추면 그 구간의 이동만 늘어나고, 나머지는 만든 그대로 재생된다.

| 장 | 내용 |
|---|---|
| [1. 범위와 단계](01-ScopeStages.ko.md) | 하는 일, UE 이름 대응, 단계, 결정 |
| [2. 구간과 목표](02-WindowsTargets.ko.md) | 구간 이벤트의 설정, 목표, 목표의 자리 |
| [3. 계산](03-Math.ko.md) | 조각 나누기, 이동과 회전의 계산, UE와 다른 점 |
| [4. 연결](04-Integration.ko.md) | 이동 컴포넌트와의 접점, 컴포넌트 API, 네트워크, 디버그, 시험 |

관련 문서: [AnimationComposition 8장](../AnimationComposition/08-EventsRootMotion.ko.md)(이벤트와 root motion), [EngineRuntime 35.16절](../EngineRuntime/35-CharacterMovement.ko.md)(캐릭터 이동의 root motion).

## 변경 이력

- 개정 1(2026-12-27): 처음 썼다. UE 5.8 소스와 대조했다.
