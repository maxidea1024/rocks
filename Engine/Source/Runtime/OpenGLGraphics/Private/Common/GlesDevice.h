#pragma once

#include "GlesApi.h"
#include "GlesFormats.h"
#include "GlesPlatform.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Graphics/CountedDeviceMemory.h>
#include <Graphics/DeviceOwnership.h>
#include <Graphics/ShaderBindings.h>
#include <Graphics/FenceTimeline.h>
#include <Graphics/PipelineCompileState.h>
#include <Graphics/SplitTransitionTracker.h>
#include <Graphics/StagingPool.h>
#include <Graphics/SubstituteTextures.h>
#include <Graphics/TimestampRing.h>

// OpenGL ES 3.2 장치의 공통 구현이다(설계: Docs/Design/OpenGLESGraphics.ko.md). 플랫폼 층
// (GlesPlatform)이 만든 context 위에서 ES 3.2 core API만 쓴다. 구현은 기능별로 나눈다:
// GlesDevice.cpp(생성·자원·회수), GlesDeviceFrame.cpp(프레임·기록·present), GlesDeviceTransfer.cpp
// (업로드·readback·계측·소유권), GlesDeviceBuffers.cpp(장치 능력·버퍼 view), GlesDeviceCommands.cpp
// (파이프라인 고정 기능 상태·compute·패스 attachment·간접 명령·복사·UAV clear, GX3·GX4).
namespace rocks::graphics::gles {

// 텍스처 유닛 배정이다(ShaderSystem 7.2절 4항): PS·CS 0부터, VS 16부터. 업로드는 그리기 유닛과
// 겹치지 않는 유닛에서 묶는다(ES 3.2의 GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS 최소 96 안).
inline constexpr GLuint PixelTextureUnit = 0;
inline constexpr GLuint VertexTextureUnitBase = 16;
inline constexpr GLuint UploadTextureUnit = 32;
// 마지막으로 묶은 target을 기억하는 텍스처 유닛 수다(BindUnitTexture). 데스크톱 드라이버의
// GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS(NVIDIA 192)까지 덮는다. 이보다 큰 유닛은 기억 없이 다른
// target을 모두 푼다.
inline constexpr GLuint TrackedTextureUnitCount = 192;
static_assert(UploadTextureUnit < TrackedTextureUnitCount,
              "The upload texture unit must be tracked like draw units");
// SetSampler 값의 desc 캐시 칸 수다(다른 backend의 샘플러 캐시와 같다).
inline constexpr uint32 SamplerCacheCapacity = 256;
// 샘플러 slot에 준 값이 없음을 나타내는 boundSamplers_ 값이다.
inline constexpr uint16 NoBoundSampler = 0xFFFF;
// 조회 수단이 없는 버퍼 최대 크기의 보수적 값이다(D3D 보장식의 하한 128 MiB, DeviceLimits).
inline constexpr uint64 ConservativeBufferBytes = uint64{128} << 20;
// 루트 상수 에뮬레이션 배열(uniform highp vec4|ivec4|uvec4 <단계>u_<타입>[N])의 vec4 한 칸 byte
// 수다(ShaderSystem 7.2절 4항, UE `$Globals`의 pu_h 자리). 배열과 그리기별 상수 byte 사이 복사는
// 쿠킹된 GLES 바인딩 머리(값 2)의 복사 표가 정한다.
inline constexpr uint32 RootConstantVectorBytes = 4 * sizeof(GLfloat);
static_assert(MaxDrawConstantBytes % RootConstantVectorBytes == 0,
              "Draw constants must be a whole number of vec4 slots");

// 로그 카테고리다(LoggingSystem 13절: 장치 생성·present 실패·장치 손실, 검증 계층 메시지).
inline constexpr LogCategory LogGraphicsOpenGL{"Graphics.OpenGL"};
inline constexpr LogCategory LogGraphicsOpenGLValidation{"Graphics.OpenGL.Validation"};

// 검증 메시지를 ID마다 한 번 남기려고 기억하는 ID 수다. 다 차면 새 ID는 세기만 하고 남기지 않는다
// (할당 없이 반복 로그를 막는다).
inline constexpr uint32 MaxLoggedValidationIds = 64;

// 셰이더·프로그램 info log를 옮길 때 쓰는 고정 버퍼 크기다(넘는 부분은 자른다).
inline constexpr GLsizei InfoLogBytes = 2048;

// 텍스처 한 변의 최대 크기다(ES 3.2 GL_MAX_TEXTURE_SIZE 최소 보장은 2048이고 장치 값으로 다시
// 줄인다. D3D12와 같은 상한 16384를 넘지 않는다).
inline constexpr uint32 MaxTextureExtent = 16384;

// mip 사슬 길이의 상한이다(16384 한 변의 전체 사슬 15단 + 여유, D3D·Vulkan backend와 같다).
inline constexpr uint32 MaxMipLevels = 16;

struct BufferRecord {
    GLuint buffer = 0;
    uint64 size = 0;
    BufferDesc desc;
    // 살아 있는 view 수다. 0이 아닐 때 Retire하면 버퍼 이름은 orphanBuffers_로 옮겨 마지막 view를
    // 놓을 때 지운다(storage view는 그리기 때 버퍼 이름으로 묶는다).
    uint32 viewCount = 0;
    // 차지하는 장치 메모리다(데이터 크기로 센다. GL은 할당 크기를 알려 주지 않는다).
    CountedDeviceMemory counted;
};

struct OrphanBuffer {
    GLuint buffer = 0;
    uint32 viewCount = 0;
    CountedDeviceMemory counted;
};

// 버퍼 view(GX2)다. typed는 버퍼 텍스처 객체(glTexBufferRange), 구조화·raw는 glBindBufferRange로
// 묶는 (buffer, offset, size)다.
struct BufferViewRecord {
    GLuint texture = 0;
    GLuint buffer = 0;
    SlotHandle source;
    uint64 offset = 0;
    uint64 size = 0;
    // 구조화 view의 원소 byte다(셰이더 선언 stride와 대조한다).
    uint32 stride = 0;
    PixelFormat format = PixelFormat::Unknown;
    BufferViewKind kind = BufferViewKind::Typed;
    ViewAccess access = ViewAccess::Read;
    PixelShaderType shaderType = PixelShaderType::None;
};

struct TextureRecord {
    GLuint texture = 0;
    // 텍스처마다의 샘플러 객체다(TextureDesc::sampler). 선형 필터를 받지 않는 형식(정수·깊이)은
    // 최근접 필터로 만든다(ES에서 그 조합은 불완전 텍스처다).
    GLuint sampler = 0;
    // sampler를 요청 필터로 만들었는가다(최근접으로 바꾸지 않음 — 장치 기본 이방성 재풀이가 이
    // 객체의 GL_TEXTURE_MAX_ANISOTROPY만 다시 준다, Docs/Design/Renderer 33장).
    bool samplerFilterable = false;
    // RenderTarget이면 색 attachment 하나의 framebuffer다.
    GLuint framebuffer = 0;
    // 차원과 그 GL 대상(TEXTURE_2D·2D_ARRAY·3D·CUBE_MAP·CUBE_MAP_ARRAY)이다.
    TextureDimension dimension = TextureDimension::Texture2D;
    GLenum target = GL_TEXTURE_2D;
    uint32 width = 0;
    uint32 height = 0;
    // 3D 깊이다(다른 차원은 1).
    uint32 depth = 1;
    uint32 mipLevels = 1;
    // subresource slice 수(TextureSliceCount)다. 2D 배열·cube 배열은 GL layer 수, cube는 면 6이다.
    uint32 slices = 1;
    PixelFormat format = PixelFormat::Unknown;
    // 묶을 때 셰이더가 읽는 성분 대응이다(TextureDesc·TextureViewDesc::swizzle). 성분 대응은 GL
    // 텍스처 객체 상태라 view와 원 텍스처가 공유하므로, 묶을 때마다 형식 흉내(A8)·스텐실 plane
    // 대응과 합성해 TEXTURE_SWIZZLE_R/G/B/A로 다시 정한다(BindPassTexture).
    ChannelSwizzle swizzle;
    // TextureUsage::DepthStencil로 만들었다(초기 데이터 없음).
    bool depthTarget = false;
    // TextureUsage::RenderTarget으로 만들었다. framebuffer는 2D만 갖는다(2D 밖 차원·다른 mip은
    // 패스 framebuffer에 붙인다, 텍스처 GX2 C부).
    bool renderTarget = false;
    // 만든 용도다(view는 원 텍스처의 용도, ResolveTextureViewRange).
    TextureUsage usage = TextureUsage::Sampled;
    // MSAA 표본 수다(TextureDesc::sampleCount). 2 이상이면 target이 TEXTURE_2D_MULTISAMPLE이다.
    uint32 sampleCount = 1;
    // view의 mip·slice 범위다(view가 아니면 전체). texture view가 없어 읽기 view는 텍스처 전체를
    // 묶고(셰이더가 TextureViewBaseMip을 쓴다), 쓰기 view는 이 범위의 level을 image로 묶는다.
    ResolvedSubresourceRange viewRange;
    // 쓰기 view(ViewAccess::ReadWrite)다. SetWritableTexture로만 묶는다(glBindImageTexture).
    bool writable = false;
    // 층 하나만 고른 쓰기 view(TextureViewDesc::sliceCount 1)다. 그 층을 layered 아닌 2D 이미지로
    // 묶는다. 아니면 확장 view가 아닌 쓰기 view는 level의 모든 층을 layered로 묶는다(층 일부는
    // 셰이더가 TextureViewBaseSlice를 더한다, RenderBase 개정 78).
    bool singleLayerWrite = false;
    // 깊이·스텐실 텍스처를 묶을 때 읽는 plane이다(GL_DEPTH_STENCIL_TEXTURE_MODE, 1이면 스텐실).
    // 이 값은 텍스처 객체 상태라 묶을 때마다 다시 정한다.
    uint32 plane = 0;
    // GL 텍스처 객체가 깊이·스텐실 형식이다(묶을 때 plane으로 읽기 대상을 정한다). view도 원
    // 텍스처의 값을 갖는다.
    bool depthStencilTexture = false;
    // 텍스처 생성 때의 샘플러 설명이다(view가 같은 설명으로 자기 샘플러를 만든다).
    SamplerDesc samplerDesc;
    // 다른 텍스처의 GL 텍스처 객체를 공유하는 view다(CreateTextureView). 텍스처 객체는 원 기록이
    // 놓는다. 업로드·readback·그리기 대상이 될 수 없다.
    bool isView = false;
    // 확장 texture view로 만든 자기 텍스처 이름을 가진 view다(Retire가 그 이름을 지운다).
    bool ownsTexture = false;
    SlotHandle source;
    // 이 텍스처를 가리키는 살아 있는 view 수다. 0이 아니면 Retire는 기록을 남겨 두고
    // (retirePending) 마지막 view를 놓을 때 함께 놓는다(텍스처 객체 이름을 view보다 먼저 지우지
    // 않는다).
    uint32 viewCount = 0;
    bool retirePending = false;
    // 차지하는 장치 메모리다(BufferRecord::counted와 같다). view는 비어 있다.
    CountedDeviceMemory counted;
};

// 기록에서 되찾은 텍스처 설정이다(공용 검사에 넘긴다 — 용도와 샘플러는 넣지 않는다).
inline TextureDesc DescribeRecord(const TextureRecord& record) noexcept {
    TextureDesc desc;
    desc.dimension = record.dimension;
    desc.width = record.width;
    desc.height = record.height;
    desc.depth = record.depth;
    desc.arraySize = TextureArraySizeFromSlices(record.dimension, record.slices);
    desc.format = record.format;
    desc.mipLevels = record.mipLevels;
    desc.sampleCount = record.sampleCount;
    return desc;
}

// mip level 하나의 데이터 byte다(모든 slice·깊이 면, TextureMipBytes와 같은 값).
inline uint64 MipBytes(const TextureRecord& record, uint32 level) noexcept {
    const uint32 depth =
        record.dimension == TextureDimension::Texture3D ? MipExtent(record.depth, level) : 1u;
    return PixelFormatImageBytes(record.format, MipExtent(record.width, level),
                                 MipExtent(record.height, level)) *
           depth * record.slices;
}

// 루트 상수 복사 하나다: 그리기별 상수 byte[sourceOffset, +vectors × 16)를 location부터 vec4
// vectors개로 올린다.
struct GlesRootCopy {
    GLint location = -1;
    GLsizei vectors = 0;
    uint32 sourceOffset = 0;
    shader::ShaderGlesUniformType type = shader::ShaderGlesUniformType::Float;
};

// 파이프라인 하나의 루트 상수 복사 수 상한이다(단계 둘 × 타입 셋 구간이면 충분하다).
inline constexpr uint32 MaxGlesRootCopies = 16;

// 상수 버퍼 복사 하나다(RenderBase 9.11절 4항): 묶인 (stage, slot) 버퍼 byte[sourceOffset, +vectors
// × 16)를 location부터 vec4 vectors개로 올린다.
struct GlesConstantCopy {
    uint32 stage = 0;
    uint32 slot = 0;
    GLint location = -1;
    GLsizei vectors = 0;
    uint32 sourceOffset = 0;
    shader::ShaderGlesUniformType type = shader::ShaderGlesUniformType::Float;
};

// 파이프라인 하나의 상수 버퍼 복사 수 상한이다(단계 둘 × slot 14 × 타입 셋 구간보다 넉넉하다).
inline constexpr uint32 MaxGlesConstantCopies = 128;

// 상수 버퍼 handle 하나(CPU 사본)다. identity는 장치 안 고유하고 version은 갱신마다 오른다.
struct ConstantBufferRecord {
    explicit ConstantBufferRecord(Allocator& allocator) noexcept : bytes(allocator) {
    }

