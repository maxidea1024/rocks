# 렌더 기반(RenderBase) 설계

기준일: 2026-12-30, 개정 123(장치 텍스처 import — 7.4절). 개정 122(겹치는 프레임 수를 실행 중에 바꿈 — 5.3절). 개정 121(메모리를 놓는 대기는 끝까지 기다림 — 5.3·5.5절). 개정 120(transient heap 상주 우선순위 — 8절). 개정 119(transient heap을 graphics fence를 기다리지 않고 다시 씀 — 8절). 개정 118(장치 메모리 GX14 — 4.4절). 개정 117(mip 구간 복사와 선택 mip의 상태 — 4.4·6.5절). 개정 116(텍스처 스트리밍의 전송 완료를 통지에서 뺌 — 5.2절). 개정 115(텍스처 스트리밍의 보임 신호를 뺌 — 5.2절). 개정 114(장치의 mip 수로 들이기 — 7.4절). 개정 111(프레임 없는 업로드 제출 — 5.6절). 개정 113(GPU가 놀지 않게 하는 두 상한 — 5.3절). 개정 112(실패한 readback 가려내기 `HasReadback` — 19장). 개정 110(공유 slot 표 상한 24 — 9.14절). 개정 109(복사로만 채우는 텍스처 용도 — 4.4절). 개정 108(텍스처 사이 사각형 복사 — 4.4절). 개정 107(지형을 render target에 그리는 lane 작업 — 19장). 개정 106(같은 handle의 import는 한 자원, mip pass — 7.4절). 개정 105(실패한 readback — 19장). 개정 104(머티리얼 자리의 기본 텍스처 — 11장). 개정 103(하드웨어 광선 추적 — 4장). 개정 102(막힌 lane의 위치 — 5.7절). 개정 101(느린 프레임 진단 — 5.7절). 개정 100(Sampler table을 기록 안에서 모두 다시 쓴다 — 9.13절 4항). 개정 99(상태 패널을 월드 장면에서는 그리지 않음 — 18.5절 9항). 개정 98(`RenderLane::WaitReady` — 5.3절). 개정 97(렌더 lane 시작 대기는 hang이 아님 — 5장). 개정 96(`render.graph.transient_aliasing` — 8장 RG5). 개정 95(timestamp 링은 제출이 쓴 만큼만 칸을 갖는다 — 4장 GX9). 개정 86(사각형 갱신 구현 — 6.2절, 지형 TNR2). 개정 85(텍스처 사각형 갱신 `UpdateTextureRegion` — 6.2절, 지형 TNR2). 개정 84(파란 잡음 셰이더 값 바로잡음 — 11.6절 5항). 개정 83(파란 잡음 시스템 텍스처 — 11.6절, Renderer 44.5c절). 개정 82(공유 slot 테이블 상한 16 — Renderer 44.5b절). 개정 79(초안 — 텍스처 slot 비우기 `ClearTexture`, 9.13절 2항). 개정 77(초안 — 그래프는 복사 읽기를 셰이더 읽기와 pass 사이에서 합치지 않음). 개정 76(초안 — 그리기는 파이프라인 표본 수 = 패스 attachment 표본 수일 때만). 개정 75(초안 — `CopyTexture`가 표본 수가 같은 MSAA 텍스처를 표본마다 복사). 개정 74(초안 — 5.6절 손실 확인 스레드 안전 계약, UI 추적 업로드와 제출 묶기). 개정 73(초안 — 깊이 attachment 상태 계약: 그래프 구간 상태를 `DepthAttachment::stateAccess`로 장치에 넘김). 개정 72(초안 — 업로드 복사 순서 계약). UE 5.8 RenderCore 모듈이 맡는 일을 Rocks에 세우는 구현 스펙이다. 범위는 다음과 같다.
- 렌더 lane과 프레임 전달, 장치 스레드 모델, 장치 자원 수명, 렌더 그래프
- 셰이더 런타임 객체(셰이더 집합·파라미터 바인딩·상수 블록·파이프라인 캐시)
- 정점 입력 타입, 공용 자원·그리기 유틸리티, GPU 계측
- 이것들을 올리기 전에 Core·Graphics가 갖춰야 할 **선행 작업**

