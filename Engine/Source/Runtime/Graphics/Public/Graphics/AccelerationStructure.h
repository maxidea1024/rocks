#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>

// 하드웨어 광선 추적의 가속 구조다(Docs/Design/RayScene 2장, UE RHIResources.h FRayTracingGeometry·
// FRayTracingScene 대응). 저장소는 BufferUsage::AccelerationStructure 버퍼이고, 그 버퍼의
// BufferViewKind::AccelerationStructure view 하나가 가속 구조 하나다. 하위(BLAS)는 메시의
// 삼각형을, 상위(TLAS)는 BLAS를 가리키는 인스턴스를 담는다. DeviceFeatures::rayQuery가 거짓인
// 장치는 모두 Unsupported다.
//
// 사용 예(메시 하나와 인스턴스 하나):
//   const RayTriangleGeometry triangles[] = {{.vertices = positions, .vertexCount = 24,
//                                             .indices = indices, .triangleCount = 12}};
//   auto sizes = device.QueryBottomLevelSizes(triangles, AccelerationStructureBuildFlags::
//                                             PreferFastTrace);
//   auto storage = device.CreateBuffer({sizes.Value().storageBytes,
//                                       BufferUsage::AccelerationStructure}, {});
//   BufferViewDesc view{.kind = BufferViewKind::AccelerationStructure,
//                       .elementCount = sizes.Value().storageBytes,
//                       .level = AccelerationStructureLevel::Bottom};
//   auto blas = device.CreateBufferView(storage.Value(), view);
//   BottomLevelBuild build{.destination = blas.Value(), .geometry = triangles,
//                          .scratch = scratch};
//   commands.BuildBottomLevels(Span<const BottomLevelBuild>(&build, 1));
//   instance.blasAddress = device.GetAccelerationStructureAddress(blas.Value()).Value();
namespace rocks::graphics {

// 가속 구조 빌드의 선택이다(UE ERayTracingAccelerationStructureFlags).
enum class AccelerationStructureBuildFlags : uint8 {
    None = 0,
    // 추적이 빠른 구조를 만든다. PreferFastBuild와 함께 켜지 않는다.
    PreferFastTrace = 1u << 0,
    // 빌드가 빠른 구조를 만든다(매 프레임 다시 빌드하는 메시).
    PreferFastBuild = 1u << 1,
    // 뒤에 BottomLevelBuild::update로 제자리에서 고칠 수 있다(정점만 움직이는 메시).
    AllowUpdate = 1u << 2
};

constexpr AccelerationStructureBuildFlags
operator|(AccelerationStructureBuildFlags left, AccelerationStructureBuildFlags right) noexcept {
    return static_cast<AccelerationStructureBuildFlags>(static_cast<uint8>(left) |
                                                        static_cast<uint8>(right));
}

constexpr bool HasBuildFlag(AccelerationStructureBuildFlags flags,
                            AccelerationStructureBuildFlags flag) noexcept {
    return (static_cast<uint8>(flags) & static_cast<uint8>(flag)) != 0;
}

// BLAS의 삼각형 구획 하나다. 위치는 float3이다. 버퍼에는 ShaderRead 용도가 있어야 한다.
struct RayTriangleGeometry {
    BufferHandle vertices;
    // 첫 위치의 byte와 정점 사이 byte다. 둘 다 4의 배수다.
    uint64 vertexOffset = 0;
    uint32 vertexStride = 12;
    // index가 가리킬 수 있는 정점 수다.
    uint32 vertexCount = 0;
    // null이면 정점 셋씩이 삼각형 하나다.
    BufferHandle indices;
    uint64 indexOffset = 0;
    IndexFormat indexFormat = IndexFormat::UInt32;
    uint32 triangleCount = 0;
    // 거짓이면 ray query가 후보로 넘기고 셰이더가 받을지 정한다(마스크 머티리얼).
    bool opaque = true;
};

// 가속 구조 하나가 쓰는 byte 수다. 셋 다 AccelerationStructureAlignment의 배수다.
struct AccelerationStructureSizes {
    uint64 storageBytes = 0;
    uint64 buildScratchBytes = 0;
    // AllowUpdate가 없으면 0이다.
    uint64 updateScratchBytes = 0;
};

// BLAS 하나의 빌드다(CommandContext::BuildBottomLevels).
struct BottomLevelBuild {
    // Bottom view다.
    BufferViewHandle destination;
    Span<const RayTriangleGeometry> geometry;
    AccelerationStructureBuildFlags flags = AccelerationStructureBuildFlags::PreferFastTrace;
    // ShaderWrite | Raw 버퍼와 그 안의 시작 byte다(AccelerationStructureAlignment의 배수). 크기는
    // buildScratchBytes(update면 updateScratchBytes) 이상 남아야 한다.
    BufferHandle scratch;
    uint64 scratchOffset = 0;
    // 참이면 destination을 제자리에서 고친다. 구획·정점·삼각형 수와 flags가 처음 빌드와 같아야
    // 하고, 처음 빌드에 AllowUpdate가 있어야 한다.
    bool update = false;
};

// RayInstance::flags의 bit다. 두 API의 값이 같다.
enum class RayInstanceFlags : uint8 {
    None = 0,
    // 앞뒤 면 가리기를 하지 않는다(양면 머티리얼).
    DisableTriangleCull = 1u << 0,
    // 반시계 방향이 앞면이다. 앞뒤는 물체 공간의 정점 순서로 정하므로 거울상 변환이 바꾸지 않는다.
    FrontCounterClockwise = 1u << 1,
    // 구획의 opaque 값을 무시하고 모두 불투명·모두 후보로 본다. 둘을 함께 켜지 않는다.
    ForceOpaque = 1u << 2,
    ForceNonOpaque = 1u << 3
};

constexpr RayInstanceFlags operator|(RayInstanceFlags left, RayInstanceFlags right) noexcept {
    return static_cast<RayInstanceFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

// RayInstance의 id·hitGroupOffset에 쓸 수 있는 가장 큰 값이다(24 bit).
inline constexpr uint32 MaxRayInstanceValue = (1u << 24) - 1;

// TLAS 인스턴스 하나다. GPU가 읽는 배치이고 D3D12와 Vulkan이 같다(64 byte).
struct RayInstance {
    // 물체 → 추적 공간의 3×4 행 우선 변환이다: 추적 공간 x = Σ transform[0][k] · p[k] +
    // transform[0][3].
    float transform[3][4] = {
        {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}};
    // 아래 24 bit는 셰이더가 읽는 번호(InstanceID), 위 8 bit는 광선 mask와 AND해 0이면 건너뛰는
    // mask다.
    uint32 idAndMask = 0;
    // 아래 24 bit는 InstanceContributionToHitGroupIndex, 위 8 bit는 RayInstanceFlags다.
    uint32 hitGroupOffsetAndFlags = 0;
    // Device::GetAccelerationStructureAddress가 준 BLAS 주소다. 0이면 아무것도 맞지 않는다.
    uint64 blasAddress = 0;

    void SetId(uint32 id, uint8 mask) noexcept {
        idAndMask = (id & MaxRayInstanceValue) | (static_cast<uint32>(mask) << 24);
    }

    void SetHitGroup(uint32 offset, RayInstanceFlags flags) noexcept {
        hitGroupOffsetAndFlags =
            (offset & MaxRayInstanceValue) | (static_cast<uint32>(flags) << 24);
    }
};

static_assert(sizeof(RayInstance) == 64, "RayInstance is a GPU layout shared by both APIs");

// 인스턴스 버퍼의 시작 byte 정렬이다.
inline constexpr uint64 RayInstanceOffsetAlignment = 16;

// TLAS 하나의 빌드다(CommandContext::BuildTopLevel).
struct TopLevelBuild {
    // Top view다.
    BufferViewHandle destination;
    // RayInstance 배열이다. ShaderRead 용도가 있어야 한다.
    BufferHandle instances;
    uint64 instanceOffset = 0;
    // 0이면 아무것도 맞지 않는 TLAS다.
    uint32 instanceCount = 0;
    AccelerationStructureBuildFlags flags = AccelerationStructureBuildFlags::PreferFastTrace;
    BufferHandle scratch;
    uint64 scratchOffset = 0;
};

// --- 장치와 무관한 규칙(backend가 기록 전에 부른다) ---
//
// 위반은 모두 InvalidArgument다. 버퍼 내용(index 값의 범위, 인스턴스의 주소)은 검사하지 않는다.

// flags의 조합이다: 모르는 bit, PreferFastTrace와 PreferFastBuild를 함께 켬.
ROCKS_GRAPHICS_API Result<void>
ValidateAccelerationStructureFlags(AccelerationStructureBuildFlags flags) noexcept;

// 구획의 값이다: 정점 버퍼가 null, 정렬 위반, stride가 12보다 작음, 삼각형이 0개이거나
// MaxRayTriangleCount 초과, index 없이 정점 수가 삼각형 × 3보다 적음, 정점 0개.
ROCKS_GRAPHICS_API Result<void>
ValidateRayTriangleGeometry(const RayTriangleGeometry& geometry) noexcept;

// 구획이 읽는 범위가 버퍼 안이고 버퍼에 ShaderRead가 있는지다. index가 없으면 indices는 보지
// 않는다.
ROCKS_GRAPHICS_API Result<void> ValidateRayTriangleBuffers(const RayTriangleGeometry& geometry,
                                                           const BufferDesc& vertices,
                                                           const BufferDesc& indices) noexcept;

// BLAS 빌드 하나의 값이다: 구획이 없거나 하나라도 규칙 위반, flags 위반, destination·scratch가
// null, scratchOffset 정렬 위반, AllowUpdate 없는 update.
ROCKS_GRAPHICS_API Result<void> ValidateBottomLevelBuild(const BottomLevelBuild& build) noexcept;

// TLAS 빌드의 값이다: flags 위반이거나 AllowUpdate, null handle, 정렬 위반, instanceCount가
// MaxRayInstanceValue 초과.
ROCKS_GRAPHICS_API Result<void> ValidateTopLevelBuild(const TopLevelBuild& build) noexcept;

// instances의 범위와 용도다.
ROCKS_GRAPHICS_API Result<void> ValidateRayInstanceBuffer(const TopLevelBuild& build,
                                                          const BufferDesc& instances) noexcept;

// scratch의 용도(ShaderWrite와, Raw 또는 Structured)와 남은 크기다.
ROCKS_GRAPHICS_API Result<void> ValidateBuildScratch(const BufferDesc& scratch, uint64 offset,
                                                     uint64 requiredBytes) noexcept;

// 빌드 하나가 쓰는 버퍼 구간이다(저장소 또는 scratch).
struct BuildMemoryRange {
    BufferHandle buffer;
    uint64 offset = 0;
    uint64 bytes = 0;
};

// 한 명령 안의 빌드는 순서가 없으므로 쓰는 구간이 겹치면 InvalidArgument다. ranges를 정렬한다.
ROCKS_GRAPHICS_API Result<void> CheckBuildRangesDisjoint(Span<BuildMemoryRange> ranges) noexcept;

// 갱신이 처음 빌드와 같은 모양인지 대조하는 값이다: 구획마다의 정점·삼각형 수, index 형식과
// 유무, opaque, 그리고 flags. 0이 아니다. destination이 마지막에 빌드된 값과 다르면 backend가
// 갱신을 거절한다.
ROCKS_GRAPHICS_API uint64 BottomLevelSignature(Span<const RayTriangleGeometry> geometry,
                                               AccelerationStructureBuildFlags flags) noexcept;

// BLAS 하나의 삼각형 상한이다(D3D12_RAYTRACING_MAX_PRIMITIVES_PER_BOTTOM_LEVEL_ACCELERATION_
// STRUCTURE와 Vulkan maxPrimitiveCount의 보장 값이 같다).
inline constexpr uint32 MaxRayTriangleCount = (1u << 29) - 1;

} // namespace rocks::graphics