    ConstantBufferLifetime lifetime = ConstantBufferLifetime::SingleFrame;
    Array<uint8> bytes;
    uint64 identity = 0;
    uint64 version = 0;
};

struct PipelineRecord {
    GLuint program = 0;
    GLuint vertexArray = 0;
    // 루트 상수 복사(바인딩 머리의 루트 상수 복사 표를 링크 때 uniform 위치로 바꾼 것)다.
    GlesRootCopy rootCopies[MaxGlesRootCopies] = {};
    uint32 rootCopyCount = 0;
    // 상수 버퍼 복사(값 2 복사 표의 상수 버퍼 부분)와, 이 program에 (단계, slot)마다 마지막으로
    // 올린 (identity, version)이다(uniform은 program 상태다 — RenderBase 9.4절 업로드 판단).
    GlesConstantCopy constantCopies[MaxGlesConstantCopies] = {};
    uint32 constantCopyCount = 0;
    uint64 uploadedIdentity[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    uint64 uploadedVersion[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    // 고정 slot 표(셰이더 layout의 유닛·binding)다.
    PipelineSlots slots;
    // 선언한 그리기별 상수 byte 수다(SetDrawConstants 크기 검사).
    uint32 drawConstantBytes = 0;
    // stream별 stride와 배치가 선언한 stream mask다.
    uint32 strides[MaxVertexStreams] = {};
    uint32 streamMask = 0;
    // 고정 기능 상태다(GX3). SetPipeline이 GL 상태로 건다.
    GLenum topology = GL_TRIANGLES;
    uint32 colorTargetCount = 1;
    ColorTargetBlend blend[MaxColorTargets];
    bool alphaToCoverage = false;
    DepthStencilState depthStencil;
    RasterState raster;
    // 깊이·스텐실을 쓴다(읽기 전용 깊이 attachment에서 그리기를 거른다).
    bool writesDepthStencil = false;
    // 표본 수(PipelineDesc::sampleCount)다. draw는 pass attachment 표본 수와 같아야 한다(다르면
    // 무시 — IgnoredDraws).
    uint32 sampleCount = 1;
    // compute 프로그램이다(Dispatch만 쓴다).
    bool compute = false;
    // VS·PS(compute면 CS)가 읽는 버퍼 view slot과 CS가 쓰는 slot이다(program introspection).
    DrawBufferSlots bufferSlots;
    DrawBufferSlots writeSlots;
    // compute(또는 PS storage image)가 텍스처 image로 쓰는 쓰기 slot 비트다(SetWritableTexture가
    // 묶여야 한다).
    uint32 writeTextures = 0;
};

struct SwapChainRecord {
    PlatformSurface surface = nullptr;
    // 프레임을 그리는 offscreen 색 텍스처와 그 framebuffer다(저장소 첫 행 = 이미지 위쪽). present가
    // Y를 뒤집어 창에 blit한다.
    GLuint texture = 0;
    GLuint framebuffer = 0;
    // SwapChainEncoding::Raw 패스를 그리는 같은 크기 RGBA8 텍스처와 framebuffer다(rawByCopy_인
    // 장치에서 처음 쓸 때 만든다. 기록이 끝나면 byte를 texture로 옮긴다).
    GLuint rawTexture = 0;
    GLuint rawFramebuffer = 0;
    uint32 width = 0;
    uint32 height = 0;
    bool vsync = true;
    // present하지 않은 기록이 이 백버퍼에 그렸다(그리는 중인 프레임, SwapChainPassDesc). load
    // Load는 이때만 받는다.
    bool frameOpen = false;
};

// fence 완료 뒤에 지울 GL 객체다(장치 계약: OpenGL도 fence 뒤 회수).
enum class RetiredKind : uint8 {
    Buffer,
    Texture,
    Pipeline,
    SwapChain
};

struct RetiredObject {
    RetiredKind kind = RetiredKind::Buffer;
    // Buffer: 버퍼. Texture: 텍스처·샘플러·framebuffer. Pipeline: 프로그램·정점 배열.
    // SwapChain: 텍스처·framebuffer와 표면.
    GLuint objects[3] = {};
    PlatformSurface surface = nullptr;
    uint64 fenceValue = 0;
    // 기록 중인(아직 제출하지 않은) 프레임이 쓸 수 있다. EndFrame이 그 프레임의 fence 값을 정한다.
    bool pending = false;
    // 이 기록이 사라질 때 장치 메모리의 합에서 빠진다.
    CountedDeviceMemory counted;
};

// 비동기 readback 하나다(pixel pack buffer). fenceValue 제출이 끝나면 map해서 읽는다.
struct ReadbackRecord {
    GLuint buffer = 0;
    uint64 fenceValue = 0;
    uint32 width = 0;
    uint32 height = 0;
    // 호출자에게 줄 byte 수다(width × height 이미지 하나, Rocks 배치).
    uint64 bytes = 0;
    // pack buffer의 byte 수다. 표준 읽기 조합으로 읽었으면(convert) Rocks 배치로 옮겨 준다.
    uint64 readBytes = 0;
    PixelFormat format = PixelFormat::Unknown;
    bool convert = false;
};

// OpenGL staging은 CPU 메모리다(TextureStreaming 5.4절). client 메모리 업로드(glTexSubImage2D·
// glBufferSubData)는 호출이 반환되면 원본을 다시 써도 되므로 fence를 기다리지 않는다.
class GlesStagingSource final : public StagingSource {
public:
    Result<StagingMemory> CreateStaging(uint64 bytes) noexcept override;
    void DestroyStaging(const StagingMemory& memory) noexcept override;

    Allocator* allocator = nullptr;
};

// timestamp query 결과를 읽는다(GX9). Harvest가 fence 완료 뒤에만 부르지만 결과가 아직 보이지 않을
// 수 있으므로 가용 여부를 먼저 본다. GL_EXT_disjoint_timer_query가 있으면 끊김 표시를 읽어 그
// 묶음을 무효로 한다.
class GlesTimestampSource final : public TimestampSource {
public:
    TimestampReadState ReadTimestamps(TimestampRange range, uint64* ticks) noexcept override;

    const GlesFunctions* gl = nullptr;
    const GlesTimerQueryFunctions* timer = nullptr;
    const GLuint* queries = nullptr;
    bool disjointDetection = false;
};

class GlesDevice final : public Device, private CommandContext {
public:
    explicit GlesDevice(Allocator& allocator) noexcept;
    ~GlesDevice() override;

    // context를 만들고 기본 상태·흰색 텍스처·관찰 스레드를 준비한다. 실패하면 failure에 적는다.
    Result<void> Initialize(const DeviceDesc& desc, const OpenGLDeviceOptions& options,
                            GlesCreateFailure& failure) noexcept;

    // --- Device ---
    DeviceInfo Info() const noexcept override;
    const DeviceCaps& Caps() const noexcept override;
    uint32 GetPixelFormatSampleCounts(PixelFormat format) const noexcept override;
    Result<BufferViewHandle> CreateBufferView(BufferHandle buffer,
                                              const BufferViewDesc& desc) noexcept override;
    Result<void> ReadBuffer(BufferHandle buffer, uint64 offset, Span<uint8> out) noexcept override;
    Result<SwapChainHandle> CreateSwapChain(const SwapChainDesc& desc) noexcept override;
    Result<void> ResizeSwapChain(SwapChainHandle handle, uint32 width,
                                 uint32 height) noexcept override;
    Result<void> SetSwapChainColorSpace(SwapChainHandle handle,
                                        SwapChainColorSpace colorSpace) noexcept override;
    Result<SwapChainDisplay> QuerySwapChainDisplay(SwapChainHandle handle) noexcept override;
    Result<BufferHandle> CreateBuffer(const BufferDesc& desc,
                                      Span<const uint8> initial) noexcept override;
    Result<BufferHandle> CreateZeroedBuffer(const BufferDesc& desc) noexcept override;
    Result<TextureHandle> CreateTexture(const TextureDesc& desc,
                                        Span<const uint8> pixels) noexcept override;
    Result<PipelineHandle> CreatePipeline(const PipelineDesc& desc) noexcept override;
    Result<PipelineHandle> CreateComputePipeline(const ComputePipelineDesc& desc) noexcept override;
    PixelFormatCaps GetPixelFormatCaps(PixelFormat format) const noexcept override;
    Result<TextureHandle> CreateTextureView(TextureHandle texture,
                                            const TextureViewDesc& desc) noexcept override;
    Result<TextureSubresources>
    GetTextureSubresources(TextureHandle texture) const noexcept override;
    Result<void> ReadTexture(TextureHandle texture, uint32 mipLevel, uint32 plane,
                             Span<uint8> out) noexcept override;
    using Device::BeginFrame;
    Result<CommandContext*> BeginFrame(const SwapChainPassDesc& desc) noexcept override;
    Result<CommandContext*> BeginPass(const PassDesc& pass) noexcept override;
    Result<GpuFencePoint> EndFrame() noexcept override;
    Result<void> ReadPixels(TextureHandle handle, Span<uint8> out) noexcept override;
    void Retire(BufferHandle handle) noexcept override;
    void Retire(BufferViewHandle handle) noexcept override;
    // 상수 버퍼(GlesDeviceConstants.cpp)는 CPU 사본이다.
    Result<ConstantBufferHandle> CreateConstantBuffer(ConstantBufferLifetime lifetime,
                                                      Span<const uint8> contents) noexcept override;
    Result<void> UpdateConstantBuffer(ConstantBufferHandle buffer,
                                      Span<const uint8> contents) noexcept override;
    void Retire(ConstantBufferHandle buffer) noexcept override;

    // 상수 버퍼 업로드 판단 계수(시험·진단)다: 올린 (program, 단계, slot) 수와 건너뛴 수.
    uint64 ConstantUploads() const noexcept {
        return constantUploads_;
    }

    uint64 ConstantUploadSkips() const noexcept {
        return constantUploadSkips_;
    }

    void Retire(TextureHandle handle) noexcept override;
    void Retire(PipelineHandle handle) noexcept override;
    Result<ShaderHandle> CreateShader(const ShaderCodeDesc& desc) noexcept override;
    void Retire(ShaderHandle shader) noexcept override;

    void Retire(SwapChainHandle handle) noexcept override;
    void ReclaimCompleted() noexcept override;
    Result<void> WaitIdle() noexcept override;
    Result<void> UpdateBuffer(BufferHandle handle, uint64 offset,
                              Span<const uint8> data) noexcept override;
    Result<void> UpdateTexture(TextureHandle handle, uint32 mipLevel,
                               Span<const uint8> pixels) noexcept override;
    Result<void> UpdateTextureRegion(TextureHandle texture, uint32 mipLevel,
                                     const TextureRegion2D& region, uint64 sourceRowPitch,
                                     Span<const uint8> pixels) noexcept override;
    Result<void> ClearRenderTexture(TextureHandle texture,
                                    const ClearColor& color) noexcept override;
    Result<GpuFencePoint> SubmitUploads() noexcept override;
    UploadStats UploadStatistics() const noexcept override;
    Result<StagingBuffer> AcquireStaging(uint64 bytes) noexcept override;
    Result<void> CopyTextureMips(TextureHandle destination, uint32 destinationMip,
                                 TextureHandle source, uint32 sourceMip,
                                 uint32 mipCount) noexcept override;
    Result<void> UploadBufferFromBuffer(BufferHandle destination, uint64 destinationOffset,
                                        BufferHandle source, uint64 sourceOffset,
                                        uint64 size) noexcept override;
    Result<void> UploadTextureFromStaging(TextureHandle handle, uint32 mipLevel,
                                          StagingHandle staging, uint64 offset) noexcept override;
    Result<void> UploadBufferFromStaging(BufferHandle handle, uint64 destinationOffset,
                                         StagingHandle staging, uint64 sourceOffset,
                                         uint64 size) noexcept override;
    void ReleaseStaging(StagingHandle staging) noexcept override;
    StagingStats StagingStatistics() const noexcept override;
    Result<ReadbackRequest> RequestReadback(TextureHandle target, uint32 mipLevel,
                                            uint32 layer) noexcept override;
    Result<bool> TryReadback(ReadbackHandle handle, Span<uint8> out) noexcept override;
    void ReleaseReadback(ReadbackHandle handle) noexcept override;
    usize CollectTimestamps(Span<TimestampSample> out) noexcept override;
    Result<ClockCalibration>
    CalibrateClocks(QueueKind queue = QueueKind::Graphics) noexcept override;
    GpuFencePoint LastSubmittedFence(QueueKind queue = QueueKind::Graphics) const noexcept override;
    Result<void> QueueWait(QueueKind queue, GpuFencePoint point) noexcept override;
    Result<bool> IsFenceComplete(GpuFencePoint point) const noexcept override;
    Result<platform::WaitResult> WaitFence(GpuFencePoint point, uint32 timeoutMs) noexcept override;
    Result<void> NotifyFence(GpuFencePoint point, FenceCallback callback,
                             void* context) noexcept override;
    bool IsLost() const noexcept override;
    bool IsOwnerThread() const noexcept override;
    Result<void> ReleaseOwnership() noexcept override;
    Result<void> AcquireOwnership() noexcept override;
    uint64 RejectedCalls() const noexcept override;
    usize PendingRetireCount() const noexcept override;
    DeviceMemoryUsage QueryMemoryUsage() const noexcept override;
    uint64 PresentCount() const noexcept override;
    StringView LastError() const noexcept override;
    uint64 IgnoredDraws() const noexcept override;
    uint64 NullTextureBindings() const noexcept override;
    Result<void> SetDefaultMaxAnisotropy(uint32 maxAnisotropy) noexcept override;
    Result<void> SetTextureSampler(TextureHandle texture,
                                   const SamplerDesc& sampler) noexcept override;
    uint32 DefaultMaxAnisotropy() const noexcept override;
    uint64 ValidationErrorCount() const noexcept override;

private:
    // --- CommandContext ---
    void SetPipeline(PipelineHandle handle) noexcept override;
    void SetVertexBuffers(uint32 firstStream,
                          Span<const VertexBufferBinding> buffers) noexcept override;
    void SetIndexBuffer(BufferHandle buffer, IndexFormat format, uint64 offset) noexcept override;
    void SetTexture(ShaderStage stage, uint32 slot, TextureHandle handle) noexcept override;
    void ClearTexture(ShaderStage stage, uint32 slot) noexcept override;
    Result<void> SetSampler(ShaderStage stage, uint32 slot,
                            const SamplerDesc* sampler) noexcept override;
    Result<TextureViewInfo> GetTextureViewInfo(TextureHandle texture) noexcept override;
    Result<BufferViewInfo> GetBufferViewInfo(BufferViewHandle view) noexcept override;
    void SetBufferView(uint32 slot, BufferViewHandle view) noexcept override;
    void SetConstantBuffer(ShaderStage stage, uint32 slot,
                           ConstantBufferHandle buffer) noexcept override;
    Result<void> SetConstantData(ShaderStage stage, uint32 slot,
                                 Span<const uint8> bytes) noexcept override;
    Result<void> SetDrawConstants(Span<const uint8> bytes) noexcept override;
    void Draw(uint32 vertexCount, uint32 instanceCount, uint32 firstVertex) noexcept override;
    void DrawIndexed(uint32 indexCount, uint32 instanceCount, uint32 firstIndex) noexcept override;
    Result<void> CopyPassTarget(TextureHandle destination) noexcept override;
    void Transition(Span<const ResourceTransition> transitions) noexcept override;
    // 분리 전이다. 드라이버가 암묵 전이하므로 begin은 짝만 열고 end는 Transition과 같다.
    SplitTransition BeginTransitions(Span<const ResourceTransition> transitions) noexcept override;
    void EndTransitions(SplitTransition split,
                        Span<const ResourceTransition> transitions) noexcept override;
    Result<uint64> WriteTimestamp() noexcept override;
    void PushMarker(StringView name) noexcept override;
    void PopMarker() noexcept override;
    // --- GX3·GX4(GlesDeviceCommands.cpp) ---
    void SetWritableBufferView(uint32 slot, BufferViewHandle view) noexcept override;
    void SetWritableTexture(uint32 slot, TextureHandle view) noexcept override;
    void DrawIndirect(BufferHandle arguments, uint64 offset) noexcept override;
    void DrawIndexedIndirect(BufferHandle arguments, uint64 offset) noexcept override;
    void Dispatch(uint32 groupCountX, uint32 groupCountY, uint32 groupCountZ) noexcept override;
    void DispatchIndirect(BufferHandle arguments, uint64 offset) noexcept override;
    void SetViewport(const Viewport& viewport) noexcept override;
    void SetScissor(const ScissorRect& scissor) noexcept override;
    void SetStencilReference(uint32 reference) noexcept override;
    Result<void> CopyBuffer(BufferHandle destination, uint64 destinationOffset, BufferHandle source,
                            uint64 sourceOffset, uint64 size) noexcept override;
    Result<void> CopyTexture(TextureHandle destination, TextureHandle source) noexcept override;
    Result<void> CopyTextureRegion(TextureHandle destination, TextureHandle source,
                                   const TextureCopyRegion& region) noexcept override;
    // CheckTextureCopyRegion이 받는 형식 짝 가운데 이 context의 glCopyImageSubData가 옮길 수 있는
    // 것인지다.
    bool CanCopyBetweenFormats(const TextureRecord& destination,
                               const TextureRecord& source) const noexcept;
    Result<void> ClearWritableBufferView(BufferViewHandle view, uint32 value) noexcept override;

    // 그래픽 파이프라인의 고정 기능 상태를 GL 상태로 건다(SetPipeline).
    void ApplyPipelineState(const PipelineRecord& pipeline) noexcept;
    // 스텐실 비교 함수·기준 값을 건다(파이프라인과 SetStencilReference).
    void ApplyStencilFunction(const PipelineRecord& pipeline) noexcept;
    // 패스가 바꾼 GL 상태를 기본값으로 되돌린다(EndFrame, present blit·readback 전).
    void ResetPassState() noexcept;
    // 그리기 직전 조건(파이프라인 종류·attachment·stream·view·읽기 전용 깊이·index)을 보고
    // 상수·view를 건다. 그릴 수 없으면 null이다.
    const PipelineRecord* PrepareDraw(bool indexed) noexcept;
    // 그리기의 PS image 쓰기를 기록한다(barrier는 FlushPixelWrites가 pass 경계에서 한 번 낸다 —
    // PS storage image가 없으면 아무것도 안 한다).
    void FinishDraw(const PipelineRecord& pipeline) noexcept;
    // 미룬 PS image 쓰기 barrier를 낸다(pass 경계 — 전이·dispatch·복사·clear·프레임 끝, RenderBase
    // 개정 94). 미룬 쓰기가 없으면 아무것도 안 한다.
    void FlushPixelWrites() noexcept;
    // dispatch 직전 조건을 보고 상수·읽기·쓰기 view를 건다.
    const PipelineRecord* PrepareDispatch() noexcept;
    // 간접 인자 버퍼(Indirect 용도, offset 4 byte 배수, 범위 안)의 GL 이름이다. 아니면 0이다.
    GLuint IndirectArguments(BufferHandle arguments, uint64 offset, uint64 bytes) const noexcept;

    // 검증 메시지 id를 처음 보면 기억하고 true다(이미 남겼거나 기억 칸이 차면 false).
    bool FirstValidationMessage(GLuint id) noexcept;

    static void DebugMessage(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                             const GLchar* message, const void* user);

    // 지금 실패 문구를 적을 곳이다. 문맥이 걸린 파이프라인 만들기면 그 호출의 문구고, 아니면
    // lastError_다.
    String& ErrorText() noexcept {
        return compiles_.ErrorText(lastError_);
    }

    // message를 LastError에 두고 DependencyFailed로 실패한다. 직전 GL 오류가 있으면 그 이름과
    // 값을 덧붙인다(원본 오류 보존).
    Result<void> Fail(const char* message) noexcept;

    template <class T>
    Result<T> FailWith(const char* message) noexcept {
        auto failed = Fail(message);
        return Result<T>::Failure(failed.Error());
    }

    // message를 LastError에 두고 error로 실패한다.
    Result<void> Reject(const Diagnostic& message, ErrorCode error) noexcept;
    // 텍스처의 내용을 채운 GL 호출이 오류를 남겼으면 message로 실패한다. 채우기 전에
    // DiscardGlErrors를 부른다.
    Result<void> CheckTextureContents(const char* message) noexcept;
    // 패스 끝 MSAA resolve다(EndFrame).
    void ResolveAttachments() noexcept;
    // 묶인 framebuffer(target)의 attachment에 텍스처의 (mip, slice)를 붙인다. 2D·MSAA는
    // FramebufferTexture2D, cube는 면 대상, 2D 배열·cube 배열·3D는 FramebufferTextureLayer다.
    void AttachTextureLevel(GLenum target, GLenum attachment, const TextureRecord& record,
                            uint32 mipLevel, uint32 slice) noexcept;
    // 묶인 그리기 framebuffer의 색 버퍼 하나를 형식에 맞는 값으로 지운다.
    void ClearColorBuffer(uint32 drawBuffer, PixelFormat format, const ClearColor& clear) noexcept;
    // SetDrawConstants 거부(묶인 파이프라인 없음, 크기가 선언과 다름)의 InvalidArgument다.
    Result<void> RejectDrawConstantSize(bool pipelineBound, usize bytes,
                                        uint32 drawConstantBytes) noexcept;

    // 자원 생성·파괴는 어느 표면에 붙어 있든 이 context면 된다. 붙어 있지 않을 때만 장치 표면에
    // 붙인다.
    bool MakeCurrentForResources() noexcept;

    // graphics queue에 fence를 넣고 다음 값을 돌려준다. fence를 만들지 못하면 glFinish로 끝내고
    // token 없이 알린다(관찰 스레드가 곧바로 완료로 본다). context를 붙일 수 없으면 완료를 지어내지
    // 않고 장치 손실로 게시하며 값을 올리지 않는다(돌려준 값이 직전 값과 같다).
    uint64 Submit() noexcept;

    void Defer(RetiredObject&& entry) noexcept;
    void AssignPendingRetires(uint64 value) noexcept;
    void DeleteRetired(uint64 completed) noexcept;
    void DeleteObject(const RetiredObject& entry) noexcept;
    void ReleaseTexture(const TextureRecord& record) noexcept;
    // 텍스처 기록 하나를 회수 대기로 넘기고 표에서 뺀다(view면 샘플러만 놓는다).
    void RetireTextureRecord(SlotHandle slot, TextureRecord& record) noexcept;

    // 스왑체인의 offscreen 색 텍스처를 width × height로 (다시) 만든다.
    bool CreateBackBuffer(SwapChainRecord& record, uint32 width, uint32 height) noexcept;
    // Raw 패스용 RGBA8 텍스처를 만든다(이미 있으면 그대로).
    bool CreateRawBackBuffer(SwapChainRecord& record) noexcept;
    // Raw 패스용 텍스처를 회수 대기로 넘긴다(없으면 아무 일도 하지 않는다).
    void RetireRawBackBuffer(SwapChainRecord& record) noexcept;
    // 스왑체인 크기의 두 텍스처 사이에 byte를 그대로 옮긴다(RGBA8·SRGB8_ALPHA8은 같은 크기
    // 부류다).
    void CopyBackBufferBytes(const SwapChainRecord& record, GLuint from, GLuint to) noexcept;
    // 스왑체인 Raw 기록을 닫는다: 쓰기 스위치를 되돌리거나 RGBA8 텍스처를 백버퍼로 옮긴다.
    void EndRawSwapChainPass() noexcept;

    // 색 attachment 하나의 framebuffer를 만든다. 완전하지 않으면 0이다.
    GLuint CreateColorFramebuffer(GLuint texture, GLenum target = GL_TEXTURE_2D) noexcept;

    // 텍스처 하나의 샘플러 객체를 만든다. filterable이 false면(정수·깊이 형식) 최근접 필터다.
    // filterable은 형식이 선형 필터를 받는지다(비교 샘플러의 깊이 형식은 선형 필터를 받는다).
    GLuint CreateSampler(const SamplerDesc& desc, bool filterable) noexcept;
    // 이미 있는 샘플러 객체의 값을 모두 desc로 바꾼다(filterable은 CreateSampler와 같다).
    void WriteSampler(GLuint sampler, const SamplerDesc& desc, bool filterable) noexcept;
    // 이방성 샘플러 객체의 배율을 준다(장치 한도로 자름, 확장이 없으면 아무것도 하지 않는다).
    void ApplySamplerAnisotropy(GLuint sampler, uint32 maxAnisotropy) noexcept;

    // texture mip 하나를 올린다(업로드 유닛에서 묶는다). 원본은 Rocks 배치(mip 안 plane 순서)다.
    // 깊이·스텐실은 plane을 GL 외부 배치로 엮는 임시 버퍼가 필요하다(할당 실패면 OutOfMemory).
    // mip 하나(모든 slice·깊이 면, TextureDesc 초기 픽셀 배치)를 올린다.
    Result<void> UploadMip(const TextureRecord& record, uint32 level, const uint8* pixels) noexcept;
    // 2D 이미지 images개(같은 크기)를 GL 외부 배치로 바꿔(깊이 형식 묶기) 대상 하나에 올린다.
    Result<void> UploadImages(const TextureRecord& record, GLenum target, uint32 level,
                              uint32 firstLayer, uint32 images, const uint8* pixels) noexcept;

    // mip 하나를 색 attachment로 읽어 Rocks 배치로 out에 둔다(ReadTexture·ReadPixels·readback의
    // 공통 경로). 읽기 조합은 구현 선택 조합이 업로드 배치와 같으면 그것, 아니면 표준 조합이다.
    // layer는 배열 layer·cube 면(cube 배열은 cube × 6 + 면)·3D 깊이 면이다.
    Result<void> ReadColorLevel(const TextureRecord& record, uint32 mipLevel, uint32 layer,
                                Span<uint8> out) noexcept;
    // 깊이·스텐실 plane 하나를 셰이더로 R32F·R32UI 대상에 옮겨 읽는다(ES는 깊이·스텐실을
    // glReadPixels로 읽지 못한다).
    Result<void> ReadDepthPlane(const TextureRecord& record, uint32 mipLevel, uint32 plane,
                                Span<uint8> out) noexcept;
    // 지금 읽기 framebuffer에서 읽을 조합을 고른다. direct면 업로드 배치 그대로다.
    GlesReadPair ChooseReadPair(const GlesTextureFormat& format, bool& direct) noexcept;
    // framebuffer의 색 attachment 0을 pixel pack buffer로 읽고 map해 out에 옮긴다.
    Result<void> ReadFramebuffer(GLuint framebuffer, uint32 width, uint32 height,
                                 const GlesReadPair& pair, uint8* out, uint64 bytes) noexcept;
    // 깊이·스텐실 읽기용 프로그램·정점 배열·최근접 샘플러를 처음 쓸 때 만든다.
    Result<void> PrepareDepthReads() noexcept;

    // 쿠킹된 ESSL 단계들을 컴파일·링크하고 루트 상수 복사 표를 uniform 위치로 바꾼다(실패하면
    // 프로그램을 지운다).
    Result<void> LinkProgram(Span<const DeviceShaderCode* const> stages,
                             PipelineRecord& record) noexcept;
    // --- 장치 능력·버퍼 view(GlesDeviceBuffers.cpp) ---
    // 장치 한도·기능과 형식별 MSAA 표본 수를 채운다(생성 때 한 번, debug output을 켜기 전).
    void QueryDeviceCaps(bool desktopContext, bool clipControl) noexcept;
    bool BufferViewsBound(const PipelineRecord& pipeline) const noexcept;
    // 파이프라인 slot 표의 자원(텍스처·버퍼 view·compute 쓰기)을 layout의 유닛·binding에 묶는다
    // (그리기·dispatch 직전).
    // 파이프라인 slot 표대로 자원을 건다. 공유 샘플러에 준 값이 없으면 거짓이다(그리기·dispatch를
    // 무시한다, RenderBase 9.13절 3항).
    bool ApplySlots(const PipelineRecord& pipeline) noexcept;
    // 텍스처 자리 binding에 묶인 텍스처다. 묶이지 않았거나 없어졌으면 그 자리의 모양과 값의 종류에
    // 맞는 대체 텍스처이고, 대체가 없는 모양이면 null이다(그리기를 무시한다).
    const TextureRecord* BoundTexture(uint32 stage,
                                      const PipelineSlotBinding& binding) const noexcept;
    // 셰이더가 읽을 수 있는 묶인 텍스처다. 없으면 null이다.
    const TextureRecord* ReadableTexture(uint32 stage, uint32 slot) const noexcept;
    void ReleaseViewSource(const BufferViewRecord& view) noexcept;
    Result<GLuint> CompileShader(GLenum stage, StringView source) noexcept;
    void StoreLog(GLuint object, bool shader) noexcept;

    void InitializeTimestamps() noexcept;
    // 기록을 시작하고 pass_의 framebuffer에 load 동작(clear)을 한다(pass_는 호출자가 채운다).
    void StartPass(const PassDesc& pass) noexcept;
    void BindPassTexture(const TextureRecord& record, GLuint unit) noexcept;
    // 유닛을 활성으로 하고 target에 texture를 묶는다. 같은 유닛의 다른 target에 남은 텍스처는
    // 먼저 푼다: 한 유닛에 target이 다른 텍스처가 둘 이상 묶여 있으면 NVIDIA ES profile은 그
    // 유닛을 읽는 그리기를 GL_INVALID_OPERATION("program texture usage")으로 버린다(한 유닛에
    // 형식이 다른 sampler를 두지 말라는 ES 규칙보다 엄격하다). 텍스처를 묶는 곳은 모두 이 함수를
    // 쓴다.
    void BindUnitTexture(GLuint unit, GLenum target, GLuint texture) noexcept;
    void ApplyVertexBuffer(uint32 stream) noexcept;
    void ApplyIndexBuffer() noexcept;
    const PipelineRecord* DrawablePipeline() const noexcept;
    void ApplyConstants(const PipelineRecord& pipeline) noexcept;
    // 파이프라인이 읽는 상수 버퍼를 올린다(바뀐 것만). 하나라도 없거나 작으면 거짓이다.
    bool ApplyConstantBuffers(SlotHandle pipeline) noexcept;

    // 스왑체인 텍스처를 창 표면의 기본 framebuffer에 Y를 뒤집어 blit한다(장치 context를 그
    // 표면에 붙인다). 끝나면 기록 중인 패스 대상과 viewport를 다시 묶는다. 표면에 붙이지 못하면
    // 장치 표면으로 되돌리고 false다.
    bool PresentBlit(const SwapChainRecord& record) noexcept;

    String adapterName_;
    String lastError_;
    // 만든 자원이 차지하는 장치 메모리다(QueryMemoryUsage). 자원 기록들이 가리키므로 표보다 먼저
    // 선언한다.
    DeviceMemoryCounter memoryCounter_;
    SlotArray<BufferRecord> buffers_;
    SlotArray<TextureRecord> textures_;
    SlotArray<PipelineRecord> pipelines_;
    SlotArray<SwapChainRecord> swapChains_;
    Array<RetiredObject> retired_;
    SlotArray<ReadbackRecord> readbacks_;
    SlotArray<BufferViewRecord> bufferViews_;
    // 상수 버퍼(9.11절): handle 표, 기록 명령 사본(기록마다 비우는 저장소와 (단계, slot)별 위치),
    // 묶음, identity 계수, 업로드 판단 계수다.
    Allocator& allocator_;
    // 파이프라인을 만드는 동안의 상태다. 소유 스레드만 쓴다.
    PipelineCompileState compiles_;
    SlotArray<ConstantBufferRecord> constantBuffers_;
    Array<uint8> transientConstants_;
    usize transientOffsets_[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    uint32 transientBytes_[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    uint64 transientIdentity_[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    struct BoundConstant {
        SlotHandle handle;
        // 참이면 기록 명령 사본이다.
        bool data = false;
    };
    BoundConstant boundConstants_[ConstantBufferStageCount][MaxConstantBufferSlots] = {};
    uint64 constantIdentity_ = 0;
    uint64 constantUploads_ = 0;
    uint64 constantUploadSkips_ = 0;
    Array<OrphanBuffer> orphanBuffers_;
    // 장치 능력(GX1)과 형식별 MSAA 표본 수다(생성 때 정해진다).
    DeviceCaps caps_;
    uint32 sampleCounts_[MaxPixelFormatNumber + 1] = {};
    uint32 apiVersion_ = 0;
    GlesStagingSource stagingSource_;
    UniquePtr<StagingPool> staging_;
    UniquePtr<GlesPlatform> platform_;
    // platform_->Gl()의 사본이다(호출마다 간접 참조를 줄인다).
    GlesFunctions gl_;
    GlesFeatures features_;
    // 형식 번호마다의 능력이다(장치 생성 때 features_로 한 번 채운다).
    PixelFormatCaps formatCaps_[MaxPixelFormatNumber + 1] = {};
    // 깊이·스텐실 plane 읽기 자원이다(PrepareDepthReads).
    GLuint depthReadProgram_ = 0;
    GLuint stencilReadProgram_ = 0;
    GLint depthReadLevel_ = -1;
    GLint stencilReadLevel_ = -1;
    GLuint readVertexArray_ = 0;
    GLuint readSampler_ = 0;
    GlesTimerQueryFunctions timer_;
    // GPU 계측(GX9): timestamp query 묶음과 제출별 구간 장부다. GL_TIMESTAMP
    // 값의 단위는 ns다.
    static constexpr uint32 TimestampQueryCount = TimestampPoolQueries;
    static constexpr uint64 TimestampNanosecondFrequency = 1000000000;
    GLuint timestampQueries_[TimestampQueryCount] = {};
    GlesTimestampSource timestampSource_;
    TimestampRing timestamps_;
    bool timestampsReady_ = false;
    // 지금 프레임에서 열린 debug group 수다.
    uint32 markerDepth_ = 0;
    uint32 maxTextureExtent_ = 0;
    // 기록 중인 패스의 대상이다(CopyPassTarget). 스왑체인이면 swapChain이 있고 texture는 null이다.
    struct PassTarget {
        GLuint framebuffer = 0;
        uint32 width = 0;
        uint32 height = 0;
        PixelFormat format = PixelFormat::Unknown;
        TextureHandle texture;
        SwapChainHandle swapChain;
        // 스왑체인 패스의 encoding이 Raw다.
        bool raw = false;
        // BeginPass의 attachment들이다(GX4). 색 1개·깊이 없음이면 텍스처의 framebuffer, 아니면
        // 장치의 패스 framebuffer(passFramebuffer_)에 붙인다.
        uint32 colorCount = 0;
        TextureHandle colors[MaxColorTargets];
        TextureHandle depth;
        bool depthReadOnly = false;
        // 색 attachment마다 패스 끝에 resolve할 대상이다(ColorAttachment::resolveTarget).
        TextureHandle resolves[MaxColorTargets];
        // attachment 표본 수다(1이면 MSAA가 아니다).
        uint32 sampleCount = 1;
        // 색 attachment 0의 mip과 resolve 대상의 mip·slice다(텍스처 GX2 C부).
        uint32 firstColorMip = 0;
        uint32 resolveMips[MaxColorTargets] = {};
        uint32 resolveSlices[MaxColorTargets] = {};
    };
    PassTarget pass_;
    SubstituteTextures substitutes_;
    // 지금 기록의 스왑체인(BeginFrame)과 EndFrame이 present할지다.
    SwapChainHandle presentTarget_;
    bool presentOnEnd_ = false;
    // EndFrame이 낸 present 수다(PresentCount).
    uint64 presents_ = 0;
    PipelineHandle boundPipeline_;
    // 기록 중 묶인 정점·index 버퍼다(파이프라인을 바꾸면 그 정점 배열에 다시 묶는다).
    struct BoundVertexBuffer {
        BufferHandle buffer;
        uint64 offset = 0;
    };
    struct BoundIndexBuffer {
        BufferHandle buffer;
        IndexFormat format = IndexFormat::UInt16;
        uint64 offset = 0;
    };
    BoundVertexBuffer boundVertex_[MaxVertexStreams];
    BoundIndexBuffer boundIndex_;
    BufferViewHandle boundViews_[MaxDrawBufferViews];
    // compute 쓰기 slot에 묶인 view와 스텐실 기준 값이다(GX4).
    BufferViewHandle boundWriteViews_[MaxDrawBufferViews];
    // compute 쓰기 slot에 묶인 텍스처 쓰기 view다(버퍼 view와 같은 slot 공간, 하나만 남는다).
    TextureHandle boundWriteTextures_[MaxDrawBufferViews];
    uint32 stencilReference_ = 0;
    // MRT·깊이 패스가 attachment를 붙이는 framebuffer다(처음 쓸 때 만든다).
    GLuint passFramebuffer_ = 0;
    // resolve 대상의 mip·slice를 붙이는 framebuffer다(처음 쓸 때 만든다).
    GLuint resolveFramebuffer_ = 0;
    // glPolygonOffsetClampEXT다(GL_EXT_polygon_offset_clamp가 없으면 null).
    void (*polygonOffsetClamp_)(GLfloat, GLfloat, GLfloat) = nullptr;
    // glPolygonMode(데스크톱 core)·glPolygonModeNV(GL_NV_polygon_mode)다(둘 다 없으면 null —
    // wireframeFill을 공개하지 않는다).
    void (*polygonMode_)(GLenum, GLenum) = nullptr;
    // glTextureViewOES·glTextureViewEXT다(GL_OES_texture_view·GL_EXT_texture_view가 없으면 null,
    // RenderBase 4.4절 텍스처 GX2 나머지 B부). 있으면 읽기 view를 진짜 view 텍스처로 만든다.
    void (*textureView_)(GLuint, GLenum, GLuint, GLenum, GLuint, GLuint, GLuint, GLuint) = nullptr;
    // 기록의 그리기별 상수 값이다(기록 시작 때 0, 그리기·dispatch 때 program에 올린다).
    alignas(16) uint8 constants_[MaxDrawConstantBytes] = {};
    uint64 ignoredDraws_ = 0;
    // SetTexture가 묶지 못한 수다(NullTextureBindings).
    uint64 nullTextureBindings_ = 0;
    uint64 validationErrors_ = 0;
    // 마지막으로 제출한 fence 값이다.
    uint64 fenceValue_ = 0;
    FenceTimeline timeline_;
    DeviceOwnership ownership_;
    // 기록 중 열린 분리 전이 짝이다.
    SplitTransitionTracker splits_;
    // 장치 셰이더(CreateShader — ESSL과 layout·바인딩 머리의 CPU 사본)다.
    DeviceShaderTable shaders_;
    // 단계·텍스처 유닛마다 SetTexture로 묶은 텍스처(그리기·dispatch 때 파이프라인 텍스처 유닛에
    // 건다, 비면 흰색)와 샘플러 slot마다 SetSampler로 준 값의 캐시 칸이다(RenderBase 9.13절).
    SlotHandle boundTextures_[ConstantBufferStageCount][MaxResourceSlots] = {};
    uint16 boundSamplers_[ConstantBufferStageCount][MaxResourceSlots] = {};
    // 텍스처 유닛마다 마지막으로 텍스처를 묶은 target이다(0은 없음, BindUnitTexture). 텍스처를
    // 지우면 GL이 묶음을 풀어 실제보다 오래 남을 수 있으나 그때는 빈 풀기 호출 하나만 더 한다.
    GLenum unitTargets_[TrackedTextureUnitCount] = {};
    // SetSampler 값의 desc 캐시다(장치 수명 동안 유지). 선형 필터를 받지 않는 형식용 최근접 판을
    // 함께 만든다(CreateSampler의 filterable).
    struct SamplerCacheEntry {
        SamplerDesc desc;
        GLuint filtering = 0;
        GLuint point = 0;
    };
    SamplerCacheEntry samplerCache_[SamplerCacheCapacity] = {};
    uint32 samplerCacheCount_ = 0;
    bool recording_ = false;
    // 그리기의 PS image 쓰기가 아직 barrier 앞인가다(FlushPixelWrites).
    bool pixelWritesPending_ = false;
    // 장치 기본 이방성이다(SetDefaultMaxAnisotropy — 1–16·장치 한도로 자른 값).
    uint32 defaultMaxAnisotropy_ = DefaultDeviceMaxAnisotropy;
    bool constantsDirty_ = false;
    bool validation_ = false;
    // present·패스 복사 blit에서 sRGB 쓰기 스위치를 끄고 byte를 그대로 옮기는지다(PlatformInfo::
    // rawSrgbBlit이고 스위치가 있을 때).
    bool rawSrgbBlit_ = false;
    // Raw 스왑체인 패스를 RGBA8 텍스처와 byte 복사로 그리는지다(sRGB 쓰기 스위치가 없거나
    // OpenGLDeviceOptions::copyRawSwapChain).
    bool rawByCopy_ = false;
    // 이미 로그로 남긴 검증 메시지 ID다(ID마다 한 번).
    GLuint loggedValidationIds_[MaxLoggedValidationIds] = {};
    uint32 loggedValidationCount_ = 0;
    // present 실패를 남겼는지다(연속 실패는 한 번만 남기고 성공하면 다시 남긴다).
    bool presentFailureLogged_ = false;
    // 장치 손실 전이를 남겼는지다.
    bool lossLogged_ = false;
};

} // namespace rocks::graphics::gles
