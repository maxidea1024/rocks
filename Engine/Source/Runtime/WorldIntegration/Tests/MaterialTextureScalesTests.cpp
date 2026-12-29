#include "../Private/Materials/MaterialTextureScales.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼의 artifact 전체에서 텍스처마다의 배율을 모으는 계산의 시험이다(Docs/Design/
// TextureStreaming 5.7.6절 5)). 배율 하나의 계산은 MaterialSchema의 시험이 본다.
using namespace rocks;

namespace rocks::material_texture_scales_tests_file {

using material::MaterialTextureKind;
using material::MaterialTextureSampleKind;

constexpr uint32 TextureCount = 3;

// 메시 UV의 channel을 scale배로 읽는 표본이다. 텍스처 번호는 slot이다.
material::MaterialTextureSample Sample(uint32 slot, uint8 channel, float scale) noexcept {
    material::MaterialTextureSample sample;
    sample.texture = slot;
    sample.kind = MaterialTextureSampleKind::Measured;
    sample.uvChannel = channel;
    sample.slopes[0] = scale;
    sample.slopes[3] = scale;
    return sample;
}

material::MaterialTextureSample Sample(uint32 slot, MaterialTextureSampleKind kind) noexcept {
    material::MaterialTextureSample sample;
    sample.texture = slot;
    sample.kind = kind;
    return sample;
}

// 머티리얼 기술 하나다. artifact마다 slot과 표본을 더한다.
struct ScaleInput {
    explicit ScaleInput(uint32 artifactCount) noexcept : artifacts(system), parameters(system) {
        for (uint32 index = 0; index < artifactCount; ++index) {
            CHECK(artifacts.TryEmplaceBack(system));
        }
    }

    // 텍스처를 바로 가리키는 slot을 더한다.
    void AddSlot(uint32 artifact, uint32 texture,
                 MaterialTextureKind kind = MaterialTextureKind::Texture2D) noexcept {
        material::MaterialTextureSlot slot;
        slot.kind = kind;
        slot.texture = texture;
        slot.parameter = material::NoMaterialReference;
        CHECK(artifacts[artifact].textures.TryPushBack(slot));
    }

    // 텍스처 파라미터를 읽는 slot을 더한다. slot의 번호는 쓰이지 않아야 하므로 틀린 값을 둔다.
    void AddParameterSlot(uint32 artifact, uint32 parameter) noexcept {
        material::MaterialTextureSlot slot;
        slot.source = material::MaterialTextureSource::Parameter;
        slot.kind = MaterialTextureKind::Texture2D;
        slot.texture = 0;
        slot.parameter = parameter;
        CHECK(artifacts[artifact].textures.TryPushBack(slot));
    }

    void AddParameter(material::MaterialParameterType type, uint32 texture, double value) noexcept {
        REQUIRE(parameters.TryEmplaceBack(system));
        parameters.Last().type = type;
        parameters.Last().texture = texture;
        parameters.Last().defaults[0] = value;
    }

    void AddSample(uint32 artifact, const material::MaterialTextureSample& sample) noexcept {
        CHECK(artifacts[artifact].textureSamples.TryPushBack(sample));
    }

    Result<void> Build(Array<MaterialTextureScale>& out) const noexcept {
        render::RenderMaterialDesc desc;
        desc.artifacts = artifacts.View();
        desc.parameters = parameters.View();
        desc.referencedTextureCount = TextureCount;
        return BuildMaterialTextureScales(desc, out);
    }

