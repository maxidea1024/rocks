#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/Grass/TerrainGrassTypeBinding.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class NamePool;
struct TerrainNamedGrassType;

// 머티리얼 하나의 grass 이름 → grass 종류 테이블이다(Docs/Design/Terrain 6.8.4절 — UE
// ULandscapeComponent::GetNamedGrassTypes). 이름 순서로 놓이고 이름은 겹치지 않는다. 같은
// 머티리얼을 쓰는 component들이 하나를 나눠 갖는다. 만든 뒤 바뀌지 않는다.
//
// 사용 예:
//   Array<TerrainGrassTypeBinding> bindings(TerrainAllocator());
//   (void)bindings.TryPushBack({TryMakeNameKey("Meadow").Value(), meadowType});
//   auto table = TerrainGrassTypeTable::TryCreate(Move(bindings));
//   if (table) { ... table.Value()->Bindings() ... }
class ROCKS_TERRAIN_API TerrainGrassTypeTable {
public:
    // 빈 테이블이다. SharedPtr가 만들 때 쓴다: 직접 만들지 말고 TryCreate를 쓴다.
    TerrainGrassTypeTable() noexcept = default;

    // 오류: None인 이름은 InvalidArgument, 겹치는 이름은 AlreadyExists, 할당 실패는 OutOfMemory다.
    static Result<SharedPtr<const TerrainGrassTypeTable>>
    TryCreate(Array<TerrainGrassTypeBinding>&& bindings) noexcept;

    // 저장한 이름 목록에서 만든다. types가 비었으면 null이다. 오류는 TryCreate와 같고, names에 없는
    // 이름은 그 조회의 오류다.
    static Result<SharedPtr<const TerrainGrassTypeTable>>
    FromNames(Span<const TerrainNamedGrassType> types, NamePool& names) noexcept;

    Span<const TerrainGrassTypeBinding> Bindings() const noexcept {
        return bindings_.View();
    }

private:
    Array<TerrainGrassTypeBinding> bindings_{TerrainAllocator()};
};

} // namespace rocks
