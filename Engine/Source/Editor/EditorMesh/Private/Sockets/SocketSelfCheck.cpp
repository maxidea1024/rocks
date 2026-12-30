#include "SocketSelfCheck.h"

#include "../EditorMeshLog.h"
#include "MeshSocketEditing.h"
#include "MeshSocketTools.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace socket_self_check_file {

namespace {

constexpr StringView SocketCaptureName = "StaticMeshSocketManager.ppm";
constexpr StringView SocketsCaptureName = "StaticMeshSocketManagerMulti.ppm";

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Socket self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

} // namespace

} // namespace socket_self_check_file

using namespace socket_self_check_file;

bool CheckMeshSockets(ui::DockManager& docks, MeshSocketTools& tools,
                      const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    MeshSocketEditing& editing = tools.Editing();
    const usize before = editing.State().Entries().Size();
    Expect(docks.ActivateTab(StaticMeshEditorSocketManagerTab).IsOk() && editing.Create().IsOk() &&
               editing.SetComponent(SocketField::Location, 2, 50.0).IsOk() &&
               editing.Create().IsOk() && editing.State().Entries().Size() == before + 2 &&
               context.drawFrames.Execute(),
           "two sockets are created", passed);
    Expect(context.capture.Execute(SocketCaptureName), "the socket capture is written", passed);

    Array<uint32> both(editing.State().GetAllocator());
    for (usize index = before; index < editing.State().Entries().Size(); ++index) {
        Expect(both.TryPushBack(static_cast<uint32>(index)).IsOk(), "the sockets are selected",
               passed);
    }

    editing.State().Select(Move(both));
    Expect(context.drawFrames.Execute() && context.capture.Execute(SocketsCaptureName),
           "the capture of two selected sockets is written", passed);
    editing.State().Clear();
    Expect(docks.ActivateTab(StaticMeshEditorDetailsTab).IsOk() && context.drawFrames.Execute(),
           "the details tab returns to the front", passed);
    return passed;
}

} // namespace rocks::editor
