// 가상 텍스처 상태 행의 글(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsTexts.h"
#include "VirtualTextureStatusTexts.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// 목록의 칸마다 나오는 문제의 글이다. EntryUnsaved부터 EntryHasNoOutput까지의 차례이고 모두 칸의
// 번호({Index})를 쓴다.
constexpr TextLiteral StatusEntryTexts[] = {
    Loc("VirtualTextureEditor.Status.EntryUnsaved",
        "Draw In Virtual Textures [{Index}]: the virtual texture has never been saved. Save it to "
        "use it "
        "in the level."),
    Loc("VirtualTextureEditor.Status.EntryNoVolume",
        "Draw In Virtual Textures [{Index}]: no volume in the level uses this virtual texture."),
    Loc("VirtualTextureEditor.Status.EntryVolumeNotUsed",
        "Draw In Virtual Textures [{Index}]: the volume of this virtual texture is not used. "
        "Select the "
        "volume to see why."),
    Loc("VirtualTextureEditor.Status.EntryOutside",
        "Draw In Virtual Textures [{Index}]: this is outside the volume of the virtual texture."),
    Loc("VirtualTextureEditor.Status.EntryNoOutput",
        "Draw In Virtual Textures [{Index}]: no material writes the values that this virtual "
        "texture "
        "stores. Add a Runtime Virtual Texture Output node to the material.")};
constexpr usize FirstStatusEntry = static_cast<usize>(VirtualTextureStatusProblem::EntryUnsaved);
constexpr usize StatusEntryCount = sizeof(StatusEntryTexts) / sizeof(StatusEntryTexts[0]);
static_assert(FirstStatusEntry + StatusEntryCount ==
              static_cast<usize>(VirtualTextureStatusProblem::NotVisible));

// 나머지 문제의 글이다. 칸의 문제를 뺀 VirtualTextureStatusProblem의 차례이고 인자가 없다.
constexpr TextLiteral StatusTargetTexts[] = {
    Loc("VirtualTextureEditor.Status.NoTexture", "This volume has no virtual texture."),
    Loc("VirtualTextureEditor.Status.Unsaved",
        "The virtual texture has never been saved. Save it to use it in the level."),
    Loc("VirtualTextureEditor.Status.Scale",
        "The scale must be greater than 0 on every axis. The volume is not used."),
    Loc("VirtualTextureEditor.Status.Replaced",
        "Another volume of the same virtual texture was added later and is used instead of this "
        "one."),
    Loc("VirtualTextureEditor.Status.MissesTerrain",
        "The volume does not cover the whole terrain it is aligned to. Increase the Tile Count of "
        "the virtual texture or turn off Snap Bounds To Terrain, then press Set Bounds."),
    Loc("VirtualTextureEditor.Status.Scalability",
        "Scalability can lower the tile count of this volume. The texels then no longer lie on "
        "the vertices of the terrain."),
    Loc("VirtualTextureEditor.Status.NothingDraws",
        "No primitive inside the volume draws to this virtual texture."),
    Loc("VirtualTextureEditor.Status.UndrawableKind",
        "This kind of primitive cannot draw to virtual textures."),
    Loc("VirtualTextureEditor.Status.NotVisible",
        "This is not drawn anywhere. The main pass leaves it out and no virtual texture draws "
        "it.")};
static_assert(sizeof(StatusTargetTexts) / sizeof(StatusTargetTexts[0]) + StatusEntryCount ==
              VirtualTextureStatusProblemCount);

Text StatusIssueText(const VirtualTextureStatusIssue& issue) noexcept {
    const usize problem = static_cast<usize>(issue.problem);
    if (problem < FirstStatusEntry) {
        return Text(StatusTargetTexts[problem]);
    }

    const usize entry = problem - FirstStatusEntry;
    if (entry < StatusEntryCount) {
        return StatusEntryTexts[entry].Format({{"Index", uint64{issue.element}}});
    }

    return Text(StatusTargetTexts[problem - StatusEntryCount]);
}

} // namespace

Text VirtualTextureStatusText(Span<const VirtualTextureStatusIssue> issues) noexcept {
    Text message;
    for (const VirtualTextureStatusIssue& issue : issues) {
        message = AddTextLine(Move(message), StatusIssueText(issue));
    }

    return message;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
