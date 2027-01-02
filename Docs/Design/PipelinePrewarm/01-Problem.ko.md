# 파이프라인 미리 준비 설계 — 1–3. 문제, 목표와 범위, UE 대응

[목차](README.ko.md)

## 1. 문제

셰이더는 두 번 컴파일된다. 쿠킹 때 HLSL을 DXIL·SPIR-V 같은 중간 코드로 만들고, 실행 때 드라이버가 그 중간 코드를 GPU 기계어로 만든다. 두 번째 컴파일은 대부분 장치 파이프라인을 만드는 호출 안에서 일어나고, 그 호출은 끝날 때까지 돌아오지 않는다.

지금 코드는 이 호출을 그리기 직전에 한다.

| 사실 | 근거 |
|---|---|
| 렌더 lane이 그래프를 구성하다가 `PipelineCache::FindOrCreate`를 부르고, 없으면 그 자리에서 장치 파이프라인을 만든다 | `Renderer/Private/RendererGpu.cpp` `recordMaterialDraws`·`PipelineFor` |
| `FindOrCreate`는 캐시 잠금 `gate_`를 쥔 채 장치 파이프라인을 만든다 | `RenderBase/Private/PipelineCache.cpp` `InsertLocked` |
| D3D12·Vulkan·D3D11·Metal 장치도 장치 잠금 `gate_`를 쥔 채 네이티브 생성 함수를 부른다. 자원 생성과 업로드 기록이 같은 잠금을 쓴다 | `D3D12Graphics/Private/Win64/D3D12Pipeline.cpp` `CreatePipeline`, `VulkanGraphics/Private/VulkanPipeline.cpp`, `D3D11Resources.cpp`, `MetalResources.mm`의 `CreatePipeline` |
| 캐시 조회는 선형 탐색이다 | `PipelineCache::FindLocked` |
| 파이프라인 객체도 만든 목록도 디스크에 남기지 않는다. Vulkan은 빈 `VkPipelineCache`로 시작하고 저장하지 않는다 | `VulkanPipeline.cpp` `vkCreatePipelineCache` |
| UI는 캐시를 거치지 않고 `Device::CreatePipeline`을 바로 부른다 | `UiRender/Private/UiShaderTypes.cpp`, `UiLaneRendererMaterials.cpp` |

두 번째와 세 번째 때문에 **생성만 다른 스레드로 옮기면 해결되지 않는다.** 작업 스레드가 잠금을 쥔 동안 렌더 lane의 캐시 조회와 자원 생성이 함께 멈춘다.

드라이버도 자기 캐시를 디스크에 두므로 두 번째 실행부터는 빠른 경우가 많다. 첫 실행, 드라이버 업데이트 뒤, 셰이더가 바뀐 패치 뒤가 가장 나쁘다. 이 설계의 목표는 그 첫 실행이다.

## 2. 목표와 범위

목표:
1. 새로 나타나는 물체 때문에 렌더 lane이 드라이버 컴파일을 기다리지 않는다.
2. 기다리는 일이 남으면 어느 파이프라인이 얼마나 막았는지 이름과 시간으로 남는다.
3. 화면이 틀리지 않는다. 물체가 일부 pass에서만 빠지는 일(그림자만 있거나 깊이만 있는 물체)이 없다.
4. 미리 준비를 끄면 지금과 같은 그림이 같은 장치 호출 순서로 나온다. 생성이 실패한 경우만 다르다(5.2절).

범위 밖:
- 드라이버가 스스로 하는 뒤늦은 최적화 재컴파일. 배포한 게임에서 끌 수 없다. D3D12의 끄기 모드(`SetBackgroundProcessingMode`)는 개발자 모드 전용이라 측정에만 쓴다.
- 셰이더 쿠킹(HLSL → 중간 코드) 시간. [셰이더 시스템](../ShaderSystem/README.ko.md)의 일이다.
- 콘솔용 기계어 사전 컴파일. 대상 플랫폼이 아니다.
- 광선 추적 파이프라인 상태 객체. 지금 경로는 inline ray query이고 compute 파이프라인이라 이 설계에 든다.

