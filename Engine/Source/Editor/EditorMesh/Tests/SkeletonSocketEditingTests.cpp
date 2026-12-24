#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonSocketEditing.h"
#include "MeshImportFlowTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <Base/InitializerList.h>

// 스킨 메시 창의 소켓 편집 시험이다(Docs/Design/MeshEditor 17.7절): 명령마다 두 에셋의 값, 고른 것,
// 실행 취소 하나, 이름, 부모 바꾸기, 클립보드, 고칠 수 없는 에셋.
namespace skeleton_socket_editing_tests_file {

using namespace mesh_skeleton_test;
using editor::SkeletonSocketEditing;
using editor::SkeletonSocketFilter;
using mesh_import_flow_test::RecordingWindow;

namespace {

constexpr SkeletonItemKind OnSkeleton = SkeletonItemKind::SkeletonSocket;
constexpr SkeletonItemKind OnMesh = SkeletonItemKind::MeshSocket;

struct EditBench {
    EditBench() noexcept : window(assets.scene.allocator, ""), editing(assets.scene.allocator) {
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
    SkeletonSocketEditing editing;
    usize records = 0;
    bool ready = false;
};

} // namespace

// 더하기는 스켈레톤에만 하고 새 소켓을 고른다. 이름은 두 에셋 어디에도 없는 것이다.
TEST(SkeletonSocketEditing_Add) {
    EditBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.editing.CanAdd());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
    REQUIRE(bench.editing.CanAdd() && bench.editing.Add());
    CHECK(bench.Recorded("Add Socket to Skeleton"));
    const StringView one[] = {"Grip", "Back", "spineSocket"};
    const StringView mesh[] = {"Grip"};
    CHECK(bench.Names(OnSkeleton, one) && bench.Names(OnMesh, mesh) &&
          bench.Picked(OnSkeleton, "spineSocket"));
    CHECK(bench.Socket(OnSkeleton, "spineSocket", [](const BoneSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d() && socket.relativeScale == Vec3d(1, 1, 1) &&
               socket.forceAlwaysAnimated;
    }) && bench.IsOn(OnSkeleton, "spineSocket", "spine"));

    // 메시에만 있는 이름도 피한다.
    REQUIRE(bench.assets.Change<SkeletalMesh>(
        bench.assets.scene.body, [&](SkeletalMesh& value) noexcept {
            return bench.assets.AddSocket(value.sockets, "spineSocket_0", "root");
        }));
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine") && bench.editing.Add());
    CHECK(bench.Picked(OnSkeleton, "spineSocket_1"));

    // 가상 본에도 더한다. 둘을 고르거나 보이지 않는 거르기면 꺼진다.
    REQUIRE(bench.Pick(SkeletonItemKind::VirtualBone, "VB hand") && bench.editing.Add());
    CHECK(bench.IsOn(OnSkeleton, "VB handSocket", "VB hand"));
    const SkeletonItemRef two[] = {bench.Ref(SkeletonItemKind::Bone, "spine"),
                                   bench.Ref(SkeletonItemKind::Bone, "hand")};
    REQUIRE(bench.Pick(two));
    CHECK(!bench.editing.CanAdd() && bench.editing.Add().Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
    for (const SkeletonSocketFilter hidden :
         {SkeletonSocketFilter::Mesh, SkeletonSocketFilter::None}) {
        bench.state->SetSocketFilter(hidden);
        CHECK(!bench.editing.CanAdd());
    }

    bench.state->SetSocketFilter(SkeletonSocketFilter::Skeleton);
    CHECK(bench.editing.CanAdd());
}

// 지우기는 두 에셋의 소켓을 함께 지우는 실행 취소 하나다. 본은 고른 채로 남는다.
TEST(SkeletonSocketEditing_Delete) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "hand"));
    CHECK(!bench.editing.CanDelete());
    const SkeletonItemRef picked[] = {bench.Ref(OnMesh, "Grip"), bench.Ref(OnSkeleton, "Back"),
                                      bench.Ref(SkeletonItemKind::Bone, "hand")};
    REQUIRE(bench.Pick(picked) && bench.editing.CanDelete() && bench.editing.DeleteSelected());
    CHECK(bench.Recorded("Delete Sockets"));
    // 같은 이름의 스켈레톤 소켓은 남는다.
    const StringView left[] = {"Grip"};
    const StringView both[] = {"Grip", "Back"};
    CHECK(bench.Names(OnMesh, {}) && bench.Names(OnSkeleton, left) &&
          bench.Picked(SkeletonItemKind::Bone, "hand"));
    REQUIRE(bench.Undo());
    CHECK(bench.Names(OnMesh, left) && bench.Names(OnSkeleton, both));
}

