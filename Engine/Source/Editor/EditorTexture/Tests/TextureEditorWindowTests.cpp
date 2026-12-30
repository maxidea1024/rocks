#include "../Private/TextureEditorWindow.h"
#include "../Private/TextureViewState.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/EngineShaderTypes.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.h>

// 텍스처 창의 처음 값 시험이다(Docs/Design/TextureEditor.ko.md 3장 2).
namespace texture_editor_window_tests_file {

using namespace rocks;

// 알파가 뜻이 없는 압축은 색 채널만 켠 채 연다(UE FTextureEditorToolkit). 알파까지 켜면 알파가
// 0인 텍스처가 투명하게 보여 빈 창으로 오해한다.
TEST(TextureEditor_InitialChannels) {
    SystemAllocator allocator;
    const TextureCompressionSettings colorOnly[] = {
        TextureCompressionSettings::Normalmap,
        TextureCompressionSettings::Grayscale,
        TextureCompressionSettings::Displacementmap,
        TextureCompressionSettings::VectorDisplacementmap,
        TextureCompressionSettings::Alpha,
        TextureCompressionSettings::DistanceFieldFont};
    Texture texture(allocator);
    for (TextureCompressionSettings settings : colorOnly) {
        texture.compressionSettings = settings;
        CHECK(editor::InitialTextureChannels(texture, false) ==
              render::TextureInspectorColorChannels);
    }

    texture.compressionSettings = TextureCompressionSettings::Default;
    CHECK(editor::InitialTextureChannels(texture, false) == editor::TextureViewAllChannels);
    CHECK(editor::InitialTextureChannels(texture, true) == render::TextureInspectorColorChannels);
    texture.compressionNoAlpha = 1;
    CHECK(editor::InitialTextureChannels(texture, false) == render::TextureInspectorColorChannels);
}

} // namespace texture_editor_window_tests_file
