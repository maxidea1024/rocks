#pragma once

#include "SavedFields.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TypeLease;
class World;

} // namespace rocks

// World에 있는 객체 하나의 지금 저장할 값을 읽는 일이다(Docs/Design/SaveGame.ko.md 7.1절 SV-D39).
namespace rocks::world_save {

enum class SavedFieldCapture : uint8 {
    // record에 담았다.
    Captured,
    // 지금 저장할 필드가 없다.
    Unused,
    // 읽지 못했다. Error 로그를 남겼다.
    Unreadable,
};

// object에 지금 저장할 필드가 하나라도 있는지다.
bool UsesSavedFields(World& world, ObjectHandle object, const TypeLease& type) noexcept;

// object의 지금 저장할 필드를 record에 담는다. Component에게 저장할 필드를 묻고, 읽기 앞뒤를
// 알린다. 오류: 할당 실패.
Result<SavedFieldCapture> CaptureSavedFields(Allocator& allocator, World& world,
                                             ObjectHandle object, const SavedObjectName& name,
                                             Array<uint8>& record) noexcept;

} // namespace rocks::world_save
