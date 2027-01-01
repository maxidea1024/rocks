#include "MetalDeviceImpl.h"
#include "MetalLayerHost.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <CoreGraphics/CoreGraphics.h>
#include <Platform/Memory.h>
#include <PlatformWindow/Window.h>
#include <ShaderCore/ShaderMetalCodeHeader.h>

namespace rocks::graphics::metal {

namespace {

// layer 생성·설정을 메인 스레드에서 한다(CAMetalLayer를 만들어 view에 붙이고 크기·배율을 맞춘다).
// Core Animation은 layer 속성을 바꾼 스레드의 암묵 transaction으로 모으고, 그 transaction은 그
// 스레드의 run loop가 돌 때 commit된다. 게임·렌더 스레드에는 run loop가 없어 거기서 만든 layer
// 설정은 render server에 닿지 않고, present한 drawable도 창에 보이지 않는다.
struct LayerSetup {
    CAMetalLayer* layer = nil;
    NSObject* view = nil;
    id<MTLDevice> device = nil;
    uint32 width = 0;
    uint32 height = 0;
    bool attach = false;
    bool vsync = true;
    // 색 공간을 바꾼다(attach는 늘 정한다). 받지 못하면 colorSpaceAccepted가 거짓이고 layer는
    // 그대로다.
    bool recolor = false;
    SwapChainColorSpace colorSpace = SwapChainColorSpace::Srgb;
    bool colorSpaceAccepted = true;
};

// scRGB의 1이 나타내는 휘도(nit)다.
constexpr float ScRgbUnitNits = 80.0f;

// layer의 픽셀 형식과 색 공간을 정한다(Renderer 51.8.16절). HDR 색 공간은 EDR layer이고 OS가
// 받지 않으면 거짓이다.
bool SetLayerColorSpace(CAMetalLayer* layer, SwapChainColorSpace colorSpace) noexcept {
    if (@available(macOS 11.0, iOS 16.0, *)) {
        const bool pq = colorSpace == SwapChainColorSpace::Hdr10;
        const bool hdr = colorSpace != SwapChainColorSpace::Srgb;
        CGColorSpaceRef space =
            hdr ? CGColorSpaceCreateWithName(pq ? kCGColorSpaceITUR_2100_PQ
                                                : kCGColorSpaceExtendedLinearSRGB)
                : nullptr;
        if (hdr && space == nullptr) {
            return false;
        }

        [layer setWantsExtendedDynamicRangeContent:hdr ? YES : NO];
        [layer setColorspace:space];
        CGColorSpaceRelease(space);
        // PQ는 값이 nit를 담는다. 선형 값은 1이 몇 nit인지 알려야 한다.
        CAEDRMetadata* metadata = nil;
        if (colorSpace == SwapChainColorSpace::ScRgb) {
            const SwapChainDisplay display;
            metadata = [CAEDRMetadata HDR10MetadataWithMinLuminance:display.minNits
                                                       maxLuminance:display.maxNits
                                                 opticalOutputScale:ScRgbUnitNits];
        }

        [layer setEDRMetadata:metadata];
    } else if (colorSpace != SwapChainColorSpace::Srgb) {
        return false;
    }

    // Metal layer는 RGBA8 순서를 받지 않는다. sRGB 쓰기 인코딩은 BGRA8Unorm_sRGB가 한다.
    [layer setPixelFormat:colorSpace == SwapChainColorSpace::Srgb
                              ? MTLPixelFormatBGRA8Unorm_sRGB
                              : PixelFormatOf(SwapChainFormat(colorSpace))];
    return true;
}

// 화면 조회를 메인 스레드에서 한다(AppKit·UIKit 화면 객체).
struct ViewHdrQuery {
    NSObject* view = nil;
    bool hdr = false;
    bool found = false;
};

void QueryViewHdrOnMainThread(void* raw) noexcept {
    ViewHdrQuery& query = *static_cast<ViewHdrQuery*>(raw);
    query.found = QueryViewHdr(query.view, query.hdr);
}

// view 참조를 메인 스레드에서 놓는다. 창이 먼저 부서졌으면 이것이 마지막 참조라 view가 여기서
// 해제된다(AppKit·UIKit 객체는 메인 스레드에서만 해제한다).
void ReleaseViewOnMainThread(void* raw) noexcept {
    [static_cast<NSObject*>(raw) release];
}

void SetUpLayerOnMainThread(void* raw) noexcept {
    LayerSetup& setup = *static_cast<LayerSetup*>(raw);
    if (setup.attach) {
        setup.layer = AcquireViewLayer(setup.view);
        if (setup.layer == nil) {
            return;
        }

        [setup.layer setDevice:setup.device];
        // CopyPassTarget(화면 캡처)가 drawable을 셰이더로 읽으므로 framebufferOnly를 끈다.
        [setup.layer setFramebufferOnly:NO];
        // 스왑 체인 알파는 화면에 쓰지 않는다(D3D 스왑 체인과 같다). opaque가 아니면 창 합성이
        // 알파로 섞어 알파를 0으로 남기는 그리기가 비쳐 보인다.
        [setup.layer setOpaque:YES];
        ConfigurePlatformLayer(setup.layer, setup.vsync);
        [setup.layer setMaximumDrawableCount:3];
    }

    if (setup.attach || setup.recolor) {
        setup.colorSpaceAccepted = SetLayerColorSpace(setup.layer, setup.colorSpace);
    }

    [setup.layer setContentsScale:ViewContentsScale(setup.view)];
    [setup.layer setDrawableSize:CGSizeMake(setup.width, setup.height)];
}

// 셰이더 layout에서 Metal 버퍼 크기 side table의 buffer 인덱스를 다시 센다(쿠커의
// AssignMetalBindingIndices와 같은 규칙: 루트 상수 다음 buffer 1부터 UAV·상수 버퍼·구조화 SRV,
// 구조화 버퍼가 있으면 그 다음 번호, PS 진단 버퍼는 세지 않는다).
uint32 SizeIndexOf(const shader::ShaderBindingLayout& layout) noexcept {
    uint32 buffers = 0;
    bool storage = false;
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        const bool debug = resource.kind == shader::ShaderResourceKind::StorageBufferReadWrite &&
                           resource.name == StringView(PixelDebugBufferName);
        if (debug) {
            continue;
        }

        switch (resource.kind) {
        case shader::ShaderResourceKind::StorageBufferRead:
        case shader::ShaderResourceKind::StorageBufferReadWrite:
            storage = true;
            ++buffers;
            break;
        case shader::ShaderResourceKind::StorageImage:
        case shader::ShaderResourceKind::ConstantBuffer:
            ++buffers;
            break;
        default:
            break;
        }
    }

