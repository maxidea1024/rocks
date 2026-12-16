#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"
#include "../Private/InspectorStructText.h"

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Inspector/InspectorClassLayout.h>
#include <UiFramework/Application/Platform.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldTestFixtures/InspectorMathFixture.generated.h>

// Inspector struct 행 복사·붙여넣기 시험이다(Docs/Design/RocksStrata 29장 ST6d2c1 — 창 없이): 글자
// 쓰기·읽기 규칙(순서 무관·괄호 없음·공백 구분·짧은 키·빠진 키·모르는 키·중복·모양 잘못), 벡터·
// Rotator·quaternion 행 복사 글자, 붙여넣기 Transaction 하나·제목("Paste Location"·"Paste
// Property"), 잘못된 글자는 명령 없음, 다른 값 행은 복사 불가.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_struct_paste_tests_file {

using editor::InspectorClassLayouts;
using editor::InspectorSource;
using editor::InspectorStructTextIssue;
using editor::InspectorTextComponent;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorActor;
using world_fixture::InspectorMathProbeComponent;

namespace {

constexpr StringView OffsetRow = "InspectorMathProbeComponent/Math/offset";
constexpr StringView TurnRow = "InspectorMathProbeComponent/Math/turn";
constexpr StringView SpinRow = "InspectorMathProbeComponent/Math/spin";
// Euler ↔ quaternion 왕복 허용 오차다.
constexpr double RotationTolerance = 1e-6;

// 가짜 클립보드다(ui::Platform 함수 포인터는 사용자 자료가 없어 파일 안 저장소를 쓴다).
constexpr usize FakeClipboardBytes = 256;
char clipboardBytes[FakeClipboardBytes]{};
usize clipboardSize = 0;

void SetClipboard(StringView text) noexcept {
    clipboardSize = text.ByteCount() < FakeClipboardBytes ? text.ByteCount() : FakeClipboardBytes;
    for (usize index = 0; index < clipboardSize; ++index) {
        clipboardBytes[index] = text.Data()[index];
    }
}

StringView Clipboard() noexcept {
    return StringView(clipboardBytes, clipboardSize);
}

Result<void> ReadFakeClipboard(String& output) noexcept {
    return output.TryAssign(Clipboard());
}

Result<void> WriteFakeClipboard(StringView text) noexcept {
    if (text.ByteCount() > FakeClipboardBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    SetClipboard(text);
    return Result<void>::Success();
}

constexpr ui::Platform FakePlatform{.readClipboardText = &ReadFakeClipboard,
                                    .writeClipboardText = &WriteFakeClipboard,
                                    .commandIsSuper = false};

bool Near(double left, double right) noexcept {
    const double difference = left - right;
    return difference <= RotationTolerance && difference >= -RotationTolerance;
}

bool SameRotation(const Quatd& left, const Quatd& right) noexcept {
    const double dot = left.x * right.x + left.y * right.y + left.z * right.z + left.w * right.w;
    return Near(dot < 0 ? -dot : dot, 1.0);
}

template <class Body>
void WithMath(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    (void)fixture.world->With<InspectorMathProbeComponent>(
        probe, [&](InspectorMathProbeComponent& value) noexcept {
            body(value);
            return Result<void>::Success();
        });
}

constexpr InspectorTextComponent VectorKeys[] = {{.name = "X"}, {.name = "Y"}, {.name = "Z"}};
constexpr InspectorTextComponent RotationKeys[] = {
    {.name = "Pitch", .alias = "P"}, {.name = "Yaw", .alias = "Y"}, {.name = "Roll", .alias = "R"}};

InspectorStructTextIssue Parse(StringView text, Span<const InspectorTextComponent> keys,
                               StringView (&values)[3]) noexcept {
    auto parsed = editor::ParseInspectorStructText(text, keys, Span<StringView>(values, 3));
    return parsed ? parsed.Value() : InspectorStructTextIssue::Malformed;
}

// 루트 SceneComponent를 가진 시험 Actor다(루트 위치·회전을 둔다).
ObjectHandle MakeRootedActor(Fixture& fixture, const Vec3d& location,
                             const Rotator<double>& rotation, ObjectHandle& root) noexcept {
    auto actor = fixture.world->SpawnActor<InspectorActor>();
    if (!actor) {
        return {};
    }

    auto added = fixture.world->AddComponent<SceneComponent>(actor.Value());
    if (!added) {
        return {};
    }

    root = added.Value();
    auto rooted = fixture.world->With<Actor>(
        actor.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(root); });
    auto placed = fixture.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        if (auto moved = scene.SetRelativeLocation(location); !moved) {
            return moved;
        }

        return scene.SetRelativeRotation(rotation.ToQuaternion());
    });
    return rooted && placed ? actor.Value() : ObjectHandle{};
}

