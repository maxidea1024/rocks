# 9. 데이터 포트

## 9.1 개념

데이터 포트(`PlumeDataPort`, UE Data Interface)는 스크립트가 외부 데이터(커브·메시·텍스처·충돌·격자·배열·렌더 타깃·게임 객체)에 접근하는 객체다. 포트는 **함수 목록**을 노출하고, 그래프는 `Plume.Call` 노드로 그 함수를 부른다. 같은 함수가 CPU(VM 외부 함수)와 GPU(HLSL 함수)로 각각 구현된다.

포트는 매개변수처럼 이름공간에 놓인다(`User.MyMesh`, `Emitter.CollisionQuery` 등). 포트 값(설정·참조 객체)은 자산에 저장되고, `User.` 포트는 컴포넌트가 실행 중 바꿀 수 있다.

## 9.2 기반 API

UE `UNiagaraDataInterface`(`NI/Classes/NiagaraDataInterface.h:405–858`) 기능을 다음처럼 나눈다.

```cpp
// 리플렉션 클래스. 포트 설정 필드는 ROCKS_PROPERTY.
class PlumeDataPort : public Object
{
public:
    // --- 정의 ---
    // 함수 서명·대상·갱신은 객체가 아니라 클래스 서술(PlumePortClassDesc — 9.7.3절, PUD243)이다.
    virtual bool Equals(const PlumeDataPort& other) const;               // 같은 설정인가(9.7.1절)
    virtual void DescribeRequirements(PlumePortRequirements& out) const; // 깊이·거리장·장면 텍스처·현재 프레임 채널 등(PU9)

    // --- CPU ---
    virtual size_t InstanceDataSize() const;                              // 0이면 인스턴스 데이터 없음
    virtual Result InitInstanceData(void* data, SystemInstance& owner);
    virtual void DestroyInstanceData(void* data, SystemInstance& owner);
    virtual bool TickBeforeSimulate(void* data, SystemInstance& owner, float deltaSeconds);  // true = 재초기화 요청
    virtual bool TickAfterSimulate(void* data, SystemInstance& owner, float deltaSeconds);
    virtual Result BindVmFunction(const PlumePortFunctionBinding& binding, void* data,
                                  PlumeVmExternalFunction& outFunction) const;

    // --- GPU ---
    virtual void WriteGpuCommonCode(PlumeHlslWriter& out) const;          // 공용 include
    virtual void WriteGpuParameters(const PlumePortGpuContext& context, PlumeHlslWriter& out) const;
    virtual Result WriteGpuFunction(const PlumePortGpuContext& context, const PlumePortFunction& function,
                                    PlumeHlslWriter& out) const;
    virtual PlumePortRenderProxy* CreateRenderProxy() const;              // 렌더 스레드 쪽 자원·매개변수 설정
    virtual size_t RenderThreadDataSize() const;                          // 게임 → 렌더 전달 byte
    virtual void WriteRenderThreadData(void* dst, void* instanceData, const SystemInstance& owner) const;

    // --- 편집기 ---
    virtual void CollectIssues(PlumeIssueList& out) const;                // 설정 오류·고침
    virtual void DrawDebug(PlumePortDebugContext& context) const;         // 디버그 HUD
};
```

- **시그니처**(`PlumePortFunction` — 9.7.2절): 이름, 입력(기본값 포함)·출력, 멤버 함수 여부, 지원 대상(CPU·GPU), 사용 가능한 단계 역할 집합, 버전, 설명. 노드는 함수 판을 저장하고, 서술 판이 오르면 클래스 서술의 갱신 함수(UE `UpgradeFunctionCall`)가 옛 호출을 고친다(9.7.4절, PUD249). CPU 가상 함수 이름·인자는 PU8d 설계가 이 꼴에서 확정한다.
- **렌더 프록시**(UE `FNiagaraDataInterfaceProxy`): `ResetData`·`PreStage`·`PostStage`·`PostSimulate`·반복 원천 질의(원소 수·차원). 반복 원천이 되는 포트(격자 등)는 `IterationSource` interface를 구현한다.
- **반복 원천 이름공간 HLSL**: 격자 포트는 단계 안에서 `StackContext.` 속성처럼 셀 값을 읽고 쓰는 HLSL을 생성할 수 있다(UE `GenerateIterationSourceNamespaceReadAttributesHLSL`).
- **틱 그룹 요구**: 다른 객체 데이터를 읽는 포트(스켈레탈 메시 등)는 그 객체 tick 뒤에 돌도록 선행 tick 그룹을 낸다(UE `CalculateTickGroup`).
- **이미터 의존**: 다른 이미터 데이터를 읽으면 `CollectEmitterDependencies`로 알린다(8.3절 위상 정렬).
- **노출 변수**: 포트가 매개변수처럼 값을 내놓을 수 있다(UE `GetExposedVariables` — 예: 렌더 타깃 크기).

