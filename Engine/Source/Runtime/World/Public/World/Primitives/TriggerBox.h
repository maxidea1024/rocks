#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Actor.h>
#include <World/Primitives/TriggerBase.h>

namespace rocks {

// 상자 Trigger다(UE ATriggerBox). root는 BoxComponent(extent 40)다.
ROCKS_CLASS()
class ROCKS_WORLD_API TriggerBox : public TriggerBase {
    ROCKS_GENERATED_BODY()

public:
    explicit TriggerBox(Allocator& allocator) noexcept : TriggerBase(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId RootEditorSprite() const noexcept override;
#endif

    // 선언 root BoxComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다. 파괴되면 null).
    ObjectHandle CollisionComponentHandle() const noexcept override {
        return collisionComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> collisionComponent;
};

} // namespace rocks
