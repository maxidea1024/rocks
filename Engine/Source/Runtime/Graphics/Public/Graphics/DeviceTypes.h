#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/PipelineState.h>
#include <Graphics/ShaderCode.h>
#include <GraphicsTypes/ChannelSwizzle.h>
#include <GraphicsTypes/GraphicsBackend.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>
#include <GraphicsTypes/TextureDimension.h>
#include <GraphicsTypes/VertexFormat.h>

// 그래픽 장치 계약의 값 타입(handle·장치·자원 설정)이다. backend와 무관하며 API 객체를 담지
// 않는다. 픽셀 형식·샘플러는 GraphicsTypes 모듈에 있다.
namespace rocks::graphics {

// 그래픽 backend(Backend·BackendName)는 GraphicsTypes/GraphicsBackend.h에 있다(쿠커도 쓴다).

class VulkanExtensionRequests;

// backend 장치가 받는 셰이더 코드 종류다(D3D12 Dxil, D3D11 Dxbc, OpenGL Essl, Vulkan Spirv, Metal
// Metallib).
constexpr ShaderCodeKind ShaderCodeKindOf(Backend backend) noexcept {
    switch (backend) {
    case Backend::D3D12:
        return ShaderCodeKind::Dxil;
    case Backend::D3D11:
        return ShaderCodeKind::Dxbc;
    case Backend::OpenGL:
        return ShaderCodeKind::Essl;
    case Backend::Vulkan:
        return ShaderCodeKind::Spirv;
    case Backend::Metal:
        return ShaderCodeKind::Metallib;
    }

    return ShaderCodeKind::Metallib;
}

// 자원 handle이다. 발급한 장치 안에서만 의미가 있으며 파괴 후에는 stale이 된다(slot+generation).
struct BufferHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const BufferHandle&) const noexcept = default;
};

struct TextureHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const TextureHandle&) const noexcept = default;
};

struct PipelineHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const PipelineHandle&) const noexcept = default;
};

struct SwapChainHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const SwapChainHandle&) const noexcept = default;
};

// 장치 생성 설정이다.
struct DeviceDesc {
    // API 검증 계층(D3D12·D3D11 debug layer, Vulkan VK_LAYER_KHRONOS_validation, GL debug
    // context)을 켠다. 없으면 켜지 않고 계속한다.
    bool enableValidation = false;
    // GPU 기반 검증(D3D12 GPU-based validation)을 켠다. 켜면 enableValidation도 켠 것으로 본다(UE
    // 5.8 `-gpuvalidation`과 같다, D3D12Adapter.cpp CreateRootDevice). 셰이더에 검사 코드를 넣어
    // GPU 실행 중 자원 상태·초기화 안 된 placed 자원 접근·descriptor 오류를 잡으므로 아주 느리다.
    // 진단 실행 전용이다. 지금은 D3D12만 쓰고 다른 backend는 무시한다. debug layer 쪽 기능이
    // 없으면(ID3D12Debug1 없음) 켜지 않고 경고를 남긴 뒤 계속한다.
    bool enableGpuValidation = false;
    // 하드웨어 대신 소프트웨어 장치를 쓴다(D3D12·D3D11 WARP, Vulkan CPU 장치 — lavapipe·SwiftShader
    // 같은 소프트웨어 ICD). 헤드리스 CI 검증용이다. Vulkan은 CPU 장치가 없으면 Unsupported다.
    // OpenGL은 무시한다.
    bool preferSoftware = false;
    // 업로드 ring 크기다. 생성 초기 데이터·내용 갱신이 이 ring을 거친다. 0이면
    // DefaultUploadRingBytes로 시작해 모자랄 때마다 두 배로, MaxUploadRingBytes까지 키운다. 값을
    // 주면 그 크기로 고정하고, 꽉 차면 GPU가 앞 업로드를 끝낼 때까지 기다린다.
    uint64 uploadRingBytes = 0;
    // 스트리밍 staging pool 예산이다(0이면 DefaultStagingBudgetBytes).
    uint64 stagingBudgetBytes = 0;
    // 외부 SDK가 켜 달라는 Vulkan 확장 등록부다(Graphics/VulkanExtensionRequests.h — 호스트
    // 서비스, null이면 요청 없음). Vulkan만 쓰며 장치 생성 동안만 읽는다. 지원하지 않는 이름은
    // 경고를 남기고 빼고 계속한다(그 SDK의 기능 확인이 실패를 낸다).
    const VulkanExtensionRequests* vulkanExtensions = nullptr;
};

// 장치 생성 실패의 원인 기록이다(Docs/Design/LoggingSystem.ko.md 13절). 호출자 스택에 두고 생성
// 함수에 넘긴다. 힙을 쓰지 않으며 문자열은 영어 UTF-8이고 넘치면 자른다(truncated).
//
// 사용 예:
//   DeviceCreateReport report;
//   auto created = CreateD3D11Device(allocator, desc, &report);
//   if (!created) {
//       // report.stage = "D3D11CreateDevice", report.nativeCode = HRESULT, report.detail = 설명
//   }
struct DeviceCreateReport {
    // 생성 함수가 돌려준 오류와 같다(성공이면 None).
    ErrorCode code = ErrorCode::None;
    // 원본 API 오류다(HRESULT, GL error). 없으면 0이다.
    int64 nativeCode = 0;
    // 실패한 단계 이름(API 호출 이름 등)이다.
    char stage[48]{};
    // 사람이 읽는 설명이다(후보별 시도 결과 등).
    char detail[512]{};
    // stage·detail을 자른 적이 있는지다.
    bool truncated = false;
};

// 창에 그리기 위한 OS 표면이다. Windows: window = HWND, instance = HINSTANCE.
struct NativeSurface {
    void* window = nullptr;
    void* instance = nullptr;
};

// 스왑체인의 값을 화면이 푸는 방법이다(Renderer 51.8.16절 PP5d2).
enum class SwapChainColorSpace : uint8 {
    // SDR이다. sRGB 원색, 쓰기 때 sRGB 곡선으로 부호화한다.
    Srgb,
    // HDR10이다. Rec.2020 원색, 셰이더가 PQ(ST 2084, 1 = 10000 nit)로 부호화해서 쓴다.
    Hdr10,
    // scRGB다. sRGB 원색의 선형 값이고 1은 80 nit다. 1보다 크거나 음수인 값도 쓴다.
    ScRgb
};

constexpr bool IsValidSwapChainColorSpace(SwapChainColorSpace colorSpace) noexcept {
    return colorSpace <= SwapChainColorSpace::ScRgb;
}

// colorSpace의 스왑체인에 그리는 패스의 색 형식이다. 스왑체인에 그리는 파이프라인의 색 0 형식은
// 이 값이어야 한다.
//
// 사용 예:
//   pipelineDesc.colorFormats[0] = SwapChainFormat(SwapChainColorSpace::Hdr10); // RGB10A2Unorm
constexpr PixelFormat SwapChainFormat(SwapChainColorSpace colorSpace) noexcept {
    return colorSpace == SwapChainColorSpace::Hdr10   ? PixelFormat::RGB10A2Unorm
           : colorSpace == SwapChainColorSpace::ScRgb ? PixelFormat::RGBA16Float
                                                      : PixelFormat::RGBA8UnormSrgb;
}

// 버퍼 자체의 형식이다. flip model 버퍼는 sRGB 형식을 받지 않으므로 Srgb는 RGBA8Unorm 버퍼에
// SwapChainFormat의 view로 그린다. backend가 쓴다.
constexpr PixelFormat SwapChainBufferFormat(SwapChainColorSpace colorSpace) noexcept {
    return colorSpace == SwapChainColorSpace::Srgb ? PixelFormat::RGBA8Unorm
                                                   : SwapChainFormat(colorSpace);
}

// 스왑체인의 버퍼 수의 범위다(SwapChainDesc::bufferCount).
inline constexpr uint32 MinSwapChainBuffers = 2;
inline constexpr uint32 MaxSwapChainBuffers = 3;

constexpr bool IsValidSwapChainBufferCount(uint32 count) noexcept {
    return count >= MinSwapChainBuffers && count <= MaxSwapChainBuffers;
}

struct SwapChainDesc {
    NativeSurface surface;
    uint32 width = 0;
    uint32 height = 0;
    // 수직 동기화로 present한다.
    bool vsync = true;
    // 표시와 그리기가 돌려 쓰는 버퍼 수다(MinSwapChainBuffers–MaxSwapChainBuffers). 3이면 화면에
    // 나갈 차례를 기다리는 그림이 있어도 다음 그림을 그릴 버퍼가 남아 GPU가 덜 논다. 대신 그림 한
    // 장의 메모리를 더 쓰고, 수직 동기화에서 입력이 한 프레임까지 더 늦게 보일 수 있다. D3D12와
    // D3D11의 Direct가 쓴다. Vulkan은 늘 3개를 요청하고, 나머지 backend는 OS가 정한다. 범위 밖이면
    // 만들기가 InvalidArgument다.
    uint32 bufferCount = MinSwapChainBuffers;
    // 창이나 화면이 받지 않으면 만들기가 Unsupported다(SDR로 바꾸지 않는다). 있는 스왑체인은
    // Device::SetSwapChainColorSpace로 바꾼다.
    SwapChainColorSpace colorSpace = SwapChainColorSpace::Srgb;
};

// 스왑체인을 내보내는 방식이다(Renderer 57.6절).
enum class SwapChainPresentMode : uint8 {
    // 백버퍼에 그리고 EndFrame이 내보낸다(BeginFrame).
    Direct,
    // 장치가 준 텍스처에 생성 프레임과 그린 프레임을 그리고 표시 스레드가 간격을 맞춰
    // 내보낸다(AcquirePacedFrame·PresentPaced).
    Paced
};

constexpr bool IsValidSwapChainPresentMode(SwapChainPresentMode mode) noexcept {
    return mode <= SwapChainPresentMode::Paced;
}

// 스왑체인의 창이 놓인 화면이다(Renderer 51.8.16절 PP5d2). 화면이 알리지 않은 값은 기본값이다.
struct SwapChainDisplay {
    // 화면이 지금 HDR로 켜져 있는가다.
    bool hdr = false;
    // 가장 어두운 휘도, 작은 영역과 화면 전체의 가장 밝은 휘도(nit)다.
    float minNits = 0.0f;
    float maxNits = 1000.0f;
    float maxFullFrameNits = 600.0f;
    // 원색과 흰색의 CIE 1931 xy다. 기본값은 P3-D65다.
    float red[2] = {0.680f, 0.320f};
    float green[2] = {0.265f, 0.690f};
    float blue[2] = {0.150f, 0.060f};
    float white[2] = {0.3127f, 0.3290f};

    bool operator==(const SwapChainDisplay&) const noexcept = default;
};

// 버퍼 용도다(RenderBase 4.4절 GX2, UE EBufferUsageFlags 대응). 여러 비트를 OR로 묶는다. 정점
// 버퍼는 SetVertexBuffers, index 버퍼는 SetIndexBuffer로 묶고, 셰이더 읽기·쓰기는 버퍼 view
// (CreateBufferView)로 묶는다. 조합 규칙은 ValidateBufferDesc다.
enum class BufferUsage : uint16 {
    None = 0,
    Vertex = 1u << 0,
    Index = 1u << 1,
    // 상수 버퍼다. 다른 용도와 묶지 않고 크기는 16 byte 배수다(D3D11 bind 규칙). 묶기는 GX6이다.
    Constant = 1u << 2,
    // 간접 그리기·dispatch 인자(uint32 배열)다. 명령은 GX4다.
    Indirect = 1u << 3,
    // 셰이더 읽기 view(SRV)를 만들 수 있다.
    ShaderRead = 1u << 4,
    // 셰이더 쓰기 view(UAV)를 만들 수 있다.
    ShaderWrite = 1u << 5,
    // 구조화 버퍼다(원소 크기 BufferDesc::stride). 구조화 view만 만들 수 있다.
    Structured = 1u << 6,
    // byte address(raw) view를 만들 수 있다(UE ByteAddressBuffer). typed view도 만들 수 있다.
    Raw = 1u << 7,
    // 광선 추적 가속 구조의 저장소다(Graphics/AccelerationStructure.h). 다른 용도와 묶지 않고
    // 크기는 AccelerationStructureAlignment 배수다. 빌드 명령만 쓴다: 초기 데이터, 업로드, 복사,
    // readback, transient heap을 받지 않는다. DeviceFeatures::rayQuery가 있어야 한다.
    AccelerationStructure = 1u << 8
};

constexpr BufferUsage operator|(BufferUsage left, BufferUsage right) noexcept {
    return static_cast<BufferUsage>(static_cast<uint16>(left) | static_cast<uint16>(right));
}

constexpr BufferUsage operator&(BufferUsage left, BufferUsage right) noexcept {
    return static_cast<BufferUsage>(static_cast<uint16>(left) & static_cast<uint16>(right));
}

// usage에 flags 가운데 하나라도 있는지다.
constexpr bool HasAnyBufferUsage(BufferUsage usage, BufferUsage flags) noexcept {
    return (usage & flags) != BufferUsage::None;
}

// 구조화 버퍼 원소의 최대 byte다(D3D11 StructureByteStride 상한 2048).
inline constexpr uint32 MaxStructuredStride = 2048;
// 가속 구조의 시작 byte와 크기, scratch 시작 byte의 정렬이다. 두 API의 요구가 이 값 이하다.
inline constexpr uint64 AccelerationStructureAlignment = 256;
// raw view 시작 byte 정렬이다(UE RHIResources.cpp:238과 같은 공통 규칙).
inline constexpr uint64 RawViewOffsetAlignment = 16;

