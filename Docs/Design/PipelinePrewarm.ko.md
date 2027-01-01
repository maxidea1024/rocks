# 파이프라인 미리 준비(PipelinePrewarm) 설계

기준일: 2027-01-01, 개정 3(PPW2 구현). PPW1과 PPW2를 구현했다(실제 GPU 실행은 묶음 빌드에서 한다). 구현은 렌더 세션이 맡는다.

처음 그리는 파이프라인을 드라이버가 컴파일하는 동안 프레임이 멈추는 문제를 없앤다. [RenderBase 9.7절](RenderBase/09-ShaderRuntime.ko.md)이 후속으로 남긴 `PipelinePrewarm`, 사용 기록 파일, 드라이버 캐시 연계를 이 문서가 정한다.

- Rocks 근거: `origin/feature/engine-runtime` 4737e787eb. 경로는 `Engine/Source/Runtime/` 기준이고, `Task/`와 `Platform/`은 `Core/Source/Runtime/` 아래다.
- UE 근거: UE 5.8.4 로컬 클론 f45729c0b6f0. 경로는 `Engine/Source/Runtime/` 기준이다.
- 결정은 PPD, 단계는 PPW, 정할 것은 PPO로 적는다.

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
- 셰이더 쿠킹(HLSL → 중간 코드) 시간. [셰이더 시스템](ShaderSystem/README.ko.md)의 일이다.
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

## 4. 측정(PPW1)

먼저 잰다. 뒤 단계의 효과는 이 숫자로만 판정한다.

만들기마다 다음을 남긴다.
- 원인: `Missed`(요청한 적이 없어 lane이 만듦), `Late`(요청했지만 lane이 필요할 때까지 끝나지 않음), `Prewarm`(미리 만듦). `Missed`는 모으기의 빈틈이고 `Late`는 시간이 모자란 것이다. 고칠 곳이 달라 나누어 센다. PPW3 전에는 모두 `Missed`다.
- 드라이버 시간과, 렌더 lane이 막힌 시간. 둘은 다르다. `Late`는 드라이버 시간의 일부만 기다린다. 드라이버 시간에는 장치 셰이더의 첫 생성도 넣는다. D3D11과 Vulkan은 그 호출에서도 일을 한다.
- 셰이더 타입 이름, 머티리얼 묶음 id, 정점 입력 타입, 퍼뮤테이션.

### 4.1 기록하는 자리(PPD9)

기록은 `PipelineCreationLog`(RenderBase) 하나에 모은다. `EngineRenderResources`가 갖고, 자기가 여는 셰이더 집합에 `ShaderSetDesc::pipelineLog`로 건다. 파이프라인을 만드는 코드는 모두 셰이더 집합을 들고 있으므로 `ShaderSet::PipelineLog()`에서 찾는다.
- 캐시마다 통계를 두지 않는다. 캐시 주인이 넷이고(장면 lane, 도우미 작업, 텍스처 미리보기, Sandbox 화면) UI는 캐시가 없어서, 캐시에 두면 합계를 아무도 모른다.
- 기록이 걸리지 않은 집합(시험이 직접 연 집합)은 재지 않는다. 시간도 읽지 않는다.

재는 것은 `PipelineCreationTimer`다. 쓰는 곳은 셋이다: `PipelineCache`의 그래픽·compute `FindOrCreate`, `CreateUiPipeline`, UI 머티리얼 파이프라인. 적중은 재지 않는다. 캐시는 잠금을 놓은 뒤에 기록한다.

Metal 장치 안의 화면 형식 변형(`MetalResources.mm` `PipelineStateFor`, `MetalFrame.mm` `CopyPipelineFor`)은 셰이더 집합을 거치지 않아 잡히지 않는다. Mac 빌드를 확인할 수 있을 때 PPW8에서 넣는다.

### 4.2 통계와 경고

| 값 | 뜻 |
|---|---|
| `created[원인]`, `failed` | 만든 수와 실패한 수. 캐시는 거절된 것을 기억하므로(5.2절) 한 번만 센다 |
| `driverNanoseconds`, `driverNanosecondsMax` | 드라이버 시간의 합과 최댓값 |
| `blockedNanoseconds`, `blockedNanosecondsMax` | 렌더 lane이 막힌 시간의 합과 최댓값 |
| `hitches` | 한도를 넘게 막힌 수 |
| `creatingFrames`, `creatingFrameNanoseconds` | 파이프라인을 만든 프레임의 수와 lane 시간 합 |
| `creatingBlockedNanoseconds` | 그 프레임들 안에서 막힌 시간 합 |
| `quietFrames`, `quietFrameNanoseconds` | 만들지 않은 프레임의 수와 lane 시간 합 |

- 렌더 lane이 `render.pipeline.hitch_threshold_ms`(기본 20) 이상 막히면 `hitches`를 늘리고 Warning을 남긴다. 처음 8번은 모두, 그 뒤로는 60번에 한 번 적는다(RenderBase 5.7절 느린 프레임 진단과 같은 규칙). 0이면 경고하지 않는다.
- 가장 느린 20개는 기록 전체를 남긴다. 드라이버 시간이 긴 것이 앞이다. 실패한 만들기도 넣는다. 이름은 사본이다. 집합이 바뀌면 라이브러리의 이름이 사라진다.
- 모든 시간은 ns다(잰 값).

### 4.3 프레임 시간

lane 렌더러(`SceneLaneRenderer`, `UiLaneRenderer`, 미리보기, Sandbox 화면)는 프레임을 그리는 동안 `PipelineCreationFrame`을 연다. 같은 프레임 번호의 시간은 더하고, 다음 번호가 오면 앞 프레임을 닫아 위 표의 만든 프레임이나 조용한 프레임에 넣는다.

드라이버가 컴파일을 첫 그리기까지 미루면 생성 호출은 짧고 첫 사용이 길다(10장 D3D11). 지금은 만든 프레임이 곧 처음 쓴 프레임이므로 다음 둘을 견주면 드러난다.
- 만든 프레임의 평균에서 막힌 시간을 뺀 값: `(creatingFrameNanoseconds - creatingBlockedNanoseconds) / creatingFrames`
- 조용한 프레임의 평균: `quietFrameNanoseconds / quietFrames`

새 물체를 올리는 비용도 앞의 값에 들어가므로, 차이가 크면 같은 장면을 D3D12와 견준다. 미리 만든 파이프라인의 첫 사용 프레임은 PPW3에서 따로 센다.

프레임 밖에서 만든 것(lane 시작, 도우미 작업)은 프레임 번호 0으로 적고 프레임 통계에 넣지 않는다.

### 4.4 보고

- `EngineRenderResources::Retire`는 만든 것이 있으면 Info 한 줄로 합계를 남긴다.
- `render.pipeline.report`를 켜면 렌더 lane이 다음 프레임에 합계, 4.3절의 두 평균, 가장 느린 20개를 한 번 적는다. 껐다가 켜면 다시 적는다. 명령이 아니라 변수인 까닭: 기록은 렌더 lane에 있고, 설정은 이미 프레임 꾸러미로 그곳에 간다. 전역 목록을 두지 않아도 된다.

