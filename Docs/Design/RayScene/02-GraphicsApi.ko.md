# 2. Graphics API

공개 타입은 `Graphics/AccelerationStructure.h`에 둔다. RenderBase 문서 개정 103이 이 장을 가리킨다.

## 2.1 버퍼와 view

- `BufferUsage::AccelerationStructure`(비트 8): 가속 구조 저장소다. 다른 용도와 묶지 않는다. 크기는 `AccelerationStructureAlignment`(256 byte)의 배수다. 초기 데이터를 받지 않고(빈 Span), transient heap에 두지 않는다.
- `BufferViewKind::AccelerationStructure`: 저장소의 한 구간이 가속 구조 하나다. `offset`과 `elementCount`(byte)는 256의 배수이고 `access`는 `Read`다. 새 필드 `BufferViewDesc::level`이 하위·상위를 정한다. 다른 종류의 view는 `level`을 읽지 않는다.
- scratch는 `ShaderWrite`와 `Raw`(또는 `Structured`)를 함께 켠 버퍼다. typed 전용 버퍼는 Vulkan에서 storage buffer가 아니라서 거절한다. offset은 256의 배수다. 갱신의 `updateScratchBytes`는 0일 수 있다(D3D12 WARP). 그때도 `scratch`에는 비지 않은 버퍼를 넘긴다.
- 정점·index·인스턴스 버퍼에는 새 용도가 필요 없다. `ShaderRead`가 있는 버퍼면 빌드의 입력이 된다.

`rayQuery`가 거짓인 장치는 이 용도와 view를 `Unsupported`로 거절한다.

## 2.2 타입

```cpp
enum class AccelerationStructureLevel : uint8 { Bottom, Top };

enum class AccelerationStructureBuildFlags : uint8 {
    None = 0,
    PreferFastTrace = 1u << 0,
    PreferFastBuild = 1u << 1,  // 앞의 것과 함께 켜지 않는다
    AllowUpdate = 1u << 2       // 뒤에 update로 고칠 수 있다
};

// 삼각형 구획 하나다. 위치는 float3이다.
struct RayTriangleGeometry {
    BufferHandle vertices;
    uint64 vertexOffset = 0;
    uint32 vertexStride = 12;
    uint32 vertexCount = 0;
    BufferHandle indices;       // null이면 정점 셋씩 삼각형
    uint64 indexOffset = 0;
    IndexFormat indexFormat = IndexFormat::UInt32;
    uint32 triangleCount = 0;
    bool opaque = true;         // 거짓이면 ray query가 후보로 넘긴다
};

struct AccelerationStructureSizes {
    uint64 storageBytes = 0;    // 256의 배수
    uint64 buildScratchBytes = 0;
    uint64 updateScratchBytes = 0;
};

struct BottomLevelBuild {
    BufferViewHandle destination;
    Span<const RayTriangleGeometry> geometry;
    AccelerationStructureBuildFlags flags = AccelerationStructureBuildFlags::PreferFastTrace;
    BufferHandle scratch;
    uint64 scratchOffset = 0;
    bool update = false;        // destination을 제자리에서 고친다
};

struct TopLevelBuild {
    BufferViewHandle destination;
    BufferHandle instances;     // RayInstance 배열
    uint64 instanceOffset = 0;  // 16의 배수
    uint32 instanceCount = 0;
    AccelerationStructureBuildFlags flags = AccelerationStructureBuildFlags::PreferFastTrace;
    BufferHandle scratch;
    uint64 scratchOffset = 0;
};
```

`RayInstance`(64 byte)는 두 API가 함께 쓰는 배치다: 3×4 행 우선 변환 12 float, `instanceId`(24 bit) + `mask`(8 bit), `hitGroupOffset`(24 bit) + `flags`(8 bit), BLAS 주소(uint64). `flags`는 `RayInstanceFlags`(앞뒤 면 가리기 끄기 1, 앞면이 반시계 2, 불투명 강제 4, 비불투명 강제 8 — 두 API의 값이 같다)다.

## 2.3 함수

| 함수 | 하는 일 |
| --- | --- |
| `Device::QueryBottomLevelSizes(geometry, flags)` | BLAS 크기. 버퍼 내용은 읽지 않고 개수만 본다 |
| `Device::QueryTopLevelSizes(instanceCount, flags)` | TLAS 크기 |
| `Device::GetAccelerationStructureAddress(view)` | 인스턴스에 적을 BLAS 주소(0이 아님) |
| `CommandContext::BuildBottomLevels(Span<const BottomLevelBuild>)` | 여러 BLAS를 한 번에 빌드·갱신 |
| `CommandContext::BuildTopLevel(const TopLevelBuild&)` | TLAS 빌드 |