// 버퍼 설정이다.
//
// 사용 예(광원 데이터 typed buffer, PS가 Buffer<float4>로 읽는다):
//   BufferDesc desc;
//   desc.size = lightCount * 16;
//   desc.usage = BufferUsage::ShaderRead | BufferUsage::ShaderWrite;
//   auto lights = device.CreateBuffer(desc, bytes);
//
// 사용 예(구조화 버퍼, 원소 32 byte):
//   desc.usage = BufferUsage::ShaderRead | BufferUsage::Structured;
//   desc.stride = 32;
//
// AccelerationStructure 버퍼는 initial이 비어 있어야 한다(Device::CreateBuffer).
struct BufferDesc {
    uint64 size = 0;
    BufferUsage usage = BufferUsage::Vertex;
    // 구조화 버퍼 원소 byte다. Structured일 때만 0이 아니다.
    uint32 stride = 0;
};

// 장치와 무관한 버퍼 설정 규칙이다(backend가 생성 전에 부른다). 위반은 InvalidArgument다:
// - size 0, usage None 또는 모르는 비트
// - Constant를 다른 용도와 묶음, Constant 크기가 16 byte 배수가 아님
// - Structured와 Raw를 함께 씀
// - Structured인데 stride가 0·4 byte 배수 아님·MaxStructuredStride 초과·size가 stride 배수 아님,
//   ShaderRead·ShaderWrite가 없음, Vertex·Index·Indirect와 묶음(D3D11 구조화 버퍼 제약)
// - Structured가 아닌데 stride가 0이 아님
// - Raw인데 ShaderRead·ShaderWrite가 없거나 size가 4 byte 배수가 아님
// - Indirect인데 size가 4 byte 배수가 아님
// - AccelerationStructure를 다른 용도와 묶음, 크기가 AccelerationStructureAlignment 배수가 아님
// 장치 한도(DeviceLimits::bufferBytes)는 backend가 따로 보고 넘으면 Unsupported다.
ROCKS_GRAPHICS_API Result<void> ValidateBufferDesc(const BufferDesc& desc) noexcept;

// 버퍼 내용을 업로드·복사·readback할 수 있는가다. 가속 구조 저장소는 장치만 아는 배치라 거짓이고,
// backend는 그 호출을 InvalidArgument로 거절한다.
constexpr bool AllowsBufferTransfer(BufferUsage usage) noexcept {
    return !HasAnyBufferUsage(usage, BufferUsage::AccelerationStructure);
}

// 버퍼 view 종류다(UE EBufferType 대응).
enum class BufferViewKind : uint8 {
    // 형식 지정 원소(HLSL Buffer<T>·RWBuffer<T>, GLSL ES samplerBuffer·imageBuffer)
    Typed,
    // 구조화 원소(StructuredBuffer<T>, GLSL ES std430 storage block)
    Structured,
    // 32-bit 단위 byte address(ByteAddressBuffer, GLSL ES uint 배열 storage block)
    Raw,
    // 가속 구조 하나(RaytracingAccelerationStructure)다. 원소는 byte이고 범위는 그 구조가 쓰는
    // 저장소 구간이다.
    AccelerationStructure
};

// 가속 구조의 층이다(Graphics/AccelerationStructure.h).
enum class AccelerationStructureLevel : uint8 {
    // 삼각형을 담는다(BLAS).
    Bottom,
    // BLAS를 가리키는 인스턴스를 담는다(TLAS). 셰이더는 이것만 추적한다.
    Top
};

// view 접근이다. Read는 SRV, ReadWrite는 UAV다.
enum class ViewAccess : uint8 {
    Read,
    ReadWrite
};

// 버퍼 view handle이다(Device::CreateBufferView). Retire로 놓는다.
struct BufferViewHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const BufferViewHandle&) const noexcept = default;
};

// 버퍼 view 설정이다. 범위는 원소 단위이며 원소 byte는 종류가 정한다(Typed: 형식 블록 byte,
// Structured: 버퍼 stride, Raw: 4, AccelerationStructure: 1).
//
// 사용 예(RGBA32Float typed SRV, 버퍼 전체):
//   BufferViewDesc view;
//   view.kind = BufferViewKind::Typed;
//   view.format = PixelFormat::RGBA32Float;
//   auto srv = device.CreateBufferView(lights.Value(), view);
//   commands.SetBufferView(0, srv.Value());
struct BufferViewDesc {
    BufferViewKind kind = BufferViewKind::Typed;
    ViewAccess access = ViewAccess::Read;
    // Typed만 쓴다. 나머지 종류는 Unknown이어야 한다.
    PixelFormat format = PixelFormat::Unknown;
    // 시작 byte다. 원소 byte 배수여야 하고 Raw는 RawViewOffsetAlignment 배수다. 장치 정렬
    // (DeviceLimits::texelBufferOffsetAlignment·storageBufferOffsetAlignment)도 따른다.
    uint64 offset = 0;
    // 원소 수다. 0이면 버퍼 끝까지이며 그때 offset은 0이어야 한다(UE와 같은 규칙).
    uint64 elementCount = 0;
    // AccelerationStructure만 쓴다.
    AccelerationStructureLevel level = AccelerationStructureLevel::Bottom;
};

// 규칙을 통과한 view 범위다.
struct ResolvedBufferView {
    uint64 offset = 0;
    uint64 elementCount = 0;
    uint32 elementBytes = 0;

    uint64 Bytes() const noexcept {
        return elementCount * elementBytes;
    }
};

// 장치와 무관한 view 규칙이다(backend가 생성 전에 부른다). 위반은 InvalidArgument다:
// - 모르는 kind·access
// - Read인데 버퍼에 ShaderRead가 없음, ReadWrite인데 ShaderWrite가 없음
// - Typed: 구조화 버퍼, 형식이 무효·비압축 단일 plane 색 형식이 아님
// - Structured: 구조화 버퍼가 아님, 형식 지정
// - Raw: Raw 버퍼가 아님, 형식 지정, offset이 16 byte 배수가 아님
// - AccelerationStructure: 가속 구조 버퍼가 아님, 형식 지정, ReadWrite, 모르는 level, offset이나
//   크기가 AccelerationStructureAlignment 배수가 아님
// - offset이 원소 byte 배수가 아니거나 버퍼 밖, elementCount 0인데 offset이 0이 아님, 범위가 버퍼
//   끝을 넘음
ROCKS_GRAPHICS_API Result<ResolvedBufferView>
ResolveBufferView(const BufferDesc& buffer, const BufferViewDesc& view) noexcept;

// 장치 한도로 view를 검사한다(backend가 ResolveBufferView 다음에 부른다). formatCaps는 view 형식의
// 이 장치 능력이다(Typed만 본다). 실패: 시작 byte가 장치 정렬(texelBufferOffsetAlignment·
// storageBufferOffsetAlignment) 배수가 아니면 InvalidArgument, Typed 형식에 TexelBufferRead(Read)·
// TexelBufferWrite(ReadWrite) 능력이 없거나 원소 수가 texelBufferElements를 넘거나 구조화·raw
// 범위가 storageBufferBytes를 넘으면 Unsupported(다른 형식·범위로 바꾸지 않는다). Vulkan backend는
// 여기에 더해 버퍼의 모든 texel 용도 능력을 요구한다(Device::CreateBufferView 주석).
ROCKS_GRAPHICS_API Result<void> CheckBufferViewLimits(const DeviceLimits& limits,
                                                      PixelFormatCaps formatCaps,
                                                      const BufferViewDesc& view,
                                                      const ResolvedBufferView& resolved) noexcept;

// 그리기에 묶는 버퍼 view slot 수다(GX6 파라미터 바인딩 전의 개발 경로 고정 slot, PipelineDesc
// 주석). slot과 셰이더 자원은 이름 테이블(PipelineBindingNames)로 잇고 backend 위치는 셰이더
// layout이 정한다.
inline constexpr uint32 MaxDrawBufferViews = 24;
static_assert(MaxDrawBufferViews == MaxPipelineNamedSlots,
              "named pipeline slots must cover every draw buffer view slot");

// 파이프라인이 읽는 버퍼 view slot 배치다. 셰이더 바인딩 layout(모양·원소 타입·구조화 stride)으로
// 채우고(Graphics/ShaderBindings.h ResolvePipelineSlots), 그리기 때 묶인 view가 배치를 채우는지
// 본다 (DrawBufferSlotsSatisfied).
struct DrawBufferSlots {
    // slot n을 셰이더가 읽으면 비트 n이다.
    uint32 usedMask = 0;
    BufferViewKind kinds[MaxDrawBufferViews] = {};
    // Typed slot이 돌려주는 값 계열이다(view 형식의 PixelFormatInfo::shaderType과 같아야 한다).
    PixelShaderType typedShaderTypes[MaxDrawBufferViews] = {};
    // Structured slot의 셰이더 선언 원소 byte다(리플렉션이 알려 주지 않으면 0, 그때는 대조하지
    // 않는다).
    uint32 structureStrides[MaxDrawBufferViews] = {};
};

// 리플렉션한 slot 하나를 배치에 더한다(backend 공용). 같은 slot을 다른 단계가 이미 쓰면 종류·값
// 계열·구조화 stride(둘 다 알 때)가 같아야 하고, 다르면 거짓이다(backend는 InvalidArgument로
// 거부한다). stride는 Structured slot의 셰이더 선언 원소 byte이고 모르면 0이다.
ROCKS_GRAPHICS_API bool AddDrawBufferSlot(DrawBufferSlots& slots, uint32 slot, BufferViewKind kind,
                                          PixelShaderType type, uint32 stride = 0) noexcept;

// 그리기에 묶인 view 하나의 요약이다(backend가 view 기록에서 만든다). bound가 거짓이면 묶인 것이
// 없다. stride는 Structured view의 원소 byte(BufferDesc::stride)다.
struct BoundBufferViewInfo {
    bool bound = false;
    BufferViewKind kind = BufferViewKind::Typed;
    PixelShaderType shaderType = PixelShaderType::None;
    uint32 stride = 0;
};

// slots가 읽는 모든 slot에 같은 종류(Typed는 같은 값 계열, Structured는 셰이더가 선언한 stride를
// 알 때 같은 원소 byte)의 view가 묶였는지다. 아니면 backend는 그 그리기를 무시하고 IgnoredDraws를
// 올린다.
ROCKS_GRAPHICS_API bool
DrawBufferSlotsSatisfied(const DrawBufferSlots& slots,
                         const BoundBufferViewInfo (&bound)[MaxDrawBufferViews]) noexcept;

// 텍스처·샘플러 slot 번호(값 1 slot = backend 위치, ShaderSystem 16.1절 SSD30)의 상한이다
// (RenderBase 9.13절 1항). Vulkan은 binding을 종류 순서(상수 버퍼 → 구조화 → storage image → SRV
// 텍스처 → 샘플러)로 이어 매기므로 가장 넓은 형식 VULKAN_SM5의 상한 합 12 + 4 + 4 + 128 + 16이
// 가장 큰 번호다. D3D register(t 128·s 16)와 GLES 유닛(PS 0–15·VS 16–31)은 그 안이다.
inline constexpr uint32 MaxResourceSlots = 164;
// 단계 하나가 읽는 SRV 텍스처(typed buffer SRV 포함)·샘플러 수 상한이다(가장 넓은 형식 정의의
// sampledTextures 128·samplers 16).
inline constexpr uint32 MaxStageTextures = 128;
inline constexpr uint32 MaxStageSamplers = 16;

// 묶을 텍스처(또는 view) 하나의 요약이다(Device::GetTextureViewInfo — 자원 묶음 검증, RenderBase
// 9.13절 6항).
struct TextureViewInfo {
    // 셰이더가 보는 차원·형식이다(view면 view의 값).
    TextureDimension dimension = TextureDimension::Texture2D;
    PixelFormat format = PixelFormat::Unknown;
    uint32 sampleCount = 1;
    // ReadWrite view(SetWritableTexture 전용)다.
    ViewAccess access = ViewAccess::Read;
    // SRV가 있다(형식이 Sampled). 거짓이면 SetTexture가 대체 텍스처로 대신한다.
    bool sampled = false;
    // 묶을 때의 기본 샘플러(TextureDesc::sampler — view면 원 텍스처의 값)가 비교 샘플러다.
    bool comparison = false;
};

// 묶을 버퍼 view 하나의 요약이다(Device::GetBufferViewInfo).
struct BufferViewInfo {
    BufferViewKind kind = BufferViewKind::Typed;
    ViewAccess access = ViewAccess::Read;
    // Typed view 형식의 값 계열이다(그 밖은 None).
    PixelShaderType shaderType = PixelShaderType::None;
    // Structured view의 원소 byte(BufferDesc::stride)다(그 밖은 0).
    uint32 stride = 0;
};

