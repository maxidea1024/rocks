# Ignis — 4. 입력 고정(`BakeScene`)

[목차](README.ko.md)

## 4. 입력 고정(`BakeScene`)

`BakeScene`은 굽기 입력의 불변 snapshot이다(계획 14.10절 "geometry revision·light/material/sky 값·UV/chart·transform·sampling seed·settings의 immutable snapshot"). 추출은 게임 스레드에서 편집 World를 한 번 훑어 값만 복사한다. 그 뒤의 단계(배치·머티리얼 굽기·worker)는 World를 보지 않는다.

### 4.1 포함 규칙

| 대상 | 포함 조건 | 역할 | 근거 |
| --- | --- | --- | --- |
| Static 메시 컴포넌트 | Mobility Static, 보임, 메시 있음 | 가림·반사. 라이트맵 조건(아래)을 만족하면 라이트맵도 받음 | GPU Lightmass `HasValidSettingsForStaticLighting`(`GL/GPULightmassSettings.cpp:262–270`) |
| 라이트맵 조건 | 라이트맵 UV 채널(`lightMapCoordinateIndex`)이 있음, 해상도(`overriddenLightMapRes` 또는 메시 `lightMapResolution`) > 0 | 굽기 인스턴스(1–3이면 IGN015 — 5.4절) | UE `HasValidSettingsForStaticLighting`·`UsesTextureLightmaps`(`EN/Private/Components/StaticMeshComponent.cpp:2752–2758`) |
| 라이트맵 조건 미달 Static 메시 | — | 가림·반사만, Warning(객체 링크) | Rocks 차이: UE GPU Lightmass는 장면에서 뺀다. 가림이 사라지는 쪽이 더 놀랍다고 본다(결정 IGD13) |
| `castStaticShadow` 거짓 | — | 어떤 광선도 막지 않음(그림자·간접·하늘·볼륨 광선 모두 지나감). 라이트맵은 받음 | UE Embree filter의 CastShadow(`LM/Lighting/Embree.cpp:526–530`) |
| Stationary·Movable primitive | 넣지 않음 | 볼륨 라이트맵을 받음 | GPU Lightmass와 같다 |
| 광원 | Static 또는 Stationary, 보임(`affectsWorld`), 세기 > 0 | 7.1절 항 | GPU Lightmass(`:272–280`) |
| Sky light | Static 또는 Stationary | 하늘(4.3절) | |
| `LightBakeImportanceVolume` | 있으면 | 볼륨 라이트맵 범위, 장면 경계 | UE `ALightmassImportanceVolume`(brush volume). 형상은 ComponentCatalog CD1의 `VolumeShape`(상자·구·캡슐·볼록체)로, PostProcess 볼륨과 같은 구조(형상 컴포넌트 + 역할 컴포넌트)다 |
| `VolumeLightmapDensityVolume` | 있으면 | 그 안의 볼륨 라이트맵 세분 단계 상한·하한 | UE `AVolumetricLightmapDensityVolume`. 형상은 위와 같다 |
| `LightBakePortal` | 있으면 | 하늘 표본(7.4.2절) | |
| Terrain·인스턴스 메시 | IG10 전까지는 가림·반사만, Info. Terrain은 조합 머티리얼 instance가 생기기 전(IG3e2 전)에는 가림에도 없고 Info만(14.8.4절) | | 1.3절 |

**LOD**는 UE와 같다(결정 IGD22).

- 메시의 LOD 1 이상 가운데 자체 원본(가져온 LOD — UE `IsMeshDescriptionValid`)이 하나라도 있으면 LOD마다 굽기 인스턴스를 따로 만든다. LOD k(> 0)의 해상도는 max(res / 2^k, 32)다(UE `EN/Private/StaticMeshLight.cpp:344–386`).
- LOD 1 이상이 모두 LOD 0에서 자동 생성(축소)되면 LOD 0만 굽고 다른 LOD는 같은 라이트맵을 같은 UV로 쓴다(UE `UStaticMesh::CanLODsShareStaticLighting` — `EN/Private/StaticMesh.cpp:10277–10292`). 이때 라이트맵 UV가 LOD 사이에 맞지 않으면 IGN009다.
- LOD끼리는 서로 가리지 않는다: 광선 규칙의 LOD 거르기(8.1.1절)가 정한다.