### 4.5 기준 측정

기준 측정은 드라이버 캐시를 비운 상태와 채운 상태를 나누어 한다. 비우는 방법과 장치는 측정 기록에 적는다. D3D12는 개발자 모드의 `ShaderCacheControl`로 비울 수 있다. 드라이버 캐시를 비우지 못한 측정은 "첫 실행"이라고 부르지 않는다.

## 5. 잠금 밖 컴파일과 컴파일 큐(PPW2·PPW3)

### 5.1 장치: 준비, 컴파일, 게시

`Device::CreatePipeline`·`CreateComputePipeline`의 뜻과 결과는 그대로다. 안에서 세 단계로 나눈다.

| 단계 | 장치 잠금 | 하는 일 |
|---|---|---|
| 준비 | 쥔다 | 검사, 셰이더 찾기와 붙잡기, slot 풀기, root signature·render pass 찾기. Vulkan의 set layout은 드라이버 컴파일이 없어 여기서 만든다 |
| 컴파일 | **놓는다** | 네이티브 생성 함수들. backend마다 하나 이상이다. 준비에서 찾지 못한 root signature와 shader module 만들기도 여기서 한다 |
| 게시 | 쥔다 | 파이프라인 테이블에 넣기, 실패 문구 |

잠금은 `Graphics/PipelineCompileScope.h`가 놓고 다시 쥔다. 컴파일 단계에서 만든 root signature는 게시 때 다시 찾는다. 다른 스레드가 먼저 넣었으면 그것을 쓰고 자기 것은 버린다.

지켜야 할 것:
- **셰이더 코드의 수명(PPD1).** `DeviceShaderTable::Retire`는 코드를 바로 지우고, 테이블이 커지면 원소 주소도 바뀐다. 잠금을 놓고 `DeviceShaderCode*`를 쓰면 해제된 메모리를 읽는다. 테이블은 `SharedPtr<const DeviceShaderCode>`를 담고, 준비 단계가 `DeviceShaderTable::Share`로 사본을 잡아 컴파일이 끝날 때까지 둔다.
- **네이티브 객체의 수명.** root signature는 `ComRef` 사본으로, Vulkan layout은 record가 소유한 값으로 잡는다. render pass 캐시는 장치가 사는 동안 지우지 않는다(지우는 경로가 없는 것을 확인했다).
- **실패 문구.** `LastError()`는 장치 하나에 하나다. 작업 스레드의 실패가 렌더 lane의 문구를 덮지 않게, 작업 스레드 경로는 문구를 호출자가 준 `PipelineFailure`(오류 코드와 고정 길이 영어 문구)에 쓰고 `LastError()`를 건드리지 않는다. 작업 스레드가 생기는 PPW3에서 나눈다. PPW2까지는 모든 실패가 잠금을 다시 쥔 뒤 `LastError()`에 적힌다.
- **회수는 소유 스레드에서만 한다.** D3D12의 `Retire(PipelineHandle)`은 소유 스레드가 아니면 아무 말 없이 돌아온다(`D3D12Resources.cpp`). 작업 스레드가 부르면 파이프라인이 샌다.
- **장치 소멸.** 컴파일 중인 호출이 있으면 장치를 지울 수 없다. 5.4절의 종료 순서가 보장하고, 장치 소멸자는 진행 수가 0인지 단언한다.

같은 규칙을 D3D12·Vulkan·D3D11에 적용했다. Metal은 PPW8에서 한다. OpenGL ES는 소유 스레드에서만 만들 수 있으므로(`concurrentResourceCreation` 거짓) 스레드 규칙을 바꾸지 않는다. 확장으로 완료를 물으려면 링크 시작과 완료 확인을 나누어야 한다(PPW8). 지금은 링크 직후 `GL_LINK_STATUS`를 물어 끝날 때까지 기다린다(`GlesDevice.cpp`).

### 5.2 캐시 항목의 상태와 키

**키는 코드 내용으로 만든다(PPD7).** 집합의 epoch와 항목 번호가 키에 들어가면, 머티리얼 하나를 컴파일해 `Project` 집합이 바뀔 때 모든 파이프라인을 다시 만든다. 그래서 둘 대신 `ShaderLibraryView::CodeHash`를 쓴다. 이 hash는 바인딩 배치까지 담은 값 전체의 것이라 배치가 다른 셰이더가 한 키로 묶이지 않는다.
- 머티리얼의 묶음 id는 내용 hash다(`ShaderCore/ShaderLibrary.h` `MaterialShaderBundleId`). 바뀌지 않은 머티리얼은 새 집합에서도 코드가 같으므로 파이프라인이 그대로 적중한다.
- UI 렌더러가 이미 같은 규칙을 쓴다(`UiLaneRendererMaterials.cpp` `ReplaceProjectShaders`). 파이프라인은 장치 셰이더를 붙잡지 않으므로 옛 집합이 사라져도 유효하다.

항목은 상태를 갖는다.

| 상태 | 뜻 | 렌더 lane이 `FindOrCreate`로 만나면 |
|---|---|---|
| `Queued` | 큐에서 기다린다 | 큐에서 빼 와 그 자리에서 만든다(`Late`) |
| `Compiling` | 어느 스레드가 만드는 중이다 | 끝나기를 기다린다(`Late`) |
| `Ready` | 파이프라인이 있다 | 돌려준다 |
| `Failed` | 만들기가 실패했다 | 담아 둔 오류를 돌려준다. 다시 만들지 않는다 |

