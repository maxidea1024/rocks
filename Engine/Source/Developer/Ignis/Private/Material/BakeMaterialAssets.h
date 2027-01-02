#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

enum class MaterialDomain : uint8;
class MaterialTranslationPrepared;
class ObjectRegistry;
struct ObjectAccessContext;

} // namespace rocks

// 머티리얼을 구울 때 무엇을 읽는지 정한다(Docs/Design/Ignis 14.9.12절).
namespace rocks::bake_material {

// 메시 섹션에 쓴 asset을 구울 때 실제로 평가할 머티리얼이다. 메시에 그릴 수 없는 도메인이면
// 렌더러와 같이 엔진 기본 머티리얼이다. Volume은 그대로 돌려준다: 표면이 없으므로 부르는 쪽이 따로
// 다룬다.
AssetId ResolveBakeMeshMaterial(AssetId asset, MaterialDomain domain) noexcept;

// representative(머티리얼이나 인스턴스)의 번역이 읽는 에셋을 out에 더한다: 인스턴스 사슬,
// prepared가 모은 참조, 바탕 에셋의 차례다. 같은 에셋이 거듭 들어갈 수 있다. 덮어쓴 텍스처와
// profile은 값을 만든 뒤에 정해지므로 여기에 없다(BakeMaterialValues의 slotTextures와
// overriddenProfile).
//
// 오류: 할당 실패, 사슬의 객체를 읽지 못함. 스레드: Registry 소유 스레드.
Result<void> ListBakeMaterialAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle representative,
                                    const MaterialTranslationPrepared& prepared,
                                    Array<AssetId>& out) noexcept;

} // namespace rocks::bake_material
