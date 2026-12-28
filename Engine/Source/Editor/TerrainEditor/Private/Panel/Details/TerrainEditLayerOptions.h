#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;
struct TerrainPatchLayerEntry;

namespace editor {

class InspectorLayoutBuilder;

} // namespace editor

// Inspector에서 지형의 edit layer 하나를 가리키는 칸에 고를
// layer들이다(Docs/Design/Terrain 15.11절, 18.10.3절). 값은 layer의 GUID 글(36자)이고 보이는 글은
// layer의 이름이다.
//
// 사용 예(배치 안에서):
//   (void)TerrainEditLayerOptions::Add(layout, allocator, "editLayer",
//                                      TerrainEditLayerOptions::ForPatches(), Move(openWorld));
//
// 게임 스레드 전용이다. Read와 Describe를 부르는 동안 대상이나 지형을 빌리고 있지 않아야 한다.
class TerrainEditLayerOptions final {
public:
    // 대상에서 지형을 찾고 그 지형에서 고를 layer를 읽는 법이다.
    struct Source {
        // 대상이 가리키는 지형이다. 없으면 null이다.
        Result<ObjectHandle> (*findTerrain)(World&, ObjectHandle) noexcept = nullptr;
        // 지형에서 고를 수 있는 layer를 지형의 차례로 out 뒤에 더한다.
        Result<void> (*listLayers)(World&, ObjectHandle,
                                   Array<TerrainPatchLayerEntry>&) noexcept = nullptr;
    };

    // 지형 패치의 패치 layer다.
    static Source ForPatches() noexcept;
    // 스크립트 brush를 받는 layer다.
    static Source ForScriptBrushes() noexcept;

    // openWorld는 대상이 있는 편집 World를 준다. 없으면 null이고, 그때는 지금 값만 보인다.
    TerrainEditLayerOptions(const Source& source, Delegate<World*()>&& openWorld) noexcept
        : source_(source), openWorld_(Move(openWorld)) {
    }

    // layout의 Guid 필드 field를 이 후보의 콤보로 바꾼다. 비우는 항목도 있다. 오류:
    // InspectorLayoutBuilder::SetFieldOptions의 것, 할당 실패.
    static Result<void> Add(editor::InspectorLayoutBuilder& layout, Allocator& allocator,
                            StringView field, const Source& source,
                            Delegate<World*()>&& openWorld) noexcept;

    // targets가 모두 가리키는 지형의 layer를 out 뒤에 더한다(지형의 차례). 지형이 서로 다르거나
    // 찾지 못한 대상이 있으면 더하지 않는다. 오류: 대상이나 지형을 읽지 못함, 할당 실패.
    Result<void> Read(Array<String>& out) const noexcept;

    // GUID 글 layer의 이름이다. targets가 가리키는 지형에 그런 layer가 없으면 "Layer Not Found"다.
    // 오류: Read와 같다.
    Result<void> Describe(StringView layer, String& out) const noexcept;

    // Inspector가 보이는 대상들이다.
    Array<ObjectHandle> targets{TerrainAllocator()};

private:
    Source source_;
    Delegate<World*()> openWorld_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
