#pragma once

// NVIDIA NGX SDK 헤더를 들이는 한 자리다(Docs/Design/Renderer 50.7절 UP3d — SDK는 ThirdParty 모듈
// NvidiaDlss가 사용자 저장소에서 준다). nvsdk_ngx_defs_vk.h가 Vulkan 타입을 쓰므로 vulkan_core.h가
// 먼저다(순서를 바꾸지 않는다). D3D 타입은 nvsdk_ngx.h가 앞선 선언만 하므로 D3D 헤더는 들이지
// 않는다(이 모듈은 native 포인터를 넘기기만 한다).
//
// SDK 헤더는 Rocks 경고 규칙(-Werror)에 맞지 않는 곳이 있어(helpers의 부호 비교, helpers_vk의
// 중괄호 생략 초기화) 이 자리에서만 그 경고를 끈다(UE THIRD_PARTY_INCLUDES_START·END 대응 — SDK
// 파일은 고치지 않는다, 재배포 금지 원본). SDK 매크로 NVSDK_NGX_FAILED는 Rocks 코드에서 쓰지 않고
// NgxFailed를 쓴다(같은 경고가 우리 번역 단위에 나므로). SDK 헤더는 Windows 헤더 쌍 안에 둔다
// (nvsdk_ngx.h가 Windows 타입을 쓴다 — windows-macro-leak 정책).
#include <Platform/Win64/WindowsHeadersBegin.h>

#include <vulkan/vulkan_core.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-braces"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_vk.h>
#include <nvsdk_ngx_helpers_vk.h>
#pragma clang diagnostic pop

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <Base/Types.h>

#include "NvidiaDlssSettings.h"

namespace rocks::dlss {

// NGX 결과가 실패인가다(SDK NVSDK_NGX_FAILED와 같은 판정 — 위쪽 12 bit가 NVSDK_NGX_Result_Fail).
inline bool NgxFailed(NVSDK_NGX_Result result) noexcept {
    return (static_cast<uint32>(result) & 0xFFF00000u) ==
           static_cast<uint32>(NVSDK_NGX_Result_Fail);
}

// NGX 기능 공통 정보다(feature DLL 검색 경로 = 자료 경로). NGX 초기화와 Vulkan 확장 질의가 같이
// 쓴다. 자기 칸을 가리키므로 복사하지 않고, identity보다 오래 살지 않는다.
struct NvidiaDlssCommonInfo {
    explicit NvidiaDlssCommonInfo(const NvidiaDlssIdentity& identity) noexcept
        : path(identity.dataPath) {
        info.PathListInfo.Path = &path;
        info.PathListInfo.Length = 1;
    }

    NvidiaDlssCommonInfo(const NvidiaDlssCommonInfo&) = delete;
    NvidiaDlssCommonInfo& operator=(const NvidiaDlssCommonInfo&) = delete;

    const wchar_t* path = nullptr;
    NVSDK_NGX_FeatureCommonInfo info{};
};

// DLSS Super Resolution 기능 질의 정보다(project id 신원 —
// NGX_VULKAN_GetFeature*ExtensionRequirements).
inline NVSDK_NGX_FeatureDiscoveryInfo
MakeNvidiaDlssDiscovery(const NvidiaDlssIdentity& identity,
                        const NvidiaDlssCommonInfo& common) noexcept {
    NVSDK_NGX_FeatureDiscoveryInfo discovery{};
    discovery.SDKVersion = NVSDK_NGX_Version_API;
    discovery.FeatureID = NVSDK_NGX_Feature_SuperSampling;
    discovery.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
    discovery.Identifier.v.ProjectDesc.ProjectId = identity.projectId;
    discovery.Identifier.v.ProjectDesc.EngineType = NVSDK_NGX_ENGINE_TYPE_CUSTOM;
    discovery.Identifier.v.ProjectDesc.EngineVersion = identity.engineVersion;
    discovery.ApplicationDataPath = identity.dataPath;
    discovery.FeatureInfo = &common.info;
    return discovery;
}

// NGX 결과 코드의 로그 값이다.
inline uint32 NgxResultCode(NVSDK_NGX_Result result) noexcept {
    return static_cast<uint32>(result);
}

} // namespace rocks::dlss
