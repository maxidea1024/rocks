#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/AccelerationStructure.h>
#include <Graphics/ConstantBuffer.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/NativeInterop.h>
#include <Graphics/ResourceAccess.h>
#include <Platform/Sync.h>

namespace rocks::graphics {

// 한 프레임(또는 offscreen 패스)의 그리기 명령 기록기다. Device::BeginFrame·BeginPass가
// 돌려주며 EndFrame까지만 유효하다. 기록 순서대로 실행된다.
//
// async compute 기록(PassDesc::queue = AsyncCompute, RenderBase 8절 RG4)은 compute 명령만 받는다:
// SetPipeline(compute 파이프라인)·SetTexture·SetSampler·SetBufferView·SetWritableBufferView·
// SetWritableTexture·SetDrawConstants·SetConstantBuffer·SetConstantData·Dispatch·DispatchIndirect·ClearWritableBufferView·CopyBuffer·
// 전이(IsComputeQueueAccess 상태 사이, 분리 전이 포함)·WriteTimestamp·PushMarker·PopMarker. 그 밖의
// 호출(그리기·viewport·scissor·스텐실 기준·graphics 파이프라인·그 밖 상태의 전이)은 무시하고
// IgnoredDraws를 올린다. 값을 돌려주는 CopyTexture·CopyTextureRegion·CopyPassTarget은
// InvalidArgument다. 장치가 메우는 암묵 전이도 compute 상태 사이만 낸다(아니면 그 묶기를 무시한다).
class CommandContext {
public:
    // 파이프라인을 묶는다. 이미 묶인 정점 버퍼는 새 파이프라인 배치의 stride로 다시 묶인다.
    // 그리기는 파이프라인 표본 수(PipelineDesc::sampleCount)가 지금 패스 attachment 표본 수와 같을
    // 때만 실행하고, 아니면 무시하고 IgnoredDraws를 올린다(RenderBase 개정 76).
    virtual void SetPipeline(PipelineHandle pipeline) noexcept = 0;

    // firstStream부터 차례로 정점 버퍼를 묶는다(stream 0–7, offset은 버퍼 안 byte 위치). 범위 밖
    // stream은 무시한다. offset은 4 byte 배수로 둔다: Vulkan은 속성 주소가 성분 크기 배수여야 해서
    // 아니면 그 stream을 묶지 않은 것으로 보고 그리기를 무시한다(IgnoredDraws).
    //
    // 사용 예(위치 stream 0, 인스턴스 stream 1):
    //   const VertexBufferBinding buffers[] = {{positions, 0}, {instances, 0}};
    //   commands.SetVertexBuffers(0, buffers);
    //   commands.Draw(6, instanceCount);
    virtual void SetVertexBuffers(uint32 firstStream,
                                  Span<const VertexBufferBinding> buffers) noexcept = 0;

    // index 버퍼를 묶는다(BufferUsage::Index로 만든 버퍼, offset은 byte 위치). offset은 index 크기
    // 배수로 둔다: Vulkan은 아니면 index 버퍼가 없는 것으로 보고 그리기를 무시한다(IgnoredDraws).
    virtual void SetIndexBuffer(BufferHandle buffer, IndexFormat format,
                                uint64 offset = 0) noexcept = 0;

    // --- 텍스처·샘플러(RenderBase 9.13절) ---
    //
    // slot은 그 단계 셰이더 바인딩 layout(값 1)의 SRV 텍스처·샘플러 slot(backend 위치, 0 –
    // MaxResourceSlots-1)이다: D3D t·s register, Vulkan binding, GLES 텍스처 유닛(VS 16부터)과
    // 샘플러 선언 순번. 형식마다 다르므로 값 1에서 얻는다(RenderBase 자원 지도, 또는
    // FindTextureSlot·FindSamplerSlot). 묶음은 단계마다 따로이고 기록 안에서 SetPipeline을 넘어
    // 유지되며 기록 시작 때 모두 빈다. 범위 밖 stage·slot은 무시한다.

    // 텍스처(또는 Read view)를 묶는다. null·stale handle, ReadWrite view, SRV가 없는 텍스처는
    // 묶지 않은 slot으로 두고 Device::NullTextureBindings가 센다(RenderBase 경로는 0이어야 한다 —
    // RenderBase 11.4절 4항). 묶지 않은 slot은 셰이더가 선언한 모양의 1x1 대체 텍스처를 읽는다:
    // float는 흰색, 정수는 0이다(SubstituteTextures.h). 대체가 없는 모양(여러 표본)이면 그 그리기를
    // 무시한다. 묶지 않은 것은 세지 않는다. Read view면 그
    // mip·slice 범위만 셰이더 읽기 상태로 바꾼다(같은 텍스처의 다른 범위를 SetWritableTexture로
    // 함께 묶을 수 있다). 범위가 이미 묶인 파이프라인 종류의 읽기 상태(compute는 SrvCompute, 그
    // 밖은 SrvGraphics)면 바꾸지 않으므로, 명시 전이(렌더 그래프)와 함께 쓰는 compute pass는
    // SetPipeline을 먼저 부른다.
    //
    // 사용 예(PS Texture2D Albedo·Texture2DArray Layers):
    //   auto albedo = FindTextureSlot(pixelLayout, "Albedo");
    //   commands.SetTexture(ShaderStage::Pixel, albedo.Value(), albedoTexture);
    //   commands.SetTexture(ShaderStage::Pixel, layersSlot, layersTexture);
    virtual void SetTexture(ShaderStage stage, uint32 slot, TextureHandle texture) noexcept = 0;

    // 텍스처 slot을 기록 시작 때 상태로 비운다(RenderBase 9.13절 2항, 개정 79). 뒤 그리기는 그
    // slot을 묶지 않은 slot으로 보고 대체 텍스처를 읽으며 NullTextureBindings를 세지
    // 않는다(SetTexture(null)은 대체 묶음이라 센다). 그리기 하나가 묶은 텍스처를 뒤 그리기에 남기지
    // 않을 때 쓴다 — 샘플러의 SetSampler(stage, slot, nullptr)와 짝이다. 범위 밖 stage·slot은
    // 무시한다.
    //
    // 사용 예(그린 뒤 머티리얼 텍스처 slot 정리):
    //   commands.SetTexture(ShaderStage::Pixel, slot, texture);
    //   commands.DrawIndexed(count, 1, first);
    //   commands.ClearTexture(ShaderStage::Pixel, slot);
    virtual void ClearTexture(ShaderStage stage, uint32 slot) noexcept = 0;

    // 샘플러 slot의 값을 준다(결정 R12). 자기 샘플러(<texture>Sampler) slot은 준 값이 있으면 그
    // 값, 없으면 짝 텍스처 slot에 묶인 텍스처의 TextureDesc::sampler를 쓴다. 공유 샘플러
    // (SharedWrapSampler·SharedClampSampler) slot은 준 값만 쓰며, 값이 없으면 그리기·dispatch를
    // 무시하고 IgnoredDraws를 올린다. sampler가 null이면 준 값을 지운다. 값은 장치의 desc 캐시로
    // 풀며(같은 desc는 같은 backend 객체) 호출 뒤 sampler를 버려도 된다. 비교 여부는 셰이더
    // 선언(SamplerComparisonState)과 같아야 한다(장치는 검사하지 않는다). AnisotropicPoint는
    // CreateTexture와 같이 하드웨어 대응이 없으면 AnisotropicLinear로 만든다.
    //
    // 사용 예(PS가 SharedClampSampler로 샘플링한다):
    //   SamplerDesc clamp;
    //   clamp.addressU = clamp.addressV = AddressMode::Clamp;
    //   auto set = commands.SetSampler(ShaderStage::Pixel, sharedClampSlot, &clamp);
    //
    // 실패: 기록 중 아님·범위 밖 stage·slot·IsValidSamplerDesc 위반 InvalidArgument, desc 캐시가
    // 가득 참 CapacityExceeded, API 실패는 그 오류다. 실패하면 그 slot의 앞 값은 그대로다.
    virtual Result<void> SetSampler(ShaderStage stage, uint32 slot,
                                    const SamplerDesc* sampler) noexcept = 0;

    // 버퍼 view slot(0 – MaxDrawBufferViews-1)에 읽기 view를 묶는다(PipelineDesc 이름 표, GX2).
    // null handle이면 slot을 비운다. 그리기는 파이프라인이 읽는 slot마다 같은 종류(Typed는 같은 값
    // 계열)의 view가 묶였을 때만 실행하고, 아니면 무시하고 IgnoredDraws를 올린다
    // (DrawBufferSlotsSatisfied). 범위 밖 slot, stale handle, ReadWrite view(그래픽 단계 UAV는
    // 없다)도 그 slot을 비운다. 묶인 view의 버퍼를 Retire해도 view가 자원을 붙든다.
    //
    // 사용 예(PS가 Buffer<float4> Lights를 읽고 파이프라인 bindings.bufferViews[0] = "Lights"):
    //   commands.SetPipeline(pipeline);
    //   commands.SetBufferView(0, lightsView);
    //   commands.Draw(3);
    //
    // 버퍼 상태: 셰이더 읽기 전 접근은 SrvGraphics다. 렌더 그래프 밖 그리기는 장치가 업로드 뒤
    // 읽기를 보장한다(D3D12는 버퍼 암묵 승격, Vulkan은 업로드 기록 끝 barrier, D3D11·OpenGL ES는
    // 드라이버).
    virtual void SetBufferView(uint32 slot, BufferViewHandle view) noexcept = 0;

    // 그리기별 상수(RenderBase 결정 R7)를 bytes로 바꾼다. 묶인 파이프라인(그래픽·compute)이 있어야
    // 하고 bytes.Size()가 그 파이프라인의 drawConstantBytes와 같아야 한다(0 byte 파이프라인에는 빈
    // Span만 맞다). bytes는 호출 안에서 복사하므로 호출 뒤 버려도 된다.
    //
    // 값의 수명: 기록(BeginFrame·BeginOffscreen·BeginPass)마다 MaxDrawConstantBytes byte 값 하나가
    // 0으로 시작한다. 이 함수는 그 앞 bytes.Size() byte를 바꾸고, SetPipeline은 값을 바꾸지 않는다.
    // 그리기·dispatch는 묶인 파이프라인이 선언한 앞 drawConstantBytes byte를 읽는다. 그래서 같은
    // 크기 파이프라인으로 바꿔도 다시 올릴 필요가 없고, 올리지 않은 상수는 0이다.
    //
    // 사용 예(셰이더 ROCKS_ROOT_CONSTANTS(DrawData, Draw), DrawData { float4x4 transform; float4
    // color; }):
    //   struct ObjectConstants { float transform[16]; float color[4]; };   // 80 byte
    //   desc.drawConstantBytes = sizeof(ObjectConstants);                  // 파이프라인 생성
    //   ...
    //   commands.SetPipeline(pipeline);
    //   auto set = commands.SetDrawConstants(DrawConstantBytes(object));
    //   commands.Draw(3);
    //
    // 실패: 기록 중 아님·묶인 파이프라인 없음·크기가 선언과 다름 InvalidArgument(LastError에 두
    // 크기). 실패하면 값은 그대로다.
    virtual Result<void> SetDrawConstants(Span<const uint8> bytes) noexcept = 0;

    // --- 상수 버퍼(RenderBase 9.11절 GX6) ---
    //
    // slot은 그 단계 셰이더 바인딩 layout(값 1)의 상수 버퍼 slot(backend 위치, 0 –
    // MaxConstantBufferSlots-1)이다. 형식마다 다르므로 값 1에서 얻는다(RenderBase
    // ShaderBindingMap의 단계별 자리, 또는 FindConstantBufferSlot). 묶음은 단계마다 따로이고 기록
    // 안에서 SetPipeline을 넘어 유지되며 기록 시작 때 모두 빈다. 그리기·dispatch는 파이프라인이
    // 읽는 (단계, slot)마다 셰이더 선언 크기 이상의 버퍼가 묶였을 때만 실행하고, 아니면 무시하고
    // IgnoredDraws를 올린다 (ConstantBuffersSatisfied). 버퍼는 CPU 가시 메모리이고 GPU가 읽기만
    // 하므로 전이가 없다.