### 4.2 설정 필드

새 필드는 UE 대응 필드 가운데 Ignis가 실제로 쓰는 것만 둔다. 쓰지 않는 UE 필드(`ShadowExponent`·`EmissiveLightFalloffExponent` 등)는 만들지 않는다(조용히 무시될 필드를 두지 않음).

**primitive `lightBakeSettings`**(`PrimitiveComponent`, UE `FLightmassPrimitiveSettings` — `EN/Classes/Engine/EngineTypes.h:2401–2459`):

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `useTwoSidedLighting` | 거짓 | 양면 모두 조명을 받는다(7.7절 유효성) |
| `shadowIndirectOnly` | 거짓 | 간접광만 가린다(직접 그림자 광선은 지나감) |
| `useEmissiveForStaticLighting` | 거짓 | emissive를 광원으로 쓴다(7.1절) |
| `diffuseBoost`·`emissiveBoost` | 1·1 | 머티리얼 값과 곱한다(6.2절) |

**primitive `lightmapType`**(`PrimitiveComponent` 필드, UE `UPrimitiveComponent::LightmapType`·`ELightmapType` — `EN/Classes/Engine/EngineTypes.h:210–222`): `Default`(Static은 라이트맵, Movable은 볼륨 라이트맵)·`ForceSurface`·`ForceVolumetric`. `ForceVolumetric`은 굽기에서는 라이트맵 UV로 간접광 반사에 참여하고(UE 주석과 같다) 런타임에는 볼륨 라이트맵 정책을 받는다(11.3·11.4절).

**광원 `lightBakeSettings`**(`LightComponent` — 하늘 광원은 갖지 않는다(14.8.1절), UE `FLightmassLightSettings`·`FLightmassDirectionalLightSettings` — `:2350–2397`):

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `indirectLightingSaturation` | 1 | 간접광 채도(0 = 회색) |
| `useAreaShadowsForStationaryLight` | 거짓 | 7.5절 면적 그림자 |

이미 있는 `indirectLightingIntensity`·`castStaticShadows`·`lightSourceAngle`(광원 — directional 굽기 원뿔도 이 런타임 값을 쓴다. GPU Lightmass와 같다 — `GL/Scene/Lights.cpp:121`. CPU Lightmass의 굽기 전용 각도 1°는 두지 않는다), `castStaticShadow`·`castShadowAsTwoSided`(primitive), `overrideLightMapRes`·`overriddenLightMapRes`(Static 메시)는 그대로 쓴다.

