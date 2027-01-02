#pragma once

#include <ContentHashing/ContentHasher.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

namespace rocks::plant {

// 노드 하나의 메시를 모은다(Docs/Design/Foliage 16.8절). 아직 불러오는 메시가 있어도 나머지를 마저
// 찾아, 모두 한꺼번에 불러오고 없는 메시를 바로 알린다.
//
// 사용 예:
//   PlantNodeMeshes meshes(source);
//   if (auto taken = meshes.Take(settings.mesh, mesh); !taken) { return taken; }
//   return meshes.Finish(outsideHash_);
class PlantNodeMeshes {
public:
    // triangleLimit은 얻은 메시들의 삼각형을 모두 더한 한도다. 삼각형을 계산에 쓰지 않는 노드는
    // 크게 둔다.
    explicit PlantNodeMeshes(const PlantSettingsSource& source,
                             usize triangleLimit = PlantNodeTriangleLimit) noexcept
        : source_(source), triangleLimit_(triangleLimit) {
    }

    // mesh를 얻는다. 불러오는 중이면 성공이고 out은 비어 있으며 Finish가 실패한다. 오류: 메시를
    // 얻는 오류, 노드의 삼각형이 한도를 넘으면 CapacityExceeded. 둘 다
    // source.problem에 까닭을 적는다.
    Result<void> Take(const SoftObjectRef<StaticMesh>& mesh,
                      SharedPtr<const PlantSourceMesh>& out) noexcept;

    // 얻은 메시를 쓸 수 없을 때 부른다. source.problem에 까닭을 적고 error를 낸다.
    Result<void> Fail(ErrorCode error) noexcept;

    // 얻은 메시들의 내용의 해시를 낸다. 오류: 불러오는 메시가 있으면 NotReady와 까닭.
    Result<void> Finish(ContentHash& out) noexcept;

private:
    const PlantSettingsSource& source_;
    ContentHasher hasher_;
    const usize triangleLimit_;
    usize triangles_ = 0;
    bool isLoading_ = false;
};

} // namespace rocks::plant
