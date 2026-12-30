# 텍스처 스트리밍 설계

기준일: 2026-12-31, 개정 56. [엔진 구현 계획](../EngineImplementationPlan.ko.md) 9.5절 "필수 Texture Streaming"을 구현 스펙으로 정한다. 계획 9.5절은 요구와 수용 시험(TX01–TX08)을 정하고, 이 문서는 구조·계산식·실행 단계·Graphics 요구·단계를 정한다. 사용자 분담 결정(2026-11-16 "이것도 니가해")에 따라 렌더 세션이 맡는다. 압축·색 보정은 에셋 세션 몫이다.

UE 근거는 UE 5.8.4(`release`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`, 로컬 클론)의 현재 기본 경로다. 경로는 `Engine/Source/Runtime/` 기준이며 다음 약어를 쓴다.
- `ES/` = `Engine/Private/Streaming/`
- `EP/` = `Engine/Private/`

UE가 하위 호환으로 남긴 옛 지표 경로와 deprecated 경로는 보지 않았다. UE 이름은 근거 열과 "UE 5.8 방식" 절에만 적는다.

관계 문서:
- [렌더 기반](../RenderBase/README.ko.md)("RenderBase"): 5절 렌더 lane·완료 통지, 6절 자원 수명·`RenderHandle`·`Retire`, 6.5절 텍스처 플랫폼 데이터 입력 계약, 4.4절 GX 항목, 7.4절 그래프 자원 수명, 18.1절 화면 마일스톤.
- [에셋 시스템](../AssetSystem/README.ko.md): 12.4–12.5절 텍스처 설정과 LOD bias.

상태: **구현 중**. 상주 계획(TS1)의 코드와 시험이 있다(4.10절). mip 전송은 장치 쪽(TS2a)과 전송의 진행(TS2b — 5.6절), 텍스처 캐시와의 연결, 장면의 사용 기록과 관찰 지점, 설정과 선택 mip, 머티리얼의 표본 배율, 완료 판단(TS2c — 5.7절), 보이는지의 판단(TS2d2 — 5.8.2절), mip을 직접 정하는 표본의 변환과 전체 상주 표시(TS2d1 — 5.8.1절)까지 있다. 기본으로 켜져 있다(TS2d3 — 5.8.3절). 화면 시험은 [5.9절](05c-VisualTests.ko.md)이다. 끄면 텍스처는 꼬리로 시작해 필수 mip을 모두 올린 뒤에 보인다(5.7.3절).

## 장 목차

- [1. 결정 요약](01-DecisionSummary.ko.md)
- [2. 용어 대응](02-Terms.ko.md)
- [3. UE 5.8 방식 요약](03-UnrealReference.ko.md)
- [4. 상주 계획](04-ResidencyPlan.ko.md)
- [5. mip 전송](05-MipTransfer.ko.md)
- [5.8 셰이더와 보이는지의 판단](05b-ShadersAndVisibility.ko.md)
- [5.9 화면 시험과 측정](05c-VisualTests.ko.md)
- [5.10 예산 강제(TS3, TS3a–TS3f1 구현)](05d-BudgetEnforcement.ko.md)
- [6. Graphics 요구(RenderBase 4.4절에 더할 것)](06-GraphicsRequirements.ko.md)
- [7. 계획 9.5절 요구 대조](07-PlanRequirements.ko.md)
- [8. 진단](08-Diagnostics.ko.md)
- [9. 모듈과 의존](09-Modules.ko.md)
- [10. 단계와 완료 기준](10-Stages.ko.md)
- [11. 결정 사항](11-Decisions.ko.md)
- [12. 다른 문서 개정](12-OtherDocRevisions.ko.md)
- [13. 개정 이력](13-Revisions.ko.md)
