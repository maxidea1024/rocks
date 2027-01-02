# Ignis — 14. 단계·선행·다른 문서 개정

[목차](../README.ko.md)

## 14. 단계·선행·다른 문서 개정

절 파일(2026-12-18 — 500줄을 넘어 폴더로 옮겼다, 내용 변경 없음):

- [14.6 IG1 세부](14.6-IG1Details.ko.md)
- [14.7 IG2 세부](14.7-IG2Details.ko.md)
- [14.8 IG3 세부](14.8-IG3Details.ko.md)
- [14.8.4 IG3 추출·진단·시험](14.8.4-IG3Extraction.ko.md)
- [14.8.8 IG3 휘는 메시 추출](14.8.8-BentMeshes.ko.md)
- [14.8.9 IG3 조립 메시 추출](14.8.9-AssemblyMeshes.ko.md)
- [14.8.10 IG3 높이 그림으로 미는 메시 추출](14.8.10-DisplacedMeshes.ko.md)
- [14.8.11 IG3 저장한 자료로 만드는 인스턴스](14.8.11-SavedInstances.ko.md)
- [14.8.12 IG3 인스턴스의 "구운 가림" 표지](14.8.12-BakedOccluderMarks.ko.md)
- [14.9 IG4 세부](14.9-IG4Details.ko.md)
- [14.9.3 IG4 문맥 값·입력 공급](14.9.3-IG4ContextValues.ko.md)
- [14.9.4 IG4 텍스처·표면 데이터·시험](14.9.4-IG4Surfaces.ko.md)
- [14.9.9 IG4 표면 굽기 구현](14.9.9-IG4SurfaceBaking.ko.md)
- [14.9.10 IG4b 입력 지문·유효성](14.9.10-IG4bFingerprints.ko.md)
- [14.9.11 IG4 채널마다 정하는 표면 공간](14.9.11-ChannelSpaces.ko.md)
- [14.9.12 IG4 머티리얼 평가기 모듈](14.9.12-MaterialEvaluationModule.ko.md)
- [14.10 IG5 세부](14.10-IG5Details.ko.md)
- [14.11 IG6 세부](14.11-IG6Details.ko.md)
- [14.12 IG6d 세부 — CapturedScene 하늘](14.12-IG6dDetails.ko.md)
- [14.13 IG6d3 세부 — 하늘의 볼륨 구름](14.13-IG6d3Details.ko.md)
- [14.14 IG6d4 세부 — 하늘의 sky 재질](14.14-IG6d4Details.ko.md)
- [14.15 IG7 세부 1 — 후처리·denoise·atlas](14.15-IG7Details.ko.md)
- [14.16 IG7 세부 2 — 게시·실행·Strata](14.16-IG7PublishDetails.ko.md)
- [14.17 IG13 세부 — 스트리밍 셀의 조명 자료](14.17-IG13Details.ko.md)
- [14.18 IG8 세부 — 볼륨 라이트맵](14.18-IG8Details.ko.md)
- [14.19 IG7g 세부 — 구운 조명 보기](14.19-IG7gVisualization.ko.md)
- [14.20 IG-V 세부 — 진행 중 미리보기](14.20-IGVPreview.ko.md)

### 14.1 선행 WT: WorldSettings 정식 구현

Ignis의 레벨 굽기 설정(4.2절 `lightBakeSettings`)은 UE와 같이 WorldSettings에 둔다. Rocks에는 UE `AWorldSettings`에 해당하는 것이 없다. `World::Settings()`(`config::ConfigContext`)는 프로젝트·엔진 설정 문맥(UE `GetDefault<U…Settings>`에 해당)이고 레벨에 저장되는 값이 아니다. 다른 자리(LevelAsset 필드·프로젝트 설정)에 임시로 두지 않고 WorldSettings를 먼저 정식으로 만든다(IGD14).

