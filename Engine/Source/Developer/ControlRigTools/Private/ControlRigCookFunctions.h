#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Base/Guid.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ControlRigDocumentNodeRegistry;

// 쿠킹하는 rig가 쓰는 다른 rig의 문서들이다(Docs/Design/ControlRig 16.7절). 빌드 의존을 열어 그
// 함수가 부르는 rig까지 모은다. 문서는 사본이라 에셋을 빌리고 있지 않는다.
class ControlRigCookFunctions final : public ControlRigFunctionSource {
public:
    explicit ControlRigCookFunctions(Allocator& allocator) noexcept
        : allocator_(allocator), rigs_(allocator) {
    }

    // rig는 쿠킹하는 에셋이다. 열지 못한 rig와 rig가 아닌 에셋은 없는 것이다. 부르는 노드가 있으면
    // 컴파일이 FunctionMissing으로 진단한다. 오류: 할당과 Registry의 오류.
    Result<void> Gather(const CookContext& context, ObjectHandle rig,
                        const ControlRigDocumentNodeRegistry& nodes) noexcept;

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override;

private:
    struct Rig {
        explicit Rig(Allocator& allocator) noexcept : document(allocator) {
        }

        Guid id;
        // 열지 못했으면 거짓이고 문서는 비어 있다.
        bool isFound = false;
        nodegraph::GraphDocument document;
    };

    // object의 문서에서 아직 모르는 rig를 rigs_에 더한다. copy를 주면 문서를 복사해 담는다.
    Result<void> Read(const CookContext& context, ObjectHandle object,
                      const ControlRigDocumentNodeRegistry& nodes, Rig* copy) noexcept;
    Result<void> Open(const CookContext& context, const ControlRigDocumentNodeRegistry& nodes,
                      Rig& rig) noexcept;
    const Rig* FindRig(Guid id) const noexcept;

    Allocator& allocator_;
    // 쿠킹하는 rig다.
    Guid root_;
    Array<UniquePtr<Rig>> rigs_;
};

} // namespace rocks
