# 렌더러(Renderer) 설계

기준일: 2026-12-04, 개정 47(초안 — 24장 RS1 설계). 개정 46(초안 — RS0b4e 기준 영상 확정). 개정 45(초안 — RS0b4e 끝, RS0b 전체 끝). 개정 44(초안 — RS0b4e 기준 영상 설계). 개정 43(초안 — RS0b4d Sandbox 연결). 개정 42(초안 — MS7a2 합친 텍스처·컬렉션 번호 공간). 개정 41(초안 — RS0b4b 리뷰 반영, RS0b4c 도우미). 개정 40(초안 — RS0b4b 구현 나눔). 개정 39(초안 — RS0b4b 설계). 개정 38(초안 — RS0b5 리뷰 반영). 개정 37(초안 — RS0b4 나눔과 RS0b4a 세부). 개정 36(초안 — RS0b5 구현 세부: 기본 머티리얼 대체 판정·Fatal·self-test). 개정 35(초안 — RS0b3c 리뷰 반영: 텍스처 교체 revision, self-test 4부 보강). 개정 34(초안 — RS0b3 끝: 시험 머티리얼, self-test 4부, 단계 연결 규칙). 개정 33(초안 — RS0b3 구현 세부: 세 단계, 머티리얼 GPU 자원, 공용 기본 stream, 깊이 상태·그래프 순서). 개정 32(초안 — RS0b2 구현 세부: 머티리얼 desc 전방 선언, 판정 문맥, section 단위 그리기 항목). 개정 31(초안 — 23장 RS0b 설계). 개정 30(초안 — RS0a2d3 HZB 구현 세부). 개정 29(초안 — RS0a2d2 velocity 구현 세부). 개정 28(초안 — RS0a2d1 구현 확정: RendererGpu·self-test 1부·CVar 용량, 화면 연결은 RS0b). 개정 27(초안 — 21.4절 기본 머티리얼 완결 검사 일반 규칙, EC3). 개정 26(초안 — RS0a2d 구현 나눔: d1 lane·GPU 자원·depth prepass, d2 velocity, d3 HZB). 개정 25(초안 — RS0a2c 구현 나눔: CPU GpuScene·업로드·InstanceIndices, GPU 버퍼는 RS0a2d). 개정 24(초안 — RS0a2b 구현 세부: RendererDesc·ViewDesc 검사·프레임 결과·slot 등록 조건). 개정 23(초안 — RS0a2a 구현 중 정정: RenderBufferRef·Core bounds 변환). 개정 22(초안 — 22장 교차 리뷰 반영). 개정 21(초안 — 22장 RS0a2 설계: RenderData 값 타입·RenderScene·RenderView·V1·GpuScene 격리·depth·velocity·HZB·self-test). 개정 20(초안 — RS0a1 UE 대조: 공급 값별 정의·View 확장·GPU Scene 11 float4·UV clamp·머티리얼 요구 MSR21–23). 개정 19(초안 — RendererShaders의 RenderBase·RenderGraph 의존). 개정 18(초안 — 21장 교차 리뷰 반영). 개정 17(초안 — 21.10절 TBDR: prepass 선택·메모리 없는 attachment RQ24). 개정 16(초안 — 21장 RS0a 설계: RendererShaders·pass 타입·위치 전용 depth·traits 거르기·정적 메시 정점 입력·GPU Scene 항목 10 float4·격자 2^21 cm·View·Scene RS0 멤버). 개정 15(초안 — 17절 RS0을 RS0a 렌더 단독·RS0b 머티리얼 사용으로 나누고 머티리얼 최소 선행을 적음, 머티리얼 세션 질문 2026-11-28). 개정 14(2026-11-28). UE 5.8 Renderer 모듈이 맡는 일 가운데 **렌더 경로**(Forward+·Deferred)와 그 위에 올라가는 그림자·투명·하늘·안개·후처리의 구조, GI 두 축과 PathTracing 모드의 연결점을 Rocks에 세우는 설계 스펙이다. 범위는 다음과 같다.
- 장면 표현과 게임 → 렌더 전달, view와 가시성
- 공통 frame graph, Forward+와 Deferred가 갈라지는 곳
- GBuffer layout, light grid, 조명 평가, 그림자, 투명·하늘·안개, 후처리·업스케일 연결
- GI 두 축과 PathTracing 모드의 경계(방식 내부는 각 방식의 스펙이 정한다)
- backend 지원표, 렌더러가 머티리얼에 요구하는 계약, 렌더 그래프·셰이더 타입 사용 방식, 성능 예산과 계측
- 단계·완료 기준, 선행 작업에 반영할 요구

