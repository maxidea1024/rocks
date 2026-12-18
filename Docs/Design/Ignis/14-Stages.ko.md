# Ignis — 14. 단계·선행·다른 문서 개정

[목차](README.ko.md)

## 14. 단계·선행·다른 문서 개정

### 14.1 선행 WT: WorldSettings 정식 구현

Ignis의 레벨 굽기 설정(4.2절 `lightBakeSettings`)은 UE와 같이 WorldSettings에 둔다. Rocks에는 UE `AWorldSettings`에 해당하는 것이 없다. `World::Settings()`(`config::ConfigContext`)는 프로젝트·엔진 설정 문맥(UE `GetDefault<U…Settings>`에 해당)이고 레벨에 저장되는 값이 아니다. 다른 자리(LevelAsset 필드·프로젝트 설정)에 임시로 두지 않고 WorldSettings를 먼저 정식으로 만든다(IGD14).

- **범위(WorldSettings 스펙이 정함).** UE `AWorldSettings`(`EN/Classes/GameFramework/WorldSettings.h`)에 해당하는 레벨별 설정 Actor. 스펙은 [WorldSettings](../WorldSettings/README.ko.md)(개정 1)다. Level마다 하나, 주 Level(UE persistent Level 대응 — WorldSettings 2.4절)의 것이 World 전체에 적용된다(UE `ULevel::GetWorldSettings`·`UWorld::GetWorldSettings` — `EN/Classes/Engine/Level.h:1159`, `World.h:2938`). 레벨 패키지에 저장되고, Strata "World Settings" 패널(UE 배치)에서 고친다. 이름 규칙과 리플렉션 ID 등록은 엔진 규칙대로다.
- **이미 기다리는 소비자**(다른 문서가 "World 설정이 생기면"으로 남겨 둔 것): 기본 Director(EngineRuntime 19장), KillZ·월드 경계(34장), World 중력 override(26·34장), 시간 배율 범위(5장), 기본 리버브·기본 사운드 믹스(오디오 3.15·3.43절). (개정 3 정정: 개정 1–2가 넣은 28장 ERD57 "World 설정"은 World 모듈 `PostProcessSettings` struct를 뜻하고, 37장 시네마틱 카메라 프리셋은 이미 프로젝트 설정이라 WorldSettings 소비자가 아니다 — WorldSettings 1.3절.) WorldSettings 스펙은 이 목록 전부의 필드 자리를 정하고, 필드별 구현 단계는 각 소비자 문서가 가진다.
- **Ignis가 더하는 것**: `lightBakeSettings` 묶음(4.2절 테이블 — 형 `LightBakeWorldSettings`, EditorOnly)·`forceNoPrecomputedLighting`·`forceVolumeLightmapsOnly`(WorldSettings 3.2절)와 Strata 패널의 "Lightmass" 범주에 해당하는 "Light Bake" 범주.
- **순서**: WorldSettings 스펙(별도 문서 `Docs/Design/WorldSettings/`) 작성·리뷰 → WT1·WT2(Actor·편입·저장 — WorldSettings 6.3절) → IG3(`BakeScene` 추출이 설정을 읽음, 위 필드를 더함). 패널(WT4)은 IG3의 선행이 아니다. IG1·IG2는 WT와 겹쳐 진행할 수 있다. 단계 코드 WT는 Strata 40장 WS1(편집 World subsystem)과 겹치지 않게 개정 3에서 WS를 바꾼 것이다.

### 14.2 선행 IG-RT: Graphics 가속 구조 API

- 8.3.1절 테이블의 최소 API(BLAS·TLAS 빌드, scratch 크기 질의, compute 셰이더 TLAS 바인딩, DXC `RayQuery` 셰이더 형식)를 Graphics에 넣는다. D3D12·Vulkan만이다.
- 렌더러의 `RayScene`(계획 14.4절)이 나중에 이 API 위에 선다. 그래서 API 설계는 RenderBase 문서 개정으로 먼저 싣고(14.3절 테이블), 렌더 세션에 알린 뒤 구현한다. Ignis가 구현한다(렌더 세션 작업을 쓰지 않음).
- 시험: Graphics 시험에 삼각형 하나 TLAS + compute ray query hit 단언(D3D12, Vulkan, lavapipe).
- IG9(GPU 백엔드)의 선행이다. CPU 단계는 IG-RT를 기다리지 않는다.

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
| 메시·애니메이션 에셋 | 라이트맵 UV 설정 "보존" → "구현(IG2)"(스킨은 보존 유지), 경고 `LightmapUvPackFailed`·`LightmapSettingAdjusted`, 라이트맵 설정 제약(임포트·쿠킹·추출 — 14.7.3절), 빌드 입력 scheduler(14.7.2절), LOD별 원본 여부(4.1절 LOD 규칙) | — | IG2 |
| 머티리얼 19장 | `MPQ-LightBake` 소비자 = Ignis, `LightBakePassSwitch`의 pass = `lightBake` 대상, 근사 연산 상수(6.5절) | — | IG4 |
| [WorldSettings](../WorldSettings/README.ko.md)(개정 1) | 14.1절 | — | WT |
| 진행 보고 10장(프로세스 경계) | `ParentControlListener` 확장 명령 처리기 등록(지금은 `cancel`만, 모르는 줄은 Warning 뒤 버림), `ChildProgressReader` 확장 사건 처리기 등록 — Ignis 명령 `ignis.priority`·`ignis.viewportRealtime`·`ignis.restart`, 사건 `ignis.previewTile`(3.6·12.7절) | RQ-IG6 | IG-V |
| 에셋 시스템 쿠커(TargetProfile) | `highQualityLightmaps`·`lowQualityLightmaps`(UE 대상 플랫폼 기능 `HighQualityLightmaps`·`LowQualityLightmaps` — 14.6.9절, LQ 칸은 Rocks 확장) | — | IG1c1 |
| 에셋 시스템 10.2절(쿠킹 폐포) | 쿠킹 처리기의 의존 판정 `ClassifyCookDependency`(Skip·Follow) — 대상 색인 태그로 프로파일별 의존 제외, Soft 조명 자료 함께 쿠킹(14.6.9절, 에셋 시스템 개정 32) | — | IG1c1 |
| 렌더 설정(CVar) | 라이트맵 밀도 기준 `idealLightmapDensity` 0.2·`maxLightmapDensity` 0.8(5.5절) | RQ-IG4에 포함 | IG7 |

- 렌더 세션에는 RQ-IG1을 바로 알린다(막힘 해제는 급한 공지에 해당). 나머지 RQ는 RS7e를 시작할 때 이 테이블로 넘긴다.

### 14.4 외부 라이브러리

| 라이브러리 | 쓰는 곳 | 판 | 비고 |
| --- | --- | --- | --- |
| Embree 4 | `IgnisCpu` | 4.x 최신 고정 | 내부 tasking(TBB 없이) 빌드. x64(SSE4.2·AVX2·AVX-512)·Arm64(NEON) |
| Open Image Denoise 2 | `IgnisWorker`(10.3절) | 2.x 최신 고정 | CPU 장치만 빌드(GPU 장치 모듈 빼기). 필터 `maxMemoryMB` 고정(10.3절) |
| oneTBB | OIDN 의존(OIDN CPU 장치가 요구) | OIDN이 지정한 판 | `IgnisWorker`에만 링크. Ignis 코드는 TBB를 직접 쓰지 않는다. denoise는 추적이 끝난 뒤 따로 도는 단계라 엔진 Task 풀과 동시에 바쁘지 않다. TBB 동시성 상한은 worker 스레드 수와 같게 둔다(IGD17) |

- 셋 다 ThirdParty 규칙(라이선스 Apache 2.0, 소스 빌드, 판 고정, 보안 갱신 기록)을 따른다. 굽기 도구 쪽(Developer·Programs)에만 링크하고 게임 실행 파일에는 들어가지 않는다.

### 14.5 단계

| 단계 | 내용 | 선행 | 완료 조건 |
| --- | --- | --- | --- |
| IG0 | 이 스펙(리뷰 반영) | — | 리뷰 반영, 14.3절 IG0 행 개정 |
| IG1 | `StaticLighting` 모듈: 데이터 타입, `LevelLightingData` 에셋, 인코딩(IgnisCore)·디코딩(CPU 짝) 왕복, 등록부(11.2절), 레벨 패키지 필드. 세부 IG1a–IG1c는 14.6절 | IG0 | 13.2절 인코딩·직렬화 시험, 합성 데이터 에셋 저장·적재 |
| IG2 | `LightmapUvLayout`(5장), 검사기, 라이트맵 제약, LOD 규칙 | IG0 | 13.2절 배치 시험 |
| IG3 | `BakeScene` 추출·형식·revision·진단(4장), 볼륨·portal 컴포넌트, primitive·광원 설정 필드 | WT1·WT2, IG1, IG2 | 13.2절 직렬화, 지문 시험(13.8절 첫 항), Cornell box 장면 함수(13.3.1절) |
| IG4 | `BakeMaterialProfile` 평가기(6장), 표면 데이터 캐시 | IG3 | 13.2절 머티리얼 시험 전 연산 |
| IG5 | IgnisCore 추정식(7장) + CPU 백엔드(Embree) + `IgnisWorker` 프로세스·진행·취소, 라이트맵 직접·간접 | IG4, Embree | 13.3절 해석 장면, 13.5절 항 분리(라이트맵 몫) |
| IG6 | Stationary 정적 그림자 SDF·채널 배정, 하늘 가림, 하늘 CapturedScene(4.3절) | IG5 | 13.3절 그림자 장면, 13.5절 |
| IG7 | 후처리(10장), atlas 배치, 원자 게시, `bake-lighting` commandlet, Strata Build 메뉴·stale·시각화(12장) | IG6, OIDN | 13.8·13.10절 |
| IG8 | 볼륨 라이트맵(9.5절) + 레벨 나누기 | IG5 | 13.7절 |
| IG9 | GPU 백엔드(8.3절) | IG-RT, IG7 | 13.4절 |
| IG10 | Terrain·인스턴스 메시·Polyte 대상 | IG7 | 대상별 13.3·13.6절 시험 |
| IG11 | 굽기 AO: UE `FLightmassWorldInfoSettings`의 AO 필드(`bUseAmbientOcclusion`·`bGenerateAmbientOcclusionMaterialMask`·`DirectIlluminationOcclusionFraction`·`IndirectIlluminationOcclusionFraction`·`OcclusionExponent`·`FullyOccludedSamplesFraction`·`MaxOcclusionDistance`)와 AO material mask 텍스처 | IG7 | 9.4절 AO, UE 대조 |
| IG12 | RS7e와 함께 런타임 대조(13.6절), 두 경로·네 backend 영상 | IG7·IG8, RS7e | 13.6절 전부 |
| IG-V | 진행 중 미리보기(12.7절): tile 스냅샷·미리보기 층·보이는 것 먼저·굽기 중 편집 재시작·진행 막대·`DuringInteractivePreview` | IG7, RQ-IG6 | 13.11절, Strata 스냅샷 확인 |
| IG-P | 성능 측정(`IgnisBench`), light grid·광선 묶음 등 측정 기반 개선 | IG9 | 8.5절 측정 항목 |
| IG-U | UE 대조(13.9절), RocksExport 내보내기 | IG7 | 13.9절 |
| IG-D | 분산 굽기 | IG7 | 1.3절 |
| IG-S | 조명 시나리오 선택(한 번에 한 벌 — 혼합 없음, IGD23)·adaptive probe volume(LT04) | IG8 | 계획 M5·M6 |

- IG-V는 계획 14.10절 필수(progressive preview)라 후속이 아니다. IG7 바로 뒤에 한다.
- 렌더 RS7e는 IG1이 끝나면 합성 데이터로 시작할 수 있다. 실제 결과로 하는 대조는 IG12다.
- Strata 화면 확인은 스냅샷·창 캡처로 직접 한다(IG7·IG12 끝).
- 굽기 시험은 Cornell box 레벨(13.3.1절, IGD28)을 기본 장면으로 쓴다. 장면 함수는 IG3, TestContent 레벨은 IG7에서 만든다.

### 14.6 IG1 세부

