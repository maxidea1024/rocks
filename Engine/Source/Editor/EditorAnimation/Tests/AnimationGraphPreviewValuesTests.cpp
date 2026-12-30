#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Preview/AnimationGraphPreviewMessage.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewValues.h"
#include "AnimationBlendEditsTestBench.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.generated.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>

#include <Base/InitializerList.h>

// 미리 보기에서 준 값의 주인과 안내 글의 차례다(Docs/Design/AnimationGraph 23.6절).
namespace animation_graph_preview_values_tests_file {

using namespace rocks;
using namespace rocks::editor;
using animation_blend_edits_test_support::ShowsAs;

namespace {

using Type = AnimationValueType;
using Message = AnimationGraphPreviewMessage;

struct Declared {
    StringView name;
    Type type = Type::Float;
};

struct ValuesBench {
    ValuesBench() noexcept {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && other.Initialize(NamePoolConfig{});
    }

    Name Intern(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool Give(StringView name, float x, Type type = Type::Float, uint32 scope = 0) noexcept {
        AnimationGraphValue value;
        value.x = x;
        return values.Set(Intern(name), type, value, scope).IsOk();
    }

    bool Has(StringView name, float x, Type type = Type::Float) noexcept {
        const AnimationGraphValue* const value = values.Find(Intern(name), type);
        return value != nullptr && value->x == x;
    }

    bool HasNone(StringView name, Type type = Type::Float) noexcept {
        return values.Find(Intern(name), type) == nullptr;
    }

    // 문서의 파라미터가 차례대로 이것이 되었다.
    template <class... Items>
    bool Follow(const Items&... items) noexcept {
        return FollowIn(AnimationGraphPreviewValues::MainScope, items...);
    }

    template <class... Items>
    bool FollowIn(uint32 scope, const Items&... items) noexcept {
        Array<AnimationCallValue> parameters(allocator);
        const bool made = (Add(parameters, items) && ...);
        const Array<AnimationCallValue>& declared = parameters;
        return made && values.Follow(declared.View(), scope).IsOk();
    }

    bool Add(Array<AnimationCallValue>& parameters, StringView name) noexcept {
        return Add(parameters, Declared{.name = name});
    }

    bool Add(Array<AnimationCallValue>& parameters, const Declared& item) noexcept {
        AnimationCallValue parameter;
        parameter.name = Intern(item.name);
        parameter.type = item.type;
        return parameters.TryPushBack(parameter).IsOk();
    }

    // 부르는 노드 하나만 있는 문서로 바꾼다. 묶음의 번호를 준다.
    uint32 Use(StringView path, uint64 graph = 1, uint64 node = 1) noexcept {
        values.BeginScopes();
        const auto scope = values.UseScope(
            {.node = {0, node}, .graph = AssetId{Guid{0, graph}}, .name = Intern(path)});
        values.EndScopes();
        CHECK(scope);
        return scope ? scope.Value() : NumericLimits<uint32>::Max();
    }

    // 컴포넌트에 주는 목록에 Float name이 x로 한 번 있는지다.
    bool Sends(StringView name, float x) noexcept {
        Array<AnimationGraphParameterValue> list(allocator);
        uint32 count = 0;
        float sent = 0.0f;
        CHECK(values.Write({.from = names, .to = other}, list));
        for (const AnimationGraphParameterValue& item : list) {
            const auto text = other.Acquire(item.name);
            if (text && text.Value().View() == name && item.type == Type::Float) {
                ++count;
                sent = item.value.x;
            }
        }

        return count == 1 && sent == x;
    }

    usize SentCount() noexcept {
        Array<AnimationGraphParameterValue> list(allocator);
        CHECK(values.Write({.from = names, .to = other}, list));
        return list.Size();
    }

    // 지금 문서가 검사를 통과했고 캐릭터가 그 판을 받았다.
    void Play(uint8 program) noexcept {
        values.NoteProgram(HashOf(program));
        values.NotePlayed(HashOf(program));
    }

    static ContentHash HashOf(uint8 number) noexcept {
        ContentHash hash{};
        hash.bytes[0] = number;
        return hash;
    }

    SystemAllocator allocator;
    NamePool names{allocator};
    // 컴포넌트가 쓰는 pool이다.
    NamePool other{allocator};
    AnimationGraphPreviewValues values{allocator};
    bool ready = false;
};

Message Choose(const AnimationGraphPreviewStatus& status) noexcept {
    return ChooseAnimationGraphPreviewMessage(status);
}

} // namespace

TEST(EditorAnimation_PreviewValuesSetAndReset) {
    ValuesBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.values.Revision() == 0);
    REQUIRE(bench.Give("Speed", 2.0f) && bench.Give("Speed", 3.0f));
    CHECK(bench.Has("Speed", 3.0f) && bench.values.Revision() == 2);
    // 타입이 다르면 다른 값이다.
    CHECK(bench.HasNone("Speed", Type::Int));