// 텍스처 용도 비트 묶음이다(UE ETextureCreateFlags의 ShaderResource·RenderTargetable·
// DepthStencilTargetable·UAV 대응, RenderBase 4.4절 텍스처 GX2 나머지 A부). 받는 조합은 여섯이다:
// Sampled, RenderTarget, DepthStencil, Storage, RenderTarget | Storage, CopyDestination. 그 밖은
// InvalidArgument다(ValidateTextureDesc). 초기 픽셀은 Sampled만 받는다(TakesInitialPixels).
// 나머지는 초기 픽셀이 없고 처음 내용은 정해지지 않으며 늘 샘플할 수 있다. 판정은 HasTextureUsage로
// 비트를 본다.
//
// 사용 예(후처리 compute가 쓰는 렌더 타깃):
//   desc.usage = TextureUsage::RenderTarget | TextureUsage::Storage;
enum class TextureUsage : uint8 {
    None = 0,
    // 셰이더에서 샘플링만 한다(초기 픽셀이 필요하다 — TextureDesc::deferredContents면 나중에
    // 채운다. 다른 비트와 묶지 않는다). 형식 능력 Sampled가 필요하고 mip이 2개 이상이면 Mipmaps도
    // 필요하다.
    Sampled = 1u << 0,
    // 색 attachment로 그린다. 형식 능력 RenderTarget·Sampled가 필요하다.
    RenderTarget = 1u << 1,
    // 깊이·스텐실 attachment다(다른 비트와 묶지 않는다). 형식 능력 DepthStencil이 필요하고, 형식이
    // Sampled면 깊이 plane을 샘플할 수 있다. 3D는 없다.
    DepthStencil = 1u << 2,
    // 셰이더가 읽고(SRV) 쓰는(UAV, 쓰기 view) 텍스처다. 차원은 2D·2D 배열·3D·cube·cube 배열이고
    // cube 계열의 쓰기 view는 면 단위 2D 배열이다. 형식 능력 Sampled·StorageWrite가 필요하다
    // (RenderBase 4.4절 텍스처 GX2 A부, HZB·compute 후처리). MSAA와 묶지 않는다.
    Storage = 1u << 3,
    // 셰이더가 읽고 내용은 복사(CommandContext::CopyTexture·CopyTextureRegion)와
    // 업데이트(Device::UpdateTexture 계열)로만 채운다. 초기 픽셀이 없어 큰 텍스처를 0으로 채워
    // 올리지 않아도 되고, 렌더 타깃도 Storage도 될 수 없는 블록 압축 형식도 된다. 다른 비트와 묶지
    // 않고, 색과 블록 압축 형식만 받는다. 형식 능력은 Sampled와 같다. 아직 채우지 않은 자리의 값은
    // 정해지지 않으므로 읽는 쪽이 피한다(예: 가상 텍스처 풀 — 페이지 테이블이 가리키는 타일만
    // 읽는다).
    CopyDestination = 1u << 4
};

