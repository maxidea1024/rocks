#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrModule.h>

// 번역한 머티리얼이 셰이더에서 쓰는 자원의 수다(Docs/Design/MaterialEditor 14.5절 MED97). 셰이더를
// 컴파일하지 않고 IR에서 세는 어림값이다. 상수 식 프로그램(CPU)이 계산하는 값은 세지 않는다.
//
// 사용 예:
//   auto use = CountMaterialResourceUse(translation.module, allocator);
//   if (use) { Show(use.Value().vertex.textureLookups, use.Value().pixel.textureLookups); }
namespace rocks::material {

// 큰 좌표(Double) 연산의 종류다(UE ELWCFunctionKind와 같은 차례).
enum class DoubleOperationKind : uint8 {
    Constructor,
    Promote,
    Demote,
    Add,
    Subtract,
    Divide,
    MultiplyVectorVector,
    MultiplyVectorMatrix,
    MultiplyMatrixMatrix,
    Other
};

inline constexpr usize DoubleOperationKindCount = 10;

// 셰이더 단계 하나의 수다.
struct MaterialStageUse {
    // 텍스처와 장면 텍스처를 읽는 수다.
    uint32 textureLookups = 0;
    // 종류마다의 큰 좌표 연산 수다(DoubleOperationKind 번호).
    uint32 doubleOperations[DoubleOperationKindCount] = {};

    friend bool operator==(const MaterialStageUse&, const MaterialStageUse&) noexcept = default;
};

struct MaterialResourceUse {
    MaterialStageUse vertex{};
    MaterialStageUse pixel{};

    friend bool operator==(const MaterialResourceUse&,
                           const MaterialResourceUse&) noexcept = default;
};

// module의 결과에서 닿는 값을 단계마다 센다. 보간 값은 픽셀이 읽어도 정점에서 계산한다. 이전
// 프레임의 정점 값은 세지 않는다(UE와 같다). allocator는 임시 표에 쓴다. 오류: 할당 실패.
ROCKS_MATERIALCOMPILER_API Result<MaterialResourceUse>
CountMaterialResourceUse(const IrModule& module, Allocator& allocator) noexcept;

} // namespace rocks::material