**WorldSettings `lightBakeSettings`**(UE `FLightmassWorldInfoSettings` — `AWorldSettings::LightmassSettings`, `EN/Classes/GameFramework/WorldSettings.h:55–239, 672`). Rocks에는 아직 UE `AWorldSettings`(레벨마다 하나, persistent 레벨 것이 World 설정 — `EN/Classes/Engine/Level.h:1159`, `World.h:2938`)에 해당하는 것이 없다. 다른 자리에 끼워 넣지 않고 **WorldSettings를 정식으로 먼저 구현**하고(선행 단계 WT — 14.1절, [WorldSettings](../WorldSettings/README.ko.md) 개정 1, 결정 IGD14), Ignis는 그 위에 아래 필드 묶음 하나(형 `LightBakeWorldSettings`, EditorOnly — WorldSettings 3.2절)를 더한다:

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `backend` | `Auto` | 3.3절 |
| `quality` | `Medium` | 7.7절 |
| `giSamples`·`stationaryLightShadowSamples`·`volumeLightmapQualityMultiplier` | 0(= 등급 값) | 등급 덮어쓰기 |
| `maxBounces` | 32 | 경로 최대 반사 수(GPU Lightmass는 셰이더 상수 32 — `LightmapPathTracing.usf:124`), 1–32 |
| `environmentColor`·`environmentIntensity` | 검정·1 | 하늘이 없을 때 탈출 광선 색 |
| `volumeLightmapDetailCellSize` | 200 cm | 9.5절 |
| `volumeLightmapMaximumBrickMemoryMiB` | 30 | 넘으면 기하에서 먼 벽돌부터 거둠(10.5·14.18.4절) |
| `packedLightAndShadowMapTextureSize` | 1024 | 9.2절 |
| `compressLightmaps` | 참 | 10.4절 |
| `denoise` | `OnCompletion` | `None`·`OnCompletion`·`DuringInteractivePreview`(10.3절) |
| `denoiser` | `Oidn` | `Oidn`·`FireflyRemover`(10.3절) |
| `seed` | 0 | 표본열 seed(7.3절) |
| `maxRayDistance` | 0(= 장면 경계 대각선) | 광선 길이 상한(8.1.1절) |
| `showProgressBars` | 참 | 미리보기 tile 진행 막대(12.7절, UE `bShowProgressBars`) |
| `realtimeWorkloadFactor`·`nonRealtimeWorkloadFactor` | 1·8 | viewport Realtime 여부별 GPU tile pass 수(12.7절, UE `TilePassesInSlowMode`·`TilePassesInFullSpeedMode`) |
| `cpuMemoryBudgetMiB`·`gpuMemoryBudgetMiB`·`gpuDispatchBudgetMs` | 0·0·50 | 3.7·8.3절 |

### 4.3 하늘

`BakeScene`의 하늘은 RGBA32F cube 하나(한 변 = sky light `cubemapResolution`)와 Static·Stationary 구분이다.

- **SpecifiedCubemap**: 텍스처 빌드 값(쿠킹과 같은 빌드에서 손실 부호화만 뺀 값)을 UE scratch cube 규칙으로 다시 표본한다(14.8.4절 — 하반구 섞기 포함).
- **CapturedScene**: 런타임 capture(렌더러 RS7a·RS7b5c2)가 sky light 위치에서 보는 것을 추출(부모 process)이 CPU로 계산한다(14.12절, 결정 IGD86). CPU-only 굽기는 GPU 래스터에 기대면 안 되기 때문이다(계획 14.10절). UE도 capture에 대기·안개·구름·`SkyDistanceThreshold` 밖의 기하를 넣는다.
  1. **대기·안개**(IG6d1): 렌더러의 CPU 참조 함수(`Renderer/SkyAtmosphere.h`·`Renderer/HeightFog.h`)로 cube texel마다 계산한다.
  2. **먼 기하**(IG6d2): sky light에서 `skyDistanceThreshold`보다 먼 표면을 경로 추적한다(발광 + 직접광 + 간접광, diffuse). Static sky light면 정적 장면만, Stationary면 Mobility와 관계없이 넣는다. 하늘에만 보이는 물체는 라이트맵을 받지 않고, cube를 만든 뒤 장면에서 떼므로 굽기의 가림에도 들지 않는다(IGD87).
  3. **볼륨 구름**(IG6d3): 구름 머티리얼(볼륨 도메인)을 `BakeMaterialEvaluator`로 3D 점에서 평가하고(6.4절) 렌더러 CPU 참조식(`Renderer/VolumetricCloud.h`)으로 ray march한다. 세부는 14.13절이다.
     sky 재질의 표면은 광선이 닿은 점마다 재질을 평가하고 안개와 구름을 덮는다(IG6d4 — 14.14절).
  4. 먼 표면의 specular는 넣지 않는다(굽기는 diffuse만 계산 — 6.2절, 15.2절).
