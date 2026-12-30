# 천 시뮬레이션 — 9. CX3 세부: solver 핵심

[목차](../README.ko.md)

## 9. CX3 세부: solver 핵심

3장의 solver 핵심(CX3)을 원본 식·순서로 적는다(개정 15, 리뷰 반영 개정 16).

- 옮기는 원본은 legacy `FPBDEvolution` 경로다(3.2절).
- ISPC 갈래는 옮기지 않는다. 같은 일을 하는 C++ 갈래의 식·순서를 옮긴다. 두 갈래는 float 계산 순서가 달라 비트 단위로는 서로도 같지 않다. 3.11절 결정성은 Rocks 안에서 지킨다.
- 수학 함수:
  - ln·exp·sqrt는 8.1절 규칙대로 Core `deterministic::` 함수를 쓴다.
  - `GetSafeNormal`(UE `Core/Public/Math/Vector.h:2058–`)은 다음과 같다: 제곱합 = 1이면 그대로, 제곱합 < 1e-8이면 0, 아니면 1/sqrt(제곱합)을 곱한다.

절 목차:

- [9.1 단계 나눔](09.01-Stages.ko.md)
- [9.2 CX3a — 뼈대·입자·적분](09.02-CX3aCore.ko.md)
- [9.3 구속 등록 순서(CX3b–CX3e — 원본 `CreatePBDRules`)](09.03-RuleOrder.ko.md)
- [9.4 CX3b — 강성·가장자리 spring·굽힘 spring·면적](09.04-CX3bSprings.ko.md)
- [9.5 CX3c — 굽힘 요소(dihedral)](09.05-CX3cBendingElements.ko.md)
- [9.6 CX3d — 장거리 부착·최대 거리·backstop·anim drive](09.06-CX3dAttach.ko.md)
- [9.7 CX3e — 압력(속도장 힘)](09.07-CX3ePressure.ko.md)
- [9.8 CX3f — solver 공간·출력 공간 결과·법선 뒤집기](09.08-CX3fOutput.ko.md)
