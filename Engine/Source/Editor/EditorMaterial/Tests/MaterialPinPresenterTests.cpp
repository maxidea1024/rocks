#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Developer/MaterialCompiler/Tests/MaterialGraphFixture.h"
#include "../Private/MaterialPinPresenter.h"

#include <Localization/Text.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphValidation.h>
#include <TestSupport/Test.h>

// 머티리얼 결과 노드 핀 모양 시험이다(Docs/Design/MaterialEditor 8장): 설정과 연결에 따라 보이는
// 핀·쓰이는 핀·이름, 속성 묶기·풀기 노드의 핀 키, 읽지 못하는 노드.

using namespace rocks;

namespace material_pin_presenter_tests_file {

using namespace rocks::material;
using editor::GraphPinPresentation;
using editor::MaterialPinPresenter;
using material_graph_fixture::GraphFixture;
using material_graph_fixture::MainGraphId;
using material_graph_fixture::OutputNodeId;
using material_graph_fixture::TranslatorEnv;
using nodegraph::PinDescriptor;
using nodegraph::PinDirection;
using Pin = MaterialOutputPin;

namespace {

bool TextIs(const Text& text, StringView expected) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == expected;
}

struct PinBench {
    PinBench() noexcept : fixture(env), pins(env.allocator) {
        ready = env.ready && fixture.ready && pins.Initialize(env.names).IsOk();
    }

    // 지금 설정과 그래프를 따른다. 모양이 바뀌었으면 참이다.
    bool Follow() noexcept {
        // 노드를 id로 찾는 길은 정규 순서를 본다(실제 문서는 늘 정렬돼 있다).
        CHECK(nodegraph::CanonicalizeGraphDocument(fixture.document, nullptr, env.names,
                                                   env.allocator));
        const nodegraph::GraphReadView view(fixture.document, env.registry);
        return pins.Follow(traits, view, MainGraphId);
    }

    // 결과 노드에 보이는 핀이 expected와 같은지다(순서 그대로).
    bool Shows(Span<const Pin> expected) const noexcept {
        usize next = 0;
        for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
            if (!pins.Look(info.pin).visible) {
                continue;
            }

            if (next == expected.Size() || expected[next] != info.pin) {
                return false;
            }

            ++next;
        }

        return next == expected.Size();
    }

    // 보이는 핀 가운데 흐린 핀이 expected와 같은지다(순서 그대로).
    bool Dims(Span<const Pin> expected) const noexcept {
        usize next = 0;
        for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
            const editor::MaterialPinLook& look = pins.Look(info.pin);
            if (!look.visible || look.active) {
                continue;
            }

            if (next == expected.Size() || expected[next] != info.pin) {
                return false;
            }

            ++next;
        }

        return next == expected.Size();
    }

    // node 핀 key의 모양이다(캔버스가 묻는 길).
    GraphPinPresentation Present(Guid node, StringView key, PinDirection direction) noexcept {
        PinDescriptor pin;
        pin.key = env.Intern(key);
        pin.direction = direction;
        GraphPinPresentation out;
        const nodegraph::GraphNode* found = fixture.Find(node);
        CHECK(found != nullptr);
        if (found != nullptr) {
            pins.Present({*found, pin}, out);
        }

        return out;
    }

    TranslatorEnv env;
    GraphFixture fixture;
    MaterialPinPresenter pins;
    MaterialTraitsDesc traits;
    bool ready = false;
};

} // namespace

