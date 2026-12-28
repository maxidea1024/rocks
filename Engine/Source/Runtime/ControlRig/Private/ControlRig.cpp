#include <ControlRig/ControlRig.h>

#include "ControlRigLog.h"

#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigProgramFile.h>
#include <Core/Move.h>

namespace rocks {

ControlRig::ControlRig(Allocator& allocator) noexcept
    : elements(allocator), controls(allocator),
#if ROCKS_WITH_EDITOR_DATA
      variables(allocator), document(allocator), layout(allocator), previewMesh(allocator),
      skeletonSource(allocator),
#endif
      program(allocator) {
}

namespace {

void LogProblem(const ControlRig& rig, const ControlRigProblem& problem, NamePool& names) noexcept {
    Name name;
    if (problem.element != ControlRigProblem::None) {
        name = rig.elements[problem.element].name;
    } else if (problem.control != ControlRigProblem::None) {
        name = rig.controls[problem.control].name;
    }

    auto lease = names.Acquire(name);
    Log::Error(LogControlRig, "Control rig {Asset}: {Problem} (element \"{Element}\")", rig.Id(),
               DescribeControlRigProblem(problem.kind),
               lease ? lease.Value().View() : StringView());
}

} // namespace

Result<void> ReadControlRigData(const ControlRig& rig, NamePool& names, ControlRigData& out,
                                const RigNodeRegistry& nodes) noexcept {
    if (rig.program.IsEmpty()) {
        Log::Error(LogControlRig, "Control rig {Asset} is not compiled", rig.Id());
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = out.hierarchy.GetAllocator();
    ControlRigData data(allocator);
    data.asset = rig.Id();
    Array<ControlRigProblem> problems(allocator);
    if (auto built = BuildRigHierarchy(rig, data.hierarchy, &problems); !built) {
        for (const ControlRigProblem& problem : problems) {
            LogProblem(rig, problem, names);
        }

        return built;
    }

    for (const ControlRigElement& element : rig.elements) {
        if (!element.isFromSkeleton || element.kind != RigElementKind::Bone) {
            continue;
        }

        const RigElementKey key{element.kind, element.name};
        if (auto added = data.skeletonBones.TryPushBack(data.hierarchy.Find(key)); !added) {
            return added;
        }
    }

    auto program = LoadRigProgram(rig.program.View(), nodes, names, allocator);
    if (!program) {
        Log::Error(LogControlRig, "The program of control rig {Asset} cannot be loaded ({Error})",
                   rig.Id(), ErrorCodeName(program.Error()));
        return Result<void>::Failure(program.Error());
    }

    data.program = Move(program.Value());
    out = Move(data);
    return Result<void>::Success();
}

} // namespace rocks
