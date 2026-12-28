// clip-retarget의 인수와 게임 값의 규칙이다(Docs/Design/PoseRetarget 6.5절).
#include "../Private/ClipRetargetArguments.h"
#include "../Private/RetargetGameValueText.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::clip_retarget_arguments_tests_file {

namespace {

using namespace rocks::commandlet_host;

constexpr StringView Retarget = "--retarget=/Game/R";
constexpr StringView SourceMesh = "--source-mesh=/Game/Human";
constexpr StringView TargetMesh = "--target-mesh=/Game/Dwarf";
constexpr StringView Walk = "/Game/Walk";

bool Parse(std::initializer_list<StringView> args, ClipRetargetArguments& out) noexcept {
    auto parsed =
        ParseClipRetargetArguments(Span<const StringView>(args.begin(), args.size()), out);
    return parsed && parsed.Value();
}

bool IsRefused(std::initializer_list<StringView> args) noexcept {
    SystemAllocator allocator;
    ClipRetargetArguments out(allocator);
    return !Parse(args, out);
}

// 꼭 있어야 하는 인수에 extra를 더하면 틀린 것이 되는지다.
bool IsRefusedWith(StringView extra, StringView second = "--keep-all-bones") noexcept {
    return IsRefused({Retarget, SourceMesh, TargetMesh, Walk, extra, second});
}

bool IsReading(RetargetGameValueKind kind, StringView text) noexcept {
    RetargetGameValue value;
    return ReadGameValue(Name{}, kind, text, value);
}

} // namespace

TEST(ClipRetargetArguments_ReadsEveryOption) {
    SystemAllocator allocator;
    ClipRetargetArguments given(allocator);
    REQUIRE(Parse({"/Game/Walk", Retarget, SourceMesh, TargetMesh, "/Game/Anims/",
                   "--folder=/Game/D", "--prefix=P_", "--suffix=_S", "--replace-from=Human",
                   "--replace-to=Dwarf", "--profile=Armed", "--profile=Tired",
                   "--game-value=aim=0.5", "--game-value=recoil=1,2,3", "--keep-all-bones",
                   "--overwrite", "--check", "--project=C:/a=b", "--wait=5"},
                  given));
    CHECK(given.retarget == "/Game/R");
    CHECK(given.sourceMesh == "/Game/Human" && given.targetMesh == "/Game/Dwarf");
    REQUIRE(given.sources.Size() == 2);
    CHECK(given.sources[0] == "/Game/Walk" && given.sources[1] == "/Game/Anims/");
    CHECK(given.folder == "/Game/D" && given.prefix == "P_" && given.suffix == "_S");
    CHECK(given.replaceFrom == "Human" && given.replaceTo == "Dwarf");
    REQUIRE(given.profiles.Size() == 2 && given.gameValues.Size() == 2);
    CHECK(given.profiles[0] == "Armed" && given.profiles[1] == "Tired");
    CHECK(given.gameValues[0] == "aim=0.5" && given.gameValues[1] == "recoil=1,2,3");
    CHECK(given.keepsAllBones && given.overwrites && given.isCheck);
    CHECK(!given.disablesProfiles && !given.isHelp);
    CHECK(given.project == "C:/a=b" && given.wait == "5");
}

TEST(ClipRetargetArguments_LeavesTheRestAtTheDefaults) {
    SystemAllocator allocator;
    ClipRetargetArguments given(allocator);
    REQUIRE(Parse({Retarget, SourceMesh, TargetMesh, Walk}, given));
    CHECK(given.folder.IsEmpty() && given.prefix.IsEmpty() && given.suffix.IsEmpty());
    CHECK(given.replaceFrom.IsEmpty() && given.replaceTo.IsEmpty());
    CHECK(given.profiles.IsEmpty() && given.gameValues.IsEmpty() && !given.disablesProfiles);
    CHECK(!given.keepsAllBones && !given.overwrites && !given.isCheck);

    ClipRetargetArguments none(allocator);
    REQUIRE(Parse({Retarget, SourceMesh, TargetMesh, Walk, "--profile=None"}, none));
    CHECK(none.disablesProfiles && none.profiles.IsEmpty());

    // 지울 글만 적을 수 있다.
    ClipRetargetArguments removed(allocator);
    CHECK(Parse({Retarget, SourceMesh, TargetMesh, Walk, "--replace-from=Human"}, removed));

    ClipRetargetArguments help(allocator);
    CHECK(Parse({"--help"}, help) && help.isHelp);
}

