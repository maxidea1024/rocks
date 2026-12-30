#pragma once

#include <Base/InitializerList.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class World;

} // namespace rocks

// 놓을 물체의 미리보기다(Docs/Design/Abilities 7.4절).
namespace rocks::detail {

// placed(Actor 클래스)의 메시를 본뜬 Actor를 원점에 만든다. placed는 시작시키지 않고 값만 읽는다.
// owner는 만든 것의 소유자다. 오류: 만들기와 할당의 오류. 실패하면 아무것도 남기지 않는다.
Result<ObjectHandle> SpawnPlacementPreview(World& world, TypeId placed,
                                           ObjectHandle owner) noexcept;

// preview의 모든 메시의 모든 슬롯에 material을 쓴다. 슬롯의 수는 메시를 읽은 뒤에 알 수 있으므로
// 프레임마다 부른다. 이미 그 머티리얼이면 아무 일도 없다. 오류: 할당 실패와 머티리얼을 정하는
// 오류.
Result<void> PaintPlacementPreview(World& world, ObjectHandle preview,
                                   const SoftObjectRef<Object>& material) noexcept;

} // namespace rocks::detail