## 3. UE 5.8 방식과 대응

| UE 5.8 | 근거 | Rocks |
|---|---|---|
| 컴포넌트가 로드될 때 쓸 수 있는 PSO를 모아 미리 만든다(`r.PSOPrecaching` 기본 1) | `RHI/Private/PipelineStateCache.cpp:213`, `Engine/Private/Components/PrimitiveComponent.cpp:5407` | 장면 행의 후보 항목에서 모은다(6장) |
| PSO가 준비될 때까지 proxy를 만들지 않는다(기본 1). 2면 대체 머티리얼로 그린다 | `Engine/Private/PSOPrecache.cpp:34–41` | section을 기다리게 한다(7장) |
| 전용 스레드 묶음. 하드웨어 스레드의 75%(올림), 최소 2, BelowNormal | `PipelineStateCache.cpp:373–424` | 같다(5.3절) |
| 전역 compute 셰이더와, 따로 등록한 전역 그래픽스 PSO를 시작 때 만든다(Windows 기본 1) | `Engine/Public/PSOPrecacheSettings.h:36–42`, `Config/Windows/BaseWindowsEngine.ini:26` | 사용 기록 파일(8장) |
| 쓰인 PSO의 기록 파일 기능이 있다. 미리 만들기가 놓친 것을 채운다. 미리 만들기가 켜지면 Vulkan은 이 기능을 기본으로 끄고 D3D12는 남긴다 | `RenderCore/Private/ShaderPipelineCache.cpp`, `VulkanRHI.cpp:463`, `D3D12RHI.cpp:156` | 사용 기록 파일(8장) |
| 20 ms를 넘긴 런타임 생성을 hitch로 센다 | `PipelineStateCache.cpp:196` | 같은 기본값(4장) |
| D3D12 자체 디스크 캐시는 더는 동작하지 않고 기록 파일을 쓰라고 적혀 있다 | `D3D12RHI/Private/Windows/WindowsD3D12PipelineState.cpp:29` | D3D12는 드라이버 캐시에 맡긴다(9장) |
| 지원 backend는 D3D12·Vulkan·OpenGL·Metal이다. D3D11 RHI는 켜지 않는다 | `D3D12RHI.cpp:157`, `VulkanRHI.cpp:462`, `OpenGLDevice.cpp:1139`, `MetalRHI.cpp:624` | D3D11은 측정 뒤에 정한다(10장) |

**UE와 가장 크게 다른 점.** UE는 물체가 장면에 들어가기 전에 컴포넌트 정보로 PSO를 예측한다. 예측 코드가 그리기 코드와 어긋나면 빗나간다. Rocks는 장면 행마다 그리기 항목(`DrawItemKey`)을 미리 만들어 두므로(`Renderer/Private/RenderScene.cpp` `RebuildDrawItems`) 거기서 출발하고, 요청은 그리기와 같은 함수로 만든다(6장). 대신 물체가 장면에 들어온 뒤에야 시작하므로 7장의 기다림이 꼭 필요하고, 로딩 화면이 있으면 8장의 기록이 그 시간을 앞당긴다.

그 밖에 다른 점:
- 기다리는 단위가 UE는 컴포넌트의 proxy, Rocks는 section이다. Polyte로 그리는 인스턴스만 인스턴스 전체다(7.1절).
- 렌더 lane이 기다리는 컴파일의 스레드 우선순위를 올린다(PPD3). UE의 비슷한 기능은 기본이 꺼짐이고, 최우선 요청을 올리는 것이라 조건도 다르다(`PipelineStateCache.cpp:423`).
- 미리 만든 파이프라인을 메모리에 둔다(9장). UE는 NVIDIA와 Qualcomm에서만 두고, 나머지는 만든 뒤 지우고 드라이버 캐시에 기댄다.
