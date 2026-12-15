#include <TestSupport/Test.h>
#include <UiRender/UiDistanceFieldConstants.h>
#include <UiRender/UiShaderTypes.h>

// 거리장 글자 셰이더 상수와 셰이더 등록 시험이다(Docs/Design/UiToolkit 49.2절 UO1a — UE
// ElementBatcher 3586–3599행). params는 (0.5 × pixelSpread, 0.5 × pixelSpread, bias, emSpread),
// params2.x는 MTSDF면 1이다.

namespace rocks::ui {

namespace distance_field_constants_file {

constexpr float PixelSpread = 8;
constexpr float HalfPixelSpread = 4;
constexpr float EmSpread = 0.25f;
constexpr float Bias = 0.6f;
constexpr float EmSize = 16;

const shader::ShaderTypeDesc* FindUiType(const shader::ShaderTypeName& name) noexcept {
    for (const shader::ShaderTypeDesc* type : UiShaderTypes()) {
        if (type->nameHash == name.hash) {
            return type;
        }
    }

    return nullptr;
}

} // namespace distance_field_constants_file

TEST(UiRender_DistanceFieldConstantsCarrySpreadBiasAndChannel) {
    const Vec4 screen{0.5f, -0.25f, -1, 1};
    DrawCommand command;
    command.distanceField.mode = PaintDistanceFieldMode::Sdf;
    command.distanceField.pixelSpread = distance_field_constants_file::PixelSpread;
    command.distanceField.emSpread = distance_field_constants_file::EmSpread;
    command.distanceField.bias = distance_field_constants_file::Bias;
    command.distanceField.emSize = distance_field_constants_file::EmSize;
    const UiDistanceFieldConstants single = MakeUiDistanceFieldConstants(screen, command);
    const Vec4 expectedParams{distance_field_constants_file::HalfPixelSpread,
                              distance_field_constants_file::HalfPixelSpread,
                              distance_field_constants_file::Bias,
                              distance_field_constants_file::EmSpread};
    CHECK((single.screen == screen));
    CHECK((single.params == expectedParams));
    // 한 채널 거리장(R8 Alpha 페이지)은 r을 읽는다.
    CHECK((single.params2 == Vec4{}));

    // MTSDF는 Sdf 모드(둥근 외곽선)에서 실제 거리 채널 a를 읽는다.
    command.distanceField.multichannel = true;
    const UiDistanceFieldConstants multi = MakeUiDistanceFieldConstants(screen, command);
    const Vec4 alphaChannel{1, 0, 0, 0};
    CHECK((multi.params == expectedParams));
    CHECK((multi.params2 == alphaChannel));
    CHECK(sizeof(UiDistanceFieldConstants) == UiDistanceFieldConstantBytes);
}

TEST(UiRender_DistanceFieldShaderTypesAreRegistered) {
    const shader::ShaderTypeDesc* vertex =
        distance_field_constants_file::FindUiType(UiDistanceFieldTextVertexType);
    const shader::ShaderTypeDesc* sdf =
        distance_field_constants_file::FindUiType(UiSdfTextPixelType);
    const shader::ShaderTypeDesc* msdf =
        distance_field_constants_file::FindUiType(UiMsdfTextPixelType);
    REQUIRE(vertex != nullptr);
    REQUIRE(sdf != nullptr);
    REQUIRE(msdf != nullptr);
    const StringView path = "/Engine/Private/Ui/UiDistanceFieldText.rsf";
    CHECK(vertex->sourcePath == path && sdf->sourcePath == path && msdf->sourcePath == path);
    CHECK(vertex->stage == shader::ShaderStageVertex);
    CHECK(sdf->stage == shader::ShaderStagePixel && msdf->stage == shader::ShaderStagePixel);
    CHECK(sdf->entryPoint == StringView("UiSdfTextPixel"));
    CHECK(msdf->entryPoint == StringView("UiMsdfTextPixel"));
}

} // namespace rocks::ui