- **범위(WorldSettings 스펙이 정함).** UE `AWorldSettings`(`EN/Classes/GameFramework/WorldSettings.h`)에 해당하는 레벨별 설정 Actor. 스펙은 [WorldSettings](../../WorldSettings/README.ko.md)(개정 1)다. Level마다 하나, 주 Level(UE persistent Level 대응 — WorldSettings 2.4절)의 것이 World 전체에 적용된다(UE `ULevel::GetWorldSettings`·`UWorld::GetWorldSettings` — `EN/Classes/Engine/Level.h:1159`, `World.h:2938`). 레벨 패키지에 저장되고, Strata "World Settings" 패널(UE 배치)에서 고친다. 이름 규칙과 리플렉션 ID 등록은 엔진 규칙대로다.
- **이미 기다리는 소비자**(다른 문서가 "World 설정이 생기면"으로 남겨 둔 것): 기본 Director(EngineRuntime 19장), KillZ·월드 경계(34장), World 중력 override(26·34장), 시간 배율 범위(5장), 기본 리버브·기본 사운드 믹스(오디오 3.15·3.43절). (개정 3 정정: 개정 1–2가 넣은 28장 ERD57 "World 설정"은 World 모듈 `PostProcessSettings` struct를 뜻하고, 37장 시네마틱 카메라 프리셋은 이미 프로젝트 설정이라 WorldSettings 소비자가 아니다 — WorldSettings 1.3절.) WorldSettings 스펙은 이 목록 전부의 필드 자리를 정하고, 필드별 구현 단계는 각 소비자 문서가 가진다.
- **Ignis가 더하는 것**: `lightBakeSettings` 묶음(4.2절 테이블 — 형 `LightBakeWorldSettings`, EditorOnly)·`forceNoPrecomputedLighting`·`forceVolumeLightmapsOnly`(WorldSettings 3.2절)와 Strata 패널의 "Lightmass" 범주에 해당하는 "Light Bake" 범주.
- **순서**: WorldSettings 스펙(별도 문서 `Docs/Design/WorldSettings/`) 작성·리뷰 → WT1·WT2(Actor·편입·저장 — WorldSettings 6.3절) → IG3(`BakeScene` 추출이 설정을 읽음, 위 필드를 더함). 패널(WT4)은 IG3의 선행이 아니다. IG1·IG2는 WT와 겹쳐 진행할 수 있다. 단계 코드 WT는 Strata 40장 WS1(편집 World subsystem)과 겹치지 않게 개정 3에서 WS를 바꾼 것이다.

### 14.2 선행 IG-RT: Graphics 가속 구조 API

- 8.3.1절 테이블의 최소 API(BLAS·TLAS 빌드, scratch 크기 질의, compute 셰이더 TLAS 바인딩, DXC `RayQuery` 셰이더 형식)를 Graphics에 넣는다. D3D12·Vulkan만이다.
- 렌더러의 `RayScene`(계획 14.4절)이 나중에 이 API 위에 선다. 그래서 API 설계는 RenderBase 문서 개정으로 먼저 싣고(14.3절 테이블), 렌더 세션에 알린 뒤 구현한다. Ignis가 구현한다(렌더 세션 작업을 쓰지 않음).
- 시험: Graphics 시험에 삼각형 하나 TLAS + compute ray query hit 단언(D3D12, Vulkan, lavapipe).
- IG9(GPU 백엔드)의 선행이다. CPU 단계는 IG-RT를 기다리지 않는다.
- **끝**: RayScene RT1이 대신 구현했다([RayScene 2장](../../RayScene/02-GraphicsApi.ko.md), 41e957608a).

### 14.3 다른 문서 개정

