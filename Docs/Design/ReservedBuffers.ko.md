# 예약 버퍼(ReservedBuffers)

개정 2 (2027-01-01) — Rendering의 설계 리뷰를 반영했다(8절). 코드 없음.

## 1. 목적

큰 버퍼 하나를 16 MiB heap 여러 개로 나눠 담는다. 첫 사용자는 GPU Scene의 행 버퍼다.

- **그래픽 메모리가 모자랄 때 느려지지 않게 한다.** 큰 버퍼를 heap 하나에 담으면 Windows는 그 전체를 카드 안에 두거나 밖에 둔다. 밖에 놓이면 그 버퍼를 읽는 모든 패스가 느려진다.
- **버퍼가 커질 때 다시 만들지 않는다.** 지금은 더 큰 버퍼를 새로 만들어 살아 있는 행을 모두 다시 올린다. 바꾸는 동안 두 버퍼가 함께 있다. 예약 버퍼에서는 둘 다 없어진다.

### 1.1 근거: GTX 1060 3GB에서 잰 값

SkyCarrier 활공 132초의 같은 화면이 실행할 때마다 57 ms와 220 ms로 갈렸다. 느려지는 패스는 GPU Scene 행 버퍼(데모에서 156 MiB)를 읽는 것뿐이었다. 그래픽 메모리 400 MiB를 다른 프로세스가 차지하게 하고 네 방식을 번갈아 5회씩 쟀다(1920×1080, D3D12, 2027-01-01).

| 행 버퍼를 담는 방식 | GPU 프레임 시간(ms) | 카드 밖 메모리(MiB) |
|---|---|---|
| 지금: committed 버퍼 | 207, 198, 220, 227, 200 | 336–384 |
| 예약 버퍼, heap 하나 | 209, 205, 223, 216, 241 | 329–384 |
| **예약 버퍼, 16 MiB heap** | **56, 65, 56, 58, 58** | 245–253 |
| committed 버퍼, 상주 우선순위 HIGH | 80, 56, 55, 56, 83 | 194–283 |

- 효과는 예약 자원이 아니라 heap을 나눈 데서 나온다. heap 하나는 지금과 같다.
- 우선순위 HIGH는 다섯 번 가운데 두 번 느렸다. 쓰지 않는다.
- 16 MiB heap의 1회와 5회(전체 순서로는 1번째와 17번째)는 메모리 기록이 0으로 비었다. 매 회 메모리를 남긴 재측정이 구현의 완료 조건이다(7절).

### 1.2 UE 5.8

| 항목 | UE | 자리 |
|---|---|---|
| GPU Scene | 예약 자원이 기본이고 2,048 MB를 예약한다 | `r.GPUScene.UseReservedResources`, GPUScene.cpp:151·809·835·935–1010 |
| heap 크기 | 16 MB | `d3d12.ReservedResourceHeapSizeMB`, D3D12Resources.cpp:16–21 |
| 늘리기·줄이기 | 남은 타일을 먼저 쓰고 새 heap을 붙인다. 줄일 때는 마지막 heap부터 뗀다. heap마다 상주 핸들이 있다 | `CommitReservedResource`, D3D12Resources.cpp:223–610 |
| 표시와 능력 | `BUF_ReservedResource`, `RHIGlobals.ReservedResources` | RHIDefinitions.h:966 |
| 커밋 시점 | 상태 전환에 커밋 크기를 싣는다 | RHITransition.h:104–110 |
| 크기 바꾸기 | 예약 버퍼면 복사하지 않고 커밋한다 | UnifiedBuffer.cpp:505 |
| Vulkan | sparse 바인딩을 큐에 제출한다 | `HandleReservedResourceCommits`, VulkanBarriers.cpp:1667 |

## 2. 범위