Transform RootTransform(Fixture& fixture, ObjectHandle root) noexcept {
    Transform transform;
    (void)fixture.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        transform = scene.RelativeTransform();
        return Result<void>::Success();
    });
    return transform;
}

} // namespace

TEST(InspectorStructPaste_TextRules) {
    Fixture fixture;
    String text(fixture.allocator);
    const StringView names[] = {"X", "Y", "Z"};
    const StringView numbers[] = {"1", "2.5", "-3"};
    REQUIRE(editor::FormatInspectorStructText(names, numbers, text).IsOk());
    CHECK(text.View() == StringView("(X=1,Y=2.5,Z=-3)"));
    CHECK(!editor::FormatInspectorStructText(names, Span<const StringView>(numbers, 2), text));

    // 순서 무관·괄호 없음·공백 구분(UE ToString)·대소문자 무관이다.
    StringView values[3];
    CHECK(Parse(" ( Z=3 , x=1, Y = 2 ) ", VectorKeys, values) == InspectorStructTextIssue::None);
    CHECK(values[0] == StringView("1"));
    CHECK(values[1] == StringView("2"));
    CHECK(values[2] == StringView("3"));
    CHECK(Parse("X=1.000 Y=2.000 Z=3.000", VectorKeys, values) == InspectorStructTextIssue::None);
    CHECK(values[2] == StringView("3.000"));
    // Rotator는 짧은 키도 받는다(UE "Pitch=" → "P=").
    CHECK(Parse("P=10 Y=20 R=30", RotationKeys, values) == InspectorStructTextIssue::None);
    CHECK(values[1] == StringView("20"));
    CHECK(Parse("(Pitch=1,Yaw=2,Roll=3)", RotationKeys, values) == InspectorStructTextIssue::None);

    // 잘못된 글자다.
    CHECK(Parse("(X=1,Y=2)", VectorKeys, values) == InspectorStructTextIssue::MissingKey);
    CHECK(Parse("(X=1,Y=2,W=3)", VectorKeys, values) == InspectorStructTextIssue::UnknownKey);
    CHECK(Parse("(X=1,X=2,Z=3)", VectorKeys, values) == InspectorStructTextIssue::DuplicateKey);
    CHECK(Parse("(X=1,,Y=2,Z=3)", VectorKeys, values) == InspectorStructTextIssue::Malformed);
    CHECK(Parse("(X=1,Y,Z=3)", VectorKeys, values) == InspectorStructTextIssue::Malformed);
    CHECK(Parse("()", VectorKeys, values) == InspectorStructTextIssue::Malformed);
    CHECK(Parse("", VectorKeys, values) == InspectorStructTextIssue::Malformed);
}