| 문서 | 개정 | 요청 ID | 단계 |
| --- | --- | --- | --- |
| 전체 구현 계획 14.10절 | bake 스펙 링크(이 문서), LT01–LT06 대응(13.1절) | — | IG0 |
| Renderer 30장 RS7 테이블 | RS7e "bake 스펙 — 없음" → 이 문서, 막힘 해제(IG1 데이터 타입이 생기면 합성 데이터로 시작 가능) | RQ-IG1 | IG0 |
| Renderer 12.1·14.3절 | 정책 차원 {없음, HQ, HQ + 그림자, LQ(+ 모바일 그림자), 볼륨}(11.4절), `ambientOcclusionStaticFraction`(11.6절), 미구움 규칙(11.3절), Static 광원·sky light 렌더 규칙(11.6절) | RQ-IG2 | RS7e |
| Renderer GPU Scene(15장 근처) | primitive 데이터 라이트맵 번호 둘, 라이트맵 자료 버퍼(11.5절) | RQ-IG3 | RS7e |
| Renderer 42장 view mode 테이블 | 라이트맵 밀도, UV 겹침, texel 유효성, Stationary Light Overlap, 볼륨 라이트맵 시각화(12.6절) | RQ-IG4 | IG7·RS7e |
| RenderBase(Graphics 장) | 가속 구조 API(14.2절) | RQ-IG5 | IG-RT |
| 엔진 셰이더 A14 | "bake 스펙 없음" → 이 문서, 함수 서명은 9장 형식, 정책 다섯 | — | RS7e |
| 레벨 패키지 | `LevelAsset.lightingData`(Soft 참조 — IGD25), `_LightingData` 패키지 규칙, Level 인스턴스 결과 저장 위치(9.6절) | — | IG1 |
| 컴포넌트 카탈로그 | `LightBakeImportanceVolume`·`VolumeLightmapDensityVolume`(VolumeShape, CD1), `LightBakePortalComponent` 구현 단계, primitive `lightBakeSettings`·`lightmapType`, 광원 `lightBakeSettings`(4.2절) | — | IG3 |
| Polyte | Polyte 데이터를 가진 메시의 추출. 원래 LOD 0을 보통 Static 메시처럼 굽는다(14.8절) | RQ-IG7(닫음 — 개정 127) | — |
| 메시·애니메이션 에셋(축소 LOD) | 축소 LOD 빌드가 생겨 Ignis 추출 경로의 IGN009 시험(공유 LOD UV 대조 — 14.8.4절)을 더함 | RQ-IG8(닫음 — 개정 125) | — |
| 지형(Terrain) TN5·TNR1c | 지형 component 조합 머티리얼 instance(weightmap·layer 정적 파라미터)가 생기면 Ignis IG3e2(Terrain 가림 추출 — 14.8.4절)를 시작함. 지형 세션에 알림 | RQ-IG9 | IG3e2 |
| 컴포넌트·렌더 CM6a4(ISM 렌더) | ISM 인스턴스 렌더 행렬을 굽기와 같은 규칙(인스턴스 × 컴포넌트 → 행 Gram-Schmidt — UE `ISMInstanceDataSceneProxy`)으로 만듦(14.8.4절 IG3e1) | RQ-IG10 | CM6a4 |
| 메시·애니메이션 에셋 | 라이트맵 UV 설정 "보존" → "구현(IG2)"(스킨은 보존 유지), 경고 `LightmapUvPackFailed`·`LightmapSettingAdjusted`, 라이트맵 설정 제약(임포트·쿠킹·추출 — 14.7.3절), 빌드 입력 scheduler(14.7.2절), LOD별 원본 여부(4.1절 LOD 규칙) | — | IG2 |
| 머티리얼 19장 | `MPQ-LightBake` 소비자 = Ignis, `LightBakePassSwitch`의 pass = `lightBake` 대상, 근사 연산 상수(6.5절) | — | IG4 |
| 머티리얼 6장 IR 노드 규칙(`06-IR/ContextAndSupply`)·12장 쿠킹 | `lightBake` 대상이면 `GlobalIlluminationPassSwitch`는 StaticIndirect, CustomWorldNormal이 이어진 `ReflectionVector`는 (0, 0, −1)(UE `FLightmassMaterialCompiler`, 14.9.1절). 번역 입력 조립 공개 클래스 `MaterialTranslationPrepared`(모으기는 쿠킹과 같은 함수) | — | IG4a1 |
| 텍스처 시스템(TextureTools)·MaterialCook | `BuildTextureLinear` 인자 `TextureLinearChannels`, `DescribeTextureLinear`, `TextureCookSampler`, MaterialCook 텍스처 종류 함수 공개(14.9.4절, 개정 49) | — | IG4a4 |
| [WorldSettings](../../WorldSettings/README.ko.md)(개정 1) | 14.1절 | — | WT |
| 진행 보고 10장(소식 끊김 감시) | `ChildProgressReaderDesc::silenceLimitMilliseconds`(기본 0 = 끔 — 14.10.12절) | — | IG5e |
| 압축 3.3절·빌드 타깃·컴파일러 진단 | 서드파티 manifest `exceptions`(14.10.2절, IGD69) | — | IG5a |
| 진행 보고 10장(프로세스 경계) | `ParentControlListener` 확장 명령 처리기 등록(지금은 `cancel`만, 모르는 줄은 Warning 뒤 버림), `ChildProgressReader` 확장 사건 처리기 등록 — Ignis 명령 `ignis.priority`·`ignis.viewportRealtime`(IG9), 사건 `ignis.preview`(3.6·12.7·14.20.2절) | RQ-IG6 | IG-V |
| 에셋 시스템 쿠커(TargetProfile) | `highQualityLightmaps`·`lowQualityLightmaps`(UE 대상 플랫폼 기능 `HighQualityLightmaps`·`LowQualityLightmaps` — 14.6.9절, LQ 칸은 Rocks 확장) | — | IG1c1 |
| 에셋 시스템 10.2절(쿠킹 폐포) | 쿠킹 처리기의 의존 판정 `ClassifyCookDependency`(Skip·Follow) — 대상 색인 태그로 프로파일별 의존 제외, Soft 조명 자료 함께 쿠킹(14.6.9절, 에셋 시스템 개정 32) | — | IG1c1 |
| 렌더 설정(CVar) | 라이트맵 밀도 기준 `idealLightmapDensity` 0.2·`maxLightmapDensity` 0.8(5.5절) | RQ-IG4에 포함 | IG7 |

