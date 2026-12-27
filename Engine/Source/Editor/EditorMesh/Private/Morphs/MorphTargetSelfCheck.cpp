#include "MorphTargetSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "MeshMorphTools.h"
#include "MorphTargetList.h"
#include "MorphTargetPanel.h"
#include "MorphTargetRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/ListView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace morph_target_self_check_file {

namespace {

constexpr StringView CaptureName = "SkeletalMeshMorphTargets.ppm";

// 더하는 morph다. 앞의 것만 화면의 메시에 있다.
struct AddedMorph {
    StringView name;
    StringView attribute;
    uint32 lod = 0;
};

constexpr AddedMorph Added[] = {{"Smile", "Morph-Smile", 0}, {"Blink", "Morph-Blink", 1}};
constexpr StringView MorphFilePath = "Shapes/Smile.fbx";
constexpr uint32 DrawnVertices = 128;
constexpr float DrawnWeight = 0.5f;

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Morph target self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 메시에 Added의 이름만 있는 속성을 실행 취소 기록 하나로 더한다. 모자란 원본 LOD는 빈 것을 더한다.
Result<void> AddMorphs(const MorphTargetSelfCheckArgs& args) noexcept {
    ObjectRegistry& registry = args.history.Registry();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto add = [&]() noexcept -> Result<void> {
        auto borrowed = registry.ResolveForWrite<SkeletalMesh>(args.history.Access(), args.mesh);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        const auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        SkeletalMesh& mesh = *resolved.Value();
        for (const AddedMorph& morph : Added) {
            while (mesh.sourceLods.Size() <= morph.lod) {
                if (auto lod = mesh.sourceLods.TryPushBack(
                        SkeletalMeshSourceLod(mesh.sourceLods.GetAllocator()));
                    !lod) {
                    return lod;
                }
            }

            const auto name = names->TryIntern(morph.attribute);
            const auto target = names->TryIntern(morph.name);
            if (!name || !target) {
                return Result<void>::Failure(!name ? name.Error() : target.Error());
            }

            SkeletalMeshSourceLod& lod = mesh.sourceLods[morph.lod];
            lod.hasSource = true;
            // 기본 축소 설정은 앞 LOD를 줄인다. 자기 원본의 morph를 보이게 끈다.
            lod.reduction.percentTriangles = 1.0f;
            // 화면에 있는 morph는 파일에서 넣은 것으로 보인다.
            if (morph.lod == 0) {
                SkeletalMeshMorphFile file(lod.morphFiles.GetAllocator());
                file.morph = target.Value();
                if (auto path = file.file.path.TryAssign(MorphFilePath); !path) {
                    return path;
                }

                if (auto added = lod.morphFiles.TryPushBack(Move(file)); !added) {
                    return added;
                }
            }

            MeshAttributeRecord record;
            record.name = name.Value();
            record.element = MeshElement::Vertex;
            if (auto added = lod.source.attributes.TryPushBack(Move(record)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    return EditRecorded(args.history, args.packages, "Add Morph Targets",
                        Span<const ObjectHandle>(&args.mesh, 1), RecordedWrite::CreateLambda(add));
}

// 앞의 morph만 있는 화면의 메시를 보인다.
Result<void> ShowDrawnMorph(MeshMorphTools& tools, NamePool& names, Name drawn) noexcept {
    SystemAllocator allocator;
    SkinnedMeshShared mesh(allocator);
    mesh.names = &names;
    SkinnedMeshLodInfo lod(allocator);
    SkinnedMorphTarget morph;
    morph.name = drawn;
    morph.deltaCount = DrawnVertices;
    auto added = lod.morphTargets.TryPushBack(morph);
    if (added) {
        added = mesh.lods.TryPushBack(Move(lod));
    }

    if (added) {
        tools.ShowMesh(mesh);
    }

    return added;
}

} // namespace

} // namespace morph_target_self_check_file

using namespace morph_target_self_check_file;

bool CheckMorphTargets(const MorphTargetSelfCheckArgs& args,
                       const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    NamePool* const names = args.history.Registry().Names();
    const usize records = args.history.UndoCount();
    if (!Expect(names != nullptr && args.tools.State() && AddMorphs(args).IsOk(),
                "the mesh gets two morph targets", passed)) {
        return false;
    }

    MorphTargetState& state = *args.tools.State();
    const auto drawn = names->TryIntern(Added[0].name);
    const auto missing = names->TryIntern(Added[1].name);
    if (Expect(drawn && missing && ShowDrawnMorph(args.tools, *names, drawn.Value()).IsOk() &&
                   args.docks.ActivateTab(SkeletalMeshEditorMorphTargetsTab).IsOk() &&
                   context.drawFrames.Execute() && args.tools.Tab()->Panel() != nullptr,
               "the tab shows the morph targets", passed)) {
        const MorphTargetList& list = *args.tools.Tab()->Panel()->List();
        const Name target = drawn.Value();
        state.SetWeight(Span<const Name>(&target, 1), DrawnWeight);
        const MorphTargetRow* const row = list.FindRow(target);
        const MorphTargetRow* const blocked = list.FindRow(missing.Value());
        if (Expect(row != nullptr && blocked != nullptr && list.RootCount() == 2,
                   "both morph targets have rows", passed)) {
            Expect(row->Weight()->IsEnabled() && !blocked->Weight()->IsEnabled(),
                   "only the drawn morph target has a weight", passed);
            Expect(state.FindFile(target, 0) != nullptr && state.HasSource(0),
                   "the drawn morph target keeps its file", passed);
            Expect(list.List()->SetItemSelection(row->Item().key, true).IsOk() &&
                       context.drawFrames.Execute() &&
                       row->Weight()->Value() == static_cast<double>(DrawnWeight),
                   "the row shows its weight", passed);
        }

        Expect(context.capture.Execute(CaptureName), "the capture of the tab is written", passed);
    }

    // 메시와 화면의 메시, 앞의 탭을 되돌린다. 없어진 morph의 가중치는 상태가 버린다.
    SystemAllocator allocator;
    SkinnedMeshShared empty(allocator);
    empty.names = names;
    args.tools.ShowMesh(empty);
    Expect(args.history.UndoCount() == records + 1 && args.history.Undo().IsOk() &&
               state.Targets().IsEmpty() &&
               args.docks.ActivateTab(SkeletalMeshEditorSkeletonTreeTab).IsOk() &&
               context.drawFrames.Execute(),
           "the morph targets are undone", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
