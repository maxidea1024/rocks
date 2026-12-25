#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshSocketTestSupport.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/RotatorInputBox.h>

// 소켓 편집 시험이다(Docs/Design/MeshEditor 16.5절 4–6): 명령마다 값, 고른 것, 실행 취소 하나와
// 되돌리기, 이름 만들기와 검사, 여러 소켓의 성분, 읽기 전용.
namespace mesh_socket_editing_tests_file {

using namespace rocks;
using namespace mesh_socket_test;
using editor::SharedSocketValues;

namespace {

constexpr uint32 Muzzle = 0;
constexpr uint32 Grip = 1;
constexpr uint32 Sight = 2;

bool NameError(const SocketBench& bench, uint32 socket, StringView text,
               StringView expected) noexcept {
    Text error;
    return !bench.editing->ValidateName(socket, text, error) && ShowsAs(error, expected);
}

} // namespace

// 만들기는 끝에 기본값으로 더하고 고른다. 이름은 "Socket", "Socket0", "Socket1" 순이다.
TEST(MeshSocketEditing_Create) {
    SocketBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.editing->Create());
    CHECK(bench.Recorded("Create Socket"));
    const StringView one[] = {"Muzzle", "Grip", "Sight", "Socket"};
    const uint32 created[] = {3};
    CHECK(bench.Names(one) && bench.Selected(created));
    CHECK(bench.Socket(3, [](const MeshSocket& socket) noexcept {
        return !socket.createdAtImport && socket.relativeLocation == Vec3d() &&
               socket.relativeScale == Vec3d(1.0, 1.0, 1.0) && socket.tag.IsEmpty();
    }));

    REQUIRE(bench.editing->Create() && bench.editing->Create());
    const StringView three[] = {"Muzzle", "Grip", "Sight", "Socket", "Socket0", "Socket1"};
    CHECK(bench.Names(three));
    // 가운데 이름이 비면 그 이름부터 쓴다. 대소문자만 다른 이름도 쓰는 이름이다.
    REQUIRE(bench.editing->Rename(4, "Free"));
    REQUIRE(bench.editing->Rename(3, "sOCKET"));
    REQUIRE(bench.editing->Create());
    const StringView reused[] = {"Muzzle", "Grip", "Sight", "sOCKET", "Free", "Socket1", "Socket0"};
    CHECK(bench.Names(reused));

    bench.records = bench.UndoCount();
    REQUIRE(bench.Undo());
    CHECK(bench.Names(Span<const StringView>(reused, 6)) && bench.Selected({}));
}

// 복제는 번호 차례로 끝에 더하고 새것을 고른 차례대로 고른다. 값은 같고 임포트한 표시는 떼며,
// 이름에는 비어 있는 번호가 붙는다.
TEST(MeshSocketEditing_Duplicate) {
    SocketBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.editing->DuplicateSelected() && bench.Unchanged());

    const uint32 both[] = {Grip, Muzzle};
    REQUIRE(bench.Select(both));
    REQUIRE(bench.editing->DuplicateSelected());
    CHECK(bench.Recorded("Duplicate Socket"));
    const StringView names[] = {"Muzzle", "Grip", "Sight", "Muzzle_0", "Grip_0"};
    const uint32 copies[] = {4, 3};
    CHECK(bench.Names(names) && bench.Selected(copies));
    CHECK(bench.Socket(3, [](const MeshSocket& socket) noexcept {
        return !socket.createdAtImport && socket.relativeLocation.x == 10.0 &&
               socket.tag.View() == "gun";
    }));
    CHECK(bench.Socket(Muzzle,
                       [](const MeshSocket& socket) noexcept { return socket.createdAtImport; }));

    // 번호가 붙은 것의 복제는 밑이름에서 다시 센다. 같은 밑이름 둘도 서로 겹치지 않는다.
    const uint32 same[] = {Muzzle, 3};
    REQUIRE(bench.Select(same));
    REQUIRE(bench.editing->DuplicateSelected());
    const StringView again[] = {"Muzzle", "Grip",     "Sight",   "Muzzle_0",
                                "Grip_0", "Muzzle_1", "Muzzle_2"};
    CHECK(bench.Names(again));

    // "None_1"은 쓸 수 있는 이름이고, 복제한 것도 빈 이름이 되지 않는다.
    const uint32 last[] = {6};
    REQUIRE(bench.editing->Rename(6, "None_1") && bench.Select(last));
    REQUIRE(bench.editing->DuplicateSelected());
    const StringView none[] = {"Muzzle", "Grip",     "Sight",  "Muzzle_0",
                               "Grip_0", "Muzzle_1", "None_1", "None_0"};
    CHECK(bench.Names(none));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.Names(again));

    bench.records = bench.UndoCount();
    REQUIRE(bench.Undo());
    CHECK(bench.Names(names) && bench.Selected({}));
}

