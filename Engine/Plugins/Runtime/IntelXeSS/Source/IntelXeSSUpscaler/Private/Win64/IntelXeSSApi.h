#pragma once

// Intel XeSS SDK 헤더를 들이는 한 자리다(Docs/Design/Renderer 50.8절 UP4 — SDK는 ThirdParty 모듈
// IntelXeSS가 사용자 저장소에서 준다). xess_d3d12.h가 <d3d12.h>를 들이므로 Windows 헤더 쌍 안에
// 둔다. 헤더는 타입과 함수 꼴에만 쓴다: 함수는 libxess.dll에서 찾은 표(IntelXeSSFunctions)로 부른다
// (import 라이브러리를 링크하지 않는다 — UP4b).
#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <d3d12.h>
#include <vulkan/vulkan_core.h>

#include <xess/xess.h>
#include <xess/xess_d3d12.h>
#include <xess/xess_vk.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <Base/Types.h>
#include <Platform/DynamicLibrary.h>

namespace rocks::xess {

// libxess.dll export의 함수 표다(IntelXeSSLibrary::Bind가 채운다). lease가 살아 있는 동안 주소가
// 유효하다(라이브러리를 연 모듈 객체가 먼저 사라져도 내리지 않는다).
struct IntelXeSSFunctions {
    decltype(&xessGetVersion) getVersion = nullptr;
    decltype(&xessIsOptimalDriver) isOptimalDriver = nullptr;
    decltype(&xessGetOptimalInputResolution) getOptimalInputResolution = nullptr;
    decltype(&xessSetVelocityScale) setVelocityScale = nullptr;
    decltype(&xessSetExposureMultiplier) setExposureMultiplier = nullptr;
    decltype(&xessSetLoggingCallback) setLoggingCallback = nullptr;
    decltype(&xessDestroyContext) destroyContext = nullptr;
    decltype(&xessD3D12CreateContext) d3d12CreateContext = nullptr;
    decltype(&xessD3D12Init) d3d12Init = nullptr;
    decltype(&xessD3D12Execute) d3d12Execute = nullptr;
    decltype(&xessVKGetRequiredInstanceExtensions) vkGetRequiredInstanceExtensions = nullptr;
    decltype(&xessVKGetRequiredDeviceExtensions) vkGetRequiredDeviceExtensions = nullptr;
    decltype(&xessVKGetRequiredDeviceFeatures) vkGetRequiredDeviceFeatures = nullptr;
    decltype(&xessVKCreateContext) vkCreateContext = nullptr;
    decltype(&xessVKInit) vkInit = nullptr;
    decltype(&xessVKExecute) vkExecute = nullptr;
    platform::DynamicLibraryLease lease;

    bool IsBound() const noexcept {
        return lease.IsHeld();
    }
};

// XeSS 결과가 실패인지다(경고 — 옛 드라이버·폴더 없음 — 는 양수라 성공으로 본다).
inline bool XeSSFailed(xess_result_t result) noexcept {
    return result < XESS_RESULT_SUCCESS;
}

// XeSS 결과 코드의 로그 값이다(음수 그대로).
inline int32 XeSSResultCode(xess_result_t result) noexcept {
    return static_cast<int32>(result);
}

} // namespace rocks::xess
