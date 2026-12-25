# Rocks 능력 체계 상세 설계

기준일: 2026-12-25, 개정 86. 상태: AB1·AB2·AB3·AB4·AB5a·AB6a·AB6b·AB6c·AB6e·AB6f·AB7a·AB7b·AB7c·AB7d·AB7e·AB7f·AB8a·AB8b·AB8c·AB10a·AB10b·AB10c·AB10d·AB10e·AB11a·AB11b·AB11c 구현, AB6d는 데칼만 남음, 나머지 설계.

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9절 선행 CR45(능력 체계)의 상세 설계다. CR45는 묶음 CM25(`AbilitySystemComponent`)의 선행이다. UE의 Gameplay Ability System에 해당한다.

예: 마법사가 화염구를 쓴다. 마나 20이 줄고, 3초 동안 다시 쓸 수 없고, 맞은 적은 체력이 50 줄고 5초 동안 매초 5씩 더 준다. 적이 화염 면역이면 아무 일도 없다. 이 규칙은 모두 데이터이고, 화염구를 날리는 움직임만 코드(Sparks나 C++)다.

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 24.2절("능력 체계는 attribute base/current value, modifier aggregation, effect priority·stack rule·duration, tag requirement, cooldown·cost, cue event, cancel reason을 정의한다").
- [AI 런타임](../AiRuntime/07-GameplayTasks.ko.md) 7장(gameplay task), [태그 사전](../TagDictionary.ko.md), [커브 에셋](../CurveAssets/README.ko.md) 3장(커브 테이블), [StateTree](../StateTree/13-ScriptNodes.ko.md) 13장(값 묶음을 스크립트 객체로 옮기기), [게임 네트워킹](../GameNetworking/09-Prediction.ko.md) 9장(예측).
- UE 5.8 원본(로컬 클론). 경로 약어: `GA/` = `Engine/Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeModulesStages.ko.md) | 용어, 모듈, 이름 대응, 단계 AB0–AB11, 결정 ABD1–, 개정 이력 |
| [2. 수치와 합산](02-Attributes.ko.md) | AB1 — `AttributeSet`, 바탕값과 지금 값, 합산식, 태그 횟수 |
| [3. 효과 에셋](03-EffectAsset.ko.md) | AB2 — `AbilityEffect`, 크기의 종류, 실행 사본과 그것을 읽는 길 |
| [4. 효과의 적용과 수명](04-ActiveEffects.ko.md) | AB2 — 적용 순서, 시간, 쌓기, 잡아 둔 값, 지우기 |
| [5. 효과 규칙](05-EffectRules.ko.md) | AB3 — 면역, 태그 조건, 이어지는 효과, 능력 주기, 질의 |
| [6. 능력](06-Abilities.ko.md) | AB4 — `AbilityDefinition`과 `Ability`, 부여, 시작, 비용, 재사용 대기, 끝내기 |
| [7. 능력 task와 조준](07-TasksTargeting.ko.md) | AB5 — `AbilityTask`, 대상 자료, 조준 Actor |
| [8. 연출 신호](08-Cues.ko.md) | AB6 — `AbilityCue` 태그와 연출 에셋 |
| [9. 스크립트](09-Scripts/README.ko.md) | AB7 — Sparks 능력·수치·계산, 기다리기 |
| [10. 저장·네트워크](10-SaveNetwork.ko.md) | AB8·AB9 — 상태 저장과 복구, 권한·복제·예측 |
| [11. 도구와 시험](11-ToolsTests.ko.md) | AB10 — 진단, 콘솔, Game Feature action, 시험 목록 |