constexpr TextureUsage operator|(TextureUsage left, TextureUsage right) noexcept {
    return static_cast<TextureUsage>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr TextureUsage operator&(TextureUsage left, TextureUsage right) noexcept {
    return static_cast<TextureUsage>(static_cast<uint8>(left) & static_cast<uint8>(right));
}

// usage에 flags 비트가 하나라도 있는지다.
constexpr bool HasTextureUsage(TextureUsage usage, TextureUsage flags) noexcept {
    return (usage & flags) != TextureUsage::None;
}

// 받는 용도 조합인지다(위 여섯).
constexpr bool IsValidTextureUsage(TextureUsage usage) noexcept {
    return usage == TextureUsage::Sampled || usage == TextureUsage::RenderTarget ||
           usage == TextureUsage::DepthStencil || usage == TextureUsage::Storage ||
           usage == (TextureUsage::RenderTarget | TextureUsage::Storage) ||
           usage == TextureUsage::CopyDestination;
}

// 만들 때 초기 픽셀(TextureDataBytes 크기)을 받는 용도인지다. 거짓인 용도에는 빈 Span을 준다.
constexpr bool TakesInitialPixels(TextureUsage usage) noexcept {
    return usage == TextureUsage::Sampled;
}

// 텍스처 설정이다(AssetSystem A0-G 차원·swizzle·샘플러).
//
// 차원(dimension)과 크기:
// - Texture2D: width × height. depth·arraySize는 1이다.
// - Texture2DArray: width × height × arraySize 층.
// - Texture3D: width × height × depth. mip마다 세 축이 모두 절반으로 준다.
// - TextureCube: 한 변 width(= height)의 6면(CubeFace 순서, UE·D3D 규약).
// - TextureCubeArray: cube arraySize개(면 6 × arraySize). 장치 기능 DeviceFeatures::
//   textureCubeArray가 필요하다.
// subresource(전이·상태 추적 단위)는 mip × slice다. slice는 배열 층·cube 면(cube array는 cube
// c의 면 f가 c × 6 + f)이고 3D는 slice가 하나(깊이 면은 subresource가 아니다)다
// (TextureSliceCount).
//
// 초기 픽셀 배치(Sampled): mip 0부터 mipLevels개를 빈틈 없이 잇는다(mip 우선). mip 하나는 그 mip의
// 2D 이미지 TextureMipImageCount개(배열 층·cube 면 순서, 3D는 깊이 면 z = 0부터)를 잇고, 이미지
// 하나는 MipExtent(width, level) × MipExtent(height, level) 픽셀(블록 형식은 블록 행 단위), 첫 행이
// 위, 행 사이 padding이 없다. 다중 plane 형식은 이미지 안에서 plane 0 다음 plane 1이다. 전체 크기는
// TextureDataBytes, mip 하나는 TextureMipBytes다. UpdateTexture·UploadTextureFromStaging·
// ReadTexture도 mip 하나 전체(모든 slice)를 같은 배치로 다룬다. 장치가 대응하지 않는 형식·차원은
// 생성이 Unsupported다(Docs/Design/PixelFormat 8.3절).
//
// 사용 예(6면 cube, mip 하나, 면마다 64×64 RGBA8):
//   TextureDesc desc;
//   desc.dimension = TextureDimension::TextureCube;
//   desc.width = desc.height = 64;
//   desc.format = PixelFormat::RGBA8Unorm;
//   auto cube = device.CreateTexture(desc, faces);   // faces: 6 × 64 × 64 × 4 byte, +X 면부터
struct TextureDesc {
    TextureDimension dimension = TextureDimension::Texture2D;
    uint32 width = 0;
    uint32 height = 0;
    // Texture3D의 깊이다. 다른 차원은 1이다.
    uint32 depth = 1;
    // Texture2DArray의 층 수, TextureCubeArray의 cube 수다. 다른 차원은 1이다.
    uint32 arraySize = 1;
    PixelFormat format = PixelFormat::RGBA8UnormSrgb;
    TextureUsage usage = TextureUsage::Sampled;
    // 1–TextureFullMipCount(desc)다. RenderTarget·DepthStencil·Storage도 mip 사슬을 가질 수 있다
    // (attachment는 ColorAttachment·DepthAttachment::mipLevel로 고른다, MSAA는 1).
    uint32 mipLevels = 1;
    // 이 텍스처를 묶을 때(SetTexture) 셰이더가 읽는 성분 대응이다(view swizzle). 항등이 아니면
    // D3D11은 Unsupported다(view swizzle이 없다). attachment·복사·ReadTexture에는 적용하지 않는다.
    // 쿠킹 텍스처는 항등으로 둔다(쿠킹 swizzle은 셰이더가 적용 — RenderBase 6.5절).
    ChannelSwizzle swizzle;
    // 이 텍스처를 묶을 때 쓰는 기본 샘플러다(결정 R12: 바인딩 때 다른 샘플러를 고르는 것은 GX6).
    SamplerDesc sampler;
    // MSAA 표본 수다(1, 2의 거듭제곱, 최대 MaxSampleCount). 2 이상이면 RenderTarget·DepthStencil의
    // Texture2D, mip 1만이고 장치가 그 수를 지원해야 한다(GetPixelFormatSampleCounts). 묶으면 표본
    // 번호로 읽는다(HLSL Texture2DMS, GLSL ES sampler2DMS). 색은 패스의 ColorAttachment::
    // resolveTarget으로 1표본 텍스처에 resolve한 뒤 읽거나 복사한다(RenderBase 4.4절 텍스처 GX2
    // B부).
    uint32 sampleCount = 1;
    // 내용을 나중에 채운다: Sampled 텍스처를 초기 픽셀 없이 만든다(TextureStreaming 5.6절). 만든
    // 뒤 상태는 초기 픽셀로 만든 텍스처와 같은 셰이더 읽기다. 올리거나 복사하지 않은 mip의 내용은
    // 정해지지 않으므로, 그리기 전에 모든 mip을 채운다(UploadTextureFromStaging·CopyTextureMips·
    // UpdateTexture). 초기 픽셀을 함께 주면 InvalidArgument다. 렌더 타깃·깊이·Storage·
    // CopyDestination은 원래 초기 픽셀이 없어 이 값의 영향이 없다. 렌더 그래프 텍스처에는 쓰지
    // 않는다(그래프는 UploadTexture로 받은 픽셀로 만든다).
    //
    // 사용 예(상주 mip을 늘린 새 텍스처):
    //   desc.deferredContents = true;
    //   auto grown = device.CreateTexture(desc, {});
    //   device.CopyTextureMips(grown.Value(), 1, current, 0, currentMips);
    //   device.UploadTextureFromStaging(grown.Value(), 0, staging, 0);
    bool deferredContents = false;
    // mip을 스트리밍하는 텍스처다. 장치가 그 메모리를 따로 센다(DeviceMemoryUsage::
    // streamedTextureBytes). 만드는 방법과 그리는 결과는 바꾸지 않는다.
    bool isStreamed = false;
};

// 초기 픽셀 없이 만드는 텍스처인가다(TakesInitialPixels가 거짓인 용도이거나 deferredContents:
// 렌더 타깃·깊이·Storage·CopyDestination). 참이면
// CreateTexture의 pixels가 비어 있어야 하고, 거짓이면 TextureDataBytes 크기여야 한다.
ROCKS_GRAPHICS_API bool TextureStartsEmpty(const TextureDesc& desc) noexcept;

// sampleCount가 1 이상 MaxSampleCount 이하의 2의 거듭제곱인지다(텍스처·파이프라인 공용).
ROCKS_GRAPHICS_API bool IsValidSampleCount(uint32 sampleCount) noexcept;

// 텍스처의 subresource slice 수다(2D·3D 1, 2DArray arraySize, Cube 6, CubeArray 6 × arraySize).
// 무효 차원은 0이다.
ROCKS_GRAPHICS_API uint32 TextureSliceCount(const TextureDesc& desc) noexcept;

// slice 수에서 TextureDesc::arraySize를 되찾는다(TextureSliceCount의 역). backend 기록은 slice 수만
// 갖고 있어 설정을 다시 만들 때 쓴다.
constexpr uint32 TextureArraySizeFromSlices(TextureDimension dimension, uint32 slices) noexcept {
    if (dimension == TextureDimension::TextureCube) {
        return 1;
    }

    return dimension == TextureDimension::TextureCubeArray ? slices / CubeFaceCount : slices;
}

// desc 크기의 전체 mip 수다(3D는 깊이도 본다).
ROCKS_GRAPHICS_API uint32 TextureFullMipCount(const TextureDesc& desc) noexcept;

// mip level의 2D 이미지 수다(slice 수 × 3D면 그 mip의 깊이).
ROCKS_GRAPHICS_API uint32 TextureMipImageCount(const TextureDesc& desc, uint32 level) noexcept;

// mip level 하나의 데이터 byte다(모든 이미지, 다중 plane은 plane 합). 형식·크기가 잘못되거나
// uint64를 넘치면 0이다.
ROCKS_GRAPHICS_API uint64 TextureMipBytes(const TextureDesc& desc, uint32 level) noexcept;

// mip level 하나의 plane 하나 데이터 byte다(ReadTexture 출력 크기).
ROCKS_GRAPHICS_API uint64 TextureMipPlaneBytes(const TextureDesc& desc, uint32 level,
                                               uint32 plane) noexcept;

// 초기 픽셀 전체 byte다(mip 0부터 mipLevels개의 TextureMipBytes 합). 잘못된 desc와 uint64 넘침은
// 0이다.
ROCKS_GRAPHICS_API uint64 TextureDataBytes(const TextureDesc& desc) noexcept;

// 텍스처 mip 하나의 이미지 한 장 안의 사각형이다(texel — Device::UpdateTextureRegion, UE
// FUpdateTextureRegion2D의 대상 쪽 DestX·DestY·Width·Height). 원본 시작점은 두지 않는다 — 원본은
// 사각형 왼쪽 위에서 시작한다.
struct TextureRegion2D {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
    // 이미지 번호다: 배열의 층, cube의 면(cube 배열은 cube × 6 + 면), 3D의 깊이 면. 2D는 0이다.
    uint32 layer = 0;

    bool operator==(const TextureRegion2D&) const noexcept = default;
};

// CheckTextureRegion이 확인한 사각형 업로드의 배치다(블록 압축 형식은 블록 단위, 비압축은 texel).
struct TextureRegionLayout {
    // 사각형 왼쪽 위 블록 좌표다(x / blockWidth, y / blockHeight).
    uint32 blockX = 0;
    uint32 blockY = 0;
    // 사각형을 덮는 블록 열·행 수다.
    uint32 blockColumns = 0;
    uint32 blockRows = 0;
    // 블록 하나의 byte와 블록 행 하나(blockColumns개)의 byte다.
    uint32 blockBytes = 0;
    uint64 rowBytes = 0;
};

// 사각형 업로드 규칙이다(RenderBase 6.2절 개정 85 — 모든 backend가 같은 검사를 쓴다). desc는 대상
// 텍스처, sourceRowPitch는 원본 블록 행 사이 byte, pixelBytes는 원본 크기다.
// 실패는 모두 InvalidArgument다:
// - MSAA(sampleCount > 1)이거나 색·블록 압축 형식이 아님(깊이, 비디오)
// - mip 범위 밖, 그 mip의 이미지 수(TextureMipImageCount)를 넘는 layer
// - 빈 사각형, mip 크기를 넘는 사각형
// - 블록 압축 형식인데 x·y가 블록 크기의 배수가 아니거나, width·height가 블록 크기의 배수도 아니고
//   mip 끝에 닿지도 않음(D3D12·Vulkan 복사 규칙)
// - sourceRowPitch < 행 byte, pixelBytes < sourceRowPitch × (행 수 − 1) + 행 byte
// 사용 예:
//   auto layout = CheckTextureRegion(record.desc, mip, region, pitch, pixels.Size());
//   if (!layout) { return Result<void>::Failure(layout.Error()); }
ROCKS_GRAPHICS_API Result<TextureRegionLayout>
CheckTextureRegion(const TextureDesc& desc, uint32 mipLevel, const TextureRegion2D& region,
                   uint64 sourceRowPitch, uint64 pixelBytes) noexcept;

// 버퍼 구간 복사 규칙이다(Device::UploadBufferFromBuffer — 모든 backend가 같은 검사를 쓴다). 같은
// 버퍼인지는 backend가 따로 본다. 실패는 모두 InvalidArgument다:
// - size 0, 어느 쪽이든 버퍼 밖
// - 시작이나 크기가 4 byte의 배수가 아님(Metal blit 규칙)
// - 가속 구조 저장소, 상수 버퍼(D3D11은 상수 버퍼의 일부만 바꿀 수 없다)
// 사용 예:
//   auto valid = CheckBufferCopy(to->desc, toOffset, from->desc, fromOffset, size);
//   if (!valid) { return valid; }
ROCKS_GRAPHICS_API Result<void> CheckBufferCopy(const BufferDesc& destination,
                                                uint64 destinationOffset, const BufferDesc& source,
                                                uint64 sourceOffset, uint64 size) noexcept;

// mip 구간 복사 규칙이다(Device::CopyTextureMips — 모든 backend가 같은 검사를 쓴다).
// destination의 mip [destinationMip, + mipCount)에 source의 mip [sourceMip, + mipCount)를 모든
// slice·깊이 면과 함께 옮길 수 있는가다. view인지와 같은 텍스처인지는 backend가 따로 본다.
// 실패는 모두 InvalidArgument다:
// - mipCount 0, 어느 쪽이든 mip 범위 밖
// - 차원·형식·slice 수가 다르거나, 짝이 되는 mip의 크기(3D는 깊이도)가 다름
// - MSAA, 색·블록 압축이 아닌 형식(깊이·비디오), 렌더 타깃·깊이 타깃
// 사용 예:
//   auto valid = CheckTextureMipCopy(DescOf(*to), toMip, DescOf(*from), fromMip, count);
//   if (!valid) { return valid; }
ROCKS_GRAPHICS_API Result<void> CheckTextureMipCopy(const TextureDesc& destination,
                                                    uint32 destinationMip,
                                                    const TextureDesc& source, uint32 sourceMip,
                                                    uint32 mipCount) noexcept;

// 검사한 사각형의 블록 행 layout.blockRows개를 source(행 간격 sourceRowPitch)에서
// destination(행 간격 destinationRowPitch ≥ layout.rowBytes)으로 옮긴다. 행 사이 padding은 쓰지
// 않는다. backend가 ring·임시 버퍼에 꽉 찬 행이나 정렬 행으로 다시 담을 때 쓴다.
ROCKS_GRAPHICS_API void CopyTextureRegionRows(const TextureRegionLayout& layout,
                                              const uint8* source, uint64 sourceRowPitch,
                                              uint8* destination,
                                              uint64 destinationRowPitch) noexcept;

// 텍스처에서 텍스처로 옮기는 사각형 하나다(CommandContext::CopyTextureRegion, UE
// FRHICopyTextureInfo 대응). slice는 배열의 층이고 cube 계열은 cube × 6 + 면이다. 좌표와 크기는
// texel이다. size는 원본 texel 수이고, 대상에서 덮는 크기는 CheckTextureCopyRegion이 정한다.
//
// 사용 예(128 × 128 정수 텍스처의 압축한 블록을 BC 풀의 512 × 512 타일 자리에 넣는다):
//   TextureCopyRegion region;
//   region.destinationOffset = IntVec2(tileX * 512, tileY * 512);
//   region.size = IntVec2(128, 128);
struct TextureCopyRegion {
    uint32 sourceMip = 0;
    uint32 sourceSlice = 0;
    IntVec2 sourceOffset;
    uint32 destinationMip = 0;
    uint32 destinationSlice = 0;
    IntVec2 destinationOffset;
    IntVec2 size;

    bool operator==(const TextureCopyRegion&) const noexcept = default;
};

// CheckTextureCopyRegion이 확인한 복사의 배치다.
struct TextureCopyLayout {
    // 옮기는 블록 열·행 수와 블록 하나의 byte다(비압축은 texel 하나가 블록이다). 원본과 대상이
    // 같은 값이다.
    uint32 blockColumns = 0;
    uint32 blockRows = 0;
    uint32 blockBytes = 0;
    // 대상에서 덮는 크기다(texel).
    uint32 destinationWidth = 0;
    uint32 destinationHeight = 0;
    // 원본의 정수 texel 하나가 대상의 압축 블록 하나가 되는 복사다.
    bool reinterprets = false;
};

// 비압축 정수 형식 source의 texel 하나를 블록 압축 형식 destination의 블록 하나로 옮길 수 있는지다.
// RG32Uint·RGBA16Uint는 8 byte 블록(BC1·BC4·ETC2 RGB·EAC R11 등), RGBA32Uint는 16 byte
// 블록(BC3·BC5·BC7·ETC2 RGBA·EAC RG11·ASTC 등)이다. 장치가 되는지는
// DeviceFeatures::textureRegionCopyReinterpret다.
ROCKS_GRAPHICS_API bool IsBlockReinterpretCopy(PixelFormat destination,
                                               PixelFormat source) noexcept;

// 텍스처 사이 사각형 복사의 규칙이다(Docs/Design/VirtualTexture 4.1절 — 모든 backend가 같은 검사를
// 쓴다). destination·source는 두 텍스처의 설정이다.
// InvalidArgument:
// - 3D, MSAA, 색·블록 압축이 아닌 형식(깊이, 비디오)
// - 두 형식이 같지도, sRGB 짝도, IsBlockReinterpretCopy도 아님
// - mip·slice가 범위 밖, 음수 위치, 빈 크기, 원본이나 대상의 mip을 넘는 사각형
// - 블록 압축 형식의 위치가 블록 크기의 배수가 아님. 크기는 블록 크기의 배수이거나 원본과 대상 모두
//   mip 끝에 닿아야 한다
// - 정수 texel을 블록으로 옮기는데 대상 블록이 mip 안에 온전히 들어가지 않음(블록보다 작은 mip은
//   대상이 될 수 없다)
// Unsupported: 정수 texel을 블록으로 옮기는데 장치에 textureRegionCopyReinterpret가 없음
ROCKS_GRAPHICS_API Result<TextureCopyLayout>
CheckTextureCopyRegion(const DeviceCaps& caps, const TextureDesc& destination,
                       const TextureDesc& source, const TextureCopyRegion& region) noexcept;

// 장치와 무관한 텍스처 설정 규칙이다(backend가 생성 전에 부른다).
// InvalidArgument:
// - 모르는 차원·용도·형식, 0 크기, 무효 샘플러·swizzle
// - 3D가 아닌데 depth ≠ 1, 배열 차원이 아닌데 arraySize ≠ 1, depth·arraySize 0
// - Cube·CubeArray인데 width ≠ height
// - mipLevels가 0이거나 TextureFullMipCount 초과, DepthStencil인데 Texture3D
// - Storage인데 깊이·다중 plane 형식
// - sampleCount가 2의 거듭제곱이 아니거나 범위 밖, 2 이상인데 RenderTarget·DepthStencil의
// Texture2D가
//   아님
// - DepthStencil인데 깊이 형식이 아님
// - 비교 샘플러(SamplerDesc::comparison)인데 깊이 형식(Depth·DepthStencil)이 아님
// Unsupported(이 단계의 계약 밖):
// - Storage인데 cube·cube 배열
// - 다중 plane 형식(깊이·스텐실 D24S8·D32S8, 비디오)인데 Texture2D가 아님
ROCKS_GRAPHICS_API Result<void> ValidateTextureDesc(const TextureDesc& desc) noexcept;

// 텍스처의 subresource 구성과 mip 0 크기다(Device::GetTextureSubresources). slices는
// TextureSliceCount다. 크기를 모르는 장치면 width·height가 0이다.
struct TextureSubresources {
    uint32 mipLevels = 0;
    uint32 slices = 0;
    uint32 width = 0;
    uint32 height = 0;

    bool operator==(const TextureSubresources&) const noexcept = default;
};

// 장치 한도로 텍스처를 검사한다(ValidateTextureDesc 다음). 넘으면 Unsupported다: 한 변이
// textureSize2D(Cube·CubeArray는 textureSizeCube, 3D는 세 축 모두 textureSize3D)를 넘음, slice
// 수가 textureArrayLayers를 넘음, textureCubeArray 기능 없이 CubeArray.
ROCKS_GRAPHICS_API Result<void> CheckTextureLimits(const DeviceCaps& caps,
                                                   const TextureDesc& desc) noexcept;

// view 차원이다(UE FRHIViewDesc::FTextureSRV::FInitializer::SetDimension 대응, RenderBase 4.4절
// 텍스처 GX2 나머지 B부). Same은 원 텍스처 차원이다(cube 계열의 쓰기 view는 Texture2DArray).
enum class TextureViewDimension : uint8 {
    Same,
    Texture2D,
    Texture2DArray,
    TextureCube,
    TextureCubeArray,
    Texture3D
};

// 텍스처 view 설정이다(Device::CreateTextureView). 원 텍스처의 자원을 공유하고 형식·plane·성분
// 대응·mip·slice 범위·차원을 골라 읽거나(Read, SetTexture) 쓴다(ReadWrite, SetWritableTexture)
// (Docs/Design/PixelFormat 9·10·11절, RenderBase 4.4절 텍스처 GX2 A부·나머지 B부).
// - format: Unknown이면 그 plane의 기본 형식이다. 색·압축 형식은 자기 형식이나 sRGB 짝,
//   깊이·스텐실과 비디오는 plane 형식(PixelFormatInfo::planes)만 받는다.
// - plane: 단일 plane 형식은 0, 깊이·스텐실은 0(깊이)·1(스텐실, uint으로 읽고 값은 G 채널),
//   비디오는 0(휘도 Y)·1(색차 CbCr)이다.
// - swizzle: view 형식의 성분 기준 대응이다(원 텍스처의 TextureDesc::swizzle은 이어받지 않는다).
//   스텐실 plane의 "값은 G" 규칙 위에 합성된다. 항등이 아니면 D3D11은 Unsupported다.
// - firstMip·mipCount, firstSlice·sliceCount: 범위다(개수 0 = 끝까지, ResolveTextureViewRange).
//   범위 view를 지원하지 않는 장치(DeviceFeatures::textureViewRanges 거짓, OpenGL ES)의 Read view는
//   텍스처 전체를 묶으므로 셰이더는 TextureViewBaseMip을 기준 mip으로 받아 명시 LOD로 읽는다.
//   그 장치의 층 일부(둘 이상) 쓰기 view는 level의 모든 층을 묶으므로 셰이더는
//   TextureViewBaseSlice를 쓰기 층 번호에 더한다.
// - access: Read는 SetTexture로 읽는 SRV, ReadWrite는 SetWritableTexture로 쓰는 UAV다(Storage
//   텍스처만, mip 하나, plane 0, swizzle 항등, 형식 능력 StorageWrite).
// - dimension: 셰이더 변수 형식과 같은 view 차원이다(TextureViewDimensionOf, 규칙은
//   ResolveTextureViewRange). 3D는 3D끼리만, cube 계열 view는 cube 계열 텍스처만, 2D view는 첫
//   slice 하나만(D3D TEXTURE2D view에 첫 층 필드가 없다), cube view는 첫 cube만이다. 쓰기 view는
//   2D·2D 배열·3D만이다. 범위 view가 없는 장치(OpenGL ES, 확장 없음)는 차원 바꾸기가 Unsupported다.
//
// 사용 예(cube의 면을 2D 배열로 읽는다, 셰이더 Texture2DArray의 층 = 면):
//   TextureViewDesc faces;
//   faces.dimension = TextureViewDimension::Texture2DArray;
//   auto view = device.CreateTextureView(cube, faces);
//
// 사용 예(NV12의 색차 plane을 RG8로 샘플):
//   TextureViewDesc chroma;
//   chroma.plane = 1;
//   auto uv = device.CreateTextureView(video, chroma);
//   commands.SetTexture(uv.Value());
//
// 사용 예(HZB 한 단계: mip k를 읽고 mip k + 1에 쓴다):
//   TextureViewDesc source;
//   source.firstMip = k;
//   source.mipCount = 1;
//   TextureViewDesc target;
//   target.firstMip = k + 1;
//   target.mipCount = 1;
//   target.access = ViewAccess::ReadWrite;
//   commands.SetTexture(device.CreateTextureView(hzb, source).Value());
//   commands.SetWritableTexture(0, device.CreateTextureView(hzb, target).Value());
struct TextureViewDesc {
    PixelFormat format = PixelFormat::Unknown;
    uint32 plane = 0;
    ChannelSwizzle swizzle;
    uint32 firstMip = 0;
    uint32 mipCount = 0;
    uint32 firstSlice = 0;
    uint32 sliceCount = 0;
    ViewAccess access = ViewAccess::Read;
    TextureViewDimension dimension = TextureViewDimension::Same;
};

// view의 실제 차원이다(Same을 원 텍스처 차원으로 푼다. cube 계열의 쓰기 view는 Texture2DArray).
// 규칙 검사는 하지 않는다(ResolveTextureViewRange).
ROCKS_GRAPHICS_API TextureDimension TextureViewDimensionOf(TextureDimension texture,
                                                           const TextureViewDesc& desc) noexcept;

// view를 읽는 셰이더가 명시 LOD의 기준으로 쓰는 mip이다(RenderBase 7.5절 view 기준 mip). 범위
// view를 지원하는 장치(DeviceFeatures::textureViewRanges)는 0, 아니면(텍스처 전체가 묶인다)
// desc.firstMip이다. 셰이더는 SampleLevel(s, uv, baseMip + lod)·Load(int3(p, baseMip + lod))처럼
// 쓰고 기준 mip을 그리기별 상수로 받는다.
ROCKS_GRAPHICS_API uint32 TextureViewBaseMip(const DeviceFeatures& features,
                                             const TextureViewDesc& desc) noexcept;

// view에 쓰는 셰이더가 쓰기 좌표의 층 번호에 더하는 기준 slice다(RenderBase 7.5절 view 기준
// slice). 범위 view를 지원하는 장치(DeviceFeatures::textureViewRanges)·읽기 view·층 하나만 고른
// 쓰기 view(sliceCount 1 — 그 층만 묶인다)는 0이다. 아니면(층 일부 쓰기, sliceCount 0 = 끝까지
// 포함) 그 level의 모든 층이 묶이므로 desc.firstSlice다. 층 하나의 판정은 해석된 층 수가 아니라
// desc.sliceCount 1이다(sliceCount 0이 마지막 층 하나로 해석돼도 층 일부 — backend 묶기도 같은
// 판정을 쓴다). 셰이더는 target[uint3(xy, baseSlice + layer)]처럼 쓰고 기준 slice를 그리기별
// 상수로 받는다.
//
// 사용 예(cube array의 cube 하나 — 면 6개 — 에 쓴다):
//   TextureViewDesc faces;
//   faces.firstSlice = cube * 6;
//   faces.sliceCount = 6;
//   faces.access = ViewAccess::ReadWrite;
//   constants.baseSlice = TextureViewBaseSlice(device.Caps().features, faces);
ROCKS_GRAPHICS_API uint32 TextureViewBaseSlice(const DeviceFeatures& features,
                                               const TextureViewDesc& desc) noexcept;

// texture 형식에 desc가 맞는지 확인하고 view가 읽는 픽셀 형식(plane 형식 또는 sRGB 짝)을 돌려준다.
// 장치와 무관한 규칙이며 backend가 생성 전에 부른다. 실패: 무효 형식·plane 범위 밖·plane에 맞지
// 않는 형식·무효 swizzle InvalidArgument.
ROCKS_GRAPHICS_API Result<PixelFormat>
ResolveTextureViewFormat(PixelFormat texture, const TextureViewDesc& desc) noexcept;

// 위와 같고, 원 텍스처의 샘플러가 비교 샘플러면(comparisonSampler) view가 깊이 plane을 읽어야
// 한다(스텐실 plane·비디오 plane view는 InvalidArgument). backend의 CreateTextureView가 부른다.
ROCKS_GRAPHICS_API Result<PixelFormat> ResolveTextureViewFormat(PixelFormat texture,
                                                                const TextureViewDesc& desc,
                                                                bool comparisonSampler) noexcept;

// desc의 텍스처를 만들 때 형식에 필요한 능력이다(TextureUsage 주석, 3D는 Texture3D, Cube·
// CubeArray는 TextureCube, 표본 수 2 이상은 Multisample을 더한다. 표본 수 자체는 장치가
// GetPixelFormatSampleCounts로 따로 본다).
ROCKS_GRAPHICS_API PixelFormatCaps RequiredPixelFormatCaps(const TextureDesc& desc) noexcept;

// 정점 배치 한계다(RenderBase 10.4절). 장치 최소 보장 쪽 값이다: 속성 16(Vulkan
// maxVertexInputAttributes·GL_MAX_VERTEX_ATTRIBS 최소), stream 8(Metal 정점 buffer 상한), offset ≤
// 2047· stride ≤ 2048(Vulkan maxVertexInputAttributeOffset·maxVertexInputBindingStride, GL
// MAX_VERTEX_ATTRIB_RELATIVE_OFFSET·MAX_VERTEX_ATTRIB_STRIDE 최소), 둘 다 4 byte 배수(Metal
// stride).
inline constexpr uint32 MaxVertexAttributes = 16;
inline constexpr uint32 MaxVertexStreams = 8;
inline constexpr uint32 MaxVertexAttributeOffset = 2047;
inline constexpr uint32 MaxVertexStride = 2048;
inline constexpr uint32 VertexLayoutAlignment = 4;

// 정점 속성 하나다. location(0–15)은 HLSL 시맨틱 ATTRIBUTE{location}, GLSL ES layout(location)이다.
// stream(0–7)의 정점에서 offset byte 위치에 format 형식으로 놓인다.
struct VertexAttribute {
    uint32 location = 0;
    VertexFormat format = VertexFormat::Float3;
    uint32 stream = 0;
    uint32 offset = 0;
};

// stream이 정점마다 진행하는지 인스턴스마다 진행하는지다. 인스턴스 stream은 인스턴스마다 한 번(간격
// 1) 진행한다.
enum class VertexStepRate : uint8 {
    Vertex,
    Instance
};

// 정점 stream 하나다. streams 배열의 index가 stream 번호다.
struct VertexStream {
    uint32 stride = 0;
    VertexStepRate stepRate = VertexStepRate::Vertex;
};

// 정점 배치다(UE vertex declaration 대응). 속성이 없으면 정점 입력이 없는 배치다(SV_VertexID로
// 위치를 만드는 그리기).
//
// 사용 예(위치 stream 0, 인스턴스 색 stream 1):
//   const VertexAttribute attributes[] = {
//       {0, VertexFormat::Float3, 0, 0},
//       {1, VertexFormat::UByte4Unorm, 1, 0}};
//   const VertexStream streams[] = {{12, VertexStepRate::Vertex}, {4, VertexStepRate::Instance}};
//   desc.layout = {attributes, streams};
struct VertexLayout {
    Span<const VertexAttribute> attributes;
    Span<const VertexStream> streams;
};

// 배치 자체를 검사한다(파이프라인 생성이 부른다). 위반은 InvalidArgument다: 속성 수 > 16, stream 수
// > 8, location ≥ 16 또는 중복, 모르는 형식, 속성의 stream이 streams 밖, offset > 2047·stride >
// 2048 ·4 byte 배수 아님, offset + 형식 크기 > stride, 속성이 하나도 없는 stream.
ROCKS_GRAPHICS_API Result<void> ValidateVertexLayout(const VertexLayout& layout) noexcept;

// 정점 버퍼 묶기 하나다(SetVertexBuffers).
struct VertexBufferBinding {
    BufferHandle buffer;
    uint64 offset = 0;
};

// 그리기별 상수(RenderBase 결정 R7, ShaderSystem 7.2절 2항 루트 상수)의 크기 규칙이다. 파이프라인이
// drawConstantBytes로 선언하며 0(없음)부터 MaxDrawConstantBytes까지 DrawConstantAlignment 배수다.
// 최대는 Rocks 루트 상수 계약(32 DWORD = Vulkan push constant 최소 보장)과 같다.
inline constexpr uint32 MaxDrawConstantBytes = RootConstantContractBytes;
inline constexpr uint32 DrawConstantAlignment = 16;

// drawConstantBytes 값이 규칙(DrawConstantAlignment 배수, MaxDrawConstantBytes 이하) 안인지다. 0은
// 유효하다(그리기별 상수를 쓰지 않는 파이프라인).
ROCKS_GRAPHICS_API bool IsValidDrawConstantBytes(uint32 bytes) noexcept;

// 그리기별 상수 구조체를 CommandContext::SetDrawConstants가 받는 byte view로 본다. 결과의 수명은
// constants와 같다. 크기 규칙(16 byte 배수, 128 byte 이하)과 trivially copyable을 컴파일 시간에
// 검사한다. Core AsBytes는 float 멤버(표현이 여럿)를 받지 않으므로 GPU 상수용으로 따로 둔다. 멤버
// 배치는 셰이더 블록과 같아야 한다(ShaderSystem 7.2절 5항, 패딩은 명시 멤버로 둔다).
//
// 행렬 멤버는 행 벡터 규약(p' = p · M)의 4x4 행렬을 행 우선(row-major)으로 담는다: Core Mat4의 저장
// 순서(m[row * 4 + column], 이동은 m[12..14]) 그대로이며 올릴 때 전치하지 않는다. 셰이더는
// mul(float4(position, 1), transform)으로 쓰고, 장치가 행렬을 행 우선으로 담는다(UE와 같다,
// ShaderSystem 7.2절 6항): D3D는 HLSL을 D3DCOMPILE_PACK_MATRIX_ROW_MAJOR(FXC /Zpr)로 컴파일하고,
// OpenGL ES는 byte를 vec4 배열(vu_h·pu_h)로 그대로 올리며 GLSL ES 원문이
// mat4(vu_h[0], vu_h[1], vu_h[2], vu_h[3]) * v로 쓴다(열 우선으로 읽은 Mᵀ와 v의 곱 = v·M,
// 쿠킹된 ESSL과 같다).
//
// 사용 예:
//   struct TintConstants { float color[4]; };   // HLSL cbuffer DrawConstants { float4 color; }
//   desc.drawConstantBytes = sizeof(TintConstants);
//   ...
//   const TintConstants tint = {{1, 0, 0, 1}};
//   auto set = commands.SetDrawConstants(DrawConstantBytes(tint));
template <typename T>
Span<const uint8> DrawConstantBytes(const T& constants) noexcept {
    static_assert(IsTriviallyCopyableV<T>, "Draw constants must be trivially copyable");
    static_assert(sizeof(T) % DrawConstantAlignment == 0,
                  "Draw constants must be a multiple of 16 bytes");
    static_assert(sizeof(T) <= MaxDrawConstantBytes, "Draw constants must not exceed 128 bytes");
    return Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(T));
}