// 메시 소켓 만들기·지우기·올리기는 모든 값을 옮기고 이름을 지킨다.
TEST(SkeletonSocketEditing_MovesBetweenAssets) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets[1].relativeLocation = Vec3d(1.0, 2.0, 3.0);
        value.sockets[1].relativeScale = Vec3d(2.0, 2.0, 2.0);
        value.sockets[1].forceAlwaysAnimated = false;
        return true;
    }));
    const auto same = [](const BoneSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d(1.0, 2.0, 3.0) &&
               socket.relativeScale == Vec3d(2.0, 2.0, 2.0) && !socket.forceAlwaysAnimated;
    };

    // 이미 메시가 고친 소켓은 다시 만들지 않는다.
    REQUIRE(bench.Pick(OnSkeleton, "Grip"));
    CHECK(!bench.editing.CanCreateMeshSocket() && !bench.editing.CanPromote());
    REQUIRE(bench.Pick(OnSkeleton, "Back"));
    REQUIRE(bench.editing.CanCreateMeshSocket() && bench.editing.CreateMeshSocket());
    CHECK(bench.Recorded("Create Mesh Socket") && bench.Picked(OnMesh, "Back") &&
          bench.Socket(OnMesh, "Back", same) && bench.IsOn(OnMesh, "Back", "spine"));

    CHECK(!bench.editing.CanPromote());
    REQUIRE(bench.editing.CanRemoveMeshSocket() && bench.editing.RemoveMeshSocket());
    const StringView mesh[] = {"Grip"};
    CHECK(bench.Recorded("Delete Sockets") && bench.Picked(OnSkeleton, "Back") &&
          bench.Names(OnMesh, mesh));

    // 메시에만 있는 소켓을 올린다. 메시 소켓은 남는다.
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets.Clear();
        return true;
    }));
    bench.records = bench.UndoCount();
    REQUIRE(bench.Pick(OnMesh, "Grip"));
    CHECK(!bench.editing.CanRemoveMeshSocket());
    REQUIRE(bench.editing.CanPromote() && bench.editing.Promote());
    CHECK(bench.Recorded("Promote Socket") && bench.Names(OnSkeleton, mesh) &&
          bench.Names(OnMesh, mesh) && bench.Picked(OnMesh, "Grip"));
}

// 이름은 고른 에셋의 것만 바꾼다. 같은 에셋의 다른 이름, 빈 이름, "None"은 막는다.
TEST(SkeletonSocketEditing_Rename) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.editing.Rename(bench.Ref(OnSkeleton, "Grip"), "  Handle "));
    const StringView skeleton[] = {"Handle", "Back"};
    const StringView mesh[] = {"Grip"};
    CHECK(bench.Recorded("Rename Socket") && bench.Names(OnSkeleton, skeleton) &&
          bench.Names(OnMesh, mesh) && bench.Picked(OnSkeleton, "Handle"));

    CHECK(bench.NameError(OnSkeleton, "Handle", "  ", "Sockets must have a name!") &&
          bench.NameError(OnSkeleton, "Handle", "none", "\"none\" cannot be used as a name.") &&
          bench.NameError(OnSkeleton, "Handle", " _5", "\"_5\" cannot be used as a name.") &&
          bench.NameError(OnSkeleton, "Handle", "bACK", "Socket name in use!"));
    CHECK(bench.editing.Rename(bench.Ref(OnSkeleton, "Handle"), "Back").Error() ==
              ErrorCode::InvalidArgument &&
          bench.editing.Rename(bench.Ref(OnSkeleton, "Handle"), "_5").Error() ==
              ErrorCode::InvalidArgument &&
          bench.editing.Rename(bench.Ref(OnSkeleton, "Nothing"), "New").Error() ==
              ErrorCode::InvalidArgument &&
          bench.Unchanged());

    // 다른 에셋의 이름은 쓸 수 있고, 대소문자만 바꾸는 것도 바꾸기다.
    REQUIRE(bench.editing.Rename(bench.Ref(OnMesh, "Grip"), "Back"));
    REQUIRE(bench.editing.Rename(bench.Ref(OnSkeleton, "Handle"), "HANDLE"));
    const StringView cased[] = {"HANDLE", "Back"};
    CHECK(bench.Names(OnSkeleton, cased) && bench.IsOn(OnMesh, "Back", "hand"));
    REQUIRE(bench.Pick(OnSkeleton, "Handle"));
    CHECK(bench.editing.RenameTarget().HasValue());
    const SkeletonItemRef two[] = {bench.Ref(OnSkeleton, "Handle"), bench.Ref(OnMesh, "Back")};
    REQUIRE(bench.Pick(two));
    CHECK(!bench.editing.RenameTarget().HasValue());
}