- 한다: 버퍼, D3D12, Vulkan, GPU Scene 행 버퍼.
- 하지 않는다: 줄이기, 예약 텍스처, 셰이더의 접근 상태 확인, 다른 큰 버퍼. 다른 버퍼는 7절의 결과를 본 뒤 따로 정한다.
- 후속: **가상 그림자의 물리 페이지 풀을 예약 텍스처로 만든다.** UE도 그렇게 한다(`r.Shadow.Virtual.AllocatePagePoolAsReservedResource`, VirtualShadowMapCacheManager.cpp:1094). 우리 풀은 4,096페이지 두 층이면 512 MiB라 메모리가 적은 카드에서 같은 문제가 날 수 있다. 그래서 heap 여러 개를 쥐고 타일에 붙이는 부분은 버퍼 클래스와 떼어, 텍스처도 쓸 수 있는 부품으로 만든다.

## 3. Graphics 공용 API

이름은 초안이다.

```cpp
struct DeviceCaps {
    // 예약 버퍼를 만들 수 있는지다. 거짓이면 reservedBytes가 0이 아닌 CreateBuffer는 Unsupported다.
    bool reservedBuffers = false;
};

struct BufferDesc {
    uint64 size = 0;            // 처음에 커밋할 byte
    BufferUsage usage = BufferUsage::Vertex;
    uint32 stride = 0;
    uint64 reservedBytes = 0;   // 0이면 보통 버퍼, 아니면 주소를 예약할 크기(size 이상)
};

// 예약 버퍼에서 실제 메모리가 있는 앞부분을 bytes까지 늘린다.
virtual Result<void> CommitBuffer(BufferHandle buffer, uint64 bytes) noexcept = 0;
// 지금 실제 메모리가 있는 byte다. 보통 버퍼는 만든 크기다.
virtual Result<uint64> CommittedBufferBytes(BufferHandle buffer) const noexcept = 0;
```

규칙:

- 메모리는 언제나 버퍼의 처음부터 이어진다. 가운데를 비울 수 없다.
- 커밋한 크기는 장치의 타일 크기 배수로 올린다. D3D12는 64 KiB이고, Vulkan은 버퍼마다 장치에 묻는다(4.2절). `CommittedBufferBytes`는 올린 값을 준다.
- **늘리기:** 앞의 내용은 그대로다. 새로 붙은 부분의 내용은 정해지지 않으므로 쓴 뒤에 읽는다. 실패하면 크기와 내용이 앞의 것 그대로다.
- **줄이기는 없다.** 이미 커밋한 것보다 작은 값은 `InvalidArgument`다. 같은 값은 아무 일도 하지 않고 성공한다. 줄이기를 쓰는 곳이 생기면 그때 지연 해제와 함께 더한다.
- **순서:** 장치 함수이므로 부르는 즉시 메모리가 붙는다. 그 뒤에 부른 업로드와 제출은 새 부분을 쓸 수 있다.
- view는 예약한 크기로 만들 수 있다. 커밋하지 않은 곳을 셰이더가 읽거나 쓰지 않게 하는 것은 쓰는 쪽의 책임이다. 업로드·복사·readback은 커밋한 범위를 벗어나면 `InvalidArgument`다.
- Constant·Indirect·AccelerationStructure 버퍼는 예약할 수 없다(`InvalidArgument`). 구조화 버퍼의 원소는 타일보다 작아야 한다. 예약할 크기가 장치의 최대 버퍼 크기를 넘으면 `Unsupported`다.
- 메모리 통계는 예약한 크기가 아니라 커밋한 크기를 센다.

## 4. 백엔드

### 4.1 D3D12

