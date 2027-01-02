# 엔진 컴포넌트 도입 — 11. 개정 기록

[목차](README.ko.md)

## 11. 개정 기록

- 개정 32(2027-01-03): `MaterialBillboardComponent`(CM8)를 설계하고 데이터와 정점 식을 구현했다([엔진 런타임 48장](../EngineRuntime/48-MaterialBillboard.ko.md), [렌더러 60장](../Renderer/60-ViewMeshDesign.ko.md)). 그리기는 렌더러 작업 뒤다.
- 개정 31(2027-01-02): `DrawSphereComponent`를 구현했다([24.3.6절](../EngineRuntime/24-ComponentData/24.3-Primitives.ko.md)). CM3에서 남은 것은 `CylinderComponent`다.
- 개정 30(2027-01-03): CR53의 상세 설계를 [물](../Water/README.ko.md)로 쓰고 9.4·9.6절에 링크. 얕은 물 시뮬레이션 컴포넌트 둘을 후속에서 필수(실험 기반)로 옮겼다(사용자 결정). 필수(실험 기반) 27, 후속 152.
- 개정 29(2026-12-31): CR35의 식생을 [식생](../Foliage/README.ko.md)으로 쓰고 8.5절에 링크. 식생은 플러그인이다(사용자 결정).
- 개정 28(2026-12-28): CR40의 상세 설계를 [Control Rig](../ControlRig/README.ko.md)로 쓰고 9.6절에 링크. CR44의 상태를 BG5까지로 고쳤다.
- 개정 27(2026-12-28): 9.6절에 CR42(MW1–MW5)와 CR44(BG1–BG3)의 구현 상태를 적었다.
- 개정 26(2026-12-27): CR41의 IK Rig 부분을 [IK Rig](../IkRig/README.ko.md)로 쓰고 9.6절 CR41 행에 링크.
- 개정 25(2026-12-27): CR44의 상세 설계를 [애니메이션 예산](../AnimationBudget.ko.md)으로 쓰고 9.6절 CR44 행에 링크.
- 개정 24(2026-12-26): CR15를 CR15a(render target 에셋 — [설계](../RenderTargetTexture/README.ko.md), 지형 세션 담당)와 CR15b(추가 view, 담당 미정)로 나눴다(컴포넌트 세션과 합의).
- 개정 23(2026-12-25): CM6b 스플라인 메시 설계 — [엔진 런타임 46장](../EngineRuntime/46-SplineMesh.ko.md)(지형 세션 담당, 컴포넌트 세션과 합의). `SplineComponent`는 선행이 아니다(양 끝 값만 쓴다).
- 개정 22(2026-12-27): CR42의 상세 설계를 [Motion Warping](../MotionWarping/README.ko.md)으로 쓰고 9.6절 CR42 행에 링크.
- 개정 21(2026-12-26): CR37·CM20의 상세 설계를 [동적 메시](../DynamicMesh/README.ko.md)로 쓰고 8.5절 CR37 행에 링크.
- 개정 20(2026-12-26): CM16 구현 끝 — 남아 있던 시험용 Actor, 링크 정의 그리기, 모서리 띄우기([내비게이션 10장](../Navigation/10-TestActorLinkDrawing.ko.md) NV10).
- 개정 19(2026-12-26): CM16c — navmesh·링크·시험용 Actor·게임플레이 디버거의 디버그 표시는 컴포넌트를 두지 않고 Subsystem이 그린다([내비게이션](../Navigation/README.ko.md) 9·10장, [게임플레이 디버거](../GameplayDebugger/README.ko.md)). `EqsDrawComponent`만 컴포넌트다. CR45(AB9 제외)·CR46·CR47 구현 반영.
- 개정 18(2026-12-24): CM24 게임 프레임워크 컴포넌트 다섯 구현([Modular Gameplay](../ModularGameplay/02-FrameworkComponents.ko.md) MG1).
- 개정 17(2026-12-23): CR48 설계 — [Modular Gameplay](../ModularGameplay/README.ko.md)(단계 MG0–MG7). CR47 구현 끝(단계 SMO1–SMO8).
- 개정 16(2026-12-18): CM6 착수 — ISM은 컴포넌트 세션 담당(사용자 결정). 상세 설계 [엔진 런타임 43장](../EngineRuntime/43-InstancedStaticMesh.ko.md)(CM6a1 데이터·API·bounds·알림·인스턴스 질의, CM6a2 안정 id·이전 변환, CM6a3 인스턴스 body — PhysicsModule 개정, CM6a4 렌더 — Renderer 개정). 스플라인 메시는 CM6b.
- 개정 15(2026-12-15): CR35 지형 쪽 착수 — 상세 설계 [지형](../Terrain/README.ko.md)(단계 TN0–TN15). 지형 컴포넌트 Rocks 이름을 `Landscape*`에서 `Terrain*`으로(사용자 결정 — UE Landscape 대응은 Terrain): `TerrainComponent`·`TerrainCollisionComponent`·`TerrainSplinesComponent`·`TerrainMeshProxyComponent`(8.3절 폐기 표·8.4절 표·8.5절 CR35·8.6절·CD18). 식생 쪽은 그대로 문서 없음.
- 개정 14(2026-12-12): CR31 착수 — 상세 설계 [AI 런타임](../AiRuntime/README.ko.md)(모듈 `Ai`·`GameplayTasks`, 단계 AI1 blackboard·AI2 behavior tree·AI3 gameplay task·AI4 표준 노드·AI5 perception·AI6 smart link·회피·AI7 스크립트 노드·AI8 EQS·AI9 debugger).
- 개정 13(2026-12-12): CR39 착수 — 상세 설계 [엔진 런타임 39장](../EngineRuntime/39-AiController.ko.md)(CR39a 이동 쪽 접점·b AiController 핵심·c PathFollowingComponent·d MoveTo와 경로 관찰). `PathFollowingComponent`와 `BrainComponent` 기반은 CR39가 들이고 CM16은 확인만 한다(ERD122 — NavLinkComponent 선례).
- 개정 12(2026-12-04): CM13 착수 — 상세 설계 [엔진 런타임 35장](../EngineRuntime/35-CharacterMovement.ko.md)(CM13a Character·이동 핵심·바닥·walking·falling·flying·점프, CM13b 웅크림·움직이는 바닥·물리 상호작용, CM13c 헤엄·물리 볼륨). root motion(CR19)·네트워크 예측(CR28)·NavWalking(CR30)·회피(CR31)는 그 선행 때.
- 개정 11(2026-12-04): CM12 완료(CM12a·b·c) — 상세 설계 [엔진 런타임 34장](../EngineRuntime/34-MovementCollision.ko.md)(단계 CM12a 기반·발사체, CM12b PathMover·SpringArm, CM12c Pawn 이동 계열). CR27 상태 갱신(8.5절 — sweep·겹침 해소·미끄러짐·월드 중력은 구현, 나머지는 CM13).
- 개정 11(2026-12-14): Plume 요청 PUR1 반영 — `EffectComponent`(CD16)를 모듈 `EnginePlume`·필드 Plume 12.1절로 등록(8.4·8.7절), CR38 설계·정본을 Plume 스펙으로(8.5절), 플러그인 색인 cull proxy를 Plume 11.7절로 연결(9절).
- 개정 10(2026-11-28): CR7 해소(컴포넌트 이벤트는 리플렉션 `Event` 필드 — EventReflection ED13, 물리 PH4e가 hit·overlap을 그렇게 넣음. 필드 없는 이벤트의 slot 표는 SE-W8 몫), CR10 구현 상태, CM3·CM5 선행과 `TimelineComponent` 행 갱신(4.1·4.2·4.6절, 3절).
- 개정 9(2026-11-24): 데이터 먼저 예외(사용자 결정 — 5절 D1–D5, 상세 ER 24장).
- 개정 8(2026-11-24): CM0을 엔진 런타임 S7–S14 뒤로 앞당김(사용자 결정 — 5절, 상세 설계 ER 23절), CR1·CR4·CR6·CR11·CR26 상태 갱신(4.1·4.3·4.5절), 4.7절 셰이더 선행(SL 단계 — 엔진 셰이더 5장 SLR7, rocks-c1 요청).
- 개정 7(2026-11-23): CR48의 PlayerState 명칭을 ER 2·3절과 1절 단계표에 반영(사용자 지시), 9.9절 남은 항목 해소.
- 개정 6(2026-11-23): 9절 플러그인 컴포넌트(3부) 추가(사용자 지시) — `Engine/Plugins` 139개 플러그인의 클래스 418개를 상속 추적으로 전수 분류(필수 31·필수(실험 기반) 25·대체 28·제외 10·후속 154·편집기 26·범위 밖 124·아님 20), 선행 CR40–CR54, 묶음 CM22–CM31(+ CM20에 `ProceduralMeshComponent`), 결정 CD19–CD24. CD13(색인만)을 CD19로 대체하고 8.9절 색인을 지움. 같은 추적으로 2부 재대조 — 빠진 deprecated 4종(`UAtmosphericFogComponent`·`ULandscapeMeshCollisionComponent_DEPRECATED`·GeometryCollection ISM pool 2종)을 8.3절 제외에 더함(2부 제외 4 → 8). 2부 이름을 CD24 규칙으로 맞춤(`Hlod…`, `AiPerception…`, 내비 디버그 표시 `…Draw`). 9.9절 다른 문서 개정 반영(EIP 15.1·16.1·21·24.1·33.2절, AU 3.15.2·9.1절). 리뷰어 1명 교차검증 반영: namespace 한정 부모로 빠진 26종(MeshPartition modifier·MeshPartitionWater·PCG 어댑터·시험 1), EIP 인용 절 번호 정정(24.3절 Live Link, 16.2·16.3·33.2절 rope·vehicle), CR43·CR44 근거, `UWaterTerrainComponent` 역할(지형 → 물 정보 텍스처), DaySequence·InstancedActors의 CD20 판정 사유, MetaHumanSDK·LidarPointCloud를 범위 밖에서 후속으로, `UDirectMeshControlComponent`(실험)를 편집기에서 후속으로, `UMoverCVDSimDataComponent`를 대체에서 범위 밖(Chaos 디버거)으로, CR48에 PlayerState, CM30·CM31 선행 정리, ISM pool 정의 줄, MotoSynth 의존 행 분리. 확인하지 못한 것·개정 기록을 10·11절로 옮김.
- 개정 5(2026-11-23): 8.8절 다른 문서 개정 반영(EIP 16.1·19·20.5·21절).
- 개정 4(2026-11-23): 8절 폴더 밖 컴포넌트(2부) 추가(사용자 지시) — Engine 다른 폴더·Runtime 다른 모듈 전수 분류(필수 56·대체 2(`USynthComponent`·`UMediaSoundComponent` — AU 9.1절)·제외 4·후속 38·편집기 9·아님 13), 선행 CR27–CR39, 묶음 CM12–CM21, 결정 CD13–CD18, 플러그인 색인. `PathMoverComponent`를 CM5에서 CM12로. 리뷰어 1명 교차검증 반영: 빠진 `UMediaSoundComponent`(대체)·`UMockDataMeshTrackerComponent`(XR 후속), 절차 식생은 UE 실험 기능이라 후속, AI 컨트롤러 선행 CR39, CR29 정본을 EIP 20.5절 `CameraDirector`로, CM12·CM13에 CM3, `LandscapeMeshProxyComponent`를 CM19로, 플러그인 색인의 모델링 도구·Dataflow·단계 표기 정정. 확인하지 못한 것·개정 기록을 9·10절로 옮김.
- 개정 3(2026-11-23): 남아 있던 두 항목을 권장안으로 확정(사용자 지시) — CD11 Tick 단계 UE 대응(ER 8절 대응표, EIP 20.2절), CD12 디버그·편집 표시(RN 4.2절 세 경로, 11.2절 PC9a·PC9b, 17절 RS13). CR8a·CR23 상태를 결정으로.
- 개정 2(2026-11-23): 7절 다른 문서 개정 반영. CR23 정본을 RenderBase에서 Renderer 4.2절로 정정. `LightmassPortal` 대응 이름을 `LightPortal`에서 `LightBakePortal`로(사용자 지적 — 베이크 전용 의미, CD6).
- 개정 1(2026-11-23): 리뷰어 1명 교차검증 반영 — CM1을 CM1a(정적 메시, RS0)·CM1b(광원, RS1·RS3)로 나누고 화면 마일스톤 범위를 CM0+카메라로 정정, 게임 프레임워크 선행 CR26 추가(입력·햅틱), 볼륨 안개·구름을 CM11로, CR5 근거(객체 단위 EditorOnly 미활성), 3절과 4.6절 선행 불일치·ID 오기 정정, PawnNoiseEmitter·HISM·InputComponent 인용 정정, 1.2절 Runtime 다른 모듈(UMG·Foliage·Landscape·AIModule).
- 개정 0(2026-11-23): 첫 초안. 분류(필수 58·대체 3·제외 4·후속 프로필 1), 선행 CR1–CR25, 묶음 CM0–CM11, 결정 CD1–CD10 권장안.
