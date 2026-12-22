# Ignis — 정적 조명 베이커 상세 설계

기준일: 2026-12-22 · 개정 55(IG4a5 구현 — 표면 굽기·추출 연결·너겟 캐시) · 개정 54(IG4a5 설계 리뷰 — 불투명도 출처·캐시 키·보수적 덮기) · 개정 53(IG4a4 구현 리뷰) · 개정 52(IG4a5 세부 — 표면 굽기 하위 단계 넷·정수 격자 덮기·추출 연결·캐시) · 개정 51(IG4a4 구현 — 텍스처 검사·CPU 표본·WARP 텍스처 경우) · 개정 50(IG4a4 설계 리뷰 반영 — `OnlyFirstMip`·이방성 filter·캐시 키를 쿠킹과 화면에 맞춤) · 개정 49(IG4a4 세부 — 텍스처 검사와 빌드를 나누고 표본은 평가기가 한다) · 개정 48(IG4a3c 구현 — 굽기가 런타임 상수 프로그램 값을 읽는다) · 개정 47(IG4a3b·IG4a3c 리뷰 반영 — 상수 블록 만들기와 평가를 나눔) · 개정 46(IG4a3c 설계 바꿈 — 파라미터 식은 런타임 상수 프로그램 값을 읽는다 IGD56) · 개정 45(IG4a3b 구현 — 파라미터·텍스처·컬렉션 값을 조합마다 만들어 공급) · 개정 44(IG4a3a 리뷰 반영 — 라이트맵 UV 검사·고정값·시험 보충) · 개정 43(IG4a3a 구현 — 입력 공급·값 출처 테이블, 칸마다 다른 문맥 값의 `perLane` 표시) · 개정 42(IG4a3 리뷰 반영 — 파라미터 표·연결은 쿠킹과 같은 공용 클래스 IGD55, 지금 자리는 quad 배열, 기저·`ObjectPosition` 식을 런타임과 맞춤, profile 상태는 조합마다) · 개정 41(IG4a3 세부 — 공급·값 출처 테이블·격자 값·컬렉션 펼치기 IGD54·profile 근사 IGD53) · 개정 40(IG4a2c 구현·리뷰 반영 — Double 담기 기준은 가장 가까운 tile 배수, Double 오차 0과 (b), `Reciprocal` 나누기 줄, Noise LUT 3D 줄, 파일 목록) · 개정 39(IG4a2c 리뷰 반영 — WARP 시험은 EngineTests·D3D12Graphics 링크, 그리기 확인, Double 전부 대조, 단계 사이 struct) · 개정 38(IG4a2c 세부 — WARP 하네스 범위 86개, pass 셰이더 입력, 삼각형마다 격자 묶음, Preview 담기, 시험 목록) · 개정 37(IG4a2b 구현 — 단계 경계 공용 함수, `Supply`면 `CustomizedUv` 정점 루트 없음, `Interpolate` 피연산자 검사, 결과 형 계약, profile 행 255 초과 거부) · 개정 36(IG4a2b 리뷰 반영 — 단계는 평가 상태, 단계별 닿음, `PixelNormal`은 원문 값 그대로, 캔버스 삼각형·quad, `Pending` 담는 칸, 하네스 `TexCoord` 선택) · 개정 35(IG4a2b 세부 — 묶음 기하·정점 단계 보간·평가기가 채우는 `TexCoord`·`PixelNormal`, `Pending` 칸 mask, LUT 표본 식, 텍스처 연산을 IG4a4로) · 개정 34(IG4a2a 평가기 — 칸·Branch·실패 코드, 연산 테이블 평가 함수 칸, `atan2`·`pow`·`step` 특수값 DXC 확인, `mul`·`dot` 축약 없음) · 개정 33(IG4a2a 확인 — 형 계약은 IrBuilder가 보장, 레코드 수명 복사 없음) · 개정 32(IG4a2 세부 리뷰 반영 — DXC 내림 세 묶음, 특수값·고정값, `Fmod`, 비정규 수 IGD50, `Pending` IGD51, `WorldPositionTile` 계약, Noise 표 직접 표본) · 개정 31(IG4a1 리뷰 반영 — 표면 기저는 UE 캔버스 값, 노멀 훑기 정정) · 개정 30(IG4a2 세부 — 하위 단계 셋, DeterministicMath 함수 여덟, WARP 대조 하네스, IGD48·IGD49) · 개정 29(IG4a1 구현 — `MaterialTranslationPrepared`, `variantHash` = 번역 너겟 키, 진단 칸 `asset`·`node`) · 개정 28(IG4 설계 리뷰 반영 — 정점 단계 보간, Double tile + offset, 품질 None, `MaterialTranslationPrepared`, 문맥 값 정정, 캐시 키 보강, IGD47) · 개정 27(IG4 세부 — 머티리얼 번역 연결·해석기·문맥 값·텍스처·표면 데이터, quad 미분, IGN033·IGN034, IGD42–IGD46) · 개정 26(IG3d4 리뷰 반영 — 32F 하늘 배율 기준, Directional IES는 밝기만, 시험 보강) · 개정 25(IG3d3 리뷰 반영 IG3d4 — 텍스처를 빌드 값으로, 하늘은 UE 처리된 cube 규칙, IES 밝기, IGD41) · 개정 24(IG3e를 IG3e1 ISM·IG3e2 Terrain으로 나눔 — ISM 행렬 Gram-Schmidt·LOD 0, IGD40) · 개정 23(IG3d3 세부 — 텍스처 풀기, IGD39) · 개정 22(IG3d2 세부 — 원본은 에디터 패키지 집합에서, IGN032, IGD37·IGD38) · 개정 21(IG3a 구현 — `StaticLightingTypes` 모듈·굽기 설정 필드·`LevelLightingData` 판 2, 모듈 의존에 ObjectRuntime) · 개정 20(14.8절 IG3 세부 — IG3a–IG3e, 지문을 IG4b로, 진단 IGN026–IGN031, 설정 형 모듈 `StaticLightingTypes`, IGD31–IGD36, 설계 리뷰 반영) · 개정 19(IG2c 구현 — 검사기 `CheckLightmapUvs`는 표시 배열 할당 때문에 `Result`를 돌려줌, 해상도·LOD 규칙 함수) · 개정 18(IG2b 구현 — 빌드 연결·채널 규칙·제약 두 경로·임포트·쿠킹, 가득 찬 채널·제약 경고 결정) · 개정 17(IG2a 구현 — `LayoutLightmapUvs`·2D 할당기, 정렬은 UE IntroSort 이식, 시험 장면 보강) · 개정 16(IG2 세부 — UV 배치·빌드 연결·설정 제약·검사기·LOD 규칙, IGD29·IGD30, 리뷰 반영) · 개정 15(IG1c2b 쿠킹 흐름 시험 장면 — Cornell box 모양, 조명 자료는 alwaysCook 밖) · 개정 14(라이트맵 굽기 시험 기본 장면 Cornell box — IGD28) · 개정 13(IG1c2를 IG1c2a·IG1c2b로 나눔 — 처리기·태그·레벨 판정과 쿠킹 흐름·적재 시험, 에셋 타입 모듈 목록에 `StaticLighting`, 쿠커 버전 3) · 개정 12(14.6.9절 IG1c 세부 — 처리기 의존 판정·`StaticLightingCook`, 설계 리뷰 반영) · 개정 11(IG1b2 리뷰 반영 — 알림 안 주 Level, 인스턴스 재알림) · 개정 10(IG1b2 구현 — `StaticLightingWorld` 등록부) · 개정 9(IG1b1 리뷰 반영 — 알린 Level만 Removing, listener 안 DestroyLevel Busy) · 개정 8(14.6.8절 IG1b2 세부 — 찾기 결과·대상 Level 알림·인스턴스 볼륨) · 개정 7(IG1a 리뷰 반영 — Validate 넘침·벽돌 층 규칙, Float3Packed 작은 값) · 개정 6(IG1b 나눔·14.6.6–14.6.7절 정정) · 개정 5(IG1a 구현 반영) · 상태: **설계(리뷰 반영) — IG1 진행**

