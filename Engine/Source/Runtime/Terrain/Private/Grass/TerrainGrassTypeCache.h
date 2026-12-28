#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

#include "TerrainGrassTypeRecord.h"

namespace rocks {

class TerrainGrassTypeSource;
class World;

// World가 쓰는 grass 종류들의 값이다(Docs/Design/Terrain 6.8.4절). 처음 찾을 때 World의
// ComponentAssetLoader로 읽고, 값을 옮긴 뒤 에셋은 놓는다(메시는 인스턴스 컴포넌트가 따로 읽는다).
// 소스가 있으면 소스에 먼저 묻고, 열려 있는 에셋은 읽지 않는다.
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

    // 소스를 바꾸고 모든 항목을 다시 묻게 한다.
    void SetSource(TerrainGrassTypeSource* source) noexcept;

    // ids의 항목(비었으면 모두)을 다음 Refresh가 다시 묻게 한다. 닫힌 에셋도 저장된
    // 것을 다시 읽는다(저장, 다시 읽기, 삭제로 바뀌었을 수 있다).
    void MarkStale(Span<const AssetId> ids) noexcept;

    // 다시 물을 항목이 있는지다.
    bool HasStale() const noexcept {
        return hasStale_;
    }

    // MarkStale한 항목을 소스에 다시 묻는다. 닫힌 에셋은 저장된 것을 읽기 시작하고, 읽을 때까지
    // 앞의 값을 둔다. 쓰는 값이 바뀌었으면 참이다.
    bool Refresh(World& world, ComponentAssetReadyFn ready) noexcept;

    // 항목을 모두 버리고 요청을 거둔다.
    void Clear(World& world) noexcept;

private:
    Result<TerrainGrassTypeRecord*> Add(const AssetId& id) noexcept;

    // 저장된 에셋을 새 자리 번호로 요청한다. 받아 주지 않으면 Failed이고 Warning을 남긴다.
    void Request(World& world, TerrainGrassTypeRecord& record,
                 ComponentAssetReadyFn ready) noexcept;

    // 열려 있는 에셋의 값이다. 열려 있지 않거나 소스가 없으면 null이다. 오류: 소스의 오류,
    // TerrainGrassTypeValues::TryCopy의 오류.
    Result<SharedPtr<const TerrainGrassTypeValues>> ReadOpen(const AssetId& id) noexcept;

    bool RefreshRecord(World& world, TerrainGrassTypeRecord& record,
                       ComponentAssetReadyFn ready) noexcept;

    Array<UniquePtr<TerrainGrassTypeRecord>> records_{TerrainAllocator()};
    uint32 nextSlot_ = 0;
    TerrainGrassTypeSource* source_ = nullptr;
    bool hasStale_ = false;
};

} // namespace rocks