    return storage ? RootConstantsBufferIndex + 1 + buffers : NoSizeIndex;
}

// 셰이더 코드 하나를 라이브러리로 읽어 첫 함수(SPIRV-Cross 진입점, main0 등)를 얻는다. 코드는
// ShaderMetalCodeHeader 머리 뒤에 metallib(머리 "MTLB")이거나, MetalToolchain이 없는 개발 환경의
// MSL 소스(UTF-8)다 — 소스는 여기서 컴파일한다(MSL 2.4, 형식 mslVersion). header가 있으면 머리를
// 돌려준다.
id<MTLFunction> LoadFunction(id<MTLDevice> device, Span<const uint8> shaderCode, NSError** error,
                             shader::ShaderMetalCodeHeader* header = nullptr) noexcept {
    shader::ShaderMetalCodeHeader read;
    Span<const uint8> code;
    if (!shader::ReadShaderMetalCodeHeader(shaderCode, read, code)) {
        return nil;
    }

    if (header != nullptr) {
        *header = read;
    }

    const bool metallib =
        code.Size() >= 4 && code[0] == 'M' && code[1] == 'T' && code[2] == 'L' && code[3] == 'B';
    id<MTLLibrary> library = nil;
    if (metallib) {
        dispatch_data_t data = dispatch_data_create(code.Data(), code.Size(), nullptr,
                                                    DISPATCH_DATA_DESTRUCTOR_DEFAULT);
        if (data == nullptr) {
            return nil;
        }

        library = [device newLibraryWithData:data error:error];
        dispatch_release(data);
    } else {
        NSString* source = [[[NSString alloc] initWithBytes:code.Data()
                                                     length:code.Size()
                                                   encoding:NSUTF8StringEncoding] autorelease];
        if (source == nil) {
            return nil;
        }

        MTLCompileOptions* options = [[[MTLCompileOptions alloc] init] autorelease];
        [options setLanguageVersion:MTLLanguageVersion2_4];
        library = [device newLibraryWithSource:source options:options error:error];
    }

    if (library == nil) {
        return nil;
    }

    NSArray<NSString*>* names = [library functionNames];
    id<MTLFunction> function =
        [names count] != 0 ? [library newFunctionWithName:[names objectAtIndex:0]] : nil;
    [library release];
    return function;
}

// view의 swizzle이다. 깊이 스텐실의 스텐실 plane view는 D3D처럼 스텐실 값을 G에 둔다(Metal
// X32_Stencil8 view는 R에 둔다 — R·B는 0, A는 1). desc 선택은 그 위에 놓인다.
MTLTextureSwizzleChannels ViewSwizzleOf(PixelFormat format, uint32 plane,
                                        const ChannelSwizzle& swizzle) noexcept {
    const bool stencil =
        GetPixelFormatInfo(format).kind == PixelFormatKind::DepthStencil && plane == 1;
    if (!stencil) {
        return SwizzleOf(swizzle);
    }

    const auto map = [](SwizzleSource source) noexcept {
        switch (source) {
        case SwizzleSource::Green:
            return MTLTextureSwizzleRed;
        case SwizzleSource::Alpha:
        case SwizzleSource::One:
            return MTLTextureSwizzleOne;
        default:
            return MTLTextureSwizzleZero;
        }
    };
    return MTLTextureSwizzleChannelsMake(map(swizzle.red), map(swizzle.green), map(swizzle.blue),
                                         map(swizzle.alpha));
}

MTLStencilDescriptor* StencilDescriptorOf(const StencilFace& face, uint8 readMask,
                                          uint8 writeMask) noexcept {
    MTLStencilDescriptor* stencil = [[[MTLStencilDescriptor alloc] init] autorelease];
    [stencil setStencilCompareFunction:CompareOf(face.compare)];
    [stencil setStencilFailureOperation:StencilOf(face.fail)];
    [stencil setDepthFailureOperation:StencilOf(face.depthFail)];
    [stencil setDepthStencilPassOperation:StencilOf(face.pass)];
    [stencil setReadMask:readMask];
    [stencil setWriteMask:writeMask];
    return stencil;
}

} // namespace

Result<SwapChainHandle> MetalDevice::CreateSwapChain(const SwapChainDesc& desc) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<SwapChainHandle>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    if (desc.surface.window == nullptr || desc.width == 0 || desc.height == 0 ||
        !IsValidSwapChainColorSpace(desc.colorSpace) ||
        !IsValidSwapChainBufferCount(desc.bufferCount)) {
        return Result<SwapChainHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<SwapChainHandle>::Failure(reserved.Error());
    }

    SwapChainRecord record;
    record.view = ObjRef<NSObject*>::Retain(static_cast<NSObject*>(desc.surface.window));
    record.width = desc.width;
    record.height = desc.height;
    record.vsync = desc.vsync;
    record.colorSpace = desc.colorSpace;
    LayerSetup setup;
    setup.view = record.view.Get();
    setup.device = device_.Get();
    setup.width = desc.width;
    setup.height = desc.height;
    setup.attach = true;
    setup.vsync = desc.vsync;
    setup.colorSpace = desc.colorSpace;
    platform::RunOnMainThread(&SetUpLayerOnMainThread, &setup);
    record.layer = ObjRef<CAMetalLayer*>::Adopt(setup.layer);
    if (!record.layer) {
        return FailWith<SwapChainHandle>("CAMetalLayer creation failed");
    }

    if (!setup.colorSpaceAccepted) {
        return Result<SwapChainHandle>::Failure(ErrorCode::Unsupported);
    }

    auto added = swapChains_.TryAdd(Move(record));
    if (!added) {
        return Result<SwapChainHandle>::Failure(added.Error());
    }

    return Result<SwapChainHandle>::Success(SwapChainHandle{added.Value()});
}

Result<void> MetalDevice::ResizeSwapChain(SwapChainHandle handle, uint32 width,
                                          uint32 height) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (width == 0 || height == 0 || recording_) {
        return Result<void>::Failure(recording_ ? ErrorCode::Busy : ErrorCode::InvalidArgument);
    }

    // 쥔 drawable은 옛 크기다. 그리는 중인 프레임도 버린다(크기 조절 뒤 내용은 정의되지 않는다).
    record->rawView.Reset();
    record->drawable.Reset();
    record->frameOpen = false;
    record->width = width;
    record->height = height;
    ConfigureLayer(*record);
    record->broken = false;
    return Result<void>::Success();
}

Result<void> MetalDevice::SetSwapChainColorSpace(SwapChainHandle handle,
                                                 SwapChainColorSpace colorSpace) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_ || !IsValidSwapChainColorSpace(colorSpace)) {
        return Result<void>::Failure(recording_ ? ErrorCode::Busy : ErrorCode::InvalidArgument);
    }

    if (record->colorSpace == colorSpace) {
        return Result<void>::Success();
    }

    // layer가 새 drawable부터 새 형식을 쓴다. 그리는 중인 프레임은 버린다.
    LayerSetup setup;
    setup.layer = record->layer.Get();
    setup.view = record->view.Get();
    setup.width = record->width;
    setup.height = record->height;
    setup.recolor = true;
    setup.colorSpace = colorSpace;
    platform::RunOnMainThread(&SetUpLayerOnMainThread, &setup);
    if (!setup.colorSpaceAccepted) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    record->drawable.Reset();
    record->frameOpen = false;
    record->colorSpace = colorSpace;
    return Result<void>::Success();
}

// Metal은 화면의 휘도를 nit로 알리지 않는다. EDR을 낼 수 있는지만 알리고 나머지는 기본값이다.
Result<SwapChainDisplay> MetalDevice::QuerySwapChainDisplay(SwapChainHandle handle) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<SwapChainDisplay>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    const SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::StaleHandle);
    }

    ViewHdrQuery query;
    query.view = record->view.Get();
    platform::RunOnMainThread(&QueryViewHdrOnMainThread, &query);
    if (!query.found) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::NotFound);
    }

    SwapChainDisplay display;
    display.hdr = query.hdr;
    return Result<SwapChainDisplay>::Success(display);
}

void MetalDevice::ConfigureLayer(SwapChainRecord& record) noexcept {
    LayerSetup setup;
    setup.layer = record.layer.Get();
    setup.view = record.view.Get();
    setup.width = record.width;
    setup.height = record.height;
    platform::RunOnMainThread(&SetUpLayerOnMainThread, &setup);
}