- 조건: `TiledResourcesTier`가 2 이상이다. 1은 커밋하지 않은 곳을 읽을 때의 결과가 정해져 있지 않다.
- `CreateReservedResource`로 만들고 16 MiB heap을 `UpdateTileMappings`로 붙인다. 마지막 heap도 16 MiB를 모두 잡아 다음에 늘릴 때 남은 타일부터 쓴다. 그래서 버퍼마다 최대 16 MiB가 남는다.
- heap 크기는 두 백엔드가 함께 쓰는 CVar `graphics.reserved_heap_mib`(기본 16)로 둔다. 타일 크기의 배수로 올린다.
- heap은 `ALLOW_ONLY_BUFFERS`이고 상주 우선순위는 기본값이다.
- `UpdateTileMappings`는 `CommitBuffer` 안에서 장치의 `gate_`를 쥔 채 그래픽 큐에 바로 부른다. 쌓인 업로드 기록은 그 뒤에 제출되므로 순서가 맞다.
- 다른 큐: 새로 붙은 곳을 읽는 작업은 그곳에 쓴 그래픽 제출을 기다린다. compute 제출은 그 앞에 쌓인 업로드의 fence를 이미 기다리므로(`D3D12Compute.cpp`의 `EndComputeRecording`) 더할 것이 없다.
- 타일을 붙일 수 있는 큐인지 장치를 만들 때 묻는다(UE `QueueSupportsTileMapping`, D3D12Device.cpp:49). UE는 못 하는 큐를 그래픽 큐로 돌린다(D3D12Submission.cpp:649–683). 우리는 그래픽 큐에서만 붙이므로 그 큐가 못 하면 `reservedBuffers`는 거짓이다.

### 4.2 Vulkan

- 조건: `sparseBinding`·`sparseResidencyBuffer` 기능과 `residencyNonResidentStrict`가 있고, 그래픽 큐가 `VK_QUEUE_SPARSE_BINDING_BIT`를 지원한다. 하나라도 없으면 `reservedBuffers`는 거짓이다.
- 타일 크기는 고정하지 않고 `vkGetBufferMemoryRequirements`의 `alignment`를 쓴다.
- `vkQueueBindSparse`는 다른 제출과 순서가 정해지지 않는다. 세마포어로 다음 제출이 기다리게 한다.
- `sparseAddressSpaceSize`가 예약하려는 크기보다 작으면 Unsupported다.

### 4.3 나머지

D3D11·OpenGL ES·Metal은 `reservedBuffers`가 거짓이다. D3D11에도 tiled resource가 있지만 heap을 나눠도 같은 효과가 나는지 재지 않았다.

## 5. GPU Scene

- 예약: 장치가 지원하면 `maxRows`(`render.gpu_scene.max_instances`를 장치의 버퍼 한계로 자른 값) × 208 byte를 예약하고 지금 용량만큼 커밋한다. 기본 설정은 2,097,152행, 416 MiB다. 그보다 뒤의 행은 쓰일 수 없으므로 더 예약하지 않는다.
- 볼륨 라이트맵 행: 지금은 마지막 행 뒤에 둔다. 용량이 늘면 자리가 바뀌고 그 자리를 새 인스턴스가 쓴다. 이 행을 **맨 앞(행 0)** 으로 옮겨 고정한다. 예약 버퍼를 못 쓰는 장치에서도 똑같이 행 0이다. 자리가 둘이면 시험과 상수가 갈린다. 행 할당기가 처음부터 행 0을 잡아 인스턴스에 주지 않는다. 셰이더 상수는 "행 + 1, 0은 없음"이므로 값이 1로 고정된다.
- 늘리기의 순서는 지금과 같다. 행은 장치 없이 도는 `GpuScene::Update`가 배정하고 버퍼는 그 뒤 `RendererGpu::UploadScene`이 늘리므로, 모자란 프레임에는 `WantedRows`로 알리고 **다음 프레임부터** 새 행을 배정한다. 커밋 전에 배정하면 커밋이 실패했을 때 메모리가 없는 행을 그린다.
- 늘리기에서 달라지는 것: 새 버퍼 대신 `CommitBuffer`를 부른다. 이미 올린 행은 그대로이므로 전체를 다시 올리지 않고, 두 버퍼가 함께 있지 않다. 지금 `AdoptBufferRows`는 늘 모든 행을 다시 올리게 하므로(`resync_`), `SetBufferRows`에 내용이 그대로라고 알리는 인자를 더하고 그때는 용량만 올린다.
- `replacedInstanceData`·`nextInstanceData` 경로는 예약 버퍼를 못 쓰는 장치에만 남는다.
- 0으로 채우기: 지금은 버퍼 전체를 0으로 만든다. 새로 커밋한 행은 인스턴스가 배정될 때 처음 쓰이므로 채우지 않는다. 코드를 읽은 범위에서는 배정한 행만 `InstanceIndices`와 후보 목록과 묶음 구간에 들어가고, 놓은 행은 `PackFreeEntry`로 다시 쓴다. 모든 패스를 훑지는 않았으므로 RB3에서 확인하고 결과를 여기에 적는다.
- 실패: 지금과 같이 `NoteGrowthFailed`를 부르고 한 번 Error를 남긴다.
- 줄이기: 이번 범위에서는 하지 않는다. 장면을 없앨 때 버퍼를 함께 놓는다.
- 지원하지 않는 장치: 지금 방식으로 그리고, 장치를 만들 때 Info를 한 줄 남긴다(`The GPU Scene uses one large buffer because this device has no reserved buffers`).
- CVar `render.gpu_scene.reserved_buffer`(기본 참, 시작할 때만 읽음)로 끌 수 있다. 비교 측정에 쓴다.

