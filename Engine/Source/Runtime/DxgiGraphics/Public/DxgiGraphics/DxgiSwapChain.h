#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>

// D3D11·D3D12 스왑체인의 색 공간과 화면 조회다(Renderer 51.8.16절 PP5d2). Windows 전용이다. 다른
// 플랫폼에서는 선언이 없다.
#if ROCKS_PLATFORM_WINDOWS

#include <Platform/Win64/ComRef.h>

struct IDXGIFactory1;
struct IDXGISwapChain1;

namespace rocks::graphics::dxgi {

// swapChain의 값을 colorSpace로 풀라고 DXGI에 알린다. 버퍼가 SwapChainBufferFormat(colorSpace)
// 형식이 된 뒤에 부른다. ResizeBuffers 뒤에도 다시 부른다.
// 실패: 창이나 화면이 그 색 공간을 받지 않거나 IDXGISwapChain3이 없으면 Unsupported.
//
// 사용 예:
//   swapChain->ResizeBuffers(count, width, height, DXGI_FORMAT_R10G10B10A2_UNORM, 0);
//   auto applied = dxgi::ApplyColorSpace(swapChain, SwapChainColorSpace::Hdr10);
ROCKS_DXGIGRAPHICS_API Result<void> ApplyColorSpace(IDXGISwapChain1* swapChain,
                                                    SwapChainColorSpace colorSpace) noexcept;

// 창이 놓인 화면을 찾는다. DXGI factory 하나를 쥐고, 화면 구성이 바뀌면(IsCurrent가 거짓) 새로
// 만든다. 장치의 factory는 만들 때의 화면 목록과 HDR 상태를 그대로 갖고 있어 쓸 수 없다.
// 스레드 안전하지 않다. 장치가 자기 잠금 안에서 부른다.
class ROCKS_DXGIGRAPHICS_API DisplayQuery {
public:
    DisplayQuery() noexcept;
    ~DisplayQuery();
    DisplayQuery(const DisplayQuery&) = delete;
    DisplayQuery& operator=(const DisplayQuery&) = delete;

    // swapChain의 창과 가장 넓게 겹치는 화면이다(UE WindowsD3D12Device.cpp:573–625와 같은 기본값).
    // 휘도를 모르면 HDR 화면은 최대 1000, 전체 화면 600 nit이고 SDR 화면은 둘 다 100 nit다. 원색을
    // 모르면 HDR 화면은 P3-D65, SDR 화면은 sRGB다.
    // 실패: 창이 어느 화면과도 겹치지 않으면 NotFound, DXGI 실패 DependencyFailed.
    Result<SwapChainDisplay> Query(IDXGISwapChain1* swapChain) noexcept;

private:
    platform::windows::ComRef<IDXGIFactory1> factory_;
};

} // namespace rocks::graphics::dxgi

#endif