- 하늘 cube에서 중요도 표본용 등면적 맵과 밉 사슬을 만든다(14.10.7절). 하반구를 섞은 cube로 만든다. 두 백엔드가 같은 표를 쓴다.

### 4.4 기하

- 메시마다 굽기에 쓰는 LOD(4.1절 LOD 규칙)의 위치·정점 법선·접선·UV0·라이트맵 UV·정점 색과 section(삼각형 범위·머티리얼 조합 번호)을 한 번 담고, 인스턴스는 변환(3 × 4, double에서 float로 — 장면 원점은 Static 기하 경계 중심으로 옮겨 정밀도를 지킨다)·플래그·라이트맵 할당 번호를 가진다.
- 부품을 붙인 조립 메시는 부품까지 펼친 메시 하나다. 라이트맵 UV는 없다(14.8.9절).
- 스플라인으로 휘는 메시는 컴포넌트의 곡선대로 휜 정점을 따로 담는다(14.8.8절). 같은 에셋에서 나온 다른 모양은 `variant` 번호로 가른다.
- 음수 행렬식 변환은 감김을 뒤집어 앞·뒷면 판정이 맞게 한다.
- CPU는 Embree instancing, GPU는 BLAS(메시) + TLAS(인스턴스)다. 두 쪽 모두 같은 지역 좌표 + 같은 변환이라 hit 위치 계산 순서가 같다.

### 4.5 파일 형식

```
BakeScene 파일 = 헤더 + chunk 목록
헤더: 매직 "RIGB", 형식 판, revision(BLAKE3 256 bit), chunk 테이블(종류·offset·크기·해시)
chunk: Settings | Meshes | Instances | Allocations | MaterialCombos | MaterialSurfaces | Lights | Sky | Volumes | Portals | StationaryChannels
```

- chunk는 zstd로 압축한다(Core 압축 모듈). 각 chunk 해시와 revision을 읽을 때 대조해 다르면 `CorruptData`다.
- 표본점(7.2절)은 파일에 넣지 않는다. worker가 `IgnisCore` 함수로 파일 내용에서 만든다. 같은 코드이므로 두 백엔드가 같은 배열을 받는다.
- **revision** = 정규화한 chunk 내용 전체의 BLAKE3. 파생 값(표본점)과 실행 환경(스레드 수)은 넣지 않는다.

### 4.6 검사

굽기 전에 한 번 돌고, 진단은 메시지 로그에 객체 링크와 함께 남는다. 오류가 하나라도 있으면 굽지 않는다.