## 9.3 포트 구현 규칙

- 포트는 **CPU와 GPU 결과가 같은 의미**여야 한다. 시험은 같은 입력으로 두 경로 결과를 비교한다(22.2절).
- 무거운 자료(메시 삼각형 샘플링 표, 커브 LUT)는 쿠킹 때 굽는다. 실행 중 굽기는 편집기 미리보기만.
- 게임 객체 참조는 약한 참조(`WeakObjectRef`)다. 대상이 사라지면 포트는 "없음" 상태로 정의된 기본값을 돌려주고 디버그 HUD에 표시한다.
- 스레드: CPU 외부 함수는 worker에서 병렬로 불린다. 인스턴스 데이터는 tick에서만 바뀌고 실행 중엔 읽기 전용이다.

## 9.4 목록

UE 5.8 DI를 모두 대응한다. **등급**은 단계 배치다: A = PU8(첫 묶음, CPU 기본 효과에 필요 — PU8에서는 CPU 함수만 golden으로 확인하고, 같은 포트의 GPU 함수는 PU9에서 붙여 CPU·GPU 일치로 확인), B = PU9–PU11(GPU 전용 포트·격자·게임 연결, `PlatformSetPort`는 PU12), C = PU15(나머지). "선행"은 Rocks 쪽에 먼저 있어야 할 기능이다.

