#pragma once

#include <Base/Compiler.h>
#include <LevelAssets/LevelAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 레벨 하나의 정적 메시들을 같은 것끼리 인스턴스로 묶어 가진 Actor다(UE APackedLevelActor —
// Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43절). 묶음마다 InstancedStaticMeshComponent
// 하나가 root에 항등으로 붙는다. 컴포넌트는 편집기 도구(LevelMeshBatching 모듈)가 sourceLevel을
// 읽어 만들며, 직접 고친 값은 다시 묶을 때 사라진다. 게임에서는 원본 레벨을 읽지 않는다.
//
// LevelInstanceActor와 다르다: 그것은 레벨을 통째로 읽고, 이것은 구운 메시만 가진다. 그래서 빛,
// 스크립트처럼 정적 메시가 아닌 것은 여기에 없다.
//
// 사용 예: 집 레벨을 한 번 묶어 prefab으로 저장하고 도시 레벨에 여러 채 놓는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_LEVELASSETS_API LevelMeshBatchActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelMeshBatchActor(Allocator& allocator) noexcept;
    ~LevelMeshBatchActor() noexcept override;

    // 선언 root의 기본값을 정한다(Mobility Static — Docs/Design/Prefab 10.2절).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 묶은 원본 레벨이다(편집기에만 있다 — 쿠킹 결과에 없다). 비면 다시 묶을 수 없다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Mesh Batch",
                   Help = "Level whose static meshes were batched into this actor.")
    SoftObjectRef<LevelAsset> sourceLevel;

    // 묶음 내용에서 유도한 key다(16.43.2절 MB13). 도구가 쓰고, 같으면 prefab을 다시 쓰지 않는다.
    ROCKS_PROPERTY(EditorOnly, DisplayOnly, Advanced, Category = "Mesh Batch",
                   Help = "Identifies the batched content. Written by the batching tool.")
    Guid batchKey;
#endif

protected:
    // 묶음 컴포넌트가 붙는 root다(선언 subobject — SpawnActor가 만들고 Spawn Transform이 붙는다).
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;
};

} // namespace rocks