struct PipelineCompileContext;

// 그리기 파이프라인 설정이다(ShaderSystem 16.1절 SSD18 — UE PSO 초기화자처럼 장치 셰이더 handle을
// 받는다). 셰이더는 Device::CreateShader로 만든 VS·PS이고 단계 사이 연결(ShaderCore
// CheckShaderStageLink)이 맞아야 한다. 자원은 셰이더 layout의 backend 위치에 묶인다. 상수 버퍼·
// 텍스처·샘플러는 그 위치(값 1 slot)로 묶고(SetConstantBuffer·SetTexture·SetSampler), 버퍼 view는
// bindings 이름 테이블로 고정 slot에 잇는다(ShaderCode.h PipelineBindingNames):
// - 그리기별 상수 drawConstantBytes byte(셰이더의 ROCKS_ROOT_CONSTANTS, ShaderSystem 7.2절 2항).
//   단계마다 읽는 루트 상수 크기가 drawConstantBytes 이하여야 하고(작아도 된다), 넘으면
//   InvalidArgument다. 값은 CommandContext::SetDrawConstants로 올린다.
// - VS·PS의 텍스처 여럿(값 1 SRV 텍스처 slot, SetTexture — RenderBase 9.13절). 셰이더는 묶을
//   텍스처의 차원에 맞는 타입(Texture2D·Texture2DArray·Texture3D·TextureCube·TextureCubeArray·
//   Texture2DMS)을 선언한다. 짝 샘플러 <이름>Sampler는 SetSampler로 준 값, 없으면 묶은 텍스처의
//   TextureDesc::sampler를 따르며 비교 샘플러(SamplerDesc::comparison)면 SamplerComparisonState로
//   선언한다. 공유 샘플러(SharedWrapSampler·SharedClampSampler)는 SetSampler로 준 값만 쓴다.
//   slot 번호는 MaxResourceSlots 밖, 단계 텍스처 수는 MaxStageTextures·샘플러 수는
//   MaxStageSamplers를 넘으면 InvalidArgument다.
// - VS·PS가 읽는 버퍼 view slot 0–3(bindings.bufferViews, SetBufferView): Buffer<T>·
//   StructuredBuffer<T>·ByteAddressBuffer. 같은 이름을 두 단계가 읽으면 같은 view를 본다.
// 이름 테이블에 없는 버퍼 view, 짝 텍스처가 없는 샘플러, VS·PS의 UAV를 선언한 셰이더는
// InvalidArgument다(LastError에 단계·자원 이름). OpenGL ES의 VS·PS storage block은 형식 상한(0)으로
// 쿠킹 때 거부된다.
//
// 셰이더 입력 대조(RenderBase 10.4절): 정점 셰이더가 읽는 모든 location이 layout에 있어야 하고
// 형식의 셰이더 타입 계열(VertexFormatShaderType)이 셰이더 입력 원소 타입(바인딩 layout v3의
// attribute 타입)과 같아야 한다. 셰이더가 읽지 않는 속성은 허용한다. 위반은 InvalidArgument이며
// LastError에 location·형식·셰이더 타입을 적는다.
//
// 출력·고정 기능 상태(GX3, Renderer RQ5): 색 attachment 형식 colorFormats[0 .. colorTargetCount),
// 깊이 attachment 형식 depthFormat(없으면 Unknown), 타깃별 블렌드·쓰기 mask, alpha-to-coverage,
// 깊이·스텐실·래스터 상태, 기본도형 종류. 그릴 패스의 attachment 형식과 같아야 한다(다르면 검증
// 계층 오류이며 장치는 검사하지 않는다). 색 attachment가 없는 파이프라인(깊이만)은
// colorTargetCount 0이다. 깊이 형식까지 없으면 렌더 타깃 없는 패스(PassDesc::emptyExtent)용이다.
// 규칙 위반은 InvalidArgument(ValidatePipelineDesc), 장치 능력 밖(형식의
// RenderTarget·Blendable·DepthStencil, colorAttachments 수, depthClamp·depthBiasClamp 기능)은
// Unsupported다.
//
// 사용 예(GBuffer 3장 + reverse-Z 깊이):
//   PipelineDesc desc;
//   desc.colorTargetCount = 3;
//   desc.colorFormats[0] = PixelFormat::RGBA8Unorm; ...
//   desc.depthFormat = PixelFormat::D32Float;
//   desc.depthStencil.depthTest = true;
//   desc.depthStencil.depthWrite = true;   // depthCompare 기본 GreaterEqual
//   desc.drawConstantBytes = 64;           // 셰이더가 float4x4 하나를 읽는다
struct PipelineDesc {
    // 장치 셰이더(CreateShader)다. 단계는 Vertex·Pixel이어야 한다.
    ShaderHandle vertexShader;
    ShaderHandle pixelShader;
    // 고정 slot과 셰이더 자원 이름의 테이블이다(ShaderCode.h PipelineBindingNames).
    PipelineBindingNames bindings;
    VertexLayout layout;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    uint32 colorTargetCount = 1;
    PixelFormat colorFormats[MaxColorTargets] = {PixelFormat::RGBA8UnormSrgb};
    ColorTargetBlend blend[MaxColorTargets];
    bool alphaToCoverage = false;
    PixelFormat depthFormat = PixelFormat::Unknown;
    DepthStencilState depthStencil;
    RasterState raster;
    // 그리기별 상수 byte 수다(0 = 없음, IsValidDrawConstantBytes).
    uint32 drawConstantBytes = 0;
    // 래스터 표본 수다(IsValidSampleCount). 그릴 패스 attachment의 표본 수와 같아야 한다(다르면
    // 검증 계층 오류이며 장치는 검사하지 않는다).
    uint32 sampleCount = 1;
    // 이 호출에만 쓰는 함수와 실패 문구 칸이다(PipelineCompileContext.h). 파이프라인의 내용이
    // 아니라 캐시 키에 들어가지 않는다. null이면 실패 문구를 Device::LastError에 적는다.
    PipelineCompileContext* compile = nullptr;
};

