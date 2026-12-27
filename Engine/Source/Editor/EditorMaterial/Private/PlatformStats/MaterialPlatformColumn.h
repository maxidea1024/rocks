#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialCook/MaterialPlatformStatistics.h>
#include <MaterialSchema/MaterialQualityLevel.h>
#include <Object/AssetId.h>
#include <ShaderCompiler/DevelopmentShaderStatistics.h>

namespace rocks::editor {

struct MaterialPlatform;
struct MaterialPlatformShader;

// 견줄 머티리얼이나 인스턴스다.
struct MaterialPlatformSubject {
    explicit MaterialPlatformSubject(Allocator& allocator) noexcept : name(allocator) {
    }

    AssetId asset{};
    // 화면에 보일 에셋 이름이다.
    String name;
};

// 표의 열 하나다: 대상 하나를 셰이더 형식 하나와 품질 하나로 번역한 결과와 셰이더의 답이다.
struct MaterialPlatformColumn {
    explicit MaterialPlatformColumn(Allocator& allocator) noexcept
        : materialName(allocator), statistics(allocator), rows(allocator), errors(allocator),
          shaderErrors(allocator) {
    }

    // 번역하지 못했는가다. 그러면 errors가 까닭이다.
    bool IsBroken() const noexcept {
        return !statistics.IsReady();
    }

    bool HasErrors() const noexcept {
        return !errors.IsEmpty() || !shaderErrors.IsEmpty();
    }

    // 물었는데 답이 아직인가다.
    bool IsWaiting() const noexcept {
        return request.Get() != nullptr && answer.Get() == nullptr;
    }

    // 대상의 번호와 이름이다. 0은 창의 에셋이다.
    usize subject = 0;
    String materialName;
    // MaterialPlatforms의 것이다.
    const MaterialPlatform* platform = nullptr;
    material::MaterialQualityLevel quality = material::MaterialQualityLevel::High;
    rocks::MaterialPlatformStatistics statistics;
    // 물은 칸마다 MaterialPlatformStatsView::shaders의 번호다. 셰이딩 모델이 다른 대상은 같은
    // 셰이더를 다른 이름의 행에 보인다.
    Array<usize> rows;
    // 번역의 오류와, 셰이더를 맡기지 못한 까닭이다. "노드: 글"이다.
    Array<String> errors;
    // 답에 든 셰이더의 오류다. 모양은 같다.
    Array<String> shaderErrors;
    // 번역하지 못했으면 null이다.
    SharedPtr<const shader::ShaderStatisticsRequest> request;
    SharedPtr<const shader::ShaderStatisticsAnswer> answer;
};

// 표를 만들 재료다. 가리키는 것은 부르는 동안만 산다.
struct MaterialPlatformStatsView {
    // 행이 될 셰이더다. 모든 열의 것을 합쳤다.
    Span<const MaterialPlatformShader> shaders;
    Span<const MaterialPlatformColumn> columns;
    // 표에는 없고 오류만 알리는 열이다(MaterialDerivedInstanceStats::Compile의 파생 인스턴스).
    Span<const MaterialPlatformColumn> checked;
    // 고른 형식과 품질이 하나라도 있는가다.
    bool hasPlatform = true;
    bool hasQuality = true;
    // 셰이더를 컴파일해 답할 쪽이 있는가다.
    bool isServed = true;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
