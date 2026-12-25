#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <MaterialCook/MaterialParameterValue.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/ParameterKey.h>

// 인스턴스 편집기에 보일 파라미터 하나다(Docs/Design/MaterialEditor 15.4절 —
// ListMaterialInstanceParameters가 만든다). 에셋을 빌리지 않고 모두 복사해 둔다.
namespace rocks {

struct MaterialInstanceParameter {
    explicit MaterialInstanceParameter(Allocator& allocator) noexcept
        : key(allocator), properties(allocator), name(allocator), group(allocator),
          calls(allocator) {
    }

    MaterialInstanceParameter(MaterialInstanceParameter&&) noexcept = default;
    MaterialInstanceParameter& operator=(MaterialInstanceParameter&&) noexcept = default;
    MaterialInstanceParameter(const MaterialInstanceParameter&) = delete;
    MaterialInstanceParameter& operator=(const MaterialInstanceParameter&) = delete;

    // 인스턴스의 override에 저장할 키다.
    material::ParameterKey key;
    material::MaterialParameterType type = material::MaterialParameterType::Scalar;
    // 파라미터 노드의 id와 종류, 속성 Record다. 슬라이더 범위 같은 편집 정보가 여기 있다. 노드가
    // 든 에셋은 key.ownerAssetId다(레이어 안이면 기반 함수).
    Guid node;
    Name nodeType;
    Array<uint8> properties;
    String name;
    // 이름 없는 묶음과 "Global"은 비어 있다. 이때 묶음은 DefaultGroupOf(type)이다.
    String group;
    int32 sortPriority = 0;
    // 파라미터가 든 함수까지 부른 함수의 이름이다(바깥 → 안). 루트 그래프의 파라미터는 빈다.
    Array<String> calls;
    // 아무 인스턴스도 덮지 않았을 때의 값이다. 함수 인스턴스가 덮었으면 그 값이다.
    MaterialParameterValue defaultValue;
    // 값이 메시의 custom primitive data에서 오는가다. 편집기는 이런 줄을 보이지 않는다(UE와 같다).
    // 이미 있는 override가 갈 곳을 잃은 것으로 보이지 않게 목록에는 둔다.
    bool usesPrimitiveData = false;
    // 지금 static 값과 레이어로 만든 결과에 닿는가다.
    bool isVisible = false;
};

} // namespace rocks