// 새 머티리얼(Surface·Opaque·Default Lit)은 UE와 같은 핀만 보인다(사용자 지적 2026-12-24).
// Customized UV와 Material Attributes는 숨고, 지금 쓰이지 않는 핀은 흐리다.
TEST(MaterialPins_NewMaterial) {
    PinBench bench;
    REQUIRE(bench.ready);
    (void)bench.Follow();
    constexpr Pin Visible[] = {Pin::BaseColor,
                               Pin::Metallic,
                               Pin::Specular,
                               Pin::Roughness,
                               Pin::Anisotropy,
                               Pin::EmissiveColor,
                               Pin::Opacity,
                               Pin::OpacityMask,
                               Pin::Normal,
                               Pin::Tangent,
                               Pin::WorldPositionOffset,
                               Pin::SubsurfaceColor,
                               Pin::CustomData0,
                               Pin::CustomData1,
                               Pin::AmbientOcclusion,
                               Pin::Refraction,
                               Pin::PixelDepthOffset,
                               Pin::ShadingModel,
                               Pin::SurfaceThickness,
                               Pin::Displacement,
                               Pin::Surface};
    CHECK(bench.Shows(Visible));
    // 보이지만 쓰이지 않는 핀이다(UE IsPropertyActive_Internal — 불투명·Default Lit).
    constexpr Pin Dimmed[] = {Pin::Opacity,      Pin::OpacityMask,      Pin::SubsurfaceColor,
                              Pin::CustomData0,  Pin::CustomData1,      Pin::Refraction,
                              Pin::ShadingModel, Pin::SurfaceThickness, Pin::Displacement};
    CHECK(bench.Dims(Dimmed));
    // 같은 설정이면 바뀐 것이 없다(노드를 다시 채우지 않는다).
    CHECK(!bench.Follow());
}

// Surface를 이으면 고전 핀이 숨고, 끊으면 돌아온다.
TEST(MaterialPins_SurfaceConnection) {
    PinBench bench;
    REQUIRE(bench.ready);
    (void)bench.Follow();
    const Guid slab = bench.fixture.Add("Material.SurfaceFromShadingModel");
    bench.fixture.Connect(slab, "Surface", OutputNodeId, "Surface");
    REQUIRE(bench.fixture.ready);
    CHECK(bench.Follow());
    constexpr Pin Layered[] = {Pin::Opacity,          Pin::OpacityMask,  Pin::WorldPositionOffset,
                               Pin::AmbientOcclusion, Pin::Refraction,   Pin::PixelDepthOffset,
                               Pin::SurfaceThickness, Pin::Displacement, Pin::Surface};
    CHECK(bench.Shows(Layered));
    CHECK(bench.pins.Look(Pin::Surface).active);
    CHECK(bench.Present(OutputNodeId, "BaseColor", PinDirection::Input).hidden);

    bench.fixture.Main().edges.Clear();
    CHECK(bench.Follow());
    CHECK(bench.pins.Look(Pin::BaseColor).visible);
    CHECK(!bench.Present(OutputNodeId, "BaseColor", PinDirection::Input).hidden);
}

// Use Material Attributes는 결과 노드에만 듣는다. 묶기·풀기 노드의 핀은 그대로다.
TEST(MaterialPins_UseMaterialAttributes) {
    PinBench bench;
    REQUIRE(bench.ready);
    (void)bench.Follow();
    const Guid make = bench.fixture.Add("Material.MakeAttributes");
    const Guid split = bench.fixture.Add("Material.BreakAttributes");
    REQUIRE(bench.fixture.ready);
    bench.traits.useMaterialAttributes = true;
    CHECK(bench.Follow());
    CHECK(bench.pins.Look(Pin::Attributes).visible);
    CHECK(!bench.pins.Look(Pin::BaseColor).visible);
    CHECK(!bench.Present(make, "BaseColor", PinDirection::Input).hidden);
    CHECK(!bench.Present(split, "BaseColor", PinDirection::Output).hidden);
    // Customized UV는 개수만큼만 보인다(결과 노드와 키가 다르다).
    CHECK(bench.Present(make, "CustomizedUVs_1", PinDirection::Input).hidden);
    CHECK(bench.Present(split, "CustomizedUV1", PinDirection::Output).hidden);
    bench.traits.customizedUvCount = 2;
    CHECK(bench.Follow());
    CHECK(!bench.Present(make, "CustomizedUVs_1", PinDirection::Input).hidden);
    CHECK(!bench.Present(split, "CustomizedUV1", PinDirection::Output).hidden);
    CHECK(bench.Present(make, "CustomizedUVs_2", PinDirection::Input).hidden);
    // 속성 노드의 핀은 흐리게도, 이름을 바꾸지도 않는다.
    const GraphPinPresentation look = bench.Present(make, "Opacity", PinDirection::Input);
    CHECK(!look.inactive && look.name.IsEmpty() && look.toolTip.IsEmpty());
}