// 다른 스레드에서도 부를 수 있다(concurrentResourceCreation). 초기 데이터는 생성 호출이 쓴다(아직
// GPU가 모르는 Shared 버퍼).
Result<BufferHandle> MetalDevice::CreateBuffer(const BufferDesc& desc,
                                               Span<const uint8> initial) noexcept {
    return CreateBufferWith(desc, initial, false);
}

Result<BufferHandle> MetalDevice::CreateZeroedBuffer(const BufferDesc& desc) noexcept {
    if (HasAnyBufferUsage(desc.usage, BufferUsage::AccelerationStructure)) {
        return Result<BufferHandle>::Failure(ErrorCode::InvalidArgument);
    }

    return CreateBufferWith(desc, {}, true);
}

Result<BufferHandle> MetalDevice::CreateBufferWith(const BufferDesc& desc,
                                                   Span<const uint8> initial,
                                                   bool zeroed) noexcept {
    auto valid = ValidateBufferDesc(desc);
    if (valid && HasAnyBufferUsage(desc.usage, BufferUsage::AccelerationStructure)) {
        return Result<BufferHandle>::Failure(ErrorCode::Unsupported);
    }

    if (!valid || initial.Size() != (zeroed ? 0u : desc.size)) {
        return Result<BufferHandle>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(gate_);
    if (desc.size > caps_.limits.bufferBytes) {
        auto assigned =
            lastError_.TryAssign(StringView("buffer size exceeds the device limit (bufferBytes)"));
        (void)assigned;
        return Result<BufferHandle>::Failure(ErrorCode::Unsupported);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<BufferHandle>::Failure(reserved.Error());
    }

    BufferRecord record;
    record.size = desc.size;
    record.desc = desc;
    record.privateStorage =
        shaderBuffersPrivate_ &&
        HasAnyBufferUsage(desc.usage, BufferUsage::ShaderRead | BufferUsage::ShaderWrite);
    if (record.privateStorage) {
        record.buffer = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
            newBufferWithLength:static_cast<NSUInteger>(desc.size)
                        options:MTLResourceStorageModePrivate]);
        if (!record.buffer) {
            return FailWith<BufferHandle>("newBufferWithLength (private)");
        }
    } else if (zeroed) {
        record.buffer = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
            newBufferWithLength:static_cast<NSUInteger>(desc.size)
                        options:MTLResourceStorageModeShared]);
        if (!record.buffer) {
            return FailWith<BufferHandle>("newBufferWithLength (shared)");
        }

        platform::MemoryZero([record.buffer.Get() contents], static_cast<usize>(desc.size));
    } else {
        record.buffer = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
            newBufferWithBytes:initial.Data()
                        length:static_cast<NSUInteger>(desc.size)
                       options:MTLResourceStorageModeShared]);
        if (!record.buffer) {
            return FailWith<BufferHandle>("newBufferWithBytes");
        }
    }

    record.counted = CountedDeviceMemory(
        memoryCounter_, static_cast<uint64>([record.buffer.Get() allocatedSize]), false);
    // 기록보다 먼저 표에 넣는다. 기록한 뒤에 넣지 못하면 놓은 버퍼가 업로드 기록에 남는다.
    auto added = buffers_.TryAdd(Move(record));
    if (!added) {
        return Result<BufferHandle>::Failure(added.Error());
    }

    BufferRecord* stored = buffers_.Find(added.Value());
    if (!stored->privateStorage) {
        return Result<BufferHandle>::Success(BufferHandle{added.Value()});
    }

    // 초기 데이터는 업로드 blit이 쓴다(이 버퍼를 쓰는 제출보다 먼저 flush된다).
    auto uploaded = zeroed ? RecordBufferZero(stored->buffer.Get(), desc.size)
                           : RecordBufferUpload(stored->buffer.Get(), 0, initial);
    if (!uploaded) {
        // 기록이 이미 이 버퍼를 가리킬 수 있으므로 회수 경로로 놓는다.
        DeferCounted(Move(stored->counted), Move(stored->buffer));
        auto removed = buffers_.TryRemove(added.Value());
        (void)removed;
        return Result<BufferHandle>::Failure(uploaded.Error());
    }

    return Result<BufferHandle>::Success(BufferHandle{added.Value()});
}

// 다른 스레드에서도 부를 수 있다.
Result<BufferViewHandle> MetalDevice::CreateBufferView(BufferHandle handle,
                                                       const BufferViewDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    const BufferRecord* buffer = buffers_.Find(handle.slot);
    if (buffer == nullptr) {
        return Result<BufferViewHandle>::Failure(ErrorCode::StaleHandle);
    }

    auto resolved = ResolveBufferView(buffer->desc, desc);
    if (!resolved) {
        auto assigned = lastError_.TryAssign(
            StringView("buffer view breaks the view rules (kind, access, format or range)"));
        (void)assigned;
        return Result<BufferViewHandle>::Failure(resolved.Error());
    }

    const ResolvedBufferView range = resolved.Value();
    auto limited = CheckBufferViewLimits(caps_.limits, FormatCaps(desc.format), desc, range);
    if (!limited) {
        auto assigned = lastError_.TryAssign(StringView(
            "buffer view needs a format capability, alignment or range the Metal device does "
            "not provide"));
        (void)assigned;
        return Result<BufferViewHandle>::Failure(limited.Error());
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<BufferViewHandle>::Failure(reserved.Error());
    }

    BufferViewRecord record;
    record.format = desc.format;
    record.kind = desc.kind;
    record.access = desc.access;
    record.offset = range.offset;
    record.bytes = range.Bytes();
    record.stride = desc.kind == BufferViewKind::Structured ? range.elementBytes : 0u;
    record.shaderType = desc.kind == BufferViewKind::Typed
                            ? GetPixelFormatInfo(desc.format).shaderType
                            : PixelShaderType::None;
    record.buffer = buffer->buffer.Share();
    if (desc.kind == BufferViewKind::Typed) {
        // typed view는 버퍼 위의 texture buffer다(셰이더의 texture_buffer).
        @autoreleasepool {
            const MTLTextureUsage usage =
                desc.access == ViewAccess::ReadWrite
                    ? MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite
                    : MTLTextureUsageShaderRead;
            MTLTextureDescriptor* texture = [MTLTextureDescriptor
                textureBufferDescriptorWithPixelFormat:PixelFormatOf(desc.format)
                                                 width:static_cast<NSUInteger>(range.elementCount)
                                       resourceOptions:[buffer->buffer.Get() resourceOptions]
                                                 usage:usage];
            record.texture = ObjRef<id<MTLTexture>>::Adopt([buffer->buffer.Get()
                newTextureWithDescriptor:texture
                                  offset:static_cast<NSUInteger>(range.offset)
                             bytesPerRow:static_cast<NSUInteger>(range.Bytes())]);
        }

        if (!record.texture) {
            return FailWith<BufferViewHandle>("newTextureWithDescriptor (texture buffer view)");
        }
    }

    auto added = bufferViews_.TryAdd(Move(record));
    if (!added) {
        return Result<BufferViewHandle>::Failure(added.Error());
    }

    return Result<BufferViewHandle>::Success(BufferViewHandle{added.Value()});
}

