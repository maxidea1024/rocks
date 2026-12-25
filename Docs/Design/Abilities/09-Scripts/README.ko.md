# 능력 체계 — 9. 스크립트

[목차](../README.ko.md)

AB7의 범위다. C++에서 되는 것은 대부분 Sparks에서도 된다. 안 되는 것은 9.8절에 있다.

| 단계 | 내용 | 절 |
|---|---|---|
| AB7a | Sparks로 만드는 능력, 적용 값과 대상 목록 객체, `AbilityWorldSystem` | [9.1–9.3](9.1-AbilitiesAndValues.ko.md) |
| AB7b | 컴포넌트를 부르는 쪽과 event, 수치와 태그 감시 객체 | [9.4](9.4-Calling.ko.md) |
| AB7c1 | 기다리기 | [9.5](9.5-Waiting.ko.md) |
| AB7c2 | 조준 기다리기와 조준 Actor의 필드 | [9.5](9.5-Waiting.ko.md) |
| AB7d | Sparks로 만드는 수치 묶음 | [9.6](9.6-Attributes.ko.md) |
| AB7e | 조건과 계산 | [9.7](9.7-Conditions.ko.md) |
| AB7f | Sparks로 만드는 `AbilityCueActor` | [9.7](9.7-Conditions.ko.md) |

## 9.8 안 되는 것

- 새 `EffectRule` 종류, `IAbilityCueSink`, 커스텀 질의 함수와 질의의 태그 식(`WaitTagsMatch`의 두 집합으로 쓸 수 없는 것), 게임이 만드는 task, 게임이 만든 대상 항목 형식의 필드, 이벤트의 효과 문맥은 C++만이다.
- 조준의 `CollectTargets`를 재정의해 Actor가 아닌 것을 고르는 일도 C++만이다. 능력이 스스로 찾은 것은 `MakeTargets()`로 담는다.
- Sparks가 `SpawnActor`로 만드는 Actor의 필드를 `Awake` 앞에 채우는 길은 없다. 만든 뒤에 채운다.
- 수치 hook이 받는 효과의 태그, 맞은 자리, 호출자가 정한 값은 C++만 읽는다. 스크립트는 `EffectAsset`과 `Instigator`로 가린다.
- 예측(`@deterministic`)하는 능력은 AB9 뒤다.