// 묶기·풀기 노드의 Customized UV는 개수만큼만, 번호 순서대로 보인다.
TEST(MaterialPins_AttributeCustomizedUvOrder) {
    PinBench bench;
    REQUIRE(bench.ready);
    const Guid make = bench.fixture.Add("Material.MakeAttributes");
    const Guid split = bench.fixture.Add("Material.BreakAttributes");
    REQUIRE(bench.fixture.ready);
    constexpr StringView MakeKeys[] = {"CustomizedUVs_0", "CustomizedUVs_1", "CustomizedUVs_2",
                                       "CustomizedUVs_3", "CustomizedUVs_4", "CustomizedUVs_5",
                                       "CustomizedUVs_6", "CustomizedUVs_7"};
    constexpr StringView BreakKeys[] = {"CustomizedUV0", "CustomizedUV1", "CustomizedUV2",
                                        "CustomizedUV3", "CustomizedUV4", "CustomizedUV5",
                                        "CustomizedUV6", "CustomizedUV7"};
    constexpr usize Count = sizeof(MakeKeys) / sizeof(MakeKeys[0]);
    for (usize shown = 0; shown <= Count; ++shown) {
        bench.traits.customizedUvCount = static_cast<uint8>(shown);
        (void)bench.Follow();
        for (usize index = 0; index < Count; ++index) {
            const bool hidden = index >= shown;
            CHECK(bench.Present(make, MakeKeys[index], PinDirection::Input).hidden == hidden);
            CHECK(bench.Present(split, BreakKeys[index], PinDirection::Output).hidden == hidden);
        }
    }
}

// 블렌딩·영역·Customized UV 개수를 따른다.
TEST(MaterialPins_FollowsSettings) {
    PinBench bench;
    REQUIRE(bench.ready);
    (void)bench.Follow();
    CHECK(!bench.pins.Look(Pin::OpacityMask).active);
    bench.traits.blendMode = BlendMode::Masked;
    CHECK(bench.Follow());
    CHECK(bench.pins.Look(Pin::OpacityMask).active);
    CHECK(!bench.Present(OutputNodeId, "OpacityMask", PinDirection::Input).inactive);

    bench.traits.customizedUvCount = 1;
    CHECK(bench.Follow());
    CHECK(bench.pins.Look(Pin::CustomizedUv0).visible);
    CHECK(!bench.pins.Look(Pin::CustomizedUv1).visible);

    bench.traits = MaterialTraitsDesc{};
    bench.traits.domain = MaterialDomain::UserInterface;
    CHECK(bench.Follow());
    CHECK(!bench.pins.Look(Pin::Roughness).visible);
    // 이름과 툴팁이 함께 온다. UI 영역은 Emissive를 Final Color라고 부른다(UE).
    const GraphPinPresentation emissive =
        bench.Present(OutputNodeId, "EmissiveColor", PinDirection::Input);
    CHECK(TextIs(emissive.name, "Final Color") && !emissive.toolTip.IsEmpty());
}

// Shading Model 노드의 모델이 핀 이름과 쓰임을 정한다. 속성을 읽지 못하면 핀을 숨기지 않는다.
TEST(MaterialPins_ShadingModelNode) {
    PinBench bench;
    REQUIRE(bench.ready);
    (void)bench.Follow();
    ShadingModelProperties properties;
    properties.shadingModel = ShadingModelPreset::ClearCoat;
    const Guid node = bench.fixture.Add("Material.ShadingModel", bench.env.Save(properties));
    REQUIRE(bench.fixture.ready);
    // preset 설정에서는 노드를 보지 않는다.
    CHECK(!bench.Follow());
    bench.traits.shadingModel = ShadingModelPreset::FromMaterialExpression;
    CHECK(bench.Follow());
    CHECK(bench.pins.Look(Pin::CustomData0).visible && bench.pins.Look(Pin::CustomData0).active);
    CHECK(bench.pins.Look(Pin::CustomData0).label.View() == "Clear Coat");
    const GraphPinPresentation coat =
        bench.Present(OutputNodeId, "CustomData0", PinDirection::Input);
    CHECK(TextIs(coat.name, "Clear Coat") && TextIs(coat.toolTip, "Clear Coat"));

    constexpr uint8 Broken[] = {0xff, 0x01, 0x02};
    nodegraph::GraphNode* broken = bench.fixture.Find(node);
    REQUIRE(broken != nullptr);
    broken->properties.bytes.Clear();
    REQUIRE(broken->properties.bytes.TryAppend(Span<const uint8>(Broken)));
    CHECK(bench.Follow());
    for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
        const editor::MaterialPinLook& look = bench.pins.Look(info.pin);
        CHECK(look.visible && look.visibleInAttributes && look.active);
    }
}

