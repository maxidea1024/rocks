#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialVirtualTextureOutput.h>
#include <RenderData/VirtualTextureEnums.h>
#include <ShaderCore/ShaderType.h>

// 가상 텍스처 셰이더 타입 이름과 퍼뮤테이션이다(Docs/Design/VirtualTexture 4.2절, 6.3절, 6.5절).
// 원문은 /Engine/Private/VirtualTexture/, 파라미터 구조체는
// RendererShaders/VirtualTextureShaderParameters.h다.
//
// 사용 예:
//   const auto output = render::RuntimeVirtualTexturePassOutputOf(content);
//   auto pixel = set.FindMaterialEntry(bundle, render::RuntimeVirtualTexturePixelType.hash,
//                                      render::StaticMeshVertexInputName.hash,
//                                      static_cast<uint32>(output));
namespace rocks::render {

// 페이지 테이블의 mip 하나에 고치기를 그리는 VS와 PS다(인스턴스 하나가 고치기 하나).
ROCKS_SHADER_TYPE_NAME(VirtualTexturePageTableVertexType, "VirtualTexturePageTableVertex");
ROCKS_SHADER_TYPE_NAME(VirtualTexturePageTablePixelType, "VirtualTexturePageTablePixel");
// 런타임 가상 텍스처의 페이지를 그리는 VS와 PS다(머티리얼 타입, StaticMesh·SplineMesh·Terrain 정점
// 입력만). PS의 퍼뮤테이션은 RuntimeVirtualTexturePassOutput이다.
ROCKS_SHADER_TYPE_NAME(RuntimeVirtualTextureVertexType, "RuntimeVirtualTextureVertex");
ROCKS_SHADER_TYPE_NAME(RuntimeVirtualTexturePixelType, "RuntimeVirtualTexturePixel");
// 그린 페이지를 블록으로 압축하는 CS다. 퍼뮤테이션은 RuntimeVirtualTextureCompressPermutation이다.
ROCKS_SHADER_TYPE_NAME(RuntimeVirtualTextureCompressComputeType,
                       "RuntimeVirtualTextureCompressCompute");
// 그린 페이지를 압축하지 않는 풀의 배치로 옮기는 CS다. 퍼뮤테이션은 VirtualTextureContent이고
// RuntimeVirtualTextureNeedsPacking인 종류만 있다.
ROCKS_SHADER_TYPE_NAME(RuntimeVirtualTexturePackComputeType, "RuntimeVirtualTexturePackCompute");

// 페이지를 그리는 PS가 내는 것이다(값은 Shared/RuntimeVirtualTexturePass.h).
inline constexpr char RuntimeVirtualTextureOutputDimension[] = "RUNTIME_VIRTUAL_TEXTURE_OUTPUT";
enum class RuntimeVirtualTexturePassOutput : uint32 {
    BaseColor = 0,
    BaseColorNormalRoughness = 1,
    // BaseColorNormalSpecular 세 종류가 함께 쓴다.
    BaseColorNormalSpecular = 2,
    Mask4 = 3,
    WorldHeight = 4,
    Displacement = 5,
};
inline constexpr uint32 RuntimeVirtualTexturePassOutputCount = 6;

// 압축 CS와 정리 CS의 차원이다.
inline constexpr char VirtualTextureContentDimension[] = "VIRTUAL_TEXTURE_CONTENT";
inline constexpr char VirtualTextureEtcDimension[] = "VIRTUAL_TEXTURE_ETC";
inline constexpr uint32 VirtualTextureContentCount = 8;

// 내용의 종류를 그리는 PS다.
constexpr RuntimeVirtualTexturePassOutput
RuntimeVirtualTexturePassOutputOf(VirtualTextureContent content) noexcept {
    switch (content) {
    case VirtualTextureContent::BaseColor:
        return RuntimeVirtualTexturePassOutput::BaseColor;
    case VirtualTextureContent::Mask4:
        return RuntimeVirtualTexturePassOutput::Mask4;
    case VirtualTextureContent::BaseColorNormalRoughness:
        return RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness;
    case VirtualTextureContent::BaseColorNormalSpecular:
    case VirtualTextureContent::BaseColorNormalSpecularYCoCg:
    case VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg:
        return RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular;
    case VirtualTextureContent::WorldHeight:
        return RuntimeVirtualTexturePassOutput::WorldHeight;
    case VirtualTextureContent::Displacement:
        return RuntimeVirtualTexturePassOutput::Displacement;
    }

    return RuntimeVirtualTexturePassOutput::BaseColor;
}

// PS가 적는 머티리얼 출력의 bit(VirtualTextureOutputBit)다. 머티리얼이 연결한 출력
// (MaterialShaderTraitsFixed::virtualTextureOutputs)과 하나도 겹치지 않으면 그 PS가 없고 그리지
// 않는다.
constexpr uint8 RuntimeVirtualTexturePassOutputs(RuntimeVirtualTexturePassOutput output) noexcept {
    using material::MaterialVirtualTextureOutput;
    using material::VirtualTextureOutputBit;
    constexpr uint32 BaseColor = VirtualTextureOutputBit(MaterialVirtualTextureOutput::BaseColor);
    constexpr uint32 Surface = BaseColor |
                               VirtualTextureOutputBit(MaterialVirtualTextureOutput::Normal) |
                               VirtualTextureOutputBit(MaterialVirtualTextureOutput::Roughness);
    switch (output) {
    case RuntimeVirtualTexturePassOutput::BaseColor:
        return static_cast<uint8>(BaseColor);
    case RuntimeVirtualTexturePassOutput::BaseColorNormalRoughness:
        return static_cast<uint8>(Surface);
    case RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular:
        return static_cast<uint8>(Surface |
                                  VirtualTextureOutputBit(MaterialVirtualTextureOutput::Specular) |
                                  VirtualTextureOutputBit(MaterialVirtualTextureOutput::Mask));
    case RuntimeVirtualTexturePassOutput::Mask4:
        return VirtualTextureOutputBit(MaterialVirtualTextureOutput::Mask4);
    case RuntimeVirtualTexturePassOutput::WorldHeight:
        return VirtualTextureOutputBit(MaterialVirtualTextureOutput::WorldHeight);
    case RuntimeVirtualTexturePassOutput::Displacement:
        return VirtualTextureOutputBit(MaterialVirtualTextureOutput::Displacement);
    }

    return 0;
}

// 압축 CS와 정리 CS의 스레드 묶음이다. 압축은 블록(정수 텍스처의 texel) 하나, 정리는 texel 하나가
// 스레드 하나다.
inline constexpr int32 RuntimeVirtualTextureCompressGroupWidth = 8;
inline constexpr int32 RuntimeVirtualTextureCompressGroupHeight = 4;
inline constexpr int32 RuntimeVirtualTexturePackGroupSize = 8;

// 압축 CS의 퍼뮤테이션 번호다. WorldHeight는 압축하지 않아 없다. isEtc는 BC 대신 ETC2와 EAC이고
// D3D에는 없다.
constexpr uint32 RuntimeVirtualTextureCompressPermutation(VirtualTextureContent content,
                                                          bool isEtc) noexcept {
    return static_cast<uint32>(content) + (isEtc ? VirtualTextureContentCount : 0u);
}

// 압축하지 않는 풀에 적기 전에 채널을 묶어야 하는 종류인가다. 아니면 그린 target을 그대로 복사한다.
constexpr bool RuntimeVirtualTextureNeedsPacking(VirtualTextureContent content) noexcept {
    return content == VirtualTextureContent::Mask4 ||
           RuntimeVirtualTexturePassOutputOf(content) ==
               RuntimeVirtualTexturePassOutput::BaseColorNormalSpecular;
}

} // namespace rocks::render
