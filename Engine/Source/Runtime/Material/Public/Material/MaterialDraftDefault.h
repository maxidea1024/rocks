#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <Object/AssetId.h>

namespace rocks::material {

struct MaterialParameterInfo;

} // namespace rocks::material

namespace rocks {

// 아직 저장하거나 적용하지 않은 수 파라미터 기본값 하나다(Docs/Design/MaterialEditor 15.9절
// MED116). 쿠킹한 표의 기본값 대신 쓴다. 인스턴스의 override는 이 값보다 먼저다.
//
// 사용 예:
//   const MaterialDraftDefault drafts[] = {{.owner = material, .parameterId = node,
//                                           .type = material::MaterialParameterType::Scalar,
//                                           .values = {0.5}}};
//   auto resolved = ResolveMaterialInstanceParameters(registry, access, object, parameters,
//                                                     textures, drafts);
struct MaterialDraftDefault {
    // 파라미터 노드가 있는 머티리얼이나 함수다(MaterialParameterInfo::defaultOwner). 함수
    // 인스턴스가 바꾼 값에는 닿지 않는다.
    AssetId owner;
    // 파라미터 노드의 Guid다(ParameterKey::parameterId). 함수를 여러 번 부르면 모든 호출에 쓴다.
    Guid parameterId;
    // Scalar·Vector·DoubleVector·DynamicBool이다. 쿠킹한 종류와 다르면 쓰지 않는다.
    material::MaterialParameterType type = material::MaterialParameterType::Scalar;
    double values[material::MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
};

// parameter의 기본값 대신 쓸 값이다(없으면 null). drafts에 같은 파라미터가 둘이면 앞의 것이다.
ROCKS_MATERIAL_API const MaterialDraftDefault*
FindMaterialDraftDefault(Span<const MaterialDraftDefault> drafts,
                         const material::MaterialParameterInfo& parameter) noexcept;

} // namespace rocks