- **항목은 요청 내용을 소유한다.** `PipelineDesc`의 정점 배치는 `Span`이고 slot 이름은 `StringView`다. 부르는 쪽 스택과 기록 파일 버퍼를 가리키므로, 큐에 넣기 전에 attribute·stream·이름을 항목 안에 복사한다. 항목은 하나씩 할당해 테이블이 커져도 주소가 바뀌지 않는다.
- **실패를 기억한다.** 담지 않으면 매 프레임 드라이버를 다시 부른다. 셰이더 코드가 바뀌면 키가 달라져 저절로 다시 만든다. `render.pipeline_prewarm.retry_failed` 명령도 실패 항목을 지운다. 메모리 부족, 장치 손실, 아직 준비되지 않은 집합은 `Failed`로 남기지 않는다. 만드는 동안 집합이 회수되면 실패의 까닭을 믿을 수 없으므로 `Destroyed`로 돌려주고 기억하지 않는다.
- 같은 키는 한 번만 만든다. 잠금은 상태를 바꿀 때만 쥐고 드라이버 호출 동안 놓는다.
- 조회는 키 hash의 `HashMap`이 하고, hash가 같으면 키 byte를 비교한다.
- **회수한 집합은 전부터 쓰던 것만 쓴다.** `ShaderSet::Retire` 뒤에도, 캐시에서 그 집합을 놓기 전에는(`ReplaceSet`·`RetireSet`) 그 집합으로 쓰던 항목을 돌려준다. 새 집합으로 옮기지 못한 렌더러가 이미 만든 파이프라인으로 계속 그리기 위해서다. 새로 만들거나 다른 집합이 만든 항목에 붙지는 않고 `Destroyed`를 돌려준다. 기다리다 깨어난 쪽도 같은 규칙이다.
- **쓰는 집합을 항목마다 적는다.** 코드가 같으면 집합이 여럿이어도 항목은 하나다. 항목은 (VS 집합, PS 집합)의 epoch 쌍을 목록으로 갖고, 목록이 비면 회수한다.
- **lease는 컴파일이 끝날 때까지만 잡는다.** `Queued`·`Compiling` 항목이 두 집합의 lease를 쥐므로 `ShaderSetSlot::CollectRetired`가 그 집합을 먼저 파괴하지 않는다. `Ready`가 되면 놓는다.
- **셰이더 교체.** `ReplaceSet(옛 집합, 새 집합)`을 부른다. 옛 집합의 코드를 쓴 항목 가운데 새 집합에 같은 코드가 있는 것은 남긴다. 새 집합이 없으면 `RetireSet`으로 모두 회수한다. 나머지는 상태에 따라 다르다. `Queued`는 지우고, `Ready`는 회수하고, `Compiling`은 버림으로 표시만 하고 기다리지 않는다. 버린 항목이 끝나면 렌더 lane이 다음 프레임 경계에서 핸들을 회수한다(PPW3의 `Collect`). PPW2까지는 쓰는 집합이 없는 `Ready`로 남아, 다음 `ReplaceSet`·`RetireSet`·`Clear`가 회수하거나 같은 코드의 집합이 다시 쓴다. `Size()`는 이런 항목을 세지 않는다.
- **새 집합을 연 뒤에 교체한다.** 렌더러는 새 엔진 집합의 셰이더를 모두 찾은 다음 `ReplaceSet`을 부른다. 먼저 부르면 여는 데 실패했을 때 계속 쓸 집합의 파이프라인까지 회수된다. 그래서 장면 렌더러가 있는 호스트는 `EngineRenderResources::ApplyShaderUpdates`에 장면 캐시를 넘기지 않고, `RendererLaneScenes::FollowShaders`가 연 뒤에 회수하게 한다(Renderer 23.10절).
- **`Clear`와 소멸자**는 자기 항목을 큐에서 먼저 빼고, 이미 컴파일 중인 자기 항목만 기다린다. 다른 캐시의 일은 기다리지 않는다.
- 장치 셰이더의 첫 사용 생성도 컴파일하는 스레드에서 한다. `ShaderSet`의 그 경로는 여러 스레드에서 안전하다. 캐시가 잠금 없이 상태를 보므로 `ShaderSet::State()`는 원자값이다.

PPW3에서 더할 함수(이름은 구현 때 조정할 수 있다):

```cpp
// 미리 만들기를 요청한다. 이미 있으면 아무것도 하지 않는다. 기다리지 않는다.
Result<void> Request(const GraphicsPipelineRequest& request, PipelinePriority priority) noexcept;

// 만들지 않고 상태만 본다. 요청한 적이 없으면 Missing이다.
PipelineReadiness Readiness(const GraphicsPipelineRequest& request) const noexcept;

// 프레임 경계에서 렌더 lane이 부른다. 버린 핸들을 회수하고 끝난 요청의 세대를 돌려준다.
uint64 Collect() noexcept;
```

compute 판도 같다. `FindOrCreate`의 뜻은 바뀌지 않는다. 돌아오면 파이프라인이 있거나 오류다.

### 5.3 컴파일 큐

`PipelineCompiler`는 장치마다 하나이고 `EngineRenderResources`가 갖는다. 장면·UI·도우미 캐시가 함께 쓴다. 캐시에 컴파일러를 주지 않으면(시험·도구) `Request`는 `Unsupported`이고 나머지는 지금과 같다.

- **전용 스레드를 쓴다(PPD2).** `WorkerScheduler`는 우선순위가 없고 받은 순서대로 실행한다(`Task/WorkerScheduler.h`). 긴 컴파일이 worker를 모두 차지하면 컬링과 그래프 기록의 `ParallelFor`는 도울 worker를 얻지 못해 호출 스레드 혼자 돌고, 큐의 다른 작업은 그 뒤에서 기다린다.
- 수는 하드웨어 스레드의 75%(올림), 최소 2, 우선순위는 `BelowNormal`이다. UE 기본값과 같다. `render.pipeline_prewarm.threads`로 바꾼다(0이면 자동).
- 우선순위는 셋이다. `Required`(지금 기다리는 물체가 있다), `Normal`(기록 파일), `Low`(보기 모드·에디터 pass). 같은 우선순위는 받은 순서다.
- **우선순위 역전(PPD3).** `BelowNormal` 스레드가 잠금을 쥔 채 선점되면, 렌더 lane은 `SetPipeline`처럼 장치 잠금을 쓰는 모든 호출에서 멈춘다. 그래서 스레드는 **네이티브 생성 호출 동안만** `BelowNormal`이고, 큐·캐시·장치 잠금을 쥐는 구간은 `Normal`이다.
- 렌더 lane이 컴파일 중인 항목을 기다리면 그 스레드를 `Normal`로 올린다. 항목마다 기다리는 수를 세고, 그 항목이 끝나면 스레드가 스스로 되돌린다. 다음 항목으로 넘어간 스레드는 올리지 않는다. `Platform/Thread.h`에는 실행 중인 스레드의 우선순위를 바꾸는 함수가 없으므로 먼저 더한다. 올리지 못하는 OS에서는 그대로 기다린다.
- 할당 실패로 요청을 넣지 못하면 그 항목을 기다리는 section은 없는 것으로 보고 그릴 때 만든다. 화면은 맞고 `Missed`로 센다.
- 전용 서버는 캐시도 컴파일러도 만들지 않는다.

캐시는 여럿이고 컴파일러 하나를 함께 쓴다. UI의 캐시는 PPW6에서 생긴다.

| 캐시 | 주인 | 셰이더 교체 때 |
|---|---|---|
| 장면 | `SceneLaneRenderer` | `RendererGpu::ReplaceEngineShaders`·`ReplaceProjectShaders`가 `ReplaceSet`을 부른다 |
| 엔진 도우미 | `EngineRenderResources`(`UtilityPipelines`) | `ReplaceSet`을 부른다 |
| UI, 에디터 텍스처 미리보기 | 각 lane 렌더러 | 같다. 미리보기의 `Clear`도 바꾼다 |

### 5.4 종료와 장치 손실

