# 파이프라인 미리 준비 설계 — 5. 잠금 밖 컴파일과 컴파일 큐(PPW2·PPW3)

[목차](README.ko.md)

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
