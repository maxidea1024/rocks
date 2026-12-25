#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <ShaderCompiler/MaterialShaderBundleSource.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompilerCommon/ShaderStatistics.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderType.h>

// 머티리얼 하나의 대표 셰이더 몇 개를 컴파일해 명령 수를 얻는다(Docs/Design/ShaderSystem 16.3절
// SSD104, MaterialEditor 14.5절 MED92 — UE FMaterialResourceStats의 대표 셰이더). 라이브러리를
// 만들지 않는다.
namespace rocks::shader {

class ShaderTypeRegistry;

// 칸 하나가 차례로 찾는 셰이더 타입 수의 상한이다.
inline constexpr usize MaxMaterialShaderSlotTypes = 4;

// 명령 수를 볼 셰이더 하나다. 렌더 경로와 머티리얼 종류마다 쓰는 타입이 다르므로 후보를 차례로
// 적는다.
struct MaterialShaderSlot {
    // 셰이더 타입 이름의 해시(ShaderTypeName::hash)다. 0부터는 후보가 없다.
    uint64 types[MaxMaterialShaderSlotTypes] = {};
    // 정점 입력 축이 있는 타입의 정점 입력이다. 축이 없는 타입에서는 보지 않는다.
    VertexInputTypeId vertexInputType = NoVertexInputType;

    friend bool operator==(const MaterialShaderSlot&, const MaterialShaderSlot&) noexcept = default;
};

enum class MaterialShaderSlotStatus : uint8 {
    // 머티리얼이 이 형식에서 후보 셰이더를 하나도 쓰지 않는다.
    Unused,
    Counted,
    // 셰이더에 오류가 있다(diagnostics).
    Failed,
    // 이 컴퓨터에서 그 형식을 컴파일할 수 없다.
    Unsupported
};

struct MaterialShaderSlotResult {
    explicit MaterialShaderSlotResult(Allocator& allocator) noexcept : diagnostics(allocator) {
    }

    MaterialShaderSlotStatus status = MaterialShaderSlotStatus::Unused;
    // 고른 셰이더 타입 이름의 해시다(Unused면 0).
    uint64 type = 0;
    // Counted일 때만 뜻이 있다.
    ShaderStatistics statistics{};
    // 컴파일러가 쓴 글이다.
    String diagnostics;
};

// plans에서 slot이 가리키는 조합의 번호다. 앞 후보가 먼저이고, 한 타입에서는 첫 조합(가장 작은
// 퍼뮤테이션)이다. 없으면 IndexNone이다.
ROCKS_SHADERCOMPILER_API usize FindMaterialShaderSlot(Span<const ShaderLibraryCombination> plans,
                                                      const MaterialShaderSlot& slot) noexcept;

struct MaterialShaderStatisticsDesc {
    // 결과와 임시 값의 할당자다.
    Allocator* allocator = nullptr;
    // Freeze된 등록부다.
    const ShaderTypeRegistry* registry = nullptr;
    // Start된 관리자다.
    ShaderCompileManager* manager = nullptr;
    // bundle의 형식이다.
    const ShaderFormatSnapshot* format = nullptr;
    MaterialShaderBundle bundle{};
    Span<const MaterialShaderSlot> slots;
    ShaderCompileControl control{};
};

// slots마다 셰이더 하나를 컴파일해 out에 같은 차례로 담는다(out은 먼저 비운다). 여러 칸이 같은
// 셰이더를 고르면 한 번만 컴파일한다. 셰이더의 오류는 Result 실패가 아니라 칸의 상태다.
//
// 사용 예:
//   const MaterialShaderSlot slots[] = {{.types = {ForwardOpaquePixelType.hash},
//                                        .vertexInputType = StaticMeshVertexInputName.hash}};
//   Array<MaterialShaderSlotResult> results(allocator);
//   auto counted = CompileMaterialShaderStatistics({.allocator = &allocator, .registry = &registry,
//                                                   .manager = &manager, .format = &format,
//                                                   .bundle = bundle, .slots = slots}, results);
//   if (counted && results[0].status == MaterialShaderSlotStatus::Counted) {
//       Show(results[0].statistics.instructions);
//   }
//
// 오류: 빈 인자나 모르는 정점 입력, 형식이 다른 묶음 InvalidArgument, Freeze 전 등록부 NotReady,
// 취소 Cancelled, 할당과 관리자의 오류.
ROCKS_SHADERCOMPILER_API Result<void>
CompileMaterialShaderStatistics(const MaterialShaderStatisticsDesc& desc,
                                Array<MaterialShaderSlotResult>& out) noexcept;

} // namespace rocks::shader
