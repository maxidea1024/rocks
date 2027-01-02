#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 솔버 하나에 적힌 것이다.
struct IkRigSolverSnapshot {
    explicit IkRigSolverSnapshot(Allocator& allocator) noexcept
        : goals(allocator), goalSettings(allocator), boneSettings(allocator) {
    }

    ObjectHandle object{};
    TypeId type{};
    // "1 - Full Body IK"처럼 차례와 종류의 이름이다.
    Text title{};
    bool isEnabled = true;
    bool hasStartBone = false;
    bool hasEndBone = false;
    // 본의 설정을 적는 목록이 있는지다.
    bool hasBoneSettings = false;
    // 목표를 이을 칸이 있는지다.
    bool takesGoals = false;
    // 목표를 여럿 이을 수 있는지다. 거짓이면 잇는 목표가 앞의 것을 대신한다.
    bool takesManyGoals = false;
    // rig의 목표 가운데 이어진 것이다.
    Array<Name> goals;
    // 설정이 있는 목표와 본이다. 줄의 차례이고 빈 이름은 뺀다.
    Array<Name> goalSettings;
    Array<Name> boneSettings;
};

// rig 에셋의 이름과 솔버를 읽어 둔 것이다(Docs/Design/IkRig 6.6절). 창의 탭, 고른 것, 명령을 켤지
// 정하는 일이 함께 쓴다. 에셋이 바뀌면 다시 읽는다.
//
// 사용 예:
//   IkRigSnapshot snapshot(allocator);
//   if (auto read = snapshot.Read(packages, rig); !read) { ... }
class IkRigSnapshot final {
public:
    explicit IkRigSnapshot(Allocator& allocator) noexcept;

    // 오류: rig나 솔버를 읽지 못함, 할당 실패. 오류면 앞서 읽은 것을 그대로 둔다.
    Result<void> Read(EditorPackageSet& packages, ObjectHandle rig) noexcept;

    const IkRigSolverSnapshot* FindSolver(ObjectHandle solver) const noexcept;

    // 적힌 차례다. 빈 이름과 겹친 이름도 그대로다.
    Array<Name> goals;
    Array<Name> goalBones;
    Array<Name> chains;
    // 사슬마다의 두 본과 목표다. chains와 수와 차례가 같다.
    Array<Name> chainStartBones;
    Array<Name> chainEndBones;
    Array<Name> chainGoals;
    Array<Name> excludedBones;
    Name pelvisBone{};
    Name rootBone{};
    // 빈 칸과 겹친 객체는 뺀다.
    Array<IkRigSolverSnapshot> solvers;
    // 에셋의 목록 그대로다. 검사가 알린 솔버의 번호로 객체를 찾는다.
    Array<ObjectHandle> solverSlots;
};

} // namespace rocks::editor
