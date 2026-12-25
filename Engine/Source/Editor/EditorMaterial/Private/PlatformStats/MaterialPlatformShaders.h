#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <ShaderCompiler/MaterialShaderStatistics.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::material {

struct MaterialTraitsDesc;

} // namespace rocks::material

namespace rocks::editor {

// 표의 묶음이다. 차례가 행의 차례다.
enum class MaterialPlatformStage : uint8 {
    Pixel,
    Vertex,
    Compute
};

inline constexpr usize MaterialPlatformStageCount = 3;

// 명령 수를 보일 대표 셰이더 하나다(UE ERepresentativeShader). 표의 행 하나와 요청의 칸 하나다.
struct MaterialPlatformShader {
    MaterialPlatformStage stage;
    TextLiteral name;
    TextLiteral description;
    shader::MaterialShaderSlot slot;
};

// 머티리얼의 영역과 정점 입력이 정하는 대표 셰이더를 out에 담는다(먼저 비운다 —
// Docs/Design/MaterialEditor 14.6절 MED98). 형식마다 다르지 않다. 형식이 쓰지 않는 셰이더의 칸은
// 답이 Unused다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialPlatformShader> shaders(allocator);
//   (void)CollectMaterialPlatformShaders(prepared.Traits(), inputs.View(), shaders);
//   for (const MaterialPlatformShader& item : shaders) { (void)slots.TryPushBack(item.slot); }
Result<void> CollectMaterialPlatformShaders(const material::MaterialTraitsDesc& traits,
                                            Span<const shader::VertexInputTypeId> vertexInputs,
                                            Array<MaterialPlatformShader>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
