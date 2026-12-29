#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigModuleView.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class ControlRig;
class ObjectRegistry;
struct ObjectAccessContext;

// 조립 rig의 모듈 목록과 그것이 가리키는 rig 에셋이다(Docs/Design/ControlRig 18.6절). 이것이 사는
// 동안 에셋을 빌리고 있으므로 읽는 동안만 두고, 그동안 목록을 고치지 않는다. 게임 스레드에서 쓴다.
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

    // rig의 목록을 연다. 앞에서 빌린 것은 놓는다. rig는 이것보다 오래 산다. 열 수 없는 것은 비워
    // 두고, 모듈을 읽을 때 MissingRig로 알린다. 오류: OutOfMemory. 그때는 비어 있다.
    Result<void> Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const ControlRig& rig) noexcept;

    // Open과 같고 rig들을 찾지 않는다. 모든 모듈이 MissingRig가 된다.
    Result<void> OpenWithoutRigs(const ControlRig& rig) noexcept;

    // 모듈 하나를 끝에 더하고 target을 연다. 편집기가 아직 owner에 넣지 않은 목록을 검사할 때 쓴다.
    // view의 rig는 보지 않는다. target이 owner 자신이면 owner다. 오류: OutOfMemory. 그때는 더하지
    // 않았다.
    Result<void> Add(ObjectRegistry& registry, const ObjectAccessContext& access,
                     const ControlRig& owner, ObjectHandle target,
                     const ControlRigModuleView& view) noexcept;

    void Clear() noexcept;

    // 목록의 차례다.
    Span<const ControlRigModuleView> Views() const noexcept {
        return views_.View();
    }

private:
    Array<Borrow<ControlRig>> borrows_;
    Array<ControlRigModuleView> views_;
};

} // namespace rocks
