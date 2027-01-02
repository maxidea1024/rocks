# Ignis — 3. 구조

[목차](README.ko.md)

## 3. 구조

### 3.1 흐름

굽기 한 번은 아래 순서다. 1–5는 굽기를 시작한 프로세스(에디터 또는 commandlet)가, 6–8은 자식 프로세스 `IgnisWorker`가, 9는 다시 시작한 프로세스가 한다.

| 순서 | 일 | 입력 | 출력 | 장 |
| --- | --- | --- | --- | --- |
| 1 | 검사 | 편집 World | 진단(오류면 멈춤) | 4.6절 |
| 2 | 추출 | 편집 World(게임 스레드에서 한 번에) | 굽기 인스턴스·광원·하늘·설정 값 | 4장 |
| 3 | 라이트맵 배치 | 메시 빌드 결과의 라이트맵 UV, 인스턴스 해상도 | 라이트맵 할당·atlas 배치 | 5장 |
| 4 | 머티리얼 굽기 | Material IR(`lightBake` 대상) | 표면 데이터 | 6장 |
| 5 | snapshot 기록 | 2–4 결과 | `BakeScene` 파일 + revision | 4.5절 |
| 6 | 계산 | `BakeScene`, 백엔드 | 항별 누적 값(작업 단위마다) | 7·8장 |
| 7 | 후처리 | 누적 값 | 무효 texel 채우기·denoise·여백 뒤 값 | 10장 |
| 8 | 인코딩 | 후처리 값 | 결과 파일(텍스처 원본·볼륨 벽돌·광원 채널) + checksum | 9장 |
| 9 | 게시 | 결과 파일 | `LevelLightingData` 에셋(원자 교체) | 9.6·12.4절 |

UE도 에디터가 장면을 내보내고(`ED/Lightmass/Lightmass.cpp` `FLightmassExporter`) 별도 프로세스가 굽고(`UnrealLightmass.exe`) 에디터가 결과를 받아 적용한다(`ED/StaticLightingSystem/StaticLightingSystem.cpp`). GPU Lightmass는 에디터 프로세스 안에서 돈다. Ignis는 두 백엔드 모두 자식 프로세스에서 돈다(결정 IGD3).

### 3.2 모듈 배치

| 모듈 | 위치 | 하는 일 | 의존 |
| --- | --- | --- | --- |
| `StaticLighting` | `Engine/Source/Runtime/StaticLighting` | 런타임 데이터 타입, `LevelLightingData` 에셋, 쿠킹 형식, CPU 디코딩 | Core, ObjectRuntime, AssetRuntime, Texture, CoreTypeBindings, StaticLightingTypes, ContentHashing(World 없음 — 14.6.1절) |
| `StaticLightingTypes` | `Engine/Source/Runtime/StaticLightingTypes` | 굽기 설정 형 `LightBakeWorldSettings`·enum·범위 검사(14.8.1절 — World와 `StaticLighting`이 함께 쓴다, IGD31) | Core, ObjectRuntime, CoreTypeBindings |
| `StaticLightingWorld` | `Engine/Source/Runtime/StaticLightingWorld` | 등록부(World subsystem — 11.2절), 컴포넌트 굽기 키, 유효성 hook | StaticLighting, World, EngineAssets, ModuleLoader |
| `StaticLightingCook` | `Engine/Source/Developer/StaticLightingCook` | `LevelLightingData` 쿠킹 처리기(프로파일별 HQ·LQ 빼기 — 14.6.9절) | StaticLighting, AssetCooker |
| `IgnisCore` | `Engine/Source/Developer/IgnisCore` | `BakeScene` 형식·읽기·쓰기, 작업 단위·단위 파일, 추정식 공통 정의(RNG·표본열·항 정의), 후처리, 인코딩, 결과 파일 형식, 백엔드 interface | Core, Serialization, Compression, ContentHashing, Task, Progress, StaticLighting |
| `Ignis` | `Engine/Source/Developer/Ignis` | 검사·추출·라이트맵 배치·머티리얼 굽기·worker 실행·게시·stale 판정, commandlet `bake-lighting` 등록 | IgnisCore, StaticLightingTypes, World, WorldIntegration, TextureTools, Mesh, Material, MaterialCompiler, MeshTools, AssetDatabase, Renderer(하늘 capture의 CPU 참조 함수 — 4.3절) |
| `TextureSampling`(IG4d — 구현 전) | `Engine/Source/Developer/TextureSampling` | cube 면 배치와 표본, texel 섞기. 평가기와 worker가 함께 쓴다(14.9.12절) | Core, DeterministicMath |
| `MaterialEvaluation`(IG4d — 구현 전) | `Engine/Source/Developer/MaterialEvaluation` | 머티리얼 IR의 CPU 평가기, 굽기 번역, 텍스처 준비. Ignis와 HLOD가 함께 쓴다(14.9.12절) | MaterialCompiler, MaterialCook, MaterialRuntime, TextureTools, TextureSampling |
| `IgnisCpu` | `Engine/Source/Developer/IgnisCpu` | CPU 백엔드(Embree BVH, Task 병렬) | IgnisCore, Task, Embree(ThirdParty) |
| `IgnisGpu` | `Engine/Source/Developer/IgnisGpu` | GPU 백엔드(가속 구조·compute ray query) | IgnisCore, Graphics, ShaderCore |
| `IgnisRunner` | `Engine/Source/Developer/IgnisRunner` | worker의 본체. `BakeScene`을 읽고 백엔드를 돌려 단위·결과·진단 파일을 쓴다. World와 에디터 모듈에 기대지 않는다(IGD83) | IgnisCore, IgnisCpu, IgnisGpu, Task, Progress, OIDN(ThirdParty) |
| `IgnisWorker` | `Programs/IgnisWorker` | 자식 프로세스 진입점. 명령줄을 읽고 `IgnisRunner`를 부른다 | Launch, IgnisRunner |
| `LightmapUvLayout` | `MeshTools` 안 | 라이트맵 UV 생성(메시 빌드 단계) | MeshTools 기존 의존 |
| Strata 패널 | Strata 에디터 모듈 | Build Lighting 명령·진행·시각화(12장) | Ignis |