순서는 새 요청 닫기 → 큐 비우기 → 진행 중인 컴파일 기다리기 → 캐시 `Clear` → 컴파일러 스레드 Join → 장치 소멸이다. 드라이버 호출은 중단할 수 없으므로 종료가 컴파일 하나만큼 늦어질 수 있다. 장치 손실이면 진행 중인 호출은 실패로 끝나고, 새 장치는 새 캐시와 새 컴파일러로 시작한다.

## 6. 장면에서 모으기(PPW4)

### 6.1 그리기와 같은 함수로 요청을 만든다(PPD4)

미리 만든 키가 그릴 때의 키와 한 byte라도 다르면 쓸모가 없다. 그래서 요청을 만드는 코드를 하나만 둔다. `recordMaterialDraws`에 섞여 있는 셰이더 고르기(`ChooseMaterialPassShaders`), 정점 배치(`BuildMaterialVertexLayout`), 고정 상태(`SetMaterialPassState`)를 순수 함수 하나로 뺀다.

`DrawItemKey`만으로는 키가 정해지지 않는다. 나머지는 묶음을 만들 때(`InstanceBatches.cpp`) 행에서 붙는다. 이 값을 변형으로 묶어 넘긴다.

```cpp
// view와 pass가 정하는 값이다. 물체와 무관하다.
struct MaterialPassConfig { /* pass, gbuffer, attached, layered, prepass, viewSamples, 형식들 … */ };

// 행이 정하는 값이다. 묶음 만들기와 모으기가 같은 함수로 얻는다.
struct MaterialDrawVariant {
    graphics::CullMode cull;            // 양면 그림자·뒷면 그리기·거울상 인스턴스를 반영한 값
    DeformedMeshInput vertexInput;      // 정적·skin·morph·cloth·spline·입자
    StaticLightingKind staticLighting;  // 없음·라이트맵·볼륨
    RenderStencilMask customStencilMask;
    bool virtualTextureFeedback;
};

Result<GraphicsPipelineRequest> BuildMaterialPipelineRequest(
    const MaterialPassConfig& config, const DrawItemKey& item, const MaterialDrawVariant& variant,
    MaterialGpu& material, const RenderMesh* mesh, MaterialVertexLayout& layout) noexcept;
```

- **한 행이 변형을 여럿 가질 수 있다.** 거울상과 보통 인스턴스가 섞인 행은 cull이 둘이다.
- **대체 그리기는 섞인 조합이다.** 엔진 기본 머티리얼로 바꿔 그릴 때 셰이더는 기본 머티리얼의 것이고 고정 상태는 원래 머티리얼의 것인 경로가 있다(`RendererGpu.cpp` `recordMaterialDraws`의 `passState.material`). 모으기도 두 머티리얼을 따로 받는다.
- **중복은 완성된 캐시 키로 없앤다.** 몇 칸만 골라 비교하면 블렌드나 스텐실이 다른 요청이 하나로 합쳐진다. 물체마다 키를 만드는 비용이 크면 (메시 배치, 머티리얼, 변형, pass 설정)을 앞 단계 필터로 쓴다.

위치 전용 pass(`PipelineFor`, `VertexInputPositionPipelineFor`), 지형(`TerrainMaterialPipelineFor`), Polyte(`RecordPolyteBinDraw`·`RendererPolyteListPass.cpp`)도 같은 방식으로 각자의 요청 함수를 하나씩 갖는다.

항목이 없는 그리기 전용 pass는 다른 항목에서 나온다.

| pass | 나오는 곳 |
|---|---|
| `VoxelMaterial`, `RadiaCardCapture`, `LightmapDensity` | `BasePass` 항목 |
| `TranslucentShadowDepth`, `TranslucencyVolumeMark` | `Translucent` 항목 |
| `EditorSelection` | `HitProxy`·`HitProxyTranslucent` 항목 |
| `RuntimeVirtualTexture` | 가상 텍스처에 그리는 행의 section |

### 6.2 pass 설정 모으기

pass 설정은 셋에서 정해진다.

1. **view 설정과 장치 능력.** 렌더 경로, MSAA, prepass, 다층 저장, 굴절, 그림자, custom depth.
2. **장면의 상태.** 볼륨 라이트맵이 켜졌는가. 이 값이 바뀌어도 그리기 항목은 다시 만들어지지 않으므로 설정 쪽에 둔다.
3. **화면의 내용.** GBuffer D·E는 그 view에 보이는 묶음과 지형이 쓰는지를 보고 켠다(`RendererGBuffer.cpp` `ViewNeedsGBufferD`·`ViewNeedsGBufferE`). prepass도 가상 텍스처 피드백 때문에 켜질 수 있다.

3번 때문에 라이트맵 물체 하나가 화면에 들어오면 **다른 물체의** base pass 파이프라인까지 모두 바뀐다. 그래서 목록은 지금 화면이 아니라 **장면에 있는 행으로 만들 수 있는 조합 전부**다. D를 쓰는 행이 장면에 있으면 켬과 끔을 모두 넣고, 없으면 끔만 넣는다. base pass는 많아야 세 배(없음, D, D와 E)다. 실제 수는 PPW4에서 재서 적는다.

그리기 코드도 이 목록에서 자기 설정을 찾아 쓴다. 목록에 없는 설정으로 그리려 하면 Development에서 Error를 남기고 센다.

### 6.3 후보 항목과 그릴 항목을 나눈다(PPD8)

지금 `RebuildDrawItems`는 기다리는 section의 항목을 만들지 않는다. 그대로 두면 기다리는 물체가 무엇을 요청해야 하는지 알 수 없고, 기다리는 동안 설정이 바뀌면 새 요청이 나오지 않아 끝없이 기다린다.

- **후보 항목:** 머티리얼이 준비됐다고 보고 만든 항목이다. 머티리얼의 셰이더가 정해지면 바로 만든다. 텍스처를 기다리는 중에도 만들어, 텍스처와 파이프라인을 함께 기다린다.
- **그릴 항목:** 지금의 항목이다. 후보 가운데 판정이 `Own`이나 `EngineDefault`인 section의 것이다.

모으기와 재판정은 후보에서만 한다. 후보를 따로 저장할지 같은 배열에 표시를 둘지는 구현이 정한다.

모으는 때는 셋이다.
- 행의 후보가 다시 만들어졌을 때(추가, 머티리얼·메시 교체): 그 행만.
- pass 설정 목록에 새 설정이 생겼을 때: 모든 행을 새 설정으로만.
- 셰이더 집합이 바뀌었을 때: 모든 행. 코드가 같으면 적중하므로 실제 컴파일은 바뀐 것뿐이다.

모으기 비용은 PPW1 통계에 함께 넣는다. 보기 모드와 에디터 pass(`Wireframe`·`HitProxy`·`HitProxyTranslucent`·`EditorSelection`·`LightmapDensity`)는 `Low`로 요청하고 물체를 기다리게 하지 않는다. Shipping에서는 요청하지 않는다.

