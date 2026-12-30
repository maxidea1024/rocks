#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundArrayElementCell.h"

#include "SoundValueField.h"

#include <Core/Text/String.h>
#include <Inspector/InspectorValueEditors.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>

namespace rocks::editor {

namespace {

// 노드 종류 이름의 필드다(GraphNodeObject::nodeType).
constexpr StringView NodeTypeField = "nodeType";

Result<InspectorValueCell> MakeElementCell(const InspectorValueArgs& args) noexcept {
    using Cell = Result<InspectorValueCell>;
    FieldValue type(args.allocator);
    auto read = args.handle.ReadTarget(NodeTypeField, type);
    if (!read) {
        return Cell::Failure(read.Error());
    }

    // 배치는 값 타입이 같은 노드에만 값 행을 둔다. 종류가 섞였으면(변수의 Get과 Set) 어느 것이든
    // 같은 타입이다.
    String name(args.allocator);
    if (auto named = args.handle.NameText(type.name, name); !named) {
        return Cell::Failure(named.Error());
    }

    const soundgraph::SoundDocumentNodeType* found =
        soundgraph::FindSoundDocumentNodeType(name.View());
    const StringView member =
        found != nullptr ? SoundValueField(SoundValueElementType(found->valueType)) : StringView();
    return member.IsEmpty() ? Cell::Failure(ErrorCode::NotFound) : MakeMemberCell(args, member);
}

} // namespace

Result<void> RegisterSoundArrayElementCell(InspectorValueEditors& editors) noexcept {
    return editors.RegisterStruct(
        GeneratedType<soundgraph::SoundArrayElementValue>::Id(), SoundArrayElementCellOwner,
        &MakeElementCell, {.showMembers = false, .valueWidth = ui::PropertyGridAssetValueWidth});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