// 부모를 바꾸면 상대 변환은 그대로다. 자리를 지키면 기준 자세에서 제자리에 있게 바뀐다.
TEST(SkeletonSocketEditing_Reparent) {
    EditBench bench;
    REQUIRE(bench.ready);
    // root (0,0,0) → spine (0,0,10) → hand (5,0,0) 배율 2, tail은 (0,3,0)이다.
    const auto pose = [](BoneHierarchy& bones, uint32 spine, uint32 hand) noexcept {
        bones.referencePose[spine].translation.z = 10.0f;
        bones.referencePose[hand].translation.x = 5.0f;
        bones.referencePose[hand].scale = Vec3d(2.0, 2.0, 2.0);
        return true;
    };
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        value.sockets[1].relativeLocation = Vec3d(1.0, 0.0, 0.0);
        value.bones.referencePose[1].translation.y = 3.0f;
        return pose(value.bones, 2, 3);
    }));
    REQUIRE(bench.assets.Change<SkeletalMesh>(
        bench.assets.scene.body,
        [&](SkeletalMesh& mesh) noexcept { return pose(mesh.bones, 1, 2); }));

    const SkeletonItemRef back = bench.Ref(OnSkeleton, "Back");
    const SkeletonItemRef hand = bench.Ref(SkeletonItemKind::Bone, "hand");
    const SkeletonItemRef tail = bench.Ref(SkeletonItemKind::Bone, "tail");
    const auto at = [&](StringView name, Vec3d place) noexcept {
        return bench.Socket(OnSkeleton, name, [&](const BoneSocket& socket) noexcept {
            return (socket.relativeLocation - place).Length() < 1.0e-4;
        });
    };
    CHECK(!bench.editing.CanDrop(back, bench.Ref(SkeletonItemKind::Bone, "spine"), false) &&
          bench.editing.CanDrop(back, bench.Ref(SkeletonItemKind::Bone, "spine"), true));
    REQUIRE(bench.editing.Reparent(back, tail, false));
    CHECK(bench.Recorded("Re-parent Socket") && at("Back", Vec3d(1.0, 0.0, 0.0)) &&
          bench.IsOn(OnSkeleton, "Back", "tail"));

    // tail에서 (1,3,0)이던 자리는 hand(5,0,10, 배율 2)에서 (-2,1.5,-5)다.
    REQUIRE(bench.editing.Reparent(back, hand, true));
    CHECK(at("Back", Vec3d(-2.0, 1.5, -5.0)) && bench.IsOn(OnSkeleton, "Back", "hand"));
    CHECK(bench.Socket(OnSkeleton, "Back", [](const BoneSocket& socket) noexcept {
        return (socket.relativeScale - Vec3d(0.5, 0.5, 0.5)).Length() < 1.0e-4;
    }));
    // 가상 본의 자리는 타깃 본의 것이라 값이 그대로다.
    REQUIRE(
        bench.editing.Reparent(back, bench.Ref(SkeletonItemKind::VirtualBone, "VB hand"), true));
    CHECK(at("Back", Vec3d(-2.0, 1.5, -5.0)) && bench.IsOn(OnSkeleton, "Back", "VB hand"));

    // 메시에 없는 본에는 메시 소켓을 붙이지 않고, 소켓이나 본이 아닌 것은 놓을 수 없다.
    const SkeletonItemRef grip = bench.Ref(OnMesh, "Grip");
    CHECK(!bench.editing.CanDrop(grip, tail, false) && !bench.editing.CanDrop(grip, tail, true) &&
          !bench.editing.CanDrop(grip, back, false) && !bench.editing.CanDrop(hand, tail, false));
    bench.records = bench.UndoCount();
    CHECK(bench.editing.Reparent(grip, tail, false).Error() == ErrorCode::InvalidArgument &&
          bench.Unchanged());
}

