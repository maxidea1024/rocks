#pragma once

// 식생 편집기 시험의 공용 틀이다(Docs/Design/Foliage 11.3절, 11.4절): 획 시험의 World 위에 편집기의
// 기록부와 sink와 고른 것을 얹는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../FoliageTools/Tests/FoliageEditTestSupport.h"
#include "../Private/Selection/FoliageSelectionStep.h"
#include "../Private/Transactions/FoliageEditorSink.h"
#include "FoliagePaletteTestSupport.h"

#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/SceneComponent.generated.h>

namespace rocks::test::foliage_editor {

using namespace rocks::test::foliage_edit;

// bench의 World를 고치는 편집기다. bench보다 먼저 없앤다.
struct EditorRig {
    explicit EditorRig(StrokeBench& painted, editor::TransactionLimits limits = {}) noexcept
        : bench(painted), editing(FoliageAllocator(), painted.Current().Objects(),
                                  painted.Current().Access(), limits),
          sink(editing.History(), painted.Current()) {
        auto made = SharedPtr<FoliageSelectionState>::TryMake(FoliageAllocator());
        REQUIRE(made && editing.Start());
        selection = Move(made.Value());
        sink.SetLevelEditable(true);
    }

    World& Current() noexcept {
        return bench.Current();
    }

    editor::TransactionHistory& History() noexcept {
        return editing.History();
    }

    FoliageStroke BeginStroke(uint64 seed = 7) noexcept {
        auto stroke = FoliageStroke::Begin(Current(), sink, bench.search, {}, seed);
        if (!stroke) {
            platform::Fatal("The recorded foliage stroke did not start");
        }

        return Move(stroke.Value());
    }

    // 획 하나를 되돌리기 하나로 칠한다. 놓은 수를 돌려준다.
    usize Paint(const FoliagePaintType& type, double x, double y, uint64 seed = 7) noexcept {
        CHECK(sink.Begin("Paint"));
        usize added = 0;
        {
            FoliageStroke stroke = BeginStroke(seed);
            auto painted = stroke.Paint(type, StrokeBench::BrushAt(x, y));
            auto finished = stroke.Finish();
            CHECK(painted && finished && finished.Value());
            added = painted ? painted.Value().added : 0;
        }

        sink.End(true);
        CHECK(!History().IsOpen() && bench.surface.rig.Tick());
        return added;
    }

    // 열린 Transaction에서 component를 by만큼 옮긴다.
    void Shift(ObjectHandle component, const Vec3d& by) noexcept {
        PropertyPathBuffer path;
        auto lease = Current().Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path));
        shift_ = by;
        const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
        auto edited = EditObjects(Current().Objects(), Current().Access(),
                                  {Span<const ObjectHandle>(&component, 1),
                                   Span<const EditItem>(items), EditOrigin::User},
                                  &EditorRig::WriteShift, this);
        CHECK(edited && edited.Value().written == 1);
    }

    // 되돌리기 하나로 component를 by만큼 옮긴다.
    void ShiftOnce(ObjectHandle component, const Vec3d& by) noexcept {
        {
            editor::TransactionScope scope(History(), "Move");
            Shift(component, by);
        }

        CHECK(bench.surface.rig.Tick());
    }

    // 하나를 되돌린다. 하나라도 못 옮겼으면 거짓이다.
    bool Undo() noexcept {
        auto undone = History().Undo();
        return undone && undone.Value().structuralFailed == 0 && bench.surface.rig.Tick();
    }

    bool Redo() noexcept {
        auto redone = History().Redo();
        return redone && redone.Value().structuralFailed == 0 && bench.surface.rig.Tick();
    }

    // bench의 풀처럼 이미 레벨에 있던 타입이다. 되돌리기 기록은 비운다.
    bool AddToPalette(const SoftObjectRef<FoliageType>& type) noexcept {
        return foliage_palette::AddToPalette(Current(), History(), type);
    }

    StrokeBench& bench;
    editor::RegistryEditing editing;
    FoliageEditorSink sink;
    SharedPtr<FoliageSelectionState> selection;

private:
    static EditWrite WriteShift(void* user, ObjectHandle object, uint32) noexcept {
        auto& self = *static_cast<EditorRig*>(user);
        auto written = self.Current().With<SceneComponent>(
            object, [&self](SceneComponent& component) noexcept {
                Transform moved = component.RelativeTransform();
                moved.translation = moved.translation + self.shift_;
                return component.SetRelativeTransform(moved);
            });
        return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                       : EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    Vec3d shift_{};
};

} // namespace rocks::test::foliage_editor
#endif
