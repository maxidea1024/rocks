#include "../Private/ExchangeFieldReader.h"
#include "ExchangeMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <stdio.h>

// 덤프 객체를 칸 목록으로 읽는 도구의 시험이다(Docs/Design/UnrealExchange 25.4절).
using namespace rocks;
using namespace rocks::exchange_detail;
using namespace rocks::exchange_test;
namespace exchange_field_reader_tests_file {

namespace {

constexpr uint64 Row = 7;
constexpr uint64 UnknownRow = 9;

enum class Side : uint8 {
    Left,
    Right
};
constexpr StringView SideNames[] = {"Left", "Right"};
constexpr StringView OtherSides[] = {"Both"};

struct Values {
    bool flag = false;
    int32 count = 5;
    float ratio = 0.5f;
    float distance = 2.0f;
    Name name;
    Name bone;
    Vec3 axis{1.0f, 2.0f, 3.0f};
    Side side = Side::Left;
    bool inverted = true;
    Quatd turn = Quatd::Identity();
    Quatd spin = Quatd::Identity();
    float milliseconds = 1.0f;
    float inner = 0.0f;
};

// text를 Values로 읽은 결과다.
struct Attempt {
    Attempt(Allocator& allocator, MeshEnv& env, StringView text) noexcept
        : document(allocator), warnings(allocator) {
        if (!document.Parse(text).Succeeded()) {
            return;
        }

        ExchangeMeshContext context{failure, allocator, env.objects, env.access,
                                    nullptr, env.names, warnings};
        ExchangeFieldReader reader(context, "/Game/A.A", Row, "values");
        reader.SetUnknownDetail(UnknownRow);
        const ExchangeField group[] = {{"Inner", values.inner, UnitRange}};
        const ExchangeField fields[] = {
            {"bFlag", values.flag},
            {"Count", values.count, Between(0.0, 10.0)},
            {"Ratio", values.ratio, UnitRange},
            {"Distance", values.distance},
            {"Name", values.name},
            ExchangeField::Bone("Bone", values.bone),
            {"Axis", values.axis, AtLeast(-1.0)},
            {"Side", values.side, SideNames, OtherSides},
            ExchangeField::Inverted("bOff", values.inverted),
            ExchangeField::Rotator("Turn", values.turn),
            ExchangeField::Quaternion("Spin", values.spin),
            ExchangeField::UnitScale("Scale"),
            ExchangeField("Seconds", values.milliseconds, Between(0.0, 2.0)).Times(1000.0),
            {"Group", group},
            ExchangeField::Ignored("Old"),
        };
        auto read = reader.Read(document.Root(), fields);
        error = read ? ErrorCode::None : read.Error();
    }

    bool Clean() const noexcept {
        return error == ErrorCode::None && warnings.IsEmpty();
    }

    // key 하나만 detail로 알렸는지 본다.
    bool Warned(StringView key, uint64 detail) const noexcept {
        return error == ErrorCode::None && warnings.Size() == 1 &&
               warnings[0].code == AssetDiagnosticCode::UnsupportedSetting &&
               warnings[0].key == key && warnings[0].detail == detail;
    }

