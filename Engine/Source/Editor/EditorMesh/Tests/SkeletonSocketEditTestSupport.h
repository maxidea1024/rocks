#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonEditing.h"
#include "MeshImportFlowTestSupport.h"
#include "MeshSkeletonTestSupport.h"

// 스킨 메시 창의 소켓 편집 시험이 함께 쓰는 재료다(Docs/Design/MeshEditor 17.7·17.8절).
namespace skeleton_socket_edit_test {

using namespace mesh_skeleton_test;
using editor::SkeletonEditing;
using mesh_import_flow_test::RecordingWindow;

inline constexpr SkeletonItemKind OnSkeleton = SkeletonItemKind::SkeletonSocket;
inline constexpr SkeletonItemKind OnMesh = SkeletonItemKind::MeshSocket;

// SkeletonScene을 소켓 편집에 건 시험대다.
struct EditBench {
    explicit EditBench(Allocator* sessionAllocator = nullptr) noexcept
        : assets(sessionAllocator), window(assets.scene.allocator, ""),
          editing(assets.scene.allocator) {
        Scene& scene = assets.scene;
        auto made = SharedPtr<SkeletonState>::TryMake(scene.allocator, scene.allocator);
        if (!assets.ready || !made || !TestClipboard().TryAssign("") ||
            !made.Value()->Start({.document = scene.bodyDoc, .mesh = scene.body})) {
            return;
        }

        state = Move(made.Value());
        ready = editing
                    .Start({.document = scene.bodyDoc,
                            .packages = &scene.assets.session.Packages(),
                            .mesh = scene.body,
                            .state = state,
                            .window = &window,
                            .platform = {.readClipboardText = &ReadTestClipboard,
                                         .writeClipboardText = &WriteTestClipboard}})
                    .IsOk();
        records = UndoCount();
    }

    ~EditBench() noexcept {
        editing.Release();
        if (state) {
            state->Release();
        }
    }

    usize UndoCount() noexcept {
        return assets.scene.bodyDoc->History().UndoCount();
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = UndoCount() == records + 1;
        records = UndoCount();
        return added && assets.scene.bodyDoc->History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return UndoCount() == records;
    }

    bool Undo() noexcept {
        const bool undone = assets.Undo();
        records = UndoCount();
        return undone;
    }

    bool Redo() noexcept {
        const bool redone = assets.Redo();
        records = UndoCount();
        return redone;
    }

    SkeletonItemRef Ref(SkeletonItemKind kind, StringView name) noexcept {
        return assets.Ref(kind, name);
    }

    bool Pick(Span<const SkeletonItemRef> items) noexcept {
        Array<SkeletonItemRef> next(assets.scene.allocator);
        const bool copied = next.TryAppend(items).IsOk();
        state->Selection().Select(Move(next));
        return copied;
    }

    bool Pick(SkeletonItemKind kind, StringView name) noexcept {
        return state->Selection().SelectOne(Ref(kind, name)).IsOk();
    }

    // 고른 것이 그 하나인지다.
    bool Picked(SkeletonItemKind kind, StringView name) noexcept {
        const Span<const SkeletonItemRef> items = state->Selection().Items();
        return items.Size() == 1 && items[0] == Ref(kind, name);
    }

    template <class T, class Fn>
    bool Read(ObjectHandle object, Fn&& fn) noexcept {
        auto borrowed = assets.scene.Registry().Resolve<T>(assets.scene.Access(), object);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(value.Value()->sockets.View());
    }

    template <class Fn>
    bool ReadSockets(SkeletonItemKind kind, Fn&& fn) noexcept {
        return kind == OnSkeleton ? Read<Skeleton>(assets.skeleton, fn)
                                  : Read<SkeletalMesh>(assets.scene.body, fn);
    }

    // 그 에셋의 소켓 이름이 차례까지 names와 같은지다. 대소문자도 본다.
    bool Names(SkeletonItemKind kind, Span<const StringView> names) noexcept {
        return ReadSockets(kind, [&](Span<const BoneSocket> sockets) noexcept {
            bool same = sockets.Size() == names.Size();
            for (usize index = 0; same && index < names.Size(); ++index) {
                const auto text = assets.scene.Registry().Names()->Acquire(sockets[index].name);
                same = text && text.Value().View() == names[index];
            }

            return same;
        });
    }

    // 그 에셋의 소켓 name을 fn(소켓)으로 본다. 없으면 거짓이다.
    template <class Fn>
    bool Socket(SkeletonItemKind kind, StringView name, Fn&& fn) noexcept {
        const Name wanted = assets.scene.Intern(name);
        return ReadSockets(kind, [&](Span<const BoneSocket> sockets) noexcept {
            for (const BoneSocket& socket : sockets) {
                if (socket.name == wanted) {
                    return static_cast<bool>(fn(socket));
                }
            }

            return false;
        });
    }

    bool IsOn(SkeletonItemKind kind, StringView name, StringView bone) noexcept {
        const Name wanted = assets.scene.Intern(bone);
        return Socket(kind, name,
                      [&](const BoneSocket& socket) noexcept { return socket.boneName == wanted; });
    }

    bool NameError(SkeletonItemKind kind, StringView name, StringView text,
                   StringView expected) noexcept {
        Text error;
        return !editing.ValidateName(Ref(kind, name), text, error) && ShowsAs(error, expected);
    }

    SkeletonScene assets;
    RecordingWindow window;
    SharedPtr<SkeletonState> state;
    SkeletonEditing editing;
    usize records = 0;
    bool ready = false;
};

} // namespace skeleton_socket_edit_test

#endif
