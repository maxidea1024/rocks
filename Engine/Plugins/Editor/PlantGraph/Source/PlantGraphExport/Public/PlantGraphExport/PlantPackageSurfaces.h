#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <PlantGraphExport/PlantPackageState.h>
#include <PlantGraphTools/Surface/PlantSurfaceSource.h>

namespace rocks::plant {

// 편집 패키지의 원본에서 줄기의 단면과 높이 그림을 읽어 식물 그래프에 준다(Docs/Design/Foliage
// 20.4절). 명령과 편집기가 같은 나무를 만든다.
//
// 사용 예:
//   PlantPackageSurfaces surfaces(allocator, packages);
//   auto built = plan.Build(nodes, objects, access, document, targets, problems, &meshes,
//                           &surfaces);
//
// 에셋의 패키지를 열고 닫지 않는다. 부른 쪽이 EditorPackageSet::DiscardOpened로 닫는다.
//
// 스레드: packages의 소유 스레드 전용이다. 수명: packages가 이 값보다 오래 산다. allocator는 준
// 값보다 오래 살고 아무 스레드에서나 부를 수 있어야 한다.
class PlantPackageSurfaces final : public PlantSurfaceSource {
public:
    PlantPackageSurfaces(Allocator& allocator, EditorPackageSet& packages) noexcept
        : allocator_(allocator), packages_(packages), entries_(allocator) {
    }

    PlantPackageSurfaces(const PlantPackageSurfaces&) = delete;
    PlantPackageSurfaces& operator=(const PlantPackageSurfaces&) = delete;

    // 원본이 없는 텍스처는 NotFound다.
    ROCKS_PLANTGRAPHEXPORT_API Result<SharedPtr<const PlantHeightMap>>
    FindHeights(const SoftObjectRef<Texture2D>& texture) noexcept override;

    ROCKS_PLANTGRAPHEXPORT_API Result<PlantImageSize>
    FindSize(const SoftObjectRef<Texture2D>& texture) noexcept override;

    ROCKS_PLANTGRAPHEXPORT_API Result<SharedPtr<const PlantProfileShape>>
    FindProfile(const SoftObjectRef<PlantProfile>& profile) noexcept override;

    // 읽은 뒤에 바뀌거나 닫힌 것을 버린다. 버린 것이 있으면 참이고, 이것을 쓴 계획은 낡았다.
    //
    // 사용 예(편집기, 프레임마다):
    //   if (surfaces.DropChanged()) { session.Invalidate(PlantGraphSession::Change::Settled); }
    ROCKS_PLANTGRAPHEXPORT_API bool DropChanged() noexcept;

    // 읽은 것을 모두 버린다.
    ROCKS_PLANTGRAPHEXPORT_API void Clear() noexcept;

private:
    // 읽은 것 하나다. 둘 가운데 하나만 있다. state가 지금과 다르면 다시 읽는다.
    struct Entry {
        PlantPackageState state;
        SharedPtr<const PlantHeightMap> heights;
        SharedPtr<const PlantProfileShape> shape;
    };

    // state에서 읽은 것이다. 없으면 null이다.
    const Entry* Known(const PlantPackageState& state) const noexcept;
    Result<void> Remember(Entry&& entry) noexcept;
    Result<void> ReadHeights(const Texture2D& texture, const EditorPackageInfo& package,
                             PlantHeightMap& out) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    Array<Entry> entries_;
};

} // namespace rocks::plant