    AnimationGraphValue broken;
    broken.y = platform::PlatformMath::QuietNaN<float>();
    CHECK(bench.values.Set(bench.Intern("Speed"), Type::Vec2, broken).Error() ==
          ErrorCode::InvalidArgument);
    broken.y = platform::PlatformMath::Infinity<float>();
    CHECK(bench.values.Set(bench.Intern("Speed"), Type::Vec2, broken).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.values.Set(Name{}, Type::Float, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.values.Revision() == 2);

    bench.values.Reset(bench.Intern("Speed"), Type::Int);
    CHECK(bench.values.Revision() == 2);
    bench.values.Reset(bench.Intern("Speed"), Type::Float);
    CHECK(bench.HasNone("Speed") && bench.values.Revision() == 3);
}

TEST(EditorAnimation_PreviewValuesFollowARename) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Follow("Speed", "Lean") && bench.Give("Speed", 2.0f));
    REQUIRE(bench.Follow("Pace", "Lean"));
    CHECK(bench.Has("Pace", 2.0f) && bench.HasNone("Speed"));

    // 실행 취소하면 지금 값이 돌아온다.
    REQUIRE(bench.Give("Pace", 5.0f) && bench.Follow("Speed", "Lean"));
    CHECK(bench.Has("Speed", 5.0f));
    // 값을 거둔 뒤의 이름 바꾸기는 옛 값을 되살리지 않는다.
    bench.values.Reset(bench.Intern("Speed"), Type::Float);
    REQUIRE(bench.Follow("Pace", "Lean"));
    CHECK(bench.HasNone("Pace"));
}

// 타입을 바꾸고 이름도 바꾼 뒤 차례로 실행 취소하면 처음 타입으로 준 값이 돌아온다.
TEST(EditorAnimation_PreviewValuesKeepTheOtherType) {
    ValuesBench bench;
    const Declared asBool{.name = "A", .type = Type::Bool};
    REQUIRE(bench.ready && bench.Follow("A") && bench.Give("A", 1.0f));
    REQUIRE(bench.Follow(asBool));
    REQUIRE(bench.Follow(Declared{.name = "B", .type = Type::Bool}));
    REQUIRE(bench.Follow(asBool) && bench.HasNone("A", Type::Bool));
    REQUIRE(bench.Follow("A"));
    CHECK(bench.Has("A", 1.0f));
}

// 이름을 바꾼 것인지 분명하지 않으면 값을 옮기지 않는다. 준 값은 제 이름에 남는다.
TEST(EditorAnimation_PreviewValuesIgnoreOtherEdits) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Follow("A", "B", "C"));
    REQUIRE(bench.Give("A", 1.0f) && bench.Give("B", 2.0f));
    const uint64 revision = bench.values.Revision();
    // 순서를 바꾸거나 두 이름을 맞바꾼다.
    REQUIRE(bench.Follow("B", "A", "C"));
    // 처음 것을 지운다.
    REQUIRE(bench.Follow("A", "C"));
    REQUIRE(bench.Follow("C"));
    CHECK(bench.HasNone("C") && bench.Has("A", 1.0f) && bench.Has("B", 2.0f));
    // 지운 것을 되살린다.
    REQUIRE(bench.Follow("A", "C"));
    // 둘을 한꺼번에 바꾼다.
    REQUIRE(bench.Follow("X", "Y"));
    CHECK(bench.HasNone("X") && bench.HasNone("Y"));
    // 이름과 타입을 함께 바꾼다. 앞뒤의 수가 다르면 이름을 바꾼 것이 아니다.
    REQUIRE(bench.Follow("Y"));
    REQUIRE(bench.Follow("A", "Y"));
    REQUIRE(bench.Follow(Declared{.name = "Z", .type = Type::Int}, "Y"));
    CHECK(bench.HasNone("Z") && bench.HasNone("Z", Type::Int));
    // 타입만 바꾸면 앞의 타입으로 준 값은 쓰이지 않고, 되돌리면 돌아온다.
    REQUIRE(bench.Follow("Y"));
    REQUIRE(bench.Follow("A", "Y"));
    REQUIRE(bench.Follow(Declared{.name = "A", .type = Type::Bool}, "Y"));
    CHECK(bench.HasNone("A", Type::Bool) && bench.Has("A", 1.0f));
    CHECK(bench.values.Revision() == revision);
}

