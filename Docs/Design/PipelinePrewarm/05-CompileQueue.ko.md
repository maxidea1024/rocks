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
- **실패 문구.** `LastError()`는 장치에 하나이고 잠금 없이 읽는다. 호출에 `PipelineCompileContext`가 걸려 있으면 backend는 문구를 그 문맥에 적고 `LastError()`를 건드리지 않는다(5.3절 "실패 문구"). 걸려 있지 않으면 전처럼 잠금을 다시 쥔 뒤 `LastError()`에 적는다.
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
- **실패를 기억한다.** 담지 않으면 매 프레임 드라이버를 다시 부른다. 셰이더 코드가 바뀌면 키가 달라져 저절로 다시 만든다. `render.pipeline_prewarm.retry_failed`를 켜도 실패 항목을 지운다. 메모리 부족, 장치 손실, 아직 준비되지 않은 집합은 `Failed`로 남기지 않는다. 만드는 동안 집합이 회수되면 실패의 까닭을 믿을 수 없으므로 `Destroyed`로 돌려주고 기억하지 않는다. 그래서 `ShaderSet::Retire`는 장치 셰이더를 놓기 전에 상태를 `Retired`로 바꾼다. 거꾸로면 놓은 셰이더를 거절당한 스레드가 집합은 아직 `Ready`라고 읽는다.
- 같은 키는 한 번만 만든다. 잠금은 상태를 바꿀 때만 쥐고 드라이버 호출 동안 놓는다.
- 조회는 키 hash의 `HashMap`이 하고, hash가 같으면 키 byte를 비교한다.
- **회수한 집합은 전부터 쓰던 것만 쓴다.** `ShaderSet::Retire` 뒤에도, 캐시에서 그 집합을 놓기 전에는(`ReplaceSet`·`RetireSet`) 그 집합으로 쓰던 항목을 돌려준다. 새 집합으로 옮기지 못한 렌더러가 이미 만든 파이프라인으로 계속 그리기 위해서다. 새로 만들거나 다른 집합이 만든 항목에 붙지는 않고 `Destroyed`를 돌려준다. 기다리다 깨어난 쪽도 같은 규칙이다.
- **쓰는 집합을 항목마다 적는다.** 코드가 같으면 집합이 여럿이어도 항목은 하나다. 항목은 (VS 집합, PS 집합)의 epoch 쌍을 목록으로 갖고, 목록이 비면 회수한다.
- **lease는 컴파일이 끝날 때까지만 잡는다.** `Queued`·`Compiling` 항목이 두 집합의 lease를 쥐므로 `ShaderSetSlot::CollectRetired`가 그 집합을 먼저 파괴하지 않는다. `Ready`가 되면 놓는다.
- **셰이더 교체.** `ReplaceSet(옛 집합, 새 집합)`을 부른다. 옛 집합의 코드를 쓴 항목 가운데 새 집합에 같은 코드가 있는 것은 남긴다. 새 집합이 없으면 `RetireSet`으로 모두 회수한다. 나머지는 상태에 따라 다르다. `Queued`는 새 집합으로 옮기거나 지우고(5.3절), `Ready`는 회수하고, `Compiling`은 버림으로 표시만 하고 기다리지 않는다. 버린 항목이 끝나면 렌더 lane이 다음 프레임 경계에서 핸들을 회수한다(PPW3의 `Collect`). PPW2까지는 쓰는 집합이 없는 `Ready`로 남아, 다음 `ReplaceSet`·`RetireSet`·`Clear`가 회수하거나 같은 코드의 집합이 다시 쓴다. `Size()`는 이런 항목을 세지 않는다.
- **새 집합을 연 뒤에 교체한다.** 렌더러는 새 엔진 집합의 셰이더를 모두 찾은 다음 `ReplaceSet`을 부른다. 먼저 부르면 여는 데 실패했을 때 계속 쓸 집합의 파이프라인까지 회수된다. 그래서 장면 렌더러가 있는 호스트는 `EngineRenderResources::ApplyShaderUpdates`에 장면 캐시를 넘기지 않고, `RendererLaneScenes::FollowShaders`가 연 뒤에 회수하게 한다(Renderer 23.10절).
- **`Clear`와 소멸자**는 자기 항목을 큐에서 먼저 빼고, 이미 컴파일 중인 자기 항목만 기다린다. 다른 캐시의 일은 기다리지 않는다.
- 장치 셰이더의 첫 사용 생성도 컴파일하는 스레드에서 한다. `ShaderSet`의 그 경로는 여러 스레드에서 안전하다. 캐시가 잠금 없이 상태를 보므로 `ShaderSet::State()`는 원자값이다.

