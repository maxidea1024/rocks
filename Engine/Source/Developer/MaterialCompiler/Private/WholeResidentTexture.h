#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 텍스처 slot 하나를 전체 상주로 만드는 자리다(Docs/Design/TextureStreaming 5.8.1절).
namespace rocks::material {

// 전체 상주가 필요한 까닭이다.
enum class WholeResidentCause : uint8 {
    // gather는 원본 mip 0의 네 texel을 읽는다.
    Gather = 0,
    // Custom HLSL이 텍스처의 mip이나 크기를 직접 다룬다.
    CustomUse = 1,
    // Custom HLSL의 include나 정의가 모든 텍스처의 읽기를 바꿀 수 있다.
    CustomMacro = 2
};

struct WholeResidentTexture {
    // 모든 텍스처 slot을 뜻한다.
    static constexpr uint32 EverySlot = NumericLimits<uint32>::Max();

    // IrModule::Textures() 번호 또는 EverySlot이다.
    uint32 slot = EverySlot;
    WholeResidentCause cause = WholeResidentCause::Gather;
    // 까닭이 된 노드다.
    Guid node;
    // CustomUse면 텍스처를 받은 입력의 이름이다(모듈의 Custom 함수 표를 빌린다).
    StringView input;
};

} // namespace rocks::material
