#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Preview/AnimationGraphHeldLayer.h"
#include "../Private/Graph/Preview/AnimationGraphLayerPlace.h"
#include "../Private/Graph/Preview/AnimationGraphPlayedCall.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationCallSettings.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.generated.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>

#include <Base/InitializerList.h>

// 레이어에 고른 그래프와 그 안의 값이다(Docs/Design/AnimationGraph 27.4절). 컴포넌트 없이 문서와
// 도는 판의 차례만 본다.
namespace animation_graph_preview_layer_values_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr uint32 MainScope = AnimationGraphPreviewValues::MainScope;
constexpr uint32 NoScope = NumericLimits<uint32>::Max();
// 그래프의 번호다.
constexpr uint64 Idle = 1;
constexpr uint64 Rifle = 2;
constexpr uint64 Sword = 3;

// 문서의 Layer 노드 하나다.
struct Layer {
    StringView name;
    uint64 node = 1;
    uint64 chosen = 0;
    uint32 outer = MainScope;
    uint64 graph = Idle;
};

struct LayerValuesBench {
    LayerValuesBench() noexcept {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name Intern(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    static AssetId GraphOf(uint64 number) noexcept {
        return number != 0 ? AssetId{Guid{0, number}} : AssetId{};
    }

    static ContentHash HashOf(uint8 number) noexcept {
        ContentHash hash{};
        hash.bytes[0] = number;
        return hash;
    }

    // 읽는 문서에 있는 노드다. 그 묶음을 준다.
    uint32 Use(const Layer& layer) noexcept {
        const auto scope = values.UseScope({.outer = layer.outer,
                                            .node = {0, layer.node},
                                            .graph = GraphOf(layer.graph),
                                            .chosen = GraphOf(layer.chosen),
                                            .name = Intern(layer.name),
                                            .isLayer = true});
        CHECK(scope);
        return scope ? scope.Value() : NoScope;
    }

    // 문서가 노드 하나로 바뀌었다.
    uint32 Read(const Layer& layer) noexcept {
        values.BeginScopes();
        const uint32 scope = Use(layer);
        values.EndScopes();
        return scope;
    }

    template <class... Names>
    bool Declare(uint32 scope, const Names&... parameters) noexcept {
        Array<AnimationCallValue> declared(allocator);
        const bool made =
            (declared.TryPushBack(AnimationCallValue{.name = Intern(parameters)}).IsOk() && ...);
        const Array<AnimationCallValue>& read = declared;
        return made && values.Follow(read.View(), scope).IsOk();
    }

    bool Give(StringView name, float x, uint32 scope) noexcept {
        AnimationGraphValue value;
        value.x = x;
        return values.Set(Intern(name), AnimationValueType::Float, value, scope).IsOk();
    }

    // 지금 문서의 프로그램이 돈다.
    void Play(uint8 program, uint32 scope = MainScope) noexcept {
        values.NoteProgram(HashOf(program), scope);
        values.NotePlayed(HashOf(program), scope);
    }

    // 컴포넌트에 줄 레이어를 다시 만든다.
    bool Collect() noexcept {
        const Array<AnimationGraphHeldLayer>& kept = held;
        return values.CollectPlayed(names, kept.View(), calls).IsOk();
    }

    // 고른 것을 컴포넌트에 주었다.
    bool Show() noexcept {
        const bool collected = Collect();
        const Array<AnimationGraphPlayedCall>& given = calls;
        values.ShowPlayed(given.View());
        return collected;
    }

    // 마지막 Collect에서 path에 줄 그래프다. 그런 노드가 돌지 않으면 비어 있다.
    Optional<AssetId> Chosen(StringView path) noexcept {
        for (const AnimationGraphPlayedCall& call : calls) {
            if (call.path == Intern(path)) {
                return call.graph;
            }
        }

        return {};
    }

    // 컴포넌트에 주는 값이다. 주지 않으면 비어 있다. outer는 이 그래프가 든 자리다.
    Optional<float> Sent(StringView name, StringView outer = {}) noexcept {
        Array<AnimationGraphParameterValue> list(allocator);
        const Name place = outer.IsEmpty() ? Name{} : Intern(outer);
        CHECK(values.Write({.from = names, .to = names, .outer = place}, list));
        for (const AnimationGraphParameterValue& item : list) {
            if (item.name == Intern(name)) {
                return item.value.x;
            }
        }

        return {};
    }

    SystemAllocator allocator;
    NamePool names{allocator};
    AnimationGraphPreviewValues values{allocator};
    Array<AnimationGraphHeldLayer> held{allocator};
    Array<AnimationGraphPlayedCall> calls{allocator};
    bool ready = false;
};

} // namespace

// 고른 그래프는 다른 묶음이다. 되돌리면 앞의 값이 돌아온다.
TEST(EditorAnimation_PreviewLayerValuesHaveTheirOwnScope) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    const uint32 idle = bench.Read({.name = "Upper"});
    REQUIRE(bench.Declare(idle, "Speed") && bench.Give("Speed", 2.0f, idle));
    bench.Play(1);
    const uint32 rifle = bench.Read({.name = "Upper", .chosen = Rifle});
    REQUIRE(rifle != idle && bench.Declare(rifle, "Speed"));
    CHECK(bench.values.Find(bench.Intern("Speed"), AnimationValueType::Float, rifle) == nullptr);
    CHECK(bench.values.FirstScope(rifle) == idle && bench.values.FirstScope(idle) == idle);
    CHECK(bench.values.FirstScope(MainScope) == MainScope);
    REQUIRE(bench.Show());
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(bench.GraphOf(Rifle)));
    CHECK(!bench.Sent("Upper/Speed"));

    CHECK(bench.Read({.name = "Upper"}) == idle);
    REQUIRE(bench.Show());
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(AssetId{}));
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(2.0f));
    // 기본 그래프를 고른 것은 고르지 않은 것과 같다.
    CHECK(bench.Read({.name = "Upper", .chosen = Idle}) == idle);
}