| 진단 | 수준 | 조건 |
| --- | --- | --- |
| `IGN001` 굽을 것 없음 | Warning | Static·Stationary 광원·하늘·발광 표면이 모두 없음 |
| `IGN002` 라이트맵 UV 없음 | Warning | 4.1절 라이트맵 조건 미달(5.4절) |
| `IGN003` 라이트맵 UV 겹침·padding 부족 | Warning | 5.6절 검사기 |
| `IGN004` 해상도 범위 밖 | Error | 라이트맵 해상도가 음수이거나 4096 초과(UE `ClampMax` 4096, 5.4절) |
| `IGN005` 머티리얼 미지원 연산 | Error | 6.5절 |
| `IGN006` 중요도 볼륨 없음 | Warning | 볼륨 라이트맵 범위를 Static 기하 경계로 대신함 |
| `IGN007` Stationary 채널 넘침 | Warning | 9.3절 |
| `IGN008` | — | 쓰지 않는다(개정 81에서 없앰). 번호는 비워 둔다 |
| `IGN009` LOD 사이 라이트맵 UV 불일치 | Warning | LOD가 라이트맵을 공유하는데(4.1절) UV가 맞지 않음 |
| `IGN010` 아직 굽지 않는 대상 | Info | Terrain·인스턴스 메시(IG10 전) |
| `IGN011` 광원 함수 무시 | Warning | 7.4.1절 |
| `IGN012` 장면이 GPU 예산 초과 | Info(`Auto`)·Error(`Gpu`) | 8.4절 |
| `IGN013` 무효 texel 많음 | Warning | 덮인 texel의 3/4 넘게 벽 안(10.1절) |
| `IGN014` denoiser 없음 | Error | `denoise`가 켜졌는데 이 빌드에 OIDN이 없음(10.3절) |
| `IGN015` 해상도가 너무 작음 | Warning | 해상도 1–3: 여백 뒤 안쪽이 1 texel 이하라 결과가 거의 상수(5.4절). 굽기는 한다(UE와 같다) |
| `IGN016` GPU 백엔드 조건 미달 | Info(`Auto`)·Error(`Gpu`) | 8.4절 조건 1·3(장치·`rayQuery`·시작 자기 시험) |
| `IGN017` worker 비정상 종료·시간 초과 | Error | 3.6절. 게시하지 않음 |
| `IGN018` 결과 checksum 불일치 | Error | 3.6·12.4절. 게시하지 않음 |
| `IGN019` CPU 메모리 예산 초과 | Error | 3.7절 |
| `IGN020` 버린 표본 | Info·Warning | 7.4절 6단계. 할당과 볼륨마다 따로 센다. 그 표본의 1%를 넘으면 Warning |
| `IGN021` 머티리얼 근사 연산 | Info·Warning | 6.5절. 머티리얼마다 한 번(연산·노드 위치). 런타임 가상 텍스처를 상수로 구우면 Warning이다([VirtualTexture](../VirtualTexture/07-MaterialSampling.ko.md) 7.7절) |
| `IGN022` 투과 층 초과 | Info | 8.1.1절. 8층을 넘어 막힘으로 친 광선 수 |
| `IGN023` 텍스처 원본 없음 | Warning | 6.4절. 쿠킹 데이터(손실 압축)를 풀어 평가함(텍스처 경로) |
| `IGN024` 볼륨 벽돌 거둠 | Warning | 10.5절. 메모리 상한으로 거둔 벽돌 수 |
| `IGN025` 재개 불가 | Info | 12.3절. 단위 파일 헤더와 다른 항목 이름과 함께 그 단위를 다시 굽는다 |
| `IGN026` 굽기 설정 범위 밖 | Error | `LightBakeWorldSettings` 필드 값이 범위 밖(14.8.1절). detail = 필드 번호 |
| `IGN027` 미리 계산한 조명 끔 | Info | WorldSettings `forceNoPrecomputedLighting` — 굽지 않음 |
| `IGN028` 볼륨 형상 없음 | Warning | 볼륨 역할 컴포넌트의 부모가 Shape가 아니거나 형상을 얻지 못함(14.8.2절). 그 볼륨은 쓰지 않음 |
| `IGN029` 하늘 광원 여럿 | Warning | 굽기 키가 가장 작은 하늘 하나만 씀(IGD35). 쓰지 않은 쪽마다 |
| `IGN030` 참조 텍스처 없음 | Error | 하늘 cubemap·IES 텍스처가 비었거나, 형이 다르거나, 읽거나 빌드할 수 없음(14.8.4절) |
| `IGN031` 라이트맵 설정 제약 적용 | Warning | 추출이 메시 라이트맵 좌표 번호·해상도를 제약으로 바꿈(14.7.3절 (3)항 `LightmapSettingAdjusted`). 메시 에셋마다 |
| `IGN032` 메시 원본 없음 | Error | 컴포넌트가 쓰는 메시 패키지를 에디터 집합에서 열 수 없거나 원본 LOD 빌드가 실패함(14.8.4절 "원본 열기"). 메시 에셋마다 |
| `IGN033` 머티리얼 번역 실패 | Error | detail 1 번역 대상 형식 사실 없음, 2 의존 누락, 3 평가기 계약 위반, 4 머티리얼을 열 수 없음·머티리얼 아님, 100 + 번역 오류 코드(14.9.1·14.9.8절). 조합마다 |
| `IGN034` 머티리얼 텍스처 없음 | Error | detail 아래 32 bit: 1 빈 slot, 2 형 다름, 3 열기·빌드 실패, 4 원본·쿠킹 데이터 없음, 5 render target(내용이 실행 중에만 있음). 위 32 bit: 원인 코드(14.9.4절). (텍스처, 조합)마다 |
| `IGN035` 하늘 capture가 비어 있음 | Warning | CapturedScene인데 대기·안개·먼 기하가 모두 없음. 하늘은 검다(하반구 색 제외 — 14.12.4절) |
| `IGN036` 하늘 capture에서 뺀 대상 | Warning | detail 1 문턱 밖에 보이는 다른 종류(스키닝 메시 등), 2 하늘 전용 메시를 열거나 빌드할 수 없음(14.12.5절). 컴포넌트마다 |
| `IGN037` 하늘 환경 여럿 | Warning | detail 1 대기, 2 안개, 3 구름. 굽기 키가 가장 작은 것만 씀. 쓰지 않은 쪽마다(14.12.4절) |
| `IGN038` 하늘의 구름 일부를 뺌 | Warning | detail 1 구름 머티리얼의 도메인이 Volume이 아님(구름 없음), 2 불투명 장면이 구름에 만드는 그림자를 넣지 않음(14.13.8절) |
| `IGN039` 굽기를 시작하지 않음 | Error | 저장하지 않은 Level, 읽기 전용 Level, 다른 곳에서 굽는 Level, 정적 조명을 끈 프로젝트, 굽던 Level이 모두 없어짐(detail로 구분 — `BakeRefusal`, 14.16.1·14.20.9절) |
| `IGN040` 게시 실패 | Error·Warning | Error: Level 하나를 저장하지 못함(asset = Level, detail = 오류 코드). Warning: 저장했지만 옛 텍스처를 지우지 못함(asset = 자료, values 0 = 남은 수 — 14.16.2절) |
| `IGN041` 스트리밍 셀을 알아내지 못함 | Warning | 레벨을 셀로 나누지 못해 셀들이 라이트맵 텍스처를 나눠 쓴다(asset = 주 Level, detail = 오류 코드 — 14.17.3절). 결과의 값은 맞다. 원인은 로그에 있다 |
| `IGN042` 볼륨의 셀을 키움 | Warning | 색인이나 거친 벽돌이 상한을 넘어 셀 크기를 두 배씩 키움. 까닭, 설정한 크기, 쓴 크기(14.18.3절) |
| `IGN043` 주 Level의 볼륨과 맞지 않음 | Warning | detail 1 격자가 달라 게시하지 않음, 2 닿은 벽돌이 달라 이음매가 보일 수 있음, 3 주 Level을 다시 구워 그 Level의 옛 조각을 쓸 수 없음(14.18.8절). Level마다 |
| `IGN044` texel 상태 파일을 쓰지 못함 | Warning | detail은 ErrorCode. 게시는 성공이다(14.19.6절). Level마다 |
| `IGN045` 미리보기를 멈춤 | Warning | detail은 ErrorCode, values 0이 1이면 볼륨만 멈춤. 굽기는 계속한다(14.20.3절) |
| `IGN046` 라이트맵을 원하는 조립 메시 | Warning | 부품을 붙인 메시는 라이트맵을 받지 않고 볼륨 라이트맵을 받는다(14.8.9절). 메시마다 한 번 |
| `IGN047` 나눠 쓰는 인스턴스 표면 | Info | 저장한 인스턴스는 표면을 나눠 쓰는데 머티리얼이 월드 위치처럼 인스턴스마다 다른 값을 읽는다(14.8.11절). 머티리얼마다 한 번 |
