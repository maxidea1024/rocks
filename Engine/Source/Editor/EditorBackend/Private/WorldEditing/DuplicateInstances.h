#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateEntityIds.h"
#include "PlacedPrefabLookup.h"

#include <EditorBackend/WorldEditing/PlacedPrefabs.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Prefab/PrefabInstance.h>
#include <PrefabEditor/PrefabPlacementCopy.h>

namespace rocks {

class PrefabPlacementSync;
class World;

} // namespace rocks

namespace rocks::editor::detail {

class ActorLabelSet;

// 보통 Actor와 함께 복제하는 prefab 인스턴스들이다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md
// 16.45.20절). Capture → AddEntityIds → RemapEntities → Spawn 차례로 부른다. Capture 뒤부터
// 객체가 이 인스턴스들의 것인지, 사본에 짝이 있는지 물을 수 있고, Spawn 뒤부터 짝을 준다. 게임
// 스레드 전용이다.
class DuplicateInstances {
public:
    DuplicateInstances(Allocator& allocator, World& world) noexcept;

    DuplicateInstances(const DuplicateInstances&) = delete;
    DuplicateInstances& operator=(const DuplicateInstances&) = delete;

    bool IsEmpty() const noexcept {
        return copies_.IsEmpty();
    }

    // sources의 지금 상태를 뜬다. World를 바꾸지 않는다. 실패하면 failure(null 가능)에 그 자리와
    // 까닭을 둔다. action은 Warning에 쓰는, 하려던 일이다. 오류: 사라진 인스턴스 StaleHandle,
    // 그대로 복제할 수 없는 인스턴스(밖에 붙음, 밖을 가리킴, 기록하지 못하는 값)
    // Unsupported(Warning 로그), CapturePrefabPlacementCopy의 오류, 할당 실패.
    Result<void> Capture(PrefabPlacementSync& sync, const PlacedPrefabServices& services,
                         Span<const PlacedPrefabTarget> sources,
                         PlacedPrefabFailure* failure = nullptr,
                         StringView action = "duplicated") noexcept;

    // 뜬 기록이 ids의 Actor를 가리키는 첫 인스턴스의 색인이다. 없으면 IndexNone이다. 오류:
    // 손상된 값, 할당 실패.
    Result<usize> FindReferenceTo(const DuplicateEntityIds& ids) const noexcept;

    Result<void> AddEntityIds(DuplicateEntityIds& ids) const noexcept;
    // index번째 사본의 이름을 겹치지 않게 짓는다. 이름이 없으면 그대로 둔다. 오류: 할당 실패.
    Result<void> MakeLabel(usize index, ActorLabelSet& labels) noexcept;
    // 뜬 기록 안의 SoftEntityId가 함께 만들 사본을 가리키게 한다.
    Result<void> RemapEntities(const DuplicateEntityIds& ids) noexcept;

    // 사본을 모두 offset(World 좌표, cm)만큼 옮겨 놓는다. 실패하면 앞서 놓은 사본이 남는다.
    // Targets가 가리키는 것을 부르는 쪽이 없앤다.
    Result<void> Spawn(const PlacedPrefabServices& services, const Vec3d& offset) noexcept;

    // 놓을 사본이다. Spawn 전에도 정해져 있다.
    Span<const PlacedPrefabTarget> Targets() const noexcept {
        return targets_.View();
    }

    // object가 복제하는 인스턴스의 객체인지다. 사본에 짝이 없는 객체도 참이다.
    bool Contains(ObjectHandle object) const noexcept {
        return objects_.Contains(object);
    }

    // object가 든 인스턴스의 색인이다. 복제하는 인스턴스의 객체가 아니면 IndexNone이다.
    usize IndexOf(ObjectHandle object) const noexcept;

    // object의 짝이 사본에 생기는지다. 저장하지 않는 객체는 짝이 없다.
    bool HasCopy(ObjectHandle object) const noexcept;

    // object의 짝이다. 없거나 Spawn 전이면 null이다.
    ObjectHandle FindCopy(ObjectHandle object) const noexcept;

    // 모든 짝이다(Spawn 뒤, 원본의 차례).
    Span<const ObjectReplacement> Pairs() const noexcept {
        return pairs_.View();
    }

private:
    Result<void> CaptureOne(PrefabPlacementSync& sync, const PlacedPrefabServices& services,
                            const PlacedPrefabTarget& source,
                            PlacedPrefabRefusal& refusal) noexcept;
    // 인스턴스의 루트가 지금 인스턴스 밖에 붙어 있는지다.
    Result<bool> IsAttachedOutside(const PlacedPrefabServices& services,
                                   const PrefabInstanceRecord& record) const noexcept;

    Allocator& allocator_;
    World& world_;
    Array<UniquePtr<PrefabPlacementCopy>> copies_;
    Array<PlacedPrefabTarget> targets_;
    // 원본 인스턴스의 모든 객체와 그 copies_ 색인이다.
    HashMap<ObjectHandle, uint32> objects_;
    Array<ObjectReplacement> pairs_;
    HashMap<ObjectHandle, ObjectHandle> made_;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
