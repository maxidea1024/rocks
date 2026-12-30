#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetLoad/NetLoadRun.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

class NetLoadField;
class NetLoadServer;

// Burst가 올렸다 내리는 레벨이다(Docs/Design/GameNetworking 7.34절). 쿠킹한 콘텐츠 없이, 따로 만든
// World에 Actor를 놓고 저장한 것을 서버의 World에 편입한다. 같은 desc면 명단이 언제나 같다.
class NetLoadLevel {
public:
    // field가 놓을 자리와 처음 값을 정한다. 이름을 정한 뒤(NetLoadField::TryFill)에 부른다. 오류:
    // World와 저장의 것.
    Result<void> TrySave(NetLoadServer& server, NetLoadField& field,
                         const NetLoadDesc& desc) noexcept;

    // TrySave 뒤에 부른다. 오류: 읽기와 편입의 것. 깨어나지 못한 Actor가 있으면 DependencyFailed.
    Result<void> TryOpen(NetLoadServer& server) noexcept;
    Result<void> Close(NetLoadServer& server) noexcept;

    // 두 쪽이 이 레벨을 가리키는 값이다. 올린 뒤에 정해진다.
    const Guid& Key() const noexcept {
        return key_;
    }

private:
    SystemAllocator allocator_;
    Array<uint8> bytes_{allocator_};
    ObjectHandle level_;
    Guid key_{};
};

} // namespace rocks::net