// 복제는 같은 에셋에 비어 있는 이름으로 더하고 고른다. 지금 부모에도 된다.
TEST(SkeletonSocketEditing_Duplicate) {
    EditBench bench;
    REQUIRE(bench.ready);
    const SkeletonItemRef hand = bench.Ref(SkeletonItemKind::Bone, "hand");
    REQUIRE(bench.editing.DuplicateTo(bench.Ref(OnMesh, "Grip"), hand));
    const StringView mesh[] = {"Grip", "Grip_0"};
    CHECK(bench.Recorded("Copy Socket") && bench.Names(OnMesh, mesh) &&
          bench.Picked(OnMesh, "Grip_0") && bench.IsOn(OnMesh, "Grip_0", "hand"));
    REQUIRE(bench.editing.DuplicateTo(bench.Ref(OnMesh, "Grip_0"),
                                      bench.Ref(SkeletonItemKind::Bone, "root")));
    CHECK(bench.Picked(OnMesh, "Grip_1") && bench.IsOn(OnMesh, "Grip_1", "root"));
    REQUIRE(bench.Undo());
    CHECK(bench.Names(OnMesh, mesh));

    // 밑이름이 비어 있어도 번호를 붙인다. "None"이 밑이름이어도 빈 이름이 되지 않는다.
    REQUIRE(bench.editing.Rename(bench.Ref(OnMesh, "Grip"), "None_1") &&
            bench.editing.DuplicateTo(bench.Ref(OnMesh, "Grip_0"), hand));
    CHECK(bench.Picked(OnMesh, "Grip_1"));
    REQUIRE(bench.editing.DuplicateTo(bench.Ref(OnMesh, "None_1"), hand));
    CHECK(bench.Picked(OnMesh, "None_0"));
}

// 메시 소켓의 자리는 메시의 기준 자세로 지킨다. 새 부모의 자리를 알 수 없으면 상대 변환은 그대로고
// 로그에 남긴다.
TEST(SkeletonSocketEditing_KeepsTheMeshPlace) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(
        bench.assets.Change<SkeletalMesh>(bench.assets.scene.body, [](SkeletalMesh& mesh) noexcept {
            mesh.bones.referencePose[2].translation.x = 5.0f;
            return true;
        }));
    const SkeletonItemRef grip = bench.Ref(OnMesh, "Grip");
    const auto at = [&](Vec3d place) noexcept {
        return bench.Socket(OnMesh, "Grip", [&](const BoneSocket& socket) noexcept {
            return (socket.relativeLocation - place).Length() < 1.0e-4;
        });
    };
    REQUIRE(at(Vec3d()));
    REQUIRE(bench.editing.Reparent(grip, bench.Ref(SkeletonItemKind::Bone, "root"), true));
    CHECK(at(Vec3d(5.0, 0.0, 0.0)) && bench.IsOn(OnMesh, "Grip", "root"));

    // 타깃이 스켈레톤에만 있는 가상 본은 메시의 기준 자세에 없다.
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        value.virtualBones[0].targetBone = bench.assets.scene.Intern("tail");
        return true;
    }));
    WarningCapture capture;
    REQUIRE(
        bench.editing.Reparent(grip, bench.Ref(SkeletonItemKind::VirtualBone, "VB hand"), true));
    CHECK(capture.Take() == 1u && at(Vec3d(5.0, 0.0, 0.0)) &&
          bench.IsOn(OnMesh, "Grip", "VB hand"));
}