| Plume 포트 | UE | 대상 | 등급 | 선행 |
|---|---|---|---|---|
| `CurvePort`(float) | Curve | CPU·GPU | A | CurveData(완료) — LUT 굽기 |
| `VectorCurvePort`·`Vector2CurvePort`·`Vector4CurvePort` | VectorCurve·Vector2DCurve·Vector4Curve | CPU·GPU | A | 같음 |
| `ColorCurvePort` | ColorCurve | CPU·GPU | A | 같음 |
| `CurlNoisePort` | CurlNoise | CPU·GPU | A | — |
| `ArrayPort` 12종(float·float2·float3·float4·position·color·quat·matrix·int32·uint8·bool·ID) | Array*(mesh 배열은 아래 `ArrayMeshPort`) | CPU·GPU(읽기·쓰기) | A | — |
| `ArrayIntDistributionPort` | ArrayDistributionInt | CPU·GPU | B | — |
| `CameraPort` | Camera | CPU·GPU | A | Renderer view 정보 |
| `EmitterPropertiesPort` | EmitterProperties | CPU·GPU | A | — (Programmable 경계) |
| `SpriteRendererInfoPort`·`MeshRendererInfoPort` | SpriteRendererInfo·MeshRendererInfo | CPU·GPU | A | — |
| `StaticMeshPort` | StaticMesh | CPU·GPU | A | Mesh(정적 메시) — 삼각형·정점·소켓 샘플 표 굽기 |
| `SkeletalMeshPort` | SkeletalMesh | CPU·GPU | A | Animation(skinning 결과 접근 — RS12 skinned 메시) |
| `CollisionQueryPort` | CollisionQuery | CPU(물리 질의)·GPU(깊이·거리장) | A | Physics 질의, Renderer 깊이 버퍼·거리장 |
| `ParticleReadPort` | ParticleRead | CPU·GPU | A | 영속 ID |
| `ExportPort` | Export | CPU·GPU → 게임 콜백 | A | — |
| `TexturePort`·`CubeTexturePort`·`Texture2DArrayPort`·`VolumeTexturePort` | Texture·CubeTexture·2DArrayTexture·VolumeTexture | GPU(CPU는 미지원 — UE와 같음) | B(PU9) | Texture |
| `RenderTarget2DPort`·`RenderTarget2DArrayPort`·`RenderTargetCubePort`·`RenderTargetVolumePort`·`IntRenderTarget2DPort` | RenderTarget* | CPU·GPU(`CanExecuteOnTarget` 참 — CPU에서는 크기·형식 질의와 매개변수 전달, 텍셀 읽기·쓰기는 GPU) | B | 렌더 타깃 자산 |
| `Grid2DPort`·`Grid2DReaderPort` | Grid2DCollection·Reader | GPU | B | 시뮬레이션 단계 |
| `Grid3DPort`·`Grid3DReaderPort` | Grid3DCollection·Reader | GPU | B | 같음 |
| `NeighborGrid3DPort` | NeighborGrid3D | GPU | B | 같음 |
| `NeighborQueryPort` | NeighborQuery | GPU | B | 같음(정렬 기반 이웃 질의) |
| `RasterGrid3DPort` | RasterizationGrid3D | GPU | B | 같음 |
| `SimpleCounterPort` | SimpleCounter | CPU·GPU | B | — |
| `MemoryBufferPort` | MemoryBuffer | CPU·GPU | B | — |
| `ChannelReadPort`·`ChannelWritePort` | DataChannelRead·Write | CPU·GPU | B | 효과 채널(12.4절) |
| `SplinePort` | Spline | CPU·GPU | B | Spline 컴포넌트(CM 목록) |
| `PhysicsAssetPort` | PhysicsAsset | GPU | B | PhysicsAssets |
| `RigidMeshCollisionPort` | RigidMeshCollisionQuery | GPU | B | Physics 몸체 목록 |
| `SocketReaderPort` | SocketReader | CPU·GPU | B | 컴포넌트 소켓 |
| `ActorComponentPort` | ActorComponent | CPU·GPU | B | 컴포넌트 변환 |
| `PropertyReaderPort` | UObjectPropertyReader | CPU·GPU | B | 리플렉션 필드 읽기 |
| `PropertyInterfacePort` | PropertyInterface | CPU·GPU | C | 리플렉션 |
| `ConsoleVariablePort` | ConsoleVariable | CPU·GPU | B | CVarSystem |
| `PlatformSetPort` | PlatformSet | CPU·GPU | B | `PlatformFilter` |
| `OcclusionPort` | Occlusion | GPU | B | 깊이 버퍼 |
| `SceneBufferPort` | GBuffer | GPU | B | Renderer 장면 텍스처(Forward에선 깊이·색만 — 없는 버퍼 함수는 컴파일 오류) |
| `VectorFieldPort` | VectorField | CPU·GPU | C(PU15 — PUD516) | 벡터장 자산(FGA 임포트 — PU15에서 `PlumeVectorField` 자산 추가, 포트도 함께) |
| `DebugDrawPort` | DebugDraw | CPU·GPU | A | 디버그 그리기(RS13) |
| `StaticMeshIndirectPort` | StaticMeshIndirect | GPU | C | GPU scene 메시 |
| `ArrayMeshPort` | ArrayMesh | CPU·GPU | C | — |
| `DynamicMeshPort` | DynamicMesh | CPU·GPU | C | 동적 메시(CR37) |
| `TerrainPort` | Landscape | GPU(UE와 같음 — `NiagaraDataInterfaceLandscape.h:62`) | C | 지형(CM18) |
| `AudioSpectrumPort`·`AudioOscilloscopePort` | AudioSpectrum·Oscilloscope | CPU·GPU | C | Audio submix 분석 |
| `AudioPlayerPort` | AudioPlayer | CPU | C | Audio 재생 |
| `DataTablePort` | DataTable | CPU·GPU | C | 데이터 표 자산(PUO8) |
| `VirtualTextureSamplePort`·`VirtualTexturePort` | VirtualTexture·VirtualTextureSample | GPU | C | runtime virtual texture(계획 후속) |
| `SparseVolumeTexturePort` | SparseVolumeTexture | GPU | C | sparse volume(후속) |
| `VolumeCachePort` | VolumeCache | GPU | C | OpenVDB(1.4절 후속) |
| `SceneCapture2DPort` | SceneCapture2D | GPU | C | scene capture 컴포넌트 |
| `AsyncGpuTracePort` | AsyncGpuTrace | GPU | C | 레이 트레이싱 장면 |
| `RecordingReaderPort` | SimCacheReader | CPU·GPU | C | 기록(13장) |
| `MaterialInstancePort`·`MaterialCollectionPort` | MaterialInstanceDynamic·MaterialParameterCollection | CPU | C | 머티리얼 런타임 매개변수 |
| 물·머리카락·Chaos 포트 | Water(1)·HairStrands(3)·ChaosNiagara(3) | — | 후속 | 각 기능 모듈이 생길 때 그 모듈이 포트를 제공 |
| — | MRQ | — | 제외 | 1.4절 |