namespace {

// swizzle을 텍스처가 아니라 읽기 view에 걸어야 하는가다. 그리기·쓰기 대상 텍스처는 swizzle을 받지
// 않는다(Metal 검증).
bool NeedsSwizzleView(const TextureDesc& desc) noexcept {
    return !desc.swizzle.IsIdentity() && (HasTextureUsage(desc.usage, TextureUsage::RenderTarget) ||
                                          HasTextureUsage(desc.usage, TextureUsage::DepthStencil) ||
                                          HasTextureUsage(desc.usage, TextureUsage::Storage));
}

// 검사를 마친 desc의 Metal 텍스처 기술이다(autorelease). sampled는 형식을 셰이더가 읽을 수
// 있는가다.
MTLTextureDescriptor* TextureDescriptorFor(const TextureDesc& desc, bool sampled) noexcept {
    MTLTextureDescriptor* texture = [[[MTLTextureDescriptor alloc] init] autorelease];
    [texture setTextureType:TextureTypeOf(desc.dimension, desc.sampleCount)];
    [texture setPixelFormat:PixelFormatOf(desc.format)];
    [texture setWidth:desc.width];
    [texture setHeight:desc.height];
    const bool volume = desc.dimension == TextureDimension::Texture3D;
    [texture setDepth:volume ? desc.depth : 1u];
    [texture setMipmapLevelCount:desc.mipLevels];
    [texture setSampleCount:desc.sampleCount];
    // cube는 면 6개가 한 칸이다(arrayLength는 cube 수).
    const uint32 slices = TextureSliceCount(desc);
    const uint32 layers = IsCubeDimension(desc.dimension) ? slices / CubeFaceCount : slices;
    [texture setArrayLength:volume ? 1u : layers];
    [texture setStorageMode:MTLStorageModePrivate];
    MTLTextureUsage usage = MTLTextureUsagePixelFormatView;
    if (sampled) {
        usage |= MTLTextureUsageShaderRead;
    }

    if (HasTextureUsage(desc.usage, TextureUsage::RenderTarget) ||
        HasTextureUsage(desc.usage, TextureUsage::DepthStencil)) {
        usage |= MTLTextureUsageRenderTarget;
    }

    if (HasTextureUsage(desc.usage, TextureUsage::Storage)) {
        usage |= MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    }

    [texture setUsage:usage];
    if (!desc.swizzle.IsIdentity() && !NeedsSwizzleView(desc)) {
        [texture setSwizzle:SwizzleOf(desc.swizzle)];
    }

    return texture;
}

// 텍스처 하나가 차지할 바이트다(할당 단위로 올린 값).
uint64 AllocationBytesOf(id<MTLDevice> device, MTLTextureDescriptor* texture) noexcept {
    return static_cast<uint64>([device heapTextureSizeAndAlignWithDescriptor:texture].size);
}

} // namespace

// 스레드 안전하다(장치 생성 뒤 바뀌지 않는 표만 읽는다).
Result<uint64> MetalDevice::TextureAllocationBytes(const TextureDesc& desc) const noexcept {
    // 초기 픽셀이 필요한 텍스처도 크기만 물을 수 있다.
    TextureDesc empty = desc;
    empty.deferredContents = desc.usage == TextureUsage::Sampled;
    auto valid = ValidateTextureDesc(empty);
    if (!valid) {
        return Result<uint64>::Failure(valid.Error());
    }

    if (!HasPixelFormatCaps(FormatCaps(empty.format), RequiredPixelFormatCaps(empty)) ||
        !CheckTextureLimits(caps_, empty) ||
        (empty.sampleCount > 1 &&
         (GetPixelFormatSampleCounts(empty.format) & SampleCountBit(empty.sampleCount)) == 0)) {
        return Result<uint64>::Failure(ErrorCode::Unsupported);
    }

    @autoreleasepool {
        const bool sampled = HasPixelFormatCaps(FormatCaps(empty.format), PixelFormatCaps::Sampled);
        return Result<uint64>::Success(
            AllocationBytesOf(device_.Get(), TextureDescriptorFor(empty, sampled)));
    }
}