    // handle을 묶는다. null·stale handle은 slot을 비우고, 범위 밖 stage·slot은 무시한다. handle은
    // 그리기 때 그 순간의 내용으로 푼다: UpdateConstantBuffer 앞에 기록한 그리기는 옛 내용, 뒤의
    // 그리기는 새 내용을 읽는다. Retire된 handle은 빈 slot이다(이미 기록한 그리기는 그대로 읽는다).
    //
    // 사용 예(PS cbuffer Material):
    //   auto material = device.CreateConstantBuffer(ConstantBufferLifetime::MultiFrame,
    //                                                ConstantBufferBytes(values));
    //   commands.SetConstantBuffer(ShaderStage::Pixel, materialSlot, material.Value());
    //   commands.Draw(3);
    virtual void SetConstantBuffer(ShaderStage stage, uint32 slot,
                                   ConstantBufferHandle buffer) noexcept = 0;

    // bytes를 이 기록의 상수 ring에 복사해 묶는다(UE SingleDraw, handle 없음). 값은 다시 묶거나
    // 기록이 끝날 때까지 유효하고, 호출 뒤 bytes를 버려도 된다. 그리기마다 바뀌는 작은 cbuffer에
    // 쓴다(더 작은 값은 SetDrawConstants).
    //
    // 실패: 기록 중 아님·범위 밖 stage·slot·크기 규칙 위반(IsValidConstantBufferBytes)
    // InvalidArgument(그 slot의 앞 묶음은 그대로다), ring이 이 기록만으로 찼으면
    // CapacityExceeded, 메모리·API 실패는 그 오류다. InvalidArgument가 아닌 실패는 그 slot을
    // 비운다(뒤 그리기는 무시된다).
    virtual Result<void> SetConstantData(ShaderStage stage, uint32 slot,
                                         Span<const uint8> bytes) noexcept = 0;

    // 기본도형을 그린다(파이프라인 topology, 정점 vertexCount개 × 인스턴스 instanceCount개,
    // firstVertex부터). base
    // instance는 0으로 고정한다(SV_InstanceID의 base 포함 여부가 backend마다 달라서다). 정점 입력이
    // 없는 배치는 정점 버퍼 없이 그린다. 파이프라인이 없거나 배치가 선언한 stream에 정점 버퍼가
    // 묶이지 않았으면 무시하고 IgnoredDraws를 올린다(Development 진단).
    virtual void Draw(uint32 vertexCount, uint32 instanceCount = 1,
                      uint32 firstVertex = 0) noexcept = 0;

    // index 버퍼로 그린다(firstIndex부터 indexCount개). base vertex·base instance는 0이다. index
    // 버퍼가 없으면 Draw와 같이 무시한다. index 값의 범위 검사는 하지 않는다(장치가 index 내용을
    // CPU에 남기지 않는다).
    virtual void DrawIndexed(uint32 indexCount, uint32 instanceCount = 1,
                             uint32 firstIndex = 0) noexcept = 0;

    // --- 명령 기록 확장(RenderBase 4.4절 GX4, Renderer RQ3) ---
    //
    // 간접 그리기·dispatch 인자는 Indirect 용도 버퍼의 offset(4 byte 배수)에 놓인
    // DrawIndirectArguments·DrawIndexedIndirectArguments·DispatchIndirectArguments 하나다. 인자를
    // GPU가 썼다면 앞에 그 버퍼의 IndirectArgs 전이가 필요하다(렌더 그래프 밖 기록은 장치가
    // 메운다). 아래 그리기·dispatch는 조건(파이프라인 종류·묶은 자원·인자 범위)이 맞지 않으면
    // 무시하고 IgnoredDraws를 올린다.

    // Draw와 같은 조건에서 buffer[offset]의 DrawIndirectArguments로 그린다.
    virtual void DrawIndirect(BufferHandle arguments, uint64 offset) noexcept = 0;

    // DrawIndexed와 같은 조건에서 buffer[offset]의 DrawIndexedIndirectArguments로 그린다.
    // OpenGL ES는 간접 인자의 firstIndex에 index 버퍼 offset을 더할 곳이 없어 SetIndexBuffer
    // offset이 0일 때만 그린다(아니면 무시하고 IgnoredDraws).
    virtual void DrawIndexedIndirect(BufferHandle arguments, uint64 offset) noexcept = 0;

    // 묶인 compute 파이프라인(CreateComputePipeline)으로 그룹 groupCountX × Y × Z개를 실행한다.
    // 그룹 수는 DeviceLimits::computeGroupCount 안이어야 한다. 읽는 slot·쓰는 slot에 맞는 view가
    // 묶여야 한다(SetBufferView·SetWritableBufferView·SetWritableTexture). 색·깊이 attachment가
    // 있는 패스 안에서도 부를 수 있다(Vulkan은 render pass를 닫고 다시 연다).
    virtual void Dispatch(uint32 groupCountX, uint32 groupCountY = 1,
                          uint32 groupCountZ = 1) noexcept = 0;

    // Dispatch와 같은 조건에서 buffer[offset]의 DispatchIndirectArguments로 실행한다.
    virtual void DispatchIndirect(BufferHandle arguments, uint64 offset) noexcept = 0;

    // compute 쓰기 버퍼 view slot(0 – MaxDrawBufferViews-1, bindings.writableBuffers)에 ReadWrite
    // view를 묶는다. null handle·Read view·stale handle은 slot을 비운다. 그래픽 단계에는 UAV가
    // 없으므로 그리기는 이 slot을 쓰지 않는다.
    virtual void SetWritableBufferView(uint32 slot, BufferViewHandle view) noexcept = 0;

    // compute 쓰기 slot(0 – MaxDrawBufferViews-1)에 ReadWrite 텍스처 view(TextureViewDesc::access,
    // Storage 텍스처의 mip 하나)를 묶는다. 셰이더는 bindings.writableTextures 이름의 RWTexture2D·
    // RWTexture2DArray·RWTexture3D(형식은 ROCKS_IMAGE_FORMAT)다.
    // 쓰기 slot은 SetWritableBufferView와 같은 번호 공간이라 한 slot에는 나중에 묶은 하나만 남는다.
    // view의 범위만 UAV 상태로 바꾼다. null handle·Read view·stale handle은 slot을 비운다.
    // dispatch는 파이프라인이 텍스처로 쓰는 slot마다 텍스처 view가 묶였을 때만 실행한다(아니면
    // IgnoredDraws).
    //
    // 사용 예(mip k를 읽어 mip k + 1을 쓴다):
    //   commands.SetPipeline(downsample);
    //   commands.SetTexture(ShaderStage::Compute, sourceSlot, mipK);  // Read view, mip k
    //   commands.SetWritableTexture(0, mipK1);  // ReadWrite view, firstMip k + 1
    //   commands.Dispatch(groupsX, groupsY);
    virtual void SetWritableTexture(uint32 slot, TextureHandle view) noexcept = 0;

    // viewport·scissor를 바꾼다. 패스 시작 때 둘 다 대상 전체로 돌아간다. 크기 0 viewport는
    // 무시한다.
    virtual void SetViewport(const Viewport& viewport) noexcept = 0;
    virtual void SetScissor(const ScissorRect& scissor) noexcept = 0;

    // 스텐실 기준 값이다(패스 시작 때 0).
    virtual void SetStencilReference(uint32 reference) noexcept = 0;

    // 버퍼 구간 복사다(GPU, 기록 순서). 실패: stale StaleHandle, 0 크기·범위 밖·같은 버퍼끼리(한
    // 자원이 복사 원본·대상 상태를 함께 가질 수 없다)·offset·크기가 4 byte 배수 아님
    // InvalidArgument.
    virtual Result<void> CopyBuffer(BufferHandle destination, uint64 destinationOffset,
                                    BufferHandle source, uint64 sourceOffset,
                                    uint64 size) noexcept = 0;

    // 텍스처 mip 0 전체 복사다(history·distortion용). 두 텍스처는 크기·형식·표본 수가 같고 view가
    // 아니어야 하며 지금 패스의 attachment가 아니어야 한다. MSAA(표본 수 2 이상)면 표본마다 그대로
    // 복사한다(resolve가 아니다 — UE RHICopyTexture와 같다). 실패: stale StaleHandle, 조건 위반
    // InvalidArgument.
    virtual Result<void> CopyTexture(TextureHandle destination, TextureHandle source) noexcept = 0;

    // 텍스처의 사각형 하나를 다른 텍스처의 자리에 복사한다(UE RHICopyTexture의 영역 복사). 대상의
    // 나머지 내용은 그대로다. 두 텍스처는 서로 다르고 view와 지금 패스의 attachment가 아니어야
    // 한다. 형식은 같거나 sRGB 짝이거나, 원본의 정수 texel 하나가 대상의 압축 블록 하나와 같은
    // byte여야 한다. 자세한 규칙은 CheckTextureCopyRegion이다. 실패: stale StaleHandle, 규칙 위반
    // InvalidArgument, 장치가 이 형식 짝을 옮기지 못함 Unsupported(textureRegionCopyReinterpret가
    // 없는 장치의 texel → 블록, 데스크톱 GL의 ETC2·ASTC, OpenGL ES의 BGRA8과 그 sRGB 짝).
    //
    // 사용 예(compute shader가 만든 압축 블록을 BC 텍스처에 넣는다):
    //   TextureCopyRegion region;
    //   region.destinationOffset = tileOrigin;           // 대상 texel, 블록 크기의 배수
    //   region.size = IntVec2(tileSize / 4, tileSize / 4);  // 원본 texel = 블록
    //   commands.CopyTextureRegion(pool, blocks, region);
    virtual Result<void> CopyTextureRegion(TextureHandle destination, TextureHandle source,
                                           const TextureCopyRegion& region) noexcept = 0;

    // 쓰기 view 범위의 모든 32-bit word를 value로 채운다(UAV clear, D3D
    // ClearUnorderedAccessViewUint· Vulkan vkCmdFillBuffer와 같은 bit 그대로). raw view와
    // R32Uint·R32Sint typed view만 받는다(다른 typed 형식은 형식 변환이 backend마다 다르고, 구조화
    // view는 D3D12가 clear를 받지 않는다). 실패: stale StaleHandle, 기록 중 아님·Read view
    // InvalidArgument, 구조화 view·그 밖의 typed 형식 Unsupported.
    virtual Result<void> ClearWritableBufferView(BufferViewHandle view, uint32 value) noexcept = 0;

    // --- 광선 추적 가속 구조(Docs/Design/RayScene 2장, DeviceFeatures::rayQuery) ---
    //
    // graphics와 async compute 기록 모두에서 되고, attachment가 있는 패스 안에서도 된다(Vulkan은
    // render pass를 닫고 다시 연다). 빌드 앞에 저장소는 AccelerationStructureWrite, 정점·index·
    // 인스턴스 버퍼는 SrvCompute, scratch는 UavCompute로, 읽기 앞에 저장소는
    // AccelerationStructureRead로 전이한다(렌더 그래프 밖 기록은 장치가 메운다).