UE 근거는 UE 5.8.4(`release`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`, 로컬 클론) 원본이다. 경로는 `Engine/Source/Runtime/` 기준이며 `RenderCore/` 아래 파일은 `RC/`로 줄여 적는다. 셰이더 원문은 `Engine/Shaders/`, 플러그인은 `Engine/Plugins/` 기준이다. Rocks 경로는 저장소 루트 기준이고 HEAD `79f966a`에서 확인했다(초안 기준 `1638a7f`와 인용 파일 내용이 같다).

[셰이더 시스템](../ShaderSystem/README.ko.md)(개정 8, 구현 전)과 겹치는 부분은 그 문서의 결정을 따른다. RenderCore 런타임 요구 때문에 그 문서를 고쳐야 하는 곳은 9.9절에 모았다. [엔진 구현 계획](../EngineImplementationPlan.ko.md) 3·8·9.6·11절, [엔진 런타임](../EngineRuntime/README.ko.md) 6·10–14절과 충돌하는 부분은 이 문서 기준으로 정리하고 그 문서들도 함께 고친다(15절).

상태 표기는 AssetSystem과 같다: **구현**(동작·시험), **계약**(API·형식이 있고 미지원 값은 명시 오류), **후속**(API도 없음). 이 문서는 **설계**다. 화면 마일스톤(18.1절)에서 구현하며, 미리 해서 유리한 Core 선행 작업만 먼저 착수했다(16절 결정 R10). 다만 결정 R12(샘플러 위치)와 SX13(비교 샘플러)은 A0-G에 걸리므로 **A0-G 착수 전**에 정해 AssetSystem에 반영해야 한다(6절의 기한 가운데 가장 이르다).

**용어 방침.** UE 구조는 따르되 이름은 Rocks 이름을 쓴다. UE의 모듈·타입·함수·매크로 이름은 대응표(2절)와 "UE 5.8 방식" 테이블·근거 열에만 적는다. Rocks 규칙을 적는 본문에는 UE 이름 대신 근거 `파일:줄`만 단다. pass·barrier·pipeline·descriptor·render target·swap chain·fence·SRV·UAV처럼 그래픽 API와 업계에서 함께 쓰는 말은 그대로 쓴다. 계획 문서에 이미 있는 Rocks 이름(`RenderGraph`·`RenderResourceLease`·`Retire`·`GpuFencePoint`·`DeviceCaps`·`BuiltinId`·`BuiltinReady`)도 그대로 쓴다.

**UE 레거시 제외.** Rocks는 새로 만드는 엔진이므로 UE가 하위 호환을 위해 남긴 코드(deprecated API·옛 경로·이전 버전 형식 대응·전환기 이중 경로)는 조사·설계 대상이 아니다(2026-11-16 사용자 지시). UE의 현재 기본 경로만 근거로 삼고 UE 버전 사이의 변경 이력은 적지 않는다.

## 목차

- [1. 결정 요약](01-Decisions.ko.md)
- [2. 용어 대응](02-Terms.ko.md)
- [3. UE 5.8 RenderCore 구성과 Rocks 배치](03-UeLayout.ko.md)
- [4. 현재 코드베이스와 선행 작업](04-Prerequisites.ko.md)
- [5. 렌더 lane](05-RenderLane.ko.md)
- [6. 장치 자원 수명](06-ResourceLifetime.ko.md)
- [7. 렌더 그래프](07-RenderGraph.ko.md)
- [8. 렌더 그래프 단계와 완료 기준](08-RenderGraphStages.ko.md)
- [9. 셰이더 런타임](09-ShaderRuntime.ko.md)
- [10. 정점 입력 타입](10-VertexInput.ko.md)
- [11. 공용 자원·그리기 유틸리티](11-CommonResources.ko.md)
- [12. 콘솔 설정(CP4·CP8)](12-ConsoleSettings.ko.md)
- [13. GPU 계측(RB7)](13-GpuTrace.ko.md)
- [14. 후속·범위 밖](14-OutOfScope.ko.md)
- [15. 다른 문서 개정](15-OtherDocRevisions.ko.md)
- [16. 결정 필요 사항](16-OpenDecisions.ko.md)
- [17. 측정](17-Measurements.ko.md)
- [18. 화면 마일스톤과 구현 순서](18-ScreenMilestone.ko.md)
- [19. 개정 이력](19-Revisions.ko.md)