미리 만들기의 함수는 5.3절이다. `FindOrCreate`의 뜻은 바뀌지 않는다. 돌아오면 파이프라인이 있거나 오류다.

### 5.3 컴파일 큐

`PipelineCompiler`는 장치마다 하나이고 `EngineRenderResources`가 갖는다. 장면·UI·도우미 캐시가 함께 쓴다. 캐시는 만들 때 컴파일러를 받는다. 받지 않으면(시험·도구) `Request`는 `Unsupported`이고 나머지는 지금과 같다.

**요청하는 쪽의 API.**

```cpp
enum class PipelinePriority : uint8 { Required, Normal, Low };
enum class PipelineReadiness : uint8 { Missing, Pending, Ready, Failed };

// 요청 하나의 번호다. 캐시가 항목을 지우면 Readiness가 Missing이 된다.
struct PipelineTicket { uint64 serial = 0; };

// 미리 만들기를 요청한다. 이미 있으면 그 번호를 돌려준다. 기다리지 않는다.
Result<PipelineTicket> Request(const GraphicsPipelineRequest&, PipelinePriority) noexcept;
Result<PipelineTicket> Request(const ComputePipelineRequest&, PipelinePriority) noexcept;
PipelineReadiness Readiness(PipelineTicket) const noexcept;

// 프레임 경계에서 렌더 lane이 부른다. 버린 파이프라인을 회수하고 변화 번호를 돌려준다. 어느 번호든
// Readiness의 답이 바뀌면(끝남, 실패, 지워짐) 커진다. 그대로면 다시 물을 것이 없다.
uint64 Collect() noexcept;

// 기억한 실패를 지운다(render.pipeline_prewarm.retry_failed).
void ForgetFailures() noexcept;

// 아직 끝나지 않은 Required 요청의 수다(PipelineCompiler). 아무 스레드에서나 부른다.
uint32 PendingRequired() const noexcept;
```

- 기다리는 쪽은 번호만 들고 묻는다. 요청을 다시 만들어 키를 짜는 비용이 프레임마다 들지 않는다.
- **`Missing`이면 다시 요청한다.** 코드가 바뀐 집합으로 교체됐거나, 만드는 동안 옛 집합이 회수됐거나, 메모리가 모자라 항목이 지워진 경우다.
- 같은 것을 더 높은 우선순위로 요청하면 큐에서 앞으로 옮긴다. 낮은 우선순위로 다시 요청해도 내려가지 않는다.
- `FindOrCreate`가 `Queued`를 만나면 큐에서 빼 그 자리에서 만든다. `Compiling`을 만나면 기다린다. 둘 다 `Late`로 적는다.

**집합 교체.** 코드가 같은 집합으로 바뀌면 번호와 큐의 차례가 그대로다. `Queued` 항목은 (묶음, 셰이더 타입, 정점 입력, 퍼뮤테이션)으로 새 집합의 항목을 찾아 번호와 lease를 바꿔 쥔다. 기록 파일에서 온 요청은 다시 요청할 행이 없으므로 지우면 사라진다. 찾지 못하거나 코드가 다르면 지운다. 다른 집합이 같은 것을 함께 요청했더라도 지운다. 요청이 쥔 셰이더가 옛 집합의 것이라 만들 수 없기 때문이고, 그쪽은 `Missing`을 보고 다시 요청한다. `Compiling` 항목은 새 집합의 것으로 남기지만, 작업 스레드가 장치 셰이더를 얻기 전에 옛 집합이 회수되면 실패하고 지워진다. 그때도 변화 번호가 커지므로 기다리던 쪽이 다시 요청한다.

장면의 캐시는 옛 집합이 회수된 **뒤에** 새 집합으로 바꾼다. 그사이에 작업 스레드는 회수된 집합의 `Queued` 요청을 건너뛰고 제자리에 둔다. 꺼내면 `Destroyed`로 지워져 번호를 잃는다. 바꾼 캐시가 스레드를 깨운다. 그러므로 컴파일러를 쓰는 캐시는 집합이 회수되면 반드시 `ReplaceSet`이나 `RetireSet`을 불러야 한다. 부르지 않으면 요청이 쥔 lease 때문에 옛 집합이 사라지지 않는다.

**스레드.**

