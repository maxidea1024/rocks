#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class ControlRig;
class ObjectRegistry;
struct ObjectAccessContext;

// 조립 rig의 모듈들이 가리키는 rig 에셋이다(Docs/Design/ControlRig 18.6절). 이것이 사는 동안
// 에셋을 빌리고 있으므로 읽는 동안만 둔다. 게임 스레드에서 쓴다.
//
// 사용 예:
//   ControlRigModuleRigs modules(allocator);
//   if (auto opened = modules.Open(registry, access, rig); !opened) { return opened; }
//   auto read = ReadControlRigData(rig, names, data, EngineRigNodes(), &modules);
class ROCKS_CONTROLRIG_API ControlRigModuleRigs {
public:
    explicit ControlRigModuleRigs(Allocator& allocator) noexcept;

    ControlRigModuleRigs(const ControlRigModuleRigs&) = delete;
    ControlRigModuleRigs& operator=(const ControlRigModuleRigs&) = delete;

    // 앞에서 빌린 것은 놓는다. rig는 이것보다 오래 산다. 열 수 없는 것은 비워 두고, 모듈을 읽을 때
    // MissingRig로 알린다. 오류: OutOfMemory. 그때는 비어 있다.
    Result<void> Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const ControlRig& rig) noexcept;

    // ControlRig::modules의 module번째가 가리키는 rig다. 없으면 nullptr이다. 자기 자신을 가리키면
    // Open에 준 rig다.
    const ControlRig* Rig(uint32 module) const noexcept {
        return module < rigs_.Size() ? rigs_[module] : nullptr;
    }

private:
    Array<Borrow<ControlRig>> borrows_;
    Array<const ControlRig*> rigs_;
};

} // namespace rocks