    JsonDocument document;
    Array<ExchangeSettingWarning> warnings;
    ExchangeMeshFailure failure;
    Values values;
    ErrorCode error = ErrorCode::InvalidArgument;
};

} // namespace

// 종류마다 값을 읽고, 없는 키는 그대로 두고, 버리는 키는 어떤 값이어도 넘어간다.
TEST(UnrealExchangeFieldReader_ReadsEveryKind) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        const Attempt all(allocator, env,
                          R"({"bFlag": true, "Count": 3, "Ratio": 0.25, "Distance": -4,
                              "Name": "Head", "Bone": {"BoneName": "spine_01"},
                              "Axis": {"X": 4, "Y": -0.5, "Z": 6}, "Side": "Right",
                              "Old": [1, {"Deep": null}]})");
        REQUIRE(all.Clean());
        const Values& values = all.values;
        CHECK(values.flag && values.count == 3 && values.ratio == 0.25f &&
              values.distance == -4.0f && values.side == Side::Right);
        CHECK(values.name == env.names.TryIntern("Head").Value() &&
              values.bone == env.names.TryIntern("spine_01").Value());
        CHECK(values.axis == Vec3(4.0f, -0.5f, 6.0f));

        const Attempt none(allocator, env, "{}");
        REQUIRE(none.Clean());
        const Values plain;
        CHECK(!none.values.flag && none.values.count == plain.count &&
              none.values.ratio == plain.ratio && none.values.name == Name{} &&
              none.values.axis == plain.axis && none.values.side == plain.side);

        // UE의 빈 이름은 문자열 None이다.
        const Attempt empty(allocator, env, R"({"Name": "None", "Bone": {"BoneName": "None"}})");
        CHECK(empty.Clean() && empty.values.name == Name{} && empty.values.bone == Name{});
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 리타깃 설정이 더한 종류(26장)다: 반대 뜻의 참·거짓, 회전 둘, 크기, 곱하는 수, 구조 안의 칸.
TEST(UnrealExchangeFieldReader_ReadsRetargetKinds) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        const Attempt all(allocator, env,
                          R"({"bOff": true, "Turn": {"Pitch": 0, "Yaw": 90, "Roll": 0},
                              "Spin": {"X": 0, "Y": 0, "Z": 2, "W": 0},
                              "Scale": {"X": 1, "Y": 1, "Z": 1}, "Seconds": 0.25,
                              "Group": {"Inner": 0.75}})");
        REQUIRE(all.Clean());
        const Quatd yaw = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
        CHECK(!all.values.inverted && all.values.milliseconds == 250.0f &&
              all.values.inner == 0.75f);
        CHECK(all.values.turn.x == yaw.x && all.values.turn.y == yaw.y &&
              all.values.turn.z == yaw.z && all.values.turn.w == yaw.w);
        CHECK(all.values.spin.z == 1.0 && all.values.spin.w == 0.0);

        const Attempt off(allocator, env, R"({"bOff": false})");
        CHECK(off.Clean() && off.values.inverted);

        const struct {
            StringView text;
            StringView key;
            uint64 detail;
        } warned[] = {
            {R"({"Side": "Both"})", "Side", Row},
            {R"({"Scale": {"X": 1, "Y": 2, "Z": 1}})", "Scale", Row},
            {R"({"Spin": {"X": 0, "Y": 0, "Z": 0, "W": 0}})", "Spin", Row},
            {R"({"Turn": {"Pitch": "nan", "Yaw": 0, "Roll": 0}})", "Turn", Row},
            {R"({"Seconds": 3})", "Seconds", Row},
            {R"({"Group": {"Inner": 2}})", "Inner", Row},
            {R"({"Group": {"Other": 2}})", "Other", UnknownRow},
            {R"({"Turn": {"Pitch": 0, "Yaw": 0, "Roll": 0, "W": 1}})", "W", UnknownRow},
            {R"({"Spin": {"X": 0, "Y": 0, "Z": 0, "W": 1, "Q": 1}})", "Q", UnknownRow},
            {R"({"Scale": {"X": 1, "Y": 1, "Z": 1, "W": 1}})", "W", UnknownRow},
            {R"({"Axis": {"X": 1, "Y": 1, "Z": 1, "W": 1}})", "W", UnknownRow},
            {R"({"Bone": {"BoneName": "a", "BoneIndex": 1}})", "BoneIndex", UnknownRow},
        };
        for (const auto& item : warned) {
            const Attempt attempt(allocator, env, item.text);
            CHECK(attempt.Warned(item.key, item.detail));
            // 쓸 수 없는 값은 앞의 값을 둔다. 범위를 벗어난 값은 자른 뒤 곱한다.
            CHECK(attempt.values.side == Side::Left && attempt.values.spin.w == 1.0 &&
                  attempt.values.turn.w == 1.0);
            CHECK(attempt.values.milliseconds == (item.key == "Seconds" ? 2000.0f : 1.0f));
        }

        for (const StringView text :
             {StringView(R"({"bOff": 0})"), StringView(R"({"Turn": 1})"),
              StringView(R"({"Turn": {"Pitch": true, "Yaw": 0, "Roll": 0}})"),
              StringView(R"({"Spin": [0, 0, 0, 1]})"), StringView(R"({"Scale": 1})"),
              StringView(R"({"Seconds": "1"})"), StringView(R"({"Group": 1})"),
              StringView(R"({"Group": {"Inner": "a"}})")}) {
            const Attempt attempt(allocator, env, text);
            CHECK(attempt.error == ErrorCode::CorruptData);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 이름과 경고의 할당이 실패하면 코드 없이 OutOfMemory다.
TEST(UnrealExchangeFieldReader_AllocationFailures) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        test::NFailAllocator failing(allocator);
        bool finished = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; !finished && attempt < 100; ++attempt) {
            failing.DisableFailure();
            NamePool names(failing);
            REQUIRE(names.Initialize());
            JsonDocument document(allocator);
            REQUIRE(document.Parse(R"({"Name": "NewBone", "Other": 1})").Succeeded());
            {
                Array<ExchangeSettingWarning> warnings(failing);
                ExchangeMeshFailure failure;
                ExchangeMeshContext context{failure, failing, env.objects, env.access,
                                            nullptr, names,   warnings};
                ExchangeFieldReader reader(context, "/Game/A.A", Row, "values");
                Name name;
                const ExchangeField fields[] = {{"Name", name}};
                failing.FailOnAttempt(attempt);
                auto read = reader.Read(document.Root(), fields);
                finished = failing.Attempts() < attempt;
                failures += finished ? 0 : 1;
                CHECK(finished ? static_cast<bool>(read)
                               : read.Error() == ErrorCode::OutOfMemory &&
                                     failure.code == AssetDiagnosticCode::None);
            }

            failing.DisableFailure();
            CHECK(names.Shutdown());
        }

        CHECK(finished && failures != 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 범위를 벗어난 수는 자르고, 유한하지 않은 수는 기본값으로 둔다. 모르는 키는 건너뛴다. 모두 알린다.
TEST(UnrealExchangeFieldReader_Warns) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        const Attempt high(allocator, env, R"({"Count": 11})");
        CHECK(high.Warned("Count", Row) && high.values.count == 10);
        const Attempt low(allocator, env, R"({"Count": -1})");
        CHECK(low.Warned("Count", Row) && low.values.count == 0);
        const Attempt edge(allocator, env,
                           R"({"Count": 10, "Ratio": 1, "Axis": )"
                           R"({"X": -1, "Y": -1, "Z": -1}})");
        CHECK(edge.Clean() && edge.values.count == 10 && edge.values.ratio == 1.0f);

        const Attempt ratio(allocator, env, R"({"Ratio": 1.5})");
        CHECK(ratio.Warned("Ratio", Row) && ratio.values.ratio == 1.0f);
        const Attempt axis(allocator, env, R"({"Axis": {"X": 0, "Y": -2, "Z": 0}})");
        CHECK(axis.Warned("Axis", Row) && axis.values.axis == Vec3(0.0f, -1.0f, 0.0f));

        // UE의 double은 float보다 클 수 있다.
        const Attempt huge(allocator, env, R"({"Distance": 1e300})");
        CHECK(huge.Warned("Distance", Row) && huge.values.distance == NumericLimits<float>::Max());

        for (const StringView text :
             {StringView(R"({"Ratio": "nan"})"), StringView(R"({"Ratio": "inf"})"),
              StringView(R"({"Ratio": "-inf"})")}) {
            const Attempt broken(allocator, env, text);
            CHECK(broken.Warned("Ratio", Row) && broken.values.ratio == 0.5f);
        }

        // 뒤의 칸은 계속 읽는다. 대소문자가 다르면 다른 키다.
        const Attempt unknown(allocator, env, R"({"count": 1, "Ratio": 0.75})");
        CHECK(unknown.Warned("count", UnknownRow) && unknown.values.count == 5 &&
              unknown.values.ratio == 0.75f);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 종류가 다른 값, 모르는 열거 이름, 객체가 아닌 것은 깨진 묶음이다.
TEST(UnrealExchangeFieldReader_Rejects) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        REQUIRE(env.registered);
        const StringView texts[] = {
            "[]",
            "null",
            R"({"bFlag": 1})",
            R"({"Count": 1.5})",
            R"({"Count": "1"})",
            R"({"Count": 3000000000})",
            R"({"Ratio": true})",
            R"({"Ratio": "fast"})",
            R"({"Name": 1})",
            R"({"Name": null})",
            R"({"Bone": "spine_01"})",
            R"({"Bone": {}})",
            R"({"Bone": {"BoneName": 1}})",
            R"({"Axis": [1, 2, 3]})",
            R"({"Axis": {"X": 1, "Y": 2}})",
            R"({"Side": "Up"})",
            R"({"Side": "left"})",
            R"({"Side": 1})",
        };
        for (const StringView text : texts) {
            const Attempt attempt(allocator, env, text);
            const bool failed = attempt.error == ErrorCode::CorruptData &&
                                attempt.failure.code == AssetDiagnosticCode::CorruptBundle &&
                                attempt.failure.detail == Row;
            CHECK(failed);
            if (!failed) {
                printf("    %.*s: error %d\n", static_cast<int>(text.ByteCount()), text.Data(),
                       static_cast<int>(attempt.error));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_field_reader_tests_file
