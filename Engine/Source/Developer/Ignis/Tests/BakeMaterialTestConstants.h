#pragma once

#include "../Private/Material/BakeMaterialConstantBlock.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialReferenceIndex.h>

// 손으로 만든 모듈의 상수 블록이다(Docs/Design/Ignis 14.9.3절 "상수 블록"). 파라미터 테이블은
// 모듈의 기본값이고 연결은 번호 그대로다(파라미터 i → 테이블 i, 텍스처는 모두 0). 만들기와 평가는
// 굽기와 같은 두 함수(MakeBakeMaterialConstants·EvaluateBakeMaterialConstants)다.
//
// 사용 예:
//   Array<float> floats(allocator);
//   TestConstantOptions options;
//   options.profileRow = 51;
//   REQUIRE(EvaluateTestConstants(allocator, module, options, floats).IsOk());
namespace rocks::bake_material_test {

struct TestConstantOptions {
    // 텍스처 slot마다의 크기다. 비었으면 모두 {0, 0, 0}이다.
    Span<const material::MaterialTextureExtent> textures;
    // 크기가 꼭 있어야 하는 slot이다.
    Span<const uint32> sizedTextures;
    uint32 profileRow = bake_material::BakeSubsurfaceProfileRow;
};

// module의 상수 부분을 program에, 기본값 파라미터 테이블을 parameters에 만든다.
inline Result<void> MakeTestConstants(Allocator& allocator, const material::IrModule& module,
                                      material::MaterialArtifact& program,
                                      Array<material::MaterialParameterInfo>& parameters) noexcept {
    parameters.Clear();
    Array<uint32> parameterLinks(allocator);
    for (const material::IrParameter& parameter : module.Parameters()) {
        if (auto linked = parameterLinks.TryPushBack(static_cast<uint32>(parameters.Size()));
            !linked) {
            return linked;
        }

        material::MaterialParameterInfo info(allocator);
        info.key.parameterId = parameter.id;
        info.type = static_cast<material::MaterialParameterType>(parameter.kind);
        for (uint32 component = 0; component < material::MaterialParameterComponents; ++component) {
            info.defaults[component] = parameter.defaults[component];
        }

        if (auto pushed = parameters.TryPushBack(Move(info)); !pushed) {
            return pushed;
        }
    }

    Array<uint32> textureLinks(allocator);
    Array<uint32> textureParameters(allocator);
    for (const material::IrTexture& texture : module.Textures()) {
        if (auto linked = textureLinks.TryPushBack(0); !linked) {
            return linked;
        }

        const uint32 parameter = texture.source == material::IrTextureSource::Parameter
                                     ? 0
                                     : material::NoMaterialReference;
        if (auto linked = textureParameters.TryPushBack(parameter); !linked) {
            return linked;
        }
    }

    MaterialArtifactLinks links;
    links.parameters = parameterLinks.View();
    links.textures = textureLinks.View();
    links.textureParameters = textureParameters.View();
    return bake_material::MakeBakeMaterialConstants(allocator, module, links, program);
}

// module의 상수 블록 float를 out에 채운다.
inline Result<void> EvaluateTestConstants(Allocator& allocator, const material::IrModule& module,
                                          const TestConstantOptions& options,
                                          Array<float>& out) noexcept {
    material::MaterialArtifact program(allocator);
    Array<material::MaterialParameterInfo> parameters(allocator);
    if (auto made = MakeTestConstants(allocator, module, program, parameters); !made) {
        return made;
    }

    Array<material::MaterialTextureExtent> unknown(allocator);
    if (auto sized = unknown.TryResize(program.textures.Size()); !sized) {
        return sized;
    }

    bake_material::BakeMaterialConstantInputs inputs;
    inputs.program = &program;
    inputs.parameters = parameters.View();
    inputs.textures = options.textures.Size() > 0 ? options.textures : unknown.View();
    inputs.sizedTextures = options.sizedTextures;
    inputs.profileRow = options.profileRow;
    return bake_material::EvaluateBakeMaterialConstants(allocator, inputs, out);
}

} // namespace rocks::bake_material_test