### 6.4 section을 거치지 않는 머티리얼 그리기

머티리얼로 그리지만 section 판정을 거치지 않는 경로다. 경로마다 정한다. "기다려서 만든다"는 lane이 멈춘다는 뜻이고, 드물고 수가 적어 받아들인다.

| 경로 | 모으는 때 | 준비 전 |
|---|---|---|
| 입자(`ParticleDrawTable`) | 효과의 그리기가 등록될 때 | 그 묶음을 모든 pass에서 뺀다 |
| 데칼(`RendererDecals`) | 데칼 추가·머티리얼 교체 | 그 데칼을 모든 단계에서 뺀다 |
| 지형 | 지형 추가·머티리얼 교체 | 엔진 기본 머티리얼로 그린다. 땅은 비우지 않는다 |
| 지형 풀 지도(`RendererTerrainGrass`) | 요청이 들어올 때 | 요청을 다음 프레임으로 미룬다 |
| render target 그리기(`RendererTargetDraws`) | 요청이 들어올 때 | 요청을 다음 프레임으로 미룬다. 순서는 지킨다 |
| 후처리 머티리얼(`RendererPostMaterials`) | view 설정에 나타날 때 | 그 효과를 뺀다. capture는 미룬다 |
| 광원 함수(`RendererLightFunctionAtlas`) | 광원 추가·머티리얼 교체 | 기다려서 만든다. 함수 없는 광원이 번쩍이면 안 된다 |
| 볼륨 구름(`RendererVolumetricCloud`) | 구름 추가·머티리얼 교체 | 기다려서 만든다 |
| 이종 볼륨(`RendererHeterogeneousVolume`) | 볼륨 추가·머티리얼 교체 | 그 볼륨을 뺀다 |
| 광선 적중(`RendererGpuRayHit`) | 광선 장면에 든 머티리얼이 바뀔 때 | 지금의 `NotReady` 길 |
| 가상 텍스처 페이지(`RuntimeVirtualTextureDraws`) | 6.1절 표 | 페이지를 미루고 다시 굽는다. 지금은 section 판정도 보지 않으므로 함께 고친다 |

## 7. 준비 전 정책(PPW5)

### 7.1 section 단위로 정한다(PPD5)

그리기 하나씩 건너뛰면 안 된다. depth prepass는 그렸는데 base pass를 건너뛰면 뒤 물체가 가려진 검은 구멍이 남고, 그림자만 남는 물체도 생긴다.

이미 section 단위 판정이 있다. 텍스처가 아직 없으면 `SectionMaterialChoice::Wait`이고 그 section은 모든 pass에서 빠진다. 파이프라인도 같은 자리에 넣는다. `RenderMaterialReason::PipelinesPending`을 더하고, section이 쓸 **필수** 파이프라인이 모두 끝날 때까지 다음 가운데 하나를 한다. 필수는 6.3절의 `Low`가 아닌 것이다.

| `render.pipeline_prewarm.unready` | 하는 일 |
|---|---|
| `Wait`(기본) | 그 section을 그리지 않는다. UE 기본과 같다 |
| `EngineDefault` | 엔진 기본 머티리얼로 그린다. 그것도 준비 전이면 `Wait`이다 |
| `Block` | 지금처럼 기다려서 만든다 |

**이 정책은 처음 나타나는 물체에만 쓴다.** 한 번 그려진 section은 `PipelinesPending`으로 돌아가지 않는다. 그 경우는 7.2절이다.

**판정하는 자리.** 머티리얼 적용과 후보 만들기 뒤, view 묶음을 만들기 앞이다. 둘 다 `ApplyFrame` 안에 있고, 파이프라인 캐시는 그 뒤의 `AddScenePasses`에만 전달된다(`RendererLaneScenes.cpp`). `RendererMaterialContext::bundleProvision`처럼 `RendererGpu`가 답하는 함수 하나를 문맥에 더해 캐시에 닿게 한다. 그래서 이번 프레임의 view 설정 목록도 `ApplyFrame` 앞에서 정한다.

**새 설정을 만드는 물체.** GBuffer D를 쓰는 첫 물체처럼 6.2절 3번의 새 조합을 장면에 들여오는 행은, 자기 파이프라인만이 아니라 **다른 행들이 그 조합으로 그릴 파이프라인까지** 끝나야 나타난다. 기다리는 행은 묶음에 없으므로 그동안 화면은 옛 조합으로 그려진다. 먼저 나타나면 다른 물체가 모두 `Missed`나 `Late`가 된다.

**Polyte.** 지금은 section 하나가 빠지면 인스턴스 전체를 Polyte로 그리지 못한다. 그대로 두면 하나가 기다리는 동안 다른 section이 보통 메시 경로로 그려지고, 그 경로의 파이프라인까지 필요해진다. Polyte로 그릴 수 있는 인스턴스는 하나라도 기다리면 전체가 기다린다.

기다리는 이유가 파이프라인이면 지금의 section마다 남기는 Info 로그를 쓰지 않는다. 프레임마다 수만 모아 통계에 넣는다.

기다리던 행만 다시 판정한다. `Collect`의 세대가 오르지 않았으면 그것도 하지 않는다.

**실패.** 필수 파이프라인이 하나라도 실패하면 그 section 전체를 엔진 기본 머티리얼로 바꾸고 Error를 한 번 남긴다. 실패한 그리기만 빼면 깊이만 남는 검은 구멍이 생긴다. 기본 머티리얼의 파이프라인도 실패하면 section을 모든 pass에서 뺀다. 어느 쪽이든 기다림은 끝난다. 반투명처럼 기본 머티리얼로 바꿀 수 없는 section은 지금의 대체 규칙을 따른다.

엔진 기본 머티리얼의 파이프라인은 장면을 열 때 가장 먼저 `Required`로 요청하고, 새 정점 입력이 처음 나타나면 그 조합도 함께 요청한다.

### 7.2 이미 보이는 물체는 사라지지 않는다(PPD6)

| 바뀐 것 | 하는 일 |
|---|---|
| 메시·LOD·머티리얼 배정 | 아래 "인스턴스 교체" |
| 같은 머티리얼 id의 내용(에디터 편집) | 새 파이프라인이 끝날 때까지 엔진 기본 머티리얼로 그린다. 셰이더 컴파일 중(`Compiling`)과 이어지는 같은 모습이다. 옛 항목으로 새 머티리얼을 그리지 않는다 |
| 셰이더 집합 | 코드가 같은 것은 그대로 적중한다. 엔진 셰이더처럼 코드가 바뀐 것은 모두 `Required`로 넣고 그 프레임에서 기다린다. 개발 중에만 있는 일이다 |
| 그래픽스 옵션, 볼륨 라이트맵 켜짐, 화면에 바로 나오는 새 view(분할 화면) | 새 설정의 파이프라인을 모두 `Required`로 넣고 그 프레임에서 기다린다. 멈춤은 한 번이고 여러 스레드가 나누어 만든다(PPO1) |
| capture·썸네일 view | 그 view의 설정이 모두 끝날 때까지 **찍기를 미룬다**. 다른 화면의 물체는 건드리지 않는다. 썸네일은 `EditorFramework/Private/Thumbnails`의 준비 단계에 조건을 더한다 |