// 클립보드를 거친 소켓은 이름만 다르고 값이 같다. 깨진 글은 아무것도 바꾸지 않고 알린다.
TEST(SkeletonSocketEditing_Clipboard) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets[1].relativeLocation = Vec3d(0.1, -1.0e-7, 123456.789);
        value.sockets[1].relativeRotation = Rotator<double>{10.0, 20.0, 30.0};
        value.sockets[1].forceAlwaysAnimated = false;
        return true;
    }));
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "hand"));
    CHECK(!bench.editing.CanCopy() && !bench.editing.CanPaste(false));
    const SkeletonItemRef two[] = {bench.Ref(OnMesh, "Grip"), bench.Ref(OnSkeleton, "Back")};
    REQUIRE(bench.Pick(two) && bench.editing.CanCopy() && bench.editing.CopySelected());
    CHECK(bench.Unchanged());

    bench.state->Selection().Clear();
    REQUIRE(bench.editing.CanPaste(false) && !bench.editing.CanPaste(true));
    REQUIRE(bench.editing.Paste(false));
    CHECK(bench.Recorded("Paste Sockets"));
    const StringView skeleton[] = {"Grip", "Back", "Back_0"};
    const StringView mesh[] = {"Grip", "Grip_0"};
    CHECK(bench.Names(OnSkeleton, skeleton) && bench.Names(OnMesh, mesh) &&
          bench.state->Selection().Items().Size() == 2);
    CHECK(bench.IsOn(OnSkeleton, "Back_0", "spine") &&
          bench.Socket(OnSkeleton, "Back_0", [](const BoneSocket& socket) noexcept {
              return socket.relativeLocation == Vec3d(0.1, -1.0e-7, 123456.789) &&
                     socket.relativeRotation == Rotator<double>{10.0, 20.0, 30.0} &&
                     !socket.forceAlwaysAnimated;
          }));

    REQUIRE(bench.Undo());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "root") && bench.editing.CanPaste(true));
    REQUIRE(bench.editing.Paste(true));
    CHECK(bench.IsOn(OnSkeleton, "Back_0", "root") && bench.IsOn(OnMesh, "Grip_0", "root"));

    // 복사한 본이 그 에셋에 없으면 뿌리 본이다.
    REQUIRE(bench.Undo());
    REQUIRE(TestClipboard().TryAssign(
        "{\"rocksBoneSockets\":1,\"sockets\":[{\"skeleton\":false,\"name\":\"Lost\",\"bone\":"
        "\"tail\",\"location\":[1,2,3],\"rotation\":[0,0,0],\"scale\":[1,1,1],"
        "\"alwaysAnimated\":true}]}"));
    REQUIRE(bench.editing.Paste(false));
    CHECK(bench.IsOn(OnMesh, "Lost", "root"));

    bench.records = bench.UndoCount();
    const StringView broken[] = {"{\"rocksBoneSockets\":2,\"sockets\":[]}",
                                 "{\"rocksBoneSockets\":1,\"sockets\":[{\"name\":\"A\"}]}",
                                 "{\"rocksBoneSockets\":1,\"sockets\":[{\"skeleton\":false,"
                                 "\"name\":\" A\",\"bone\":\"root\",\"location\":[1,2,3],"
                                 "\"rotation\":[0,0,0],\"scale\":[1,1,1],"
                                 "\"alwaysAnimated\":true}]}",
                                 "{\"rocksBoneSockets\":1,"};
    for (const StringView text : broken) {
        REQUIRE(TestClipboard().TryAssign(text));
        const uint32 notices = bench.window.notices;
        CHECK(!bench.editing.Paste(false) && bench.window.notices == notices + 1);
        CHECK(bench.window.notice.View() == StringView("The sockets could not be changed."));
    }

    // 소켓 글이 아니면 아무 일도 없다.
    REQUIRE(TestClipboard().TryAssign("{\"rocksShapes\":1}"));
    const uint32 notices = bench.window.notices;
    CHECK(!bench.editing.CanPaste(false) && bench.editing.Paste(false) &&
          bench.window.notices == notices && bench.Unchanged());
}

