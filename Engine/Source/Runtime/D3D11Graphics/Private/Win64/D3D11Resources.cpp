#include "D3D11DeviceImpl.h"

#include <Core/Assert.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <d3d11shader.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::graphics::d3d11 {

Result<SwapChainHandle> D3D11Device::CreateSwapChain(const SwapChainDesc& desc) noexcept {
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

    DXGI_SWAP_CHAIN_DESC1 swapDesc = {};
    swapDesc.Width = desc.width;
    swapDesc.Height = desc.height;
    swapDesc.Format = MappingOf(SwapChainBufferFormat(desc.colorSpace)).rtv;
    swapDesc.SampleDesc.Count = 1;
    swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapDesc.BufferCount = desc.bufferCount;
    swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    const HWND window = static_cast<HWND>(desc.surface.window);
    SwapChainRecord record;
    const HRESULT created = factory_->CreateSwapChainForHwnd(
        device_.Get(), window, &swapDesc, nullptr, nullptr, record.swapChain.Out());
    if (FAILED(created)) {
        return FailWith<SwapChainHandle>("CreateSwapChainForHwnd", created);
    }

    factory_->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    record.width = desc.width;
    record.height = desc.height;
    record.vsync = desc.vsync;
    record.bufferCount = desc.bufferCount;
    auto colored = ApplySwapChainColorSpace(record, desc.colorSpace);
    if (!colored) {
        return Result<SwapChainHandle>::Failure(colored.Error());
    }

    record.colorSpace = desc.colorSpace;
    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<SwapChainHandle>::Failure(reserved.Error());
    }

    auto view = CreateSwapChainView(record);
    if (!view) {
        return Result<SwapChainHandle>::Failure(view.Error());
    }

    auto added = swapChains_.TryAdd(Move(record));
    if (!added) {
        return Result<SwapChainHandle>::Failure(added.Error());
    }

    return Result<SwapChainHandle>::Success(SwapChainHandle{added.Value()});
}

Result<void> D3D11Device::ResizeSwapChain(SwapChainHandle handle, uint32 width,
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

    // 버퍼를 참조하는 모든 GPU 작업이 끝난 뒤 버퍼를 놓고 크기를 바꾼다.
    auto idle = WaitIdleLocked();
    record = swapChains_.Find(handle.slot);
    if (!idle) {
        return idle;
    }

    return RebuildSwapChain(*record, width, height, record->colorSpace);
}

Result<void> D3D11Device::RebuildSwapChain(SwapChainRecord& record, uint32 width, uint32 height,
                                           SwapChainColorSpace colorSpace) noexcept {
    record.rtv.Reset();
    record.rawRtv.Reset();
    record.buffer.Reset();
    // ResizeBuffers는 버퍼 참조가 모두 풀려야 한다. immediate context에 남은 묶음도 푼다.
    immediate_->ClearState();
    immediate_->Flush();
    // 이 시점부터 버퍼가 없으므로 성공할 때까지 그리기를 막는다. 그리는 중인 프레임도 버린다.
    record.broken = true;
    record.frameOpen = false;
    const HRESULT resized = record.swapChain->ResizeBuffers(
        record.bufferCount, width, height, MappingOf(SwapChainBufferFormat(colorSpace)).rtv, 0);
    if (FAILED(resized)) {
        return Fail("IDXGISwapChain::ResizeBuffers", resized);
    }

    auto colored = ApplySwapChainColorSpace(record, colorSpace);
    if (!colored) {
        return colored;
    }

    const SwapChainColorSpace previous = record.colorSpace;
    record.colorSpace = colorSpace;
    auto view = CreateSwapChainView(record);
    if (!view) {
        record.colorSpace = previous;
        return view;
    }

    record.width = width;
    record.height = height;
    record.broken = false;
    return Result<void>::Success();
}

Result<void> D3D11Device::ApplySwapChainColorSpace(SwapChainRecord& record,
                                                   SwapChainColorSpace colorSpace) noexcept {
    if (colorSpace == SwapChainColorSpace::Srgb && !record.colorSpaceSet) {
        return Result<void>::Success();
    }

    record.colorSpaceSet = true;
    auto applied = dxgi::ApplyColorSpace(record.swapChain.Get(), colorSpace);
    if (!applied) {
        auto assigned = lastError_.TryAssign(
            StringView("the window does not accept the swap chain color space"));
        (void)assigned;
    }

    return applied;
}

Result<void> D3D11Device::SetSwapChainColorSpace(SwapChainHandle handle,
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

    auto idle = WaitIdleLocked();
    record = swapChains_.Find(handle.slot);
    if (!idle) {
        return idle;
    }

    auto changed = RebuildSwapChain(*record, record->width, record->height, colorSpace);
    if (!changed) {
        // 되돌리지 못하면 broken이 남아 다음 ResizeSwapChain이 다시 만든다.
        auto restored =
            RebuildSwapChain(*record, record->width, record->height, record->colorSpace);
        (void)restored;
    }

    return changed;
}

Result<SwapChainDisplay> D3D11Device::QuerySwapChainDisplay(SwapChainHandle handle) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<SwapChainDisplay>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    const SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::StaleHandle);
    }

    return displays_.Query(record->swapChain.Get());
}