IG1은 런타임 자료(`StaticLighting`), 인코딩(`IgnisCore`), 그 자료가 World에 들어가는 길(`StaticLightingWorld`)을 만든다. 굽기 계산은 없다. 시험은 합성 자료로 한다. 세 단계로 나눈다.

| 단계 | 내용 | 완료 조건 |
| --- | --- | --- |
| IG1a | `StaticLighting` 모듈: 굽기 키 해시, 자료 타입, `LevelLightingData` 에셋, CPU 디코딩, 라이트맵 텍스처 설정 규칙. `IgnisCore` 모듈: 인코딩(9.1·9.3·9.4절, 볼륨 texel 9.5절). Core `Float3Packed`(R11G11B10F 저장 값, UE `FFloat3Packed`) | 13.2절 인코딩 왕복, 합성 에셋(텍스처 패키지 포함) 에디터 패키지 저장·적재, 손상 거부 |
| IG1b | World 레벨 조명 자료 통로와 레벨 listener, `LevelAsset.lightingData`와 편입·저장 경로, `StaticLightingWorld` 모듈(등록부 `LevelLightingRegistry`, 컴포넌트 굽기 키, 유효성 hook). 커밋 둘: IG1b1(World·LevelAssets·LevelAssetsEditor 경로 — 14.6.6·14.6.7절), IG1b2(`StaticLightingWorld` — 14.6.8절) | 등록부 시험(편입·해제·인스턴스·중복·늦은 도착·알림·hook), 레벨 패키지 왕복 |
| IG1c | 쿠킹. 커밋 둘: IG1c1(에셋 시스템 10.2절 개정 — 처리기의 의존 판정 `ClassifyCookDependency`·대상 계산의 처리기 표·프로파일, TargetProfile `highQualityLightmaps`·`lowQualityLightmaps`), IG1c2a(`StaticLightingCook` 모듈 — 태그 hook·`LevelLightingData` 쿠킹 처리기, 레벨 처리기의 조명 자료 `Follow`, 처리기 단위 시험), IG1c2b(두 프로파일 쿠킹 흐름·쿠킹 패키지 적재와 등록부 찾기·레벨 로더 성공·기다리는 중 취소 시험) — 14.6.9절 | 걸러내기 시험, 두 프로파일 쿠킹 결과, 쿠킹 패키지 적재·등록부 찾기 |

#### 14.6.1 모듈 경계

3.2절 "`IgnisCore`는 World를 모른다"를 지키도록 런타임을 둘로 나눈다.

| 모듈 | 위치 | 하는 일 | 의존 |
| --- | --- | --- | --- |
| `StaticLighting` | `Engine/Source/Runtime/StaticLighting` | 굽기 키 해시, 자료 타입, `LevelLightingData`, CPU 디코딩, 텍스처 설정 규칙 | 공개: Core, ObjectRuntime, AssetRuntime, Texture, GraphicsTypes(볼륨 층 `PixelFormat`), CoreTypeBindings. 비공개: ContentHashing |
| `StaticLightingWorld` | `Engine/Source/Runtime/StaticLightingWorld` | 등록부(World subsystem), 컴포넌트 → 굽기 키, 유효성 hook | StaticLighting, World, EngineAssets(AssetManager 묶기), ModuleLoader(subsystem catalog) |

`IgnisCore`·`IgnisWorker`는 `StaticLighting`만 링크한다(World 없음). `LevelAssets`는 `StaticLighting`만 의존한다(필드 형). Strata는 `StaticLighting`을 엔진 런타임 리플렉션 모듈로 싣는다(`StrataRuntimeModules` — text-sync 호스트는 모든 리플렉션 모듈을 올려야 한다, Strata 40.14절 7).

#### 14.6.2 굽기 키(IG1a·IG1b)

- `LightBakeKey`(ROCKS_STRUCT, `uint64 high`·`low`, 순서 비교): 9.6절 굽기 키다. `MakeLightBakeKey(const Guid& entity, StringView componentPath)`(`StaticLighting`) = 엔진 콘텐츠 해시(BLAKE3)의 앞 16 byte. 입력 byte는 domain 문자열 `"Rocks.LightBakeKey.1"`(UTF-8), entity Guid 16 byte(high·low 각각 little-endian), 경로 byte 수(u32 LE), 경로 UTF-8 순서다.
- `componentPath`는 레벨 패키지 Component 자료 테이블(07장 `LevelComponentData::subPath` — '.'로 이은 이름, 빈 값이면 Actor 자신)과 같은 규칙이다.
- **컴포넌트에서 키 만들기**는 런타임 proxy 찾기(11.2절)와 추출(IG3)이 같은 함수를 써야 하므로 IG1b의 `StaticLightingWorld`에 둔다: `MakeLightBakeKey(World&, Allocator& scratch, ObjectHandle component)`는 `World::MakeEntityRef`로 (World 안 Entity Guid, subPath)를 얻어 위 함수를 부른다. Level 인스턴스의 Entity Guid는 이미 인스턴스마다 다르다(9.6절). 오류는 `MakeEntityRef`의 오류다.

#### 14.6.3 자료 타입(IG1a)

UE `FMeshMapBuildData`·`FLightMap2D`·`FShadowMap2D`·`FLightComponentMapBuildData`·`FPrecomputedVolumetricLightmapData`(2.4절)의 직렬화 값을 Rocks 이름으로 옮긴다. 모두 ROCKS_STRUCT이고 수학 형은 Rocks 형(`Vec4`·`IntVec3`·`Box<double>`·`Mat4d`)이다. `Mat4`·`Mat4d`는 리플렉션 미러가 없어서 IG1a가 CoreTypeBindings에 `Mat4Binding`·`Mat4dBinding`(Atomic, `m[16]` — 리플렉션 기반 4.5절 대상 목록)을 더한다(`double[16]` 같은 우회 형을 쓰지 않는다).

| 타입 | 필드 | UE 대응 |
| --- | --- | --- |
| `LightmapAtlas` | `ObjectRef<Texture2D>` 넷: `hqCoefficients`·`lqCoefficients`·`skyOcclusion`·`staticShadow`(없으면 null). AO mask는 IG11이 더한다 | `FLightMapPendingTexture`의 텍스처들(그림자는 같은 배치 — 9.3절) |
| `LightmapInstanceEntry` | `key`·`lod`(uint32), `atlas`(int32, −1 = 라이트맵 없음), `lightmapCoordinateScaleBias`·`shadowmapCoordinateScaleBias`(Vec4 — xy scale, zw bias), `scaleVectors[4]`·`addVectors[4]`(Vec4 — HQ 0·1, LQ 2·3), `shadowChannelMask`(uint8, bit 0–3), `invUniformPenumbraSize`(Vec4), `irrelevantLights`(Array&lt;LightBakeKey&gt;). EditorOnly: `relevantStaticLights`, `inputFingerprint`(uint64) | `FMeshMapBuildData`, `FLightMap2D` 상수, `FShadowMap2D::bChannelValid`·`InvUniformPenumbraSize` |
| `StaticShadowDepthMap` | `worldToLight`(Mat4d), `sizeX`·`sizeY`(uint32, 0 = 없음), `depthSamples`(BulkDataRef — half float, sizeX × sizeY) | `FStaticShadowDepthMapData`(`MapBuildDataRegistry.h`) |
| `LightBakeLightEntry` | `key`, `shadowMapChannel`(int32 — `atlas`와 같은 번호 형, −1 = 없음 — 9.3절 넘침 포함), `hasStaticLighting`(bool — Static 광원의 빛이 결과에 들어 있음), `depthMap`(StaticShadowDepthMap). EditorOnly: `inputFingerprint` | `FLightComponentMapBuildData` |
| `VolumeLightmapLayer` | `pixelFormat`(uint8 — GraphicsTypes `PixelFormat` 번호. `PixelFormat`은 ROCKS_ENUM이 아니라 번호로 저장하고 `Format()`이 형을 돌려준다), `data`(BulkDataRef — 비면 빈 층). 받는 형식은 층마다 UE와 같다(`ImportVolumetricLightmap.cpp:1075–1115`): indirection `RGBA8Uint`, ambient `RG11B10Ufloat`, SH·하늘 `BGRA8Unorm`(BGRA8 volume이 없는 플랫폼용 변환 `RGBA8Unorm`도 받음), 그림자 `R8Unorm` | `FVolumetricLightmapDataLayer` |
| `VolumeLightmapData` | `bounds`(Box&lt;double&gt; — cm), `indirectionDimensions`(IntVec3), `indirection`(층), `brickSize`(int32, 0 = 자료 없음), `brickDataDimensions`(IntVec3), 층 `ambientVector`·`shCoefficients[6]`·`skyBentNormal`·`directionalLightShadowing`, `subLevelBrickPositions`(Array&lt;IntVec3&gt;), `indirectionOriginalValues`(Array&lt;uint32&gt; — RGBA8). EditorOnly: `includedStaticLights` | `FPrecomputedVolumetricLightmapData`(직렬화되는 칸) |
| `VolumeLightmapEntry` | `levelInstance`(Guid — 비면 이 자료를 가진 Level 자신, 아니면 그 Level 인스턴스 몫), `data`(VolumeLightmapData) | `UMapBuildDataRegistry`의 Level Guid → 볼륨 자료 맵 |

- `skyBentNormal`은 Stationary sky light가 없으면 빈 층이다(UE도 조건부 층).
- 정적 그림자 깊이 맵은 UE 런타임이 Forward directional 광원·반투명·볼륨 조명·volumetric fog에서 이동 객체의 정적 그림자로 쓴다. 형식만 IG1이 두고 채우는 것은 IG6이며 렌더 쪽 사용은 RS7e다.
- 볼륨 라이트맵 CPU 표본(색인 → 벽돌 → 삼선형)과 레벨 합치기 자료 계산은 IG8이다. IG1은 형식과 texel 인코딩·디코딩만 둔다.

#### 14.6.4 `LevelLightingData` 에셋과 텍스처 패키지(IG1a)

- `ROCKS_CLASS() class LevelLightingData final : public Asset`(9.6절). 필드:
  - `formatVersion`(uint32 — `LevelLightingDataFormatVersion` = 1).
  - EditorOnly 헤더: `bakeSceneRevision`(ContentHash), `checksum`(ContentHash — 3.5절), `seed`(uint64), `backendVersion`(String), `levelFingerprint`(uint64 — 12.5절). 백엔드 종류·품질 등급·설정 snapshot 칸은 그 형(`LightBakeWorldSettings`와 그 enum — World 모듈)을 만드는 IG3가 더하고 형식 판을 올린다.
  - `atlases`(StructRefArray&lt;LightmapAtlas&gt; — 원소가 강한 참조를 가져 `Array`에 둘 수 없다(RMC2304). 원소 추가는 `ObjectRegistry::AddElement`, 참조 쓰기는 `SetElementReference`), `instances`((key, lod) 오름차순, 중복 없음), `lights`(key 오름차순, 중복 없음), `volumes`(Array&lt;VolumeLightmapEntry&gt; — `levelInstance` 오름차순, 중복 없음).