- 빌드 명령은 graphics와 compute 기록 모두에서 된다. attachment가 있는 패스 안에서도 된다(Vulkan은 render pass를 닫고 다시 연다).
- 한 `BuildBottomLevels` 안의 빌드는 순서가 없다. 그래서 `destination`과 scratch 구간이 서로 겹치면 `InvalidArgument`다.
- 실패: 기록 중이 아니거나 규칙 위반이면 `InvalidArgument`, stale handle은 `StaleHandle`, 기능이 없으면 `Unsupported`다. 실패하면 아무것도 기록하지 않는다.
- 규칙 검사(`ValidateRayTriangleGeometry`, `ValidateBottomLevelBuild`, `ValidateTopLevelBuild`)는 장치와 무관한 함수로 Graphics에 두고 두 백엔드가 함께 쓴다.
- 갱신은 만들 때와 같은 구획 수, 삼각형 수, 정점 수, flag를 써야 한다. `AllowUpdate`로 빌드하지 않은 것은 갱신할 수 없다. 장치는 view마다 마지막 빌드의 개수와 flag를 기억하고 어긋나면 `InvalidArgument`로 거절한다.
- 기본 구현은 `Unsupported`다(D3D11, OpenGL ES, Metal, Null).

## 2.4 접근 상태

| 비트 | 이름 | 뜻 |
| --- | --- | --- |
| 15 | `ResourceAccess::AccelerationStructureRead` | ray query가 읽음, TLAS 빌드가 BLAS를 읽음 |
| 16 | `ResourceAccess::AccelerationStructureWrite` | 빌드가 씀(갱신은 읽기도 한다) |

- 두 비트는 가속 구조 버퍼에만 쓴다. 다른 접근과 함께 켜지 않는다. 텍스처에 쓰면 `InvalidArgument`다.
- 빌드 입력(정점, index, 인스턴스)은 `SrvCompute`다. scratch는 `UavCompute`다.
- 두 비트는 `ComputeQueueAccessMask`에 든다.
- `AccelerationStructureWrite` → `AccelerationStructureWrite`도 순서가 필요하다(UAV와 같다).

## 2.5 D3D12

- `ID3D12Device5`와 `ID3D12GraphicsCommandList4`를 쓴다. 장치 생성 때 Tier 1.1이면 얻고, 못 얻으면 `rayQuery`를 끈다.
- 저장소 버퍼는 `ALLOW_UNORDERED_ACCESS`와 처음 상태 `RAYTRACING_ACCELERATION_STRUCTURE`로 만들고 끝까지 그 상태다. 상태 전이를 내지 않는다. 쓰기 뒤의 읽기·쓰기는 UAV barrier다. TLAS가 여러 저장소의 BLAS를 읽으므로 자원을 가리지 않는 barrier 하나를 낸다. 빌드를 기록하지 않았으면 내지 않는다.
- view는 `D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE`이고 자원 인자는 null, 주소는 `Location`이다.
- 빌드 입력 버퍼는 `NON_PIXEL_SHADER_RESOURCE`, scratch는 `UNORDERED_ACCESS`를 요구한다.

## 2.6 Vulkan

- 확장 `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`와 그 선행(`VK_KHR_deferred_host_operations`, `VK_KHR_buffer_device_address`, `VK_EXT_descriptor_indexing`, `VK_KHR_spirv_1_4`, `VK_KHR_shader_float_controls`)이 모두 있고 기능 `accelerationStructure`, `rayQuery`, `bufferDeviceAddress`가 참일 때만 켠다. 하나라도 없으면 `rayQuery`는 거짓이다. 지금까지 "공개 여부"였던 값이 "켰는지"로 바뀐다.
- 셰이더의 SPIR-V 버전은 1.3 그대로다. `RayQuery`를 쓰는 셰이더가 `vulkan1.1` 대상으로 컴파일되고 검증을 통과하는 것을 DXC 1.9와 spirv-val로 확인했다(2026-12-26).
- 켜진 장치는 버퍼 메모리를 `VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT`로 잡고, 정점·index·셰이더 읽기·쓰기 버퍼에 device address와 빌드 입력 용도를 더한다. 꺼진 장치의 버퍼는 지금과 같다.
- 저장소와 `ShaderWrite` 버퍼는 메모리 정렬을 256 이상으로 올린다. scratch 주소의 정렬(`minAccelerationStructureScratchOffsetAlignment`, 명세 상한 256)이 버퍼 시작 주소에서도 지켜져야 하기 때문이다.
- view를 만들 때 `vkCreateAccelerationStructureKHR`로 객체를 만들고, view와 함께 회수한다.
- 접근 비트 둘의 단계는 읽기가 `ACCELERATION_STRUCTURE_BUILD | COMPUTE_SHADER | VERTEX_SHADER | FRAGMENT_SHADER`, 쓰기가 `ACCELERATION_STRUCTURE_BUILD`다.
- 빌드 명령은 버퍼 쓰기 명령(indirect 등)과 같은 방식으로 앞뒤에 넓은 barrier를 스스로 낸다. 앞은 "모든 쓰기 → 빌드의 읽기(입력 `SHADER_READ`, 가속 구조 읽기·쓰기)", 뒤는 "빌드의 쓰기 → 뒤의 모든 읽기와 빌드"다. 그래서 `SrvCompute`·`UavCompute`의 단계 대응과 업로드 barrier는 바꾸지 않는다.
