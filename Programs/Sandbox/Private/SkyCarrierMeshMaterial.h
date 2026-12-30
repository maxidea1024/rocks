#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRefs.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

// 메시 컴포넌트의 슬롯 slot을 그리는 런타임 머티리얼이다(MeshComponent::CreateRuntimeMaterial).
// 처음이면 만들고, 있으면 그것을 준다. 메시를 아직 읽지 못했으면 슬롯의 머티리얼을 모르므로 null
// 번호다: 프레임마다 다시 부르고, 받은 번호로 World::GetRenderMaterialScene의 값을 바꾼다. 화면에
// 나오기 전부터 부르면 나올 때 머티리얼을 기다리지 않는다.
// 오류: 없는 컴포넌트, 할당 실패.
rocks::Result<rocks::RuntimeMaterialId>
SkyCarrierMeshMaterial(rocks::World& world, rocks::ObjectHandle mesh, rocks::int32 slot) noexcept;

// 머티리얼 파라미터의 이름을 World의 이름 풀에서 얻는다. 한 번 얻어 두고 SetSkyCarrierScalar에
// 쓴다. 오류: 이름 풀이 없으면 NotReady, 할당 실패.
rocks::Result<void> SkyCarrierMaterialName(rocks::World& world, rocks::StringView parameter,
                                           rocks::Name& name) noexcept;

// 런타임 머티리얼의 스칼라 값을 바꾼다. material이 null(아직 읽는 중)이면 아무것도 하지 않는다.
rocks::Result<void> SetSkyCarrierScalar(rocks::World& world, rocks::RuntimeMaterialId material,
                                        rocks::Name name, double value) noexcept;

} // namespace sandbox
