#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkSolverLinks.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class IkHierarchy;
class ObjectRegistry;
struct IkRigGoal;

// 솔버 하나가 적은 목표와 본을 읽고 고친다(Docs/Design/IkRig 6.4절). 솔버의 종류를 모르고
// IkSolverDefinition::Links가 알린 칸만 본다. 칸이 없는 일은 거짓이다. 편집 기록은 부르는 쪽이
// 연다. registry의 소유 스레드에서 부르고, 솔버보다 오래 들고 있지 않는다. 고치는 함수는 바뀌었으면
// 참을 준다. 오류: 솔버를 읽거나 고치지 못함(Busy 등), OutOfMemory. 오류가 나면 앞의 칸은 이미
// 바뀌었을 수 있으므로 기록을 되돌린다.
//
//   IkSolverLinkEditor editor(registry, access, solver);
//   if (auto opened = editor.Open(); !opened) { return opened; }
//   auto connected = editor.ConnectGoal(goal.name, goal.bone);
class ROCKS_IKRIGTOOLS_API IkSolverLinkEditor {
public:
    IkSolverLinkEditor(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle solver) noexcept;

    // 솔버가 알린 칸을 읽는다. 다른 함수보다 먼저 부른다. 오류: IkSolverDefinition이 아니거나 읽지
    // 못함.
    Result<void> Open() noexcept;

    // kind의 칸이 있는지다. 명령을 켤지 정하는 데 쓴다.
    bool Has(IkSolverLinkKind kind) const noexcept;

    // 목표가 이어져 있는지다.
    Result<bool> UsesGoal(Name goal) const noexcept;

    // bone의 설정이 목록에 있는지다.
    Result<bool> HasBone(Name bone) const noexcept;

    // 시작 본이다. 칸이 없거나 비었으면 빈 이름이다.
    Result<Name> StartBone() const noexcept;

    // kind(Goals, Bones)의 목록에서 name의 줄 번호다. 없으면 −1이다.
    Result<int32> FindItem(IkSolverLinkKind kind, Name name) const noexcept;

    // kind(Goals, Bones)의 목록에 적힌 이름을 줄의 차례대로 out 끝에 더한다. 빈 이름과 겹친 이름도
    // 그대로다. 칸이 없으면 더하지 않는다.
    Result<void> ReadItems(IkSolverLinkKind kind, Array<Name>& out) const noexcept;

    // --- 목표 ---

    // 목표를 잇는다. 목록에는 기본값인 줄을 더한다. 목표가 하나인 칸은 빈 것부터 쓰고, 모두 찼으면
    // 첫 칸의 목표를 바꾼다. 목표의 본을 함께 적는 칸에는 goalBone을 적는다.
    Result<bool> ConnectGoal(Name goal, Name goalBone) noexcept;

    // 잇기를 푼다. 목표의 본을 함께 적은 칸은 goalBone이면 비우고, 사용자가 따로 고른 본이면 둔다.
    Result<bool> DisconnectGoal(Name goal, Name goalBone) noexcept;

    Result<bool> RenameGoal(Name from, Name to) noexcept;

    // 목표를 다른 본에 놓은 뒤에 부른다. 목표의 본을 함께 적은 칸과 끝 본이 from이면 to로 바꾼다.
    Result<bool> MoveGoal(Name goal, Name from, Name to) noexcept;

    // --- 본 ---

    Result<bool> SetStartBone(Name bone) noexcept;
    Result<bool> SetEndBone(Name bone) noexcept;

    // 본의 설정을 기본값으로 더하거나 지운다.
    Result<bool> AddBone(Name bone) noexcept;
    Result<bool> RemoveBone(Name bone) noexcept;

    // --- 움직이는 본 ---

    // 솔버가 움직이는 본을 out에 표시한다(본마다 하나, 참이 움직이는 본). 목표의 본은
    // goals에서 찾는다. 시작 본이 메시에 없으면 모두 거짓이다.
    //
    //   auto marked = editor.MarkAffectedBones(hierarchy, rig.goals.View(), affected);
    Result<void> MarkAffectedBones(const IkHierarchy& hierarchy, Span<const IkRigGoal> goals,
                                   Array<bool>& out) const noexcept;

private:
    const IkSolverLink* Find(IkSolverLinkKind kind) const noexcept;
    Result<bool> WriteName(StringView path, Name value) noexcept;
    Result<bool> ReplaceName(StringView path, Name from, Name to) noexcept;
    Result<bool> SetBone(IkSolverLinkKind kind, Name bone) noexcept;
    Result<bool> AddItem(IkSolverLinkKind kind, Name name) noexcept;
    Result<bool> RemoveItem(IkSolverLinkKind kind, Name name) noexcept;
    static void MarkBelow(const IkHierarchy& hierarchy, uint32 bone, Array<bool>& out) noexcept;

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle solver_;
    IkSolverLinks links_;
};

// 솔버 객체가 알린 칸이 올바른지 본다. 게임이 솔버의 종류를 더했으면 시험에서 부른다. 경로가
// 없거나, 칸이 Name이 아니거나, 목록의 줄에 goal이나 bone이 없거나, 하나만 둘 칸이 둘이면
// InvalidArgument고, field가 있으면 그 경로를 준다. 목록은 줄을 하나 넣었다가 빼 보므로 편집 중인
// 에셋에 부르지 않는다. 오류: 솔버를 읽지 못함, OutOfMemory.
//
//   StringView field;
//   REQUIRE(CheckIkSolverLinks(registry, access, solver, &field));
ROCKS_IKRIGTOOLS_API Result<void> CheckIkSolverLinks(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle solver,
                                                     StringView* field = nullptr) noexcept;

} // namespace rocks