// 장치와 무관한 파이프라인 상태 규칙이다(backend가 생성 전에 부른다). 위반은 InvalidArgument다:
// drawConstantBytes가 규칙 밖(IsValidDrawConstantBytes), sampleCount가 규칙 밖(IsValidSampleCount),
// colorTargetCount가 MaxColorTargets 초과,
// 무효한 형식 번호, 색 attachment도 깊이도 없는데 표본이 여럿, 깊이 attachment 없이 깊이·스텐실
// 시험, 스텐실 plane 없는 깊이 형식에 스텐실 시험, 모르는 enum 값(기본도형·비교·스텐실 연산·블렌드
// 계수·식·쓰기 mask·컬), dual-source 계수(BlendFactor::Source1*)를 색 대상 0이 아닌 곳이나 색
// 대상이 둘 이상인 파이프라인에서 씀. 형식이 렌더 타깃·깊이 타깃이 될 수 있는지는 장치 능력이라
// backend가 Unsupported로 공개한다.
ROCKS_GRAPHICS_API Result<void> ValidatePipelineDesc(const PipelineDesc& desc) noexcept;

// 파이프라인이 장치 능력(DeviceCaps) 안인지다(backend가 ValidatePipelineDesc 다음에 부른다). 넘으면
// Unsupported다: colorTargetCount > DeviceLimits::colorAttachments, 기능이 없는데 depthClamp·0이
// 아닌 depthBiasClamp·alphaToCoverage를 켬, independentBlend 없이 타깃마다 다른 블렌드,
// dualSourceBlend 없이 dual-source 계수, 색 대상도 깊이도 없는데 DeviceLimits::emptyPassExtent가
// 0. 다른 값으로 바꿔 만들지 않는다.
ROCKS_GRAPHICS_API Result<void> CheckPipelineFeatures(const DeviceCaps& caps,
                                                      const PipelineDesc& desc) noexcept;

// 파이프라인이 깊이나 스텐실 값을 쓰는지다(깊이 쓰기, 또는 Keep이 아닌 스텐실 연산과 0이 아닌 쓰기
// mask). 읽기 전용 깊이 attachment(DepthAttachment::readOnly)에서는 그런 그리기를 무시한다.
ROCKS_GRAPHICS_API bool PipelineWritesDepthStencil(const PipelineDesc& desc) noexcept;

// compute 파이프라인 설정이다. 셰이더는 단계 Compute의 장치 셰이더(CreateShader)다. 자원은
// PipelineDesc와 같이 bindings 이름 테이블로 고정 slot에 잇는다:
// - 그리기별 상수 drawConstantBytes byte(규칙은 PipelineDesc와 같다).
// - 읽기 버퍼 view slot 0–3(bindings.bufferViews, SetBufferView)과 텍스처·샘플러(값 1 slot,
//   SetTexture·SetSampler — 규칙은 PipelineDesc와 같다).
// - 쓰기 slot 0–3(SetWritableBufferView·SetWritableTexture, 같은 번호 공간):
//   bindings.writableBuffers(RWBuffer<T>·RWStructuredBuffer<T>·RWByteAddressBuffer)와
//   bindings.writableTextures(RWTexture2D·RWTexture2DArray·RWTexture3D, 형식은 ROCKS_IMAGE_FORMAT).
// 이름 테이블에 없는 버퍼 view·쓰기 자원은 InvalidArgument다.
struct ComputePipelineDesc {
    // 장치 셰이더(CreateShader, 단계 Compute)다.
    ShaderHandle computeShader;
    // 고정 slot과 셰이더 자원 이름의 테이블이다(ShaderCode.h PipelineBindingNames).
    PipelineBindingNames bindings;
    // 그리기별 상수 byte 수다(0 = 없음, IsValidDrawConstantBytes).
    uint32 drawConstantBytes = 0;
    // PipelineDesc::compile과 같다.
    PipelineCompileContext* compile = nullptr;
};

// 장치와 무관한 compute 파이프라인 규칙이다(backend가 생성 전에 부른다). 위반은 InvalidArgument다:
// drawConstantBytes가 규칙 밖.
ROCKS_GRAPHICS_API Result<void>
ValidateComputePipelineDesc(const ComputePipelineDesc& desc) noexcept;

struct ClearColor {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

// format의 clear에 실제로 쓰는 값이다. 정수 형식이면 채널마다 0 쪽으로 버린 정수로 바꾸고 그 형식의
// 범위로 자른다(NaN은 0). 32 bit의 위 끝은 float이 나타내는 그 아래의 가장 큰 정수다(uint
// 4294967040, int 2147483520). 정수가 아닌 형식은 color 그대로다. 백엔드가 장치에 넘기기 전에
// 부르므로 모든 백엔드의 결과가 같다.
//
// 사용 예:
//   ResolveClearColor(PixelFormat::R8Uint, {300.7f, 0.0f, 0.0f, 0.0f}).r   // 255
ROCKS_GRAPHICS_API ClearColor ResolveClearColor(PixelFormat format,
                                                const ClearColor& color) noexcept;

// 패스의 색 attachment 하나다(RenderTarget 텍스처의 mipLevel·slice 하나). 정수 형식의 clear는 값을
// 그 형식으로 바꿔 쓴다(ResolveClearColor). slice는 subresource slice(배열 층, cube 면 = cube × 6 +
// 면)이고 3D는 그 mip의 깊이 면 z다(IsAttachmentInRange, 텍스처 GX2 C부).
//
// resolveTarget이 null이 아니면 패스 끝(EndFrame)에 이 MSAA attachment를 표본 박스 평균으로 그
// 텍스처의 resolveMipLevel·resolveSlice에 resolve한다(결정 R17의 attachment resolve). 대상은 1표본
// RenderTarget이고 형식과 그 mip의 크기가 같으며 view가 아니고 같은 패스의 다른 attachment·resolve
// 대상과 겹치지 않아야 한다(위반 InvalidArgument). store가 DontCare여도 resolve한다.
//
// 사용 예(4x MSAA 색을 그려 1표본으로 resolve):
//   PassDesc pass;
//   pass.colorCount = 1;
//   pass.colors[0] = {msaaColor, LoadAction::Clear, StoreAction::DontCare};
//   pass.colors[0].resolveTarget = sceneColor;
struct ColorAttachment {
    TextureHandle texture;
    LoadAction load = LoadAction::Clear;
    StoreAction store = StoreAction::Store;
    ClearColor clear;
    TextureHandle resolveTarget;
    uint32 mipLevel = 0;
    uint32 slice = 0;
    uint32 resolveMipLevel = 0;
    uint32 resolveSlice = 0;
    // placed 텍스처의 aliasing 획득이다(ResourceTransition::acquire와 같은 뜻, RenderBase 8절
    // GX12). 패스 시작의 attachment 전이 전에 한다. load는 Load일 수 없다(이전 내용이 없다).
    bool acquire = false;
};

enum class ResourceAccess : uint32;

// 패스의 깊이·스텐실 attachment다(DepthStencil 텍스처). readOnly면 깊이·스텐실을 읽기 전용으로
// 붙인다(접근 DepthRead, 같은 패스에서 SRV로 함께 읽기는 RQ6의 GX5 단계). 그때 깊이·스텐실을 쓰는
// 파이프라인의 그리기는 무시된다(IgnoredDraws). clearDepth 기본 0은 UE reverse-Z의 먼 평면이다.
struct DepthAttachment {
    TextureHandle texture;
    LoadAction depthLoad = LoadAction::Clear;
    StoreAction depthStore = StoreAction::Store;
    float clearDepth = 0.0f;
    LoadAction stencilLoad = LoadAction::Clear;
    StoreAction stencilStore = StoreAction::Store;
    uint8 clearStencil = 0;
    bool readOnly = false;
    // 패스 동안 장치가 추적할 attachment 상태다(RenderBase 8절 RG1 A부 개정 73). {}(Unknown)면
    // readOnly로 정한다(DepthRead·DepthWrite). 렌더 그래프는 깊이 쓰기 구간에 합친 읽기 전용
    // 사용에 그 구간 상태 DepthRead|DepthWrite를, SRV 읽기와 합친 읽기 전용 사용에
    // DepthRead|Srv…를 넣는다(UE DSVRead|DSVWrite·SRVMask|DSVRead 병합). 값은 깊이 비트를 포함한 한
    // 상태이고 readOnly가 아니면 DepthWrite를 포함해야 한다(아니면 BeginPass InvalidArgument —
    // 해석은 DepthAttachmentState, ResourceAccess.h). D3D11·OpenGL ES는 상태를 추적하지 않아 읽지
    // 않는다.
    ResourceAccess stateAccess{};
    // 붙일 mip과 slice(배열 층·cube 면)다(ColorAttachment와 같은 규칙, 3D 깊이는 없다).
    uint32 mipLevel = 0;
    uint32 slice = 0;
    // placed 텍스처의 aliasing 획득이다(ColorAttachment::acquire).
    bool acquire = false;
};

// attachment(mipLevel, slice)가 텍스처 안인지다. slice 상한은 3D면 그 mip의 깊이, 아니면 slice
// 수다.
ROCKS_GRAPHICS_API bool IsAttachmentInRange(TextureDimension dimension, uint32 depth,
                                            uint32 mipLevels, uint32 slices, uint32 mipLevel,
                                            uint32 slice) noexcept;

// 제출 queue 종류다(계획 11.2절 QueueId, RenderBase 8절 RG4). AsyncCompute는 graphics와 따로 도는
// compute queue다(DeviceFeatures::asyncCompute가 있을 때만). copy queue는 그래프 밖 업로드·스트리밍
// 계층이 맡는다(결정 R6).
enum class QueueKind : uint8 {
    Graphics,
    AsyncCompute
};

// --- transient heap(RenderBase 8절 GX12) ---

// transient heap 종류다. 버퍼, 렌더 타깃·깊이가 아닌 텍스처, 렌더 타깃·깊이 텍스처를 늘 다른 heap에
// 둔다(D3D12 resource heap tier 1 규칙, Vulkan은 선형·최적 자원을 나눠 bufferImageGranularity를
// 따로 맞추지 않는다).
enum class TransientHeapKind : uint8 {
    Buffers,
    Textures,
    Targets
};

// transient heap handle이다(Device::CreateTransientHeap). 놓기는 Device::RetireTransientHeap이다.
struct TransientHeapHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const TransientHeapHandle&) const noexcept = default;
};