// 문서에 오류가 있어 새 판이 없어도, 레이어를 주면 그 자리의 값이 새 그래프의 것이 된다.
TEST(EditorAnimation_PreviewLayerValuesSwitchAtOnce) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    const uint32 idle = bench.Read({.name = "Upper"});
    REQUIRE(bench.Declare(idle, "Speed") && bench.Give("Speed", 2.0f, idle));
    bench.Play(1);
    const uint32 rifle = bench.Read({.name = "Upper", .chosen = Rifle});
    REQUIRE(bench.Declare(rifle, "Speed") && bench.Give("Speed", 5.0f, rifle));
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(2.0f));
    const uint64 places = bench.values.PlaceRevision();
    REQUIRE(bench.Show());
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(5.0f));
    CHECK(bench.values.PlaceRevision() > places);

    // 거절되면 도는 그래프의 값으로 돌아가고, 다시 모아도 그대로다.
    const AnimationGraphLayerPlace place{.outer = MainScope, .node = {0, 1}};
    bench.values.ShowLayer(place, bench.GraphOf(Idle));
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(2.0f));
    REQUIRE(bench.held.TryPushBack({.place = place, .graph = bench.GraphOf(Rifle)}));
    REQUIRE(bench.Show());
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(bench.GraphOf(Rifle)));
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(2.0f));
    // 모르는 그래프면 그대로다.
    bench.values.ShowLayer(place, bench.GraphOf(Sword));
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(2.0f));
    bench.values.ShowLayer(place, bench.GraphOf(Rifle));
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(5.0f));
}

// 고른 그래프의 이름은 그 그래프의 프로그램으로 바뀐다. 주 그래프의 새 판과 섞이지 않는다.
TEST(EditorAnimation_PreviewLayerValuesFollowTheChosenProgram) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    (void)bench.Read({.name = "Upper"});
    bench.Play(1);
    const uint32 rifle = bench.Read({.name = "Upper", .chosen = Rifle});
    REQUIRE(bench.Declare(rifle, "A", "B") && bench.Give("A", 1.0f, rifle) &&
            bench.Give("B", 2.0f, rifle));
    bench.Play(7, rifle);
    REQUIRE(bench.Show());
    CHECK(!bench.values.ProgramOf(MainScope + 1));
    CHECK(bench.values.ProgramOf(rifle) == Optional<ContentHash>(bench.HashOf(7)));

    // 두 이름을 맞바꿨다. 새 판이 돌 때까지 앞의 이름으로 준다.
    REQUIRE(bench.Declare(rifle, "C", "B") && bench.Declare(rifle, "C", "A") &&
            bench.Declare(rifle, "B", "A"));
    bench.values.NoteProgram(bench.HashOf(8), rifle);
    bench.Play(2);
    CHECK(bench.Sent("Upper/A") == Optional<float>(1.0f) &&
          bench.Sent("Upper/B") == Optional<float>(2.0f));
    bench.values.NotePlayed(bench.HashOf(8), rifle);
    CHECK(bench.Sent("Upper/B") == Optional<float>(1.0f) &&
          bench.Sent("Upper/A") == Optional<float>(2.0f));
}

