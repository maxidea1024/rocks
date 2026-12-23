#include <DxgiGraphics/DxgiSwapChain.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <dxgi1_6.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <Platform/Win64/ComRef.h>

namespace rocks::graphics::dxgi {

using platform::windows::ComRef;

namespace {

DXGI_COLOR_SPACE_TYPE ColorSpaceType(SwapChainColorSpace colorSpace) noexcept {
    switch (colorSpace) {
    case SwapChainColorSpace::Hdr10:
        return DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    case SwapChainColorSpace::ScRgb:
        return DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
    case SwapChainColorSpace::Srgb:
        break;
    }

    return DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
}

// 두 사각형이 겹치는 넓이다(pixel²).
int64 OverlapArea(const RECT& left, const RECT& right) noexcept {
    RECT overlap = {};
    if (IntersectRect(&overlap, &left, &right) == FALSE) {
        return 0;
    }

    return static_cast<int64>(overlap.right - overlap.left) *
           static_cast<int64>(overlap.bottom - overlap.top);
}

// 좌표 하나라도 0이면 화면이 원색을 알리지 않은 것이다.
bool HasPrimaries(const DXGI_OUTPUT_DESC1& desc) noexcept {
    return desc.RedPrimary[0] > 0.0f && desc.RedPrimary[1] > 0.0f && desc.GreenPrimary[0] > 0.0f &&
           desc.GreenPrimary[1] > 0.0f && desc.BluePrimary[0] > 0.0f &&
           desc.BluePrimary[1] > 0.0f && desc.WhitePoint[0] > 0.0f && desc.WhitePoint[1] > 0.0f;
}

void SetPrimary(float (&target)[2], float x, float y) noexcept {
    target[0] = x;
    target[1] = y;
}

SwapChainDisplay DisplayOf(const DXGI_OUTPUT_DESC1& desc) noexcept {
    SwapChainDisplay display;
    display.hdr = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    display.minNits = desc.MinLuminance;
    display.maxNits = desc.MaxLuminance > 0.0f ? desc.MaxLuminance : display.hdr ? 1000.0f : 100.0f;
    display.maxFullFrameNits = desc.MaxFullFrameLuminance > 0.0f ? desc.MaxFullFrameLuminance
                               : display.hdr                     ? 600.0f
                                                                 : 100.0f;
    if (HasPrimaries(desc)) {
        SetPrimary(display.red, desc.RedPrimary[0], desc.RedPrimary[1]);
        SetPrimary(display.green, desc.GreenPrimary[0], desc.GreenPrimary[1]);
        SetPrimary(display.blue, desc.BluePrimary[0], desc.BluePrimary[1]);
        SetPrimary(display.white, desc.WhitePoint[0], desc.WhitePoint[1]);
    } else if (!display.hdr) {
        // HDR 화면의 기본값 P3-D65는 SwapChainDisplay의 기본값이다.
        SetPrimary(display.red, 0.640f, 0.330f);
        SetPrimary(display.green, 0.300f, 0.600f);
    }

    return display;
}

} // namespace

Result<void> ApplyColorSpace(IDXGISwapChain1* swapChain, SwapChainColorSpace colorSpace) noexcept {
    ComRef<IDXGISwapChain3> swapChain3;
    if (swapChain == nullptr || FAILED(swapChain->QueryInterface(IID_PPV_ARGS(swapChain3.Out())))) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const DXGI_COLOR_SPACE_TYPE type = ColorSpaceType(colorSpace);
    UINT support = 0;
    if (FAILED(swapChain3->CheckColorSpaceSupport(type, &support)) ||
        (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) == 0 ||
        FAILED(swapChain3->SetColorSpace1(type))) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

DisplayQuery::DisplayQuery() noexcept = default;

DisplayQuery::~DisplayQuery() {
    if (factory_ != nullptr) {
        factory_->Release();
    }
}

Result<SwapChainDisplay> DisplayQuery::Query(IDXGISwapChain1* swapChain) noexcept {
    HWND window = nullptr;
    RECT windowRect = {};
    if (swapChain == nullptr || FAILED(swapChain->GetHwnd(&window)) ||
        GetWindowRect(window, &windowRect) == FALSE) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::DependencyFailed);
    }

    if (factory_ == nullptr || factory_->IsCurrent() == FALSE) {
        if (factory_ != nullptr) {
            factory_->Release();
            factory_ = nullptr;
        }

        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory_)))) {
            return Result<SwapChainDisplay>::Failure(ErrorCode::DependencyFailed);
        }
    }

    int64 widest = 0;
    DXGI_OUTPUT_DESC1 chosen = {};
    for (UINT adapterIndex = 0;; ++adapterIndex) {
        ComRef<IDXGIAdapter1> adapter;
        if (factory_->EnumAdapters1(adapterIndex, adapter.Out()) != S_OK) {
            break;
        }

        for (UINT outputIndex = 0;; ++outputIndex) {
            ComRef<IDXGIOutput> output;
            if (adapter->EnumOutputs(outputIndex, output.Out()) != S_OK) {
                break;
            }

            ComRef<IDXGIOutput6> output6;
            DXGI_OUTPUT_DESC1 desc = {};
            if (FAILED(output.TryQueryAs(output6)) || FAILED(output6->GetDesc1(&desc))) {
                continue;
            }

            const int64 overlap = OverlapArea(windowRect, desc.DesktopCoordinates);
            if (overlap > widest) {
                widest = overlap;
                chosen = desc;
            }
        }
    }

    if (widest == 0) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::NotFound);
    }

    return Result<SwapChainDisplay>::Success(DisplayOf(chosen));
}

} // namespace rocks::graphics::dxgi