**등급 A 묶음만으로 되는 것**: 기본 모듈 라이브러리(19장)의 CPU 효과 전부(커브 기반 색·크기, 메시 표면 생성, 충돌 반사, 카메라 거리 규모).

## 9.5 외부 포트 추가

게임·플러그인 모듈이 자기 포트를 등록할 수 있다(UE `ExampleCustomDataInterface` 대응). 등록은 리플렉션 클래스 + 모듈 시작 시 `RegisterPlumeEngineModulePort`다(엔진 모듈 포트와 같은 길 — 모듈 시작에는 `TypeRegistry`가 없어 `PlumePortRegistry::Register(types, …)`는 시험·도구 길이다, 개정 198). 포트 함수 이름 충돌은 등록 오류다. 시험 묶음에 예제 포트 하나를 두어 외부 등록 경로를 확인한다(22.2절). 예제 포트는 UE 예제 플러그인과 같은 `MousePositionPort`(마우스 위치를 CPU·GPU 함수로 노출 — UE `ExampleCustomDataInterface/…/NiagaraDataInterfaceMousePosition.h`)이고, 엔진 포트 목록이 아니라 Samples 플러그인 `Engine/Plugins/Samples/PlumeMousePositionSample`에 둔다(개정 198 — 9.23.4절, PUD414).

## 세부 절

- [9.6 PU8 세부 단계](09-DataPorts/09.6-Pu8Stages.ko.md)
- [9.7 PU8a 포트 기반](09-DataPorts/09.7-Pu8aPortFoundation.ko.md)
- [9.8 PU8b 포트 컴파일](09-DataPorts/09.8-Pu8bPortCompile.ko.md)
- [9.9 PU8c 포트 근원 풀이·포트 객체 쿠킹](09-DataPorts/09.9-Pu8cPortCook.ko.md)
- [9.10 PU8d 포트 실행](09-DataPorts/09.10-Pu8dPortRuntime.ko.md)
- [9.11 PU8e 커브 포트](09-DataPorts/09.11-Pu8eCurvePorts.ko.md)
- [9.12 PU8f 데이터만 쓰는 포트](09-DataPorts/09.12-Pu8fDataPorts.ko.md)
- [9.13 PU8f2 배열 포트](09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md)
- [9.14 PU8f3 렌더러 정보 포트](09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md)
- [9.15 PU8f4 Export 포트](09-DataPorts/09.15-Pu8f4ExportPort.ko.md)
- [9.16 PU8f5 ParticleRead 포트](09-DataPorts/09.16-Pu8f5ParticleRead.ko.md)
- [9.17 PU8g 엔진 객체 포트](09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md)
- [9.18 PU8g1 Camera 포트](09-DataPorts/09.18-Pu8g1CameraPort.ko.md)
- [9.19 PU8g2 DebugDraw 포트](09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md)
- [9.20 PU8g3 StaticMesh 포트](09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md)
  - [9.20.7 VM 함수 의미](09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md)
  - [9.20.8 면적 가중 표본 표](09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md)
  - [9.20.9 UV 찾기](09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md)
  - [9.20.10–9.20.14 편집기·컴포넌트 API·변환기·시험·결정](09-DataPorts/09.20.10-Pu8g3EditorTestsDecisions.ko.md)
- [9.21 PU8g4 SkeletalMesh 포트](09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md)
  - [9.21.6 VM 함수 의미](09-DataPorts/09.21.6-Pu8g4SkeletalMeshFunctions.ko.md)
  - [9.21.7 기반: 스킨 LOD 정점 창·표본 정보·CPU skinning](09-DataPorts/09.21.7-Pu8g4Foundation.ko.md)
  - [9.21.8 UV 찾기](09-DataPorts/09.21.8-Pu8g4UvMapping.ko.md)
  - [9.21.9–9.21.13 편집기·컴포넌트 API·변환기·시험·결정](09-DataPorts/09.21.9-Pu8g4EditorTestsDecisions.ko.md)
  - [9.21.14 엔진 원본 라이브러리(PU8g4f)](09-DataPorts/09.21.14-Pu8g4fEngineSourceLibrary.ko.md)
- [9.22 PU8g5 CollisionQuery 포트](09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md)
- [9.23 PU8h 외부 포트 예제·포트 문제 수집·PU8 완료 확인](09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md)