- 런타임에 남는 것은 `StaticLightingTypes`·`StaticLighting`·`StaticLightingWorld`뿐이다(엔진 층에는 핵심만 — 굽기 도구는 Developer). 게임 실행 파일은 Ignis를 링크하지 않는다.
- `IgnisCore`는 World·Material을 모른다. worker는 직렬화된 값만 읽는다. 계획 14.10절 "bake worker는 scene 객체 주소가 아니라 immutable 값과 resource lease만 보유한다"를 모듈 경계로 지킨다.
- 셰이더 원본은 `Engine/Shaders/Private/Ignis/`(GPU 백엔드 전용)와 `Engine/Shaders/Private/StaticLighting/`(런타임 표본 — 엔진 셰이더 A14)으로 나눈다.

### 3.3 백엔드 interface

```cpp
namespace rocks::ignis {

enum class BakeBackendKind : uint8 { Cpu = 0, Gpu = 1 };

// 백엔드 하나. IgnisWorker가 만들고 BakeScene 하나를 굽는 동안 쓴다.
class BakeBackend {
public:
    virtual ~BakeBackend() = default;
    virtual BakeBackendKind Kind() const noexcept = 0;
    // 계산이 달라지는 변경마다 올리는 판이다(단위 파일이 담는다).
    virtual uint32 Version() const noexcept = 0;
    // 광원·하늘 테이블과 가속 구조를 만든다. 한 번만 부른다. 굽기 설정은 scene.settings다.
    virtual Result<void> Prepare(const BakeScene& scene, const CancelToken& cancel) noexcept = 0;
    // 작업 단위의 줄 구간에 표본 구간 [firstSample, firstSample + sampleCount)를 더한다(7.7절 수렴
    // 단위). 줄 구간이 겹치지 않으면 여러 스레드가 함께 부를 수 있다(14.10.11절).
    virtual Result<void> Accumulate(BakeRowRange rows, uint32 firstSample, uint32 sampleCount,
                                    BakeUnitData& data, const CancelToken& cancel) noexcept = 0;
};

} // namespace rocks::ignis
```

- 계산 결과는 항별 누적 합과 표본 수다(7.6절). 백엔드는 인코딩·후처리를 하지 않는다. 그래서 후처리 이후는 두 백엔드에서 같은 코드다.
- 백엔드 고르기는 `LightBakeSettings.backend` {`Auto`, `Cpu`, `Gpu`}와 commandlet `--backend`다. `Auto`는 GPU 조건(8.4절)을 만족하면 GPU, 아니면 CPU이고 고른 이유를 Info로 남긴다. `Gpu`를 명시했는데 조건이 안 되면 오류 IGN016으로 멈춘다(조용한 대체 금지).

### 3.4 작업 단위

