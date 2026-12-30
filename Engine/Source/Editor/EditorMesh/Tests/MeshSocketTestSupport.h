#pragma once

#include "../Private/Sockets/MeshSocketEditing.h"
#include "MeshDetailsTestSupport.h"
#include "MeshImportFlowTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Mesh/Common/MeshSocket.h>

// 정적 메시 소켓 시험의 공용 재료다(Docs/Design/MeshEditor 16.5절 — MeshSocketEditingTests·
// SocketManagerPanelTests·MeshSocketToolsTests).
namespace mesh_socket_test {

using namespace rocks;
using namespace mesh_details_test;
using editor::MeshSocketEditing;
using editor::SocketField;
using mesh_import_flow_test::RecordingWindow;

constexpr StringView SocketFieldsOfMesh[] = {"sockets"};

// Box 메시에 소켓 셋을 둔다: "Muzzle"(임포트한 것, X 10, 태그 "gun"), "Grip"(X 20, 태그 "gun"),
// "Sight"(X 20, Y 5).
inline bool PutSockets(Scene& scene) noexcept {
    bool made = true;
    return scene.EditBox(SocketFieldsOfMesh, [&](StaticMesh& mesh) noexcept {
        mesh.sockets.Clear();
        for (const StringView name : {"Muzzle", "Grip", "Sight"}) {
            MeshSocket socket(scene.allocator);
            socket.name = scene.Intern(name);
            made = made && mesh.sockets.TryPushBack(Move(socket)).IsOk();
        }

        if (made) {
            mesh.sockets[0].createdAtImport = true;
            mesh.sockets[0].relativeLocation.x = 10.0;
            mesh.sockets[1].relativeLocation.x = 20.0;
            mesh.sockets[2].relativeLocation = Vec3d(20.0, 5.0, 0.0);
            made = mesh.sockets[0].tag.TryAssign("gun").IsOk() &&
                   mesh.sockets[1].tag.TryAssign("gun").IsOk();
        }
    }) && made;
}

// 소켓 셋이 있는 Box 메시의 소켓 편집이다.
struct SocketBench {
    SocketBench() noexcept : window(scene.allocator, "") {
        auto made = SharedPtr<MeshSocketEditing>::TryMake(scene.allocator, scene.allocator);
        if (!scene.ready || !made || !PutSockets(scene)) {
            return;
        }

        editing = Move(made.Value());
        ready = editing
                    ->Start({.document = scene.boxDoc,
                             .commands = &scene.commands,
                             .mesh = scene.box,
                             .window = &window})
                    .IsOk();
        records = UndoCount();
    }

    ~SocketBench() noexcept {
        if (editing) {
            editing->Release();
        }
    }

    usize UndoCount() noexcept {
        return scene.boxDoc->History().UndoCount();
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = UndoCount() == records + 1;
        records = UndoCount();
        return added && scene.boxDoc->History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return UndoCount() == records;
    }

    bool Undo() noexcept {
        const bool undone = scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess();
        records = UndoCount();
        return undone;
    }

    // 메시의 소켓 이름이 차례까지 names와 같고, 편집이 읽은 목록도 같은지다.
    bool Names(Span<const StringView> names) noexcept {
        const auto entries = editing->State().Entries();
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            if (mesh.sockets.Size() != names.Size() || entries.Size() != names.Size()) {
                return false;
            }

            String shown(scene.allocator);
            for (uint32 index = 0; index < names.Size(); ++index) {
                if (mesh.sockets[index].name != entries[index].name ||
                    !editing->NameText(index, shown) || shown.View() != names[index]) {
                    return false;
                }
            }

            return true;
        });
    }

    // 소켓 index를 fn(소켓)으로 본다.
    template <class Fn>
    bool Socket(uint32 index, Fn&& fn) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            return index < mesh.sockets.Size() && fn(mesh.sockets[index]);
        });
    }

    bool Select(Span<const uint32> sockets) noexcept {
        Array<uint32> next(scene.allocator);
        const bool copied = next.TryAppend(sockets).IsOk();
        editing->State().Select(Move(next));
        return copied;
    }

    bool Selected(Span<const uint32> sockets) noexcept {
        return editor::SameSockets(editing->State().Selected(), sockets);
    }

    Scene scene;
    RecordingWindow window;
    SharedPtr<MeshSocketEditing> editing;
    usize records = 0;
    bool ready = false;
};

} // namespace mesh_socket_test