- **atlas 텍스처는 별도 `Texture2D` 패키지다**(결정 IGD24). Rocks 에셋 규칙은 "Asset의 Outer는 Package, 패키지당 대표 에셋 하나"라(에셋 시스템 6.1절) UE처럼 `_BuiltData` 패키지 안에 텍스처를 둘 수 없다. Font 페이지(Font 4장 FD18)와 같이 `<레벨>_LightingData_<종류><n>`(종류 `HqCoefficients`·`LqCoefficients`·`SkyOcclusion`·`StaticShadow`, n = atlas 번호) 패키지를 만들고 그 ImportRecord 소유자를 `LevelLightingData`로 둔다(에셋 시스템 6.2절 ImportOwner). `LevelLightingData`가 Hard로 참조한다. 텍스처 파이프라인(압축·LOD 그룹·스트리밍·쿠킹)을 그대로 탄다.
- **텍스처 설정 규칙**(에디터 데이터 빌드만): `ConfigureLightmapTexture(Texture2D&, LightmapTextureKind, bool compress)`가 10.4절 테이블의 뜻을 텍스처 설정으로 둔다: sRGB 끔, LOD 그룹 `Lightmap`(그림자는 `Shadowmap`), mip 생성은 원본 mip 유지(UE `TMGS_LeaveExistingMips`), 압축 설정은 HQ 계수·하늘 가림 `Default`, LQ 계수 `Default` + alpha 없음, 그림자 압축 없음(`compress` 거짓이면 모두 압축 없음). 플랫폼별 형식(데스크톱 BC3·BC1, 모바일 ASTC·ETC2)은 텍스처 파이프라인이 고른다. 게시(IG7)와 시험이 같은 함수를 쓴다.
- **찾기**: `FindInstance(LightBakeKey, uint32 lod)`·`FindLight(LightBakeKey)`·`FindVolume(const Guid& levelInstance)`는 정렬 배열의 이분 탐색이다(없으면 null).
- **검사**: `Validate()`는 형식 판, 정렬·중복, atlas 번호 범위, `shadowMapChannel` −1–3, `shadowChannelMask` 하위 4 bit(atlas −1이면 0), 볼륨 층 형식·byte 수(차원 × texel byte), `brickSize` 0일 때 빈 벽돌 층, 깊이 맵 byte 수(sizeX × sizeY × 2, 한 축만 0이면 위반)를 본다. byte 수 곱셈은 모두 넘침을 검사한다(감겨서 맞아 보이면 위반 — 리뷰 반영). 벽돌이 있으면(`brickSize` > 0) UE가 늘 만드는 층 — indirection·ambient·SH 여섯·directional 가림 — 이 모두 차야 하고 하늘 bent normal만 비어도 된다(UE `ImportVolumetricLightmap.cpp:1127–1137`). 벽돌 atlas 차원은 축마다 (brickSize + 1)의 양의 배수이고 256 벽돌 이하다(UE `MaxBricksInLayoutOneDim` — :1014). atlas 텍스처 참조의 null 여부는 보지 않는다(쿠킹이 프로파일별로 뺀다 — 14.6.9절). 어기면 `CorruptData`다(13.8절). 에셋 단위 자동 검증 hook은 없으므로(구조체 `Validate` hook만 있고 그 오류는 `InvalidArgument`) 등록부(IG1b)가 올리기 전에, 쿠킹 처리기(IG1c)가 쓰기 전에 부른다. 등록부는 어긴 자료를 올리지 않고 그 Level은 미구움 규칙으로 그린다.

#### 14.6.5 CPU 디코딩과 인코딩(IG1a)

- **디코딩**(`StaticLighting`, `LightmapDecode.h`): UE 셰이더 식을 그대로 옮긴 CPU 함수다. 렌더러 RS7e 시험의 기준이고 13.6절 셰이더 대조도 이것과 비교한다.
  - `DecodeLightmapHq`·`DecodeLightmapLq`: 계수 두 texel(BGRA8)·그 몫의 scale·add·법선·방향성 유무·뒷면 평가 여부 → 조도 RGB와 뒷면(subsurface) 조도 RGB(`SH/LightmapCommon.ush:78–190` — HQ 잔차·−0.01858136, LQ `exp2(LogL × 16 − 8) − 2^-8`, 비방향 상수 0.6, `bEvaluateBackface`·`OutSubsurfaceLighting` 포함).
  - `NormalizeLightmapScaleAdd`: 적재 규칙(UE `EN/Private/LightMap.cpp:3214–3221` — LQ `scaleVectors[2].xyz` ≥ 0, `addVectors[2].xyz` ≥ 0.01). 등록부가 복사할 때 부른다.
  - LQ의 LogL은 인코딩과 같은 휘도 계수 0.3·0.59·0.11로 구한다(결정 IGD26 — UE 5.8 셰이더 `Luminance()`는 작업 색 공간 계수라 Lightmass 인코딩과 어긋난다). RS7e 셰이더도 이 계수를 직접 쓴다.
  - `DecodeStaticShadow`(채널 넷의 표본 거리 Vec4(텍스처 표본을 [0, 1]로 바꾼 값)·`invUniformPenumbraSize`·채널 mask → 채널별 가림, `:230–291`), `DecodeSkyOcclusion`(BGRA8 → bent normal·가림, `:198–212`), `DecodeVolumeLightmapTexel`(층 texel들 → SH L2 RGB·하늘 bent normal·directional 가림, `SH/VolumetricLightmapShared.ush`). SH 계수 정규화 배율 `VolumeLightmapShNormalizationScale`·역정규화 `VolumeLightmapShDenormalizationScale`(계수 1–8, 서로 역수)은 인코딩과 같이 쓴다.
- **인코딩**(`IgnisCore`, namespace `rocks::ignis`): UE Lightmass 식 그대로다.
  - `ConvertLightmapTexel`(HQ·LQ 입사 SH L1·법선 조도·SH 보정 → 계수 넷 — 9.1절, `LM/Lighting/LightingSystem.cpp:33–78`).
  - `QuantizeLightmap`(할당 하나의 texel들 → texel마다 덮음·계수 4 × BGRA8·하늘 가림 BGRA8과 할당의 `scaleVectors[4]`·`addVectors[4]` — `LM/Lighting/LightmapData.cpp:98–337`).
  - `QuantizeStaticShadow`(정규화 거리 → byte, `:390–412`), `EncodeSkyOcclusion`(9.4절), `EncodeVolumeLightmapTexel`(SH L2 RGB·bent normal·가림 → 층 texel들, `LM/Lighting/AdaptiveVolumetricLightmap.cpp:877–946` — ambient는 `Float3Packed`).
  - atlas 배치·여백·mip·dilation(9.2·10.4절)은 IG7, 볼륨 벽돌 배치는 IG8이다.
- **시험**(13.2절 인코딩): seed를 고정한 의사 난수 입력과 경계 입력(0, 매우 밝음, 음의 SH 방향, 덮음 0)에서 인코딩 → 디코딩 오차가 양자화 상한 안이다. 상한은 식에서 계산한 값(byte 한 칸의 값 폭)으로 두고, 디코딩 결과는 UE 식을 시험 안에 직접 쓴 기준 함수와 같다. `Float3Packed`는 정규·비정규·0·음수·무한·NaN·최댓값 넘침을 UE 규칙대로 단언한다.

#### 14.6.6 World 레벨 조명 자료 통로(IG1b)

World 객체는 자기 ObjectRegistry에 있고 에셋 객체는 다른 Registry(AssetManager·편집 패키지 집합)에 있어 World는 에셋 객체를 쥐지 않는다(에셋 시스템 6.1절). 그래서 통로는 AssetId다. World는 `StaticLighting`을 모르고 형식 없는 id만 기록한다(내비게이션 자료 `navigationData`와 같은 자리). UE `ULevel::MapBuildData`에 해당한다.

- `LevelAdoptOptions::lightingData`(AssetId — 비면 없음). Level 레코드에 둔다.
- `World::GetLevelLightingData(ObjectHandle level) → Result<AssetId>`: 오류는 같은 무리 조회(`GetLevelAsset`)와 같다(사라진 Level StaleHandle).
- **레벨 listener**: `World::AddLevelListener(LevelListener, void* owner)`·`RemoveLevelListener`(`LevelChange`는 `WorldTypes.h`, `LevelListener`는 `World.h` — `WorldSettingsListener` 옆). CreateLevel·persistent Level·EndPlay·Shutdown 정리는 알리지 않는다(내비게이션 hook과 같다 — 전체 정리는 등록부 Deinitialize가 놓는다). `Removing`은 `Adopted`를 받은 Level만 받는다(CreateLevel로 만든 Level의 파괴·편집 World의 설정 Actor 실패 되돌리기는 알리지 않는다 — Level 레코드 `announced`). 알림은 `HookScope` 안이다. `LevelListener = void (*)(void* owner, World&, ObjectHandle level, LevelChange change) noexcept`, `LevelChange` = `Adopted`·`Removing`. `Adopted`는 편입이 확정된 뒤·Actor 시작 앞(내비게이션 `OnLevelAdopting`과 같은 자리 — 컴포넌트 등록 전), `Removing`은 Level 파괴 요청의 첫 번째 때·Actor 파괴를 넣기 전(`OnLevelRemoving`과 같은 자리)이다. 주 Level은 두 알림 안에서 `MainLevel()`이다(주 편입은 `Adopted` 앞에서 주 Level을 정하고, 파괴는 `Removing` 뒤에 지운다 — 등록부 `isBase`가 알림 안에서도 맞다. WorldSettings `FinishSpawning`·유효 바뀜 알림 순서는 그대로). 규칙은 `AddWorldSettingsListener`와 같다: null listener InvalidArgument, 같은 (listener, owner) 쌍 AlreadyExists, 없는 쌍 제거 NotFound, 알림 중 추가·제거 Busy, 알림 안에서 World 구조를 바꾸지 않는다(`AdoptLevel`·`Shutdown`은 `HookScope`로, `DestroyLevel`은 알림 중 표시로 Busy — 편입 알림 뒤 편입이 그 Level의 Actor를 계속 다룬다).
- 다시 게시(IG7)로 자료가 바뀌는 길(`World::SetLevelLightingData`와 `LevelChange::LightingDataChanged`)은 IG7이 더한다.

#### 14.6.7 `LevelAsset.lightingData`와 편입·저장 경로(IG1b)

- `LevelAsset`에 `ROCKS_PROPERTY(ReadOnly) SoftObjectRef<LevelLightingData> lightingData`를 더한다(결정 IGD25). Soft라서 자료가 없거나 손상돼도 레벨 적재는 실패하지 않는다. 쿠킹은 레벨 처리기가 이 간선을 `Follow`로 판정해 `cookSoftReferences`와 무관하게 레벨과 함께 한다(14.6.9절 IG1c2 — 처음 문장 "`CookSoftReferences` 기본으로 폐포에 든다"는 틀렸다, 기본은 거짓이다). UE도 `MapBuildData`가 없으면 레벨은 null 자료로 적재된다. Hard로 두면 에셋 시스템 6.2절 규칙대로 자료 실패가 레벨 실패(`MissingDependency`)가 되어 13.8절 "미구움으로 그린다"와 맞지 않는다.
- **게임 편입**(`LevelLoader`): 단독 편입이면 `LevelAsset`이 상주한 뒤(필드를 읽어야 id를 안다 — 본문 읽기를 걸 때) `lightingData`를 `LevelLightingData` 형으로 요청해 검증 뒤·편입 전에 기다리고(동기 `PrepareLevelNow`는 `LoadBlocking`), 성공하면 그 lease를 keepAlive에 넣고 `options.lightingData`에 id를 둔다. 실패하면 Warning("Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level is drawn unbuilt") 뒤 id를 비운다. Level 인스턴스 편입은 요청하지 않고 비운다(그 결과는 주 Level 자료에 있다).
- **편집 열기**(`LevelEditing`): 열린 `LevelAsset`의 `lightingData` id를 `options.lightingData`에 둔다(로드는 등록부가 한다 — 14.6.8절).
- **Tryout 편입**: 레벨 사본에는 LevelAsset이 없으므로 편집 World의 `GetLevelLightingData`를 복사한다.
- **저장**: 편집 저장(`WriteLevelSaveFields`)은 `lightingData`를 쓰지 않아 이전 값이 그대로 나간다(값을 바꾸는 것은 굽기 게시 — IG7). 사본 저장(`LevelCopyFields` — 자동 저장 사본)도 같은 쓰기 함수라 `lightingData`를 바꾸지 않으므로 되돌릴 것이 없다(구현 때 정정 — 처음엔 쓰기·되돌리기에 넣는다고 적었다). 레벨 복제(`DuplicateLevel`)는 원본에 값이 있으면 `LevelDuplicateFields`가 빈 값과 맞바꿔 사본 칸을 비운다(다른 레벨의 자료를 공유하지 않는다 — Entity Guid도 다시 매겨져 맞지 않는다).
- 레벨 패키지 문서 개정: 6.6절 편입 계약에 `lightingData`, 2장 필드 테이블에 `lightingData`, `_LightingData` 패키지·텍스처 패키지 이름 규칙, Level 인스턴스 결과 자리(9.6절), 저장·복제 규칙.

#### 14.6.8 등록부 `LevelLightingRegistry`(IG1b)