    // 결과가 순서까지 expected와 같은지 본다.
    bool Gives(Span<const MaterialTextureScale> expected) const noexcept {
        SystemAllocator memory;
        Array<MaterialTextureScale> scales(memory);
        if (!Build(scales) || scales.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (!(scales[index] == expected[index])) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator system;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialParameterInfo> parameters;
};

} // namespace rocks::material_texture_scales_tests_file

using namespace rocks::material_texture_scales_tests_file;

// 텍스처와 채널마다 하나이고, 모든 artifact와 slot에서 가장 작은 배율이다. 채널이 다르면 따로
// 남는다.
TEST(WorldIntegration_MaterialTextureScalesKeepTheSmallest) {
    ScaleInput input(2);
    input.AddSlot(0, 1);
    input.AddSlot(0, 2);
    // 같은 텍스처를 가리키는 다른 slot이다.
    input.AddSlot(0, 1);
    input.AddSample(0, Sample(0, 0, 4.0f));
    input.AddSample(0, Sample(0, 1, 8.0f));
    input.AddSample(0, Sample(1, 0, 3.0f));
    input.AddSample(0, Sample(2, 0, 6.0f));
    const MaterialTextureScale first[] = {{1, 0, 4.0}, {1, 1, 8.0}, {2, 0, 3.0}};
    CHECK(input.Gives(first));

    // 다른 품질의 artifact가 더 크게도, 더 작게도 읽는다.
    input.AddSlot(1, 1);
    input.AddSlot(1, 2);
    input.AddSample(1, Sample(0, 0, 0.5f));
    input.AddSample(1, Sample(1, 0, 9.0f));
    const MaterialTextureScale both[] = {{1, 0, 0.5}, {1, 1, 8.0}, {2, 0, 3.0}};
    CHECK(input.Gives(both));
}

// 재지 않은 표본은 배율이 0이고, 0은 어떤 배율보다 작다. 읽지 않는 텍스처와 sparse volume texture는
// 결과에 없다. 참조할 것이 없는 머티리얼은 빈 결과다.
TEST(WorldIntegration_MaterialTextureScalesSkipWhatIsNotRead) {
    const ScaleInput nothing(0);
    CHECK(nothing.Gives({}));

    ScaleInput input(2);
    input.AddSlot(0, 0);
    input.AddSlot(0, 1);
    // SVT와 런타임 가상 텍스처의 번호는 다른 표의 것이라 텍스처 2, 0과 겹쳐도 상관이 없다.
    input.AddSlot(0, 2, MaterialTextureKind::SparseVolumeTexture);
    input.AddSlot(0, 0, MaterialTextureKind::RuntimeVirtualTexture);
    input.AddSample(0, Sample(0, MaterialTextureSampleKind::NotSampled));
    input.AddSample(0, Sample(1, 0, 2.0f));
    input.AddSample(0, Sample(2, 0, 2.0f));
    input.AddSample(0, Sample(3, 0, 2.0f));
    const MaterialTextureScale measured[] = {{1, 0, 2.0}};
    CHECK(input.Gives(measured));

    input.AddSlot(1, 1);
    input.AddSample(1, Sample(0, MaterialTextureSampleKind::Unmeasured));
    const MaterialTextureScale unknown[] = {{1, 0, 0.0}};
    CHECK(input.Gives(unknown));
}

// 파라미터 slot은 파라미터의 지금 텍스처를 쓰고, 좌표에 곱한 파라미터의 지금 값이 배율에 든다.
TEST(WorldIntegration_MaterialTextureScalesFollowParameters) {
    ScaleInput input(1);
    input.AddParameter(material::MaterialParameterType::Texture, 2, 0.0);
    input.AddParameter(material::MaterialParameterType::Scalar, material::NoMaterialReference, 5.0);
    input.AddParameterSlot(0, 0);
    material::MaterialTextureSample sample = Sample(0, 0, 2.0f);
    sample.factorCount = 2;
    input.AddSample(0, sample);
    material::MaterialTextureSampleFactor factors[2];
    factors[1].row = 1;
    REQUIRE(input.artifacts[0].textureSampleFactors.TryAppend(factors));
    REQUIRE(input.artifacts[0].parameters.TryPushBack(1));
    const MaterialTextureScale before[] = {{2, 0, 10.0}};
    CHECK(input.Gives(before));

    input.parameters[0].texture = 1;
    input.parameters[1].defaults[0] = 0.25;
    const MaterialTextureScale after[] = {{1, 0, 0.5}};
    CHECK(input.Gives(after));

    // 텍스처가 빈 파라미터는 읽는 텍스처가 없다.
    input.parameters[0].texture = material::NoMaterialReference;
    CHECK(input.Gives({}));
}

// 범위를 벗어난 번호는 그 표본만 버린다. 렌더러가 artifact를 검증하기 전에 부르기 때문이다.
TEST(WorldIntegration_MaterialTextureScalesIgnoreWrongIndices) {
    ScaleInput input(1);
    input.AddSlot(0, TextureCount);
    input.AddParameterSlot(0, 7);
    input.AddSlot(0, 0);
    input.AddSample(0, Sample(0, 0, 2.0f));
    input.AddSample(0, Sample(1, 0, 2.0f));
    input.AddSample(0, Sample(3, 0, 2.0f));
    input.AddSample(0, Sample(2, 0, 2.0f));
    const MaterialTextureScale valid[] = {{0, 0, 2.0}};
    CHECK(input.Gives(valid));
}

// 전에 있던 결과는 지운다. 메모리가 모자라면 비어 있는 채로 오류를 준다.
TEST(WorldIntegration_MaterialTextureScalesReplaceTheOutput) {
    ScaleInput input(1);
    input.AddSlot(0, 0);
    input.AddSlot(0, 1);
    input.AddSample(0, Sample(0, 0, 2.0f));
    input.AddSample(0, Sample(1, 0, 3.0f));
    SystemAllocator system;
    test::NFailAllocator gate(system);
    Array<MaterialTextureScale> scales(gate);
    gate.FailFromAttempt(1);
    auto failed = input.Build(scales);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory && scales.IsEmpty());

    gate.DisableFailure();
    // 이번 결과와 겹치지 않는 옛 항목이다.
    REQUIRE(scales.TryPushBack({.texture = 2, .uvChannel = 7, .scale = 1.0}));
    REQUIRE(input.Build(scales));
    CHECK(scales.Size() == 2 && scales[0].texture == 0 && scales[1].texture == 1);

    // 담을 자리보다 많아지는 도중에 실패해도 앞의 것이 남지 않는다.
    for (uint8 channel = 1; channel < 8; ++channel) {
        input.AddSample(0, Sample(0, channel, 2.0f));
        input.AddSample(0, Sample(1, channel, 2.0f));
    }

    gate.FailFromAttempt(1);
    failed = input.Build(scales);
    CHECK(!failed && scales.IsEmpty());
}