TEST(MeshSocketEditing_Delete) {
    SocketBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.editing->DeleteSelected() && bench.Unchanged());

    const uint32 ends[] = {Sight, Muzzle};
    REQUIRE(bench.Select(ends));
    REQUIRE(bench.editing->DeleteSelected());
    CHECK(bench.Recorded("Delete Sockets"));
    const StringView left[] = {"Grip"};
    CHECK(bench.Names(left) && bench.Selected({}));
    REQUIRE(bench.Undo());
    const StringView names[] = {"Muzzle", "Grip", "Sight"};
    CHECK(bench.Names(names));
}

// 이름은 앞뒤 빈칸을 떼고, 빈 이름과 "None", 다른 소켓의 이름은 막는다(대소문자 무시). 대소문자만
// 바꾸는 것은 바꾸기다.
TEST(MeshSocketEditing_Rename) {
    SocketBench bench;
    REQUIRE(bench.ready);
    const uint32 grip[] = {Grip};
    REQUIRE(bench.Select(grip));
    REQUIRE(bench.editing->Rename(Grip, "  Handle "));
    CHECK(bench.Recorded("Set Socket Name"));
    const StringView names[] = {"Muzzle", "Handle", "Sight"};
    CHECK(bench.Names(names) && bench.Selected(grip));

    CHECK(NameError(bench, Grip, "   ", "Sockets must have a name!"));
    // NFC가 아닌 한글은 저장할 수 없다.
    CHECK(NameError(bench, Grip, "\u1100\u1161",
                    "The name is too long or has characters that cannot be saved."));
    CHECK(NameError(bench, Grip, "none", "\"none\" cannot be used as a name."));
    // 번호뿐인 글도 빈 이름이 된다.
    CHECK(NameError(bench, Grip, " _5 ", "\"_5\" cannot be used as a name."));
    CHECK(NameError(bench, Grip, "mUZZLE", "Socket name in use!"));
    Text error;
    CHECK(bench.editing->ValidateName(Grip, "HANDLE", error) &&
          bench.editing->ValidateName(Grip, "NeverUsedBefore", error));
    for (const StringView bad : {"", "None", "_5", "sight"}) {
        CHECK(bench.editing->Rename(Grip, bad).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(bench.editing->Rename(9, "Far").Error() == ErrorCode::InvalidArgument);
    CHECK(bench.editing->Rename(Grip, "Handle") && bench.Unchanged());

    REQUIRE(bench.editing->Rename(Grip, "HANDLE"));
    CHECK(bench.Recorded("Set Socket Name"));
    const StringView upper[] = {"Muzzle", "HANDLE", "Sight"};
    CHECK(bench.Names(upper));
    REQUIRE(bench.Undo());
    CHECK(bench.Names(names) && bench.Selected(grip));
    CHECK(bench.window.notices == 0u);
}

// 성분마다 값이 모두 같을 때만 그 값이고, 하나라도 기본값이 아니면 바뀐 필드다.
TEST(MeshSocketEditing_ReadSelected) {
    SocketBench bench;
    REQUIRE(bench.ready);
    SharedSocketValues none(bench.scene.allocator);
    CHECK(bench.editing->ReadSelected(none).Error() == ErrorCode::NotFound);

    const auto component = [](const SharedSocketValues& values, SocketField field,
                              uint32 index) noexcept {
        return values.components[static_cast<usize>(field)][index];
    };
    const uint32 pair[] = {Muzzle, Grip};
    REQUIRE(bench.Select(pair));
    SharedSocketValues guns(bench.scene.allocator);
    REQUIRE(bench.editing->ReadSelected(guns));
    CHECK(!component(guns, SocketField::Location, 0).HasValue());
    CHECK(component(guns, SocketField::Location, 1) == Optional<double>(0.0));
    CHECK(component(guns, SocketField::Scale, 2) == Optional<double>(1.0));
    CHECK(guns.sharesTag && guns.tag.View() == "gun");
    CHECK(guns.changed[static_cast<usize>(SocketField::Location)] &&
          guns.changed[static_cast<usize>(SocketField::Tag)] &&
          !guns.changed[static_cast<usize>(SocketField::Rotation)] &&
          !guns.changed[static_cast<usize>(SocketField::Scale)]);

    const uint32 other[] = {Grip, Sight};
    REQUIRE(bench.Select(other));
    SharedSocketValues mixed(bench.scene.allocator);
    REQUIRE(bench.editing->ReadSelected(mixed));
    CHECK(component(mixed, SocketField::Location, 0) == Optional<double>(20.0));
    CHECK(!component(mixed, SocketField::Location, 1).HasValue() && !mixed.sharesTag);
}

// 성분 하나를 정하면 고른 소켓 모두의 그 성분만 바뀐다. 되돌리기는 필드 하나를 기본값으로 한다.
TEST(MeshSocketEditing_SetValues) {
    SocketBench bench;
    REQUIRE(bench.ready);
    const uint32 pair[] = {Muzzle, Sight};
    REQUIRE(bench.Select(pair));
    REQUIRE(bench.editing->SetComponent(SocketField::Location, 2, 7.5));
    CHECK(bench.Recorded("Edit relativeLocation"));
    CHECK(bench.Socket(Muzzle, [](const MeshSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d(10.0, 0.0, 7.5);
    }));
    CHECK(bench.Socket(Sight, [](const MeshSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d(20.0, 5.0, 7.5);
    }));
    CHECK(bench.Socket(Grip, [](const MeshSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d(20.0, 0.0, 0.0);
    }));
    CHECK(bench.Selected(pair));
    CHECK(bench.editing->SetComponent(SocketField::Location, 2, 7.5) && bench.Unchanged());

    REQUIRE(bench.editing->SetComponent(SocketField::Rotation, ui::RotatorYawComponent, 90.0));
    CHECK(bench.Recorded("Edit relativeRotation"));
    REQUIRE(bench.editing->SetComponent(SocketField::Scale, 0, 2.0));
    REQUIRE(bench.editing->SetTag("scope"));
    CHECK(bench.Socket(Sight, [](const MeshSocket& socket) noexcept {
        return socket.relativeRotation.yaw == 90.0 && socket.relativeRotation.pitch == 0.0 &&
               socket.relativeRotation.roll == 0.0 && socket.relativeScale.x == 2.0 &&
               socket.tag.View() == "scope";
    }));

    for (const SocketField field :
         {SocketField::Location, SocketField::Rotation, SocketField::Scale, SocketField::Tag}) {
        REQUIRE(bench.editing->ResetField(field));
        SharedSocketValues values(bench.scene.allocator);
        REQUIRE(bench.editing->ReadSelected(values));
        CHECK(!values.changed[static_cast<usize>(field)]);
    }

    CHECK(bench.Socket(Muzzle, [](const MeshSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d() && socket.relativeRotation.yaw == 0.0 &&
               socket.relativeScale == Vec3d(1.0, 1.0, 1.0) && socket.tag.IsEmpty();
    }));
    bench.records = bench.UndoCount();
    REQUIRE(bench.Undo());
    CHECK(bench.Socket(
        Muzzle, [](const MeshSocket& socket) noexcept { return socket.tag.View() == "scope"; }));
}

// 읽기 전용 문서에서는 명령마다 실패하고 알린다. 메시와 고른 것은 그대로다.
TEST(MeshSocketEditing_ReadOnly) {
    SocketBench bench;
    REQUIRE(bench.ready);
    const uint32 pair[] = {Muzzle, Grip};
    REQUIRE(bench.Select(pair));
    CHECK(bench.editing->CanEdit());
    bench.scene.boxDoc->SetReadOnly(true);
    CHECK(!bench.editing->CanEdit());
    MeshSocketEditing& editing = *bench.editing;
    CHECK(!editing.Create() && !editing.DuplicateSelected() && !editing.DeleteSelected() &&
          !editing.Rename(Grip, "Handle") && !editing.SetComponent(SocketField::Location, 0, 1.0) &&
          !editing.SetTag("x") && !editing.ResetField(SocketField::Location));
    CHECK(bench.window.notices == 7u &&
          bench.window.notice.View() == "The sockets could not be changed.");
    bench.scene.boxDoc->SetReadOnly(false);
    const StringView names[] = {"Muzzle", "Grip", "Sight"};
    CHECK(bench.Names(names) && bench.Selected(pair) && bench.Unchanged());
}

// 밖에서 고친 메시를 따라간다. 놓은 뒤에는 소켓이 없고 명령은 NotReady다.
TEST(MeshSocketEditing_Lifetime) {
    SocketBench bench;
    REQUIRE(bench.ready);
    MeshSocketEditing other(bench.scene.allocator);
    CHECK(other.Start({}).Error() == ErrorCode::InvalidArgument);
    const MeshSocketEditing::StartArgs args{
        .document = bench.scene.boxDoc, .commands = &bench.scene.commands, .mesh = bench.scene.box};
    REQUIRE(other.Start(args));
    CHECK(other.Start(args).Error() == ErrorCode::AlreadyExists);

    const uint32 sight[] = {Sight};
    REQUIRE(bench.Select(sight));
    REQUIRE(bench.scene.EditBox(SocketFieldsOfMesh, [](StaticMesh& mesh) noexcept {
        CHECK(mesh.sockets.TryRemoveAt(Muzzle));
    }));
    const StringView names[] = {"Grip", "Sight"};
    const uint32 moved[] = {1};
    CHECK(bench.Names(names) && bench.Selected(moved));
    CHECK(other.State().Entries().Size() == 2u);

    bench.editing->Release();
    CHECK(bench.editing->State().Entries().IsEmpty() && bench.Selected({}));
    String text(bench.scene.allocator);
    CHECK(bench.editing->Create().Error() == ErrorCode::NotReady &&
          bench.editing->Rename(0, "X").Error() == ErrorCode::NotReady &&
          bench.editing->NameText(0, text).Error() == ErrorCode::NotReady);
    REQUIRE(PutSockets(bench.scene));
    CHECK(bench.editing->State().Entries().IsEmpty() && other.State().Entries().Size() == 3u);
    other.Release();
}

} // namespace mesh_socket_editing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