- **전용 스레드를 쓴다(PPD2).** `WorkerScheduler`는 우선순위가 없고 받은 순서대로 실행한다(`Task/WorkerScheduler.h`). 긴 컴파일이 worker를 모두 차지하면 컬링과 그래프 기록의 `ParallelFor`는 도울 worker를 얻지 못해 호출 스레드 혼자 돌고, 큐의 다른 작업은 그 뒤에서 기다린다.
- 수는 하드웨어 스레드의 75%(올림), 최소 2, 우선순위는 `BelowNormal`이다. UE 기본값과 같다(`RHI/Private/PipelineStateCache.cpp:383–416`). `render.pipeline_prewarm.threads`로 바꾼다(0이면 자동). 첫 요청 때 띄우므로 요청이 없는 실행은 스레드도 없다. 떠 있는 동안 바꾼 수는 다음에 열 때 쓴다. 하나도 띄우지 못하면 Error를 한 번 남기고 컴파일러를 닫는다.
- 우선순위는 셋이다. `Required`(지금 기다리는 물체가 있다), `Normal`(기록 파일), `Low`(보기 모드·에디터 pass). 같은 우선순위는 받은 순서다.
- **장치의 능력**은 `DeviceInfo::pipelineCompile`이 알린다. `Concurrent`(D3D12·Vulkan)일 때만 스레드를 쓴다. `Blocking`(OpenGL ES·Metal)은 잠금을 쥔 채 컴파일하므로 작업 스레드를 쓰면 렌더 lane이 모든 장치 호출에서 멈춘다. `Deferrable`(D3D11)은 잠금은 놓지만 드라이버가 컴파일을 첫 그리기로 미룰 수 있다. 뒤의 둘은 PPW8까지 `Request`가 `Unsupported`다.
- **우선순위 역전(PPD3).** `BelowNormal` 스레드가 잠금을 쥔 채 선점되면, 렌더 lane은 `SetPipeline`처럼 장치 잠금을 쓰는 모든 호출에서 멈춘다. 그래서 스레드는 **네이티브 생성 호출 동안만** `BelowNormal`이고, 큐·캐시·장치 잠금을 쥐는 구간은 `Normal`이다. 장치 잠금을 놓는 자리는 `PipelineCompileScope`이므로, 그 객체가 desc에 걸린 `PipelineCompileContext`의 함수를 불러 내리고 올린다.
- 렌더 lane이 컴파일 중인 항목을 기다리면 그 스레드를 `Normal`로 올린다. `Platform/Thread.h`에 `TrySetCurrentThreadPriority`와 `Thread::TrySetPriority`를 더한다. 둘은 `Normal`도 실제로 적는다.
  - 첫 요청 때 곧 끝날 스레드 하나에서 내렸다가 올려 본다. 작업 스레드나 부른 스레드에서 해 보면 실패했을 때 낮은 채로 남는다. 올리지 못하는 OS(Linux에서 nice를 낮출 권한이 없을 때)에서는 아예 내리지 않는다. 내린 채로 잠금을 쥐는 것이 더 나쁘다.
  - `boosted`는 항목에 둔다. lane은 `boosted`를 먼저 적고 캐시 잠금 안에서 올린다. 항목이 아직 `Compiling`일 때만 하므로 다음 항목으로 넘어간 스레드는 올리지 않는다. 스레드는 내린 뒤 `boosted`를 다시 보고, 적혀 있으면 스스로 올린다. 어느 차례로 겹쳐도 낮은 채로 남지 않는다.

**잠금.** 컴파일러와 여기에 붙은 캐시들은 잠금 하나(컴파일러의 것)를 함께 쓴다. 큐에서 꺼내기와 `Compiling`으로 바꾸기가 한 번에 되어야, 그 사이에 캐시가 `Clear`하거나 사라지는 길이 없다. 컴파일러가 없는 캐시는 자기 잠금을 쓴다.
- 잠금 안에서는 표와 목록만 고친다. 드라이버와 로그는 부르지 않는다. 회수할 파이프라인은 모아 두었다가 잠금을 놓은 뒤 장치에 돌려준다.
- 작업 스레드는 항목의 상태를 바꾸기 **전에** lease를 놓는다. 나중에 놓으면 기다리던 `Clear`가 먼저 돌아가 집합을 없애려다 `Busy`가 된다.
- 상태를 바꾸고 잠금을 놓은 뒤에는 캐시와 항목을 만지지 않는다. 깨우기(`NotifyAll`)는 잠금 안에서 한다.
- 캐시는 컴파일러보다 먼저 사라진다. 컴파일러가 붙은 캐시의 목록을 갖고, 소멸자가 비었는지 본다.

**요청의 소유.** `Queued` 항목은 `PipelineDesc`의 정점 attribute·stream과 이름을 자기 안에 복사하고 두 집합의 lease를 쥔다. 만들기가 끝나거나 지워지면 복사본과 lease를 놓는다. 끝난 항목에는 키와 결과만 남는다.

