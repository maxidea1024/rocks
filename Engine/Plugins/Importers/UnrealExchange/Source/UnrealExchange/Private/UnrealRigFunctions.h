#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UnrealExchange/ExchangeBundle.h>

namespace rocks {

namespace exchange_detail {

class UnrealRigOpener;

// 임포트하는 rig가 부르는 함수가 든 rig들의 문서다(Docs/Design/UnrealExchange 28.11절). 그 rig들은
// 먼저 임포트되어 있다. 열 수 없는 rig는 알리고 없는 것으로 본다.
//
//   UnrealRigFunctions functions(allocator);
//   if (auto read = functions.Gather(opener, asset, options->references); !read) { return read; }
//   input.functions = &functions;
//   input.documentNodes = functions.Nodes();
class ROCKS_UNREALEXCHANGE_API UnrealRigFunctions final : public ControlRigFunctionSource {
public:
    // shared는 문서를 옮길 때 쓸 등록표다. Update를 마친 것이다. null이면 부르는 rig가 있을 때
    // 새로 만든다.
    explicit UnrealRigFunctions(Allocator& allocator,
                                const ControlRigDocumentNodeRegistry* shared = nullptr) noexcept
        : allocator_(allocator), nodes_(shared), rigs_(allocator) {
    }

    // asset의 노드가 부르는 rig와, 그 rig들이 부르는 rig의 문서를 모두 베낀다. 한 번만 부른다.
    // 오류: 이름과 할당의 오류.
    Result<void> Gather(UnrealRigOpener& opener, const ExchangeAsset& asset,
                        const OrderedMap<String, AssetId>& references) noexcept;

    // 에셋 rig(ControlRig)가 부르는 것을 같은 방법으로 베낀다. 한 번만 부르고 Gather와 함께 쓰지
    // 않는다. 오류: rig를 읽지 못함, 이름과 할당의 오류.
    Result<void> GatherCalls(UnrealRigOpener& opener, ObjectHandle rig) noexcept;

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override;

    // 문서를 옮길 때 쓴 노드의 등록표다. 받은 것도 부르는 rig도 없으면 null이다.
    const ControlRigDocumentNodeRegistry* Nodes() const noexcept {
        return nodes_;
    }

private:
    struct Rig {
        explicit Rig(Allocator& allocator) noexcept : document(allocator) {
        }

        Guid id;
        bool isFound = false;
        nodegraph::GraphDocument document;
    };

    // id가 처음 보는 것이면 여는 목록에 더한다.
    Result<void> Add(Guid id) noexcept;
    // rigs_의 rig와, 그것들이 부르는 rig를 모두 연다.
    Result<void> OpenAll(UnrealRigOpener& opener) noexcept;
    Result<void> Open(UnrealRigOpener& opener, Rig& rig) noexcept;
    Result<void> Copy(UnrealRigOpener& opener, ObjectHandle object, Rig& rig) noexcept;

    Allocator& allocator_;
    const ControlRigDocumentNodeRegistry* nodes_;
    UniquePtr<ControlRigDocumentNodeRegistry> ownNodes_;
    // 여는 동안 는다. 문서의 주소는 그대로다.
    Array<UniquePtr<Rig>> rigs_;
};

} // namespace exchange_detail

} // namespace rocks
