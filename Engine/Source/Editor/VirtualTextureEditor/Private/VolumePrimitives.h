#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 볼륨이 볼 물체를 모으는 기준이다(Docs/Design/VirtualTexture 9.1.1절). texture를 목록에 가진
// 물체와, alignActor나 alignTerrain에 든 물체 모두를 모은다.
struct VolumeSources {
    AssetId texture;
    ObjectHandle alignActor;
    Optional<Guid> alignTerrain;
};

// actor의 등록된 물체 가운데 sources에 맞는 것을 out에 더한다. 에디터에만 있는 것은 뺀다.
// components는 부르는 쪽이 돌려쓰는 칸이다. 객체를 빌리는 범위(ObjectAccessScope) 안에서 부른다.
Result<void> CollectActorPrimitives(World& world, const VolumeSources& sources, ObjectHandle actor,
                                    Array<ObjectHandle>& components,
                                    Array<ObjectHandle>& out) noexcept;

// primitive가 가상 텍스처의 페이지에 그려지는 종류인지다. 지형과, 스킨하지 않는 메시다. 오류:
// 객체를 읽지 못함.
Result<bool> CanDrawToVirtualTexture(World& world, ObjectHandle primitive) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