// 갈아 끼운 그래프 안의 Layer에도 함께 준다. 바깥을 되돌리면 그 안의 고름은 주지 않는다.
TEST(EditorAnimation_PreviewLayerValuesOfAnInnerLayer) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    (void)bench.Read({.name = "Upper"});
    bench.Play(1);
    bench.values.BeginScopes();
    const uint32 rifle = bench.Use({.name = "Upper", .chosen = Rifle});
    const uint32 inner = bench.Use({.name = "Aim", .node = 5, .chosen = Sword, .outer = rifle});
    bench.values.EndScopes();
    REQUIRE(bench.Declare(inner, "Recoil") && bench.Give("Recoil", 4.0f, inner));
    // 넣기 전에도 새 이름으로 미리 준다.
    CHECK(bench.Sent("Upper/Aim/Recoil") == Optional<float>(4.0f));
    REQUIRE(bench.Show() && bench.calls.Size() == 2);
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(bench.GraphOf(Rifle)));
    CHECK(bench.Chosen("Upper/Aim") == Optional<AssetId>(bench.GraphOf(Sword)));
    CHECK(bench.calls[1].isNew && bench.Sent("Upper/Aim/Recoil") == Optional<float>(4.0f));
    // 바깥이 거절되면 그 안의 것도 없다.
    bench.values.ShowLayer({.outer = MainScope, .node = {0, 1}}, bench.GraphOf(Idle));
    REQUIRE(bench.held.TryPushBack(
        {.place = {.outer = MainScope, .node = {0, 1}}, .graph = bench.GraphOf(Rifle)}));
    REQUIRE(bench.Collect() && bench.calls.Size() == 1);
    bench.held.Clear();

    (void)bench.Read({.name = "Upper"});
    REQUIRE(bench.Show() && bench.calls.Size() == 1 && !bench.Chosen("Upper/Aim"));
    CHECK(!bench.Sent("Upper/Aim/Recoil"));
}

// 오류가 있는 동안 만든 Layer는 그 판이 돌 때까지 주지 않는다. 있던 것은 바로 바뀐다.
TEST(EditorAnimation_PreviewLayerValuesWaitForNewLayers) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    (void)bench.Read({.name = "Upper"});
    bench.Play(1);
    bench.values.BeginScopes();
    (void)bench.Use({.name = "Upper", .chosen = Rifle});
    (void)bench.Use({.name = "Lower", .node = 2, .chosen = Sword});
    bench.values.EndScopes();
    REQUIRE(bench.Show() && bench.calls.Size() == 1);
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(bench.GraphOf(Rifle)));
    bench.Play(2);
    REQUIRE(bench.Show());
    CHECK(bench.Chosen("Lower") == Optional<AssetId>(bench.GraphOf(Sword)));

    // 이름을 바꾸고 옛 이름의 새 Layer를 만들었다. 새 Layer에는 고른 것이 없다.
    bench.values.BeginScopes();
    (void)bench.Use({.name = "Torso", .chosen = Rifle});
    (void)bench.Use({.name = "Upper", .node = 3});
    bench.values.EndScopes();
    REQUIRE(bench.Show());
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(bench.GraphOf(Rifle)));
    bench.Play(3);
    REQUIRE(bench.Show());
    CHECK(bench.Chosen("Torso") == Optional<AssetId>(bench.GraphOf(Rifle)));
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(AssetId{}) && !bench.Chosen("Lower"));
}