- `StaticLightingWorld`의 World subsystem이다. 모듈 수명 객체가 World subsystem catalog에 올린다(EngineRuntime 40장 ERD135 — 편집 World도 받는다). Initialize에서 엔진 AssetManager에 묶는다(`ComponentAssetLoader`와 같은 규칙 — 없으면 `BindManager`, 다른 manager로 다시 부르면 AlreadyExists). 묶이기 전에 편입된 Level은 기다림 목록에 두고 `BindManager`가 그때 요청한다. 모듈은 Commandlet·EngineTests·RocksStrata(`DynamicModules` — 편집 World가 받는다)에 싣는다. 게임 실행 파일(Sandbox)은 렌더 RS7e가 소비할 때 싣는다.
- **올리기**: Initialize에서 레벨 listener를 걸고 이미 편입된 Level을 훑는다(파괴 대기 Level은 `Removing`이 이미 지났으므로 건너뛴다 — `World::IsLevelPendingDestroy`). `Adopted`(또는 훑기)에서 그 Level이 Level 인스턴스가 아니고 `GetLevelLightingData`가 비지 않았으면:
  1. 상주면(게임 편입은 로더가 미리 읽었다) `AcquireResidentLease`로 바로 얻는다. `NotReady`면 `LevelLightingData` 형으로 요청하고 준비 callback(Game lane — 다음 Pump)에서 받는다. callback은 `ComponentAssetLoader`처럼 공유 통지 창(`SharedPtr` inbox — Deinitialize·소멸이 owner를 비운다)을 거치고, 요청 serial로 내린 뒤·다시 편입한 뒤의 늦은 callback을 버린다. 내린 뒤 받은 `Cancelled`에는 Warning이 없다.
  2. 대표 에셋이 `LevelLightingData`가 아니거나(상주 경로는 `AcquireResidentLease`가 형을 보지 않으므로 등록부가 `Resolve<LevelLightingData>`로 판정 — TypeMismatch) 로드가 실패하면 Warning("Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level is drawn unbuilt" — 로더와 같은 문구, `{Level}`은 레벨 패키지 AssetId) 뒤 올리지 않는다. `Validate`가 실패하면 같은 문구에 `CorruptData`다.
  3. 테이블(instances·lights·volumes)을 등록부 소유 사본으로 깊게 복사하고(인스턴스는 `NormalizeLightmapScaleAdd` 적용), atlas마다 네 텍스처의 AssetId(`OutermostPackageId` — null 참조는 빈 id)를 읽어 둔다. 사본은 자료마다 주소가 고정된 저장소에 두고 올린 뒤 바꾸지 않는다. lease를 쥔다(텍스처 패키지는 Hard라 함께 상주).
  4. bulk(깊이 맵·볼륨 층)는 사본에 `BulkDataRef`만 있다. 읽는 쪽은 찾기 결과의 lease로 읽는다: 패키지 안 bulk(에디터 패키지·sidecar 없는 쿠킹)는 `AssetManager::With(lease, …)` 안에서 `Package::BulkBytes`로, sidecar bulk는 `AssetManager::OpenStreamedBulk`로 연다(`OpenStreamedBulk`는 패키지 안 bulk에 Unsupported다). 어느 쪽인지는 쿠킹 설정이 정한다(IG1c).
- **내리기**: `Removing`이면 그 Level의 사본·lease·대기 요청을 놓는다(놓기 전에 `Unregistering` 알림). Deinitialize에서 listener를 풀고 알림 없이 모두 놓는다(World 끝 — 레벨 listener 규칙과 같다).
- **Level 인스턴스 자리**: Rocks persistent Level은 World가 만드는 패키지 없는 Level이라 자료를 가질 수 없다. 맵은 주 Level(`LevelAdoptOptions::main` — WorldSettings 2.4절)이다. Level 인스턴스로 편입한 Level의 결과는 **주 Level** 자료에 있다(9.6절 — UE `ULevelInstanceSubsystem::GetOwningLevel`). 키가 Entity Guid에서 만들어지므로 라이트맵·광원 항목은 따로 옮길 것이 없다. 볼륨은 `VolumeLightmapEntry::levelInstance`로 인스턴스마다 나뉘고, 등록부는 인스턴스 Level의 볼륨을 올린 자료들에서 그 Level의 인스턴스 Guid로 찾는다(올린 순서로 첫 것). UE는 인스턴스 Level 벽돌을 소유 Level 볼륨 하나에 합쳐 두고 소유자가 아닌 Level은 볼륨을 장면에 넣지 않는다(`EN/Private/Level.cpp:3486–3490, 3739–3743`). Rocks는 인스턴스를 내리면 그 벽돌도 빠지도록 나눠 둔다(결정 IGD27).
- **찾기**: 결과는 값 구조체이고 사본·atlas id·lease를 가리키는 포인터를 담는다(`AssetLease`는 이동 전용이라 `const AssetLease*`). 결과는 **그 결과를 가진 자료의 `Unregistering` 알림까지** 유효하다(다른 Level을 올리거나 내려도 바뀌지 않는다). 그 뒤에도 에셋을 쥐어야 하면(GPU 완료까지 등) `DuplicateLease`로 자기 lease를 만든다 — 등록부가 놓은 lease는 다음 Pump에 반영되므로 텍스처를 계속 쓰는 쪽은 자기 lease가 필요하다. 올린 순서대로 찾는다.
  - `FindInstance(LightBakeKey, uint32 lod)` → `LightmapInstanceFound`(자료를 가진 Level, 항목, atlas 텍스처 id 넷 — `atlas`가 `NoLightmapAtlas`면 null, lease). LOD를 공유하는 메시의 LOD 0 대체는 부르는 쪽 몫(11.2절).
  - `FindLight(LightBakeKey)` → `LightBakeLightFound`(Level, 항목, lease).
  - `FindVolume(ObjectHandle level)` → `VolumeLightmapFound`(대상 Level, 자료를 가진 Level, 항목, lease, `isBase` — 대상이 주 Level이면 참, RS7e 합치기의 기준 볼륨·UE `AddToSceneData`의 persistent 인자): 단독 Level은 자기 자료의 빈 Guid 항목, 인스턴스 Level은 위 규칙. `ForEachVolume(visitor)`는 World에 있는 Level마다 찾은 볼륨을 넘긴다(RS7e 합치기 — 9.5.2절).
  - 테이블 검색은 `StaticLighting`의 공용 함수(`FindLightmapInstance`·`FindBakedLight`·`FindVolumeLightmap` — 정렬 Span 이분 탐색)로 하고 `LevelLightingData`의 같은 이름 멤버도 그 함수를 부른다.
- **중복 키**: 올릴 때 이미 올린 자료와 인스턴스 (키, LOD)나 광원 키가 겹치면 Warning("Light bake key {Key} of {Level} is already provided by {Other}; the first registration wins")을 Level마다 한 번 남기고 먼저 올린 것이 이긴다. 정상 자료에서는 Entity Guid가 World 안에서 유일해 겹치지 않는다(오래된 자료가 남은 경우다). 먼저 올린 쪽이 빠지면 뒤에 올린 항목이 드러나지만 따로 알리지 않는다(오래된 자료에서만 생긴다 — 빠지는 쪽의 `Unregistering`이 그 Level proxy를 다시 만든다).
- **바뀜 알림**: `AddChangeListener(fn, owner)`·`RemoveChangeListener`(규칙은 레벨 listener와 같다 — null InvalidArgument, 같은 쌍 AlreadyExists, 없는 쌍 NotFound, 알림 중 추가·제거 Busy). `LevelLightingChangeListener = void (*)(void* owner, World&, ObjectHandle level, LevelLightingChange change) noexcept`. 알림은 **대상 Level**(찾기 결과가 달라지는 World Level)마다다. 인스턴스 Level의 라이트맵·광원 항목도 주 자료에 있고 키로는 어느 Level 몫인지 알 수 없으므로, 자료를 올리고 내릴 때는 지금 편입된 인스턴스 Level 전부에 알린다.
  - `Registered`: 그 Level의 조명이 찾아지게 됐다 — 자기 자료를 올림(편입 때 바로든 늦게든 — 렌더러 listener가 등록부보다 먼저 `Adopted`를 받아도 놓치지 않도록 늘 보낸다)과 그때 편입된 인스턴스 Level 전부, 자료가 하나라도 올라 있을 때 편입된 인스턴스 Level.
  - `Unregistering`: 그 Level의 조명이 곧 사라진다(사본은 아직 유효) — 자기 Level `Removing`과 그때 편입된 인스턴스 Level 전부, 인스턴스 Level `Removing`.
  - 자료를 내린 뒤에도 다른 자료가 올라 있으면 인스턴스 Level 전부에 `Registered`를 다시 보낸다(그 인스턴스 볼륨을 남은 자료가 줄 수 있다 — 렌더러는 `Unregistering`에서 뺀 볼륨을 다시 찾는다). 단독 Level의 겹친 키는 따로 알리지 않는다(아래 중복 키).
  - 렌더러는 `Registered`에서 그 Level proxy를 다시 만들고 볼륨을 합치며, `Unregistering`에서 볼륨을 빼고 쥔 결과를 놓는다(11.2절 — 구독은 RS7e). 알림 안에서는 찾기만 한다(listener 더하기·지우기와 `BindManager`는 Busy, World 구조를 바꾸지 않는다).
  - 찾기 순서는 올린 순서다. 올린 자료는 배열 끝으로 옮기며 뒤 자료를 한 칸씩 당겨 할당이 없다(할당 실패로 순서가 바뀌지 않는다).
- **유효성 hook**(11.3.1절, 에디터 데이터 빌드만): `LightingValidityProvider` interface를 프로세스에 하나 둔다(`SetLightingValidityProvider` — 이전 값을 돌려준다, Ignis가 에디터 시작 때 건다, IG3). 지문은 현재 컴포넌트 상태로 계산하므로 hook은 컴포넌트를 받는다.
  - `IsInstanceValid(World&, ObjectHandle component, const LightmapInstanceEntry&)`, `IsLightValid(World&, ObjectHandle lightComponent, const LightBakeKey&, const LightBakeLightEntry&)`(관련 광원처럼 키만 알 때 `lightComponent`는 null — Ignis가 키 → 광원 컴포넌트 테이블을 둔다, IG3), `IsVolumeValid(World&, ObjectHandle level, const VolumeLightmapEntry&)`.
  - `FindValidInstance(ObjectHandle component, uint32 lod)`는 컴포넌트 굽기 키로 찾고, hook이 있으면 그 항목과 `relevantStaticLights` 각각을 묻는다(11.3절 첫 행 — 광원 테이블에 없는 관련 광원은 유효하지 않다). 하나라도 거짓이면 빈 결과다. `FindValidLight(ObjectHandle lightComponent)`는 그 광원을, `FindValidVolume(ObjectHandle level)`은 볼륨과 `includedStaticLights` 각각을 묻는다. hook이 없으면(쿠킹한 게임 포함) 찾기와 같다.
- **컴포넌트 굽기 키**: `MakeLightBakeKey(World&, Allocator& scratch, ObjectHandle component)`(14.6.2절)를 이 모듈의 자유 함수로 둔다.
- **World 추가**: `World::IsLevelPendingDestroy(ObjectHandle level) → Result<bool>`(사라진 Level StaleHandle — 훑기가 쓴다).
- **시험**: 편입(상주·비상주)·해제·인스턴스 Level 볼륨(`isBase` 포함)·중복 키 Warning·늦은 도착·늦은 묶기·다른 manager로 다시 묶기·손상·형 불일치(상주·요청 경로)·알림 순서와 Busy(편입 알림 안 `AddChangeListener`)·hook(인스턴스·관련 광원·볼륨)·Deinitialize 뒤 늦은 callback·내린 뒤 `Cancelled`에 Warning 없음·인스턴스 Level이 남은 채 주 Level 내리기·인스턴스 Level을 먼저 편입하고 주 자료가 늦게 도착·볼륨 없는 인스턴스 Level도 알림을 받음·다른 Level을 올린 뒤에도 앞 결과가 유효함·패키지 안 bulk를 결과 lease로 읽기·컴포넌트 굽기 키가 `MakeEntityRef` 값과 같음·알림 안 `isBase`(상주 경로 편입·내리기)와 `BindManager` Busy·자료 둘 중 하나를 내린 뒤 인스턴스 재알림·Initialize 훑기(파괴 대기 건너뛰기)·기다리던 Level 내리기·사본 칸마다 같음(`SameValue`).