- **라이트맵 tile**: 라이트맵 할당을 64 × 64 texel tile로 자른다(가장자리 tile은 작다). GPU Lightmass도 tile 단위로 돈다(2.2절).
- **볼륨 벽돌 묶음**: 볼륨 라이트맵 벽돌 64개씩(9.5절).
- **정적 그림자**: 라이트맵 할당 하나와 채널을 가진 모든 Stationary 광원(7.5절). 거리장이 경계에서 최대 100 texel까지 퍼지므로 tile로 나누지 않는다(14.11.4절).
- **그림자 깊이 맵**: Stationary 광원 하나(14.11.10절).
- 작업 단위 ID는 (종류, 할당 번호, tile 번호)로 정하고 기본 순서는 ID 오름차순이다(미리보기 중에는 보이는 할당이 먼저 — 12.7절). 표본 seed는 단위 ID가 아니라 (scene seed, 굽기 키·LOD(9.6절), 할당 안 texel 위치, 표본 번호)에서 만든다(7.3절). 그래서 어떤 순서·어떤 스레드에서 돌아도, 관계없는 메시를 더해 할당 번호가 바뀌어도 같은 표본열이다.
- **단위 파일**: worker는 작업 단위마다 누적 값 파일 하나를 `<결과 폴더>/units/`에 원자로 쓴다. 파일이 `BakeScene` revision(설정 포함)·백엔드·백엔드 판·표본 수를 담으므로 따로 고쳐 쓰는 manifest는 없다(14.10.12절, IGD75). 다시 시작하면 모두 같은 파일만 이어 쓴다(중단·재개, 12.3절).

### 3.5 결정성

| 조건 | 약속 |
| --- | --- |
| 같은 `BakeScene` revision·설정·백엔드·백엔드 판·CPU 구조(x64·Arm64) 또는 장치·드라이버(GPU) | 결과 파일 checksum이 같다 |
| CPU ↔ GPU | 같은 기댓값. texel별 차이가 표본 분산으로 설명된다(13.4절 통계 대조) |
| 중단 뒤 재개 | 한 번에 구운 것과 checksum이 같다(작업 단위 경계에서만 끊기 때문) |

- 누적은 두 백엔드 모두 texel마다 표본 번호 순서로 지속 누적 버퍼에 바로 더한다(8.3.2절). 작업 단위를 스레드에 나누는 방식, GPU 표본 구간 크기, 미리보기 우선순위(12.7절)가 합 순서를 바꾸지 않는다.
- 스레드 수는 결정성 조건이 아니다. 메시 하나의 BVH는 한 스레드가 만들어 모양이 늘 같고, closest hit의 같은 거리 동률은 정해진 규칙으로 고른다(8.2절). 스레드 수 1·4·전체에서 checksum이 같은지 13.10절에서 확인한다.
- denoise(OIDN)는 같은 판·같은 ISA에서 같은 결과다. denoise 판과 ISA 등급을 checksum 입력에 넣는다. tiling 고정값과 스레드 수 조건은 10.3절이다.
- checksum은 엔진 공용 콘텐츠 해시(BLAKE3)다.

### 3.6 프로세스 경계

- 시작하는 쪽이 `BakeScene` 파일과 결과 폴더를 정하고 `IgnisWorker --scene=<파일> --out=<폴더> --backend=<종류>`로 띄운다.
- 진행은 worker가 진행 보고 JSONL로 내고 부모가 `ChildProgressReader`로 읽어 하위 작업으로 붙인다. 취소는 부모가 `ParentControlListener` 줄로 보낸다(진행 보고 10장). worker는 `--parent-control`로 띄운다.
- 진행 중 미리보기(12.7절)도 같은 두 줄을 쓴다: worker → 부모는 진행 JSONL의 확장 사건 `ignis.preview`(스냅샷 묶음 파일의 번호), 부모 → worker는 control 줄의 확장 명령 `ignis.priority`(보이는 할당)와 IG9의 `ignis.viewportRealtime`이다. 장면이 바뀌면 worker를 다시 띄운다(IGD135). 지금 진행 보고는 `cancel`만 알고 모르는 줄을 버리므로, 확장 명령·사건 처리기 등록을 진행 보고 개정으로 넣는다(14.3절 RQ-IG6).
- worker 종료 코드 0과 결과 파일 checksum 대조가 모두 맞아야 게시한다. 비정상 종료·시간 초과(IGN017)·checksum 불일치(IGN018)는 게시하지 않고 원인을 Error로 남긴다(계획 14.10절 "worker crash 뒤 부분 결과를 성공 asset으로 게시하지 않는다").
- 부모가 죽으면 worker는 control 줄이 끊긴 것을 보고 스스로 멈춘다.

### 3.7 메모리 상한

- CPU: BVH + 표면 데이터 + 처리 중인 표본점과 누적 값. 설정 `cpuMemoryBudgetMiB`(기본 0 = 물리 메모리의 절반)를 넘으면 그때의 사용량·더 달라고 한 양·상한을 담은 오류 IGN019를 낸다(14.10.11절).
- GPU: 가속 구조 + 표면 데이터 atlas + tile 누적 버퍼. `gpuMemoryBudgetMiB`(기본 0 = 장치 local 메모리의 절반)를 넘으면 tile을 한 번에 적게 올린다. 그래도 장면 자체(가속 구조 + 표면 데이터)가 안 들어가면 오류다(`Auto`면 CPU로 가고 이유를 Info로 남긴다).