**인스턴스 교체.** 게임은 새 id를 더하고 옛 id를 같은 packet에서 뺀다(`RenderSceneSubsystem.cpp` `RestartPrimitive`). 렌더러는 두 id의 관계를 모르므로 새 행이 기다리면 물체가 사라진다.
1. `RenderInstanceAdd`에 `replaces`(대신하는 옛 id)를 더한다.
2. 렌더러는 새 행이 준비될 때까지 옛 행을 그리고 새 행을 모든 pass에서 뺀다. 준비된 프레임에 둘을 바꾼다. 두 행을 함께 그리거나 둘 다 빼는 프레임은 없다.
3. 렌더러가 바꾼 id를 게임에 알린다. 게임은 그때 옛 id를 뺀다. 행 번호가 id의 slot 번호이므로 렌더러가 제거를 혼자 미루면 재사용된 slot과 부딪힌다.
4. 기다리는 동안 게임은 변환과 pose를 두 id에 모두 보낸다.

LOD만 바뀌면 정점 입력과 머티리얼이 대개 같아 같은 프레임에 준비가 끝난다. 이 경우 지금과 순서가 같아야 한다.

### 7.3 캐시된 그림을 갱신한다

물체가 늦게 나타나면 그 물체 없이 만들어 둔 결과가 남는다. 행의 판정이 `PipelinesPending`에서 풀리면 `MaterialRevision`과 `ShapeFrame`을 올린다. 정적 그림자 캐시의 서명이 이 둘을 본다(`ShadowCasterLists.cpp`). VoxelConeTracing의 행 추적, path tracing 누적, GPU Scene·광선 장면도 같은 신호로 갱신되는지 단계마다 시험한다.

반사·하늘 캡처의 시작 판정은 이미 `WaitingSections()`가 0이기를 기다리고(`Renderer.cpp`), Radia 카드는 `HasWaitingSections`인 행을 미룬다(`RadiaScene.cpp`). 새 이유도 이 수에 들어가야 한다. `captureDrawsPending`은 메시 버퍼와 지형이 덜 준비된 때만 켜지므로 이 일을 하지 못한다.

물체가 계속 들어오는 장면은 기다리는 수가 0이 되지 않아 capture를 끝내 못 찍을 수 있다. 파이프라인 대기는 **찍으려 한 때 있던 행만** 기다리고, 그 뒤에 들어온 행은 세지 않는다. 여섯 면을 나누어 찍는 동안 그 행이 다시 기다리게 되면 처음부터 다시 찍는다.

### 7.4 다시 그리기와 진행 상황

Realtime이 꺼진 에디터 viewport는 바뀐 것이 있을 때만 그린다. 파이프라인이 끝난 것도 다시 그릴 이유다.
- `CollectViewsToRedraw`가 `PipelinesPending` section이나 6.4절에서 미룬 것이 있는 장면의 view를 넣는다. 풀린 프레임에 한 번 더 그린다.
- `ShellSceneConnection::HasPendingWork`가 남은 `Required` 요청을 일로 센다.

`SceneLaneRenderer::PipelineProgress()`가 기다리는 section 수와 남은 `Required` 요청 수를 돌려준다. 아무 스레드에서나 부른다. 로딩 화면과 월드 스트리밍은 이 값이 0이 될 때까지 화면 전환을 미룰 수 있다. 상한 시간은 쓰는 쪽이 정한다. 엔진이 스스로 게임을 멈추지 않는다.

## 8. 사용 기록 파일(PPW6)

장면에서 모을 수 없는 것이 둘 있다. 후처리·조명 같은 엔진 pass(렌더러에 `FindOrCreate`를 부르는 곳이 116곳 있다. 머티리얼 그리기도 포함한 수다)와, 아직 로드하지 않은 물체다. 한 번 쓴 파이프라인을 적어 두고 다음 실행 시작 때 만든다.

### 8.1 내용

epoch와 handle은 실행마다 바뀌므로 적지 않는다. 항목 하나는 다음이다.
- 셰이더마다: 라이브러리 종류(엔진·Project), 묶음 id, 타입 이름 hash, 정점 입력 타입, 퍼뮤테이션, 중간 코드의 내용 hash(`ContentHash`)
- 어느 캐시의 것인가(장면·도우미·UI)
- 고정 상태 전체와 slot 이름 표(`PipelineCache`의 키와 같은 내용)

파일 헤더에는 형식 버전, 셰이더 형식 id, 내용 hash(BLAKE3)를 둔다. 읽을 때 hash가 틀리면 `CorruptData`로 파일 전체를 버리고 Warning을 하나 남긴다. 셰이더가 없거나 코드 hash가 다른 항목은 그 항목만 건너뛴다. 패치 뒤에도 바뀌지 않은 셰이더의 기록은 계속 쓴다.

### 8.2 두 파일

| 파일 | 만드는 때 | 쓰는 때 |
|---|---|---|
| 배포 기록 | 자동 플레이나 시험 실행을 `render.pipeline_prewarm.record`로 돌려 모으고 쿠킹이 게임과 함께 묶는다 | 첫 실행의 시작 |
| 사용자 기록 | 실행 중에 새로 쓴 것을 `Saved`에 남긴다. 임시 파일에 쓰고 이름을 바꾼다 | 다음 실행의 시작 |

첫 실행의 멈춤을 줄이는 것은 배포 기록이다. 사용자 기록만으로는 첫 실행이 나아지지 않는다.

사용자 기록의 항목 수에는 상한을 둔다(`render.pipeline_prewarm.record_max_entries`, 기본 8192). 넘으면 가장 오래 쓰지 않은 것부터 버린다.

### 8.3 시작

셰이더 집합이 열린 뒤 두 파일의 항목을 적힌 캐시에 `Normal`로 요청한다. 한 번에 `render.pipeline_prewarm.max_unused`개까지, 최근에 쓴 것부터다. 그보다 많이 요청하면 쓰기 전에 회수되어 시작할 때 쓴 CPU 시간만 버린다. 첫 프레임은 기다리지 않는다. 엔진 pass가 필요한데 아직이면 5.2절대로 lane이 만들거나 기다린다. 엔진 pass는 건너뛰지 않는다.

UI는 `PipelineCache`로 옮겨야 기록과 큐를 쓸 수 있다. UI의 실패 기억과 대체 그리기 규칙은 그대로 둔다.

## 9. 드라이버 캐시(PPW7)