#### 14.6.9 쿠킹(IG1c)

UE는 HQ·LQ 라이트맵 기능이 없는 대상 플랫폼으로 쿠킹할 때 직렬화가 그 텍스처 참조를 null로 써서(`EN/Private/LightMap.cpp:3072–3101`) 텍스처가 쿠킹되지 않는다. Rocks는 atlas 텍스처가 별도 패키지이고(IGD24) 쿠커가 쿠킹 전에 색인으로 대상을 정하므로(에셋 시스템 10.2절 결정 4·5), 처리기가 참조를 null로 쓰는 것만으로는 텍스처가 이미 대상이다. 또 `LevelAsset.lightingData`가 Soft라(IGD25) 기본 쿠킹 설정(`cookSoftReferences` 거짓)에서는 조명 자료가 레벨과 함께 쿠킹되지 않는다(UE `ULevel::MapBuildData`는 늘 함께다). 그래서 대상 계산에 처리기의 의존 판정을 정식으로 넣는다(IG1c1). 커밋 둘로 나눈다.

**IG1c1 — 에셋 시스템 개정과 TargetProfile**

- **TargetProfile**: `highQualityLightmaps`·`lowQualityLightmaps`(둘 다 기본 참)를 더한다.
  - UE 대응: 쿠킹이 빼는 기준은 대상 플랫폼 기능 `ETargetPlatformFeatures::HighQualityLightmaps`·`LowQualityLightmaps`다(`LightMap.cpp:3072–3073·3091`). HQ는 Android가 `SupportsVulkanSM5()`(`AndroidTargetPlatformSettings.cpp:123–125`), IOS가 Metal SM5·SM6 모바일 형식일 때만 참이고(`IOSTargetPlatformSettings.cpp:143–144`), LQ는 기본(Generic) 참이다. 런타임 판정 `AllowHighQualityLightmaps`(`UnrealEngine.cpp:19111–19117`)도 ES3.1급 모바일에서 거짓이다.
  - 엔진 프로파일 중 Android·IOS·IOSSimulator는 `highQualityLightmaps` 거짓이다 — 지금 셰이더 형식이 ES3.1급(`GLES31_ANDROID`·`METAL_IOS`·`METAL_IOS_SIM`)뿐이라서다. 프로젝트가 SM5급 모바일 형식을 더하면 이 칸도 함께 덮어야 한다(형식에서 자동으로 정하지 않는다 — 형식과 라이트맵 품질을 따로 고를 수 있게).
  - `lowQualityLightmaps`는 Rocks 확장이다(UE는 플랫폼 기능이 늘 참이다). UE `r.SupportLowQualityLightmaps`는 쿠킹 기준이 아니라 굽기 때 LQ 생성을 건너뛰고(`LightMap.cpp:1291–1296`) 셰이더 permutation을 정하는 프로젝트 값이다 — 그 대응은 Ignis 굽기 설정 후속(IG3)이다. 둘 다 거짓이면 둘 다 뺀다(거부하지 않는다).
  - 프로파일 출력 설정 SHA-256이 새 칸을 담으므로 값이 바뀌면 모든 cookKey가 바뀐다(처리기 설정 키를 따로 두지 않는다).
  - UE는 VT 라이트맵을 쓰면 비VT 텍스처도 빼고, 서버 쿠킹은 `MapBuildData`를 통째 뺀다(`MapBuildData.cpp:538–547`). VT 라이트맵은 Ignis 범위 밖이고, 서버 프로파일은 생길 때 이 처리기가 자료를 빼는 칸을 정한다.
- **처리기 판정**: `CookProcessor::ClassifyCookDependency(entry, profile, dependency)` → `Default`·`Skip`·`Follow`. 대상 자신의 처리기가 이 프로파일에서 그 간선을 쓰지 않으면(`Skip`) 대상 계산이 따라가지 않고, Soft라도 늘 함께 쿠킹해야 하면(`Follow`) 따라간다. 디렉터리·PrimaryAsset 규칙으로만 닿은 뿌리는 ImportOwner 소유자의 판정으로 빠진다(텍스처가 자료 옆 폴더에 있다). 에디터 소스 준비 폐포도 같은 판정이다. 세부는 에셋 시스템 10.2절 "IG1c1 개정"이다.
- 처음 이름 `FilterCookDependencies(entry, profile, dependencies)`(목록을 걸러 돌려줌)는 간선마다 묻는 세 갈래 판정으로 바꿨다(설계 리뷰 — 15.4절 리뷰 6).

**IG1c2 — `StaticLightingCook`과 레벨 처리기**

커밋 둘로 나눈다(개정 13 — 시험 장면이 둘이라서다):

- **IG1c2a**: 모듈·태그 hook·처리기(판정·Cook)·진단 코드·레벨 태그와 `Follow`·등록 목록·쿠커 버전, 그리고 처리기 단위 시험(에디터 패키지와 `CookContext`를 직접 꾸린다 — 아래 시험의 태그 hook, `Validate` 위반·`MissingDependency`·`StaleIndexTags`, 꺼진 역할 null·되돌림·쿠킹 패키지 의존).
- **IG1c2b**: 쿠킹 흐름 시험(`CookProject` 두 프로파일, 다른 에셋이 건 HQ 텍스처), 쿠킹 패키지를 AssetManager로 적재해 등록부 찾기·bulk 읽기, 레벨 로더 성공·기다리는 중 취소.

- **모듈**: Developer `StaticLightingCook`(3.2절 — MaterialCook·PlumeCook과 같은 자리). 공개 의존 `AssetCooker`·`AssetRuntime`·`TargetProfiles`, 비공개 의존 `StaticLighting`·`ObjectRuntime`·`AssetDatabase`·`Texture`. 태그 hook은 `ProductAssetHooks`가, 처리기는 `ProductCookProcessors`가 등록한다(명령 실행 파일과 에디터 소스 호스트가 같은 목록).
- **태그 hook**(저장 때 — 에셋 시스템 A2c 타입 hook Tags): 각 atlas의 텍스처 참조마다 그 패키지 AssetId 표준 문자열(`OutermostPackageId`)을 값으로 역할 태그를 낸다. `LightBake.HqTexture`는 `hqCoefficients`·`skyOcclusion`(·IG11의 AO mask), `LightBake.LqTexture`는 `lqCoefficients`, `LightBake.ShadowTexture`는 `staticShadow`다. null 참조는 태그가 없다. 같은 쌍은 sink가 합친다.
- **빼는 것**(UE `LightMap.cpp:3072–3101`): `highQualityLightmaps` 거짓이면 HQ 역할 텍스처를, `lowQualityLightmaps` 거짓이면 LQ 역할 텍스처를 뺀다. 그림자 텍스처는 늘 남는다.
- **처리기** `LevelLightingDataCookProcessor`:
  - `ClassifyCookDependency`: Hard 간선의 의존이 꺼진 역할의 태그에 있고 켜진 역할(그림자 포함)의 태그에는 없으면 `Skip`, 아니면 `Default`다(같은 텍스처가 두 역할에 걸리는 자료는 정상 굽기에 없지만, 켜진 역할이 하나라도 있으면 남긴다 — Cook과 같은 규칙).
  - `Cook`: `Validate()`를 먼저 부른다(어기면 진단 `CorruptPackage`, error `CorruptData` — 14.6.4절). 꺼진 역할의 칸을 `ObjectRegistry::SetElementReference`로 null로 바꾸고 기본 쓰기(`WriteCookedPackage`)를 한 뒤, 성공·실패 모두 에디터 값을 되돌린다(레벨·프리팹 처리기와 같은 방식 — 되돌리기가 실패하면 열린 에디터 패키지를 저장하지 않고 닫아야 한다는 Error 로그와 그 오류).
  - 색인 태그와 자료 대조(저장 hook 없이 저장된 패키지 — IG1a·IG1b 때 저장한 자료가 그렇다):
    - 남기는 텍스처를 판정이 `Skip`이라 하면 쓰지 않고 진단 `MissingDependency`(related = 그 텍스처, error NotFound — 에디터 소스의 "색인 낡음"과 같은 꼴)로 실패한다. 그대로 쓰면 게시가 매니페스트 검증으로 실패한다.
    - 반대로 null로 쓰는 외부 텍스처의 그 역할 태그 쌍(역할 키, 텍스처 id)이 색인에 없으면(대상 계산이 빼지 못했을 수 있다) 쓰기는 하고 경고 `StaleIndexTags`(새 진단 코드 — related = 그 텍스처, 텍스처마다 하나)를 `context.warnings`에 낸다. 같은 텍스처가 켜진 역할에도 바르게 태그되어 남는 경우는 경고가 아니다(리뷰 반영). 다시 저장하면 태그가 맞는다(조용히 넘기지 않는다).
  - EditorOnly 칸(헤더의 굽기 재현 값)은 writer가 뺀다.
  - 깊이 맵·볼륨 층 bulk는 쿠킹 패키지 안에 둔다(기본 배치 — UE도 볼륨 층(`PrecomputedVolumetricLightmap.cpp:90–92`)과 그림자 깊이 맵을 `MapBuildData`에 함께 직렬화한다). 등록부는 `AssetManager::With(lease, …)` 안에서 `Package::BulkBytes`로 읽는다(14.6.8절). sidecar로 옮기는 것은 스트리밍이 필요해지면 정한다.
  - 정체성은 처리기 Guid·버전 Guid다. 출력 의미가 바뀌면 버전 Guid를 바꾼다.
  - 텍스처 패키지는 일반 텍스처 처리기가 쿠킹한다(라이트맵 설정은 저장 때 정해졌다 — 14.6.4절 `ConfigureLightmapTexture`).
- **에셋 타입 모듈 목록**: AssetDatabase `AssetTypeModules`(명령 실행 파일·에디터 셸·에디터 소스 호스트가 시작하는 에셋 타입 모듈)에 `StaticLighting`을 더한다. 빠지면 그 호스트가 조명 자료 패키지를 모르는 타입으로 열지 못한다(목록 호스트는 `ProductAssetHooks` → `StaticLightingCook` → `StaticLighting`으로 링크한다).
- **쿠커 버전**: `CookerVersion`을 2 → 3으로 올린다(에셋 시스템 10.2절 "판정이 바뀐 뒤의 부분 쿠킹" — 처리기 판정이 생겨 옛 매니페스트의 대상이 달라진다).
- **레벨 처리기**(LevelAssetsEditor): 레벨 태그 hook이 `lightingData` 대상을 태그 `LightBake.LevelData`(값 = AssetId 표준 문자열, 비면 없음)로 내고, `LevelCookProcessor::ClassifyCookDependency`가 그 Soft 간선을 `Follow`로 답한다(조명 자료를 레벨과 늘 함께 쿠킹 — UE `ULevel::MapBuildData`). 레벨 쿠킹 패키지의 참조는 Soft 그대로다(자료 실패가 레벨 실패가 되지 않는다 — IGD25).
- **진단 코드** `StaleIndexTags`(경고 — 마지막 열거자 뒤에 더한다): 색인 태그가 패키지 자료와 맞지 않아 쿠킹 판정이 보수적으로 됐다(다시 저장하면 사라진다).
- **시험**:
  - 태그 hook: 역할별 태그, null 칸은 태그 없음, 텍스처 둘 이상 atlas, 레벨 `LightBake.LevelData`.
  - 두 프로파일 쿠킹(`CookProject` 흐름 — HQ·LQ 둘 다 켠 프로파일과 모바일 프로파일, alwaysCook은 디렉터리 `/Game/Maps/`): 레벨과 조명 자료가 함께 쿠킹됨(`cookSoftReferences` 거짓), 매니페스트에 든 텍스처 패키지, 쿠킹 패키지의 남은 참조와 의존, 볼륨 byte·깊이 맵 byte가 에디터 값과 같음, 쿠킹 뒤 에디터 객체의 참조가 그대로임. 시험 레벨은 Cornell box 모양(13.3.1절 — 면 일곱의 컴포넌트와 천장 rect 광원, 조명 값은 합성)이고, 조명 자료와 텍스처는 alwaysCook 밖(`/Game/Lighting/`)에 두어 레벨 처리기의 `Follow`와 조명 자료 처리기의 `Skip`만으로 대상이 정해지는지 본다(개정 15). 쿠킹 참조의 null 여부는 쿠킹 출력을 AssetManager에 올려 읽는다(텍스처 패키지가 Hard 의존이라 패키지 하나만 따로 인스턴스화하지 않는다). 시험의 atlas 텍스처는 source 없는 합성 `Texture2D`라 기본 처리기가 쿠킹한다(실제 라이트맵 텍스처는 일반 텍스처 처리기 — 위). 레벨 매니페스트 항목은 조명 자료를 Soft로만 의존하고, 런타임 World에서 만든 굽기 키(`FindValidInstance`·`FindValidLight`)가 등록부의 면 일곱과 광원을 찾는다.
  - 다른 에셋이 같은 HQ 텍스처를 Hard로 걸면 모바일 쿠킹에도 그 텍스처가 대상이다(라이트맵 참조는 그래도 null).
  - `Validate` 위반 자료는 `CorruptPackage`, 태그가 자료보다 많으면(남기는 텍스처를 `Skip`) `MissingDependency`, 태그가 없으면 경고 `StaleIndexTags`와 함께 쿠킹.
  - 쿠킹 패키지를 AssetManager로 적재해 등록부가 같은 인스턴스·광원·볼륨을 찾고, 깊이 맵·볼륨 bulk를 읽는다.
  - 레벨 로더(IG1b1에서 미룬 것 — 15.4절 리뷰 3): 쿠킹 레벨과 쿠킹 조명 자료가 모두 준비되어 `Adopted` 때 `GetLevelLightingData`가 그 자료다(성공 경로), 조명 자료를 기다리는 중 취소하면 레벨이 편입되지 않고 lease가 남지 않는다.