    // BLAS 여럿을 빌드하거나 갱신한다. 한 호출 안의 빌드는 순서가 없으므로 저장소와 scratch
    // 구간이 서로 겹치면 안 된다. 실패하면 아무것도 기록하지 않는다. 빈 목록은 성공이다.
    //
    // 사용 예(두 메시를 scratch 한 버퍼로):
    //   builds[1].scratchOffset = firstSizes.buildScratchBytes;  // 이미 256의 배수다
    //   if (auto built = commands.BuildBottomLevels(builds); !built) { return built; }
    //
    // 실패: 기록 중 아님·규칙 위반(ValidateBottomLevelBuild 등)·저장소나 scratch가 작음·처음
    // 빌드와 다른 갱신(BottomLevelSignature) InvalidArgument, stale StaleHandle, 기능 없음
    // Unsupported.
    virtual Result<void> BuildBottomLevels(Span<const BottomLevelBuild> builds) noexcept {
        (void)builds;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // TLAS를 빌드한다. 인스턴스가 가리키는 BLAS의 빌드는 이 명령 앞에 끝나 있어야 한다(그 저장소의
    // AccelerationStructureWrite → AccelerationStructureRead 전이). 실패는 BuildBottomLevels와
    // 같다.
    virtual Result<void> BuildTopLevel(const TopLevelBuild& build) noexcept {
        (void)build;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 지금까지 그린 패스 대상(스왑체인 백버퍼 또는 BeginPass의 색 attachment 0)을 destination
    // RenderTarget에 그대로 복사한다. 복사 결과는 이미지 위쪽이 첫 행인 배치라 ReadPixels로 읽으면
    // offscreen 패스와 같은 배치다. 창 출력 확인(시험)·화면 캡처용이며, 복사 뒤에도 같은 패스에
    // 계속 그릴 수 있다.
    //
    // 사용 예(창에 그린 프레임 읽기):
    //   auto frame = device.BeginFrame(swapChain, clear);
    //   ... 그리기 ...
    //   frame.Value()->CopyPassTarget(capture);   // capture: 창과 같은 크기의 RenderTarget
    //   device.EndFrame();
    //   device.ReadPixels(capture, pixels);
    //
    // 실패: stale handle StaleHandle, RenderTarget이 아니거나 크기·형식이 패스 대상과 다르거나
    // 패스 대상 자신이면 InvalidArgument, 기록 중이 아니면 InvalidArgument.
    virtual Result<void> CopyPassTarget(TextureHandle destination) noexcept = 0;

    // --- 명시 접근 상태와 전이(RenderBase 4.4절 GX5) ---

    // 자원 접근 상태를 바꾼다. 이 호출 앞에 기록한 명령의 접근이 끝난 뒤, 뒤에 기록할 명령 전에
    // 바뀐다(begin·end를 한 지점에서 한다. 나눠 내려면 BeginTransitions·EndTransitions). 렌더
    // 그래프가 pass prologue에서 부른다. 각 전이의 before·after 규칙은 ResourceTransition 주석이다.
    //
    // 사용 예(렌더 타깃으로 그린 텍스처를 다음 pass에서 읽기):
    //   const ResourceTransition toRead{.texture = sceneColor,
    //                                   .before = ResourceAccess::RenderTarget,
    //                                   .after = ResourceAccess::SrvGraphics};
    //   commands.Transition(Span<const ResourceTransition>(&toRead, 1));
    //
    // 장치는 텍스처 subresource(mip × slice, SubresourceRange)마다 현재 상태를 추적한다.
    // BeginFrame·BeginPass는 색 attachment를 RenderTarget, 깊이를 DepthWrite(읽기 전용이면
    // DepthRead)로 바꾸고(attachment 전이), EndFrame은 offscreen 대상을 RenderTarget 그대로 두며
    // 스왑체인 백버퍼만 Present로 돌린다. 명시 전이 없이 다른 상태의 텍스처를 읽는 호출(SetTexture
    // 등)은 장치가 필요하면 암묵 전이로 메운다. 렌더 그래프는 모든 전이를 명시한다.
    //
    // backend 낮추기:
    // - D3D12: 추적한 상태 → after의 resource barrier(subresource = mip × slice 단위). UAV → UAV는
    // UAV barrier. 버퍼는
    //   COMMON 암묵 승격·제출 끝 복귀에 맡기므로 UAV barrier 외에는 아무것도 하지 않는다(버퍼 쓰기
    //   명령이 생기는 GX4에서 다시 본다).
    // - Vulkan: pipeline barrier(image layout과 access·stage mask).
    // - OpenGL ES·D3D11: 드라이버가 암묵 전이하므로 아무것도 하지 않는다. UAV(image·storage) 쓰기
    // 뒤
    //   읽기의 glMemoryBarrier는 그런 자원이 생기는 GX2에서 넣는다.
    //
    // 실패: 기록 중이 아니면 무시한다. stale handle·after가 Unknown이거나 성립하지 않는 조합인
    // 전이는 그 전이만 무시하고 IgnoredDraws를 올린다.
    virtual void Transition(Span<const ResourceTransition> transitions) noexcept = 0;

    // 분리 전이(begin·end, RenderBase 4.4절 GX5·8절 RG2)다. BeginTransitions는 "이 호출 앞에 기록한
    // 명령의 접근이 끝나면 전이를 시작해도 된다"를, EndTransitions는 "이 호출 뒤에 기록할 명령 전에
    // 전이가 끝나 있어야 한다"를 기록한다. 그 사이의 다른 명령은 전이와 겹쳐 실행될 수 있다(UE
    // RHIBeginTransitions·RHIEndTransitions). Transition 하나는 begin과 end를 같은 지점에서 한
    // 것과 같다.
    //
    // 사용 예(생산 pass 끝에 begin, 소비 pass 앞에 end):
    //   const ResourceTransition toRead{.buffer = particles,
    //                                   .before = ResourceAccess::UavCompute,
    //                                   .after = ResourceAccess::SrvCompute};
    //   const Span<const ResourceTransition> list(&toRead, 1);
    //   SplitTransition split = commands.BeginTransitions(list);
    //   ... 다른 자원을 쓰는 명령 ...
    //   commands.EndTransitions(split, list);
    //
    // 규칙:
    // - begin과 end는 같은 기록(Begin… EndFrame) 안에서 짝을 맞춘다. end에는 begin과 같은 목록(같은
    //   순서·같은 값)을 넘긴다.
    // - begin과 end 사이에 그 subresource(mip·slice 범위가 겹치는 것, SubresourceRangesOverlap)를
    //   쓰는 명령·전이·다른 분리 전이를 기록하지 않는다(그래서
    //   before가 장치 추적 상태와 같은지는 begin과 end 어느 쪽에서 보아도 같다). 검증 장치는 begin
    //   때(Vulkan) 또는 end 때(D3D12) 대조해 ValidationErrorCount를 올린다.
    // - 장치 추적 상태는 짝이 끝나면 after다(이후 Transition의 before 대조 기준).
    // - begin이 null을 돌려주면(기록 중이 아님·빈 목록) end에 null을 넘겨도 되고, 그때 end는
    //   Transition과 같다. 모르는·이미 끝난 짝의 end도 Transition처럼 낮추고 IgnoredDraws를 올린다.
    // - EndFrame까지 끝나지 않은 짝은 계약 위반이다. 그 자원의 추적 상태는 backend마다 다를 수
    //   있다(D3D12는 before, Vulkan event 경로는 after). 검증 장치는 오류로 센다.
    //
    // backend 낮추기(DeviceFeatures::splitTransitions):
    // - Vulkan(synchronization2가 있을 때): begin은 vkCmdSetEvent2, end는 vkCmdWaitEvents2(같은
    //   dependency). event는 기록마다 두고 기록 끝에 reset하며 그 제출의 fence 뒤 다시 쓴다. render
    //   pass 안에서는 pass를 닫고 낸다. synchronization2가 없으면 end에서 한 번에 낮춘다.
    // - D3D12: native split barrier를 쓰지 않고 end에서 한 번에 낮춘다(UE도 같다,
    //   D3D12LegacyBarriers.cpp).
    // - D3D11·OpenGL ES: begin은 아무것도 하지 않고 end는 Transition과 같다.
    virtual SplitTransition
    BeginTransitions(Span<const ResourceTransition> transitions) noexcept = 0;
    virtual void EndTransitions(SplitTransition split,
                                Span<const ResourceTransition> transitions) noexcept = 0;

    // --- GPU 계측(RenderBase 13.2절, GX9) ---

    // 이 지점(앞 명령이 끝난 GPU 시각)의 timestamp를 기록하고 결과를 맞춰 볼 번호를 돌려준다. 값은
    // 이 프레임의 GPU 완료 뒤 Device::CollectTimestamps로 나온다. 기다리지 않는다.
    //
    // 사용 예:
    //   auto begin = commands.WriteTimestamp();
    //   ... 그리기 ...
    //   auto end = commands.WriteTimestamp();
    //   // 완료 뒤: CollectTimestamps에서 query == begin.Value()·end.Value()인 결과의 tick 차이
    //
    // 실패: 장치가 timestamp를 지원하지 않으면 Unsupported(DeviceInfo::timestamps), 앞
    // 제출들의 결과가 아직 회수 전이라 자리가 없으면 Busy(TimestampSubmissions개 또는
    // TimestampPoolQueries칸), 제출 하나가 MaxTimestampsPerSubmission을 넘으면 CapacityExceeded.
    virtual Result<uint64> WriteTimestamp() noexcept = 0;

    // 이름 구간을 연다(캡처 도구의 debug marker). name(UTF-8)은 호출 동안만 쓰며
    // MaxDebugMarkerNameBytes를 넘으면 글자 경계에서 자른다.
    // DeviceInfo::debugMarkers가 false면 아무것도 하지 않는다. 프레임 끝에 열린 구간은 장치가
    // 닫는다.
    virtual void PushMarker(StringView name) noexcept = 0;

    // 가장 최근 구간을 닫는다. 열린 구간이 없으면 무시하고 IgnoredDraws를 올린다.
    virtual void PopMarker() noexcept = 0;

    // --- native 접근(Docs/Design/Renderer 50.7절 UP3a1, DeviceFeatures::nativeInterop) ---

    // texture(view handle이면 그 view)의 native 객체와 이 기록 안 지금 상태다(그래프가 pass 앞에
    // 넣은 전이 뒤). 오류: 기록 중이 아니면 WrongContext, 무효·stale handle InvalidArgument,
    // nativeInterop이 없는 장치·기록 목록(병렬 기록) Unsupported.
    virtual Result<NativeTexture> GetNativeTexture(TextureHandle texture) noexcept {
        (void)texture;
        return Result<NativeTexture>::Failure(ErrorCode::Unsupported);
    }

    // 외부 기록을 연다: 쌓인 전이를 내보내고 native 명령 목록을 준다(D3D11은 지금까지의 기록을
    // 실행하고 immediate context를 준다 — SDK가 deferred context를 받지 않는다). 외부 코드는
    // EndNativeCommands 전까지 자원 상태를 기록 전 상태로 돌려놓는다. 이 사이에 다른
    // CommandContext 호출을 하지 않는다. attachment가 묶인 기록에서도 연다(렌더 그래프는 compute
    // pass를 앞 raster 기록에 이어 쓴다 — Vulkan은 열린 render pass를 닫고 다음 그리기가 다시 연다,
    // Renderer 50.7절 개정 517). 오류: 이미 열림·기록 중이 아님 WrongContext, nativeInterop이 없는
    // 장치·기록 목록 Unsupported.
    virtual Result<NativeCommands> BeginNativeCommands() noexcept {
        return Result<NativeCommands>::Failure(ErrorCode::Unsupported);
    }

    // 외부 기록을 닫는다: backend 상태 캐시(pipeline·root signature·descriptor heap)를 무효로 해
    // 다음 명령이 다시 건다(UE RHIFinishExternalComputeWork). 묶음(pipeline·텍스처·view·상수
    // 버퍼)은 backend마다 남거나 풀리므로 호출자가 다시 묶는다(그리기별 상수 값은 남는다). 열지
    // 않았으면 무시하고 Error 로그를 남긴다.
    virtual void EndNativeCommands() noexcept {
    }

protected:
    ~CommandContext() = default;
};

// 그래픽 장치 계약이다. backend 모듈의 생성 함수(CreateD3D12Device·CreateOpenGLDevice·
// CreateVulkanDevice 등)로 만든다.
//
// 사용 예:
//   auto created = graphics::CreateD3D12Device(allocator, {.enableValidation = true});
//   graphics::Device& device = *created.Value();
//   auto swapChain = device.CreateSwapChain({.surface = surface, .width = w, .height = h});
//   auto vertices = device.CreateBuffer({.size = sizeof(data)}, bytes);
//   auto pipeline = device.CreatePipeline(pipelineDesc);
//   auto frame = device.BeginFrame(swapChain.Value(), {0.1f, 0.1f, 0.1f, 1.0f});
//   if (frame) {
//       const VertexBufferBinding binding{vertices.Value(), 0};
//       frame.Value()->SetPipeline(pipeline.Value());
//       frame.Value()->SetVertexBuffers(0, Span<const VertexBufferBinding>(&binding, 1));
//       frame.Value()->Draw(3);
//       auto submitted = device.EndFrame();          // GpuFencePoint
//   }
//   device.Retire(vertices.Value());                 // 마지막 사용 fence 뒤에 해제된다
//
// 스레드 모델(RenderBase 5.4절 GX11):
// - 소유 스레드 하나가 장치를 쓴다. 처음 소유자는 장치를 만든 스레드다. 제출·present·fence
// 신호·장치
//   상태 변경(EndFrame·WaitIdle·Retire·ReclaimCompleted·스왑체인)은 소유 스레드 전용이다.
// - 기록 객체(CommandContext)는 기록하는 스레드마다 하나이며 소유 스레드가 제출한다. 지금은 소유
//   스레드의 BeginFrame·BeginPass가 돌려주는 하나뿐이다(병렬 기록은 GX4·RG3).
// - 자원·파이프라인 생성의 스레드 안전 여부는 DeviceInfo::concurrentResourceCreation이 공개한다.
//   false면 생성도 소유 스레드 전용이다.
// - "스레드 안전" 표시가 붙은 함수(Info·fence API·소유권 조회)는 어느 스레드에서나 부를 수 있다.
// - 소유권 이관(GX10): 소유 스레드가 ReleaseOwnership으로 놓고 새 스레드가 AcquireOwnership으로
//   잡는다. 그 사이와 다른 스레드에서의 소유 스레드 전용 호출은 Debug·Development 구성에서
//   WrongThread로 거부한다(반환값이 없는 호출은 무시하고 RejectedCalls를 올린다). Release 구성은
//   검사를 생략한다. 기록 객체의 그리기 호출은 검사하지 않는다(소유 스레드의 Begin만 돌려준다).
//
// 계약:
// - 프레임은 한 번에 하나만 기록한다. BeginFrame·BeginPass 뒤 EndFrame 전의 다른 Begin은
//   Busy다.
// - 제출·완료·회수(계획 11.2절, RenderBase 4.4절 GX7): EndFrame·업로드·WaitIdle의 queue 제출은
//   모두 GpuFencePoint를 남긴다. Retire는 자원과 그 descriptor(D3D12 heap 칸)·API 객체를 마지막으로
//   쓴 제출의 fence가 끝난 뒤에 해제한다. last-use는 장치 내부 집계가 정한다: 기록 중인(아직
//   제출하지 않은) 프레임이 쓸 수 있으면 그 프레임의 fence, 아니면 Retire 시점까지 제출한 마지막
//   fence다. OpenGL도 fence sync로 같은 규칙을 따른다(즉시 삭제하지 않는다). 기록 중에도 Retire할
//   수 있으며 이미 기록한 명령은 그 자원으로 실행된다(기록 중인 스왑체인을 Retire하면 그 프레임의
//   present만 생략한다). Retire한 handle은 stale이며 이후 사용은 무시하거나 StaleHandle이다.
// - 실제 해제는 소유 스레드의 EndFrame·WaitIdle·ReclaimCompleted가 한다. 렌더 lane은 fence 완료
//   통지(NotifyFence)를 받아 ReclaimCompleted를 부른다.
// - 장치 손실(D3D12 device removed, OpenGL fence 대기 실패): 장치는 손실 상태가 되고 기다리던 fence
//   대기·통지가 모두 Destroyed로 깨어난다. 이후 BeginFrame·EndFrame도 Destroyed다. 장치를 다시
//   만들어야 한다(새 deviceEpoch).
// - 기록 중에도 자원을 만들 수 있다. 초기 데이터 업로드는 아래 업로드 경로로 다음 제출 앞에서
//   실행된다(기다리지 않는다).
// - 장치 소멸 전에 WaitIdle을 기다리고 모든 자원을 해제한다(소멸자가 대신한다).
class Device {
public:
    virtual ~Device() = default;

    // 스레드 안전.
    virtual DeviceInfo Info() const noexcept = 0;

    // 장치 능력(전역 한도·기능 표시, RenderBase 4.4절 GX1)이다. 장치 생성 때 정해지고 바뀌지
    // 않으며 참조는 장치 수명 동안 유효하다. 스레드 안전.
    //
    // 사용 예:
    //   if (device.Caps().limits.colorAttachments < 8) { ... Deferred D·E를 끈다 ... }
    virtual const DeviceCaps& Caps() const noexcept = 0;

    // 장치의 native 객체다(Docs/Design/Renderer 50.7절 UP3a1). 장치 수명 동안 유효하다. 스레드
    // 안전. 오류: nativeInterop이 없는 장치(OpenGL ES·시험 장치) Unsupported.
    virtual Result<NativeDevice> GetNativeDevice() const noexcept {
        return Result<NativeDevice>::Failure(ErrorCode::Unsupported);
    }

    // 창 표면에 스왑체인을 만든다. 크기 0이나 빈 표면은 InvalidArgument, OS·API 실패는
    // DependencyFailed, 창이 desc.colorSpace를 받지 않으면 Unsupported다.
    virtual Result<SwapChainHandle> CreateSwapChain(const SwapChainDesc& desc) noexcept = 0;

    // 창 크기에 맞춰 버퍼를 다시 만든다. 0 크기는 InvalidArgument(최소화 중에는 호출하지 않는다).
    virtual Result<void> ResizeSwapChain(SwapChainHandle swapChain, uint32 width,
                                         uint32 height) noexcept = 0;

    // 스왑체인의 색 공간을 바꾼다(Renderer 51.8.16절). 버퍼를 다시 만들므로 호출 규칙은
    // ResizeSwapChain과 같고 내용은 정의되지 않는다. 그 뒤 스왑체인 패스의 색 형식은
    // SwapChainFormat(colorSpace)다. 지금과 같은 값이면 아무것도 하지 않고 성공이다.
    // 실패: 없는 값 InvalidArgument, 기록 중 Busy, stale handle StaleHandle, 창이나 화면이 받지
    // 않으면 Unsupported. 실패하면 앞 색 공간을 그대로 쓴다.
    //
    // 사용 예:
    //   if (auto display = device.QuerySwapChainDisplay(swapChain); display && display.Value().hdr)
    //   {
    //       auto changed = device.SetSwapChainColorSpace(swapChain, SwapChainColorSpace::Hdr10);
    //       ... Unsupported면 SDR로 계속 그린다 ...
    //   }
    virtual Result<void> SetSwapChainColorSpace(SwapChainHandle swapChain,
                                                SwapChainColorSpace colorSpace) noexcept = 0;

    // 스왑체인을 내보내는 방식을 바꾼다(Renderer 57.6절 — 프레임 생성). 만든 직후는 Direct다. GPU를
    // 비우고 스왑체인을 다시 만들므로 호출 규칙은 ResizeSwapChain과 같고 내용은 정의되지 않는다.
    // handle은 그대로다. 지금과 같은 값이면 아무것도 하지 않고 성공이다.
    //
    // Paced에서는 BeginFrame이 InvalidArgument다. 대신 프레임마다 쌍을 빌려 두 장을 그린다.
    // 실패: 없는 값 InvalidArgument, 기록 중이거나 쌍을 빌린 채면 Busy, stale handle StaleHandle,
    // DeviceFeatures::pacedPresent가 거짓이면 Unsupported. 실패하면 앞 방식을 그대로 쓴다.
    //
    // 사용 예:
    //   device.SetSwapChainPresentMode(swapChain, SwapChainPresentMode::Paced);
    //   // 프레임마다:
    //   auto pair = device.AcquirePacedFrame(swapChain);   // 표시가 밀렸으면 기다린다
    //   ... pair.Value().generated와 rendered에 합성을 기록한다(BeginPass) ...
    //   auto fence = device.EndFrame();
    //   device.PresentPaced(swapChain, {.ready = fence.Value(), .hasGenerated = true});
    virtual Result<void> SetSwapChainPresentMode(SwapChainHandle swapChain,
                                                 SwapChainPresentMode mode) noexcept {
        (void)swapChain;
        (void)mode;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 표시 텍스처 한 쌍을 빌린다. 쌍은 둘이며, 둘 다 표시를 기다리는 중이면 하나가 돌아올 때까지
    // 기다린다. 소유 스레드에서 기록 밖에 부른다. 크기·색 공간·방식을 바꾸면 앞의 handle은 쓸 수
    // 없다.
    // 실패: Direct인 스왑체인 InvalidArgument, 이미 빌렸거나 기록 중이면 Busy, stale handle
    // StaleHandle. 앞 프레임의 표시가 실패했으면 그 오류(한 번 돌려주고 지운다 — 다시 부르면
    // 이어진다), 장치 손실 Destroyed.
    virtual Result<PacedFrame> AcquirePacedFrame(SwapChainHandle swapChain) noexcept {
        (void)swapChain;
        return Result<PacedFrame>::Failure(ErrorCode::Unsupported);
    }

    // 빌린 쌍을 표시 스레드에 넘기고 바로 돌아온다. 생성 프레임, 그린 프레임 차례로 나간다. 표시
    // 스레드가 두 텍스처의 상태를 스스로 바꾸고 되돌리므로 어느 상태로 끝내도 된다.
    // 실패: 빌린 쌍이 없거나 ready가 null·다른 queue의 지점 InvalidArgument, 다른 장치의 지점
    // WrongContext, 갈무리 텍스처의 크기·형식·용도가 다르면 InvalidArgument, 기록 중 Busy, stale
    // handle StaleHandle, 장치 손실 Destroyed. 실패하면 쌍은 빌린 채다.
    virtual Result<void> PresentPaced(SwapChainHandle swapChain,
                                      const PacedPresentDesc& desc) noexcept {
        (void)swapChain;
        (void)desc;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 빌린 쌍을 내보내지 않고 돌려준다(그래프가 실패한 프레임). 실패: 빌린 쌍이 없으면
    // InvalidArgument, stale handle StaleHandle.
    virtual Result<void> ReleasePacedFrame(SwapChainHandle swapChain) noexcept {
        (void)swapChain;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 스왑체인의 표시 기록이다. 소유 스레드에서 부른다. 두 표시 방식이 같은 자로 재므로 프레임
    // 생성의 켬·끔을 비교할 수 있다. 실패: stale handle StaleHandle, 기록하지 않는 backend
    // Unsupported.
    virtual Result<PresentStatistics> GetPresentStatistics(SwapChainHandle swapChain) noexcept {
        (void)swapChain;
        return Result<PresentStatistics>::Failure(ErrorCode::Unsupported);
    }

    // Direct 스왑체인의 다음 present가 담은 입력을 읽은 시각(ns, platform::MonotonicNanoseconds)을
    // 알린다. present 하나에만 쓰고 지운다. Paced는 PacedPresentDesc::inputTime으로 알린다. 소유
    // 스레드에서 부른다. 실패: Paced인 스왑체인 InvalidArgument, stale handle StaleHandle, 기록하지
    // 않는 backend Unsupported.
    virtual Result<void> SetPresentInputTime(SwapChainHandle swapChain, uint64 inputTime) noexcept {
        (void)swapChain;
        (void)inputTime;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 창이 가장 많이 걸친 화면이다. 창을 옮기거나 OS 설정에서 HDR을 켜고 끄면 값이 바뀌므로
    // 다시 묻는다. 소유 스레드에서 부르고 기록 중에도 된다. 화면의 휘도와 원색은 D3D만 안다.
    // Vulkan은 표면이 HDR10을 받는지만 알리고 나머지는 기본값이다.
    // 실패: stale handle StaleHandle, 창이 어느 화면에도 없으면(최소화) NotFound, OS 질의 실패
    // DependencyFailed.
    virtual Result<SwapChainDisplay> QuerySwapChainDisplay(SwapChainHandle swapChain) noexcept = 0;

    // 버퍼를 만들고 initial을 복사한다(BufferDesc·BufferUsage). 가속 구조 저장소만 initial이 비어
    // 있다. 실패: 설정 규칙 위반(ValidateBufferDesc)·initial 크기가 desc.size와 다름
    // InvalidArgument, 크기가 DeviceLimits::bufferBytes를 넘거나 rayQuery 없는 장치의 가속 구조
    // 저장소면 Unsupported, API 실패 DependencyFailed.
    virtual Result<BufferHandle> CreateBuffer(const BufferDesc& desc,
                                              Span<const uint8> initial) noexcept = 0;

    // 내용이 모두 0인 버퍼를 만든다. 크기만큼의 0을 CPU에서 만들어 올리지 않으므로 큰 버퍼는
    // 이것으로 만든다. D3D12는 만든 자원이 이미 0이고, Vulkan과 Metal은 GPU가 채운다. D3D11과 GL
    // ES는 그런 명령이 없어 CPU의 0을 넘긴다. 첫 내용은 CreateBuffer의 initial과 같은 때에
    // 들어간다. 실패: CreateBuffer와 같다. 가속 구조 저장소는 빌드가 채우므로 InvalidArgument다.
    // 사용 예(큰 표를 늘린다 — 옛 내용은 GPU가 옮긴다):
    //   auto grown = device.CreateZeroedBuffer(biggerDesc);
    //   device.UploadBufferFromBuffer(grown.Value(), 0, current, 0, currentBytes);
    //   device.Retire(current);
    virtual Result<BufferHandle> CreateZeroedBuffer(const BufferDesc& desc) noexcept = 0;

    // buffer의 범위를 셰이더가 읽거나(Read, SRV) 쓰는(ReadWrite, UAV) view를 만든다(GX2). view는
    // 버퍼 자원을 붙들므로 버퍼를 먼저 Retire해도 view가 산다. Read view는
    // CommandContext::SetBufferView로 묶고, ReadWrite view는 compute 단계(GX3·GX4)에서 묶는다.
    // Retire로 놓는다. 다른 스레드 생성 규칙은 DeviceInfo::concurrentResourceCreation이다.
    //
    // 사용 예:
    //   BufferViewDesc desc{.kind = BufferViewKind::Structured};
    //   auto view = device.CreateBufferView(particles, desc);
    //
    // 실패: stale handle StaleHandle, 규칙 위반(ResolveBufferView)·장치 정렬 위반 InvalidArgument,
    // 형식 능력·범위 한도 밖(CheckBufferViewLimits) Unsupported. 다른 형식·종류로 대체하지 않는다.
    //
    // Vulkan은 typed view 형식이 view 접근만이 아니라 버퍼의 모든 texel 용도를 받아야 한다
    // (VUID-VkBufferViewCreateInfo-format-08778): ShaderRead | ShaderWrite 버퍼의 Read view도
    // 형식에 TexelBufferWrite가 있어야 하고 없으면 Unsupported다. 읽기만 하는 형식은 ShaderRead만
    // 준 버퍼에 만든다(VK_KHR_maintenance5의 view별 usage로 풀 수 있으나 기준 1.1에는 없어 쓰지
    // 않는다).
    virtual Result<BufferViewHandle> CreateBufferView(BufferHandle buffer,
                                                      const BufferViewDesc& desc) noexcept = 0;

    // --- 광선 추적 가속 구조(DeviceFeatures::rayQuery — Graphics/AccelerationStructure.h) ---

    // 빌드가 쓸 저장소와 scratch의 크기다. 버퍼 내용은 읽지 않고 구획의 수와 형식만 본다. 스레드
    // 안전. 실패: 규칙 위반 InvalidArgument, 기능 없음 Unsupported.
    virtual Result<AccelerationStructureSizes>
    QueryBottomLevelSizes(Span<const RayTriangleGeometry> geometry,
                          AccelerationStructureBuildFlags flags) noexcept {
        (void)geometry;
        (void)flags;
        return Result<AccelerationStructureSizes>::Failure(ErrorCode::Unsupported);
    }

    virtual Result<AccelerationStructureSizes>
    QueryTopLevelSizes(uint32 instanceCount, AccelerationStructureBuildFlags flags) noexcept {
        (void)instanceCount;
        (void)flags;
        return Result<AccelerationStructureSizes>::Failure(ErrorCode::Unsupported);
    }

    // RayInstance::blasAddress에 적을 BLAS 주소다(0이 아니다). view가 사는 동안 바뀌지 않는다.
    // 스레드 안전. 실패: stale StaleHandle, 가속 구조 view가 아니거나 Top InvalidArgument, 기능
    // 없음 Unsupported.
    virtual Result<uint64> GetAccelerationStructureAddress(BufferViewHandle view) noexcept {
        (void)view;
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    // 상수 버퍼를 만들고 contents를 복사한다(RenderBase 9.11절 1항, UE RHICreateUniformBuffer).
    // contents는 셰이더 cbuffer와 같은 배치(ShaderSystem 7.2절 5항)이고 크기는
    // IsValidConstantBufferBytes 안이다. 묶을 때 셰이더 선언 크기 이상이어야 그린다. SingleFrame은
    // 내용을 바꿀 수 없고 쓰는 쪽이 프레임 끝에 Retire한다. MultiFrame은 UpdateConstantBuffer로
    // 바꾼다. 다른 스레드 생성 규칙은 DeviceInfo::concurrentResourceCreation이다.
    //
    // 실패: 모르는 lifetime·크기 규칙 위반 InvalidArgument, 메모리·API 실패는 그 오류다.
    virtual Result<ConstantBufferHandle>
    CreateConstantBuffer(ConstantBufferLifetime lifetime, Span<const uint8> contents) noexcept = 0;

    // MultiFrame 상수 버퍼의 내용을 바꾼다(UE RHIUpdateUniformBuffer). 기록 중이면 그 뒤에 기록하는
    // 그리기부터 새 내용을 읽는다(앞 그리기는 옛 내용 — backend는 새 자리를 받아 옮기고 옛 자리는
    // 마지막 사용 fence 뒤 돌려준다). 스레드 규칙은 생성과 같다.
    //
    // 실패: stale StaleHandle, SingleFrame·크기가 만들 때와 다름 InvalidArgument, 메모리 실패는 그
    // 오류다.
    virtual Result<void> UpdateConstantBuffer(ConstantBufferHandle buffer,
                                              Span<const uint8> contents) noexcept = 0;

    // 버퍼 [offset, offset + out.Size())를 out으로 읽는다. 앞서 쌓인 업로드 뒤에 복사하고 GPU
    // 완료를 기다린다(시험·캡처용, 프레임 경로에서 쓰지 않는다). 실패: stale StaleHandle, 기록 중
    // Busy, 빈 out·범위 밖 InvalidArgument.
    virtual Result<void> ReadBuffer(BufferHandle buffer, uint64 offset,
                                    Span<uint8> out) noexcept = 0;

    // 텍스처를 만든다. Sampled는 pixels(TextureDesc 주석의 배치: mip 0부터, mip 안은 slice·깊이 면
    // 순서, 이미지 안은 plane 순서, 행 위→아래 빈틈 없는 행 — TextureDataBytes 크기)가 필요하고,
    // RenderTarget·DepthStencil은 pixels가 비어 있어야 한다. 실패: 규칙 위반(ValidateTextureDesc)·
    // 크기 불일치 InvalidArgument, 이 장치가 형식·용도·차원을 지원하지 않거나(GetPixelFormatCaps,
    // RequiredPixelFormatCaps) 장치 한도를 넘거나(CheckTextureLimits) swizzle·샘플러를 낮출 수
    // 없으면(D3D11 view swizzle 등 backend 지원 표 — RenderBase GX2)
    // Unsupported다. 다른 값으로 바꿔 만들지 않는다(예외: 하드웨어 대응이 없는 AnisotropicPoint는
    // UE처럼 AnisotropicLinear로 만든다, DeviceFeatures::anisotropicPointFilter).
    virtual Result<TextureHandle> CreateTexture(const TextureDesc& desc,
                                                Span<const uint8> pixels) noexcept = 0;

    // --- 장치 메모리(RenderBase 4.4절 GX14, TextureStreaming 5.10.1절) ---
    //
    // 사용 예(만들기 전에 자리가 있는지 본다):
    //   auto bytes = device.TextureAllocationBytes(desc);
    //   const uint64 needed = bytes ? bytes.Value() : TextureDataBytes(desc);
    //   const DeviceMemoryUsage usage = device.QueryMemoryUsage();
    //   const uint64 budget = device.QueryMemoryBudget();
    //   const bool fits = budget == 0 ||
    //                     usage.streamedTextureBytes + usage.otherBytes + needed <= budget;

    // desc로 텍스처를 만들면 차지할 바이트다. 만들지 않고 묻기만 한다. 장치가 할당 단위(보통
    // 64 KiB)로 올린 값이라 mip 데이터의 합보다 크다. 실패: desc가 규칙에 어긋나면
    // InvalidArgument, 장치가 답할 수 없으면(D3D11, OpenGL ES) Unsupported이고 이때는
    // TextureDataBytes를 쓴다. 스레드 안전.
    virtual Result<uint64> TextureAllocationBytes(const TextureDesc& desc) const noexcept {
        (void)desc;
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    // 이 장치가 쓰고 있는 장치 메모리다. 원자 변수를 읽을 뿐이라 프레임마다 불러도 된다. 텍스처를
    // 만든 스레드가 그것을 알린 뒤에 부르면 그 텍스처가 들어 있다. 세지 않는 backend는 모두 0이다.
    // 스레드 안전.
    virtual DeviceMemoryUsage QueryMemoryUsage() const noexcept {
        return {};
    }

    // 운영체제가 지금 이 프로세스에 허락한 장치 메모리다(byte). 다른 프로그램이 장치 메모리를 쓰면
    // 줄어든다. 알 수 없으면 0이다(OpenGL ES). 드라이버에 묻는 호출이라 프레임마다 부르지 않는다.
    // 스레드 안전.
    virtual uint64 QueryMemoryBudget() const noexcept {
        return 0;
    }

    // 이 장치에서 format이 가진 능력이다(Docs/Design/PixelFormat 7·8절, 장치 생성 때 정해지고
    // 바뀌지 않는다). backend가 대응하지 않는 형식은 None이다. 스레드 안전.
    //
    // 사용 예:
    //   if (HasPixelFormatCaps(device.GetPixelFormatCaps(PixelFormat::BC7Unorm),
    //                          PixelFormatCaps::Sampled)) { ... }
    virtual PixelFormatCaps GetPixelFormatCaps(PixelFormat format) const noexcept {
        (void)format;
        return PixelFormatCaps::None;
    }

    // format으로 만들 수 있는 MSAA 표본 수 집합이다(비트 n = 2^n 표본, SampleCountBit). 렌더
    // 타깃·깊이 형식이면 1표본(비트 0)을 늘 포함하고, 2표본 이상이 하나라도 있으면 그 형식의
    // GetPixelFormatCaps에 Multisample이 있다. 렌더 타깃·깊이로 만들 수 없는 형식은 0이다. 장치
    // 생성 때 정해진다(D3D12·D3D11 CheckMultisampleQualityLevels, Vulkan
    // vkGetPhysicalDeviceImageFormatProperties sampleCounts, OpenGL ES glGetInternalformativ
    // GL_SAMPLES). MSAA 텍스처 생성은 GX2 텍스처 단계다. 스레드 안전.
    //
    // 사용 예:
    //   if ((device.GetPixelFormatSampleCounts(PixelFormat::RGBA16Float) & SampleCountBit(4)) != 0)
    virtual uint32 GetPixelFormatSampleCounts(PixelFormat format) const noexcept = 0;

    // texture의 자원을 공유하고 형식·plane·swizzle만 다르게 읽는 view를 만든다(TextureViewDesc).
    // 돌려준 handle은 SetTexture로 묶고 Retire로 놓는다. 원 텍스처를 먼저 Retire해도 view가 자원을
    // 붙든다. view에는 업로드·readback·그리기 대상 지정을 할 수 없다(InvalidArgument). 형식·plane
    // 조합이 틀리면 InvalidArgument, 형식이 Sampled가 아니거나 backend가 view를 지원하지 않으면
    // Unsupported다.
    // --- transient heap·placed 자원(RenderBase 8절 GX12, DeviceFeatures::transientHeaps) ---
    //
    // 렌더 그래프가 수명이 겹치지 않는 자원끼리 메모리를 나누려고 쓴다. heap 하나에 placed 자원
    // 여럿을 offset으로 둔다. 같은 구간을 쓰는 자원은 처음 쓰기 전에 획득 전이
    // (ResourceTransition::acquire, attachment acquire)를 낸다. 앞 자원의 접근과 겹치지 않게 하는
    // 것(같은 queue 순서, queue 사이는 QueueWait)은 호출자 몫이다.
    //
    // 사용 예:
    //   auto placement = device.GetTexturePlacement(desc);
    //   auto heap = device.CreateTransientHeap({.bytes = 128ull << 20,
    //                                           .kind = placement.Value().kind});
    //   auto texture = device.CreatePlacedTexture(heap.Value(), 0, desc);
    //   ... 첫 사용: ResourceTransition{.texture = texture, .before = Discard, .after = …,
    //                                   .acquire = true}
    //   device.Retire(texture.Value());          // 자원 객체만, 메모리는 heap 소유
    //   device.RetireTransientHeap(heap.Value()); // placed 자원과 heap의 마지막 사용 뒤 해제
    //
    // 실패: 지원하지 않는 장치 Unsupported(기본 구현), 크기 0·종류 불일치·정렬·범위 밖
    // InvalidArgument, 장치 메모리 부족 OutOfMemory·DependencyFailed.
    virtual Result<TransientHeapHandle>
    CreateTransientHeap(const TransientHeapDesc& desc) noexcept {
        (void)desc;
        return Result<TransientHeapHandle>::Failure(ErrorCode::Unsupported);
    }

    // heap을 회수 대기로 넘긴다. 그 heap의 placed 자원이 모두 회수되고 heap의 마지막 사용(두
    // queue)이 끝난 뒤 해제한다. 모르는 handle은 무시한다.
    virtual void RetireTransientHeap(TransientHeapHandle heap) noexcept {
        (void)heap;
    }

    // desc 텍스처·버퍼를 heap에 둘 때의 크기·정렬·heap 종류다. 실패: desc 규칙 위반
    // InvalidArgument, 지원하지 않으면 Unsupported. 스레드 안전.
    virtual Result<TransientPlacement> GetTexturePlacement(const TextureDesc& desc) const noexcept {
        (void)desc;
        return Result<TransientPlacement>::Failure(ErrorCode::Unsupported);
    }

    virtual Result<TransientPlacement> GetBufferPlacement(const BufferDesc& desc) const noexcept {
        (void)desc;
        return Result<TransientPlacement>::Failure(ErrorCode::Unsupported);
    }

    // heap의 offset에 placed 텍스처·버퍼를 만든다(초기 데이터 없음, Sampled 텍스처는 받지 않는다).
    // 돌려준 handle은 보통 자원과 같다. 처음 쓰기 전에 획득 전이가 필요하다.
    virtual Result<TextureHandle> CreatePlacedTexture(TransientHeapHandle heap, uint64 offset,
                                                      const TextureDesc& desc) noexcept {
        (void)heap;
        (void)offset;
        (void)desc;
        return Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    virtual Result<BufferHandle> CreatePlacedBuffer(TransientHeapHandle heap, uint64 offset,
                                                    const BufferDesc& desc) noexcept {
        (void)heap;
        (void)offset;
        (void)desc;
        return Result<BufferHandle>::Failure(ErrorCode::Unsupported);
    }

    virtual Result<TextureHandle> CreateTextureView(TextureHandle texture,
                                                    const TextureViewDesc& desc) noexcept {
        (void)texture;
        (void)desc;
        return Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    // 텍스처의 mip 수와 slice 수(subresource 구성, 상태 추적 단위), mip 0의 폭과 높이다. view면 원
    // 텍스처의 값이다(형식이 다른 평면 view의 크기는 그 평면의 크기다).
    // 렌더 그래프 import가 선언한 구성(GraphImportOptions)과 대조한다. 실패: 모르는 handle
    // StaleHandle, 지원하지 않는 장치 Unsupported. 소유 스레드가 부른다(장치 잠금 안에서 기록을
    // 읽는다).
    //
    // 사용 예:
    //   auto shape = device.GetTextureSubresources(texture);
    //   if (shape && shape.Value().slices != declared) { ... }
    virtual Result<TextureSubresources>
    GetTextureSubresources(TextureHandle texture) const noexcept {
        (void)texture;
        return Result<TextureSubresources>::Failure(ErrorCode::Unsupported);
    }

    // 묶을 텍스처·view의 차원·형식·표본 수·접근·SRV 유무·기본 샘플러 비교 여부다(RenderBase 9.13절
    // 6항 자원 묶음 검증). 실패: 모르는 handle StaleHandle. 소유 스레드가 부른다.
    virtual Result<TextureViewInfo> GetTextureViewInfo(TextureHandle texture) noexcept = 0;

    // 묶을 버퍼 view의 종류·접근·typed 값 계열·구조화 원소 byte다. 실패: 모르는 handle
    // StaleHandle. 소유 스레드가 부른다.
    virtual Result<BufferViewInfo> GetBufferViewInfo(BufferViewHandle view) noexcept = 0;

    // 텍스처 mip 하나의 plane 하나를 out(TextureMipPlaneBytes 크기: 그 mip의 모든 slice·깊이 면을
    // 초기 픽셀과 같은 순서로, 행 위→아래, 블록 형식은 블록 행)으로 읽는다. swizzle은 적용하지
    // 않는다(저장된 값 그대로). 렌더 타깃이 아닌 텍스처·블록 압축·깊이·비디오 plane도 읽는다. GPU
    // 완료를 기다린다(시험·캡처용, 프레임 경로에서 쓰지 않는다). 크기·mip·plane이 틀리면
    // InvalidArgument, backend가 지원하지 않으면 Unsupported다.
    virtual Result<void> ReadTexture(TextureHandle texture, uint32 mipLevel, uint32 plane,
                                     Span<uint8> out) noexcept {
        (void)texture;
        (void)mipLevel;
        (void)plane;
        (void)out;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 쿠킹된 셰이더 코드로 장치 셰이더를 만든다(ShaderSystem 16.1절 SSD18). 장치는 자기 backend의
    // 코드 종류(ShaderCodeKindOf(Info().backend))만 받는다. 코드와 layout은 호출 안에서 복사한다.
    // 돌려준 handle은 PipelineDesc·ComputePipelineDesc가 받고 Retire로 놓는다(파이프라인은 만든 뒤
    // 셰이더를 붙잡지 않는다 — 셰이더를 Retire해도 이미 만든 파이프라인은 그대로다).
    // 실패: 다른 backend 코드 종류·빈 코드·layout 단계 불일치·GLES 머리 유무 위반 InvalidArgument,
    // layout·머리 byte 손상 InvalidArgument(LastError에 이유), 장치가 코드를 거부하면
    // DependencyFailed(LastError), 할당 실패 OutOfMemory. 생성의 스레드 규칙은 파이프라인 생성과
    // 같다(DeviceInfo::concurrentResourceCreation).
    virtual Result<ShaderHandle> CreateShader(const ShaderCodeDesc& desc) noexcept = 0;

    // 장치 셰이더로 파이프라인을 만든다(PipelineDesc). 셰이더 handle·단계·연결·이름 표·정점 배치
    // 위반(ValidateVertexLayout)과 셰이더 입력 대조 실패는 InvalidArgument(LastError), 장치가
    // 코드를 거부하면 DependencyFailed(OpenGL ES 컴파일·링크 로그는 LastError), backend가 지원하지
    // 않는 정점 형식(OpenGL의 Bgra8Unorm)은 Unsupported다.
    virtual Result<PipelineHandle> CreatePipeline(const PipelineDesc& desc) noexcept = 0;

    // compute 파이프라인을 만든다(ComputePipelineDesc, GX3). 돌려준 handle은 SetPipeline으로 묶고
    // Dispatch로 실행하며 Retire로 놓는다. 실패: 셰이더 handle·단계·이름 표 위반 InvalidArgument,
    // 장치가 코드를 거부하면 DependencyFailed(LastError), compute가 없는 장치 Unsupported.
    virtual Result<PipelineHandle>
    CreateComputePipeline(const ComputePipelineDesc& desc) noexcept = 0;

    // 스왑체인 백버퍼에 기록을 시작한다(SwapChainPassDesc). 시작 때 백버퍼를 RenderTarget으로
    // 전이하고 load 동작을 한다. desc.present가 거짓이면 EndFrame이 present하지 않고 백버퍼를
    // 그대로 두어 다음 BeginFrame이 이어 그린다(RenderBase 8절 "스왑체인 공유 설계").
    //
    // 실패: stale handle StaleHandle, load Load인데 그 스왑체인에 그리는 중인 프레임이
    // 없으면(present 뒤·처음·크기 변경 뒤) InvalidArgument, 크기 변경 실패로 버퍼가 없으면
    // DependencyFailed, 기록 중 Busy, 장치 손실 Destroyed. Paced인
    // 스왑체인(SetSwapChainPresentMode)은 InvalidArgument다.
    virtual Result<CommandContext*> BeginFrame(const SwapChainPassDesc& desc) noexcept = 0;

    // 스왑체인의 다음 백버퍼에 clear로 그리기를 시작하고 EndFrame에서 present한다(BeginFrame의
    // 간단한 형태).
    Result<CommandContext*> BeginFrame(SwapChainHandle swapChain,
                                       const ClearColor& clear) noexcept {
        SwapChainPassDesc desc;
        desc.swapChain = swapChain;
        desc.clear = clear;
        return BeginFrame(desc);
    }

    // attachment들(PassDesc)에 기록을 시작한다(GX4). 색 attachment는 RenderTarget, 깊이는
    // DepthStencil 텍스처이고 크기가 모두 같아야 한다. 시작 때 attachment를 RenderTarget·DepthWrite
    // (readOnly면 DepthRead)로 전이하고 load 동작을 한다. viewport·scissor는 대상 전체, 스텐실
    // 기준은 0이다. 실패: stale handle StaleHandle, 용도·크기 불일치·colorCount >
    // MaxColorTargets·같은 텍스처 중복 InvalidArgument, colorCount > DeviceLimits::colorAttachments
    // Unsupported, 렌더 타깃 없는 패스의 규칙 위반은 CheckEmptyPass(EmptyPass.h)의 오류, 기록 중
    // Busy, 장치 손실 Destroyed.
    virtual Result<CommandContext*> BeginPass(const PassDesc& pass) noexcept = 0;

    // RenderTarget 텍스처 하나에 clear로 기록을 시작한다(BeginPass의 간단한 형태).
    Result<CommandContext*> BeginOffscreen(TextureHandle target, const ClearColor& clear) noexcept {
        PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = target;
        pass.colors[0].clear = clear;
        return BeginPass(pass);
    }

    // 기록을 그 기록의 queue(PassDesc::queue)에 제출하고 그 완료 지점을 돌려준다.
    // present를 요청한 BeginFrame(SwapChainPassDesc::present)이었으면 present한다. compute queue
    // 기록이면 쌓인 업로드를 먼저 graphics queue에 제출하고 compute 제출이 그것을 기다린다(업로드는
    // 다음 제출 전에 실행된다). 진행 중인 프레임이 없으면 InvalidArgument다. 제출은 했지만
    // present가 실패하면 실패를 돌려주며 제출의 완료 지점은 LastSubmittedFence로 읽는다. 장치
    // 손실이 드러나면 Destroyed다.
    virtual Result<GpuFencePoint> EndFrame() noexcept = 0;

    // 이 호출 뒤 queue에 내는 모든 제출이 point(다른 queue에 제출한 지점)가 끝난 뒤에 실행되게
    // 한다(GPU 쪽 대기, CPU는 기다리지 않는다. RenderBase 8절 RG4의 fork·join). 같은 queue의 지점은
    // 제출 순서로 이미 지켜지므로 할 일이 없다. 두 queue가 같은 자원을 겹쳐 쓰지 않게 하는 것은
    // 호출자의 몫이다(장치는 경쟁을 찾지 않는다).
    //
    // 사용 예(graphics 생산 → async compute 소비 → graphics 소비):
    //   auto produced = device.EndFrame();                         // graphics 기록
    //   device.QueueWait(QueueKind::AsyncCompute, produced.Value());
    //   PassDesc compute; compute.queue = QueueKind::AsyncCompute;
    //   auto commands = device.BeginPass(compute);  ... Dispatch ...
    //   auto computed = device.EndFrame();
    //   device.QueueWait(QueueKind::Graphics, computed.Value());   // 다음 graphics 제출부터
    //
    // backend: D3D12는 ID3D12CommandQueue::Wait, Vulkan은 그 queue의 이후 제출마다 상대 queue
    // timeline semaphore 대기를 붙인다. compute queue가 없는 장치(D3D11·OpenGL ES)는 graphics
    // 지점끼리만 받는다.
    //
    // 실패: 다른 장치(epoch)의 지점 WrongContext, 제출하지 않은 값 InvalidArgument, compute queue가
    // 없는 장치에서 AsyncCompute 쪽(queue 또는 point) Unsupported, 장치 손실 Destroyed. null 지점은
    // 할 일이 없다.
    virtual Result<void> QueueWait(QueueKind queue, GpuFencePoint point) noexcept = 0;

    // RenderTarget 텍스처를 out(width*height*4바이트, 행 위→아래)으로 읽는다. GPU 완료를 기다린다
    // (시험·캡처용, 프레임 경로에서 쓰지 않는다). 크기가 다르면 InvalidArgument다.
    virtual Result<void> ReadPixels(TextureHandle target, Span<uint8> out) noexcept = 0;

    // 자원을 회수 대기로 넘긴다(위 "제출·완료·회수"). 모르는·이미 회수한 handle은 무시한다.
    virtual void Retire(BufferHandle buffer) noexcept = 0;
    virtual void Retire(BufferViewHandle view) noexcept = 0;
    virtual void Retire(ConstantBufferHandle buffer) noexcept = 0;
    virtual void Retire(TextureHandle texture) noexcept = 0;
    virtual void Retire(PipelineHandle pipeline) noexcept = 0;
    virtual void Retire(ShaderHandle shader) noexcept = 0;
    virtual void Retire(SwapChainHandle swapChain) noexcept = 0;

    // fence가 끝난 회수 대기 자원을 해제하고 끝난 제출의 기록 저장소를 재사용 목록에 돌린다.
    // 기다리지 않는다.
    virtual void ReclaimCompleted() noexcept = 0;

    // 제출한 모든 GPU 작업이 끝날 때까지 기다리고 지연 해제를 처리한다. 기록 중이면 아직 제출하지
    // 않은 그 프레임은 기다리지 않으며 그 프레임이 쓸 수 있는 자원도 해제하지 않는다. 장치 손실이면
    // Destroyed다.
    virtual Result<void> WaitIdle() noexcept = 0;

    // --- 업로드·readback(GX8, RenderBase 4.4절) ---
    //
    // 업로드는 "map 쓰기 → 복사"다: 데이터를 CPU 가시 메모리(업로드 ring 또는 staging)에 쓰고 GPU
    // 복사를 업로드 기록에 쌓는다. 쌓인 기록은 소유 스레드의 다음
    // 제출(EndFrame·WaitIdle·SubmitUploads· ReadPixels·RequestReadback)이 그 제출보다 먼저
    // 실행한다. 그래서 갱신 뒤에 기록한 그리기는 새 내용을 본다(기록 중에 갱신하면 그 프레임 전체가
    // 새 내용을 본다). 생성의 초기 데이터도 같은 경로다. ring 구간·staging은 그것을 읽은 제출의
    // fence가 끝난 뒤에만 다시 쓴다. 생성·갱신·staging 업로드의 스레드 규칙은
    // DeviceInfo::concurrentResourceCreation을 따른다.
    //
    // 사용 예(렌더 lane의 갱신 작업):
    //   device.UpdateTexture(texture, 0, pixels);     // 다음 EndFrame 전에 복사된다
    //   auto staging = device.AcquireStaging(mipBytes);   // 스트리밍: IO가 staging에 바로 읽는다
    //   ... staging.Value().data에 읽기 ...
    //   device.UploadTextureFromStaging(texture, mip, staging.Value().handle, 0);
    //   device.ReleaseStaging(staging.Value().handle);   // 업로드 fence 뒤 재사용된다

    // 버퍼 [offset, offset + data.Size()) 내용을 바꾼다. 실패: 모르는 handle StaleHandle, 빈
    // data·범위 밖 InvalidArgument, ring·staging을 잡지 못하면 그 오류다.
    virtual Result<void> UpdateBuffer(BufferHandle buffer, uint64 offset,
                                      Span<const uint8> data) noexcept = 0;

    // 텍스처 mip 하나를 바꾼다(모든 slice·깊이 면, pixels는 TextureMipBytes 크기의 초기 픽셀과 같은
    // 배치). RenderTarget 텍스처도 받는다. 실패: 모르는 handle StaleHandle, view·깊이 타깃·MSAA·
    // placed 텍스처, mip 범위 밖·크기 불일치 InvalidArgument.
    virtual Result<void> UpdateTexture(TextureHandle texture, uint32 mipLevel,
                                       Span<const uint8> pixels) noexcept = 0;

    // 텍스처 mip 하나의 이미지 한 장(region.layer — 배열의 층, cube의 면, 3D의 깊이 면)에서
    // 사각형만 바꾼다(RenderBase 6.2절 개정 85 — UE RHIUpdateTexture2D, 지형 편집 붓과
    // RenderTargetTexture 5.3절). pixels는 사각형 왼쪽 위 블록 행부터 sourceRowPitch byte 간격의
    // 블록 행이다(호출 뒤 버려도 된다 — 장치가 업로드 공간으로 복사한다). RenderTarget 텍스처도
    // 받는다. 실행 순서는 UpdateTexture와 같다. 실패: 모르는 handle StaleHandle, view·깊이
    // 타깃·placed 텍스처이거나 CheckTextureRegion 규칙 위반 InvalidArgument, ring·staging을 잡지
    // 못하면 그 오류다. 사용 예:
    //   device.UpdateTextureRegion(heightmap, 0, TextureRegion2D{16, 8, 32, 32}, 32 * 4, pixels);
    //   // 배열의 층 2:
    //   device.UpdateTextureRegion(layers, 0, TextureRegion2D{0, 0, 8, 8, 2}, 8 * 4, pixels);
    virtual Result<void> UpdateTextureRegion(TextureHandle texture, uint32 mipLevel,
                                             const TextureRegion2D& region, uint64 sourceRowPitch,
                                             Span<const uint8> pixels) noexcept = 0;

    // 텍스처 mip 구간을 다른 텍스처로 복사한다(GPU 복사, 모든 slice·깊이 면 — TextureStreaming
    // 5.6절, UE CopySharedMips). 상주 mip 수를 바꾼 새 텍스처에 옛 텍스처의 공유 mip을 옮길 때
    // 쓴다. 프레임 기록이 아니라 업로드 기록에 쌓이므로 프레임 밖에서 부르고, 실행 순서는
    // UploadTextureFromStaging과 같다: 앞서 부른 업로드 뒤, 다음 제출 앞이다. 부른 뒤 source를 바로
    // Retire해도 된다(복사가 끝날 때까지 장치가 붙든다).
    // 실패: 모르는 handle StaleHandle, view·같은 텍스처·CheckTextureMipCopy 규칙 위반
    // InvalidArgument.
    // 사용 예(256×256 9-mip을 512×512 10-mip으로 올림 — 옛 mip 0–8이 새 mip 1–9다):
    //   device.CopyTextureMips(grown, 1, current, 0, 9);
    virtual Result<void> CopyTextureMips(TextureHandle destination, uint32 destinationMip,
                                         TextureHandle source, uint32 sourceMip,
                                         uint32 mipCount) noexcept = 0;

    // 버퍼 구간을 다른 버퍼로 복사한다(GPU 복사). 큰 버퍼로 바꾸며 옛 내용을 옮길 때 쓴다. 프레임
    // 기록이 아니라 업로드 기록에 쌓이고, 실행 순서는 UpdateBuffer와 같다: 앞서 부른 업로드 뒤,
    // 뒤에 부른 업로드와 다음 제출 앞이다. 그래서 복사한 뒤 UpdateBuffer로 올린 값이 남는다. 부른
    // 뒤 source를 바로 Retire해도 된다(복사가 끝날 때까지 장치가 붙든다). 프레임 안에서 순서대로
    // 복사하려면 CommandContext::CopyBuffer를 쓴다. 실패: 모르는 handle StaleHandle, 같은
    // 버퍼이거나 CheckBufferCopy 규칙 위반 InvalidArgument.
    virtual Result<void> UploadBufferFromBuffer(BufferHandle destination, uint64 destinationOffset,
                                                BufferHandle source, uint64 sourceOffset,
                                                uint64 size) noexcept = 0;

    // RenderTarget 텍스처의 모든 mip과 층(cube 면, 3D 깊이 면)을 color로 지운다
    // (Docs/Design/RenderTargetTexture 5.1절). 패스의 load clear는 mip과 층 하나씩이라 패스가
    // 많아진다. 색은 패스의 clear와 같이 쓴다: sRGB 형식은 인코딩하고 정수 형식은 정수로 바꾼다
    // (ResolveClearColor).
    // 앞서 쌓은 업로드 뒤, 다음 제출보다 먼저 실행된다. 접근 상태는 그대로다.
    // 소유 스레드 전용이다. 실패: 기록 중 Busy, 모르는 handle StaleHandle, view·RenderTarget이 아닌
    // 텍스처·MSAA·placed 텍스처 InvalidArgument, 장치 오류.
    // 사용 예(새 render target의 처음 내용):
    //   auto target = device.CreateTexture(desc, {});
    //   device.ClearRenderTexture(target.Value(), ClearColor{0.0f, 0.0f, 0.0f, 1.0f});
    virtual Result<void> ClearRenderTexture(TextureHandle texture,
                                            const ClearColor& color) noexcept = 0;

    // 텍스처의 기본 샘플러(TextureDesc::sampler)를 바꾼다. 텍스처를 다시 만들지 않으므로 handle과
    // 내용이 그대로다(Docs/Design/RenderTargetTexture 5.1절 — 저장한 에셋의 필터나 주소
    // 모드만 바뀐 render target). 이 텍스처로 만든 view의 샘플러도 함께 바뀐다. 이미 기록한 명령은
    // 옛 샘플러로 그대로 유효하고, 다음 기록부터 새 값을 쓴다. 만들 때처럼 선형 필터를 받지 않는
    // 형식은 GLES에서 최근접으로 읽는다.
    // 소유 스레드 전용이다. 실패하면 샘플러가 그대로다: 기록 중 Busy, 모르는 handle StaleHandle,
    // view·IsValidSamplerDesc 위반·만들 때와 다른 comparison InvalidArgument, 샘플러 캐시가 가득 참
    // CapacityExceeded, 장치 오류.
    // 사용 예:
    //   SamplerDesc sampler;
    //   sampler.filter = Filter::Point;
    //   device.SetTextureSampler(texture, sampler);
    virtual Result<void> SetTextureSampler(TextureHandle texture,
                                           const SamplerDesc& sampler) noexcept = 0;

    // 쌓인 업로드 기록을 지금 제출하고 그 완료 지점을 돌려준다(소유 스레드). 쌓인 것이 없으면 null
    // 지점이다. 기록 중이면 Busy다.
    virtual Result<GpuFencePoint> SubmitUploads() noexcept = 0;

    // 업로드 ring 진단이다(소유 스레드).
    virtual UploadStats UploadStatistics() const noexcept = 0;

    // 스트리밍 staging을 받는다(스레드 안전). 프레임 업로드 ring과 따로인 pool이며 IO 목적지로 바로
    // 쓸 수 있는 CPU 가시 메모리다(TextureStreaming 5.4절). 예산보다 큰 것은 다른 staging이 하나도
    // 없을 때 하나만 준다. 실패: 0 InvalidArgument, 예산이 찼으면 CapacityExceeded(다른 쪽이
    // 돌려준 뒤 다시 부른다).
    virtual Result<StagingBuffer> AcquireStaging(uint64 bytes) noexcept = 0;

    // staging의 offset부터 텍스처 mip 하나(모든 slice·깊이 면, UpdateTexture와 같은 배치)를 올린다.
    // 배치가 장치의 복사 규칙에 맞으면 staging에서 바로 복사한다(D3D12: 행의 byte 수가 256의
    // 배수이고 slice마다의 시작이 512 byte 정렬). 아니면 업로드 ring에 옮겨 올리며, 이때는
    // UpdateTexture처럼 ring이 빌 때까지 기다릴 수 있다.
    // 실패: stale handle StaleHandle, 범위 밖과 render target·깊이·view InvalidArgument. staging은
    // 이 업로드의 fence 뒤까지 재사용되지 않는다.
    virtual Result<void> UploadTextureFromStaging(TextureHandle texture, uint32 mipLevel,
                                                  StagingHandle staging,
                                                  uint64 offset) noexcept = 0;

    // staging 구간을 버퍼 구간으로 올린다.
    virtual Result<void> UploadBufferFromStaging(BufferHandle buffer, uint64 destinationOffset,
                                                 StagingHandle staging, uint64 sourceOffset,
                                                 uint64 size) noexcept = 0;

    // staging을 돌려준다(스레드 안전). 그것을 읽는 업로드의 fence가 끝나면 pool이 다시 쓴다.
    // 업로드에 쓴 적이 없으면 바로 다시 쓴다.
    virtual void ReleaseStaging(StagingHandle staging) noexcept = 0;

    // staging pool 진단이다(스레드 안전).
    virtual StagingStats StagingStatistics() const noexcept = 0;

    // RenderTarget 텍스처 mip 하나의 이미지 한 장(layer — 배열의 층, cube의 면, 3D의 깊이 면)을
    // 비동기로 읽는 요청이다(소유 스레드). 지금까지의 제출 뒤에 복사를 제출하고 완료 지점을
    // 돌려준다. 기다리지 않는다. 실패: stale StaleHandle, RenderTarget이 아니거나 view·MSAA, mip·
    // layer 범위 밖이면 InvalidArgument, 기록 중이면 Busy.
    // 사용 예:
    //   auto request = device.RequestReadback(cube, 1, 3);   // mip 1, 면 3
    virtual Result<ReadbackRequest> RequestReadback(TextureHandle target, uint32 mipLevel = 0,
                                                    uint32 layer = 0) noexcept = 0;

    // readback 결과를 out(ReadbackRequest::bytes — 그 mip의 이미지 한 장, 빈틈 없는 행, 첫 행이
    // 위)에 복사한다(소유 스레드). texel 크기는 텍스처 형식의 것이다. 완료 지점이 아직 끝나지
    // 않았으면 false이며 기다리지 않는다. 실패: stale StaleHandle, 크기 불일치 InvalidArgument,
    // 장치 손실 Destroyed.
    virtual Result<bool> TryReadback(ReadbackHandle readback, Span<uint8> out) noexcept = 0;

    // readback을 놓는다(소유 스레드). 버퍼는 fence 뒤에 회수된다.
    virtual void ReleaseReadback(ReadbackHandle readback) noexcept = 0;

    // --- GPU 계측(GX9) ---

    // GPU가 끝낸 프레임의 timestamp 결과를 쓴 순서대로 out에 옮기고 옮긴 수를 돌려준다(소유
    // 스레드, 비차단). 아직 GPU가 끝내지 않은 프레임의 결과는 나오지 않는다(미완료). out이 작으면
    // 남은 결과는 다음 호출로 간다. 지원하지 않거나 소유 스레드가 아니면 0이다.
    virtual usize CollectTimestamps(Span<TimestampSample> out) noexcept = 0;

    // GPU tick과 CPU 시각(platform::MonotonicNanoseconds 시간축) 한 쌍을 얻는다(소유 스레드).
    // GpuTicksToCpuNanoseconds로 timestamp를 CPU trace와 같은 시간축에 놓는다. 실패: 지원하지
    // 않으면 Unsupported(DeviceInfo::clockCalibration), 장치 손실 Destroyed.
    //
    // queue마다 시간축이 다를 수 있다(D3D12는 queue마다 clock calibration). compute queue
    // timestamp(TimestampSample::queue)는 CalibrateClocks(QueueKind::AsyncCompute)로 바꾼다.
    // compute queue가 없으면 그 queue는 Unsupported다.
    virtual Result<ClockCalibration>
    CalibrateClocks(QueueKind queue = QueueKind::Graphics) noexcept = 0;

    // --- 스레드 안전 fence API(어느 스레드에서나 부를 수 있다) ---

    // queue에 마지막으로 제출한 지점이다. 제출이 없거나 그 queue가 없으면 null 지점이다.
    virtual GpuFencePoint
    LastSubmittedFence(QueueKind queue = QueueKind::Graphics) const noexcept = 0;

    // point가 GPU에서 끝났는지다. 실패: 다른 장치(epoch)·queue의 지점 WrongContext, 제출되지 않은
    // 값 InvalidArgument, 끝나기 전 장치 손실 Destroyed. null 지점은 끝난 것으로 본다.
    virtual Result<bool> IsFenceComplete(GpuFencePoint point) const noexcept = 0;

    // point가 끝날 때까지 기다린다(timeoutMs가 지나면 TimedOut 값). 실패는 IsFenceComplete와 같고
    // 기다리는 동안 장치가 손실되면 Destroyed로 깨어난다.
    virtual Result<platform::WaitResult>
    WaitFence(GpuFencePoint point, uint32 timeoutMs = platform::InfiniteTimeout) noexcept = 0;

    // point가 결정되면 callback을 정확히 한 번 부른다(FenceCallback 계약). Core 작업 이벤트로 잇는
    // 경로는 Graphics/GpuFenceEvent.h다. 실패: IsFenceComplete의 인자 오류, 장치 소멸 중
    // ShuttingDown, 등록 칸 할당 실패는 그 오류다(실패면 callback을 부르지 않는다).
    virtual Result<void> NotifyFence(GpuFencePoint point, FenceCallback callback,
                                     void* context) noexcept = 0;

    // 장치 손실 상태인지다. 스레드 안전(구현은 fence timeline의 잠금 아래 표지를 읽는다 — 렌더
    // lane 밖 호스트가 손실을 확인한다, RenderLane::IsDeviceLost).
    virtual bool IsLost() const noexcept = 0;

    // --- 소유권(GX10, 스레드 안전) ---

    // 이 스레드가 장치 소유 스레드인지다.
    virtual bool IsOwnerThread() const noexcept = 0;

    // 소유 스레드가 소유권을 놓는다. OpenGL은 이 스레드에서 context를 뗀다. 그 뒤
    // AcquireOwnership할 때까지 소유자가 없다. 실패: 소유 스레드가 아니면 WrongThread, 기록 중이면
    // Busy.
    //
    // 사용 예(렌더 lane 시작):
    //   device.ReleaseOwnership();                          // 게임 lane
    //   lane.Post([&]() noexcept { device.AcquireOwnership(); });   // 렌더 lane
    virtual Result<void> ReleaseOwnership() noexcept = 0;

    // 소유자가 없는 장치를 이 스레드가 잡는다. OpenGL은 이 스레드에 context를 붙인다. 이미 이
    // 스레드가 소유자면 성공이다. 실패: 다른 스레드가 소유 중이면 Busy, context를 붙이지 못하면
    // DependencyFailed(소유자 없음으로 남는다).
    virtual Result<void> AcquireOwnership() noexcept = 0;

    // 소유 스레드가 아닌 곳의 호출을 거부한 누적 수다(Debug·Development, 진단·시험).
    virtual uint64 RejectedCalls() const noexcept = 0;

    // --- 진단 ---

    // 마지막 실패의 진단 문자열(셰이더 컴파일 로그 등)이다. 다음 실패까지 유효하다.
    virtual StringView LastError() const noexcept = 0;

    // 지금까지 무시된 그리기 수(파이프라인·버퍼 미설정, stale handle)다.
    virtual uint64 IgnoredDraws() const noexcept = 0;

    // SetTexture가 묶지 못해 대체 텍스처를 읽게 한 수(null·stale handle, ReadWrite view)의 장치
    // 수명 누적이다 (RenderBase 11.4절 4항). 모든 구성에서 센다. RenderBase 경로는 null을 묶지 않고
    // 내장 자원 팩의 typed 대체를 묶으므로, 그 경로의 그리기 전후로 값이 같아야 한다(11.3절).
    virtual uint64 NullTextureBindings() const noexcept = 0;

    // 장치 기본 이방성이다(Docs/Design/Renderer 33장 — UE r.MaxAnisotropy·ComputeAnisotropyRT).
    // SamplerDesc::maxAnisotropy 0인 이방성 샘플러(텍스처 기본 샘플러·view·SetSampler 값)가 이
    // 값을 쓴다. 장치 시작 값은 DefaultDeviceMaxAnisotropy(장치 한도로 줄임)다.
    //
    // SetDefaultMaxAnisotropy는 값을 1–16과 장치 한도 limits.samplerAnisotropy로 자르고, 0으로
    // 만든 텍스처·view의 샘플러를 바로 다시 푼다(UE RefreshSamplerStates — 텍스처는 다시 만들지
    // 않고, 이미 기록한 명령은 옛 샘플러로 그대로 유효하다). 값은 장치 전체에 걸린다(모든 lane).
    //
    // 사용 예(렌더 lane, 프레임 기록 전):
    //   if (device.DefaultMaxAnisotropy() != wanted) {
    //   (void)device.SetDefaultMaxAnisotropy(wanted); }
    //
    // 실패하면 값과 모든 샘플러가 그대로다: 소유 스레드가 아님(DeviceOwnership 오류), 기록이 열린
    // 동안 Busy(다른 lane이 기록 중이면 정상이다 — 다음 기록 사이에 다시 부른다), 새 값의
    // 샘플러를 만들지 못함(샘플러 캐시가 가득 참 CapacityExceeded, 그 밖의 API 오류는 그
    // 오류).
    virtual Result<void> SetDefaultMaxAnisotropy(uint32 maxAnisotropy) noexcept = 0;
    virtual uint32 DefaultMaxAnisotropy() const noexcept = 0;

    // 장치를 만든 뒤 검증 계층이 보고한 오류의 누적 수다(D3D12 debug layer·DXGI debug의
    // ERROR·CORRUPTION, GL debug output의 ERROR·UNDEFINED_BEHAVIOR, 명시 전이의 before가 장치가
    // 추적한 상태와 다른 수). 검증이 꺼져 있으면 0이다.
    // 시험이 "검증 오류 0"을 확인할 때 쓴다.
    virtual uint64 ValidationErrorCount() const noexcept = 0;

    // 회수 대기 중인 자원 수다(진단·시험: 해제 누락 0 확인).
    virtual usize PendingRetireCount() const noexcept = 0;

    // EndFrame이 낸 present의 장치 수명 누적 수다(실패한 present는 세지 않는다). 시험이 "프레임당
    // present 하나"를 확인할 때 쓴다(RenderBase 8절 "스왑체인 공유 설계").
    virtual uint64 PresentCount() const noexcept = 0;
};

} // namespace rocks::graphics