TEST(ClipRetargetArguments_RefusesOtherForms) {
    CHECK(IsRefused({}));
    CHECK(IsRefused({SourceMesh, TargetMesh, Walk}));
    CHECK(IsRefused({Retarget, TargetMesh, Walk}));
    CHECK(IsRefused({Retarget, SourceMesh, Walk}));
    CHECK(IsRefused({Retarget, SourceMesh, TargetMesh}));
    CHECK(!IsRefusedWith("--overwrite"));
    CHECK(IsRefusedWith("--keep-all-bones"));
    CHECK(IsRefusedWith("--check=1"));
    CHECK(IsRefusedWith("--Check"));
    CHECK(IsRefusedWith("--folder"));
    CHECK(IsRefusedWith("--folder="));
    CHECK(IsRefusedWith("--retarget=/Game/Other"));
    CHECK(IsRefusedWith("--suffix=_A", "--suffix=_B"));
    CHECK(IsRefusedWith("--replace-to=Dwarf"));
    CHECK(IsRefusedWith("--profile=none", "--profile=Armed"));
    CHECK(IsRefusedWith("--profile="));
    CHECK(IsRefusedWith("--wait=soon"));
    CHECK(IsRefusedWith("--unknown=1"));
    CHECK(IsRefusedWith("--help"));
    CHECK(IsRefusedWith(""));
}

TEST(ClipRetargetArguments_ReportsMissingMemory) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const StringView args[] = {Retarget, SourceMesh,        TargetMesh,
                               Walk,     "--profile=Armed", "--game-value=aim=1"};
    constexpr uint32 Lists = 3;
    for (uint32 attempt = 1; attempt <= Lists; ++attempt) {
        ClipRetargetArguments given(allocator);
        allocator.FailOnAttempt(attempt);
        CHECK(ParseClipRetargetArguments(args, given).Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
    }
}

TEST(RetargetGameValueText_ReadsEveryKind) {
    RetargetGameValue value;
    REQUIRE(ReadGameValue(Name{}, RetargetGameValueKind::Number, "-1.5e1", value));
    CHECK(value.kind == RetargetGameValueKind::Number && value.components[0] == -15.0);
    REQUIRE(ReadGameValue(Name{}, RetargetGameValueKind::Bool, "On", value));
    CHECK(value.kind == RetargetGameValueKind::Bool && value.components[0] == 1.0);
    REQUIRE(ReadGameValue(Name{}, RetargetGameValueKind::Bool, "false", value));
    CHECK(value.components[0] == 0.0);
    REQUIRE(ReadGameValue(Name{}, RetargetGameValueKind::Vector, "1,-2,0.5", value));
    CHECK(value.kind == RetargetGameValueKind::Vector);
    CHECK(value.components[0] == 1.0 && value.components[1] == -2.0 && value.components[2] == 0.5);

    // yaw 90도는 X를 Y로 보낸다.
    REQUIRE(ReadGameValue(Name{}, RetargetGameValueKind::Rotation, "0,90,0", value));
    CHECK(value.kind == RetargetGameValueKind::Rotation);
    const Quatd rotation(value.components[0], value.components[1], value.components[2],
                         value.components[3]);
    const Vec3d turned = rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    CHECK((turned - Vec3d(0.0, 1.0, 0.0)).Length() < 1.0e-9);
}

TEST(RetargetGameValueText_RefusesOtherForms) {
    for (const StringView text : {"", "x", "1,2", "inf", "nan", "1e999", "0.5 "}) {
        CHECK(!IsReading(RetargetGameValueKind::Number, text));
    }

    for (const StringView text : {"", "1", "yes", "tru"}) {
        CHECK(!IsReading(RetargetGameValueKind::Bool, text));
    }

    for (const StringView text : {"", "1", "1,2", "1,2,", "1,2,3,4", "1,x,3", "1,inf,3"}) {
        CHECK(!IsReading(RetargetGameValueKind::Vector, text));
        CHECK(!IsReading(RetargetGameValueKind::Rotation, text));
    }

    // 틀리면 앞의 값을 둔다.
    RetargetGameValue value = RetargetGameValue::Number(Name{}, 3.0);
    CHECK(!ReadGameValue(Name{}, RetargetGameValueKind::Vector, "1,2", value));
    CHECK(value.kind == RetargetGameValueKind::Number && value.components[0] == 3.0);
}

} // namespace rocks::clip_retarget_arguments_tests_file
