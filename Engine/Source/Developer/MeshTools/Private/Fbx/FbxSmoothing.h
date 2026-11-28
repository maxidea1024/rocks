#pragma once

#include <Core/Containers/Array.h>
#include <ufbx.h>

namespace rocks::fbx {

// 최종 FBX 다각형의 각 변을 메시 빌드용 IsHard로 옮긴다. Build가 성공한 뒤 mesh가
// 살아 있는 동안 사용할 수 있다. 한 인스턴스의 월드 변환은 두 코너가 경계를 공유하는지
// 바꾸지 않으므로 원본의 코너 번호로 조회한다.
class FbxSmoothing {
public:
    explicit FbxSmoothing(Allocator& allocator) noexcept : topology_(allocator) {
    }

    Result<void> Build(const ufbx_mesh& mesh) noexcept;

    // index에서 같은 면의 다음 코너로 가는 변이다. node의 음수 스케일 때문에 출력 코너
    // 순서를 뒤집어도 무방향 변의 속성은 같다. index는 [0, mesh.num_indices)이다.
    bool IsHard(uint32 index) const noexcept;

private:
    Array<ufbx_topo_edge> topology_;
    const ufbx_mesh* mesh_ = nullptr;
};

} // namespace rocks::fbx