**실패 문구.** `Device::LastError()`는 장치에 하나라, 작업 스레드의 실패가 렌더 lane이 읽을 문구를 덮거나 읽는 도중에 바꿀 수 있다. 캐시가 만드는 것은 늘 `PipelineCompileContext`를 걸고, backend는 그 호출의 문구를 `LastError` 대신 문맥에 적는다. 만드는 도중의 장치 셰이더도 `ShaderCodeDesc::compile`로 같은 문맥을 건다. 문구가 없는 실패는 오류 이름으로 적고, `LastError`는 읽지 않는다. 캐시는 실패 항목에 문구를 담아 두고 `FindOrCreate`가 실패하면 `PipelineCache::LastFailure()`로 돌려준다. 앞서의 `LastLinkFailure`를 대신한다. 다른 스레드가 바꿀 수 있으므로 가리키지 않고 값으로 돌려준다. 작업 스레드의 실패는 셰이더 이름과 함께 Error로 한 번 적는다. 렌더 lane이 만든 실패는 부르는 쪽이 적는다.

**끝나지 않는 기다림은 없다.**
- 요청을 넣지 못하면(`OutOfMemory`, `Unsupported`, 컴파일러가 닫힘) `Request`가 실패한다. 부르는 쪽은 그릴 때 만들고 `Missed`로 센다.
- 드라이버의 `OutOfMemory`는 기억하지 않고 항목을 지운다. 다시 요청한 것도 지워지면 부르는 쪽은 더 요청하지 않고 그릴 때 만든다(7.1절의 `Block`).
- 작업 스레드는 `Device::IsLost()`를 보면 큐를 비우고 컴파일러를 닫는다. 그 뒤의 `Request`는 `Destroyed`다.

**측정.** 기록 하나는 만든 것 하나다.
- 작업 스레드가 만든 것은 기다린 lane이 없으면 `Prewarm`이다. 막힌 시간은 0이고 어느 프레임에도 넣지 않는다. lane이 그리는 동안 끝나도 그 프레임은 만든 프레임이 아니다.
- 기다린 lane이 있으면 깨어난 lane 하나가 기록을 가져가 `Late`로 적는다. 막힌 시간은 기다리기 시작한 때부터다. 작업 스레드가 적으면 lane이 먼저 프레임을 끝내 다음 프레임에 들어간다.
- 기다리던 항목이 지워져 lane이 새로 만들면 `Late`이고, 앞서 기다린 시간도 더한다.
- 집합이 회수되어 그만둔 것은 실패로 세지 않는다.
- 미리 만든 파이프라인을 처음 쓴 프레임은 만든 프레임·조용한 프레임과 나누어 센다(4.3절).

전용 서버는 캐시도 컴파일러도 만들지 않는다.

캐시는 여럿이고 컴파일러 하나를 함께 쓴다. UI의 캐시는 PPW6에서 생긴다.

| 캐시 | 주인 | 셰이더 교체 때 |
|---|---|---|
| 장면 | `SceneLaneRenderer` | `RendererGpu::ReplaceEngineShaders`·`ReplaceProjectShaders`가 `ReplaceSet`을 부른다 |
| 엔진 도우미 | `EngineRenderResources`(`UtilityPipelines`) | `ReplaceSet`을 부른다 |
| UI, 에디터 텍스처 미리보기 | 각 lane 렌더러 | 같다. 미리보기의 `Clear`도 바꾼다 |

### 5.4 종료와 장치 손실

- **캐시의 `Clear`는 혼자서 끝난다.** 자기 항목을 큐에서 빼고, 컴파일 중인 자기 항목만 기다린 뒤 모두 회수한다. 컴파일러가 아직 일하는 중이어도 된다. 장면 렌더러는 lane이 닫힐 때 이렇게 자기 캐시를 먼저 비운다.
- **`EngineRenderResources::Retire`** 는 도우미 캐시 `Clear` → 컴파일러 닫기(새 요청 거절, 큐 비우기, 스레드 `Join`) → 합계 로그 → 셰이더 집합 회수의 차례다. 합계를 먼저 적으면 늦게 끝난 기록이 빠진다.
- 드라이버 호출은 중단할 수 없으므로 종료가 컴파일 하나만큼 늦어질 수 있다.
- 장치 손실이면 진행 중인 호출은 실패로 끝나고 컴파일러가 닫힌다. 새 장치는 새 캐시와 새 컴파일러로 시작한다.