// 묶기·풀기 노드의 데이터 핀이 모두 규칙에 이어져 있다(키가 바뀌면 늘 보이는 핀이 된다). 결과
// 노드의 핀 키는 Initialize가 확인한다.
TEST(MaterialPins_EveryNodePinIsMapped) {
    PinBench bench;
    REQUIRE(bench.ready);
    struct Case {
        StringView type;
        PinDirection direction;
        bool isBreak;
    };

    constexpr Case Cases[] = {{"Material.MakeAttributes", PinDirection::Input, false},
                              {"Material.BreakAttributes", PinDirection::Output, true}};
    for (const Case& one : Cases) {
        const Guid id = bench.fixture.Add(one.type);
        const nodegraph::GraphNode* node = bench.fixture.Find(id);
        REQUIRE(node != nullptr);
        const nodegraph::GraphReadView view(bench.fixture.document, bench.env.registry);
        nodegraph::PinList pins(bench.env.allocator);
        REQUIRE(view.CollectPins(bench.fixture.Main(), *node, pins));
        usize mapped = 0;
        usize total = 0;
        for (const PinDescriptor& pin : pins.View()) {
            if (pin.direction != one.direction) {
                continue;
            }

            ++total;
            for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
                const StringView key = editor::MaterialAttributePinKey(info.pin, one.isBreak);
                if (!key.IsEmpty() && bench.env.Intern(key) == pin.key) {
                    ++mapped;
                    break;
                }
            }
        }

        CHECK(total > 0 && mapped == total);
    }
}

// 결과 노드가 아닌 노드의 핀 이름이다(MEP10 — UE GetShortenPinName·CreateOutputPins). 노드 종류의
// 서술을 그대로 넣어 본다.
TEST(MaterialPins_NodePinNames) {
    PinBench bench;
    REQUIRE(bench.ready);
    struct Case {
        StringView type;
        StringView key;
        PinDirection direction;
        // 빈 글이면 이름을 보이지 않는다.
        StringView shown;
    };

    constexpr Case Cases[] = {
        {"Material.Multiply", "Result", PinDirection::Output, ""},
        {"Material.Floor", "Input", PinDirection::Input, ""},
        {"Material.TextureSample", "Coordinates", PinDirection::Input, "UVs"},
        {"Material.TextureSample", "TextureObject", PinDirection::Input, "Tex"},
        {"Material.Power", "Exponent", PinDirection::Input, "Exp"},
        {"Material.If", "AGreaterThanB", PinDirection::Input, "A > B"},
    };
    for (const Case& one : Cases) {
        const Guid id = bench.fixture.Add(one.type);
        const nodegraph::GraphNode* node = bench.fixture.Find(id);
        REQUIRE(node != nullptr);
        const nodegraph::GraphReadView view(bench.fixture.document, bench.env.registry);
        nodegraph::PinList pins(bench.env.allocator);
        REQUIRE(view.CollectPins(bench.fixture.Main(), *node, pins));
        bool seen = false;
        for (const PinDescriptor& pin : pins.View()) {
            if (pin.direction != one.direction || !(pin.key == bench.env.Intern(one.key))) {
                continue;
            }

            seen = true;
            GraphPinPresentation out;
            bench.pins.Present({*node, pin}, out);
            CHECK(out.unnamed == one.shown.IsEmpty());
            CHECK(one.shown.IsEmpty() ? out.name.IsEmpty() : TextIs(out.name, one.shown));
        }

        CHECK(seen);
    }

    // 줄임 이름이 없는 입력과 이름 있는 출력은 서술 이름 그대로다(출력은 줄이지 않는다).
    PinDescriptor plain;
    plain.displayName = "HeightRatioInput";
    plain.direction = PinDirection::Input;
    GraphPinPresentation kept;
    editor::PresentMaterialPinName(plain, kept);
    CHECK(!kept.unnamed && kept.name.IsEmpty());
    plain.displayName = "Coordinates";
    plain.direction = PinDirection::Output;
    editor::PresentMaterialPinName(plain, kept);
    CHECK(!kept.unnamed && kept.name.IsEmpty());
}

} // namespace material_pin_presenter_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