TEST(InspectorStructPaste_TransformRowsCopyAndPaste) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor =
        MakeRootedActor(fixture, Vec3d(1.0, 2.5, -3.0), Rotator<double>(0.0, 90.0, 0.0), root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    source.SetPlatform(FakePlatform);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    REQUIRE(source.RootCount() > 0u);
    const uint64 transform = source.RootKey(0);
    REQUIRE(source.ChildCount(transform) >= 3u);
    const uint64 location = source.ChildKey(transform, 0);
    const uint64 rotation = source.ChildKey(transform, 1);

    // 위치 행 복사 글자다(왕복이 정확한 수).
    REQUIRE(source.CanCopy(location));
    source.OnCopy(location);
    CHECK(Clipboard() == StringView("(X=1,Y=2.5,Z=-3)"));

    // 붙여넣기는 Transaction 하나·"Paste Location"이다.
    SetClipboard("Z=30 X=10 Y=20");
    REQUIRE(source.CanPaste(location));
    source.OnPaste(location);
    CHECK(RootTransform(fixture, root).translation == Vec3d(10.0, 20.0, 30.0));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Paste Location"));

    // 회전 행은 Euler 글자다(Pitch·Yaw·Roll).
    REQUIRE(source.CanCopy(rotation));
    source.OnCopy(rotation);
    StringView angles[3];
    REQUIRE(Parse(Clipboard(), RotationKeys, angles) == InspectorStructTextIssue::None);

    SetClipboard("(P=10,Y=20,R=30)");
    source.OnPaste(rotation);
    CHECK(SameRotation(RootTransform(fixture, root).rotation,
                       Rotator<double>(10.0, 20.0, 30.0).ToQuaternion()));
    CHECK(fixture.History().UndoCount() == 2);
    CHECK(fixture.History().NextUndoTitle() == StringView("Paste Rotation"));

    // 잘못된 글자는 명령이 없다(Warning).
    SetClipboard("(X=1,Y=2)");
    source.OnPaste(location);
    SetClipboard("(X=1,Y=two,Z=3)");
    source.OnPaste(location);
    CHECK(fixture.History().UndoCount() == 2);
    CHECK(RootTransform(fixture, root).translation == Vec3d(10.0, 20.0, 30.0));

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(RootTransform(fixture, root).translation == Vec3d(1.0, 2.5, -3.0));
}

TEST(InspectorStructPaste_PropertyRowsAndMixedValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorMathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WithMath(fixture, first, [](InspectorMathProbeComponent& value) noexcept {
        value.offset = Vec3d(1.0, 2.0, 3.0);
        value.turn = Rotator<double>(10.0, 20.0, 30.0);
    });
    WithMath(fixture, second, [](InspectorMathProbeComponent& value) noexcept {
        value.offset = Vec3d(1.0, 5.0, 3.0);
        value.turn = Rotator<double>(10.0, 20.0, 30.0);
    });

    InspectorSource source(fixture.allocator);
    source.SetPlatform(FakePlatform);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 offset = source.FindKey(OffsetRow);
    const uint64 turn = source.FindKey(TurnRow);
    const uint64 spin = source.FindKey(SpinRow);
    REQUIRE(offset != 0);
    REQUIRE(turn != 0);
    REQUIRE(spin != 0);

    // 대상마다 다른 멤버가 있으면 복사하지 않는다(단일 값과 같다).
    CHECK(!source.CanCopy(offset));
    REQUIRE(source.CanCopy(turn));
    source.OnCopy(turn);
    CHECK(Clipboard() == StringView("(Pitch=10,Yaw=20,Roll=30)"));
    CHECK(source.CanCopy(spin));

    // 구획 행이 아니면 "Paste Property"이고 모든 대상에 같은 값이다.
    SetClipboard("(X=7,Y=8,Z=9)");
    REQUIRE(source.CanPaste(offset));
    source.OnPaste(offset);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Paste Property"));
    Vec3d offsets[2];
    WithMath(fixture, first,
             [&](InspectorMathProbeComponent& value) noexcept { offsets[0] = value.offset; });
    WithMath(fixture, second,
             [&](InspectorMathProbeComponent& value) noexcept { offsets[1] = value.offset; });
    CHECK(offsets[0] == Vec3d(7.0, 8.0, 9.0));
    CHECK(offsets[1] == Vec3d(7.0, 8.0, 9.0));

    // quaternion 행은 Euler 글자를 quaternion 하나로 바꿔 모든 대상에 쓴다.
    SetClipboard("(Pitch=0,Yaw=45,Roll=0)");
    REQUIRE(source.CanPaste(spin));
    source.OnPaste(spin);
    CHECK(fixture.History().UndoCount() == 2);
    Quatd spins[2];
    WithMath(fixture, first,
             [&](InspectorMathProbeComponent& value) noexcept { spins[0] = value.spin; });
    WithMath(fixture, second,
             [&](InspectorMathProbeComponent& value) noexcept { spins[1] = value.spin; });
    CHECK(SameRotation(spins[0], Rotator<double>(0.0, 45.0, 0.0).ToQuaternion()));
    CHECK(SameRotation(spins[1], Rotator<double>(0.0, 45.0, 0.0).ToQuaternion()));
    CHECK(Describe(source, offset).displayName.text.SourcePattern() == StringView("Offset"));
}

} // namespace inspector_struct_paste_tests_file

#endif
