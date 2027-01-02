#pragma once

#include "BakeMaterialWarpInputs.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <ShaderCore/ShaderParameterLayout.h>

namespace rocks::material {

class IrModule;

} // namespace rocks::material

// 표면이 아닌 용도(구름)의 경우를 WARP 대조 하네스에 거는 서술이다. 하네스는 용도를 모르고 여기
// 적힌 셰이더와 함수만 부른다.
namespace rocks::bake_material_warp {

// CPU 평가가 읽는 것이다. 호출 동안만 빌린다.
struct WarpPassCase {
    StringView name;
    const material::IrModule& module;
    material::IrValueId preview = material::NoIrValue;
    const WarpInputs& inputs;
    // 상수 블록 float다.
    Span<const float> constants;
};

// 픽셀마다의 Preview 값을 out에 쓴다. 실패하면 이유를 찍고 거짓이다.
using WarpPassEvaluate = bool (*)(Allocator& allocator, const WarpPassCase& item,
                                  float (&out)[WarpPixelCount][WarpPreviewComponents]) noexcept;
// View 상수 블록의 byte를 out에 쓴다.
using WarpPassView = Result<void> (*)(Array<uint8>& out) noexcept;

struct WarpPass {
    // 셰이더 폴더(저장소 뿌리 기준), 그 폴더의 가상 루트, 셰이더의 가상 경로다.
    StringView folder;
    StringView root;
    StringView entry;
    // 셰이더가 include하는 생성 파라미터 원문이다.
    Span<const shader::ShaderParameterLayout> layouts;
    WarpPassEvaluate evaluate = nullptr;
    WarpPassView makeView = nullptr;
};

} // namespace rocks::bake_material_warp
