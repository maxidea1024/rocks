#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassTypeRecord.h"

namespace rocks {

class TerrainGrassType;
class World;

// World가 쓰는 grass 종류들의 값이다(Docs/Design/Terrain 6.8.4절). 처음 찾을 때 World의
// ComponentAssetLoader로 읽고, 값을 옮긴 뒤 에셋은 놓는다(메시는 인스턴스 컴포넌트가 따로 읽는다).
//
// 사용 예:
//   const TerrainGrassTypeRecord* type = cache.Acquire(world, id, &OnReady);
//   if (type != nullptr && type->state == TerrainGrassTypeState::Ready) { ... type->values ... }
class TerrainGrassTypeCache {
public:
    // id의 항목이다. 처음이면 읽기를 시작한다. 요청을 받아 주지 않으면 Failed이고 Warning을
    // 남긴다. 항목을 만들 메모리가 없으면 nullptr이다(다음에 다시 한다). 포인터는 Clear까지
    // 유효하다.
    TerrainGrassTypeRecord* Acquire(World& world, const AssetId& id,
                                    ComponentAssetReadyFn ready) noexcept;

    TerrainGrassTypeRecord* Find(const AssetId& id) noexcept;

    // 읽기가 끝난 통지를 받는다. 쓰는 값이 바뀌었으면 참이다.
    bool Receive(const ComponentAssetReady& ready) noexcept;

    // id의 값을 type의 값으로 바꾼다. 오류: TerrainGrassTypeValues::TryCopy의 오류.
    Result<void> Update(const AssetId& id, const TerrainGrassType& type) noexcept;

    // 항목을 모두 버리고 요청을 거둔다.
    void Clear(World& world) noexcept;

private:
    Result<TerrainGrassTypeRecord*> Add(const AssetId& id) noexcept;

    Array<UniquePtr<TerrainGrassTypeRecord>> records_{TerrainAllocator()};
    uint32 nextSlot_ = 0;
};

} // namespace rocks