### 14.7 IG2 세부

IG2는 5장을 구현한다.
- 메시 빌드가 라이트맵 UV를 만든다(5.3절).
- 임포트·쿠킹이 라이트맵 설정을 제약에 맞춘다(5.2절).
- 굽기 전 검사기(5.6절)와 해상도·LOD 규칙(5.4절, 4.1절 LOD)을 함수로 둔다.

굽기 진단(IGN002·IGN003·IGN004·IGN009·IGN015)을 내는 것은 `BakeScene` 추출(IG3)이다. IG2는 그 판정에 쓰는 함수만 준다. LOD 사이 UV 일치 판정(IGN009)과 검사 결과 캐시(5.6절)는 추출과 함께 IG3에서 한다. 메시 에디터의 UV 검사 표시는 Strata 몫이다.

모두 MeshTools(Developer)에 둔다. 메시 원본과 빌드 결과를 읽는 도구라 런타임 모듈에 두지 않는다(엔진 층에는 핵심만). 세 커밋으로 나눈다.

| 단계 | 내용 | 완료 조건 |
| --- | --- | --- |
| IG2a | `LightmapUvLayout`(chart 찾기·크기·잇기·배치·기록 — 5.3절)과 2D 래스터 할당기 | 14.7.5절 배치 시험 |
| IG2b | 메시 빌드 5.2절 6단계 연결(채널 규칙·실패 경고·설정 검증), 라이트맵 설정 제약(`EnforceStaticMeshLightmapRestrictions`), 임포트 기본값, 쿠킹 키, 메시 문서 개정 | 빌드·임포트·쿠킹 시험, 바뀐 기존 시험 갱신, Sandbox TestContent 재쿠킹 |
| IG2c | 검사기 `CheckLightmapUvs`(5.6절), 해상도·LOD 규칙 함수(5.4절, 4.1절) | 검사기·규칙 시험 |

#### 14.7.1 `LightmapUvLayout`(IG2a)

**파일**
- `MeshTools/Private/LightmapUvLayout.h`: 빌더 안 API다.
  - 공개 헤더에 두지 않는다. 부르는 곳이 정적 메시 빌더뿐이고, 겹치는 wedge 테이블이 `MeshBuildInternal.h` 타입이기 때문이다.
  - 시험은 다른 빌드 내부 함수처럼 `ROCKS_MESHTOOLS_API`로 부른다.
- `Private/LightmapUvLayout*.cpp`: chart 찾기·잇기·배치를 기능별 파일로 나눈다.
- `Private/LightmapAllocator2D.h·.cpp`: UE `FAllocator2D`(`MUC/Public/Allocator2D.h`, `Private/Allocator2D.cpp`)의 segment 방식 래스터 할당기다.
- UE는 판(`ELightmapUVVersion`)마다 갈리는 분기가 있지만, Rocks는 `ScaleByEdgesLength`(10)의 분기만 옮긴다(5.3절).

**입력** — UE `FLayoutUV::IMeshView`에 해당한다.
- 가상 함수 대신 **wedge 단위로 펼친 배열** span을 받는다(`LightmapUvLayoutInput`).
  - wedge 번호 = 3 × 삼각형 + 칸이다. 빌더의 `OverlappingWedges`와 같은 번호다.
  - 빌더가 각 wedge의 위치, 코너 법선(`CornerBasis` — MeshSource 코너 번호), 원본 UV를 `TriangleCorners`로 모아 펼친다. wedge 수는 3의 배수다.
- 겹치는 wedge 목록(UE `FOverlappingCorners`)은 빌더가 이미 만든 것(5.2절 4단계 — `FindOverlappingWedges`)을 받는다.
- 결과도 wedge마다다. 빌더가 wedge → 코너 대응(`TriangleCorners`)으로 결과 채널에 쓴다(UE `RemapVerts`로 vertex instance에 쓰는 것과 같다 — `StaticMeshOperations.cpp:1960–1964`).

**API**

```text
struct LightmapUvLayoutInput {
  Span<const Vec3> positions; Span<const Vec3> normals; Span<const Vec2> texCoords;   // wedge마다
  const OverlappingWedges* overlapping;        // 같은 위치 wedge 테이블(빌더 4단계 결과)
  uint32 minLightmapResolution;                // 검증된 설정 값 3–2048(여백 2를 빼는 것은 함수 안 — UE ForceLightmapPadding)
  WorkerScheduler* scheduler = nullptr;        // 배율 후보 병렬 시도(null이면 차례로)
  uint32 parallelChartThreshold = 100000;      // 병렬 문턱(시험만 낮춘다 — 결과는 같다)
  Allocator* scratch = nullptr;                // 여러 스레드 해제를 지원하는 할당기(ParallelFor 계약)
}
struct LightmapUvLayoutResult { Array<Vec2> texCoords; uint32 chartCount; float efficiency; }   // wedge마다
Result<void> LayoutLightmapUvs(const LightmapUvLayoutInput&, LightmapUvLayoutResult& out, LightmapUvLayoutFailure* failure)
```

**알고리즘** — 5.3절 1–5와 같다. UE에서 옮길 때 정하는 값은 다음과 같다.
- **같음 임계값**
  - 위치는 `MeshPointsSameThreshold`(UE `THRESH_POINTS_ARE_SAME`), 법선은 `MeshNormalsSameThreshold`다.
  - UV는 판 10의 `UVLAYOUT_THRESH_UVS_ARE_SAME` = `THRESH_POINTS_ARE_SAME`이다(`LayoutUV.cpp:19–21, 1563–1566` — 판 2 이상은 `NEW_UVS_ARE_SAME`).
  - 빌더의 렌더 정점 용접 UV 임계값(1/1024)과 다르다.
- **chart 크기**: chart 배율은 world 변 길이 합 / UV 변 길이 합 **하나**다. 두 축에 같이 쓰고, UV 길이 합 < `SMALL_NUMBER`면 1이다.
  - 그다음 배율 조정은 UE `ScaleCharts`를 그대로 따른다: 균일 재조정 반복(최대 1000회, 긴 변 ≤ R − 1), 축별 반복, 면적 큰 순 정렬.
  - 균일 반복에서 배율이 누적되는 UE 동작도 그대로 옮긴다.
- **chart 잇기**: UE와 같이 경계 판정에서 두 chart 모두의 경계를 현재 chart 값으로 본다. 결과를 UE와 맞추려고 그대로 옮긴다.
- **래스터**
  - `RasterizeTriangle<16>`과 같이 1/16 texel 고정 소수(28.4)로 칠하고 1 texel 팽창한다. 그래서 chart 사이가 최소 1 texel이다.
  - 고정 소수 계산은 int64로 한다. UE는 int32라 2048 초과에서 넘친다는 주석이 있다(`LayoutUV.cpp:1383`). Rocks는 설정 상한이 2048이라 결과는 같다.
  - 래스터가 빈 chart는 UE와 같이 (0, 0)에 놓인다(`LayoutUV.cpp:1186–1196`). 이것이 겹침이 될 수 있다는 점은 검사기가 굽기 때 IGN003으로 보고한다.
- **자리 찾기**: 같은 래스터는 지난번에 찾은 자리부터 찾는다(UE `BestStartPos` 캐시, 키 = 래스터 해시 — `LayoutUV.cpp:1077, 1198–1213`).
  - 결과는 같고 속도만 다르다.
  - 해시는 공용 해시 모듈(BLAKE3)을 쓴다. UE는 MD5다.
- **배율 탐색**(`LayoutUV.cpp:686–882`)
  - chart 수 > R²이거나, world 배율을 곱한 UV 면적 합이 0 이하이거나 유한하지 않으면 실패다.
  - 실패 배율 R√(1/면적), 성공 후보 R√(0.5/면적)에서 시작해 0.5배씩 줄이며 첫 성공을 찾는다.
  - 그다음 이분 탐색 6단계로 좁힌다. 효율 변화가 1퍼센트 포인트 이하(100·|ΔE| ≤ 1)면 멈춘다(판 8 이상).
  - 마지막 성공 배치를 결과로 쓴다(판 3 이상).
  - **첫 성공 탐색은 반드시 끝난다.** 배율이 작아지면 삼각형이 고정 소수 한 점으로 붕괴해 래스터가 비고, 빈 래스터는 (0, 0)에 "찾음"이 되기 때문이다. UE에도 끝 조건이 없고 같은 이유로 끝난다. Rocks도 따로 끝 조건을 두지 않는다.
- **병렬**
  - UE와 같이 chart가 `parallelChartThreshold`(기본 10만) 이상이고 R ≥ 1000일 때만, 앞선 배율 후보 셋을 `scheduler`로 함께 시도한다(`LayoutUV.cpp:731–760`).
  - 결과는 큰 배율부터 차례로 기다려 첫 성공을 고른다.
  - 중단은 **이미 확인된 성공보다 뒤(작은 배율)인 후보만** 한다. worker가 자기 성공으로 앞선 후보를 중단하지 않는다. 그래서 결과가 실행 순서와 무관하다.
  - `scheduler`가 null이면 차례로 한다. 결과는 같다.
- **결정성**
  - 부동소수점 계산은 빌더와 같이 `RunWithDeterministicFloatingPoint` 안에서 한다. FP 제어는 스레드마다 걸리므로, worker의 작업도 각자 그 안에서 돈다(`TextureBlockParallel.h`와 같다).
  - 정렬은 UE `Algo::IntroSort`(`Sort`)를 그대로 옮긴 것으로 한다(UE `IntroSort.h` — 작은 범위 선택 정렬·heap 대체·깊이 한도까지 같다). 불안정 정렬이지만 같은 입력에 같은 순서를 내므로 결정적이고 결과 bit가 UE와 같다. UV 확정(commit)도 UE와 같이 1/R의 역수를 곱한다(`/=`의 float 식).
  - 초월 함수는 Core 결정적 수학을 쓴다(`Sqrt`만 쓴다).

**실패**
- `LightmapUvLayoutFailure`{reason, chartCount, resolution}이다. reason은 `TooManyCharts`·`InvalidArea`(면적 합 ≤ 0 또는 유한하지 않음) 둘이다.
- 빌더가 이것을 메시 경고 `LightmapUvPackFailed`로 바꾼다(IG2b).

#### 14.7.2 빌드 연결과 채널 규칙(IG2b)

