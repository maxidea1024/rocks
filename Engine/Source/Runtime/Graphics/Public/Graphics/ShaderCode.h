#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 쿠킹된 셰이더 코드를 장치에 넘기는 값 타입이다(Docs/Design/ShaderSystem 16.1절 SSD18, 결정 9).
// 셰이더는 파이프라인과 따로 장치 셰이더(Device::CreateShader)로 만들고 파이프라인은 그 handle을
// 받는다(UE RHICreateVertexShader·RHICreatePixelShader 뒤 PSO 초기화자가 handle을 받는 구조,
// Runtime/RHI/Public/RHIResources.h). 코드와 정규화 바인딩 layout(값 1)·GLES 바인딩 헤더(값 2)는
// 셰이더 라이브러리 항목 값 그대로다(ShaderCore ShaderLibrary.h).
namespace rocks::graphics {

struct PipelineCompileContext;

// 셰이더 단계다.
enum class ShaderStage : uint8 {
    Vertex,
    Pixel,
    Compute
};

// 장치가 받는 셰이더 코드 종류다. 장치는 자기 backend 종류만 받는다(ShaderCodeKindOf).
enum class ShaderCodeKind : uint8 {
    // D3D12: DXIL 컨테이너(DXC)
    Dxil,
    // D3D11: DXBC 컨테이너(FXC 또는 SPIRV-Cross HLSL 5.0 → FXC)
    Dxbc,
    // Vulkan: SPIR-V word(little-endian)
    Spirv,
    // OpenGL ES: ESSL 3.20 원문(UTF-8, NUL 없음)과 GLES 바인딩 헤더
    Essl,
    // Metal: metallib(SH5 전에는 장치가 없다)
    Metallib
};

// "Dxil" 같은 이름이다. 범위 밖이면 "Unknown"이다.
ROCKS_GRAPHICS_API const char* ShaderCodeKindName(ShaderCodeKind kind) noexcept;

// 장치 셰이더 handle이다(Device::CreateShader). 발급한 장치 안에서만 의미가 있다.
struct ShaderHandle {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const ShaderHandle&) const noexcept = default;
};

// 셰이더가 고정할 수 있는 wave 크기다(ShaderFeatureWaveSize32 — Docs/Design/Polyte 13.6절).
inline constexpr uint32 RequiredWaveSize = 32;

// 장치 셰이더 생성 설정이다. byte는 호출 안에서 복사하므로 호출 뒤 버려도 된다.
// - code: kind 형식의 코드(Spirv는 4 byte 배수).
// - bindingLayout: ShaderCore EncodeShaderBindingLayout byte(값 1). stage와 같은 단계여야 한다.
// - glesBindingHeader: Essl만, ShaderCore EncodeShaderGlesBindingHeader byte(값 2). 다른 종류는
// 비운다.
struct ShaderCodeDesc {
    ShaderCodeKind kind = ShaderCodeKind::Dxil;
    ShaderStage stage = ShaderStage::Vertex;
    Span<const uint8> code;
    Span<const uint8> bindingLayout;
    Span<const uint8> glesBindingHeader;
    // 셰이더가 정한 wave 크기다(0 = 정하지 않음). compute만, DeviceFeatures::waveSize32인 장치에서
    // RequiredWaveSize만 된다. Vulkan은 SPIR-V에 크기가 없어 파이프라인을 만들 때 이 값을 준다.
    // D3D12는 DXIL에 들어 있어 쓰지 않는다.
    uint32 waveSize = 0;
    // 걸면 거절한 까닭을 LastError 대신 여기에 적는다(begin과 end는 부르지 않는다). 이 호출
    // 동안만 쓴다.
    PipelineCompileContext* compile = nullptr;
};

// 버퍼 view·compute 쓰기의 고정 slot(CommandContext SetBufferView·SetWritableBufferView·
// SetWritableTexture)과 셰이더 자원 이름을 잇는 테이블이다. 셰이더 원문은 register를 적지 않으므로
// (ShaderSystem 7.2절 1항) slot은 이름으로 정한다. 셰이더가 선언한 버퍼 view·쓰기 자원이 이
// 테이블에 없으면 파이프라인 생성이 InvalidArgument다. 상수 버퍼·텍스처·샘플러는 이 테이블 밖이다 —
// 값 1 slot (backend 위치)으로 묶는다(SetConstantBuffer·SetTexture·SetSampler,
// RenderBase 9.11·9.13절). 버퍼 view의 위치 묶기는 후속이다(RenderBase 9.13절 7항).
// - bufferViews[n]: SetBufferView(n)이 묶는 typed(SRV 텍스처 종류)·구조화·raw(구조화 SRV 종류)
//   버퍼. VS·PS가 같은 이름이면 같은 view를 본다.
// - writableBuffers[n]·writableTextures[n]: compute 쓰기 slot n(같은 번호 공간이라 한 slot에 둘 중
//   하나만 이름을 준다).
//
// 사용 예(PS가 Buffer<float4> Lights를 읽는다):
//   desc.bindings.bufferViews[0] = "Lights";
// 24다(메시 pass가 인스턴스 자료·번호·광원 둘·skin·morph·천·이질 볼륨 그림자·지형·입자 자료와
// Polyte의 버퍼를 쓴다 — Renderer 38.5a절 RS12a, 45.2.10절 TNR1b3b0, Docs/Design/Polyte 9.4절).
// slot은 기록 배열 번호이고 backend 위치(D3D register, Vulkan binding, GLES 텍스처 유닛·storage
// block binding, Metal buffer index)는 셰이더 layout이 정하므로 이 수는 장치 상한과
// 무관하다(셰이더가 실제로 읽는 수만 장치 상한에 닿는다).
inline constexpr uint32 MaxPipelineNamedSlots = 24;

struct PipelineBindingNames {
    StringView bufferViews[MaxPipelineNamedSlots];
    StringView writableBuffers[MaxPipelineNamedSlots];
    StringView writableTextures[MaxPipelineNamedSlots];
};

} // namespace rocks::graphics