## 6. 단계

| 단계 | 내용 | 끝난 조건 |
|---|---|---|
| RB1 | 공용 API와 D3D12 | 7절의 Graphics 시험이 D3D12(WARP)에서 통과 |
| RB2 | Vulkan | 같은 시험이 Vulkan에서 통과하거나, 지원하지 않는 장치에서 Unsupported를 확인 |
| RB3 | GPU Scene | 렌더러 시험, 장면 비교, 1060 확인 |

## 7. 시험과 확인

- Graphics: 만들기, 늘리기 뒤 앞의 내용이 그대로인지, heap 경계를 넘는 읽기와 쓰기, 같은 프레임의 늘리기·업로드·compute 읽기, 줄이려는 값과 예약보다 큰 값의 거부, 커밋 범위를 벗어난 업로드 거부, 할당 실패 뒤의 크기, 지원하지 않는 장치.
- Renderer: 늘어난 뒤 새 행만 올라가는지(올린 byte), 커밋이 실패하면 새 행이 배정되지 않는지, 볼륨 라이트맵 행이 두 방식 모두 행 0이고 인스턴스가 그 행을 받지 않는지, 예약을 켠 그림과 끈 그림이 byte까지 같은지.
- 1060: 1.1절과 같은 조건으로 켬과 끔을 번갈아 5회씩 재고, **매 회 메모리 사용량을 함께 남긴다.** 기록이 빈 회는 다시 잰다. 메모리가 넉넉할 때 켬이 끔보다 느리지 않은지도 잰다. 타일을 거친 주소 변환의 비용은 아직 재지 않았다.

## 8. 설계 리뷰에서 정한 것

Rendering이 2027-01-01에 리뷰했다. 아래를 반영하면 전체 리뷰를 다시 하지 않고 구현한다.

| 물음 | 정한 것 |
|---|---|
| 커밋을 장치 함수로 둘지, UE처럼 상태 전환에 실을지 | 장치 함수. 업로드도 장치 함수이고, 늘리기는 그래프의 상태를 바꾸지 않는다 |
| 볼륨 라이트맵 행의 자리 | 행 0. 예약 버퍼를 못 쓰는 장치도 같다 |
| 예약 크기 | 2,048 MiB 고정이 아니라 `maxRows` × 208 byte |

## 9. 개정

- 개정 2(2027-01-01): 리뷰 반영. 늘린 프레임에 바로 행을 배정한다는 틀린 설명을 바로잡았다. 줄이기를 뺐고, 타일 크기와 heap 크기를 백엔드에 묶지 않았다. 가상 그림자 풀을 후속으로 적었다.
- 개정 1(2027-01-01): 초안.