// 이름과 Name 값을 컴포넌트의 pool로 옮기고, 후처리면 경로를 붙인다.
TEST(EditorAnimation_PreviewValuesWriteForTheComponent) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Give("Speed", 2.0f));
    // 두 pool에서 같은 번호가 다른 이름이 되게 한다.
    REQUIRE(bench.other.TryIntern("Filler"));
    AnimationGraphValue stance;
    stance.name = bench.Intern("Crouch");
    REQUIRE(bench.values.Set(bench.Intern("Stance"), Type::Name, stance));

    Array<AnimationGraphParameterValue> list(bench.allocator);
    const auto isName = [&bench](Name name, StringView expected) noexcept {
        const auto text = bench.other.Acquire(name);
        return text && text.Value().View() == expected;
    };
    REQUIRE(bench.values.Write({.from = bench.names, .to = bench.other}, list));
    REQUIRE(list.Size() == 2);
    CHECK(isName(list[0].name, "Speed") && list[0].type == Type::Float && list[0].value.x == 2.0f);
    CHECK(isName(list[1].name, "Stance") && list[1].type == Type::Name &&
          isName(list[1].value.name, "Crouch"));

    const auto outer = bench.other.TryIntern("PostProcess");
    REQUIRE(outer && bench.values.Write(
                         {.from = bench.names, .to = bench.other, .outer = outer.Value()}, list));
    REQUIRE(list.Size() == 2);
    CHECK(isName(list[0].name, "PostProcess/Speed") && isName(list[1].name, "PostProcess/Stance"));
    CHECK(isName(list[1].value.name, "Crouch"));
}

// 앞의 판이 도는 동안에는 그 판의 이름으로 준다. 새 이름도 함께 주어 새 판의 첫 갱신이 쓴다.
TEST(EditorAnimation_PreviewValuesSendTheNamesOfThePlayedProgram) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Follow("Speed", "Lean") && bench.Give("Speed", 2.0f));
    bench.Play(1);
    CHECK(bench.Sends("Speed", 2.0f) && bench.SentCount() == 1);
    REQUIRE(bench.Follow("Pace", "Lean"));
    CHECK(bench.Sends("Speed", 2.0f) && bench.Sends("Pace", 2.0f));

    // 검사는 끝났지만 캐릭터가 아직 앞의 판을 재생한다.
    bench.values.NoteProgram(ValuesBench::HashOf(2));
    const uint64 revision = bench.values.Revision();
    bench.values.NotePlayed(ValuesBench::HashOf(1));
    CHECK(bench.Sends("Speed", 2.0f) && bench.values.Revision() == revision);
    bench.values.NotePlayed(ValuesBench::HashOf(2));
    CHECK(bench.Sends("Pace", 2.0f) && bench.SentCount() == 1);
    CHECK(bench.values.Revision() == revision + 1);
    // 같은 판을 다시 알려도 바뀔 것이 없다.
    bench.values.NotePlayed(ValuesBench::HashOf(2));
    CHECK(bench.values.Revision() == revision + 1);
}

// 오류가 있는 동안 두 이름을 맞바꿔도 도는 캐릭터의 값은 섞이지 않는다.
TEST(EditorAnimation_PreviewValuesKeepSwappedNamesApart) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Follow("A", "B"));
    REQUIRE(bench.Give("A", 1.0f) && bench.Give("B", 2.0f));
    bench.Play(1);
    REQUIRE(bench.Follow("Other", "B") && bench.Follow("Other", "A") && bench.Follow("B", "A"));
    CHECK(bench.Has("B", 1.0f) && bench.Has("A", 2.0f));
    CHECK(bench.Sends("A", 1.0f) && bench.Sends("B", 2.0f) && bench.SentCount() == 2);
    bench.Play(2);
    CHECK(bench.Sends("B", 1.0f) && bench.Sends("A", 2.0f) && bench.SentCount() == 2);
}

// 비운 이름을 새 파라미터에 주면 새 판이 돌 때까지 그 값을 주지 않는다.
TEST(EditorAnimation_PreviewValuesHoldAReusedName) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Follow("Speed") && bench.Give("Speed", 1.0f));
    bench.Play(1);
    REQUIRE(bench.Follow("Pace") && bench.Follow("Pace", "Speed") && bench.Give("Speed", 5.0f));
    CHECK(bench.Sends("Speed", 1.0f) && bench.Sends("Pace", 1.0f) && bench.SentCount() == 2);
    bench.Play(2);
    CHECK(bench.Sends("Speed", 5.0f) && bench.Sends("Pace", 1.0f) && bench.SentCount() == 2);
}