- 렌더 세션에는 RQ-IG1을 바로 알린다(막힘 해제는 급한 공지에 해당). 나머지 RQ는 RS7e를 시작할 때 이 테이블로 넘긴다.

### 14.4 외부 라이브러리

| 라이브러리 | 쓰는 곳 | 판 | 비고 |
| --- | --- | --- | --- |
| Embree 4 | `IgnisCpu` | 4.5.0 | 내부 tasking(TBB 없이), x64 SSE2·Arm64 NEON 하나씩, `exceptions` 선언(14.10.2절) |
| Open Image Denoise | `IgnisRunner`(10.3절) | 2.5.1 | CPU 장치와 `RTLightmap`만. x64 SSE4.2·Arm64 NEON 폭 8 하나씩, TBB 없이 부르는 쪽의 병렬 함수로(14.15.5절). 필터 `maxMemoryMB` 고정(10.3절) |

- 둘 다 ThirdParty 규칙(라이선스 Apache 2.0, 소스 빌드, 판 고정, 보안 갱신 기록)을 따른다. 굽기 도구 쪽(Developer·Programs)에만 링크하고 게임 실행 파일에는 들어가지 않는다.

### 14.5 단계

| 단계 | 내용 | 선행 | 완료 조건 |
| --- | --- | --- | --- |
| IG0 | 이 스펙(리뷰 반영) | — | 리뷰 반영, 14.3절 IG0 행 개정 |
| IG1 | `StaticLighting` 모듈: 데이터 타입, `LevelLightingData` 에셋, 인코딩(IgnisCore)·디코딩(CPU 짝) 왕복, 등록부(11.2절), 레벨 패키지 필드. 세부 IG1a–IG1c는 14.6절 | IG0 | 13.2절 인코딩·직렬화 시험, 합성 데이터 에셋 저장·적재 |
| IG2 | `LightmapUvLayout`(5장), 검사기, 라이트맵 제약, LOD 규칙 | IG0 | 13.2절 배치 시험 |
| IG3 | `BakeScene` 추출·형식·revision·진단(4장), 볼륨·portal 컴포넌트, primitive·광원 설정 필드, 가림 전용 대상(ISM — IG3e1, Terrain은 IG3e2로 따로 — RQ-IG9). 세부 IG3a–IG3e2는 14.8절 | WT1·WT2, IG1, IG2 | 13.2절 직렬화, Cornell box 장면 함수(13.3.1절). 지문 시험(13.8절 첫 항)은 IG4b로 옮김(14.8절) |
| IG4 | `BakeMaterialProfile` 평가기(6장), 표면 데이터 캐시. 세부 IG4a1–IG4a5는 14.9절. IG4b: 입력 지문(11.3.1절)·유효성 hook 등록·광원 키 테이블(IG3에서 옮김 — 머티리얼 굽기 캐시 키가 지문에 들어가서) | IG3 | 13.2절 머티리얼 시험 전 연산, 지문 시험(13.8절 첫 항) |
| IG5 | IgnisCore 추정식(7장) + CPU 백엔드(Embree) + `IgnisWorker` 프로세스·진행·취소, 라이트맵 직접·간접. 세부 IG5a–IG5f는 14.10절 | IG4, Embree | 13.3절 해석 장면, 13.5절 항 분리(라이트맵 몫) |
| IG6 | Stationary 정적 그림자 SDF·채널 배정, 하늘 가림, 하늘 CapturedScene(4.3절). 세부 IG6a–IG6c는 14.11절, IG6d는 14.12·14.13절 | IG5 | 13.3절 그림자 장면, 13.5절 |
| IG7 | 후처리(10장), atlas 배치, 원자 게시, `bake-lighting` commandlet, Strata Build 메뉴·stale·시각화(12장). 세부 IG7a1–IG7f는 14.15·14.16절, IG7g는 14.19절 | IG6, OIDN | 13.8·13.10절 |
| IG8 | 볼륨 라이트맵(9.5절) + 레벨 나누기. 하위 단계 IG8a–e(14.18.1절) | IG5, IG7e | 14.18.10절, 13.7절 |
| IG9 | GPU 백엔드(8.3절) | IG-RT, IG7 | 13.4절 |
| IG10 | Terrain·인스턴스 메시 대상 | IG7 | 대상별 13.3·13.6절 시험 |
| IG11 | 굽기 AO: UE `FLightmassWorldInfoSettings`의 AO 필드(`bUseAmbientOcclusion`·`bGenerateAmbientOcclusionMaterialMask`·`DirectIlluminationOcclusionFraction`·`IndirectIlluminationOcclusionFraction`·`OcclusionExponent`·`FullyOccludedSamplesFraction`·`MaxOcclusionDistance`)와 AO material mask 텍스처 | IG7 | 9.4절 AO, UE 대조 |
| IG12 | RS7e와 함께 런타임 대조(13.6절), 두 경로·네 backend 영상 | IG7·IG8, RS7e | 13.6절 전부 |
| IG13 | 스트리밍 셀의 조명 자료(월드 스트리밍 WS8의 조명 몫): atlas 묶음, 쿠킹 때 나누기, 셀과 함께 읽기. 세부 IG13a–e는 14.17절 | IG7e, NV9. 화면 확인은 RS7e1, 볼륨은 IG8·RS7e4 | 14.17.8절 |
| IG-V | 진행 중 미리보기(12.7절): 초벌·tile 스냅샷·미리보기 층·보이는 것 먼저·굽기 중 편집 재시작·진행 막대·`DuringInteractivePreview`. 세부 IG-V1–IG-V6은 14.20절 | IG7, RQ-IG6 | 13.11절, Strata 스냅샷 확인 |
| IG-P | 성능 측정(`IgnisBench`), light grid·광선 묶음 등 측정 기반 개선 | IG9 | 8.5절 측정 항목 |
| IG-U | UE 대조(13.9절), RocksExport 내보내기 | IG7 | 13.9절 |
| IG-D | 분산 굽기 | IG7 | 1.3절 |
| IG14 | 중정 장면(Sponza — 13.3.2절). IG14a 메시·텍스처와 Cycles 그림, IG14b 콘텐츠 가져오기와 레벨 저장 도구, IG14c 굽기·쿠킹·화면 | IG7e, IG8 | 13.3.2절 확인 |
| IG-S | 조명 시나리오 선택(한 번에 한 벌 — 혼합 없음, IGD23)·adaptive probe volume(LT04) | IG8 | 계획 M5·M6 |

- IG-V는 계획 14.10절 필수(progressive preview)라 후속이 아니다. IG7 바로 뒤에 한다.
- 렌더 RS7e는 IG1이 끝나면 합성 데이터로 시작할 수 있다. 실제 결과로 하는 대조는 IG12다.
- Strata 화면 확인은 스냅샷·창 캡처로 직접 한다(IG7·IG12 끝).
- 굽기 시험은 Cornell box 레벨(13.3.1절, IGD28)을 기본 장면으로 쓴다. 장면 함수는 IG3, TestContent 레벨은 IG7에서 만든다.
