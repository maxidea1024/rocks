#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <PlantGraphTools/Meshes/PlantMeshSource.h>

namespace rocks::plant {

// 에셋 관리자에서 메시를 읽어 식물 그래프에 준다(Docs/Design/Foliage 16.8절). 처음 찾는 메시는
// 불러오기를 시작하고 NotReady를 돌려준다. 읽은 메시는 에셋의 새 판이 나올 때까지 기억한다.
//
// 사용 예(편집기. 메시를 불러오는 동안 계획을 다시 만든다):
//   PlantAssetMeshes meshes(allocator, manager);
//   auto built = plan.Build(nodes, objects, access, document, targets, problems, &meshes);
//   // 다음 프레임들에서, AssetManager::Pump 뒤에:
//   if (wasLoading && !meshes.IsLoading()) { Rebuild(); }
//
// 스레드: 에셋 관리자의 스레드(게임 스레드) 전용이다. 수명: manager가 이 값보다 오래 산다.
// allocator는 준 메시보다 오래 살고 아무 스레드에서나 부를 수 있어야 한다.
class PlantAssetMeshes final : public PlantMeshSource {
public:
    PlantAssetMeshes(Allocator& allocator, AssetManager& manager) noexcept
        : allocator_(allocator), manager_(manager), entries_(allocator) {
    }

    PlantAssetMeshes(const PlantAssetMeshes&) = delete;
    PlantAssetMeshes& operator=(const PlantAssetMeshes&) = delete;

    ROCKS_PLANTGRAPHTOOLS_API Result<SharedPtr<const PlantSourceMesh>>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override;

    // 불러오는 중인 메시가 있는지다.
    ROCKS_PLANTGRAPHTOOLS_API bool IsLoading() const noexcept;

private:
    // 불러오기의 끝이다. 콜백이 나눠 가져 Entry가 먼저 사라져도 된다.
    struct Load {
        // 끝날 때까지 NotReady다.
        ErrorCode failure = ErrorCode::NotReady;
        AssetLease lease;
        // 요청할 때의 판이다. 불러오는 동안 다시 저장되면 끝난 뒤에 한 번 더 부른다.
        AssetVersionWatch version;
    };

    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : reference(allocator) {
        }

        SoftObjectRef<StaticMesh> reference;
        LoadTicket ticket;
        SharedPtr<Load> load;
        // 읽었으면 그 결과다. 둘 다 없으면 아직 읽지 않았다.
        SharedPtr<const PlantSourceMesh> mesh;
        ErrorCode failure = ErrorCode::None;
        // 메모리가 모자랐다고 알렸는지다. 다음에 찾으면 다시 불러온다.
        bool hasToldMemory = false;
    };

    Result<Entry*> Ensure(const SoftObjectRef<StaticMesh>& mesh) noexcept;
    // 불러오기가 없거나 그 결과가 지난 것인지다.
    bool NeedsLoad(const Entry& entry) const noexcept;
    Result<void> Start(Entry& entry) noexcept;
    // 불러온 메시의 삼각형을 복사한다.
    Result<SharedPtr<const PlantSourceMesh>> Read(const Entry& entry) noexcept;

    Allocator& allocator_;
    AssetManager& manager_;
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks::plant