// transient heap 설정이다. bytes는 0보다 크다.
struct TransientHeapDesc {
    uint64 bytes = 0;
    TransientHeapKind kind = TransientHeapKind::Buffers;
};

// 자원 하나를 heap에 둘 때의 크기·정렬과 heap 종류다(Device::GetTexturePlacement·
// GetBufferPlacement). offset은 alignment 배수여야 한다.
struct TransientPlacement {
    uint64 bytes = 0;
    uint64 alignment = 0;
    TransientHeapKind kind = TransientHeapKind::Buffers;
};

// 텍스처 desc의 heap 종류다(RenderTarget·DepthStencil 용도면 Targets, 아니면 Textures).
ROCKS_GRAPHICS_API TransientHeapKind TransientHeapKindOf(const TextureDesc& desc) noexcept;

// 렌더 타깃 없는 패스가 그리는 범위(픽셀)다(PassDesc::emptyExtent).
struct PassExtent {
    uint32 width = 0;
    uint32 height = 0;

    // 범위를 정하지 않았는가다.
    bool IsZero() const noexcept {
        return width == 0 && height == 0;
    }

    bool operator==(const PassExtent&) const noexcept = default;
};

// 패스 시작 설정이다(Device::BeginPass, GX4). 색 attachment는 앞에서부터 colorCount개를 쓴다. 모든
// attachment의 크기(attachment mip의 크기)와 표본 수(TextureDesc::sampleCount)가 같아야 한다. 색도
// 깊이도 emptyExtent도 없는 패스는 compute·복사 전용이고 그 안의 그리기는 무시된다.
//
// 사용 예(MRT 2장 + 깊이):
//   PassDesc pass;
//   pass.colorCount = 2;
//   pass.colors[0] = {albedo};
//   pass.colors[1] = {normal, LoadAction::Clear, StoreAction::Store, {0.5f, 0.5f, 1, 1}};
//   pass.depth.texture = depth;
//   auto commands = device.BeginPass(pass);
//
// emptyExtent를 정하면 렌더 타깃 없이 그 크기로 래스터화한다(GX15). 픽셀 셰이더는 storage
// image에만 쓴다. viewport·scissor의 시작값이 그 범위이고 표본은 1개다. 파이프라인도 색
// 대상과 깊이가 없어야 한다(PipelineDesc). 규칙과 한도는 EmptyPass.h의 CheckEmptyPass다.
//
// 사용 예(픽셀 셰이더가 깊이를 storage image에 모은다):
//   if (device.Caps().limits.emptyPassExtent >= 4096) {
//       PassDesc pass;
//       pass.emptyExtent = {4096, 4096};
//       auto commands = device.BeginPass(pass);
//   }
//
// queue가 AsyncCompute면 compute queue 기록이다(RenderBase 8절 RG4): attachment가 없어야 하고
// compute 명령만 받는다(CommandContext의 "async compute 기록" 규칙). EndFrame이 compute queue에
// 제출한다.
struct PassDesc {
    ColorAttachment colors[MaxColorTargets];
    uint32 colorCount = 0;
    DepthAttachment depth;
    // attachment가 하나라도 있으면 0이어야 한다.
    PassExtent emptyExtent;
    QueueKind queue = QueueKind::Graphics;
};

// 스왑체인 백버퍼에 쓰는 값의 뜻이다(Docs/Design/UiToolkit 53.8절 2항). Srgb 색 공간의 백버퍼
// byte는 언제나 sRGB로 부호화된 값이다. 다른 색 공간은 셰이더가 부호화해 쓰므로 두 값이 같은
// 뜻이다.
enum class SwapChainEncoding : uint8 {
    // 셰이더는 선형 값을 내고 장치가 부호화한다. 블렌드는 선형 공간이고 패스 형식은
    // RGBA8UnormSrgb다(3D 장면).
    Srgb,
    // 셰이더가 이미 부호화한 값을 내고 장치는 그대로 쓴다. 블렌드는 부호화된 값끼리 하고 패스
    // 형식은 RGBA8Unorm이다(UI — UE Slate와 같은 감마 공간 혼합).
    Raw
};

// 스왑체인 백버퍼 기록의 시작 설정이다(Device::BeginFrame, RenderBase 8절 "스왑체인 공유 설계").
// 한 프레임을 기록 여러 개로 나눠 그릴 수 있다: present가 거짓인 기록은 제출만 하고 백버퍼를 그대로
// 두며, 다음 BeginFrame이 같은 백버퍼에 이어 그린다(load Load). present가 참인 기록의 EndFrame이
// 그 프레임을 present한다.
//
// 사용 예(장면 뒤 UI를 같은 백버퍼에):
//   auto scene = device.BeginFrame({.swapChain = swapChain, .clear = background,
//                                   .present = false});
//   ... 장면 ...
//   device.EndFrame();                              // 제출만 한다
//   auto ui = device.BeginFrame({.swapChain = swapChain, .load = LoadAction::Load});
//   ... UI ...
//   device.EndFrame();                              // present한다
//
// 규칙: load Load는 그 스왑체인에 present하지 않은 기록이 있을 때만 받는다(그리는 중인 프레임).
// present 뒤·처음·ResizeSwapChain 뒤의 백버퍼 내용은 정의되지 않으므로 InvalidArgument다. Clear·
// DontCare는 늘 받는다(DontCare는 백버퍼 전체를 덮어 그릴 때).
//
// 한 프레임의 기록마다 encoding이 달라도 된다: byte가 그대로 이어진다(장면은 Srgb, 그 위 UI는
// Raw). 파이프라인의 색 형식과 CopyPassTarget 대상 형식은 encoding의 패스 형식과 같아야 하고,
// clear 색도 encoding의 값이다(Raw면 변환 없이 쓴다).
struct SwapChainPassDesc {
    SwapChainHandle swapChain;
    LoadAction load = LoadAction::Clear;
    ClearColor clear;
    bool present = true;
    SwapChainEncoding encoding = SwapChainEncoding::Srgb;
};

// encoding으로 그리는 colorSpace 스왑체인 패스의 색 형식이다(파이프라인·CopyPassTarget 대상이 맞출
// 형식). Raw는 버퍼 형식 그대로다. HDR 색 공간은 셰이더가 늘 부호화하므로 두 encoding의 형식이
// 같다.
constexpr PixelFormat SwapChainPassFormat(SwapChainEncoding encoding,
                                          SwapChainColorSpace colorSpace) noexcept {
    return encoding == SwapChainEncoding::Raw ? SwapChainBufferFormat(colorSpace)
                                              : SwapChainFormat(colorSpace);
}

// viewport다(픽셀 단위, 원점은 대상 왼쪽 위). 깊이 범위 기본은 [0, 1]이다.
struct Viewport {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float minDepth = 0.0f;
    float maxDepth = 1.0f;
};

// scissor 사각형이다(픽셀, 원점은 대상 왼쪽 위, [x, x + width) × [y, y + height)).
struct ScissorRect {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
};

// GPU 제출 하나의 완료 지점이다(계획 11.2절 GpuFencePoint). 장치 incarnation(deviceEpoch)·queue·
// fence 값의 튜플이며, 같은 epoch·queue 안에서 value가 클수록 나중 제출이다. 뒤 제출의 완료는 앞
// 제출의 완료를 뜻한다.
//
// - deviceEpoch는 장치를 만들 때마다 프로세스 안에서 새로 받는 번호다(NewDeviceEpoch). 장치 손실 뒤
//   새로 만든 장치는 다른 epoch이므로 구 장치의 지점을 새 장치에 물으면 WrongContext다.
// - value 0(IsNull)은 "제출 없음"이며 늘 끝난 것으로 본다.
//
// 사용 예:
//   auto submitted = device.EndFrame();
//   if (submitted) {
//       slot.completion = submitted.Value();
//   }
//   ...
//   auto waited = device.WaitFence(slot.completion);   // 다른 스레드에서도 된다
struct GpuFencePoint {
    uint64 deviceEpoch = 0;
    QueueKind queue = QueueKind::Graphics;
    uint64 value = 0;

    bool IsNull() const noexcept {
        return value == 0;
    }

    bool operator==(const GpuFencePoint&) const noexcept = default;
};

// Paced 스왑체인이 빌려준 표시 텍스처 쌍이다(Device::AcquirePacedFrame). 둘 다 스왑체인
// 크기이고 형식은 SwapChainBufferFormat(colorSpace)이며 RenderTarget이다. 형식이 말하듯 셰이더가
// 부호화한 값을 쓴다(SwapChainEncoding::Raw와 같은 값). 장치가 소유하므로 Retire하지 않는다.
struct PacedFrame {
    // 앞 프레임과 이번 프레임 가운데의 그림이다. 먼저 나간다.
    TextureHandle generated;
    // 이번 프레임이다.
    TextureHandle rendered;
};

class PacedFrameGate;

// 빌린 쌍을 내보내는 요청이다(Device::PresentPaced).
struct PacedPresentDesc {
    // 쌍을 다 그린 graphics queue의 지점이다(EndFrame이 돌려준 값).
    GpuFencePoint ready;
    // 거짓이면 generated를 쓰지 않고 rendered만 바로 내보낸다.
    bool hasGenerated = false;
    // 이 프레임이 입력을 읽은 시각(ns, platform::MonotonicNanoseconds)이다. 모르면 0이다.
    uint64 inputTime = 0;
    // null이 아니면 두 그림의 표시가 끝난 뒤(실패해도) 표시 스레드가 Return을 한 번 부른다.
    // PresentPaced가 성공했을 때만이다. 스왑체인보다 오래 살아야 한다.
    PacedFrameGate* gate = nullptr;
    // 내보낸 차례대로 백버퍼를 그대로 복사받는 텍스처다(시험·갈무리용). [0]이 먼저 나간 그림이고,
    // hasGenerated가 거짓이면 [0]만 쓴다. 창과 크기·형식이 같은 RenderTarget이어야 한다. null이면
    // 복사하지 않는다. 표시가 끝난 뒤(스왑체인을 다시 만들거나 놓은 뒤)에 읽는다. 그때까지 그
    // 텍스처를 다른 기록에 쓰지 않는다.
    TextureHandle captures[2];
};

// 스왑체인의 표시 기록이다(Device::GetPresentStatistics). 표시 방식을 바꾸면 0부터 다시 센다.
// Direct는 generatedPresents와 pacingError가 늘 0이다.
struct PresentStatistics {
    uint64 generatedPresents = 0;
    uint64 renderedPresents = 0;
    // 마지막으로 간격을 맞춘 표시가 목표보다 늦은 시간(ns)이다.
    uint64 pacingError = 0;
    // 마지막 그린 프레임이 입력을 읽고 나서 Present가 돌아올 때까지 걸린 시간(ns)이다. 입력 시각이
    // 없었으면 0이다.
    uint64 inputToPresent = 0;
    // 입력을 읽고 나서 그 그림이 화면에 나올 때까지 걸린 시간(ns)이다. 화면에 나온 시각이 알려진
    // 마지막 프레임의 값이다. 화면이 시각을 알리지 않으면(합성기를 거치는 창, 찢김 허용) 0이다.
    uint64 inputToDisplay = 0;
};

// fence 완료 통지 함수다(Device::NotifyFence). result는 완료면 None, 장치 손실이면 Destroyed, 완료
// 전에 장치가 닫히면 ShuttingDown이다. 장치의 관찰 스레드나 NotifyFence를 부른 스레드에서 불리므로
// 짧게 끝내고 장치 API(스레드 안전 fence API 제외)를 부르지 않는다.
using FenceCallback = void (*)(ErrorCode result, void* context) noexcept;

// 새 장치 incarnation 번호다(1부터, 프로세스 안에서 다시 쓰지 않는다). backend가 장치를 만들 때
// 부른다. 어느 스레드에서나 부를 수 있다.
ROCKS_GRAPHICS_API uint64 NewDeviceEpoch() noexcept;

// 스트리밍 staging handle이다(Device::AcquireStaging). 발급한 장치 안에서만 의미가 있다.
struct StagingHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const StagingHandle&) const noexcept = default;
};

// 받은 staging이다. data는 size byte의 CPU 가시 메모리이며 Release까지 주소가 바뀌지 않는다(IO
// 목적지로 바로 쓸 수 있다).
struct StagingBuffer {
    StagingHandle handle;
    uint8* data = nullptr;
    uint64 size = 0;
};

// staging pool 진단이다.
struct StagingStats {
    // 호출자가 가진 수, Release했지만 업로드 fence를 기다리는 수, 재사용을 기다리는 빈 수다.
    uint64 acquired = 0;
    uint64 waiting = 0;
    uint64 free = 0;
    uint64 createdBytes = 0;
    uint64 created = 0;
    uint64 reused = 0;
    // pool의 예산이다(GraphicsDeviceDesc::stagingBudgetBytes). 이보다 큰 요청은 다른 staging이
    // 하나도 없을 때만 된다.
    uint64 budgetBytes = 0;
};

// 비동기 readback handle이다(Device::RequestReadback).
struct ReadbackHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const ReadbackHandle&) const noexcept = default;
};