Result<void> D3D11Device::CreateSwapChainView(SwapChainRecord& record) noexcept {
    // flip model에서 D3D11 runtime은 버퍼 0이 언제나 지금의 백버퍼를 가리키게 돌린다.
    HRESULT result = record.swapChain->GetBuffer(0, IID_PPV_ARGS(record.buffer.Out()));
    if (FAILED(result)) {
        return Fail("IDXGISwapChain::GetBuffer", result);
    }

    D3D11_RENDER_TARGET_VIEW_DESC view = {};
    // flip model 버퍼는 _SRGB 형식을 쓸 수 없다. Srgb는 sRGB view가 쓸 때 부호화한다.
    view.Format = MappingOf(SwapChainFormat(record.colorSpace)).rtv;
    view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    result = device_->CreateRenderTargetView(record.buffer.Get(), &view, record.rtv.Out());
    if (FAILED(result)) {
        record.buffer.Reset();
        return Fail("CreateRenderTargetView (swap chain)", result);
    }

    // 이미 부호화된 값을 그대로 쓰는 view다(SwapChainEncoding::Raw).
    view.Format = MappingOf(SwapChainBufferFormat(record.colorSpace)).rtv;
    result = device_->CreateRenderTargetView(record.buffer.Get(), &view, record.rawRtv.Out());
    if (FAILED(result)) {
        record.rtv.Reset();
        record.buffer.Reset();
        return Fail("CreateRenderTargetView (raw swap chain)", result);
    }

    return Result<void>::Success();
}

// 다른 스레드에서도 부를 수 있다(concurrentResourceCreation). 초기 데이터는 생성 호출이 올린다.
Result<BufferHandle> D3D11Device::CreateBuffer(const BufferDesc& desc,
                                               Span<const uint8> initial) noexcept {
    auto valid = ValidateBufferDesc(desc);
    if (valid && HasAnyBufferUsage(desc.usage, BufferUsage::AccelerationStructure)) {
        return Result<BufferHandle>::Failure(ErrorCode::Unsupported);
    }

    if (!valid || initial.Size() != desc.size) {
        return Result<BufferHandle>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard lock(gate_);
    if (desc.size > caps_.limits.bufferBytes) {
        auto assigned =
            lastError_.TryAssign(StringView("buffer size exceeds the device limit (bufferBytes)"));
        (void)assigned;
        return Result<BufferHandle>::Failure(ErrorCode::Unsupported);
    }

    // 용도 비트를 bind·misc flag로 옮긴다(UE D3D11Buffer.cpp:38–83과 같은 대응).
    D3D11_BUFFER_DESC bufferDesc = {};
    bufferDesc.ByteWidth = static_cast<UINT>(desc.size);
    bufferDesc.Usage = D3D11_USAGE_DEFAULT;
    const BufferUsage usage = desc.usage;
    bufferDesc.BindFlags =
        (HasAnyBufferUsage(usage, BufferUsage::Vertex) ? D3D11_BIND_VERTEX_BUFFER : 0u) |
        (HasAnyBufferUsage(usage, BufferUsage::Index) ? D3D11_BIND_INDEX_BUFFER : 0u) |
        (HasAnyBufferUsage(usage, BufferUsage::Constant) ? D3D11_BIND_CONSTANT_BUFFER : 0u) |
        (HasAnyBufferUsage(usage, BufferUsage::ShaderRead) ? D3D11_BIND_SHADER_RESOURCE : 0u) |
        (HasAnyBufferUsage(usage, BufferUsage::ShaderWrite) ? D3D11_BIND_UNORDERED_ACCESS : 0u);
    bufferDesc.MiscFlags =
        (HasAnyBufferUsage(usage, BufferUsage::Raw) ? D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS
                                                    : 0u) |
        (HasAnyBufferUsage(usage, BufferUsage::Structured) ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED
                                                           : 0u) |
        (HasAnyBufferUsage(usage, BufferUsage::Indirect) ? D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS
                                                         : 0u);
    bufferDesc.StructureByteStride = desc.stride;
    D3D11_SUBRESOURCE_DATA data = {};
    data.pSysMem = initial.Data();
    BufferRecord record;
    record.size = desc.size;
    record.desc = desc;
    const HRESULT created = device_->CreateBuffer(&bufferDesc, &data, record.buffer.Out());
    if (FAILED(created)) {
        return FailWith<BufferHandle>("ID3D11Device::CreateBuffer", created);
    }

    record.counted = CountedDeviceMemory(memoryCounter_, desc.size, false);

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<BufferHandle>::Failure(reserved.Error());
    }

    auto added = buffers_.TryAdd(Move(record));
    if (!added) {
        return Result<BufferHandle>::Failure(added.Error());
    }

    return Result<BufferHandle>::Success(BufferHandle{added.Value()});
}