// 스켈레톤이 없는 메시에는 메시 소켓만 있다. 스켈레톤의 소켓은 메시에 붙는다.
TEST(SkeletonSocketEditing_WithoutSkeleton) {
    EditBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Pick(OnSkeleton, "Back") && bench.editing.CopySelected());
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            return bench.assets.scene.Registry()
                .SetReference(bench.assets.scene.Access(), bench.assets.scene.body, mesh.skeleton,
                              ObjectHandle{})
                .IsOk();
        }));
    REQUIRE(!bench.state->Model().HasSkeleton());
    bench.records = bench.UndoCount();
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "spine"));
    CHECK(!bench.editing.CanAdd() && bench.editing.CanPaste(false));
    REQUIRE(bench.editing.Paste(false));
    CHECK(bench.IsOn(OnMesh, "Back", "spine") && bench.Picked(OnMesh, "Back"));
    CHECK(!bench.editing.CanPromote() && !bench.editing.CanRemoveMeshSocket() &&
          bench.editing.CanDelete());
}

// 읽기 전용 메시의 소켓은 고칠 수 없고 스켈레톤의 것은 고친다. 놓은 뒤에는 모두 꺼진다.
TEST(SkeletonSocketEditing_ReadOnly) {
    EditBench bench;
    REQUIRE(bench.ready);
    bench.assets.scene.bodyDoc->SetReadOnly(true);
    REQUIRE(bench.Pick(OnMesh, "Grip"));
    CHECK(!bench.editing.CanEdit(OnMesh) && bench.editing.CanEdit(OnSkeleton) &&
          !bench.editing.CanDelete() && !bench.editing.RenameTarget().HasValue() &&
          !bench.editing.CanRemoveMeshSocket() && bench.editing.CanCopy());
    CHECK(!bench.editing.CanDrop(bench.Ref(OnMesh, "Grip"),
                                 bench.Ref(SkeletonItemKind::Bone, "root"), true));
    // 두 에셋의 것을 함께 골랐으면 둘 다 고칠 수 있어야 한다.
    const SkeletonItemRef two[] = {bench.Ref(OnMesh, "Grip"), bench.Ref(OnSkeleton, "Back")};
    REQUIRE(bench.Pick(two) && bench.editing.CopySelected());
    CHECK(!bench.editing.CanDelete());
    // 못 고치는 쪽의 소켓이 들어 있으면 아무것도 붙이지 않고 알린다.
    CHECK(bench.editing.CanPaste(false) &&
          bench.editing.Paste(false).Error() == ErrorCode::PermissionDenied &&
          bench.window.notices == 1u && bench.Unchanged());

    REQUIRE(bench.Pick(OnSkeleton, "Back"));
    CHECK(bench.editing.CanDelete() && !bench.editing.CanCreateMeshSocket());
    bench.assets.scene.bodyDoc->SetReadOnly(false);
    REQUIRE(bench.Pick(OnMesh, "Grip") && bench.editing.CanDelete());

    // 스켈레톤이 쓰기 금지면 메시의 소켓만 고친다.
    REQUIRE(
        bench.assets.scene.assets.session.Packages().MarkWriteProtected(FixedId(BodySkeletonId)));
    CHECK(!bench.editing.CanEdit(OnSkeleton) && bench.editing.CanEdit(OnMesh) &&
          bench.editing.CanDelete());
    REQUIRE(bench.Pick(SkeletonItemKind::Bone, "hand"));
    CHECK(!bench.editing.CanAdd());
    bench.editing.Release();
    CHECK(!bench.editing.CanDelete() && !bench.editing.CanCopy() &&
          !bench.editing.CanPaste(false) && !bench.editing.CanEdit(OnSkeleton) &&
          bench.editing.DeleteSelected().Error() == ErrorCode::InvalidArgument);
}

} // namespace skeleton_socket_editing_tests_file

#endif
