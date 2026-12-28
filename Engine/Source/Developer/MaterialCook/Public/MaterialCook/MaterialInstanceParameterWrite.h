#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <Object/ObjectHandle.h>

// 인스턴스의 파라미터 override 쓰기다(Docs/Design/MaterialEditor 15.5절). 읽기는
// MaterialInstanceParameterList.h다. 이 파일의 instance는 MaterialInstance나
// MaterialFunctionInstance다(15.7절).
namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// type의 override를 담는 필드의 이름이다. 두 인스턴스 타입의 이름이 같다. 편집
// 명령(EditCommands::EditFields)에 줄 필드를 찾을 때 쓴다.
ROCKS_MATERIALCOOK_API StringView
MaterialParameterOverrideField(material::MaterialParameterType type) noexcept;

// instance가 parameter를 value로 덮게 한다. 이미 덮었으면 값만 바꾼다. 배열은 키 순서를 지키고,
// 같은 파라미터를 가리키는 나머지 override는 지운다. 바뀐 것이 있으면 참이다. 기록·통지는 하지
// 않으므로 편집 명령 안에서 부른다.
//
// asset은 value.asset을 연 에셋 객체다. Hard 참조인 Texture·SparseVolumeTexture·
// RuntimeVirtualTexture만 쓰고, 나머지 종류는 id만 저장한다.
//
// 사용 예:
//   MaterialParameterValue value;
//   value.numbers[0] = 0.4;
//   auto changed = SetMaterialParameterOverride(registry, access, instance, roughness, value, {});
//
// 스레드: Registry 소유 스레드 전용이다. 오류: instance가 인스턴스가 아니면 TypeMismatch, 함수
// 인스턴스에 없는 종류(DynamicBool)면 Unsupported, asset이 그 종류의 텍스처가 아니면
// TypeMismatch, asset이 value.asset과 달리 비었으면 InvalidArgument, 할당 실패.
ROCKS_MATERIALCOOK_API Result<bool>
SetMaterialParameterOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle instance, const MaterialInstanceParameter& parameter,
                             const MaterialParameterValue& value, ObjectHandle asset) noexcept;

// instance가 parameter를 덮지 않게 한다(같은 파라미터의 override를 모두 지운다). 지운 것이 있으면
// 참이다. 스레드와 오류는 SetMaterialParameterOverride와 같다.
ROCKS_MATERIALCOOK_API Result<bool>
ClearMaterialParameterOverride(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle instance,
                               const MaterialInstanceParameter& parameter) noexcept;

// override를 담는 종류다(MaterialParameterOverrideField의 필드 모두를 돌 때 쓴다).
ROCKS_MATERIALCOOK_API Span<const material::MaterialParameterType>
MaterialParameterOverrideTypes() noexcept;

// instance의 override 가운데 known의 어느 파라미터도 가리키지 않는 것의 수다. 부모를 바꾸거나
// 부모에서 파라미터를 지우면 생긴다. 그런 override는 결과에 닿지 않는다. 스레드와 오류는
// ClearMaterialParameterOverride와 같다.
ROCKS_MATERIALCOOK_API Result<usize>
CountUnknownParameterOverrides(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle instance,
                               Span<const MaterialInstanceParameter> known) noexcept;

// CountUnknownParameterOverrides가 세는 override를 지운다. 지운 것이 있으면 참이다. 기록·통지는
// 하지 않는다. 스레드와 오류는 ClearMaterialParameterOverride와 같다.
ROCKS_MATERIALCOOK_API Result<bool>
RemoveUnknownParameterOverrides(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle instance,
                                Span<const MaterialInstanceParameter> known) noexcept;

// 레이어의 함수 자리 하나다.
struct MaterialLayerScope {
    // Layer나 LayerBlend다.
    material::ParameterScopeKind kind = material::ParameterScopeKind::Layer;
    Guid layerId{};
};

// scopes의 자리에 든 파라미터의 override를 지운다(레이어를 지우거나 그 함수를 바꿀 때). 지운 것이
// 있으면 참이다. 기록·통지는 하지 않는다. 스레드와 오류는 ClearMaterialParameterOverride와 같다.
//
// 사용 예:
//   const MaterialLayerScope gone[] = {{material::ParameterScopeKind::Layer, layerId},
//                                      {material::ParameterScopeKind::LayerBlend, layerId}};
//   auto removed = RemoveLayerParameterOverrides(registry, access, instance, gone);
ROCKS_MATERIALCOOK_API Result<bool>
RemoveLayerParameterOverrides(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle instance,
                              Span<const MaterialLayerScope> scopes) noexcept;

// 레이어의 파라미터를 덮은 override를 모두 지운다(Layer·LayerBlend 범위). 나머지는 위와 같다.
ROCKS_MATERIALCOOK_API Result<bool>
RemoveAllLayerParameterOverrides(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle instance) noexcept;

} // namespace rocks