// 부르는 노드의 값은 경로로 준다. 노드의 이름을 바꿔도, 지웠다가 되살려도 남는다.
TEST(EditorAnimation_PreviewValuesOfACallingNode) {
    ValuesBench bench;
    REQUIRE(bench.ready && bench.Follow("Speed") && bench.Give("Speed", 1.0f));
    const uint32 upper = bench.Use("Upper");
    REQUIRE(bench.FollowIn(upper, "Speed") && bench.Give("Speed", 2.0f, Type::Float, upper));
    CHECK(bench.Has("Speed", 1.0f));
    CHECK(bench.Sends("Speed", 1.0f) && bench.Sends("Upper/Speed", 2.0f));
    bench.Play(1);

    CHECK(bench.Use("Torso") == upper);
    CHECK(bench.Sends("Upper/Speed", 2.0f) && bench.Sends("Torso/Speed", 2.0f));
    bench.Play(2);
    CHECK(bench.Sends("Torso/Speed", 2.0f) && bench.SentCount() == 2);

    // 노드를 지운다.
    bench.values.BeginScopes();
    bench.values.EndScopes();
    bench.Play(3);
    CHECK(bench.Sends("Speed", 1.0f) && bench.SentCount() == 1);
    CHECK(bench.Use("Torso") == upper && bench.Sends("Torso/Speed", 2.0f));

    // 없는 묶음이다.
    CHECK(!bench.Give("Speed", 1.0f, Type::Float, upper + 1));
    CHECK(bench.values.UseScope({.outer = upper + 1}).Error() == ErrorCode::InvalidArgument);
}

// 노드가 다른 그래프를 부르면 다른 묶음이다. 이름을 바꾼 것으로 보지 않는다.
TEST(EditorAnimation_PreviewValuesOfAnotherCalledGraph) {
    ValuesBench bench;
    REQUIRE(bench.ready);
    const uint32 first = bench.Use("Upper", 1);
    REQUIRE(bench.FollowIn(first, "Speed") && bench.Give("Speed", 2.0f, Type::Float, first));
    const uint32 second = bench.Use("Upper", 2);
    REQUIRE(second != first && bench.FollowIn(second, "Recoil"));
    CHECK(bench.values.Find(bench.Intern("Recoil"), Type::Float, second) == nullptr);
    CHECK(bench.SentCount() == 0);
    // 앞의 그래프로 되돌리면 값도 돌아온다.
    CHECK(bench.Use("Upper", 1) == first && bench.Sends("Upper/Speed", 2.0f));
}

// 겹치면 표의 위에 있는 것을 보인다.
TEST(EditorAnimation_PreviewMessageOrder) {
    using Choice = AnimationPreviewMeshChoice;
    AnimationGraphPreviewStatus status;
    CHECK(Choose(status) == Message::None);
    status.mesh = Choice::Chosen;
    status.isPlayFailed = true;
    CHECK(Choose(status) == Message::PlayFailed);
    status.hasWrongInputs = true;
    CHECK(Choose(status) == Message::NotPostProcess);
    status.unshown = UnshownEditsReason::MissingReference;
    CHECK(Choose(status) == Message::MissingAsset);
    status.unshown = UnshownEditsReason::NoFile;
    CHECK(Choose(status) == Message::NotSaved);
    status.hasErrors = true;
    CHECK(Choose(status) == Message::GraphErrors);
    status.isPlaying = true;
    CHECK(Choose(status) == Message::LastValid);
    status.isMeshFailed = true;
    CHECK(Choose(status) == Message::MeshFailed);
    status.mesh = Choice::NoMesh;
    CHECK(Choose(status) == Message::NoMesh);
    status.mesh = Choice::NoSkeleton;
    CHECK(Choose(status) == Message::NoSkeleton);

    // 읽기 전용 에셋은 저장된 그래프를 재생하므로 알릴 것이 없다.
    CHECK(Choose({.mesh = Choice::Chosen, .unshown = UnshownEditsReason::ReadOnly}) ==
          Message::None);
    CHECK(AnimationGraphPreviewMessageText(Message::None).IsEmpty());
    CHECK(ShowsAs(AnimationGraphPreviewMessageText(Message::NotSaved),
                  "Save the graph to see the preview"));
}

} // namespace animation_graph_preview_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
