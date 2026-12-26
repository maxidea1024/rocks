#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Core/Result.h>
#include <World/World.h>

namespace rocks {

// 컴포넌트의 고정 id다(Docs/Design/SmartObject 7.4절). entity는 World 안 Entity ID, path는 Actor
// 아래 경로다. 레벨이 언로드됐다가 다시 로드돼도 같다.
Guid SmartObjectCollectionId(const Guid& entity, StringView path) noexcept;

// component의 고정 id다. 오류: World::MakeEntityRef의 오류.
Result<Guid> SmartObjectCollectionId(World& world, ObjectHandle component) noexcept;

} // namespace rocks