- **Vulkan.** `VkPipelineCache` 내용을 저장하고 다음 실행에 넘긴다. 우리 파일의 헤더에 제조사·장치 id, 드라이버 버전, `pipelineCacheUUID`, 내용 hash를 적고 하나라도 다르면 버린다. 손상된 내용을 드라이버에 넘기지 않는다.
- **D3D12.** 파이프라인 라이브러리를 두지 않는다. 드라이버와 런타임이 이미 캐시하고, UE도 자체 디스크 캐시를 쓰지 않는다(3장).
- **Metal.** 시스템 캐시에 맡긴다. `MTLBinaryArchive`는 Mac 측정 뒤에 정한다.
- **메모리.** 미리 만들고 아무도 쓰지 않은 파이프라인은 `render.pipeline_prewarm.max_unused`(기본 2000)까지 둔다. 숫자는 UE의 `r.PSOPrecache.KeepInMemoryGraphicsMaxNum`에서 가져왔지만 UE는 이 상한을 기본으로 쓰지 않는다. PPW7에서 메모리를 재서 다시 정한다. 넘으면 오래된 것부터 회수한다. 다음은 세지도 회수하지도 않는다.
  - 살아 있는 행이 필수로 여기는 것. 행이 항목의 사용 수를 올리고, 행이 사라지거나 후보가 바뀌면 내린다. 화면 밖 물체의 것을 회수하면 시야에 들어올 때 lane이 멈춘다.
  - 한 번이라도 `FindOrCreate`가 돌려준 것. 렌더러가 handle을 따로 갖고 있을 수 있다.

## 10. backend별 규칙

| backend | 미리 만들기 | 비고 |
|---|---|---|
| D3D12 | 컴파일 스레드 | 기준 구현 |
| Vulkan | 컴파일 스레드 | 여러 스레드가 `VkPipelineCache` 하나를 함께 써도 사양상 안전하다. 드라이버 안 잠금이 병목이면 스레드마다 하나씩 두고 저장할 때 합친다. 합칠 때 대상 캐시는 밖에서 잠가야 한다. 측정으로 정한다 |
| Metal | 컴파일 스레드 | 장치 안의 화면 형식 변형(4장)도 요청할 때 함께 만든다. Mac 빌드가 확인될 때까지 구현만 하고 "확인 안 됨"으로 적는다 |
| D3D11 | PPW1 측정 뒤 결정 | 그리기 전까지 상태가 모두 정해지지 않아, 객체를 만들어도 컴파일이 끝났다고 볼 수 없다. 실제로 미루는지는 문서로 확인하지 못했으므로 첫 사용 프레임 시간(4장)으로 잰다. UE도 켜지 않는다 |
| OpenGL ES | 렌더 lane에서 나누어 | 프레임마다 `render.pipeline_prewarm.lane_budget_ms`(기본 2)까지만 만든다. 하나가 예산을 넘는 것은 막지 못한다. `KHR_parallel_shader_compile`이 있으면 완료를 물어보며 진행한다 |

## 11. 설정

| 이름 | 기본 | 뜻 |
|---|---|---|
| `render.pipeline_prewarm` | 켬 | 끄면 요청·기다림·기록을 모두 하지 않는다 |
| `render.pipeline_prewarm.unready` | `Wait` | 7.1절 |
| `render.pipeline_prewarm.threads` | 0 | 0이면 자동(5.3절) |
| `render.pipeline_prewarm.max_unused` | 2000 | 9장 |
| `render.pipeline_prewarm.record` | 켬(Development) | 사용자 기록 남기기. Shipping 기본값은 PPO2 |
| `render.pipeline_prewarm.record_max_entries` | 8192 | 8.2절 |
| `render.pipeline_prewarm.lane_budget_ms` | 2 | OpenGL ES |
| `render.pipeline_prewarm.retry_failed` | 명령 | 실패로 기억한 항목을 지운다(5.2절) |
| `render.pipeline.hitch_threshold_ms` | 20 | 4.2절 |
| `render.pipeline.report` | 끔 | 켜면 지금까지의 기록을 한 번 적는다(4.4절) |

## 12. 단계와 완료 기준

| 단계 | 내용 | 완료 기준 | 선행 |
|---|---|---|---|
| PPW1 | 측정(4장) | 데모 장면의 만들기 수, 막힌 시간 합·최댓값, 가장 느린 20개를 기록한다 | 없음 |
| PPW2 | 잠금 밖 컴파일(5.1절), 코드 hash 키와 `HashMap` 조회, 실패 기억(5.2절) | 컴파일을 gate로 막아 둔 동안 다른 스레드의 자원 생성과 다른 키의 조회가 끝난다. 같은 키 동시 요청에 장치 생성이 한 번이다. 머티리얼 하나를 바꾼 집합 교체에서 나머지 파이프라인을 다시 만들지 않는다 | 없음 |
| PPW3 | 컴파일 큐(5.3·5.4절) | 큐·우선순위·교체·종료·장치 손실 시험 | PPW2 |
| PPW4 | 장면에서 모으기(6장) | 데모 장면에서 section을 거치는 머티리얼 그리기의 `Missed`가 0이다. 6.4절 경로는 경로마다 수를 적는다 | PPW3 |
| PPW5 | 준비 전 정책(7장) | 물체를 늘리는 장면에서 section을 거치는 그리기 때문에 lane이 막힌 시간이 0이다. 일부 pass만 그려진 프레임도, 보이던 물체가 빠진 프레임도 없다 | PPW4 |
| PPW6 | 기록 파일과 UI 이동(8장) | 배포 기록을 넣은 첫 실행에서 엔진 pass의 `Missed`가 기록에 없는 것뿐이다 | PPW3 |
| PPW7 | 드라이버 캐시와 메모리 상한(9장) | Vulkan 재실행의 생성 시간 합이 준다. 상한이 지켜진다 | PPW3 |
| PPW8 | OpenGL ES·Metal·D3D11(10장) | backend마다 측정과 결론을 적는다 | PPW5 |

PPW2 없이 PPW3을 켜지 않는다. PPW4와 PPW5 사이에는 요청만 하고 기다림은 `Block`으로 둔다. 엔진 pass의 멈춤은 PPW6까지 남으므로 그 전에는 "끊김을 없앴다"고 적지 않는다.

## 13. 시험

시간에 기대지 않는다. 컴파일 시작과 끝을 gate로 막고 푼다. `RecordingDevice`에 생성 호출을 막는 hook을 더한다.

