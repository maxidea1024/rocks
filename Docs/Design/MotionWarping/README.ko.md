# Motion Warping

기준일: 2026-12-27, 개정 2. 상태: 설계. 구현한 단계는 없다.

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
- 개정 2(2026-12-27): 리뷰를 반영했다. 이동의 식을 오차가 커지지 않는 꼴로 바꿨다(3.3절). 갔다가 돌아오는 구간에서 캐릭터가 멀리 날아가던 결함과 위로만 뛰는 구간이 목표로 가지 않던 결함을 고쳤다. 목표의 방향을 Actor의 방향으로 정하고 메시의 상대 회전을 식에 넣었다(2.3절). 회전을 마치는 자리를 하나로 정했다(3.4절). 재생이 끊겨도 끝 알림을 내고, `beforeUpdate`에서 재생을 바꿔도 되게 했다(4.3절). 이동 모드마다 높이가 맞는지, UE의 이동 배율 구간과 목표의 멈춤 모드, 관찰 클라이언트에 목표를 복제하지 않는 까닭을 더했다.