**위치**
- 5.2절 6단계(지금 "보존 — 후속")를 구현한다.
- 코너 법선·tangent 계산과 `FindOverlappingWedges` 뒤, `BuildRenderVertices`(`buildScale` 적용) 앞에 둔다. UE도 렌더 메시 설명을 만든 직후에 만들고(`MeshDescriptionHelper.cpp:101–130`), 크기는 정점 버퍼 구성 때 적용한다(`StaticMeshBuilder.cpp:1596`).
- 축소(7단계)는 계속 보존이다. UE의 축소 LOD는 base LOD의 라이트맵 UV를 물려받고 다시 만들지 않는다(`MeshBuilder/Private/StaticMeshBuilder.cpp:1025–1050`). 그 상속은 축소를 구현할 때 함께 한다.

**하는 조건**
- `generateLightmapUVs`이고 코너가 있을 때만 한다.
- baked 원본(UE 교환 경로 — `hasBakedSource`)으로 빌드하는 LOD는 만들지 않는다. UE가 만든 채널을 그대로 쓴다. 쿠킹이 baked LOD의 법선·tangent 재계산을 끄는 것(`StaticMeshCook.cpp:71–76`)과 같은 이유다.
- complex 충돌 메시 빌드(대상 메시의 빌드 설정으로 빌드한다)는 `generateLightmapUVs = false`로 빌드한다. 충돌용 메시에 라이트맵 UV는 필요 없고, 그 경고가 다른 메시의 쿠킹에 섞이면 안 된다.

**설정 검증** — 빌드 앞에서 한다. 범위 밖이면 `InvalidSetting`(빌드 실패, `MeshIssue::InvalidLightmapSetting`, index = `MeshBuildSettingField` 필드)이다.
- `minLightmapResolution`은 3–2048이다.
  - 3 미만이면 여백을 뺀 R이 0 이하다(UE는 uint32로 넘어가며 감긴다).
  - 2048 초과는 래스터 고정 소수의 상한을 넘는다.
- `srcLightmapIndex`·`dstLightmapIndex`는 0 이상이다. 상한은 아래 채널 규칙으로 자른다.
- `generateLightmapUVs`가 꺼져 있으면 검증하지 않는다. UE와 같이 값을 쓰지 않기 때문이다.

**채널 규칙** — UE `MeshDescriptionHelper.cpp:104–121`과 같다.
- `srcLightmapIndex` ≥ 원본 UV 채널 수면 0을 쓴다.
- `dstLightmapIndex` ≥ 채널 수면:
  - `dstLightmapIndex`를 `MeshMaxTexCoords − 1`로 자른 값 + 1까지 채널을 늘린다. 새 채널 값은 0이다.
  - 결과는 원래 채널 수 번호(= 첫 빈 채널)에 쓴다. 그 사이 채널은 0으로 남는다.
  - UE가 `SetNumChannels(Dst + 1)` 뒤 `Dst = NumIndices`로 하는 것과 같다.
  - 원래 채널이 이미 `MeshMaxTexCoords`개면 빈 채널이 없다. 마지막 채널(`MeshMaxTexCoords − 1`)에 쓴다. UE는 이때 채널 밖 번호에 써서 범위 검사에 걸린다(15.2절).
- 원본에 UV 속성이 없으면(`bases.hasUv` 거짓, 채널 0개) 원본 채널로 쓸 UV가 없다.
  - 0 UV로 chart를 찾는다. UE와 같이 면적 합이 0이라 `InvalidArea`로 실패한다.
  - 그래도 채널은 늘린다. `result.texCoordChannels`를 늘어난 수로 갱신한다(UE도 `SetNumChannels`가 먼저다).
- 결과 채널 값은 작업 메시 속성을 늘리지 않고 코너마다의 배열로 따로 둔다(`StaticMeshLightmapUvs`). 렌더 정점 단계는 채널마다 결과 채널이면 그 배열, 원본 채널이면 속성 값, 원본 채널 수 밖이면 0을 읽는다.
  - 배치 결과는 wedge마다다. 코너 하나를 여러 삼각형이 쓰면 UE `CommitPackedUVs`가 쓰는 순서(chart 순서, chart 안은 정렬된 삼각형 순서 — `LayoutUV.cpp:1499–1514`)로 덮어 마지막 값이 남는다(UE `SetOutputTexcoord`가 vertex instance에 바로 쓰는 것과 같다). 그래서 `LightmapUvLayoutResult`가 그 삼각형 순서(`triangleOrder`)를 함께 돌려준다. 삼각형 번호 순서와 값이 갈리는 것은 chart가 다른 두 삼각형이 코너를 나눌 때다(UV가 접힌 사각형 — 감기 방향으로 chart가 갈린다).
- 바뀐 설정 값(자른 src·dst)은 빌드 결과에만 쓰고 원본 설정은 바꾸지 않는다. UE도 지역 사본 `BuildSettings`를 고친다(`StaticMeshBuilder.cpp:933–935`).
- 빌드는 `lightMapCoordinateIndex`를 바꾸지 않는다(UE 빌드도 바꾸지 않는다). 좌표 번호를 dst로 맞추는 것은 임포트뿐이다(14.7.3절).

**배치 실패**
- 경고 `LightmapUvPackFailed`를 내고 빌드를 계속한다. UE가 `CreateLightMapUVLayout`의 반환값을 버리고 빌드를 계속하는 것(`MeshDescriptionHelper.cpp:123`)과 같다.
  - 진단: 새 `AssetDiagnosticCode`(마지막 열거자 뒤에 더하고 `AssetDiagnosticIsWarning`에 넣는다), `MeshIssue::LightmapUvPackFailed`, index = 실패 사유 번호(0 chart 수 초과, 1 면적 0), count = chart 수.
- 결과 채널은 쓰지 않는다. 새로 늘린 채널이면 0, 원래 있던 채널이면 원본 값 그대로다(UE와 같다).
- 굽기에서는 검사기가 이 채널을 겹침·범위 밖으로 잡아 IGN003으로 보고한다. 기본값이 생성 켬이므로, 오류로 두면 UV 없는 메시(합성·절차 생성 메시)의 쿠킹이 모두 실패한다.

**보존 목록과 쿠킹 키**
- 정적 메시의 "보존" 목록(`IsPreservedMeshBuildSetting`)에서 `generateLightmapUVs`·`minLightmapResolution`·`srcLightmapIndex`·`dstLightmapIndex`가 빠진다. 기본값이 아니어도 `UnsupportedSetting`을 내지 않는다.
- 스킨 빌드(`IsPreservedSkinnedMeshBuildSetting`)는 라이트맵 UV를 만들지 않으므로 넷을 계속 보존 목록에 둔다. 지금은 정적 쪽에 위임하므로, 그 위임을 넷만큼 나눈다.
- 쿠킹 키: 정적 메시 너겟 키에 `MeshLightmapUvLayoutVersion`(새 상수 1 — 알고리즘 결과 bit가 바뀌면 올린다)을 더한다.
  - 설정 넷은 이미 빌드 설정 키에 들어 있다(리플렉션 전체 — `StaticMeshCook.cpp:110–122`).
  - `CookerVersion`은 올리지 않는다. 대상 계산 판정이 아니라 너겟 결과만 바뀌고, 키가 다르니 옛 너겟을 쓰지 않는다.

**빌드 입력과 계약**
- `StaticMeshBuildInput`에 `WorkerScheduler* scheduler = nullptr`를 더한다. 공개 계약의 "스레드를 쓰지 않는다"를 "scheduler를 주면 라이트맵 배치가 그것을 쓴다(결과는 같다)"로 고친다.
- 쿠킹 처리기는 쿠킹 context의 worker scheduler와 scratch(동시 할당 안전)가 함께 있으면 넘긴다. 결과 byte와 무관하므로 키에 넣지 않는다.

**바뀌는 기존 시험과 콘텐츠**
- 기본값이 생성 켬이라 모든 기본 빌드의 결과가 바뀐다. seam에서 정점이 갈라지고 채널이 늘어난다.
- `StaticMeshBuilderRobustnessTests.cpp`의 보존 경고 수(9 → 5)와 생성 켬 golden을 새 결과로 고친다.
- 기본 빌드 결과에 기댄 다른 시험은 IG2b에서 찾아 함께 고친다.
- Sandbox TestContent를 재쿠킹한다.

#### 14.7.3 라이트맵 설정 제약과 임포트 기본값(IG2b)

UE `UStaticMesh::EnforceLightmapRestrictions`(`StaticMesh.cpp:9731–9815`)를 두 함수로 옮긴다(Mesh 모듈 `StaticMeshLightmapRestrictions.h`). 둘 다 메시를 바꾸지 않고 `{lightMapResolution, lightMapCoordinateIndex, changed}`를 돌려준다.
- `EnforceStaticMeshLightmapRestrictions(const StaticMesh&, Span<const StaticMeshLodUvInfo> builtLods)` — render 경로. `StaticMeshLodUvInfo`는 빌드한 LOD의 {정점 수, UV 채널 수}다. 쿠킹 LOD는 `StaticMeshRenderLodTexCoordCount`로 센다.
- `EnforceStaticMeshLightmapRestrictionsFromSource(const StaticMesh&, NamePool&)` — 원본 경로(`ROCKS_WITH_EDITOR_DATA`만). pool은 속성 레코드 이름을 비교한다.
- 두 경로를 span이 비었는지로 가르지 않는다. "빌드한 LOD 없음"(NumUVs = 1)과 원본 경로를 함께 나타낼 수 없기 때문이다.

- **해상도** = max(값, 4)다.
- **채널 수 상한** NumUVs는 4(UE Lightmass `MAX_TEXCOORDS`)에서 시작해 LOD마다 줄인다. 경로는 둘이다.
  - **render 경로**: UE 빌드(`StaticMeshBuild.cpp:515`)·`PostLoad`(`StaticMesh.cpp:8273`)·FBX 임포트가 쓰는 기본 인자 `bUseRenderData = true`와 같다.
    - 빌드한 LOD마다 정점이 있는 LOD의 채널 수로 NumUVs = min(NumUVs, 채널 수)다(정점 0인 LOD는 건너뛴다).
    - 채널 수 0은 1로 센다. UE 정점 버퍼는 첫 정점을 넣을 때 UV 1채널로 잡는다(`StaticMeshVertexBuffer.cpp:180`).
    - 빌드한 LOD가 없으면(렌더 데이터 없음) NumUVs = 1이다. 모든 LOD가 정점 0이면 4 그대로다(UE와 같다).
  - **원본 경로**: UE `false`(`StaticMeshEditorTools.cpp:305`)와 같다.
    - LOD i가 생성 LOD(`IsStaticMeshLodGenerated`)면 원본 LOD = `reduction.baseLod`, 아니면 i다.
    - 생성 LOD이면서 원본 LOD가 자기가 아니면 건너뛴다(base LOD가 따로 센다).
    - 남는 경우(생성 LOD가 아니거나 원본 LOD가 자기)에 그 LOD에 원본(`hasSource`)이 없으면 NumUVs = 1로 끝낸다(UE `GetMeshDescription` null). 원본 LOD 번호는 늘 자기라 범위 밖이 생기지 않는다(base가 범위 밖인 생성 LOD는 건너뛴다).
    - 코너가 없는 원본은 건너뛴다.
    - 아니면 채널 수 = 원본 코너 TexCoord 속성의 채널 수다. 속성이 없으면 1이다(UE 정적 메시 속성은 UV 1채널로 등록된다 — 임포트 기본값과 같다). `generateLightmapUVs`면 max(그것, `dstLightmapIndex` + 1)이다. NumUVs = min(NumUVs, 채널 수)다.
    - LOD가 없으면 NumUVs = 1이다(UE `StaticMesh.cpp:9768–9806`).
    - 원본 채널 수는 `MeshSourceData` 메타데이터에서 읽는다. bulk를 읽지 않는다.
- **좌표 번호** = clamp(값, 0, NumUVs − 1)다.