- 측정(PPW1): 원인과 시간의 합·최댓값, 이름·묶음·퍼뮤테이션, 적중은 재지 않음, 실패, 느린 20개의 차례와 넘침, 경고 수(처음 8번, 60번마다, 0이면 없음), 프레임 나누기(같은 번호 더하기, 만든·조용한 프레임, 프레임 밖), 집합이 사라진 뒤의 이름, 기록 없는 집합. 시각은 시험이 준 값을 쓴다
- 캐시(PPW2): 교체 때 코드가 같은 것만 남음(VS·PS를 따로 봄), 집합을 함께 쓰는 항목, 실패 기억과 기억하지 않는 오류, 같은 키 동시 요청에 장치 생성 한 번, 만드는 중과 기다리는 중의 교체·회수·실패·`Clear`, 할당 실패마다 새는 것이 없음, 회수한 집합이 쓰던 것만 돌려줌, 거듭 적중해도 할당이 늘지 않음, 렌더러의 엔진·Project 집합 교체와 여는 데 실패한 교체. 컴파일을 gate로 막고 본다
- 캐시(PPW3): 상태 전이 전부, 같은 키 경쟁, `Queued`를 lane이 가져감, `Compiling`을 기다림, 실패를 기억하고 코드가 바뀌면 다시 만듦, 할당 실패
- 수명: 컴파일 중 `ShaderSet::Retire`·`ReplaceSet`·`Clear`·종료. 요청한 쪽의 정점 배치와 이름 버퍼를 덮어쓴 뒤에도 결과가 같음. 캐시 하나를 닫아도 다른 캐시의 요청은 끝남
- 잠금: 작업 스레드가 컴파일에 갇힌 동안 lane의 `SetPipeline`과 자원 생성이 끝난다
- 키 일치: 모든 `MeshPass`에 대해 설정과 변형(거울상, 양면 그림자, stencil mask, 정점 입력, 정적 조명, 대체 머티리얼)의 조합에서 모은 키와 그릴 때의 키가 같다
- 화면의 내용: GBuffer D·E를 쓰는 첫 물체는 다른 물체의 새 조합까지 끝난 프레임에 나타나고, 그 프레임의 `Missed`와 `Late`가 0이다
- 정책: 필수 하나만 늦으면 section이 모든 pass에서 빠진다. 하나가 실패하면 section 전체가 기본 머티리얼이다. 기다리는 동안 설정이 바뀌어도 기다림이 끝난다
- 보이던 물체: 7.2절 표의 행마다 물체가 빠지거나 두 번 그려진 프레임이 없다
- 캐시된 그림: 기다리던 물체가 나타난 뒤의 그림자·voxel·capture가 처음부터 준비된 장면과 같다. Realtime이 꺼진 viewport도 입력 없이 물체를 보인다
- 음성 대조: 모으기에서 변형 칸 하나를 일부러 빼면 키 일치 시험이 실패한다
- 기록: 왕복, 손상, 다른 버전, 없는 셰이더, 코드가 바뀐 셰이더, 상한
- 끔: `render.pipeline_prewarm`을 끄면 장치 호출 열이 지금과 같다
- 실제 장치(PPW2): Sandbox self-test `RunPipelineCompileChecks`가 네 스레드에서 같은 파이프라인을 캐시로 한 번, 장치로 직접 한 번 만든다
- 실제 장치: Sandbox self-test에서 D3D12·Vulkan을 켬과 끔으로 돌려, 준비가 끝난 뒤의 화면이 같다

## 14. 정해야 할 것

| ID | 내용 | 권장 |
|---|---|---|
| PPO1 | 그래픽스 옵션을 바꿀 때 멈춰서 만들지, 준비될 때까지 옛 설정으로 그릴지 | 멈춰서 만든다(7.2절). 옛 설정을 함께 유지하면 두 벌의 장면 자원이 필요하다 |
| PPO2 | Shipping에서 사용자 기록을 남길지 | 남긴다. 개인 정보가 없고 크기 상한이 있다 |
| PPO3 | 배포 기록을 모을 자동 플레이 경로 | 게임마다 다르므로 엔진은 모으기와 묶기만 제공한다 |
| PPO4 | 엔진 pass를 기록 파일 대신 기능마다 등록한 모으기 함수로 요청할지 | 기록 파일로 시작한다. 116곳을 모두 고치지 않아도 되고, 빠진 것이 `Missed`로 드러난다 |

## 15. 다른 문서 개정

구현하는 세션이 해당 단계와 함께 고친다. 이 문서를 쓴 세션은 고치지 않았다.

| 문서 | 고칠 곳 |
|---|---|
| RenderBase | 2장 용어표와 10장의 "후속" 표시, 5.4절·`Device.h` 스레드 모델(잠금 밖 컴파일), 9.7절(항목 상태와 키. 디스크 키를 SHA-256이라고 적은 곳은 지금의 `ContentHash`로), 14장(후속 행), 17장 M2, 18.3절 RR15 |
| Renderer | 22.3절(후보 항목), section 판정의 `PipelinesPending`, 요청 함수, `RenderInstanceAdd::replaces` |
| MaterialSystem | 12장 "PSO 미리 준비", 16절 MRB6(목록을 넘기지 않고 그리기 항목에서 모은다) |
| VulkanGraphics·OpenGLESGraphics | 파이프라인 캐시 저장, lane 나누어 만들기 |

## 16. 개정 기록

- 개정 3(2027-01-01): PPW2를 구현하며 정한 것을 5.1·5.2절과 13장에 적었다. 쓰는 집합의 목록, 기억하지 않는 오류, 기다린 뒤의 재검사, 버린 항목의 회수, 회수한 집합의 적중, 새 집합을 연 뒤의 교체다. Metal의 잠금은 PPW8, 작업 스레드의 실패 문구는 PPW3으로 나눴다. RenderBase 9.7·9.8절과 4.4절을 함께 고쳤다(개정 127).
- 개정 2(2027-01-01): PPW1의 세부를 4.1–4.5절에 정했다. 기록을 캐시가 아니라 셰이더 집합에 걸어 UI까지 한곳에 모은다(PPD9). `render.pipeline.report`를 더하고, Metal 장치 안의 변형은 PPW8로 옮겼다. 구현 전에 두 가지를 코드로 확인했다. 셰이더 코드 hash만으로 바인딩 배치가 정해진다(PPD7의 가정이 맞다). `ShaderSet::DeviceShader`는 여러 스레드에서 안전하다(5.2절 마지막 항목).
- 개정 1(2026-12-30): 교차 리뷰(독립 설계, 반례 찾기, 사실 확인)를 반영했다.
  - 캐시 키를 코드 hash로 바꾸고(PPD7) 실패를 기억한다. 요청 내용은 항목이 소유한다.
  - 후보 항목을 나누고(PPD8), 요청의 입력에 변형을 더했다. pass 설정은 장면 내용까지 본다. section을 거치지 않는 경로의 표를 더했다.
  - 이미 보이는 물체의 규칙을 바뀐 것마다 정하고 인스턴스 교체에 `replaces`를 더했다. 그림자 캐시·capture·꺼진 Realtime viewport의 갱신을 정했다.
  - UE 대응표의 조건과 숫자를 고쳤다. Polyte 인스턴스와 capture가 기다리는 규칙을 정했다.
  - 장치 잠금 안에서 `BelowNormal`로 돌지 않는다. 메모리 상한 때문에 쓰이는 파이프라인을 버리지 않는다.
- 개정 0(2026-12-30): 초안.
