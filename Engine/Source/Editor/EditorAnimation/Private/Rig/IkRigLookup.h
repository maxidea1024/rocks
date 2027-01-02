#pragma once

#include "IkRigRecord.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRig.h>
#include <IkRigTools/IkRigEdit.h>

// IkRigEdits의 구현 파일들이 함께 쓰는 찾기와 되풀이다.
namespace rocks::editor::ik_rig_lookup {

// 그 이름을 가진 첫 줄의 번호다. 없거나 빈 이름이면 NoIkRigItem이다.
template <class Item>
usize FindItem(Span<const Item> items, Name name) noexcept {
    for (usize index = 0; index < items.Size(); ++index) {
        if (!name.IsNone() && items[index].name == name) {
            return index;
        }
    }

    return NoIkRigItem;
}

inline usize FindGoal(const IkRig& rig, Name name) noexcept {
    return FindItem(rig.goals.View(), name);
}

inline usize FindChain(const IkRig& rig, Name name) noexcept {
    return FindItem(rig.chains.View(), name);
}

// 바뀌었으면 참이다.
inline Result<bool> ReplaceName(Name& target, Name value) noexcept {
    const bool isChanged = target != value;
    target = value;
    return Result<bool>::Success(isChanged);
}

// edit(name)을 차례로 부른다. 하나라도 바뀌었으면 참이고, 첫 실패에서 멈춘다.
template <class Edit>
Result<bool> ForEveryName(Span<const Name> names, Edit&& edit) noexcept {
    bool isChanged = false;
    for (const Name name : names) {
        const Result<bool> edited = edit(name);
        if (!edited) {
            return Result<bool>::Failure(edited.Error());
        }

        isChanged = isChanged || edited.Value();
    }

    return Result<bool>::Success(isChanged);
}

// 솔버마다 edit(IkSolverLinkEditor&)를 부른다. 첫 실패에서 멈춘다.
template <class Edit>
Result<void> EditSolvers(IkRigRecord& record, Span<const ObjectHandle> solvers,
                         Edit&& edit) noexcept {
    for (const ObjectHandle solver : solvers) {
        if (auto done = record.EditSolver(solver, edit); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

// rig에 적힌 솔버를 겹치지 않게 읽는다. 빈 칸은 뺀다.
Result<void> ReadSolvers(IkRigRecord& record, const IkRigRecordArgs& args,
                         Array<ObjectHandle>& out) noexcept;

// rig의 모든 솔버에 edit를 부른다.
template <class Edit>
Result<void> EditEverySolver(IkRigRecord& record, const IkRigRecordArgs& args,
                             Edit&& edit) noexcept {
    Array<ObjectHandle> solvers(record.Registry().ObjectAllocator());
    auto read = ReadSolvers(record, args, solvers);
    return read ? EditSolvers(record, solvers.View(), edit) : Move(read);
}

// 목표를 지우고, 그 이름을 쓰는 사슬과 솔버에서도 뺀다. 이미 없으면 아무것도 하지 않는다.
Result<void> RemoveGoal(IkRigRecord& record, const IkRigRecordArgs& args, Name goal) noexcept;

} // namespace rocks::editor::ik_rig_lookup
