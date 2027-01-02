#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class PrefabLevelPlacements;
class PrefabWorld;
class World;
struct PrefabInstanceId;
struct PrefabInstanceRecord;

} // namespace rocks

// 레벨에 놓은 prefab 인스턴스를 찾는 도우미다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절).
namespace rocks::editor::detail {

// 인스턴스 하나를 가리킨다. 추적 항목의 id는 되살릴 때마다 바뀌므로 열쇠로 찾는다. 펼치지 못한
// 배치는 추적 항목이 없어 레벨과 지역 Guid로 찾는다.
struct PlacedPrefabTarget {
    // World 안 열쇠다(PrefabInstanceRecord::key).
    Guid key;
    ObjectHandle level{};
    Guid instanceGuid;
};

// World의 prefab 서비스다. 편집 세션이 배치의 원형 공급을 묶지 않은 World에는 없다.
struct PlacedPrefabServices {
    PrefabWorld* prefabs = nullptr;
    PrefabLevelPlacements* placements = nullptr;

    bool IsValid() const noexcept {
        return prefabs != nullptr && placements != nullptr;
    }
};

// 펼치지 못해 보관한 배치다.
struct KeptPlacedPrefab {
    PlacedPrefabTarget target;
    AssetId prefab{};
    // 레벨 좌표다.
    Transform transform{};
    Guid folder;
};

PlacedPrefabServices FindPlacedPrefabServices(const World& world) noexcept;

// record의 Actor 가운데 지금도 그 인스턴스의 것을 out 끝에 더한다(코드가 먼저 없앤 Actor는 뺀다).
// 오류: 할당 실패.
Result<void> AppendInstanceActors(const World& world, PrefabInstanceId id,
                                  const PrefabInstanceRecord& record,
                                  Array<ObjectHandle>& out) noexcept;

// target 인스턴스의 모든 객체를 nodes 끝에 더한다. 펼치지 못한 배치면 아무것도 더하지 않는다.
// 오류: CollectSubtree의 오류, 할당 실패.
Result<void> AppendInstanceNodes(World& world, const PrefabWorld& prefabs,
                                 const PlacedPrefabTarget& target,
                                 Array<ObjectHandle>& nodes) noexcept;

// actors를 보통 Actor와 인스턴스로 나눈다. 인스턴스의 Actor 하나는 인스턴스 전체를 뜻하고(E3) 같은
// 인스턴스는 한 번만 넣는다. 오류: 추적하지 않는 인스턴스의 Actor나 서비스가 없는 World의 인스턴스
// Actor Unsupported(Warning), 할당 실패. action은 그 Warning에 쓰는, 하려던 일이다("deleted").
Result<void> SplitPlacedActors(World& world, Span<const ObjectHandle> actors, StringView action,
                               Array<ObjectHandle>& plain,
                               Array<PlacedPrefabTarget>& instances) noexcept;

// level에 보관한 배치를 out 끝에 더한다. 오류: GetLevelInstanceGuid의 오류, 할당 실패.
Result<void> AppendKeptPlacements(const World& world, const PrefabLevelPlacements& placements,
                                  ObjectHandle level, Array<KeptPlacedPrefab>& out) noexcept;

// 열쇠마다 배치를 찾아 targets 끝에 더한다. 펼치지 못한 배치도 찾는다. 오류: 없는 열쇠 NotFound,
// 빈 열쇠나 겹친 열쇠 InvalidArgument, 할당 실패.
Result<void> FindPlacedTargets(World& world, const PlacedPrefabServices& services,
                               Span<const Guid> keys, Array<PlacedPrefabTarget>& targets) noexcept;

} // namespace rocks::editor::detail
