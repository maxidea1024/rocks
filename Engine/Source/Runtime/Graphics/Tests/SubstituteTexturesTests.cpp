#include <Graphics/SubstituteTextures.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::graphics;

// 모양과 값의 종류마다 번호가 하나씩이고 겹치지 않는다. 그 밖의 자리는 대체가 없다. 실제로 읽는
// 값은 Sandbox의 여러 텍스처 검사가 본다.
TEST(SubstituteTextures_EveryShapeAndValueHasItsOwn) {
    using Shape = shader::ShaderResourceShape;
    using Component = shader::ShaderComponentType;
    bool used[SubstituteTextureCount] = {};
    uint32 found = 0;
    for (uint32 shape = 0; shape < shader::ShaderResourceShapeCount; ++shape) {
        for (uint32 component = 0; component < shader::ShaderComponentTypeCount; ++component) {
            const auto kind = static_cast<Shape>(shape);
            const auto value = static_cast<Component>(component);
            const bool expected =
                (kind == Shape::Texture2D || kind == Shape::Texture2DArray ||
                 kind == Shape::Texture3D || kind == Shape::TextureCube ||
                 kind == Shape::TextureCubeArray) &&
                (value == Component::Float || value == Component::Uint || value == Component::Int);
            const uint32 index = SubstituteTextureIndex(kind, value);
            CHECK((index != NoSubstituteTexture) == expected);
            if (index < SubstituteTextureCount) {
                CHECK(!used[index]);
                used[index] = true;
                ++found;
            }
        }
    }

    CHECK(found == SubstituteTextureCount);
}

// 만들기 전에는 아무것도 없고, 빈 handle을 대체 텍스처로 보지 않는다.
TEST(SubstituteTextures_NothingBeforeCreation) {
    const SubstituteTextures textures;
    CHECK(textures.Find(shader::ShaderResourceShape::TextureCube,
                        shader::ShaderComponentType::Float) == TextureHandle{});
    CHECK(!textures.Contains(TextureHandle{}));
}