// 다른 그래프를 고른 동안 읽지 않은 기본 그래프의 노드는 사라진 것이 아니다.
TEST(EditorAnimation_PreviewLayerValuesKeepTheDefaultGraph) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    bench.values.BeginScopes();
    const uint32 idle = bench.Use({.name = "Upper"});
    const uint32 inner = bench.Use({.name = "Aim", .node = 5, .outer = idle});
    bench.values.EndScopes();
    REQUIRE(bench.Declare(inner, "Speed") && bench.Give("Speed", 2.0f, inner));
    bench.Play(1);
    (void)bench.Read({.name = "Upper", .chosen = Rifle});
    REQUIRE(bench.Show());
    CHECK(!bench.Sent("Upper/Aim/Speed"));
    bench.Play(2);
    bench.values.ForgetLayers();
    CHECK(bench.Sent("Upper/Aim/Speed") == Optional<float>(2.0f));
}

// 이 그래프를 바깥 그래프의 레이어에 끼우면 모든 값의 이름 앞에 그 자리가 붙는다.
TEST(EditorAnimation_PreviewLayerValuesInsideAnotherGraph) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    const uint32 idle = bench.Read({.name = "Aim"});
    REQUIRE(bench.Declare(idle, "Speed") && bench.Give("Speed", 2.0f, idle) &&
            bench.Declare(MainScope, "Lean") && bench.Give("Lean", 1.0f, MainScope));
    bench.Play(1);
    REQUIRE(bench.Show());
    CHECK(bench.Sent("Upper/Deep/Lean", "Upper/Deep") == Optional<float>(1.0f));
    CHECK(bench.Sent("Upper/Deep/Aim/Speed", "Upper/Deep") == Optional<float>(2.0f));
    CHECK(!bench.Sent("Lean", "Upper/Deep") && !bench.Sent("Aim/Speed", "Upper/Deep"));
}

// 창의 그래프가 들어간 자리는 노드만 있고 그 안의 값은 주지 않는다. 비우면 돌아온다.
TEST(EditorAnimation_PreviewLayerValuesLeaveOutTheReplacedNode) {
    LayerValuesBench bench;
    REQUIRE(bench.ready);
    bench.values.BeginScopes();
    const uint32 upper = bench.Use({.name = "Upper"});
    const uint32 aim = bench.Use({.name = "Aim", .node = 5, .outer = upper});
    const uint32 lower = bench.Use({.name = "Lower", .node = 2});
    bench.values.EndScopes();
    REQUIRE(bench.Declare(upper, "Speed") && bench.Give("Speed", 2.0f, upper) &&
            bench.Declare(aim, "Lean") && bench.Give("Lean", 3.0f, aim) &&
            bench.Declare(lower, "Speed") && bench.Give("Speed", 4.0f, lower));
    bench.Play(1);
    REQUIRE(bench.Show() && bench.calls.Size() == 3);
    CHECK(bench.Sent("Upper/Aim/Lean") == Optional<float>(3.0f));

    const uint64 revision = bench.values.Revision();
    const AnimationGraphLayerPlace place{.outer = MainScope, .node = {0, 1}};
    bench.values.SetReplaced(place);
    CHECK(bench.values.Revision() != revision);
    REQUIRE(bench.Show() && bench.calls.Size() == 2);
    CHECK(bench.Chosen("Upper") == Optional<AssetId>(AssetId{}) && !bench.Chosen("Upper/Aim"));
    CHECK(!bench.Sent("Upper/Speed") && !bench.Sent("Upper/Aim/Lean"));
    CHECK(bench.Sent("Lower/Speed") == Optional<float>(4.0f));
    // 같은 자리를 다시 알려도 바뀔 것이 없다.
    const uint64 replaced = bench.values.Revision();
    bench.values.SetReplaced(place);
    CHECK(bench.values.Revision() == replaced);

    bench.values.SetReplaced({});
    REQUIRE(bench.Show() && bench.calls.Size() == 3);
    CHECK(bench.Sent("Upper/Speed") == Optional<float>(2.0f) &&
          bench.Sent("Upper/Aim/Lean") == Optional<float>(3.0f));
}

} // namespace animation_graph_preview_layer_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
