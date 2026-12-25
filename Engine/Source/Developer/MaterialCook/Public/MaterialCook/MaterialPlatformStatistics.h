#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialExpandedSite.h>
#include <MaterialCompiler/MaterialResourceUse.h>
#include <MaterialCompiler/MaterialSourceLocation.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCore/ShaderType.h>

// 머티리얼을 (셰이더 형식, 품질) 하나로 번역해 자원 수와 셰이더 묶음을 얻는다
// (Docs/Design/MaterialEditor 14.5절 MED95·MED97 — UE FMaterialStats의 플랫폼 하나). 번역은 쿠킹과
// 같은 함수이고 패키지와 너겟은 쓰지 않는다. 명령 수는 bundle을 DevelopmentShaderStatistics 표에
// 올려 묻는다.
//
// 사용 예:
//   MaterialPlatformStatistics statistics(allocator);
//   auto built = BuildMaterialPlatformStatistics(
//       allocator, {.names = names, .catalog = catalog, .prepared = prepared,
//                   .formatId = format.FormatId(), .target = MakeMaterialCookTarget(
//                       quality, format, profile.shaderSettings, renderPaths),
//                   .vertexInputTypes = inputs.View()}, statistics);
//   if (built && statistics.IsReady()) { ... statistics.samplers, statistics.bundle ... }
//   else if (built) { ... statistics.errors를 보인다 ... }
//
// 스레드: Registry 소유 스레드 전용이다(MaterialTranslationPrepared와 같다).
namespace rocks {

class MaterialCookCatalog;
class MaterialTranslationPrepared;
class NamePool;

struct MaterialPlatformStatisticsInputs {
    NamePool& names;
    const MaterialCookCatalog& catalog;
    // 그래프에 출력 노드가 있어야 한다(HasMaterialOutput).
    const MaterialTranslationPrepared& prepared;
    StringView formatId;
    material::MaterialTranslationTarget target{};
    // 셰이더를 만들 정점 입력이다(CollectMaterialVertexInputs).
    Span<const shader::VertexInputTypeId> vertexInputTypes;
    // bundle을 잡는다. 표에 올릴 묶음이면 프로세스가 끝날 때까지 사는 것을 준다
    // (DevelopmentShaderStatistics.h). null이면 결과와 같은 allocator다.
    Allocator* bundleAllocator = nullptr;
};

struct MaterialPlatformStatistics {
    explicit MaterialPlatformStatistics(Allocator& allocator) noexcept
        : errors(allocator), expandedSites(allocator), source(allocator), locations(allocator) {
    }

    // 번역했는가다. 아니면 errors가 까닭이고 나머지는 비었다.
    bool IsReady() const noexcept {
        return bundle.Get() != nullptr;
    }

    // 오류 진단만 담는다(번역기가 낸 차례).
    nodegraph::GraphDiagnosticList errors;
    // errors와 locations의 노드 가운데 함수 안의 것이다.
    Array<material::MaterialExpandedSite> expandedSites;
    // 셰이더로 컴파일하는 원문이다.
    String source;
    // source의 줄을 낸 노드다(셰이더 오류의 노드를 찾는다).
    Array<material::MaterialSourceLocation> locations;
    // 공유 샘플러는 세지 않는다.
    uint32 samplers = 0;
    // 형식의 샘플러 상한이다.
    uint32 maxSamplers = 0;
    // 정점에서 픽셀로 보내는 scalar 수다.
    uint32 texCoordInterpolants = 0;
    uint32 customInterpolants = 0;
    // 상수 식 프로그램의 출력, 파라미터 읽기, 명령 수다(UE preshader).
    uint32 constantOutputs = 0;
    uint32 constantParameters = 0;
    uint32 constantOperations = 0;
    // DBuffer 데칼을 받는 머티리얼은 그 버퍼 읽기도 픽셀의 조회로 센다(UE와 같다).
    material::MaterialResourceUse use{};
    // 명령 수와 셰이더 수를 물을 묶음이다.
    SharedPtr<const shader::DevelopmentMaterialBundle> bundle;
};

// out을 비우고 채운다. 그래프의 잘못은 오류가 아니라 errors다. 오류: prepared가 비었거나 형식
// 이름이 비었음 InvalidArgument, 번역의 시스템 오류, 할당 실패. 에디터 데이터 없는 빌드에서는
// Unsupported다.
ROCKS_MATERIALCOOK_API Result<void>
BuildMaterialPlatformStatistics(Allocator& allocator,
                                const MaterialPlatformStatisticsInputs& inputs,
                                MaterialPlatformStatistics& out) noexcept;

} // namespace rocks