Ignis는 Rocks의 정적 조명 베이커다(이름: 사용자 결정 2026-12-16). UE 5.8.4의 CPU Lightmass와 GPU Lightmass가 하는 일을 한 기능 안의 CPU·GPU 두 백엔드로 제공한다. 이 문서는 [전체 구현 계획](../EngineImplementationPlan.ko.md) 14.10절이 요구한 "bake 스펙"이다. 렌더러 RS7e(`StaticLighting::Baked` 표본 — [RS7 설계](../Renderer/30-RS7Design.ko.md))가 이 문서를 기다린다.

근거 문서:

- 계획 14.3절(GI 두 축)·14.4절(`RayScene`)·14.10절(라이트맵·프로브, LT01–LT06).
- [렌더러](../Renderer/12-GlobalIllumination.ko.md) 12.1절, [엔진 셰이더](../EngineShaders/04-Areas/04.14-StaticLighting.ko.md) A14, [머티리얼](../MaterialSystem/README.ko.md) 6장 IR·19.12절, [진행 보고](../ProgressReporting/README.ko.md), [레벨 패키지](../LevelPackage/README.ko.md).
- UE 5.8.4 원본(로컬 클론, commit `f45729c0b6f0`). 경로 약어는 1.6절.

| 장 | 내용 |
| --- | --- |
| [1. 범위·목표·이름](01-ScopeTerms.ko.md) | 완료 흐름, 들이는 것·미루는 것, 이름 대응, 용어, UE 경로 약어 |
| [2. UE 5.8 조사](02-UnrealSurvey.ko.md) | CPU Lightmass, GPU Lightmass, 머티리얼 내보내기, 런타임 데이터·저장, 라이트맵 UV |
| [3. 구조](03-Architecture.ko.md) | 흐름, 모듈 배치, 백엔드 interface, 작업 단위, 결정성, 프로세스 경계, 메모리 |
| [4. 입력 고정(`BakeScene`)](04-BakeScene.ko.md) | 포함 규칙(Mobility), 광원·하늘·볼륨, 설정, 파일 형식, revision, 검사 |
| [5. 라이트맵 배치](05-LightmapLayout.ko.md) | 라이트맵 UV 생성, 해상도, texel 밀도 표시, 검사기 |
| [6. 머티리얼 굽기](06-BakeMaterial.ko.md) | 표면 데이터, 평가 공간, CPU 평가기, 연산별 상태, blend mode |
| [7. 추정식](07-Integrator.ko.md) | 출력 항, 표본점, 표본열, 경로 추정, 정적 그림자, 누적, 품질 |
| [8. CPU·GPU 백엔드](08-Backends.ko.md) | 공유 정의, 광선 규칙, Embree, Graphics RT 최소 API, 커널, 선택 조건 |
| [9. 출력 데이터](09-OutputData.ko.md) | 방향성 라이트맵, 정적 그림자 mask, 하늘 가림, 볼륨 라이트맵, `LevelLightingData`, 쿠킹·스트리밍 |
| [10. 후처리](10-PostProcess.ko.md) | 무효 texel, seam(맞추지 않음), denoise, 여백·인코딩·mip·dilation·압축, 볼륨 |
| [11. 런타임 계약](11-RuntimeContract.ko.md) | 렌더러 RS7e 입력, 정책 선택, 상수, 이중 가산, invalidation |
| [12. 작업 흐름](12-Workflow.ko.md) | 에디터, headless, 중단·재개, 원자 게시, stale·영향 범위, 시각화, 진행 중 미리보기 |
| [13. 검증](13-Verification.ko.md) | LT 대응, 단위·해석 장면, CPU↔GPU 대조, 런타임 대조 |
| [14. 단계·선행·다른 문서 개정](14-Stages/README.ko.md) | 선행 WT(WorldSettings)·IG-RT, 다른 문서 개정, 외부 라이브러리, 단계 IG1–IG12 |
| [15. 결정·UE와 다른 점·개정 기록](15-Decisions.ko.md) | 결정 IGD1–, UE와 다른 점, 개정 이력, 리뷰 |
