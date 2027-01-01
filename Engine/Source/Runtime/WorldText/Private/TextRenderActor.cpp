#include <Base/Compiler.h>
#include <World/Editor/EditorSpriteIds.h>
#include <WorldText/TextRenderActor.h>

// 월드 글자 Actor다(Docs/Design/Font 18.3절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
AssetId TextRenderActor::RootEditorSprite() const noexcept {
    return editor_sprites::TextRenderActor;
}
#endif

} // namespace rocks
