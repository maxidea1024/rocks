#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>

// 내보낼 나무의 충돌을 쓴다(Docs/Design/Foliage 19.6절).
namespace rocks::plant {

// draft의 캡슐 가운데 bone의 것을 collision 뒤에 더한다. 정적 메시면 bone은 None이다.
//
// 오류: 회전을 각으로 바꿀 수 없음, 할당 실패.
Result<void> AddPlantCapsules(const PlantExportDraft& draft, uint32 bone,
                              SimpleCollision& collision) noexcept;

// 물리 에셋의 몸을 draft의 것으로 바꾸고 이음과 충돌하지 않는 쌍을 비운다.
//
// 오류: 이름을 등록하지 못함, ValidatePhysicsAsset의 것, 할당 실패. 실패하면 에셋은 일부만 바뀌었을
// 수 있다.
Result<void> WritePlantPhysics(const PlantExportDraft& draft, StringView path,
                               ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle physics) noexcept;

// 에셋에 적힌 충돌의 해시다. 형상이 하나도 없으면 0이다. 사람이 고쳤는지 볼 때 내보낸 뒤의 것과
// 견준다. 이음과 쌍을 더한 것도 고친 것이다.
ContentHash HashPlantCollision(const SimpleCollision& collision) noexcept;
// 오류: 본의 이름을 읽지 못함.
Result<ContentHash> HashPlantCollision(const PhysicsAsset& physics, NamePool& names) noexcept;

} // namespace rocks::plant