**근거 표기.** UE 근거는 UE 5.8.4(`release`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`, 로컬 클론) 원본이다. 경로는 `Engine/Source/Runtime/` 기준이며 다음 약어를 쓴다.

| 약어 | 경로 |
|---|---|
| `R/` | `Renderer/Private/` |
| `RPub/` | `Renderer/Public/` |
| `DSR` | `Renderer/Private/DeferredShadingRenderer.cpp` |
| `RC/` | `RenderCore/` |
| `RU` | `RenderCore/Private/RenderUtils.cpp` |
| `EN/` | `Engine/` |
| `SH/` | `Engine/Shaders/Private/`(셰이더 원문, `Engine/Source` 밖) |

`Editor/`로 시작하는 경로는 `Engine/Source/Editor/` 기준이다. Rocks 경로는 저장소 루트 기준이고 `44bb1d2`(형식 정의 JSON은 `origin/feature/engine-runtime` `6eeba23`)에서 확인했다. 확인하지 못한 사실은 그 자리에 **미확인**으로 적고 19.2절에 모은다.

**상태.** 이 문서는 **설계**다. 정식 렌더러는 화면 마일스톤 다음 단계다([렌더 기반](../RenderBase/18-ScreenMilestone.ko.md) 18.1절 "범위 밖" 첫 항목). 상태 표기는 AssetSystem과 같다: **구현**(동작·시험), **계약**(API·형식이 있고 미지원 값은 명시 오류), **후속**(API도 없음).

**용어 방침.** UE 구조는 따르되 이름은 Rocks 이름을 쓴다. UE 타입·함수·설정 변수 이름은 용어 대응(2절)과 "UE 5.8 방식" 테이블·근거 열에만 적는다. GBuffer·Forward+·clustered·light grid·HZB·CSM·shadow atlas·PCF·TAA·tone mapping처럼 업계에서 함께 쓰는 말은 그대로 쓴다. 계획·RenderBase에 이미 있는 Rocks 이름(`RenderPath`·`ViewDesc`·`RenderInstanceId`·`StaticLighting`·`DynamicGiMethod`·`RenderMode`·`Upscaler`·`RayScene`·`GpuScope`·`FramePacket`·`RenderHandle`)은 그대로 쓴다.

**UE 레거시 제외.** UE가 하위 호환이나 제거 예정으로 남긴 경로는 근거로 삼지 않는다(2026-11-16 사용자 지시). 이 문서에 해당하는 것: clustered deferred shading(제거 예정, "low utility and thus use", `R/ClusteredDeferredShadingPass.cpp:36–46`), SSGI(5.8부터 deprecated, `R/IndirectLightRendering.cpp:599`, `EN/Classes/Engine/EngineTypes.h:463`), 레거시 RT 반투명(`EN/Classes/Engine/Scene.h:116`), 독립 RT 반사(선언만 있고 정의 없음, `R/DeferredShadingRenderer.h:1010, 1018`). 다만 UE가 "Legacy"라고 이름 붙인 GBuffer layout 함수(`RC/Private/GBufferInfo.cpp:247`)는 5.8 새 프로젝트 기본값(Substrate Blendable GBuffer)이 그대로 쓰는 현재 경로이므로 근거로 쓴다(7.1절).

## 목차

- [1. 결정 요약](01-Decisions.ko.md)
- [2. 용어 대응](02-Terms.ko.md)
- [3. 모듈 배치](03-Modules.ko.md)
- [4. 장면 표현과 게임 → 렌더 전달](04-SceneRepresentation.ko.md)
- [5. view와 visibility](05-ViewVisibility.ko.md)
- [6. 공통 frame graph](06-FrameGraph.ko.md)
- [7. Deferred](07-Deferred.ko.md)
- [8. Forward+](08-ForwardPlus.ko.md)
- [9. 그림자](09-Shadows.ko.md)
- [10. 투명·하늘·안개](10-TranslucencySkyFog.ko.md)
- [11. 후처리와 업스케일 연결점](11-PostProcess.ko.md)
- [12. GI 두 축과 PathTracing 모드의 연결점](12-GlobalIllumination.ko.md)
- [13. backend 지원표](13-BackendSupport.ko.md)
- [14. 렌더러가 머티리얼에 요구하는 계약](14-MaterialContract.ko.md)
- [15. 렌더 그래프·파라미터 구조체·셰이더 타입 사용 방식](15-GraphParametersShaderTypes.ko.md)
- [16. 성능 예산과 계측](16-PerformanceBudget.ko.md)
- [17. 단계와 완료 기준](17-Stages.ko.md)
- [18. 선행 작업에 반영할 요구](18-Requirements.ko.md)
- [19. 결정 필요 사항과 미확인 목록](19-OpenDecisions.ko.md)
- [20. 개정 이력](20-Revisions.ko.md)
- [21. RS0a 설계](21-RS0aDesign.ko.md)
- [22. RS0a2 설계](22-RS0a2Design.ko.md)
- [23. RS0b 설계](23-RS0bDesign.ko.md)
- [24. RS1 설계(Forward+ 직접광)](24-RS1Design.ko.md)
- [25. RS2 설계(Deferred)](25-RS2Design.ko.md)
- [26. RS3 설계(그림자)](26-RS3Design.ko.md)
- [27. RS4 설계(2단계 occlusion·GPU 인스턴스 culling·간접 draw)](27-RS4Design.ko.md)
- [28. RS5 설계(투명·하늘·안개)](28-RS5Design/README.ko.md)
- [29. RS6 설계(후처리 사슬 1차)](29-RS6Design.ko.md)
- [30. RS7 설계(G0 기준 조명)](30-RS7Design/README.ko.md)
- [31. RS8 설계(Forward+ MSAA)](31-RS8Design.ko.md)
- [32. RS9 설계(고급 shading model·광원)](32-RS9Design/README.ko.md)
- [33. 텍스처 필터 품질(전역 이방성·공유 샘플러)](33-TextureFiltering.ko.md)
- [34. RS10 설계(screen-space 반사·contact shadow·간접광 합성)](34-RS10Design.ko.md)
- [35. RS11 설계(GI·반사 방식 선택, 간접광 배율, PathTracing 골격)](35-RS11Design.ko.md)
- [36. VoxelConeTracing 설계(SVOTI 형태 동적 GI)](36-VoxelConeTracingDesign.ko.md)
- [37. Radia 설계(UE Lumen 대응 동적 GI·반사)](37-RadiaDesign/README.ko.md)
- [38. RS12 설계(skinned 메시·천 정점 입력 RS12e)](38-RS12Design.ko.md)
- [39. RS13 설계(디버그·편집 표시)](39-RS13Design.ko.md)
- [40. A25 볼륨 렌더링 설계(볼륨 안개·지역 안개 볼륨·광선 축)](40-A25VolumeDesign.ko.md)
- [41. RS14 설계(viewport 대상 — 에디터 viewport·미리보기)](41-RS14ViewportTargetDesign.ko.md)
- [42. RN6 설계(편집 보기 모드 — Lit·Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections)](42-RN6ViewModesDesign.ko.md)
- [43. BW 설계(breakwater 렌더러 변경 반입 — 그림자 캐시·하늘 capture 시간 분할·DefaultLit 조명 PS·VCT 개정)](43-BWBreakwaterIntakeDesign.ko.md)
- [44. 볼륨 구름 설계(VC1–VC8 — 추적 CS·볼륨 렌더 타깃·그림자 맵·sky AO)](44-VolumetricCloudDesign/README.ko.md)
- [45. 지형 설계(TNR1 — 지형 렌더 장면·정점 입력 `Terrain`·LOD, 개정 460·464·467·476·478·491·600)](45-TerrainDesign.ko.md)
- [46. 알파 holdout 설계(HO1–HO5 — 출력 알파 전파·primitive·환경·반투명 holdout)](46-AlphaHoldoutDesign.ko.md)
- [47. 이종 볼륨 설계(HV1–HV8 — live shading 단일 산란·조명 캐시·간접광·안개·그림자·preshading·SVT 소비)](47-HeterogeneousVolumeDesign/README.ko.md)
- [48. sparse volume texture 설계(SVT1–SVT6 — 데이터·빌더·GPU page table·스트리밍·셰이더 표본·컨트롤러, 쿠킹·OpenVDB는 에셋 빌드)](48-SparseVolumeTextureDesign.ko.md)
- [49. 편집 picking·선택 외곽선 설계(SP-RN2 — hit proxy pass·점·사각형 picking·선택 외곽선·섹션 고르기와 숨김)](49-EditorPickingOutlineDesign.ko.md)
- [50. 외부 업스케일러 어댑터 설계(UP1–UP5 — 공통 기반·FSR 3.1·DLSS·XeSS·Ray Reconstruction 계획)](50-UpscalerAdapterDesign.ko.md)
- [51. 후처리 catalog 설계(PP1–PP6 — 지역 노출·DOF·motion blur·렌즈/필름·색 보정·HDR 출력·PostProcess Volume·후처리 머티리얼)](51-PostProcessCatalogDesign/README.ko.md)
- [52. 반투명 조명 볼륨 설계(TLV1–TLV7 — cascade 볼륨·광원 주입·그림자·ambient cubemap·temporal·반투명 머티리얼 소비·시각화)](52-TranslucencyLightingVolumeDesign.ko.md)
- [53. 후속 묶음 설계(FU1–FU13 — 앞 장들이 RS-T로 남긴 일)](53-FollowupStages/README.ko.md)
- [54. temporal super resolution 설계(TS1–TS5 — 이력 누적 업스케일·깜박임·가는 물체·되살리기)](54-TemporalSuperResolution/README.ko.md)
- [55. 인스턴스 묶음 설계(RSI1–RSI4·TNR10 — 인스턴스 여럿인 정적 메시·GPU 행 구간·chunk 가시성·grass map 그리기)](55-InstancedMeshDesign.ko.md)
- [56. 스플라인 메시 설계(CM6b4·CM6b5 — 곡선을 따라 휜 정적 메시·제자리 갱신·Polyte)](56-SplineMeshDesign.ko.md)
- [57. 프레임 생성 설계(FG1–FG6 — optical flow·보간·표시 간격·창 층 합성·지연)](57-FrameGenerationDesign.ko.md)
- [58. custom primitive data 설계(CPD1–CPD7 — 컴포넌트의 값을 머티리얼에 공급·제자리 갱신·이전 프레임 값)](58-CustomPrimitiveDataDesign.ko.md)
- [59. 머티리얼 그리기 준비 줄이기(MDP1–MDP4 — 파이프라인 상태 번호·텍스처 import 색인·한 번만 푸는 pass 파라미터)](59-MaterialDrawPreparationDesign.ko.md)
