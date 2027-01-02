#pragma once

#include "../IkRigSelection.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class IkRigState;

// Hierarchy의 행이 어느 솔버와 어느 사슬의 것인지다(Docs/Design/IkRig 6.10절). rig를 다시 읽은
// 뒤에 한 번 세어 둔다. 행과 거르기가 함께 쓴다.
//
// 사용 예:
//   ROCKS_RETURN_IF_ERROR(facts.Read(state));
//   const bool isItalic = facts.IsConnected({.name = bone}, selectedSolver);
class IkRigTreeFacts final {
public:
    explicit IkRigTreeFacts(Allocator& allocator) noexcept
        : allocator_(allocator), solvers_(allocator), goals_(allocator), bones_(allocator) {
    }

    // 오류: 솔버를 읽지 못함, 할당 실패. 실패하면 아무것도 이어지지 않은 것으로 본다.
    Result<void> Read(const IkRigState& state) noexcept;
    void Clear() noexcept;

    // item이 solver와 이어졌는지다. 본은 그 솔버가 움직이는 본이다. solver가 비면 아무 솔버나 본다.
    bool IsConnected(const IkRigItem& item, ObjectHandle solver = {}) const noexcept;
    // 본이 든 사슬이나 목표를 쓰는 사슬의 이름이다. 설정은 그것이 가리키는 본이나 목표를 본다.
    // 없으면 빈 이름이다. 사슬이 여럿이면 앞의 것이다.
    Name ChainOf(const IkRigItem& item) const noexcept;
    // 골반인 본이나 그 본의 설정이다.
    bool IsPelvis(const IkRigItem& item) const noexcept;

private:
    struct Solver {
        explicit Solver(Allocator& allocator) noexcept
            : bones(allocator), goals(allocator), goalSettings(allocator), boneSettings(allocator) {
        }

        ObjectHandle object{};
        // 이 솔버가 움직이는 본이다.
        HashSet<Name> bones;
        Array<Name> goals;
        Array<Name> goalSettings;
        Array<Name> boneSettings;
    };

    Result<void> ReadSolvers(const IkRigState& state) noexcept;
    Result<void> ReadChains(const IkRigState& state) noexcept;

    Allocator& allocator_;
    Array<Solver> solvers_;
    // 목표와 본이 든 첫 사슬이다.
    HashMap<Name, Name> goals_;
    HashMap<Name, Name> bones_;
    Name pelvis_{};
};

} // namespace rocks::editor
