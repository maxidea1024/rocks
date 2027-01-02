#pragma once

#include "../Private/Rig/IkRigEdits.h"
#include "AnimationEditsTestSupport.h"

#include <IkRig/FullBodyIkSolverDefinition.generated.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigModule.h>
#include <IkRig/LimbIkSolverDefinition.generated.h>
#include <IkRig/LimbIkSolverDefinition.h>

// 실제 에셋으로 IK Rig의 편집을 시험하는 장면이다(Docs/Design/IkRig 6.15절).
namespace rocks::editor::ik_rig_edits_test_support {

using namespace animation_edits_test_support;

inline constexpr uint64 RigId = 0x9220;

// 비어 있는 rig 에셋 하나다. 저장돼 있고 실행 취소 기록은 비어 있다.
struct RigBench : AssetEditsScene {
    RigBench() noexcept : AssetEditsScene("rig-edits", "rig-edits-engine") {
        ready = areClipsReady && RegisterIkRigTypes(env.modules).IsOk() &&
                Create<IkRig>("/Game/IK_Hero", RigId) && Save(RigId) && OpenDocument(RigId);
    }

    ~RigBench() noexcept {
        editing.Reset();
    }

    IkRigRecordArgs Args() noexcept {
        return {.document = document,
                .commands = &fieldEdits,
                .packages = &Packages(),
                .rig = Asset(RigId)};
    }

    IkRigEdits Edits() noexcept {
        IkRigEdits edits(Args());
        edits.SetOnFailed(IkRigEdits::FailedHandler::CreateLambda(
            [this](StringView, ErrorCode) noexcept { ++failures; }));
        return edits;
    }

    Name Intern(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    // object의 지금 값이다. 편집하는 동안에는 쥐지 않는다.
    template <class T>
    const T& Get(ObjectHandle object) noexcept {
        return *asset_test::Pointer<T>(Packages().Registry(), object);
    }

    const IkRig& Rig() noexcept {
        return Get<IkRig>(Asset(RigId));
    }

    template <class T>
    ObjectHandle AddSolver() noexcept {
        auto made = Edits().AddSolver(ObjectTypeIdOf<T>());
        CHECK(made);
        return made ? made.Value() : ObjectHandle{};
    }

    Name AddGoal(StringView name, StringView bone, Span<const ObjectHandle> solvers = {}) noexcept {
        Array<Name> made(env.allocator);
        const IkRigGoalRequest goal{.name = name, .bone = Intern(bone)};
        CHECK(Edits().AddGoals(Span<const IkRigGoalRequest>(&goal, 1), {.solvers = solvers}, made));
        return made.IsEmpty() ? Name{} : made[0];
    }

    bool Undo() noexcept {
        return History().Undo().IsOk();
    }

    bool Redo() noexcept {
        return History().Redo().IsOk();
    }

    bool ready = false;
};

} // namespace rocks::editor::ik_rig_edits_test_support
