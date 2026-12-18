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
| 레벨 패키지 | `LevelAsset.lightingData`(Hard 참조), `_LightingData` 패키지 규칙, Level 인스턴스 결과 저장 위치(9.6절) | — | IG1 |
| 컴포넌트 카탈로그 | `LightBakeImportanceVolume`·`VolumeLightmapDensityVolume`(VolumeShape, CD1), `LightBakePortalComponent` 구현 단계, primitive `lightBakeSettings`·`lightmapType`, 광원 `lightBakeSettings`(4.2절) | — | IG3 |
| 메시·애니메이션 에셋 | 라이트맵 UV 설정 "보존" → "구현(IG2)", 진단 `LightmapUvPackFailed`, 빌드 뒤 라이트맵 제약 적용(5.2절), LOD별 원본 여부(4.1절 LOD 규칙) | — | IG2 |
| 머티리얼 19장 | `MPQ-LightBake` 소비자 = Ignis, `LightBakePassSwitch`의 pass = `lightBake` 대상, 근사 연산 상수(6.5절) | — | IG4 |
| [WorldSettings](../WorldSettings/README.ko.md)(개정 1) | 14.1절 | — | WT |
| 진행 보고 10장(프로세스 경계) | `ParentControlListener` 확장 명령 처리기 등록(지금은 `cancel`만, 모르는 줄은 Warning 뒤 버림), `ChildProgressReader` 확장 사건 처리기 등록 — Ignis 명령 `ignis.priority`·`ignis.viewportRealtime`·`ignis.restart`, 사건 `ignis.previewTile`(3.6·12.7절) | RQ-IG6 | IG-V |
| 에셋 시스템 쿠커(TargetProfile) | `highQualityLightmaps`·`lowQualityLightmaps`(UE `AllowHighQualityLightmaps`·`r.SupportLowQualityLightmaps` — 9.1·11.4절) | — | IG1 |
| 에셋 시스템 10.2절(쿠킹 폐포) | 쿠킹 처리기 hook `FilterCookDependencies` — 대상 색인 태그로 프로파일별 의존 제외(14.6.9절) | — | IG1c |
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
| IG3 | `BakeScene` 추출·형식·revision·진단(4장), 볼륨·portal 컴포넌트, primitive·광원 설정 필드 | WT1·WT2, IG1, IG2 | 13.2절 직렬화, 지문 시험(13.8절 첫 항) |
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

### 14.6 IG1 세부

IG1은 런타임 자료(`StaticLighting`), 인코딩(`IgnisCore`), 그 자료가 World에 들어가는 길(`StaticLightingWorld`)을 만든다. 굽기 계산은 없다. 시험은 합성 자료로 한다. 세 단계로 나눈다.

| 단계 | 내용 | 완료 조건 |
| --- | --- | --- |
| IG1a | `StaticLighting` 모듈: 굽기 키 해시, 자료 타입, `LevelLightingData` 에셋, CPU 디코딩, 라이트맵 텍스처 설정 규칙. `IgnisCore` 모듈: 인코딩(9.1·9.3·9.4절, 볼륨 texel 9.5절). Core `Float3Packed`(R11G11B10F 저장 값, UE `FFloat3Packed`) | 13.2절 인코딩 왕복, 합성 에셋(텍스처 패키지 포함) 에디터 패키지 저장·적재, 손상 거부 |
| IG1b | World 레벨 조명 자료 통로와 레벨 listener, `LevelAsset.lightingData`와 편입·저장 경로, `StaticLightingWorld` 모듈(등록부 `LevelLightingRegistry`, 컴포넌트 굽기 키, 유효성 hook). 커밋 둘: IG1b1(World·LevelAssets·LevelAssetsEditor 경로 — 14.6.6·14.6.7절), IG1b2(`StaticLightingWorld` — 14.6.8절) | 등록부 시험(편입·해제·인스턴스·중복·늦은 도착·알림·hook), 레벨 패키지 왕복 |
| IG1c | TargetProfile `highQualityLightmaps`·`lowQualityLightmaps`, 쿠킹 폐포의 프로파일별 의존 걸러내기(에셋 시스템 개정 먼저), `LevelLightingData` 쿠킹 처리기 | 두 프로파일 쿠킹 결과, 쿠킹 패키지 적재 |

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

- `LevelAsset`에 `ROCKS_PROPERTY(ReadOnly) SoftObjectRef<LevelLightingData> lightingData`를 더한다(결정 IGD25). Soft라서 쿠킹 폐포에는 들어가지만(`CookSoftReferences` 기본) 자료가 없거나 손상돼도 레벨 적재는 실패하지 않는다. UE도 `MapBuildData`가 없으면 레벨은 null 자료로 적재된다. Hard로 두면 에셋 시스템 6.2절 규칙대로 자료 실패가 레벨 실패(`MissingDependency`)가 되어 13.8절 "미구움으로 그린다"와 맞지 않는다.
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

- **TargetProfile**: `highQualityLightmaps`(기본 참 — UE `AllowHighQualityLightmaps`), `lowQualityLightmaps`(기본 참 — UE `r.SupportLowQualityLightmaps` 기본 1)를 더한다. 엔진 프로파일 중 모바일(Android·IOS·IOSSimulator)은 `highQualityLightmaps` 거짓이다(UE `AllowHighQualityLightmaps` — 모바일 플랫폼·ES3.1은 HQ 없음, `EN/Private/UnrealEngine.cpp:19111–19117`). 둘 다 거짓이면 UE와 같이 둘 다 뺀다(거부하지 않는다).
- **빼는 것**(UE `EN/Private/LightMap.cpp:3072–3101`): HQ를 쓰지 않으면 HQ 계수·하늘 가림(·IG11의 AO mask) 텍스처를, LQ를 쓰지 않으면 LQ 계수 텍스처를 뺀다.
- **폐포 걸러내기**: 텍스처가 별도 패키지라 쿠킹 대상 폐포(에셋 시스템 10.2절 — 색인 의존으로 정한다)에서도 빼야 한다. 지금 쿠커에는 프로파일별로 의존을 빼는 길이 없으므로 에셋 시스템 10.2절을 먼저 개정해 정식으로 넣는다: 쿠킹 처리기 hook `FilterCookDependencies(entry, profile, dependencies)`가 대상 자신의 색인 태그로 프로파일별 제외를 정하고, 폐포 계산(3단계)이 그 결과를 따른다. `LevelLightingData`는 저장 hook이 색인 태그 `LightBake.HqTexture`·`LightBake.LqTexture`(값 = 텍스처 AssetId 표준 문자열, 텍스처마다 하나)를 낸다. 다른 참조자가 같은 텍스처를 Hard로 걸면 그 간선은 그대로 따른다.
- **처리기**: Developer 모듈 `StaticLightingCook`(MaterialCook·PlumeCook와 같은 자리)의 `LevelLightingData` 처리기가 쿠킹 패키지에서 뺀 텍스처 참조를 null로 쓴다. EditorOnly 칸은 writer가 뺀다. 프로파일 값은 쿠킹 헤더의 프로파일 설정 해시가 이미 cookKey에 넣는다(처리기 설정 키를 따로 두지 않는다). 텍스처 패키지는 일반 텍스처 처리기가 쿠킹한다.
- **시험**: 합성 자료를 HQ·LQ 둘 다 켠 프로파일과 모바일 프로파일로 쿠킹해 매니페스트에 든 텍스처 패키지·남은 참조·볼륨 byte·깊이 맵을 확인하고, 쿠킹 패키지를 적재해 등록부가 같은 항목을 찾는다.
