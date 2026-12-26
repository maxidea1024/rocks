#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <Object/ObjectHandle.h>

// 인스턴스 편집기가 보일 파라미터 목록과 그 값이다(Docs/Design/MaterialEditor 15.4절).
namespace rocks {

class MaterialCookCatalog;
class MaterialFunctionInstance;
class MaterialInstance;
struct MaterialInstanceGraphFacts;

// asset(MaterialInstance 또는 Material)이 가진 파라미터를 보일 순서로 out에 담는다(out을 비우고
// 채운다). 묶음 이름 순이고 이름 없는 것은 맨 뒤에 종류로 나눈 묶음(DefaultGroupOf)이다. 묶음
// 안은 sortPriority, 이름 순이다. 대소문자를 가리지 않는다. 함수 안의 파라미터는 호출마다 하나다.
// static 파라미터는 호출 위치를 가리지 않으므로 함수마다 하나다. custom primitive data를 쓰는
// 파라미터도 usesPrimitiveData로 알려 담는다. 그래프에 오류가 있어도 목록이 나온다.
//
// 사용 예:
//   Array<MaterialInstanceParameter> parameters(allocator);
//   auto listed =
//       ListMaterialInstanceParameters(gather, catalog, attributes, instance, parameters);
//   for (const MaterialInstanceParameter& parameter : parameters) { ... }
//
// 수명: 부르는 동안만 에셋을 빌린다. 스레드: Registry 소유 스레드 전용이다. 오류: 부모가 없으면
// NotFound, 사슬이 돌거나 너무 길면 CorruptData, Material·MaterialInstance가 아니면 TypeMismatch,
// 할당 실패. 에디터 데이터 없는 빌드에서는 Unsupported다. 실패하면 out은 빈다. facts를 주면 비우고
// 목록을 정한 에셋과 사용자 scene texture를 채운다(실패해도 그때까지 읽은 것이 남는다).
ROCKS_MATERIALCOOK_API Result<void> ListMaterialInstanceParameters(
    const MaterialCookGatherContext& context, const MaterialCookCatalog& catalog,
    const material::MaterialAttributeTable* attributes, ObjectHandle asset,
    Array<MaterialInstanceParameter>& out, MaterialInstanceGraphFacts* facts = nullptr) noexcept;

// instance가 스스로 덮은 parameter의 값이다. 덮었으면 out을 채우고 true다. 같은 키가 둘이면 앞의
// 것이다. 텍스처는 None이 아닌 것 가운데 앞의 것이다(ApplyMaterialInstanceOverrides와 같다).
// None으로만 덮은 텍스처는 부모의 값을 쓰지만 여기서는 true다. 실행이 아직 적용하지 않는 종류(글꼴·
// 텍스처 컬렉션·RVT·파라미터 컬렉션)도 저장한 값을 준다. 오류: 에셋
// id를 읽지 못함, 할당 실패.
ROCKS_MATERIALCOOK_API Result<bool> FindMaterialParameterOverride(
    ObjectRegistry& registry, const ObjectAccessContext& access, const MaterialInstance& instance,
    const MaterialInstanceParameter& parameter, MaterialParameterValue& out) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 함수 인스턴스가 스스로 덮은 값이다. 위와 같다. 함수 인스턴스에 없는 종류(DynamicBool)는 늘
// 거짓이다.
ROCKS_MATERIALCOOK_API Result<bool>
FindMaterialParameterOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const MaterialFunctionInstance& instance,
                              const MaterialInstanceParameter& parameter,
                              MaterialParameterValue& out) noexcept;
#endif

// asset에서 parameter가 갖는 값이다. asset이 인스턴스면 자기부터 루트까지 처음 만난 override이고,
// 없으면 기본값이다. 인스턴스의 부모를 주면 부모의 값이 된다. 텍스처를 None으로 덮은 것은
// 건너뛴다. opener가 있으면 부모마다 그것이 정한 판을 읽는다(FollowMaterialAsset — asset 자신은
// 준 그대로다). 스레드: Registry 소유 스레드 전용이다. 오류: 부모가 없으면 NotFound, 사슬이 너무
// 길면 CorruptData, FindMaterialParameterOverride와 같은 오류.
ROCKS_MATERIALCOOK_API Result<void>
ReadMaterialParameterValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle asset, const MaterialInstanceParameter& parameter,
                           MaterialParameterValue& out,
                           CookDependencyOpener* opener = nullptr) noexcept;

} // namespace rocks