// 다른 스레드에서도 부를 수 있다. 초기 픽셀은 업로드 기록으로 올린다(Private 텍스처).
Result<TextureHandle> MetalDevice::CreateTexture(const TextureDesc& desc,
                                                 Span<const uint8> pixels) noexcept {
    if (IsValidPixelFormat(desc.format) && IsValidTextureDimension(desc.dimension) &&
        !HasPixelFormatCaps(FormatCaps(desc.format), RequiredPixelFormatCaps(desc))) {
        platform::LockGuard lock(gate_);
        return UnsupportedFormat<TextureHandle>(desc.format);
    }

    auto valid = ValidateTextureDesc(desc);
    if (!valid) {
        return Result<TextureHandle>::Failure(valid.Error());
    }

    if (desc.sampleCount > 1 &&
        (GetPixelFormatSampleCounts(desc.format) & SampleCountBit(desc.sampleCount)) == 0) {
        platform::LockGuard lock(gate_);
        return FailWith<TextureHandle>(
                   "MSAA sample count is not supported for this format by the Metal device")
                           .Error() == ErrorCode::None
                   ? Result<TextureHandle>::Failure(ErrorCode::Unsupported)
                   : Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    if (!CheckTextureLimits(caps_, desc)) {
        platform::LockGuard lock(gate_);
        auto failed =
            Fail("texture size, slice count or dimension exceeds the Metal device limits");
        (void)failed;
        return Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    const bool renderTarget = HasTextureUsage(desc.usage, TextureUsage::RenderTarget);
    const bool depthTarget = HasTextureUsage(desc.usage, TextureUsage::DepthStencil);
    // 초기 픽셀이 없는 텍스처다(업로드하지 않는다).
    const bool empty = TextureStartsEmpty(desc);
    const PixelFormatInfo& info = GetPixelFormatInfo(desc.format);
    const bool depth =
        info.kind == PixelFormatKind::Depth || info.kind == PixelFormatKind::DepthStencil;
    const uint64 size = TextureDataBytes(desc);
    const bool aligned = !info.topLevelBlockAligned ||
                         (desc.width % info.blockWidth == 0 && desc.height % info.blockHeight == 0);
    if (size == 0 || !aligned || desc.mipLevels > MaxMipLevels ||
        (empty ? pixels.Size() != 0 : pixels.Size() != size) || (depthTarget && !depth)) {
        return Result<TextureHandle>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(gate_);
    auto sampler = SamplerFor(desc.sampler);
    if (!sampler) {
        return Result<TextureHandle>::Failure(sampler.Error());
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<TextureHandle>::Failure(reserved.Error());
    }

    const bool sampled = HasPixelFormatCaps(FormatCaps(desc.format), PixelFormatCaps::Sampled);
    TextureRecord record;
    record.dimension = desc.dimension;
    record.width = desc.width;
    record.height = desc.height;
    record.depth = desc.dimension == TextureDimension::Texture3D ? desc.depth : 1u;
    record.mipLevels = desc.mipLevels;
    record.slices = TextureSliceCount(desc);
    record.format = desc.format;
    record.renderTarget = renderTarget;
    record.depthTarget = depthTarget;
    record.usage = desc.usage;
    record.sampleCount = desc.sampleCount;
    record.sampled = sampled;
    record.sampler = sampler.Value();
    record.requestedSampler = desc.sampler;
    record.comparison = desc.sampler.comparison;
    uint64 allocationBytes = 0;
    @autoreleasepool {
        MTLTextureDescriptor* texture = TextureDescriptorFor(desc, sampled);
        // 그리기·쓰기 대상 텍스처는 swizzle을 받지 않는다(Metal 검증). 그때는 읽기 view에 건다.
        const bool swizzleView = NeedsSwizzleView(desc);
        record.texture =
            ObjRef<id<MTLTexture>>::Adopt([device_.Get() newTextureWithDescriptor:texture]);
        allocationBytes = AllocationBytesOf(device_.Get(), texture);
        if (record.texture && swizzleView && sampled) {
            id<MTLTexture> base = record.texture.Get();
            record.sampleView = ObjRef<id<MTLTexture>>::Adopt([base
                newTextureViewWithPixelFormat:[base pixelFormat]
                                  textureType:[base textureType]
                                       levels:NSMakeRange(0, [base mipmapLevelCount])
                                       slices:NSMakeRange(0, desc.dimension ==
                                                                     TextureDimension::Texture3D
                                                                 ? 1u
                                                                 : record.slices)
                                      swizzle:SwizzleOf(desc.swizzle)]);
            if (!record.sampleView) {
                return FailWith<TextureHandle>("newTextureViewWithPixelFormat (swizzle)");
            }
        }
    }

    if (!record.texture) {
        return FailWith<TextureHandle>("newTextureWithDescriptor");
    }

    record.counted = CountedDeviceMemory(memoryCounter_, allocationBytes, desc.isStreamed);

    if (!empty) {
        usize offset = 0;
        for (uint32 level = 0; level < desc.mipLevels; ++level) {
            const uint64 bytes = MipBytes(record, level);
            auto space = StageUpload(bytes);
            if (!space) {
                return Result<TextureHandle>::Failure(space.Error());
            }

            platform::MemoryCopy(space.Value().data, pixels.Data() + offset,
                                 static_cast<usize>(bytes));
            auto uploaded =
                RecordTextureUpload(record, level, space.Value().buffer, space.Value().offset);
            if (!uploaded) {
                return Result<TextureHandle>::Failure(uploaded.Error());
            }

            offset += static_cast<usize>(bytes);
        }
    }

    auto added = textures_.TryAdd(Move(record));
    if (!added) {
        return Result<TextureHandle>::Failure(added.Error());
    }

    return Result<TextureHandle>::Success(TextureHandle{added.Value()});
}

// 원 텍스처의 자원을 공유하는 view다(Docs/Design/PixelFormat 9–11절). 다른 스레드에서도 부를 수
// 있다.
Result<TextureHandle> MetalDevice::CreateTextureView(TextureHandle texture,
                                                     const TextureViewDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* source = textures_.Find(texture.slot);
    if (source == nullptr) {
        return Result<TextureHandle>::Failure(ErrorCode::StaleHandle);
    }

    if (source->view) {
        return Result<TextureHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto resolved = ResolveTextureViewFormat(source->format, desc, source->comparison);
    if (!resolved) {
        return Result<TextureHandle>::Failure(resolved.Error());
    }

    auto range = ResolveTextureViewRange(source->dimension, source->usage,
                                         {source->mipLevels, source->slices}, desc);
    if (!range) {
        return Result<TextureHandle>::Failure(range.Error());
    }

    const TextureDimension dimension = TextureViewDimensionOf(source->dimension, desc);
    if (desc.access == ViewAccess::ReadWrite) {
        return CreateWritableTextureView(texture, *source, resolved.Value(), range.Value(),
                                         dimension);
    }

    // sRGB 짝 view는 짝 형식이, plane view는 원 형식이 샘플 가능해야 한다.
    const bool planes = PixelFormatPlaneCount(source->format) == 2;
    const PixelFormat sampledFormat = planes ? source->format : resolved.Value();
    const MTLPixelFormat viewFormat = ViewPixelFormat(source->format, desc.plane, resolved.Value());
    if (!HasPixelFormatCaps(FormatCaps(sampledFormat), PixelFormatCaps::Sampled) ||
        viewFormat == MTLPixelFormatInvalid) {
        return UnsupportedFormat<TextureHandle>(resolved.Value());
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<TextureHandle>::Failure(reserved.Error());
    }

    const ResolvedSubresourceRange& subresources = range.Value();
    TextureRecord record;
    record.texture = ObjRef<id<MTLTexture>>::Adopt([source->texture.Get()
        newTextureViewWithPixelFormat:viewFormat
                          textureType:TextureTypeOf(dimension, source->sampleCount)
                               levels:NSMakeRange(subresources.firstMip, subresources.mipCount)
                               slices:NSMakeRange(subresources.firstSlice, subresources.sliceCount)
                              swizzle:ViewSwizzleOf(source->format, desc.plane, desc.swizzle)]);
    if (!record.texture) {
        return FailWith<TextureHandle>("newTextureViewWithPixelFormat (texture view)");
    }

    record.dimension = dimension;
    record.width = source->width;
    record.height = source->height;
    record.depth = source->depth;
    record.mipLevels = source->mipLevels;
    record.slices = source->slices;
    record.format = resolved.Value();
    record.usage = source->usage;
    record.sampleCount = source->sampleCount;
    record.view = true;
    record.source = texture.slot;
    record.sampled = true;
    record.sampler = source->sampler;
    record.requestedSampler = source->requestedSampler;
    record.comparison = source->comparison;
    auto added = textures_.TryAdd(Move(record));
    if (!added) {
        return Result<TextureHandle>::Failure(added.Error());
    }

    return Result<TextureHandle>::Success(TextureHandle{added.Value()});
}

// Storage 텍스처 mip 하나(slice 범위)의 쓰기 view다(잠금 안). cube 계열은 면 단위 2D 배열이다.
Result<TextureHandle> MetalDevice::CreateWritableTextureView(TextureHandle texture,
                                                             const TextureRecord& source,
                                                             PixelFormat format,
                                                             const ResolvedSubresourceRange& range,
                                                             TextureDimension dimension) noexcept {
    if (!HasPixelFormatCaps(FormatCaps(format), PixelFormatCaps::StorageWrite) ||
        PixelFormatOf(format) == MTLPixelFormatInvalid) {
        return UnsupportedFormat<TextureHandle>(format);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<TextureHandle>::Failure(reserved.Error());
    }

    const TextureDimension viewDimension =
        IsCubeDimension(dimension) ? TextureDimension::Texture2DArray : dimension;
    TextureRecord record;
    record.texture = ObjRef<id<MTLTexture>>::Adopt([source.texture.Get()
        newTextureViewWithPixelFormat:PixelFormatOf(format)
                          textureType:TextureTypeOf(viewDimension, 1)
                               levels:NSMakeRange(range.firstMip, 1)
                               slices:NSMakeRange(range.firstSlice, range.sliceCount)]);
    if (!record.texture) {
        return FailWith<TextureHandle>("newTextureViewWithPixelFormat (writable texture view)");
    }

    record.dimension = dimension;
    record.width = source.width;
    record.height = source.height;
    record.depth = source.depth;
    record.mipLevels = source.mipLevels;
    record.slices = source.slices;
    record.format = format;
    record.usage = source.usage;
    record.view = true;
    record.source = texture.slot;
    record.writable = true;
    record.sampler = source.sampler;
    record.requestedSampler = source.requestedSampler;
    auto added = textures_.TryAdd(Move(record));
    if (!added) {
        return Result<TextureHandle>::Failure(added.Error());
    }

    return Result<TextureHandle>::Success(TextureHandle{added.Value()});
}

Result<ShaderHandle> MetalDevice::CreateShader(const ShaderCodeDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    PipelineCompileCall call(compiles_, desc.compile, allocator_);
    const char* reason = "";
    auto created = shaders_.Create(desc, ShaderCodeKind::Metallib, &reason);
    if (!created && created.Error() == ErrorCode::InvalidArgument) {
        auto failed = Fail(reason);
        (void)failed;
    }

    return created;
}

void MetalDevice::Retire(ShaderHandle shader) noexcept {
    platform::LockGuard lock(gate_);
    shaders_.Retire(shader);
}

// 쿠킹된 metallib(METAL_SM5)와 정규화 layout으로 만든다. 자원 slot은 layout의 Metal 인덱스다.
Result<PipelineHandle> MetalDevice::CreatePipeline(const PipelineDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    PipelineCompileCall call(compiles_, desc.compile, allocator_);
    if (!ValidatePipelineDesc(desc)) {
        return FailWith<PipelineHandle>("pipeline description breaks the pipeline rules").Error() ==
                       ErrorCode::None
                   ? Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument)
                   : Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < desc.colorTargetCount; ++index) {
        const PixelFormatCaps required =
            desc.blend[index].enable ? PixelFormatCaps::RenderTarget | PixelFormatCaps::Blendable
                                     : PixelFormatCaps::RenderTarget;
        if (!HasPixelFormatCaps(FormatCaps(desc.colorFormats[index]), required)) {
            return UnsupportedFormat<PipelineHandle>(desc.colorFormats[index]);
        }
    }

    if (desc.depthFormat != PixelFormat::Unknown &&
        !HasPixelFormatCaps(FormatCaps(desc.depthFormat), PixelFormatCaps::DepthStencil)) {
        return UnsupportedFormat<PipelineHandle>(desc.depthFormat);
    }

    if (!CheckPipelineFeatures(caps_, desc)) {
        auto failed = Fail("pipeline needs more color targets or a raster feature than the "
                           "device supports");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::Unsupported);
    }

    if (!ValidateVertexLayout(desc.layout)) {
        auto failed = Fail("vertex layout is invalid (RenderBase 10.4 limits)");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    char error[PipelineSlotErrorBytes] = {};
    const DeviceShaderCode* vertex = nullptr;
    const DeviceShaderCode* pixel = nullptr;
    PipelineRecord record;
    record.drawConstantBytes = desc.drawConstantBytes;
    if (!FindPipelineShaders(shaders_, desc,
                             shader::ShaderStageLinkRuleFor(shader::ShaderBackend::Metal), vertex,
                             pixel, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    const DeviceShaderCode* stages[] = {vertex, pixel};
    if (!MatchShaderVertexInputs(vertex->Layout(), desc.layout, error) ||
        !ResolvePipelineSlots(stages, desc.bindings, desc.drawConstantBytes, record.slots, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // PS 진단 버퍼(buffer 22)는 아직 묶지 않는다(D3D11·Vulkan과 같다).
    if (record.slots.debugBuffer) {
        auto failed = Fail("the pixel debug buffer is not available on Metal yet");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // Metal 형식에는 pixelStorage 기능이 없다(장치 pixelStores 거짓 — RenderBase 개정 93).
    if (!CheckPixelWriteTextures(caps_, record.slots, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::Unsupported);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<PipelineHandle>::Failure(reserved.Error());
    }

    record.bufferSlots = record.slots.bufferSlots;
    record.sizeIndex[0] = SizeIndexOf(vertex->Layout());
    record.sizeIndex[1] = SizeIndexOf(pixel->Layout());
    record.primitive = PrimitiveOf(desc.topology);
    record.cull = CullOf(desc.raster.cullMode);
    record.fill = desc.raster.fillMode == FillMode::Wireframe ? MTLTriangleFillModeLines
                                                              : MTLTriangleFillModeFill;
    record.depthBias = static_cast<float>(desc.raster.depthBias);
    record.depthBiasSlope = desc.raster.depthBiasSlope;
    record.depthBiasClamp = desc.raster.depthBiasClamp;
    record.depthClamp = desc.raster.depthClamp;
    record.writesDepthStencil = PipelineWritesDepthStencil(desc);
    record.sampleCount = desc.sampleCount;
    if (desc.colorTargetCount != 0) {
        record.swapFormat =
            desc.colorFormats[0] == PixelFormat::RGBA8UnormSrgb ? MTLPixelFormatBGRA8Unorm_sRGB
            : desc.colorFormats[0] == PixelFormat::RGBA8Unorm   ? MTLPixelFormatBGRA8Unorm
                                                                : MTLPixelFormatInvalid;
    }

    for (usize index = 0; index < desc.layout.streams.Size(); ++index) {
        record.strides[index] = desc.layout.streams[index].stride;
        record.streamMask |= 1u << index;
    }

    @autoreleasepool {
        NSError* failure = nil;
        id<MTLFunction> vertexFunction = LoadFunction(device_.Get(), vertex->Code(), &failure);
        if (vertexFunction == nil) {
            return FailWith<PipelineHandle>("newLibraryWithData (vertex shader)", failure);
        }

        id<MTLFunction> pixelFunction = LoadFunction(device_.Get(), pixel->Code(), &failure);
        if (pixelFunction == nil) {
            [vertexFunction release];
            return FailWith<PipelineHandle>("newLibraryWithData (pixel shader)", failure);
        }

        MTLRenderPipelineDescriptor* pipeline = [[MTLRenderPipelineDescriptor alloc] init];
        record.descriptor = ObjRef<MTLRenderPipelineDescriptor*>::Adopt(pipeline);
        [pipeline setVertexFunction:vertexFunction];
        [pipeline setFragmentFunction:pixelFunction];
        [vertexFunction release];
        [pixelFunction release];
        if (desc.layout.attributes.Size() != 0) {
            MTLVertexDescriptor* vertices = [MTLVertexDescriptor vertexDescriptor];
            for (const VertexAttribute& attribute : desc.layout.attributes) {
                MTLVertexAttributeDescriptor* element =
                    [[vertices attributes] objectAtIndexedSubscript:attribute.location];
                [element setFormat:AttributeFormat(attribute.format)];
                [element setOffset:attribute.offset];
                [element setBufferIndex:VertexBufferTop - attribute.stream];
            }

            for (usize index = 0; index < desc.layout.streams.Size(); ++index) {
                const VertexStream& stream = desc.layout.streams[index];
                MTLVertexBufferLayoutDescriptor* layout = [[vertices layouts]
                    objectAtIndexedSubscript:VertexBufferTop - static_cast<uint32>(index)];
                [layout setStride:stream.stride];
                [layout setStepFunction:stream.stepRate == VertexStepRate::Instance
                                            ? MTLVertexStepFunctionPerInstance
                                            : MTLVertexStepFunctionPerVertex];
                [layout setStepRate:1];
            }

            [pipeline setVertexDescriptor:vertices];
        }

        [pipeline setRasterSampleCount:desc.sampleCount];
        [pipeline setAlphaToCoverageEnabled:desc.alphaToCoverage ? YES : NO];
        [pipeline setInputPrimitiveTopology:TopologyClassOf(desc.topology)];
        for (uint32 index = 0; index < desc.colorTargetCount; ++index) {
            const ColorTargetBlend& blend = desc.blend[index];
            MTLRenderPipelineColorAttachmentDescriptor* color =
                [[pipeline colorAttachments] objectAtIndexedSubscript:index];
            [color setPixelFormat:PixelFormatOf(desc.colorFormats[index])];
            [color setBlendingEnabled:blend.enable ? YES : NO];
            [color setSourceRGBBlendFactor:BlendOf(blend.sourceColor)];
            [color setDestinationRGBBlendFactor:BlendOf(blend.destinationColor)];
            [color setRgbBlendOperation:BlendOperationOf(blend.colorOperation)];
            [color setSourceAlphaBlendFactor:AlphaBlendOf(blend.sourceAlpha)];
            [color setDestinationAlphaBlendFactor:AlphaBlendOf(blend.destinationAlpha)];
            [color setAlphaBlendOperation:BlendOperationOf(blend.alphaOperation)];
            [color setWriteMask:WriteMaskOf(blend.writeMask)];
        }

        if (desc.depthFormat != PixelFormat::Unknown) {
            const MTLPixelFormat depthFormat = PixelFormatOf(desc.depthFormat);
            [pipeline setDepthAttachmentPixelFormat:depthFormat];
            if (GetPixelFormatInfo(desc.depthFormat).stencilBits != 0) {
                [pipeline setStencilAttachmentPixelFormat:depthFormat];
            }
        }

        record.state = ObjRef<id<MTLRenderPipelineState>>::Adopt(
            [device_.Get() newRenderPipelineStateWithDescriptor:pipeline error:&failure]);
        // SPIR-V 셰이더는 점 기본도형용으로 점 크기를 늘 쓴다(Vulkan 규칙). Metal은 점 크기를 쓰는
        // 정점 셰이더를 점 외 topology class와 함께 받지 않으므로, 그때는 class를 정하지 않고
        // 다시 만든다(class는 layer 출력 셰이더에만 필요하다).
        if (!record.state && TopologyClassOf(desc.topology) != MTLPrimitiveTopologyClassPoint) {
            [pipeline setInputPrimitiveTopology:MTLPrimitiveTopologyClassUnspecified];
            failure = nil;
            record.state = ObjRef<id<MTLRenderPipelineState>>::Adopt(
                [device_.Get() newRenderPipelineStateWithDescriptor:pipeline error:&failure]);
        }

        if (!record.state) {
            return FailWith<PipelineHandle>("newRenderPipelineStateWithDescriptor", failure);
        }

        const DepthStencilState& state = desc.depthStencil;
        MTLDepthStencilDescriptor* depth = [[[MTLDepthStencilDescriptor alloc] init] autorelease];
        [depth setDepthCompareFunction:state.depthTest ? CompareOf(state.depthCompare)
                                                       : MTLCompareFunctionAlways];
        [depth setDepthWriteEnabled:state.depthWrite ? YES : NO];
        if (state.stencilTest) {
            [depth setFrontFaceStencil:StencilDescriptorOf(state.front, state.stencilReadMask,
                                                           state.stencilWriteMask)];
            [depth setBackFaceStencil:StencilDescriptorOf(state.back, state.stencilReadMask,
                                                          state.stencilWriteMask)];
        }

        record.depthStencil = ObjRef<id<MTLDepthStencilState>>::Adopt(
            [device_.Get() newDepthStencilStateWithDescriptor:depth]);
        if (!record.depthStencil) {
            return FailWith<PipelineHandle>("newDepthStencilStateWithDescriptor");
        }
    }

    auto added = pipelines_.TryAdd(Move(record));
    if (!added) {
        return Result<PipelineHandle>::Failure(added.Error());
    }

    return Result<PipelineHandle>::Success(PipelineHandle{added.Value()});
}

Result<PipelineHandle>
MetalDevice::CreateComputePipeline(const ComputePipelineDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    PipelineCompileCall call(compiles_, desc.compile, allocator_);
    if (!ValidateComputePipelineDesc(desc)) {
        auto failed = Fail("compute pipeline needs valid drawConstantBytes");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    char error[PipelineSlotErrorBytes] = {};
    const DeviceShaderCode* shader = nullptr;
    PipelineRecord record;
    record.drawConstantBytes = desc.drawConstantBytes;
    if (!FindComputeShader(shaders_, desc, shader, error) ||
        !ResolvePipelineSlots(Span<const DeviceShaderCode* const>(&shader, 1), desc.bindings,
                              desc.drawConstantBytes, record.slots, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (record.slots.debugBuffer) {
        auto failed = Fail("the pixel debug buffer is not available on Metal yet");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<PipelineHandle>::Failure(reserved.Error());
    }

    record.compute = true;
    record.bufferSlots = record.slots.bufferSlots;
    record.writeSlots = record.slots.writeSlots;
    record.writeTextures = record.slots.writeTextures;
    record.sizeIndex[ConstantBufferStageIndex(ShaderStage::Compute)] =
        SizeIndexOf(shader->Layout());
    @autoreleasepool {
        NSError* failure = nil;
        shader::ShaderMetalCodeHeader header;
        id<MTLFunction> function = LoadFunction(device_.Get(), shader->Code(), &failure, &header);
        if (function == nil) {
            return FailWith<PipelineHandle>("compute shader library", failure);
        }

        const uint32* size = header.threadGroupSize;
        const uint64 threads = static_cast<uint64>(size[0]) * size[1] * size[2];
        if (threads == 0 || threads > caps_.limits.computeGroupInvocations) {
            [function release];
            auto failed = Fail("compute shader thread group size is missing or above the limit");
            (void)failed;
            return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
        }

        record.threads = MTLSizeMake(size[0], size[1], size[2]);
        record.computeState = ObjRef<id<MTLComputePipelineState>>::Adopt(
            [device_.Get() newComputePipelineStateWithFunction:function error:&failure]);
        [function release];
        if (!record.computeState) {
            return FailWith<PipelineHandle>("newComputePipelineStateWithFunction", failure);
        }

        if (threads > [record.computeState.Get() maxTotalThreadsPerThreadgroup]) {
            auto failed = Fail("compute shader thread group is larger than the pipeline allows");
            (void)failed;
            return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto added = pipelines_.TryAdd(Move(record));
    if (!added) {
        return Result<PipelineHandle>::Failure(added.Error());
    }

    return Result<PipelineHandle>::Success(PipelineHandle{added.Value()});
}

id<MTLRenderPipelineState> MetalDevice::PipelineStateFor(PipelineRecord& pipeline) noexcept {
    if (!target_.swapChain || pipeline.swapFormat == MTLPixelFormatInvalid) {
        return pipeline.state.Get();
    }

    if (!pipeline.swapState) {
        @autoreleasepool {
            MTLRenderPipelineDescriptor* variant = [[pipeline.descriptor.Get() copy] autorelease];
            [[[variant colorAttachments] objectAtIndexedSubscript:0]
                setPixelFormat:pipeline.swapFormat];
            NSError* failure = nil;
            pipeline.swapState = ObjRef<id<MTLRenderPipelineState>>::Adopt(
                [device_.Get() newRenderPipelineStateWithDescriptor:variant error:&failure]);
            if (!pipeline.swapState) {
                auto failed =
                    Fail("newRenderPipelineStateWithDescriptor (swap chain variant)", failure);
                (void)failed;
                return nil;
            }
        }
    }

    return pipeline.swapState.Get();
}

Result<id<MTLSamplerState>> MetalDevice::SamplerFor(const SamplerDesc& requested) noexcept {
    // 0(장치 기본)·비이방성 배율을 풀어 캐시 키로 쓴다(Renderer 33.2절 — 0과 명시 N이 같은 객체).
    const SamplerDesc desc = ResolveSamplerDesc(
        requested, ClampDeviceMaxAnisotropy(defaultMaxAnisotropy_, caps_.limits.samplerAnisotropy));
    ROCKS_ASSERT(desc.maxAnisotropy >= MinMaxAnisotropy);
    for (uint32 index = 0; index < samplerCount_; ++index) {
        if (samplers_[index].desc == desc) {
            return Result<id<MTLSamplerState>>::Success(samplers_[index].state.Get());
        }
    }

    if (samplerCount_ >= SamplerCapacity) {
        auto failed = Fail("sampler cache is full");
        (void)failed;
        return Result<id<MTLSamplerState>>::Failure(ErrorCode::CapacityExceeded);
    }

    SamplerEntry& entry = samplers_[samplerCount_];
    @autoreleasepool {
        MTLSamplerDescriptor* sampler = [[[MTLSamplerDescriptor alloc] init] autorelease];
        const bool linear = desc.filter != Filter::Point;
        const bool linearMip =
            desc.filter == Filter::Trilinear || desc.filter == Filter::AnisotropicLinear;
        [sampler
            setMinFilter:linear ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest];
        [sampler
            setMagFilter:linear ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest];
        [sampler setMipFilter:linearMip ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNearest];
        [sampler setMaxAnisotropy:IsAnisotropicFilter(desc.filter) ? desc.maxAnisotropy : 1u];
        [sampler setSAddressMode:AddressOf(desc.addressU)];
        [sampler setTAddressMode:AddressOf(desc.addressV)];
        [sampler setRAddressMode:AddressOf(desc.addressW)];
        [sampler setBorderColor:BorderOf(desc.borderColor)];
        [sampler setLodMinClamp:0.0f];
        [sampler setLodMaxClamp:NumericLimits<float>::Max()];
        if (desc.comparison) {
            [sampler setCompareFunction:CompareOf(desc.compare)];
        }

        entry.state = ObjRef<id<MTLSamplerState>>::Adopt(
            [device_.Get() newSamplerStateWithDescriptor:sampler]);
    }

    if (!entry.state) {
        return FailWith<id<MTLSamplerState>>("newSamplerStateWithDescriptor");
    }

    entry.desc = desc;
    ++samplerCount_;
    return Result<id<MTLSamplerState>>::Success(entry.state.Get());
}

void MetalDevice::Retire(BufferHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    BufferRecord* record = buffers_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    DeferCounted(Move(record->counted), Move(record->buffer));
    auto removed = buffers_.TryRemove(handle.slot);
    (void)removed;
}

void MetalDevice::Retire(BufferViewHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    BufferViewRecord* record = bufferViews_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    Defer(Move(record->buffer), Move(record->texture));
    auto removed = bufferViews_.TryRemove(handle.slot);
    (void)removed;
}

void MetalDevice::Retire(TextureHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr || substitutes_.Contains(handle)) {
        return;
    }

    DeferCounted(Move(record->counted), Move(record->texture), Move(record->sampleView));
    auto removed = textures_.TryRemove(handle.slot);
    (void)removed;
}

void MetalDevice::Retire(PipelineHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    PipelineRecord* record = pipelines_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    if (record->compute) {
        Defer(Move(record->computeState));
    } else {
        Defer(Move(record->state), Move(record->swapState), Move(record->depthStencil),
              Move(record->descriptor));
    }

    auto removed = pipelines_.TryRemove(handle.slot);
    (void)removed;
}

void MetalDevice::Retire(SwapChainHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    // drawable과 layer는 마지막으로 쓴 프레임이 끝난 뒤 놓는다. view는 GPU가 쓰지 않으므로 지금
    // 메인 스레드에서 놓는다(회수 목록은 소유 스레드에서 비워져 view가 그 스레드에서 해제될 수
    // 있다).
    if (NSObject* view = record->view.Detach(); view != nil) {
        platform::RunOnMainThread(&ReleaseViewOnMainThread, view);
    }

    Defer(Move(record->rawView), Move(record->drawable), Move(record->layer));
    auto removed = swapChains_.TryRemove(handle.slot);
    (void)removed;
}

Result<TextureSubresources>
MetalDevice::GetTextureSubresources(TextureHandle texture) const noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<TextureSubresources>::Failure(ErrorCode::StaleHandle);
    }

    return Result<TextureSubresources>::Success(
        TextureSubresources{record->mipLevels, record->slices, record->width, record->height});
}

Result<TextureViewInfo> MetalDevice::GetTextureViewInfo(TextureHandle texture) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<TextureViewInfo>::Failure(ErrorCode::StaleHandle);
    }

    TextureViewInfo info;
    info.dimension = record->dimension;
    info.format = record->format;
    info.sampleCount = record->sampleCount;
    info.access = record->writable ? ViewAccess::ReadWrite : ViewAccess::Read;
    info.sampled = record->sampled;
    info.comparison = record->comparison;
    return Result<TextureViewInfo>::Success(info);
}

Result<BufferViewInfo> MetalDevice::GetBufferViewInfo(BufferViewHandle view) noexcept {
    platform::LockGuard lock(gate_);
    const BufferViewRecord* record = bufferViews_.Find(view.slot);
    if (record == nullptr) {
        return Result<BufferViewInfo>::Failure(ErrorCode::StaleHandle);
    }

    return Result<BufferViewInfo>::Success(
        BufferViewInfo{record->kind, record->access, record->shaderType, record->stride});
}

// --- 상수 버퍼(RenderBase 9.11절) ---

Result<ConstantBufferHandle>
MetalDevice::CreateConstantBuffer(ConstantBufferLifetime lifetime,
                                  Span<const uint8> contents) noexcept {
    platform::LockGuard lock(gate_);
    if ((lifetime != ConstantBufferLifetime::SingleFrame &&
         lifetime != ConstantBufferLifetime::MultiFrame) ||
        !IsValidConstantBufferBytes(contents.Size())) {
        auto failed =
            Fail("constant buffer contents must be 16-byte multiples of 16 to 65536 bytes");
        (void)failed;
        return Result<ConstantBufferHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<ConstantBufferHandle>::Failure(reserved.Error());
    }

    ConstantBufferRecord record;
    record.lifetime = lifetime;
    record.bytes = static_cast<uint32>(contents.Size());
    record.buffer = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithBytes:contents.Data()
                    length:contents.Size()
                   options:MTLResourceStorageModeShared]);
    if (!record.buffer) {
        return FailWith<ConstantBufferHandle>("newBufferWithBytes (constant buffer)");
    }

    auto added = constantBuffers_.TryAdd(Move(record));
    if (!added) {
        return Result<ConstantBufferHandle>::Failure(added.Error());
    }

    return Result<ConstantBufferHandle>::Success(ConstantBufferHandle{added.Value()});
}

// 갱신은 늘 새 버퍼로 옮긴다(rename). 기록한 그리기는 옛 버퍼를 쥐고 그 뒤 그리기는 새 내용을 본다.
// 옛 버퍼는 지금까지의 제출(기록 중이면 이 기록)이 끝난 뒤 놓는다.
Result<void> MetalDevice::UpdateConstantBuffer(ConstantBufferHandle buffer,
                                               Span<const uint8> contents) noexcept {
    platform::LockGuard lock(gate_);
    ConstantBufferRecord* record = constantBuffers_.Find(buffer.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->lifetime != ConstantBufferLifetime::MultiFrame ||
        contents.Size() != record->bytes) {
        auto failed = Fail("only MultiFrame constant buffers can be updated, with their size");
        (void)failed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    auto renamed = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithBytes:contents.Data()
                    length:contents.Size()
                   options:MTLResourceStorageModeShared]);
    if (!renamed) {
        return Fail("newBufferWithBytes (renamed constant buffer)");
    }

    Defer(Move(record->buffer));
    record->buffer = Move(renamed);
    return Result<void>::Success();
}

void MetalDevice::Retire(ConstantBufferHandle buffer) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    ConstantBufferRecord* record = constantBuffers_.Find(buffer.slot);
    if (record == nullptr) {
        return;
    }

    Defer(Move(record->buffer));
    auto removed = constantBuffers_.TryRemove(buffer.slot);
    (void)removed;
}

} // namespace rocks::graphics::metal