// D3D11은 읽기 전용 버퍼를 0으로 채우는 명령이 없고, 초기 데이터 없이 만든 내용은 정해져 있지 않다.
Result<BufferHandle> D3D11Device::CreateZeroedBuffer(const BufferDesc& desc) noexcept {
    if (HasAnyBufferUsage(desc.usage, BufferUsage::AccelerationStructure)) {
        return Result<BufferHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 원소는 0이다. 장치 한도보다 큰 메모리는 잡지 않는다(오류는 CreateBuffer가 낸다).
    Array<uint8> zeros(allocator_);
    if (desc.size <= caps_.limits.bufferBytes) {
        if (auto sized = zeros.TryResize(static_cast<usize>(desc.size)); !sized) {
            return Result<BufferHandle>::Failure(sized.Error());
        }
    }

    return CreateBuffer(desc, zeros.View());
}

// 다른 스레드에서도 부를 수 있다(concurrentResourceCreation). 초기 픽셀은 생성 호출이 올린다.
Result<TextureHandle> D3D11Device::CreateTexture(const TextureDesc& desc,
                                                 Span<const uint8> pixels) noexcept {
    // 형식·용도·차원 지원은 장치 능력으로 판정한다(다른 형식으로 대신하지 않는다,
    // Docs/Design/PixelFormat 8.3절). 크기 검사보다 먼저 본다.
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
        auto failed = Fail("MSAA sample count is not supported for this format by the D3D11 "
                           "device");
        (void)failed;
        return Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    // view swizzle은 D3D11에 없다(셰이더 쪽 대체 같은 우회는 하지 않는다, AssetSystem A0-G).
    if (!desc.swizzle.IsIdentity() || !CheckTextureLimits(caps_, desc)) {
        platform::LockGuard lock(gate_);
        auto failed = Fail(!desc.swizzle.IsIdentity()
                               ? "D3D11 has no texture view swizzle"
                               : "texture size, slice count or dimension exceeds the D3D11 device "
                                 "limits");
        (void)failed;
        return Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    const bool renderTarget = HasTextureUsage(desc.usage, TextureUsage::RenderTarget);
    const bool depthTarget = HasTextureUsage(desc.usage, TextureUsage::DepthStencil);
    const bool storage = HasTextureUsage(desc.usage, TextureUsage::Storage);
    // 초기 픽셀이 없는 텍스처다(업로드하지 않는다).
    const bool empty = TextureStartsEmpty(desc);
    const PixelFormatInfo& info = GetPixelFormatInfo(desc.format);
    const bool depth =
        info.kind == PixelFormatKind::Depth || info.kind == PixelFormatKind::DepthStencil;
    const uint64 size = TextureDataBytes(desc);
    // BC는 최상위 크기가 블록 배수여야 한다(PixelFormatInfo::topLevelBlockAligned).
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

    const FormatMapping mapping = MappingOf(desc.format);
    const bool sampled = HasPixelFormatCaps(FormatCaps(desc.format), PixelFormatCaps::Sampled);
    TextureRecord record;
    record.dimension = desc.dimension;
    record.width = desc.width;
    record.height = desc.height;
    record.depth = desc.depth;
    record.mipLevels = desc.mipLevels;
    record.slices = TextureSliceCount(desc);
    record.format = desc.format;
    record.renderTarget = renderTarget;
    record.depthTarget = depthTarget;
    record.usage = desc.usage;
    record.sampleCount = desc.sampleCount;
    record.sampler = sampler.Value();
    record.requestedSampler = desc.sampler;
    record.comparison = desc.sampler.comparison;
    // 깊이 형식은 늘 DEPTH_STENCIL bind로 만든다(typeless 깊이 자원의 DSV 조건).
    const UINT bindFlags = (sampled ? static_cast<UINT>(D3D11_BIND_SHADER_RESOURCE) : 0u) |
                           (renderTarget ? static_cast<UINT>(D3D11_BIND_RENDER_TARGET) : 0u) |
                           (depth ? static_cast<UINT>(D3D11_BIND_DEPTH_STENCIL) : 0u) |
                           (storage ? static_cast<UINT>(D3D11_BIND_UNORDERED_ACCESS) : 0u);
    // 색·블록 압축 형식은 초기 데이터로 바로 만든다(빈틈 없는 행, 블록 형식은 블록 행).
    // subresource 배열은 D3D11 순서(slice 바깥, mip 안쪽)이고 원본은 mip 우선(TextureDesc 배치)이라
    // offset을 slice마다 따로 센다. 깊이·스텐실·비디오는 D3D11 배치가 달라 만든 뒤 staging 복사로
    // 올린다.
    const bool direct =
        info.kind == PixelFormatKind::Color || info.kind == PixelFormatKind::Compressed;
    const bool initial = !empty && direct;
    Array<D3D11_SUBRESOURCE_DATA> subresources(allocator_);
    if (initial && !subresources.TryResize(static_cast<usize>(record.mipLevels) * record.slices)) {
        return Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
    }

    usize offset = 0;
    for (uint32 level = 0; initial && level < desc.mipLevels; ++level) {
        const usize rowBytes =
            static_cast<usize>(PixelFormatRowBytes(desc.format, MipExtent(desc.width, level)));
        const usize image =
            rowBytes * PixelFormatBlockRows(desc.format, MipExtent(desc.height, level));
        const uint32 depthSlices = MipDepth(record, level);
        for (uint32 slice = 0; slice < record.slices; ++slice) {
            D3D11_SUBRESOURCE_DATA& data =
                subresources[D3D11CalcSubresource(level, slice, record.mipLevels)];
            data.pSysMem = pixels.Data() + offset;
            data.SysMemPitch = static_cast<UINT>(rowBytes);
            data.SysMemSlicePitch = static_cast<UINT>(image);
            offset += image * depthSlices;
        }
    }

    HRESULT result = S_OK;
    if (desc.dimension == TextureDimension::Texture3D) {
        D3D11_TEXTURE3D_DESC textureDesc = {};
        textureDesc.Width = desc.width;
        textureDesc.Height = desc.height;
        textureDesc.Depth = desc.depth;
        textureDesc.MipLevels = desc.mipLevels;
        textureDesc.Format = mapping.resource;
        textureDesc.Usage = D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = bindFlags;
        ComRef<ID3D11Texture3D> created;
        result = device_->CreateTexture3D(&textureDesc, initial ? subresources.Data() : nullptr,
                                          created.Out());
        record.texture.Attach(created.Detach());
    } else {
        // cube·배열은 2D 배열 자원이다(cube 면은 UE·D3D 순서대로 slice 0–5, TEXTURECUBE flag).
        D3D11_TEXTURE2D_DESC textureDesc = {};
        textureDesc.Width = desc.width;
        textureDesc.Height = desc.height;
        textureDesc.MipLevels = desc.mipLevels;
        textureDesc.ArraySize = record.slices;
        textureDesc.Format = mapping.resource;
        textureDesc.SampleDesc.Count = desc.sampleCount;
        textureDesc.Usage = D3D11_USAGE_DEFAULT;
        textureDesc.BindFlags = bindFlags;
        textureDesc.MiscFlags = IsCubeDimension(desc.dimension)
                                    ? static_cast<UINT>(D3D11_RESOURCE_MISC_TEXTURECUBE)
                                    : 0u;
        ComRef<ID3D11Texture2D> created;
        result = device_->CreateTexture2D(&textureDesc, initial ? subresources.Data() : nullptr,
                                          created.Out());
        record.texture.Attach(created.Detach());
    }

    if (FAILED(result)) {
        return FailWith<TextureHandle>(desc.dimension == TextureDimension::Texture3D
                                           ? "ID3D11Device::CreateTexture3D"
                                           : "ID3D11Device::CreateTexture2D",
                                       result);
    }

    record.counted = CountedDeviceMemory(memoryCounter_, size * desc.sampleCount, desc.isStreamed);

    if (sampled) {
        result = CreatePlaneView(record, mapping.srv, 0, {0, record.mipLevels, 0, record.slices},
                                 info.kind == PixelFormatKind::Planar, record.srv);
        if (FAILED(result)) {
            return FailWith<TextureHandle>("CreateShaderResourceView", result);
        }
    }

    if (renderTarget) {
        result = CreateAttachmentView(record, 0, 0, record.rtv);
        if (FAILED(result)) {
            return FailWith<TextureHandle>("CreateRenderTargetView", result);
        }
    }

    if (depthTarget) {
        result = CreateAttachmentView(record, 0, 0, false, record.dsv);
        if (FAILED(result)) {
            return FailWith<TextureHandle>("CreateDepthStencilView", result);
        }

        result = CreateAttachmentView(record, 0, 0, true, record.readOnlyDsv);
        if (FAILED(result)) {
            return FailWith<TextureHandle>("CreateDepthStencilView (read-only)", result);
        }
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<TextureHandle>::Failure(reserved.Error());
    }

    if (!empty && !direct) {
        offset = 0;
        for (uint32 level = 0; level < desc.mipLevels; ++level) {
            auto uploaded = RecordStagedUpload(record, level, pixels.Data() + offset);
            if (!uploaded) {
                return Result<TextureHandle>::Failure(uploaded.Error());
            }

            offset += static_cast<usize>(MipBytes(record, level));
        }
    }

    auto added = textures_.TryAdd(Move(record));
    if (!added) {
        return Result<TextureHandle>::Failure(added.Error());
    }

    return Result<TextureHandle>::Success(TextureHandle{added.Value()});
}

HRESULT D3D11Device::CreateAttachmentView(const TextureRecord& record, uint32 mipLevel,
                                          uint32 slice, ComRef<ID3D11RenderTargetView>& out,
                                          uint32 sliceCount) noexcept {
    D3D11_RENDER_TARGET_VIEW_DESC view = {};
    view.Format = MappingOf(record.format).rtv;
    if (record.sampleCount > 1 && record.dimension == TextureDimension::Texture2DArray) {
        // MSAA 배열의 층 하나다(텍스처 GX2 나머지 C부).
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY;
        view.Texture2DMSArray.FirstArraySlice = slice;
        view.Texture2DMSArray.ArraySize = sliceCount;
    } else if (record.sampleCount > 1) {
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;
    } else if (record.dimension == TextureDimension::Texture3D) {
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE3D;
        view.Texture3D.MipSlice = mipLevel;
        view.Texture3D.FirstWSlice = slice;
        view.Texture3D.WSize = sliceCount;
    } else if (record.dimension == TextureDimension::Texture2D) {
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipSlice = mipLevel;
    } else {
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipSlice = mipLevel;
        view.Texture2DArray.FirstArraySlice = slice;
        view.Texture2DArray.ArraySize = sliceCount;
    }

    return device_->CreateRenderTargetView(record.texture.Get(), &view, out.Out());
}

HRESULT D3D11Device::CreateAttachmentView(const TextureRecord& record, uint32 mipLevel,
                                          uint32 slice, bool readOnly,
                                          ComRef<ID3D11DepthStencilView>& out) noexcept {
    D3D11_DEPTH_STENCIL_VIEW_DESC view = {};
    view.Format = MappingOf(record.format).dsv;
    if (record.sampleCount > 1 && record.dimension == TextureDimension::Texture2DArray) {
        view.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY;
        view.Texture2DMSArray.FirstArraySlice = slice;
        view.Texture2DMSArray.ArraySize = 1;
    } else if (record.sampleCount > 1) {
        view.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
    } else if (record.dimension == TextureDimension::Texture2D) {
        view.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipSlice = mipLevel;
    } else {
        view.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipSlice = mipLevel;
        view.Texture2DArray.FirstArraySlice = slice;
        view.Texture2DArray.ArraySize = 1;
    }

    if (readOnly) {
        view.Flags = D3D11_DSV_READ_ONLY_DEPTH;
        if (GetPixelFormatInfo(record.format).stencilBits != 0) {
            view.Flags |= D3D11_DSV_READ_ONLY_STENCIL;
        }
    }

    return device_->CreateDepthStencilView(record.texture.Get(), &view, out.Out());
}

HRESULT D3D11Device::CreatePlaneView(const TextureRecord& record, DXGI_FORMAT format, uint32 plane,
                                     const ResolvedSubresourceRange& range, bool planar,
                                     ComRef<ID3D11ShaderResourceView>& out) noexcept {
    const uint32 mipLevels = range.mipCount;
    if (planar) {
        // 다중 plane 비디오 형식은 2D만이다(ValidateTextureDesc).
        D3D11_SHADER_RESOURCE_VIEW_DESC1 view = {};
        view.Format = format;
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MostDetailedMip = range.firstMip;
        view.Texture2D.MipLevels = mipLevels;
        view.Texture2D.PlaneSlice = plane;
        ID3D11ShaderResourceView1* created = nullptr;
        const HRESULT result =
            device_->CreateShaderResourceView1(record.texture.Get(), &view, &created);
        if (SUCCEEDED(result)) {
            out.Attach(created);
        }

        return result;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC view = {};
    view.Format = format;
    switch (record.dimension) {
    case TextureDimension::Texture2D:
        if (record.sampleCount > 1) {
            // MSAA는 표본 번호 읽기(Texture2DMS)다.
            view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
            break;
        }

        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MostDetailedMip = range.firstMip;
        view.Texture2D.MipLevels = mipLevels;
        break;
    case TextureDimension::Texture2DArray:
        if (record.sampleCount > 1) {
            // MSAA 배열은 표본 번호 읽기(Texture2DMSArray)다.
            view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMSARRAY;
            view.Texture2DMSArray.FirstArraySlice = range.firstSlice;
            view.Texture2DMSArray.ArraySize = range.sliceCount;
            break;
        }

        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MostDetailedMip = range.firstMip;
        view.Texture2DArray.MipLevels = mipLevels;
        view.Texture2DArray.FirstArraySlice = range.firstSlice;
        view.Texture2DArray.ArraySize = range.sliceCount;
        break;
    case TextureDimension::Texture3D:
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
        view.Texture3D.MostDetailedMip = range.firstMip;
        view.Texture3D.MipLevels = mipLevels;
        break;
    case TextureDimension::TextureCube:
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
        view.TextureCube.MostDetailedMip = range.firstMip;
        view.TextureCube.MipLevels = mipLevels;
        break;
    case TextureDimension::TextureCubeArray:
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
        view.TextureCubeArray.MostDetailedMip = range.firstMip;
        view.TextureCubeArray.MipLevels = mipLevels;
        view.TextureCubeArray.First2DArrayFace = range.firstSlice;
        view.TextureCubeArray.NumCubes = range.sliceCount / CubeFaceCount;
        break;
    }

    return device_->CreateShaderResourceView(record.texture.Get(), &view, out.Out());
}

PixelFormatCaps D3D11Device::FormatCaps(PixelFormat format) const noexcept {
    const uint32 number = PixelFormatNumber(format);
    return number <= MaxPixelFormatNumber ? formatCaps_[number] : PixelFormatCaps::None;
}

// 스레드 안전(장치 생성 뒤 바뀌지 않는다).
PixelFormatCaps D3D11Device::GetPixelFormatCaps(PixelFormat format) const noexcept {
    return FormatCaps(format);
}

// 원 텍스처의 자원을 공유하는 SRV view다(Docs/Design/PixelFormat 9–11절). 다른 스레드에서도 부를 수
// 있다.
Result<TextureHandle> D3D11Device::CreateTextureView(TextureHandle texture,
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

    if (!desc.swizzle.IsIdentity()) {
        auto failed = Fail("D3D11 has no texture view swizzle");
        (void)failed;
        return Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    }

    if (desc.access == ViewAccess::ReadWrite) {
        return CreateWritableTextureView(texture, *source, resolved.Value(), range.Value(),
                                         TextureViewDimensionOf(source->dimension, desc));
    }

    // sRGB 짝 view는 짝 형식이, plane view는 원 형식이 샘플 가능해야 한다.
    const bool planes = PixelFormatPlaneCount(source->format) == 2;
    const PixelFormat sampledFormat = planes ? source->format : resolved.Value();
    const DXGI_FORMAT srvFormat = ViewSrvFormat(source->format, desc.plane, resolved.Value());
    if (!HasPixelFormatCaps(FormatCaps(sampledFormat), PixelFormatCaps::Sampled) ||
        srvFormat == DXGI_FORMAT_UNKNOWN) {
        return UnsupportedFormat<TextureHandle>(resolved.Value());
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<TextureHandle>::Failure(reserved.Error());
    }

    const PixelFormatPlane& layout = GetPixelFormatInfo(source->format).planes[desc.plane];
    TextureRecord record;
    // view는 원 텍스처에 참조를 하나 더 잡는다(원 텍스처를 먼저 Retire해도 자원이 산다). 차원은
    // view 차원이다(SRV ViewDimension, 텍스처 GX2 나머지 B부).
    record.texture = source->texture.Share();
    record.dimension = TextureViewDimensionOf(source->dimension, desc);
    record.width = MipExtent(source->width, layout.widthShift);
    record.height = MipExtent(source->height, layout.heightShift);
    record.depth = source->depth;
    record.mipLevels = source->mipLevels;
    record.slices = source->slices;
    record.format = resolved.Value();
    record.usage = source->usage;
    record.sampleCount = source->sampleCount;
    record.view = true;
    record.source = texture.slot;
    record.sampler = source->sampler;
    record.requestedSampler = source->requestedSampler;
    record.comparison = source->comparison;
    const HRESULT result = CreatePlaneView(
        record, srvFormat, desc.plane, range.Value(),
        GetPixelFormatInfo(source->format).kind == PixelFormatKind::Planar, record.srv);
    if (FAILED(result)) {
        return FailWith<TextureHandle>("CreateShaderResourceView (texture view)", result);
    }

    auto added = textures_.TryAdd(Move(record));
    if (!added) {
        return Result<TextureHandle>::Failure(added.Error());
    }

    return Result<TextureHandle>::Success(TextureHandle{added.Value()});
}

// Storage 텍스처 mip 하나(slice 범위)의 UAV view다(잠금 안, SetWritableTexture로 묶는다). 형식이
// StorageWrite가 아니면 Unsupported다.
Result<TextureHandle> D3D11Device::CreateWritableTextureView(TextureHandle texture,
                                                             const TextureRecord& source,
                                                             PixelFormat format,
                                                             const ResolvedSubresourceRange& range,
                                                             TextureDimension dimension) noexcept {
    const DXGI_FORMAT uavFormat = MappingOf(format).uav;
    if (!HasPixelFormatCaps(FormatCaps(format), PixelFormatCaps::StorageWrite) ||
        uavFormat == DXGI_FORMAT_UNKNOWN) {
        return UnsupportedFormat<TextureHandle>(format);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<TextureHandle>::Failure(reserved.Error());
    }

    D3D11_UNORDERED_ACCESS_VIEW_DESC view = {};
    view.Format = uavFormat;
    switch (dimension) {
    case TextureDimension::Texture3D:
        view.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE3D;
        view.Texture3D.MipSlice = range.firstMip;
        view.Texture3D.FirstWSlice = 0;
        view.Texture3D.WSize = MipExtent(source.depth, range.firstMip);
        break;
    // cube 계열의 쓰기 view는 면 단위 2D 배열이다(cube UAV가 없다, 텍스처 GX2 나머지 A부).
    case TextureDimension::Texture2DArray:
    case TextureDimension::TextureCube:
    case TextureDimension::TextureCubeArray:
        view.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipSlice = range.firstMip;
        view.Texture2DArray.FirstArraySlice = range.firstSlice;
        view.Texture2DArray.ArraySize = range.sliceCount;
        break;
    default:
        view.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipSlice = range.firstMip;
        break;
    }

    TextureRecord record;
    const HRESULT result =
        device_->CreateUnorderedAccessView(source.texture.Get(), &view, record.uav.Out());
    if (FAILED(result)) {
        return FailWith<TextureHandle>("CreateUnorderedAccessView (texture view)", result);
    }

    record.texture = source.texture.Share();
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
    record.sampler = source.sampler;
    record.requestedSampler = source.requestedSampler;
    auto added = textures_.TryAdd(Move(record));
    if (!added) {
        return Result<TextureHandle>::Failure(added.Error());
    }

    return Result<TextureHandle>::Success(TextureHandle{added.Value()});
}

// 다른 스레드에서도 부를 수 있다(concurrentResourceCreation, 내부 잠금으로 직렬화한다).
Result<ShaderHandle> D3D11Device::CreateShader(const ShaderCodeDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    PipelineCompileCall call(compiles_, desc.compile, allocator_);
    const char* reason = "";
    auto created = shaders_.Create(desc, ShaderCodeKind::Dxbc, &reason);
    if (!created && created.Error() == ErrorCode::InvalidArgument) {
        auto failed = Fail(reason);
        (void)failed;
    }

    return created;
}

void D3D11Device::Retire(ShaderHandle shader) noexcept {
    platform::LockGuard lock(gate_);
    shaders_.Retire(shader);
}

// 쿠킹된 DXBC(D3D11_SM5 — FXC 또는 SPIRV-Cross 경로)와 정규화 layout으로 만든다(ShaderSystem 16.1절
// SSD18). 단계별 slot은 layout이 준 register다. 드라이버가 셰이더를 만드는 동안에는 잠금을
// 놓는다(PipelineCompileScope).
Result<PipelineHandle> D3D11Device::CreatePipeline(const PipelineDesc& desc) noexcept {
    platform::LockGuard lock(gate_);
    PipelineCompileCall call(compiles_, desc.compile, allocator_);
    if (!ValidatePipelineDesc(desc)) {
        auto failed = Fail("pipeline description breaks the pipeline rules");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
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

    auto layoutChecked = ValidateVertexLayout(desc.layout);
    if (!layoutChecked) {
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
                             shader::ShaderStageLinkRuleFor(shader::ShaderBackend::D3D11), vertex,
                             pixel, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 잠금을 놓은 동안 다른 스레드가 셰이더를 회수해도 코드가 남는다.
    const SharedPtr<const DeviceShaderCode> vertexHold = shaders_.Share(desc.vertexShader);
    const SharedPtr<const DeviceShaderCode> pixelHold = shaders_.Share(desc.pixelShader);
    const DeviceShaderCode* stages[] = {vertex, pixel};
    if (!MatchShaderVertexInputs(vertex->Layout(), desc.layout, error) ||
        !ResolvePipelineSlots(stages, desc.bindings, desc.drawConstantBytes, record.slots, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // D3D11 형식에는 PS 진단 버퍼가 없고(ShaderSystem 7.2절 12항), b13은 루트 상수 자리다.
    const uint32 rootBit = 1u << RootConstantsRegister;
    if (record.slots.debugBuffer ||
        ((record.slots.constantSlots.usedMask[ConstantBufferStageIndex(ShaderStage::Vertex)] |
          record.slots.constantSlots.usedMask[ConstantBufferStageIndex(ShaderStage::Pixel)]) &
         rootBit) != 0) {
        auto failed = Fail("the pixel debug buffer and constant buffer register b13 are not "
                           "available on D3D11");
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (!CheckPixelWriteTextures(caps_, record.slots, error)) {
        auto failed = Fail(error);
        (void)failed;
        return Result<PipelineHandle>::Failure(ErrorCode::Unsupported);
    }

    // PS UAV register는 render target 출력과 같은 공간이다(ShaderSystem 7.2절 13항): 가장 낮은
    // register가 색 대상 수 이상이고 가장 높은 register가 UAV slot 안이어야 한다.
    record.pixelUavFirst = MaxBoundUnorderedViews;
    for (uint32 index = 0; index < record.slots.count; ++index) {
        const PipelineSlotBinding& binding = record.slots.bindings[index];
        if (binding.stage != ShaderStage::Pixel ||
            binding.role != PipelineSlotRole::WritableTexture) {
            continue;
        }

        if (binding.location < desc.colorTargetCount ||
            binding.location >= MaxBoundUnorderedViews) {
            auto failed = Fail("a pixel shader storage texture register overlaps the color "
                               "targets or exceeds the D3D11 UAV slots");
            (void)failed;
            return Result<PipelineHandle>::Failure(ErrorCode::InvalidArgument);
        }

        record.pixelUavFirst =
            binding.location < record.pixelUavFirst ? binding.location : record.pixelUavFirst;
        record.pixelUavEnd =
            binding.location + 1u > record.pixelUavEnd ? binding.location + 1u : record.pixelUavEnd;
    }

    auto formats = CheckVertexFormats(desc.layout);
    if (!formats) {
        return Result<PipelineHandle>::Failure(formats.Error());
    }

    record.bufferSlots = record.slots.bufferSlots;
    record.writeTextures = record.slots.writeTextures;
    auto states = CreatePipelineStates(desc, record);
    if (!states) {
        return Result<PipelineHandle>::Failure(states.Error());
    }

    // 정점 입력 layout이다(UE D3D11VertexDeclaration.cpp:57–62와 같은 시맨틱·slot 배치).
    D3D11_INPUT_ELEMENT_DESC elements[MaxVertexAttributes] = {};
    for (usize index = 0; index < desc.layout.attributes.Size(); ++index) {
        const VertexAttribute& attribute = desc.layout.attributes[index];
        const VertexStream& stream = desc.layout.streams[attribute.stream];
        const bool instance = stream.stepRate == VertexStepRate::Instance;
        elements[index].SemanticName = "ATTRIBUTE";
        elements[index].SemanticIndex = attribute.location;
        elements[index].Format = AttributeFormat(attribute.format);
        elements[index].InputSlot = attribute.stream;
        elements[index].AlignedByteOffset = attribute.offset;
        elements[index].InputSlotClass =
            instance ? D3D11_INPUT_PER_INSTANCE_DATA : D3D11_INPUT_PER_VERTEX_DATA;
        elements[index].InstanceDataStepRate = instance ? 1u : 0u;
    }

    const char* stage = "CreateVertexShader";
    HRESULT result = S_OK;
    {
        PipelineCompileScope compiling(gate_, compiles_);
        result = device_->CreateVertexShader(vertex->Code().Data(), vertex->Code().Size(), nullptr,
                                             record.vertexShader.Out());
        if (SUCCEEDED(result)) {
            stage = "CreatePixelShader";
            result = device_->CreatePixelShader(pixel->Code().Data(), pixel->Code().Size(), nullptr,
                                                record.pixelShader.Out());
        }

        if (SUCCEEDED(result) && desc.layout.attributes.Size() != 0) {
            stage = "CreateInputLayout";
            result = device_->CreateInputLayout(
                elements, static_cast<UINT>(desc.layout.attributes.Size()), vertex->Code().Data(),
                vertex->Code().Size(), record.inputLayout.Out());
        }
    }

    if (FAILED(result)) {
        return FailWith<PipelineHandle>(stage, result);
    }

    for (usize index = 0; index < desc.layout.streams.Size(); ++index) {
        record.strides[index] = desc.layout.streams[index].stride;
        record.streamMask |= 1u << index;
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<PipelineHandle>::Failure(reserved.Error());
    }

    auto added = pipelines_.TryAdd(Move(record));
    if (!added) {
        return Result<PipelineHandle>::Failure(added.Error());
    }

    return Result<PipelineHandle>::Success(PipelineHandle{added.Value()});
}

Result<ID3D11SamplerState*> D3D11Device::SamplerFor(const SamplerDesc& requested) noexcept {
    // 0(장치 기본)·비이방성 배율을 풀어 캐시 키로 쓴다(Renderer 33.2절 — 0과 명시 N이 같은 객체).
    const SamplerDesc desc = ResolveSamplerDesc(
        requested, ClampDeviceMaxAnisotropy(defaultMaxAnisotropy_, caps_.limits.samplerAnisotropy));
    ROCKS_ASSERT(desc.maxAnisotropy >= MinMaxAnisotropy);
    for (uint32 index = 0; index < samplerCount_; ++index) {
        if (samplers_[index].desc == desc) {
            return Result<ID3D11SamplerState*>::Success(samplers_[index].state.Get());
        }
    }

    if (samplerCount_ >= SamplerCapacity) {
        auto failed = Fail("sampler cache is full");
        (void)failed;
        return Result<ID3D11SamplerState*>::Failure(ErrorCode::CapacityExceeded);
    }

    // D3D11에는 이방성 + 최근접 mip 필터가 없어 UE처럼 AnisotropicLinear로 만든다(사용자 결정,
    // DeviceFeatures::anisotropicPointFilter가 거짓, 처음 한 번 Debug 로그).
    if (desc.filter == Filter::AnisotropicPoint && !anisotropicPointReported_) {
        anisotropicPointReported_ = true;
        Log::Debug(LogGraphicsD3D11, "AnisotropicPoint samplers are created as AnisotropicLinear "
                                     "because D3D11 has no anisotropic filter with point mip "
                                     "selection");
    }

    D3D11_SAMPLER_DESC sampler = {};
    sampler.Filter = SamplerFilter(desc.filter, desc.comparison);
    sampler.AddressU = SamplerAddress(desc.addressU);
    sampler.AddressV = SamplerAddress(desc.addressV);
    sampler.AddressW = SamplerAddress(desc.addressW);
    sampler.MaxAnisotropy = IsAnisotropicFilter(desc.filter) ? desc.maxAnisotropy : 1u;
    // D3D11_COMPARISON_FUNC는 NEVER = 1부터 CompareFunction과 같은 순서다.
    sampler.ComparisonFunc =
        desc.comparison ? static_cast<D3D11_COMPARISON_FUNC>(static_cast<uint32>(desc.compare) + 1)
                        : D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    BorderColorValue(desc.borderColor, sampler.BorderColor);
    SamplerEntry& entry = samplers_[samplerCount_];
    const HRESULT created = device_->CreateSamplerState(&sampler, entry.state.Out());
    if (FAILED(created)) {
        return FailWith<ID3D11SamplerState*>("CreateSamplerState", created);
    }

    entry.desc = desc;
    ++samplerCount_;
    return Result<ID3D11SamplerState*>::Success(entry.state.Get());
}

// 장치가 정점 입력으로 읽을 수 없는 형식은 Unsupported다(feature level 11_0에서 선택 기능인
// 형식이 있다).
Result<void> D3D11Device::CheckVertexFormats(const VertexLayout& layout) noexcept {
    for (const VertexAttribute& attribute : layout.attributes) {
        UINT support = 0;
        const HRESULT checked =
            device_->CheckFormatSupport(AttributeFormat(attribute.format), &support);
        if (FAILED(checked) || (support & D3D11_FORMAT_SUPPORT_IA_VERTEX_BUFFER) == 0) {
            Diagnostic message;
            message.Text("vertex format ")
                .Text(VertexFormatName(attribute.format))
                .Text(" is not supported as vertex input by this device");
            auto assigned = ErrorText().TryAssign(StringView(message.CStr(), message.Length()));
            (void)assigned;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

void D3D11Device::Retire(BufferHandle handle) noexcept {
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

void D3D11Device::Retire(TextureHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr || substitutes_.Contains(handle)) {
        return;
    }

    DeferCounted(Move(record->counted), Move(record->texture), Move(record->srv), Move(record->rtv),
                 Move(record->dsv), Move(record->readOnlyDsv));
    auto removed = textures_.TryRemove(handle.slot);
    (void)removed;
}

void D3D11Device::Retire(PipelineHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    PipelineRecord* record = pipelines_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    Defer(Move(record->vertexShader), Move(record->pixelShader), Move(record->inputLayout),
          Move(record->blend), Move(record->raster), Move(record->depthStencil),
          Move(record->computeShader));
    auto removed = pipelines_.TryRemove(handle.slot);
    (void)removed;
}

void D3D11Device::Retire(SwapChainHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    // 버퍼·RTV는 마지막으로 쓴 프레임이 끝난 뒤 놓는다. 기록 중인 프레임이 이 스왑체인에 그리고
    // 있어도 회수 항목이 참조를 쥐므로 그 프레임 실행까지 유효하다(present는 생략된다).
    Defer(Move(record->rtv), Move(record->rawRtv), Move(record->buffer), Move(record->swapChain));
    auto removed = swapChains_.TryRemove(handle.slot);
    (void)removed;
}

Result<TextureSubresources>
D3D11Device::GetTextureSubresources(TextureHandle texture) const noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<TextureSubresources>::Failure(ErrorCode::StaleHandle);
    }

    return Result<TextureSubresources>::Success(
        TextureSubresources{record->mipLevels, record->slices, record->width, record->height});
}

Result<TextureViewInfo> D3D11Device::GetTextureViewInfo(TextureHandle texture) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(texture.slot);
    if (record == nullptr) {
        return Result<TextureViewInfo>::Failure(ErrorCode::StaleHandle);
    }

    TextureViewInfo info;
    info.dimension = record->dimension;
    info.format = record->format;
    info.sampleCount = record->sampleCount;
    info.access = record->uav ? ViewAccess::ReadWrite : ViewAccess::Read;
    info.sampled = record->srv.Get() != nullptr;
    info.comparison = record->comparison;
    return Result<TextureViewInfo>::Success(info);
}

Result<BufferViewInfo> D3D11Device::GetBufferViewInfo(BufferViewHandle view) noexcept {
    platform::LockGuard lock(gate_);
    const BufferViewRecord* record = bufferViews_.Find(view.slot);
    if (record == nullptr) {
        return Result<BufferViewInfo>::Failure(ErrorCode::StaleHandle);
    }

    return Result<BufferViewInfo>::Success(
        BufferViewInfo{record->kind, record->access, record->shaderType, record->stride});
}

} // namespace rocks::graphics::d3d11
