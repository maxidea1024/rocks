#pragma once

#include <Core/Result.h>
#include <MeshOperations/MeshOperationStop.h>

namespace rocks {

class DynamicMesh;

// 메시 전체를 고치는 계산 하나다(Docs/Design/MeshModeling 1.2절 — UE FDynamicMeshOperator). 설정은
// 만들 때 사본으로 담는다. 그래서 Run이 도는 동안 화면의 설정이 바뀌어도 된다.
//
// 사용 예:
//   class OffsetOperation final : public MeshOperation {
//   public:
//       explicit OffsetOperation(double distance) noexcept : distance_(distance) {}
//       Result<void> Run(DynamicMesh& mesh, const MeshOperationStop& stop) noexcept override;
//       ...
//   };
class MeshOperation {
public:
    virtual ~MeshOperation() = default;

    // mesh를 제자리에서 고친다. 작업 스레드에서 한 번 불린다. 실패하거나 stop이 참이면 mesh는 쓰지
    // 않으므로 반쯤 고친 채 돌아와도 된다. 오류는 계산마다 다르다.
    virtual Result<void> Run(DynamicMesh& mesh, const MeshOperationStop& stop) noexcept = 0;
};

} // namespace rocks
