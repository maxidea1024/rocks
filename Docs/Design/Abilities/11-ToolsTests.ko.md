# 능력 체계 — 11. 도구와 시험

[목차](README.ko.md)

## 11.1 콘솔과 진단(AB10)

콘솔의 첫 마디는 `game`이다.

| 명령 | 하는 일 |
|---|---|
| `game.abilities.dump <actor>` | 수치(바탕값·지금 값·변경의 목록), 효과(남은 시간·쌓인 수·억제), 능력, 태그와 준 쪽 |
| `game.abilities.why <actor> <ability>` | 능력을 지금 시작할 수 없는 까닭(6.9절) |
| `game.abilities.give`·`apply`·`set_attribute` | 치트. 출시 빌드에 없다 |
| `game.abilities.ignore_cost`·`ignore_cooldown` | 치트 CVar |

- 화면 표시: 고른 Actor의 위 내용을 그리는 디버그 화면(UE `ShowDebug AbilitySystem`)은 Strata의 게임 진단 창이 생길 때 붙인다. 지금은 `DescribeAbilities(component, StringBuilder&)` 하나를 두고 모두 이것을 쓴다.
- 추적: 효과의 적용·거절·지우기와 능력의 시작·끝을 `Trace` 채널 `Abilities`에 남긴다. 켜지 않으면 비용이 없다.

## 11.2 Game Feature action

Game Feature 모듈이 `Abilities`를 알 필요가 없게 `Abilities` 쪽에 두 action을 둔다. 의존 방향은 `Abilities → GameFeatures`가 아니라 작은 모듈 `AbilityFeatures`다. 능력만 쓰는 게임이 Game Feature를 끌어오지 않는다.

| action | 하는 일 |
|---|---|
| `GameFeatureActionAddAbilities` | Actor 클래스마다 능력·효과·수치 묶음을 준다. 확장 컴포넌트가 준비된 뒤다. 끄면 준 것만 뺀다 |
| `GameFeatureActionAddAttributeDefaults` | 묶음 클래스에 처음 값(즉시 효과)을 더한다 |

능력 묶음은 `AbilityKit` 에셋(`abilities`, `effects`, `attributeSets`)으로도 줄 수 있다. 무기나 직업이 한 번에 주고 `RemoveKit(handle)`로 한 번에 뺀다. Lyra의 AbilitySet이다.

## 11.3 성능

- 살아 있는 효과가 없는 컴포넌트는 Tick하지 않는다.
- 변경이 없는 수치의 읽기는 배열 읽기 하나다.
- 목표: Actor 1,000개에 효과 4개씩, 매초 주기 1번일 때 한 프레임 0.5ms 아래(개발 기계, 한 스레드). AB3을 마칠 때 재고, 넘으면 원인을 구간별로 적는다.
- 할당: 붙은 효과의 칸은 묶음 단위로 잡아 다시 쓴다. 주기 실행과 다시 세기는 할당하지 않는다.

## 11.4 시험

단계마다 양성·음성·경계·할당 실패를 본다. 손으로 센 기대값을 쓴다. 같은 식을 시험에 다시 짜지 않는다.

- **수치(AB1)**: 셈 여섯 가지와 단계 둘의 손 계산, 자르기, 값이 같으면 알리지 않음, 고리의 Error, 묶음을 떼고 붙이기, 태그 수의 두 몫, 감시자 안의 변경, NaN.
- **효과(AB2)**: 크기 넷, 기간의 두 곱, 프레임을 어떻게 나눠도 주기 횟수가 같음(16ms 여러 번과 한 번에 5초), 쌓기의 방법마다, 넘침, 살아 있는 값의 번짐, 원본이 사라짐, 적용 안의 적용, 도는 가운데의 지우기, 거절의 이유마다 상태가 그대로.
- **규칙(AB3)**: 규칙마다 걸림과 걸리지 않음, 억제를 껐다 켤 때 태그·능력·변경이 짝이 맞음, 면역과 지우기의 자기 제외, 확률 0과 1, 실행 계산의 실패가 결과를 남기지 않음, 질의의 칸마다.
- **능력(AB4)**: 실패 이유마다, `Commit`의 검사와 순서, 두 인스턴스 방식, 시작 안에서 끝내기·빼기·다시 시작, 태그로 막기와 취소, 자극 셋, 입력의 누름과 뗌, 끝 순서, 몸 Actor가 사라짐.
- **task(AB5)**: task마다 이미 맞은 조건·나중에 맞은 조건·능력이 먼저 끝남.
- **연출(AB6)**: 신호 넷의 순서, 두 효과가 같은 신호, 조상 태그, 늦게 읽힌 에셋, Actor 다시 쓰기, 받는 곳이 없는 전용 서버.
- **스크립트(AB7)**: 기다리다 취소, 오류 난 능력, 다시 읽기, 재정의하지 않은 hook을 부르지 않음.
- **저장(AB8)**: 저장하고 복구한 상태가 같음, 사라진 에셋과 수치, 읽지 않은 에셋이면 그대로.
- 보기 게임: 1장의 화염구를 에셋과 Sparks로 만들어 처음부터 끝까지 돌린다.