**적용하는 곳**
- (1) 임포트(`ImportStaticMesh` 끝 — 원본 경로, 에셋에 쓴다). 재임포트도 적용한다(원본 채널이 바뀌었을 수 있다). 명세 `enforceLightmapRestrictions`(기본 참)를 교환 경로는 끈다.
- (2) 정적 메시 쿠킹 처리기(render 경로 — 쿠킹한 렌더 LOD의 `StaticMeshRenderLodTexCoordCount`). 빌드 결과가 아니라 쿠킹 LOD로 세는 것은 nugget 캐시 적중에는 빌드 결과가 없기 때문이다.
  - 장치 없는 프로파일(서버 — `StaticMeshProfileHasDevice` 거짓)은 제약을 건너뛴다. UV stream을 버려 채널 수를 셀 수 없고(세면 늘 1이 되어 좌표 번호가 0으로 잘리고 경고가 난다), 라이트맵을 그리지도 않는다.
  - 쿠킹 패키지 값에만 쓰고 에디터 값은 되돌린다. 기존 `SavedFields`·`Restore` 방식(`StaticMeshCook.cpp:633–660`)에 두 필드를 더한다.
- (3) `BakeScene` 추출(IG3 — render 경로).
- 값이 바뀌면 경고 `LightmapSettingAdjusted`를 남긴다.
  - 새 코드이고, 바뀐 필드마다 하나다. detail(쿠킹 진단 setting·임포트 경고 detail) = `StaticMeshLightmapField`(0 해상도, 1 좌표 번호)다. 두 진단 모두 detail 칸이 하나라 옛 값·새 값은 담지 않는다.
  - 에셋 진단에는 정보 단계가 없으므로 `AssetDiagnosticIsWarning`에 넣는다.
  - 조용한 변경은 금지다(5.2절).

**에디터 값**
- UE는 에디터에서도 빌드·`PostLoad` 때 에셋 값을 고친다.
- Rocks는 에셋 값을 임포트 때만 고치고, 그 뒤 에디터 값은 사용자가 쓴 그대로 둔다. Details에는 그 값이 보인다.
- 라이트맵을 소비하는 쪽(쿠킹·굽기 추출, 렌더 proxy의 라이트맵 좌표 번호 — RS7e)은 모두 이 함수를 거친 값을 쓴다. 그래서 에디터 미리보기와 쿠킹 결과가 같다(15.2절).

**임포트 기본값** — Interchange 경로(`InterchangeMesh.cpp`)다.
- UE Interchange와 같이 새 임포트(재임포트 아님)의 LOD마다 `dstLightmapIndex` = 첫 빈 채널이다(원본 UV 채널 수, 그것이 `MeshMaxTexCoords` 이상이면 1).
- UV 속성이 없으면 채널 수를 1로 본다(UE `InterchangeStaticMeshFactory.cpp:1024`).
- LOD 0이면 `lightMapCoordinateIndex`도 그 값이다(`InterchangeStaticMeshFactory.cpp:1022–1033`).
- 해상도는 쓰지 않는다. 생성자 값 4가 남는다.
  - UE Interchange 팩토리도 `LightMapResolution`을 쓰지 않는다. 사용자 LOD 그룹을 지정했을 때만 `SetLODGroup`이 그룹 기본값을 준다(`InterchangeStaticMeshFactory.cpp:883–887`).
  - 64는 옛 FBX 경로(`FbxStaticMeshImport.cpp:1866`)의 값이다.
  - Rocks에 LOD 그룹 테이블이 생기면 그때 그룹 값을 쓴다.
- 교환 경로(UnrealExchange)는 UE 값을 그대로 받는다(기본값을 쓰지 않고 제약도 적용하지 않는다 — `enforceLightmapRestrictions = false`). 쿠킹은 render 경로로 다시 적용한다.

#### 14.7.4 검사기와 해상도·LOD 규칙(IG2c)

`CheckLightmapUvs(const StaticMeshBuildResult& lod, uint32 channel) → Result<LightmapUvCheck>`(`LightmapUvCheck{status: Ok·Bad·Missing·NoTriangles, overlapCount, outOfBoundsCount, triangleCount}` — `MeshTools/LightmapUvCheck.h`)는 UE `CheckLODLightMapUVs`(`StaticMesh.cpp:9935–10000`)와 같다. 오류는 삼각형마다의 표시 배열(UE `TriangleOverlapCounts`) 할당 실패뿐이다(allocator는 `lod.indices`의 것이다).

- 삼각형이 0이면 `NoTriangles`, 채널 ≥ 채널 수면 `Missing`이다. UE와 같이 이 순서로 본다.
- **범위 밖**: 삼각형 UV 성분 하나라도 [−0.001, 1.001] 밖이다.
- **겹침**: 아직 표시되지 않은 두 삼각형마다, 한쪽 무게중심이 다른 쪽 안이면 겹침 수를 2 늘리고 둘 다 표시한다.
  - UE는 쌍마다 2를 더한다. 진단 문구의 "겹친 삼각형 수"가 이 값이다.
  - 안쪽 판정은 UE 식 그대로다. 각 변에서 `Cross1 = (B − A) × (P − A)`, `Cross2 = (B − A) × (C − A)`로 두고 `Cross1 · Cross2 ≥ 0.001`이면 같은 쪽이다. UE는 `Epsilon = −0.001`을 넘기고 `≥ −Epsilon`으로 비교한다(`StaticMesh.cpp:9851–9853, 9873`).
  - 이 값은 두 외적의 곱이라 UV⁴ 단위다. 아주 작은 삼각형의 겹침은 잡지 못한다(UE와 같다).
  - 계산은 double이다. UE `FVector2D`도 double이다.
  - 무게중심은 UE처럼 `(A + B) + C`에 `1/3`을 곱한다(`TVector2::operator/`는 역수를 곱한다). 여유 0.001은 UE가 float로 넘긴 값이라 float 0.001을 double로 옮겨 비교한다.
  - 바깥 삼각형은 한 번 표시돼도 남은 삼각형과 계속 견준다(UE는 바깥 삼각형의 표시 여부를 고리 처음에만 본다). 그래서 세 삼각형이 한데 겹치면 겹침 수는 4다.
  - O(n²)이다(UE와 같다). 메시마다 한 번이고, 결과 캐시는 IG3에서 한다.
- **검사 채널**: UE 일괄 보고(`CheckLightMapUVs`)는 좌표 번호가 0 이하이고 채널이 둘 이상이면 1을 검사한다. Ignis는 굽기가 실제로 읽는 채널(제약을 적용한 `lightMapCoordinateIndex`)을 검사한다. 검사 결과가 굽기 보고에 들어가기 때문이다(UE Lightmass도 그 채널을 쓴다).
- UE는 render data(기본 half UV)를 검사하고, Rocks는 float 빌드 결과를 본다. 쿠킹 결과 UV 형식이 half이면 IG3가 그 정밀도로 낮춘 값을 넘긴다.

**해상도·LOD 규칙** — `MeshTools/StaticMeshLightmapRules.h`
- `StaticMeshLightmapResolution(meshRes, override, overridden)` = override ? overridden : meshRes다(5.4절, UE `GetLightMapResolution`).
  - 범위(0 < res ≤ 4096) 판정은 호출자가 IGN002·IGN004로 낸다.
- `StaticMeshLodLightmapResolution(res, lod)` = lod 0이면 res, 아니면 max(res / 2^lod, 32)다(UE `StaticMeshLight.cpp:373–375` — 정수 나눗셈).
  - 전제는 res > 0이다. 호출자가 먼저 확인한다(res 0이면 라이트맵을 받지 않는다 — 5.4절).
  - lod는 쿠킹 렌더 LOD 번호다. 쿠킹이 빼는 원본 LOD가 있으면 원본 LOD 번호와 다르다.
  - 나눗셈은 부호 없는 값으로 한다. 음수 override에 `>>`를 쓰지 않는다.
- `StaticMeshLodsShareStaticLighting(const StaticMesh&)`: LOD 1 이상이 모두 원본 없음(`!hasSource` — UE `!IsMeshDescriptionValid`)이고 baked 원본도 없으면 참이다.
  - UE `CanLODsShareStaticLighting`(`StaticMesh.cpp:10277–10292`)과 같다. SpeedTree 예외는 Rocks에 없다.
  - 축소 설정이 켜진 LOD라도 원본이 있으면 따로 굽는다. UE와 같고, 생성 LOD 판정과 다르다.
  - baked LOD가 있으면 따로 굽는다. baked LOD의 라이트맵 UV는 UE가 만든 것이고, LOD 0은 Rocks가 만든 UV라 서로 맞지 않기 때문이다(15.2절).

#### 14.7.5 시험

**IG2a(`LightmapUvLayout`)**
- 입력:
  - 평면 사각형 하나(chart 1)
  - 면마다 UV 섬이 따로인 상자(chart 6)
  - 원본 UV가 모두 같은 떨어진 면 넷(chart 4로 나뉘어 놓임)
  - 맞닿은 두 사각형: UV가 같은 타일이면 잇기로 chart 1, 짝 UV가 멀면 chart 2(UE 경계 판정을 그대로 옮긴 결과)
  - 퇴화·0 면적 삼각형이 섞인 입력
  - 뒤집힌(거울) UV
  - 원통(seam 하나)
- 모두 확인하는 것:
  - 결과 UV가 [0, 1] 안이다.
  - 같은 입력을 두 번 돌리면 bit가 같다.
  - 서로 다른 chart의 UV 삼각형 내부가 겹치지 않는다. 할당기 래스터와 독립된 판정(삼각형 쌍 분리축 검사, double)으로 본다. UV 면적이 0인 퇴화 삼각형은 판정에서 뺀다.
- 병렬: `parallelChartThreshold`를 낮춘 입력으로 `scheduler`를 준 결과와 null의 결과가 bit 같다. 기본 문턱을 넘는 큰 격자 시험은 하지 않는다(무거움 — 문턱 비교만 따로 본다).
- 실패: chart 수 > R²(`TooManyCharts`), 모든 UV 면적 0(`InvalidArea`).

**IG2b**
- 빌드:
  - `generateLightmapUVs` 빌드의 결과 채널 번호. 채널 규칙 네 경우(src 자름, dst 자름·늘림·중간 채널 0)와 UV 속성 없음(채널 생성·`InvalidArea` 경고)을 본다.
  - 결과 채널 겹침 0(IG2a와 같은 독립 판정).
  - 생성을 끄면 결과 채널이 그대로다.
  - 실패는 `LightmapUvPackFailed` 경고이고 빌드는 성공한다.
  - `UnsupportedSetting`이 라이트맵 설정에는 없고, 스킨 빌드에는 남는다.
  - `InvalidSetting`(해상도 2·2049, 음수 번호).
  - baked LOD는 생성하지 않는다. complex 충돌 빌드에는 라이트맵 채널이 없다.
- 제약:
  - 해상도 0 → 4.
  - 좌표 번호 자름: render 경로(정점 0 LOD 건너뜀·LOD 없음)와 원본 경로(생성 LOD 건너뜀·원본 없는 LOD·`baseLod` 범위 밖).
  - `LightmapSettingAdjusted`.
- 임포트: 새 임포트의 dst·좌표 번호, 해상도 4. 재임포트는 옛 값을 유지한다.
- 쿠킹: 쿠킹 패키지 값에 제약이 들고 에디터 값은 그대로다. 장치 없는 프로파일은 값이 그대로이고 경고가 없다. 키: 생성 설정(`dstLightmapIndex` 등)은 키를 바꾸고 해상도·좌표 번호는 바꾸지 않는다. 배치 판 상수 `MeshLightmapUvLayoutVersion`은 키에 쓰는 코드로 확인한다(상수라 시험에서 바꿀 수 없다).
- 배치 순서: UV가 접힌 사각형(chart 둘)에서 결과의 삼각형 순서가 모든 삼각형을 한 번씩 담는다(코너 덮어쓰기 순서 — 14.7.2절).

**IG2c**
- 검사기:
  - 정상(Ok)
  - 겹친 두 삼각형(겹침 수 2)
  - 범위 밖
  - 채널 없음(Missing)
  - 삼각형 0(NoTriangles)
  - ε 경계(맞닿은 이웃은 겹침이 아니다, 곱 0.001 경계 양쪽)
- 규칙:
  - override·LOD 해상도(32 바닥, 정수 나눗셈)
  - LOD 공유(원본 있는 LOD·축소 LOD·baked LOD·LOD 하나)

**UE 대조**: UE `FLayoutUV` 결과와의 chart 수·면적 비 대조(13.2절 첫 항 끝)는 IG-U(13.9절)에서 한다. UE 교환 묶음에 UE가 만든 라이트맵 UV가 담겨야 하기 때문이다. IG2는 위의 해석 가능한 입력으로 확인한다.
