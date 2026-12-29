#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeLiveConstant.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// PU8g2 컴파일 태그 조회 시험이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.4·9.19.11절 "조회"): 손으로 만든 PlumeCompiledSystemData로 값 태그 → 값, 즉시 상수 근원 →
// liveConstants value(바꾸면 바뀐 값, 이름은 대소문자 무시), User 근원 → 저장소 값(저장소 null·
// 타입 다름이면 거짓), 엔진 근원 → 거짓, 같은 이름 다른 타입 → 거짓, 이름은 byte 그대로, out 크기·
// 모르는 타입은 InvalidArgument(out 그대로).
namespace plume_compile_tag_lookup_tests_file {

using namespace rocks;

namespace {

constexpr StringView LookupValueTag = "Draw.Radius";
constexpr StringView LookupLiveTag = "Draw.Rate";
constexpr StringView LookupUserTag = "Draw.Size";
constexpr StringView LookupEngineTag = "Draw.Time";
constexpr StringView LookupLiveSource = "Constants.Fountain.State.Rate";
constexpr StringView LookupUserSource = "User.Size";
constexpr StringView LookupEngineSource = "Engine.DeltaTime";
constexpr float LookupValue = 2.0f;
constexpr float LookupLiveValue = 3.0f;
constexpr float LookupLiveChanged = 4.0f;
constexpr float LookupUserValue = 5.0f;
constexpr float LookupUntouched = -1.0f;
constexpr int32 LookupUserInt = 6;
constexpr uint32 LookupUnknownType = 9999;

Allocator& LookupAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// value의 byte 4개다(할당 실패면 빈 배열).
Array<uint8> LookupFloatBytes(float value) noexcept {
    Array<uint8> bytes(LookupAllocator());
    if (bytes.TryResize(sizeof(value))) {
        platform::MemoryCopy(bytes.Data(), &value, sizeof(value));
    }

    return bytes;
}

// 태그 하나를 더한다(source가 비면 값 태그). 할당 실패면 거짓이다.
bool AddTag(PlumeCompiledScriptData& script, StringView name, PlumeTypeId type, float value,
            StringView source) noexcept {
    PlumeCompiledTagData tag(LookupAllocator());
    tag.type = type;
    if (!tag.name.TryAppend(name)) {
        return false;
    }

    const bool filled = source.IsEmpty()
                            ? static_cast<bool>(tag.value.TryAppend(LookupFloatBytes(value).View()))
                            : static_cast<bool>(tag.source.TryAppend(source));
    return filled && static_cast<bool>(script.compileTags.TryPushBack(Move(tag)));
}

// 값 태그·즉시 상수 근원·User 근원·엔진 근원 태그를 가진 시스템 갱신 스크립트와 즉시 상수 하나다.
// 할당 실패면 거짓이다.
bool FillLookupData(PlumeCompiledSystemData& data) noexcept {
    PlumeLiveConstant constant(LookupAllocator());
    constant.type = PlumeTypes::Float;
    const Array<uint8> live = LookupFloatBytes(LookupLiveValue);
    return AddTag(data.systemUpdate, LookupValueTag, PlumeTypes::Float, LookupValue,
                  StringView()) &&
           AddTag(data.systemUpdate, LookupLiveTag, PlumeTypes::Float, 0.0f, LookupLiveSource) &&
           AddTag(data.systemUpdate, LookupUserTag, PlumeTypes::Float, 0.0f, LookupUserSource) &&
           AddTag(data.systemUpdate, LookupEngineTag, PlumeTypes::Float, 0.0f,
                  LookupEngineSource) &&
           constant.name.TryAppend(LookupLiveSource) &&
           constant.defaultValue.TryAppend(live.View()) && constant.value.TryAppend(live.View()) &&
           data.liveConstants.TryPushBack(Move(constant));
}

// name(type float)을 찾는다. 찾지 못하면 out은 LookupUntouched다.
Result<bool> FindFloat(const PlumeCompiledSystemData& data, StringView name,
                       const PlumeParameterStore* users, float& out) noexcept {
    out = LookupUntouched;
    return PlumeFindCompileTag(data, data.systemUpdate, name, PlumeTypes::Float, users,
                               Span<uint8>(reinterpret_cast<uint8*>(&out), sizeof(out)));
}

bool Finds(const PlumeCompiledSystemData& data, StringView name, const PlumeParameterStore* users,
           float expected) noexcept {
    float value = 0.0f;
    auto found = FindFloat(data, name, users, value);
    return found && found.Value() && value == expected;
}

bool Misses(const PlumeCompiledSystemData& data, StringView name,
            const PlumeParameterStore* users) noexcept {
    float value = 0.0f;
    auto found = FindFloat(data, name, users, value);
    return found && !found.Value() && value == LookupUntouched;
}

} // namespace

TEST(Plume_CompileTagLookupValue) {
    // 값 태그는 값 byte다. 이름은 byte 그대로(대소문자 다르면 없음)이고, 같은 이름의 다른 타입은
    // 없음이다.
    PlumeCompiledSystemData data;
    REQUIRE(FillLookupData(data));
    CHECK(Finds(data, LookupValueTag, nullptr, LookupValue));
    CHECK(Misses(data, "draw.radius", nullptr));
    CHECK(Misses(data, "Draw.Missing", nullptr));
    int32 asInt = LookupUserInt;
    auto typed =
        PlumeFindCompileTag(data, data.systemUpdate, LookupValueTag, PlumeTypes::Int, nullptr,
                            Span<uint8>(reinterpret_cast<uint8*>(&asInt), sizeof(asInt)));
    REQUIRE(static_cast<bool>(typed));
    CHECK(!typed.Value());
    CHECK(asInt == LookupUserInt);

    // 다른 스크립트의 태그는 보지 않는다.
    float value = LookupUntouched;
    auto other =
        PlumeFindCompileTag(data, data.systemSpawn, LookupValueTag, PlumeTypes::Float, nullptr,
                            Span<uint8>(reinterpret_cast<uint8*>(&value), sizeof(value)));
    REQUIRE(static_cast<bool>(other));
    CHECK(!other.Value());
}

TEST(Plume_CompileTagLookupLiveConstant) {
    // 즉시 상수 근원은 liveConstants의 value다(바꾸면 바뀐 값). 즉시 상수 이름은 대소문자를
    // 무시한다(UE FName).
    PlumeCompiledSystemData data;
    REQUIRE(FillLookupData(data));
    CHECK(Finds(data, LookupLiveTag, nullptr, LookupLiveValue));
    const Array<uint8> changed = LookupFloatBytes(LookupLiveChanged);
    platform::MemoryCopy(data.liveConstants[0].value.Data(), changed.Data(), changed.Size());
    CHECK(Finds(data, LookupLiveTag, nullptr, LookupLiveChanged));
    data.liveConstants[0].name.Clear();
    REQUIRE(
        static_cast<bool>(data.liveConstants[0].name.TryAppend("constants.fountain.state.rate")));
    CHECK(Finds(data, LookupLiveTag, nullptr, LookupLiveChanged));

    // 타입이 다른 즉시 상수는 근원이 아니다.
    data.liveConstants[0].type = PlumeTypes::Int;
    CHECK(Misses(data, LookupLiveTag, nullptr));
}

TEST(Plume_CompileTagLookupUser) {
    // User 근원은 저장소 값이다. 저장소가 null이거나 이름이 없거나 타입이 다르면 없음이다. 엔진
    // 근원은 찾지 못한다(UE도 같다).
    PlumeCompiledSystemData data;
    REQUIRE(FillLookupData(data));
    PlumeParameterStore users;
    REQUIRE(static_cast<bool>(users.AddParameter(LookupUserSource, PlumeTypes::Float)));
    REQUIRE(static_cast<bool>(users.SetFloat(LookupUserSource, LookupUserValue)));
    CHECK(Finds(data, LookupUserTag, &users, LookupUserValue));
    CHECK(Misses(data, LookupUserTag, nullptr));
    CHECK(Misses(data, LookupEngineTag, &users));

    PlumeParameterStore missing;
    CHECK(Misses(data, LookupUserTag, &missing));
    PlumeParameterStore typed;
    REQUIRE(static_cast<bool>(typed.AddParameter(LookupUserSource, PlumeTypes::Int)));
    REQUIRE(static_cast<bool>(typed.SetInt(LookupUserSource, LookupUserInt)));
    CHECK(Misses(data, LookupUserTag, &typed));
}

TEST(Plume_CompileTagLookupInvalid) {
    // out 크기가 타입 값 크기와 다르거나 타입이 등록되지 않았으면 InvalidArgument이고 out은
    // 그대로다.
    PlumeCompiledSystemData data;
    REQUIRE(FillLookupData(data));
    float wide[2] = {LookupUntouched, LookupUntouched};
    auto sized =
        PlumeFindCompileTag(data, data.systemUpdate, LookupValueTag, PlumeTypes::Float, nullptr,
                            Span<uint8>(reinterpret_cast<uint8*>(wide), sizeof(wide)));
    CHECK(!sized);
    CHECK(sized.Error() == ErrorCode::InvalidArgument);
    CHECK(wide[0] == LookupUntouched);
    CHECK(wide[1] == LookupUntouched);

    float value = LookupUntouched;
    auto unknown =
        PlumeFindCompileTag(data, data.systemUpdate, LookupValueTag, PlumeTypeId{LookupUnknownType},
                            nullptr, Span<uint8>(reinterpret_cast<uint8*>(&value), sizeof(value)));
    CHECK(!unknown);
    CHECK(unknown.Error() == ErrorCode::InvalidArgument);
    CHECK(value == LookupUntouched);
}

} // namespace plume_compile_tag_lookup_tests_file