// readback 요청 결과다. completion이 끝나면 TryReadback이 bytes byte를 낸다.
struct ReadbackRequest {
    ReadbackHandle handle;
    GpuFencePoint completion;
    uint64 bytes = 0;
};

// 장치가 만들어 아직 해제하지 않은 자원이 차지하는 장치 메모리다(Device::QueryMemoryUsage). 놓은
// 자원은 fence가 끝나 실제로 해제될 때 빠진다. 장치가 스스로 센 값이라 드라이버와 다른 프로그램의
// 몫은 들지 않는다. 스왑체인의 화면 버퍼와 시스템 메모리(업로드 ring, staging, readback, 상수)도
// 세지 않는다.
struct DeviceMemoryUsage {
    // TextureDesc::isStreamed로 만든 텍스처다. 해제를 기다리는 것도 든다.
    uint64 streamedTextureBytes = 0;
    // 그 가운데 놓았지만 fence를 기다리는 것이다.
    uint64 retiringStreamedBytes = 0;
    // 그 밖의 텍스처, 버퍼, transient heap, 가속 구조다.
    uint64 otherBytes = 0;
    // 자원을 나누어 놓는 heap이 잡고 있지만 지금 자원이 쓰지 않는 몫이다. 위의 값에 들지 않는다.
    // 다음 자원이 이 자리를 쓰고, 오래 비면 장치가 놓는다. D3D12만 센다(다른 장치는 0이다).
    uint64 unusedHeapBytes = 0;
};

// 업로드 경로 진단이다(RenderBase GX8).
struct UploadStats {
    // 지금 ring의 크기다(모자라면 자란다).
    uint64 ringCapacity = 0;
    uint64 ringUsed = 0;
    // ring이 0으로 감은 횟수다.
    uint64 ringWraps = 0;
    // ring에 담지 못해(상한보다 크거나, 상한에 닿은 ring이 꽉 차서) 전용 staging으로 올린 수다.
    uint64 dedicatedUploads = 0;
    // 읽기(ReadBuffer, ReadTexture, ReadPixels, RequestReadback)에 새로 만든 버퍼와 다시 쓴 버퍼의
    // 누적 수다. 버퍼를 다시 쓰는 D3D12만 센다. 다른 장치는 둘 다 0이다.
    uint64 readbackBuffersCreated = 0;
    uint64 readbackBuffersReused = 0;
    // 아직 제출하지 않은 업로드 기록이 있는지다.
    bool pending = false;
};

// 업로드 ring의 처음 크기(4 MiB)와 자라는 상한(64 MiB), 스트리밍 staging 예산 기본값(256 MiB)이다.
inline constexpr uint64 DefaultUploadRingBytes = uint64{4} << 20;
inline constexpr uint64 MaxUploadRingBytes = uint64{64} << 20;
inline constexpr uint64 DefaultStagingBudgetBytes = uint64{256} << 20;

// --- GPU 계측(RenderBase 13.2절, GX9) ---

// 회수를 기다릴 수 있는 제출 수, 그 제출들이 나눠 쓰는 query 칸 수, 제출 하나의 timestamp
// 한도다(제출은 쓴 만큼만 칸을 갖는다). 렌더 그래프는 raster pass마다 제출하므로 화면 프레임
// 하나가 제출 수십 개다. 자리가 없으면 CommandContext::WriteTimestamp가 기다리지 않고 Busy다.
inline constexpr uint32 TimestampSubmissions = 128;
inline constexpr uint32 TimestampPoolQueries = 4096;
inline constexpr uint32 MaxTimestampsPerSubmission = 256;

// timestamp 하나를 기록할 자리다(TimestampRing::Allocate). query는 결과를 맞춰 볼 번호(1부터
// 증가), index는 backend query pool 칸이다.
struct TimestampWrite {
    uint64 query = 0;
    uint32 index = 0;
};

// 제출 하나가 쓰는 backend query pool의 연속 구간이다. slot은 제출 slot 번호다(제출마다 query를
// 따로 두는 backend가 쓴다 — D3D11 disjoint).
struct TimestampRange {
    uint32 slot = 0;
    uint32 first = 0;
    uint32 count = 0;
};

// backend가 resolve한 결과를 읽은 상태다.
enum class TimestampReadState : uint8 {
    // 값이 준비되었다.
    Ready,
    // GPU는 끝났지만 결과가 아직 보이지 않는다(다음 회수에서 다시 묻는다).
    NotReady,
    // 측정 구간이 끊겼다(전력 상태 변화·GPU 재설정 등). 값은 무효다.
    Disjoint
};

// GPU 완료 뒤 회수한 timestamp 결과 하나다(Device::CollectTimestamps).
struct TimestampSample {
    // CommandContext::WriteTimestamp가 돌려준 번호다.
    uint64 query = 0;
    // GPU tick이다. 초당 tick 수는 DeviceInfo::timestampFrequency다. disjoint면 0이다.
    uint64 ticks = 0;
    // true면 값이 무효다(구간 끊김 또는 제출 실패). 이 값으로 구간을 재지 않는다.
    bool disjoint = false;
    // timestamp를 쓴 기록의 queue다. query 번호는 queue마다 따로이고 tick의 시간축도 queue마다
    // 다를 수 있다(CalibrateClocks(queue)로 바꾼다).
    QueueKind queue = QueueKind::Graphics;
};

// 같은 순간의 GPU tick과 CPU 시각 한 쌍이다(Device::CalibrateClocks). CPU 시각은
// platform::MonotonicNanoseconds 시간축의 ns와 platform::MonotonicTicks 시간축의 tick(trace 시간축,
// Docs/Design/TraceSystem.ko.md 4.4절)으로 함께 준다.
struct ClockCalibration {
    uint64 gpuTicks = 0;
    uint64 cpuNanoseconds = 0;
    // GPU tick의 초당 수다(DeviceInfo::timestampFrequency와 같다).
    uint64 gpuFrequency = 0;
    // cpuNanoseconds와 같은 순간의 platform::MonotonicTicks 값이다(GPU 구간을 trace tick으로 바꿀
    // 때 쓴다. ns를 다시 tick으로 바꾸는 반올림을 피한다).
    uint64 cpuTicks = 0;
    // 두 시각이 같은 순간이라는 추정의 오차 반경(ns)이다. D3D12는 queue clock calibration이 한 번에
    // 읽은 쌍이라 CPU tick 하나의 길이, OpenGL은 GL_TIMESTAMP 조회 앞뒤 CPU 시각 차의 절반, D3D11은
    // GPU가 쉴 때 넣은 timestamp의 제출 전 CPU 시각과 완료를 본 CPU 시각 차의 절반, Vulkan은
    // vkGetCalibratedTimestamps가 준 최대 편차(maxDeviation)다.
    uint64 uncertaintyNanoseconds = 0;
};

// frequency(초당 tick) 기준 ticks를 ns로 바꾼다. 중간 곱이 넘치지 않으며 1초 미만 부분만 double로
// 계산한다. frequency가 0이면 0이다. backend가 OS 시계 tick(예: QPC)을 CPU 시간축으로 옮길 때도
// 쓴다.
ROCKS_GRAPHICS_API uint64 TicksToNanoseconds(uint64 ticks, uint64 frequency) noexcept;

// GPU tick을 calibration 기준으로 CPU 시간축 ns로 옮긴다. ticks가 기준보다 앞이면 그만큼 앞선
// 시각이다(0 아래는 0). gpuFrequency가 0이면 cpuNanoseconds를 그대로 돌려준다. 두 시계의 drift는
// 보정하지 않으므로 오래된 calibration일수록 오차가 커진다(프레임마다 새로 얻기를 권한다).
//
// 사용 예:
//   auto pair = device.CalibrateClocks();
//   uint64 cpuTime = GpuTicksToCpuNanoseconds(pair.Value(), sample.ticks);
ROCKS_GRAPHICS_API uint64 GpuTicksToCpuNanoseconds(const ClockCalibration& calibration,
                                                   uint64 ticks) noexcept;

// debug marker 이름의 최대 byte 수다. 넘으면 UTF-8 글자 경계에서 자른다.
inline constexpr usize MaxDebugMarkerNameBytes = 255;

// name을 MaxDebugMarkerNameBytes 안으로 자른다(UTF-8 글자 중간에서 자르지 않는다). backend가
// marker를 기록하기 전에 쓴다. 잘못된 UTF-8은 검사하지 않는다.
ROCKS_GRAPHICS_API StringView ClipDebugMarkerName(StringView name) noexcept;

// 파이프라인 만들기를 작업 스레드에 맡길 수 있는지다(Docs/Design/PipelinePrewarm 5.3절).
enum class PipelineCompileMode : uint8 {
    // 장치 잠금을 쥔 채 컴파일하거나 소유 스레드에서만 만들 수 있다. 작업 스레드에 맡기면 렌더
    // lane이 모든 장치 호출에서 함께 멈춘다(OpenGL ES, Metal).
    Blocking,
    // 잠금은 놓지만 드라이버가 실제 컴파일을 첫 그리기로 미룰 수 있다. 미리 만들어도 끊김이 남을
    // 수 있다(D3D11).
    Deferrable,
    // 여러 스레드가 함께 컴파일하고, 돌아온 파이프라인은 그릴 준비가 끝났다(D3D12, Vulkan).
    Concurrent,
};

// 장치 정보다. 문자열은 장치가 소유하며 장치 수명 동안 유효하다.
struct DeviceInfo {
    Backend backend = Backend::D3D12;
    StringView adapterName;
    // 이 장치의 incarnation 번호다(GpuFencePoint::deviceEpoch).
    uint64 deviceEpoch = 0;
    bool validationEnabled = false;
    // GPU 기반 검증이 켜졌는지다(DeviceDesc::enableGpuValidation, D3D12만).
    bool gpuValidationEnabled = false;
    bool software = false;
    // 자원·파이프라인 생성(Create*)을 소유 스레드가 아닌 스레드에서도 부를 수 있는지다(RenderBase
    // 5.4절 GX11). false면 소유 스레드 전용이고 다른 스레드의 생성 요청은 렌더 lane 작업으로
    // 넘긴다. D3D12는 true다: 생성·갱신·staging 업로드는 내부 잠금 아래 업로드 기록에 쌓이고 소유
    // 스레드의 다음 제출이 실행한다(GX8). D3D11도 true다(free-threaded 장치, 갱신은 업로드 기록).
    // Vulkan도 true다(D3D12와 같은 업로드 기록 구조). OpenGL은 context가 소유 스레드에 묶여
    // false다.
    bool concurrentResourceCreation = false;
    // 파이프라인을 작업 스레드에서 미리 만들 수 있는지다. Concurrent일 때만 미리 만든다.
    PipelineCompileMode pipelineCompile = PipelineCompileMode::Blocking;
    // GPU timestamp를 기록할 수 있는지와 초당 tick 수다(GX9). false면 WriteTimestamp가
    // Unsupported이며 GPU 시간은 "없음"이다(추정값을 만들지 않는다). D3D12는 graphics queue
    // timestamp, OpenGL ES는 GL_EXT_disjoint_timer_query(Windows 미리보기의 데스크톱 core context는
    // GL 3.3 timer query)이고 확장이 없거나 counter bit가 0이면 false다. Vulkan은 graphics queue
    // family의 timestampValidBits가 0이 아니고 timestampPeriod가 양수일 때다(주파수는 1e9 /
    // timestampPeriod를 정수 Hz로 반올림).
    bool timestamps = false;
    uint64 timestampFrequency = 0;
    // timestamp 구간 끊김(disjoint)을 알아챌 수 있는지다. false면 TimestampSample::disjoint는 제출
    // 실패 때만 true다. D3D12·Vulkan은 queue timestamp가 끊기지 않아 해당 없음(false), OpenGL은
    // GL_EXT_disjoint_timer_query가 있을 때만 true, D3D11은 프레임마다 TIMESTAMP_DISJOINT로 감싸
    // true다(주파수가 공개값과 달라져도 disjoint로 낸다).
    bool timestampDisjointDetection = false;
    // GPU·CPU 시각 쌍(CalibrateClocks)을 얻을 수 있는지다. D3D12는 queue clock calibration,
    // OpenGL은 GL_TIMESTAMP 조회와 CPU 시각을 잇달아 읽는다(조회 지연만큼 오차). D3D11은 제출한 GPU
    // 작업이 끝나기를 기다린 뒤 timestamp 하나를 CPU 시각 둘로 감싼다(호출이 비싸다). Vulkan은
    // calibrated timestamps 확장이 장치 domain과 PlatformBase 시계 domain(QPC·CLOCK_MONOTONIC)을 줄
    // 때만 참이다.
    bool clockCalibration = false;
    // debug marker(PushMarker·PopMarker)가 캡처 도구에 기록되는지다. false면 두 호출은 아무것도
    // 하지 않는다. D3D12는 command list 이벤트(PIX), D3D11은 ID3DUserDefinedAnnotation, Vulkan은
    // VK_EXT_debug_utils label, OpenGL은 debug group이다.
    bool debugMarkers = false;
    // API 판 표시다(진단·로그용). D3D는 장치 feature level(예: 0xc100 = 12_1), Vulkan은 장치
    // apiVersion(VK_MAKE_API_VERSION), OpenGL은 major × 100 + minor × 10(예: 320)이다.
    uint32 apiVersion = 0;
};

} // namespace rocks::graphics
