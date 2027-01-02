#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <PlantGraphTools/Growth/PlantMesh.h>

namespace rocks::plant {

// 식물 그래프의 노드가 쓰는 메시 하나의 삼각형이다(Docs/Design/Foliage 16.8절). 에셋에서 복사한
// 것이라 에셋 없이 아무 스레드에서나 쓴다. 삼각형 나무는 처음 쓰는 스레드가 만든다. 나무 만들기는
// 오래 걸리므로 에셋을 읽는 스레드에서 하지 않는다.
//
// 사용 예:
//   auto mesh = SharedPtr<PlantSourceMesh>::TryMake(allocator, allocator);
//   if (auto filled = mesh.Value()->Fill(Move(positions), Move(indices)); !filled) {
//       return filled;
//   }
//   // 계산하는 스레드에서:
//   auto opened = mesh.Value()->Open();
//
// 스레드: Fill을 마친 뒤에는 여러 스레드가 함께 쓸 수 있다. allocator는 아무 스레드에서나 부를 수
// 있어야 한다.
class PlantSourceMesh {
public:
    explicit PlantSourceMesh(Allocator& allocator) noexcept
        : positions_(allocator), indices_(allocator), mesh_(allocator) {
    }

    // 삼각형 목록을 넘겨받는다. 한 번만 부른다. 오류: index의 수가 3의 배수가 아니거나, 정점의 수
    // 이상이거나, 삼각형이 쓰는 정점이 유한하지 않으면 InvalidArgument.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Fill(Array<Vec3>&& positions,
                                                Array<uint32>&& indices) noexcept;

    usize TriangleCount() const noexcept {
        return triangleCount_;
    }

    // 삼각형의 지문이다. 내용이 같으면 같다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

    // 나무까지 갖춘 메시다. 이 값이 사는 동안 쓴다. 다른 스레드가 만드는 중이면 기다린다. 오류:
    // PlantMesh::Build의 오류. 실패하면 다시 부를 수 있다.
    ROCKS_PLANTGRAPHTOOLS_API Result<const PlantMesh*> Open() const noexcept;

private:
    usize triangleCount_ = 0;
    ContentHash hash_;
    mutable platform::Mutex lock_;
    // 나무를 만들면 비운다.
    mutable Array<Vec3> positions_;
    mutable Array<uint32> indices_;
    mutable PlantMesh mesh_;
    mutable bool isBuilt_ = false;
};

} // namespace rocks::plant
