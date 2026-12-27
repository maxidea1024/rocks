#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/MaterialCalledShadingModels.h"
#include "../Private/MaterialPinPresenter.h"
#include "../Private/Parameters/MaterialCalledParameterList.h"
#include "../Private/Parameters/MaterialCalledParameters.h"
#include "../Private/Parameters/MaterialTableRow.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/TextLabel.h>

// 부르는 함수 안의 파라미터 시험이다(Docs/Design/MaterialEditor 15.9절): 함수마다 한 번, 값의 글,
// 함수 인스턴스, 빼는 것, 다시 모을 때, 표의 칸과 두 번 누르기.
#if ROCKS_WITH_EDITOR_DATA

namespace material_called_parameters_tests_file {

using namespace material_node_assets_test;
using editor::MaterialCalledParameter;
using editor::MaterialCalledParameterList;
using editor::MaterialCalledParameters;
using rocks::material::MaterialOutputPin;
using rocks::material::MaterialShadingModelSet;
using rocks::material::MaterialTraitsDesc;
using rocks::material::ShadingModelPreset;

namespace {

constexpr StringView CalledScalarType = "Material.ScalarParameter";
constexpr StringView CalledVectorType = "Material.VectorParameter";
constexpr StringView CalledSwitchType = "Material.StaticSwitchParameter";
constexpr StringView CalledTextureType = "Material.TextureSampleParameter2D";
constexpr StringView CalledCallType = "Material.FunctionCall";
constexpr StringView CalledModelType = "Material.ShadingModel";
constexpr StringView CalledParameterNameField = "parameterName";
constexpr Guid OwnNode{0x4350, 1};
constexpr Guid GlossNode{0x4350, 2};
constexpr Guid OtherGlossNode{0x4350, 3};
constexpr Guid TintNode{0x4350, 4};
constexpr Guid SwitchNode{0x4350, 5};
constexpr Guid MaskNode{0x4350, 6};
constexpr Guid EmptyNode{0x4350, 7};
constexpr Guid HeatNode{0x4350, 8};
constexpr Guid InstanceCallNode{0x4350, 9};
constexpr Guid InnerCallNode{0x4350, 10};
constexpr Guid DeepNode{0x4350, 11};

struct CalledBench {
    CalledBench() noexcept
        : called(bench.env.allocator, Sources()), parameters(bench.env.allocator) {
    }

    editor::MaterialGraphSources Sources() noexcept {
        return {.assets = *bench.assets,
                .packages = *bench.set,
                .index = bench.project.index,
                .catalog = bench.catalog.Catalog(),
                .registry = bench.catalog.Registry()};
    }

    // Shading Model 노드의 Record다.
    Array<uint8> Model(ShadingModelPreset model) noexcept {
        Allocator& allocator = bench.env.allocator;
        NodePropertyWriter writer(
            allocator,
            bench.catalog.Catalog().Find(bench.Intern(CalledModelType))->propertiesSchema());
        CHECK(writer.WriteEnum("shadingModel", model));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    using Write = Delegate<bool(NodePropertyWriter&)>;

    // 이름과 write가 쓴 값을 가진 파라미터 Record다.
    Array<uint8> Parameter(StringView type, StringView name, const Write& write = {}) noexcept {
        Allocator& allocator = bench.env.allocator;
        NodePropertyWriter writer(
            allocator, bench.catalog.Catalog().Find(bench.Intern(type))->propertiesSchema());
        CHECK(writer.WriteText(CalledParameterNameField, name) &&
              (!write.IsBound() || write.Execute(writer)));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    Array<uint8> Scalar(StringView name, float value, int64 primitiveIndex = -1) noexcept {
        return Parameter(
            CalledScalarType, name, Write::CreateLambda([=](NodePropertyWriter& out) noexcept {
                return out.WriteFloat("defaultValue", value).IsOk() &&
                       out.WriteBool("useCustomPrimitiveData", primitiveIndex >= 0).IsOk() &&
                       out.WriteInteger("primitiveDataIndex",
                                        primitiveIndex >= 0 ? primitiveIndex : 0)
                           .IsOk();
            }));
    }

    Array<uint8> Texture(StringView name, AssetId texture) noexcept {
        const Array<uint8> named = Parameter(CalledTextureType, name);
        Array<uint8> out(bench.env.allocator);
        CHECK(bench.WithReference(bench.Intern(CalledTextureType), named.View(), "texture", texture,
                                  out));
        return out;
    }

    Array<uint8> Call(uint64 function) noexcept {
        Array<uint8> out(bench.env.allocator);
        CHECK(bench.WithReference(bench.Intern(CalledCallType), bench.Record(CalledCallType).View(),
                                  "materialFunction", FixedId(function), out));
        return out;
    }

    bool Add(Guid id, StringView type, const Array<uint8>& properties) noexcept {
        GraphCommandList list(bench.env.allocator);
        return bench.AddNode(list, id, type, properties) && bench.Apply(list);
    }

    bool AddInside(uint64 function, Guid id, StringView type,
                   const Array<uint8>& properties) noexcept {
        return WithBorrow<MaterialFunction>(
            bench.set->Registry(), RepresentativeOf(*bench.set, function),
            [&](MaterialFunction& value) noexcept {
                GraphNode node(bench.set->Registry().ObjectAllocator());
                node.id = id;
                node.type = bench.Intern(type);
                node.typeSchemaVersion = 1;
                return node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                       value.graph.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
            });
    }

    bool Collect() noexcept {
        return called.Collect(bench.mutator->View(), parameters).IsOk();
    }

    bool IsAt(usize index, StringView name, StringView value, uint64 function,
              StringView functionName, Guid node) const noexcept {
        if (index >= parameters.Size()) {
            return false;
        }

        const MaterialCalledParameter& parameter = parameters[index];
        return parameter.name.View() == name && parameter.value.View() == value &&
               parameter.function == FixedId(function) &&
               parameter.functionName.View() == functionName && parameter.node == node;
    }

    NodeAssetsBench bench;
    MaterialCalledParameters called;
    Array<MaterialCalledParameter> parameters;
};

constexpr Vec2 CalledWindow{480, 240};

struct CalledListBench {
    CalledListBench() noexcept : app(allocator) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return;
        }

        auto made = SharedPtr<MaterialCalledParameterList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        list = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        list->SetOnOpened(MaterialCalledParameterList::OpenedHandler::CreateLambda(
            [this](const MaterialCalledParameter& parameter) noexcept {
                opened = parameter.node;
                ++opens;
            }));
        ok = root->TryAddChild(list).IsOk() && Frame();
    }

    ~CalledListBench() {
        app.Shutdown();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(CalledWindow, {}), 1).IsOk();
    }

    bool Add(Array<MaterialCalledParameter>& out, Guid node, StringView name,
             StringView value) noexcept {
        MaterialCalledParameter parameter(allocator);
        parameter.node = node;
        return parameter.name.TryAssign(name) && parameter.value.TryAssign(value) &&
               parameter.functionName.TryAssign("MF_Wear") && out.TryPushBack(Move(parameter));
    }

    StringView Cell(usize row, usize column) noexcept {
        const ui::ListView& rows = *list->List();
        const auto* label = row < rows.RowCount()
                                ? ui::ElementCast<ui::TextLabel>(rows.ChildAt(row)->ChildAt(column))
                                : nullptr;
        CHECK(label != nullptr);
        return label != nullptr ? label->GetText() : StringView();
    }

    SystemAllocator allocator;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<MaterialCalledParameterList> list;
    Guid opened{};
    usize opens = 0;
    bool ok = false;
};

} // namespace

// 두 번 부르는 함수도 한 번이고, 이름과 종류가 같은 노드는 첫 노드 하나다. 이 그래프의 파라미터와
// custom primitive data를 쓰는 파라미터는 없다.
TEST(MaterialCalledParameters_ListsFunctionParameters) {
    CalledBench bench;
    REQUIRE(bench.bench.ok);
    REQUIRE(bench.Collect());
    CHECK(bench.parameters.IsEmpty());
    REQUIRE(bench.Add(OwnNode, CalledScalarType, bench.Scalar("Own", 1.0f)));
    REQUIRE(bench.AddInside(FirstFunctionId, GlossNode, CalledScalarType,
                            bench.Scalar("Gloss", 0.25f)) &&
            bench.AddInside(FirstFunctionId, OtherGlossNode, CalledScalarType,
                            bench.Scalar("gloss", 0.5f)) &&
            bench.AddInside(FirstFunctionId, HeatNode, CalledScalarType,
                            bench.Scalar("Heat", 0.5f, 3)));
    REQUIRE(bench.Collect());
    REQUIRE(bench.parameters.Size() == 1u);
    CHECK(bench.IsAt(0, "Gloss", "0.25", FirstFunctionId, "MF_First", GlossNode));
}

// 종류마다 읽을 수 있는 값이다. 에셋은 이름이고 없으면 비었다.
TEST(MaterialCalledParameters_WritesValues) {
    CalledBench bench;
    REQUIRE(bench.bench.ok);
    const Array<uint8> tint = bench.Parameter(
        CalledVectorType, "Tint",
        CalledBench::Write::CreateLambda([&bench](NodePropertyWriter& out) noexcept {
            const TypeSchema& schema = GeneratedType<LinearColor>::Schema();
            NodePropertyWriter color(bench.bench.env.allocator, schema);
            const bool isWritten = color.WriteFloat("r", 0.125f) && color.WriteFloat("g", 0.25f) &&
                                   color.WriteFloat("b", 0.5f) && color.WriteFloat("a", 1.0f);
            auto bytes = color.Finish();
            return isWritten && bytes &&
                   out.WriteRecord("defaultValue", schema, bytes.Value().View()).IsOk();
        }));
    const Array<uint8> wear =
        bench.Parameter(CalledSwitchType, "Use Wear",
                        CalledBench::Write::CreateLambda([](NodePropertyWriter& out) noexcept {
                            return out.WriteBool("defaultValue", true).IsOk();
                        }));
    REQUIRE(bench.AddInside(FirstFunctionId, TintNode, CalledVectorType, tint) &&
            bench.AddInside(FirstFunctionId, SwitchNode, CalledSwitchType, wear) &&
            bench.AddInside(FirstFunctionId, MaskNode, CalledTextureType,
                            bench.Texture("Mask", FixedId(MaskTextureId))) &&
            bench.AddInside(FirstFunctionId, EmptyNode, CalledTextureType,
                            bench.Texture("Empty", AssetId{})));
    REQUIRE(bench.Collect());
    REQUIRE(bench.parameters.Size() == 4u);
    CHECK(bench.IsAt(0, "Empty", "", FirstFunctionId, "MF_First", EmptyNode));
    CHECK(bench.IsAt(1, "Mask", "T_Mask", FirstFunctionId, "MF_First", MaskNode));
    CHECK(
        bench.IsAt(2, "Tint", "(R=0.125,G=0.25,B=0.5,A=1)", FirstFunctionId, "MF_First", TintNode));
    CHECK(bench.IsAt(3, "Use Wear", "True", FirstFunctionId, "MF_First", SwitchNode));
}

// 함수 인스턴스를 부르면 그래프를 가진 함수의 줄이다. 함수가 부르는 함수도 보고, 서로 부르는
// 함수에서도 끝난다.
TEST(MaterialCalledParameters_FollowsInstancesAndInnerCalls) {
    CalledBench bench;
    REQUIRE(bench.bench.ok);
    REQUIRE(
        bench.AddInside(SecondFunctionId, DeepNode, CalledScalarType, bench.Scalar("Deep", 2.0f)) &&
        bench.AddInside(FirstFunctionId, InnerCallNode, CalledCallType,
                        bench.Call(SecondFunctionId)) &&
        bench.AddInside(SecondFunctionId, InnerCallNode, CalledCallType,
                        bench.Call(FirstFunctionId)) &&
        bench.AddInside(FirstFunctionId, GlossNode, CalledScalarType, bench.Scalar("Gloss", 1.0f)));
    REQUIRE(bench.Add(InstanceCallNode, CalledCallType, bench.Call(FunctionInstanceId)));
    REQUIRE(bench.Collect());
    REQUIRE(bench.parameters.Size() == 2u);
    CHECK(bench.IsAt(0, "Gloss", "1", FirstFunctionId, "MF_First", GlossNode));
    CHECK(bench.IsAt(1, "Deep", "2", SecondFunctionId, "MF_Second", DeepNode));
}

// 부르는 함수를 고치면 다시 모아야 한다.
TEST(MaterialCalledParameters_SeesChangedFunctions) {
    CalledBench bench;
    REQUIRE(bench.bench.ok && bench.Collect());
    CHECK(bench.parameters.IsEmpty() && !bench.called.HasChanges());
    REQUIRE(
        bench.AddInside(FirstFunctionId, GlossNode, CalledScalarType, bench.Scalar("Gloss", 1.0f)));
    REQUIRE(bench.bench.set->MarkDirty(FixedId(FirstFunctionId)));
    CHECK(bench.called.HasChanges());
    REQUIRE(bench.Collect());
    CHECK(bench.parameters.Size() == 1u && !bench.called.HasChanges());
}

// 부르는 함수와 그 함수가 부르는 함수의 Shading Model 노드를 모은다. 이 그래프의 노드는 세지
// 않는다.
TEST(MaterialCalledShadingModels_FollowsCalls) {
    CalledBench bench;
    REQUIRE(bench.bench.ok);
    editor::MaterialCalledShadingModels models(bench.bench.env.allocator, bench.Sources(),
                                               bench.bench.Intern(CalledModelType));
    const auto collected = [&](Span<const ShadingModelPreset> expected) noexcept {
        MaterialShadingModelSet set;
        for (const ShadingModelPreset model : expected) {
            set.Add(model);
        }

        const auto found = models.Collect(bench.bench.mutator->View());
        return found && found.Value() == set && !models.HasChanges();
    };
    CHECK(!models.HasChanges());
    REQUIRE(bench.Add(OwnNode, CalledModelType, bench.Model(ShadingModelPreset::Hair)));
    CHECK(collected({}));

    REQUIRE(bench.AddInside(FirstFunctionId, GlossNode, CalledModelType,
                            bench.Model(ShadingModelPreset::ClearCoat)) &&
            bench.AddInside(FirstFunctionId, InnerCallNode, CalledCallType,
                            bench.Call(SecondFunctionId)) &&
            bench.AddInside(SecondFunctionId, InnerCallNode, CalledCallType,
                            bench.Call(FirstFunctionId)));
    REQUIRE(bench.Add(InstanceCallNode, CalledCallType, bench.Call(FunctionInstanceId)));
    const ShadingModelPreset coat[] = {ShadingModelPreset::ClearCoat};
    CHECK(collected(coat));

    // 안쪽 함수가 바뀌면 다시 모은다.
    REQUIRE(bench.AddInside(SecondFunctionId, DeepNode, CalledModelType,
                            bench.Model(ShadingModelPreset::Cloth)));
    REQUIRE(bench.bench.set->MarkDirty(FixedId(SecondFunctionId)));
    CHECK(models.HasChanges());
    const ShadingModelPreset both[] = {ShadingModelPreset::ClearCoat, ShadingModelPreset::Cloth};
    CHECK(collected(both));

    // 읽지 못하는 노드는 오류다. 그 함수가 바뀐 것은 안다.
    Array<uint8> broken(bench.bench.env.allocator);
    REQUIRE(broken.TryPushBack(0xff) && broken.TryPushBack(0x01) && broken.TryPushBack(0x02));
    REQUIRE(bench.AddInside(FirstFunctionId, TintNode, CalledModelType, broken));
    REQUIRE(bench.bench.set->MarkDirty(FixedId(FirstFunctionId)));
    CHECK(models.Collect(bench.bench.mutator->View()).Error() == ErrorCode::CorruptData);
    CHECK(models.Collect(bench.bench.mutator->View()).Error() == ErrorCode::CorruptData);
    CHECK(!models.HasChanges());
    REQUIRE(bench.bench.set->MarkDirty(FixedId(FirstFunctionId)));
    CHECK(models.HasChanges());
}

// 함수 안의 노드만 있어도 결과 노드의 핀이 쓰인다.
TEST(MaterialPins_CalledShadingModels) {
    CalledBench bench;
    REQUIRE(bench.bench.ok);
    editor::MaterialPinPresenter pins(bench.bench.env.allocator);
    REQUIRE(pins.Initialize(bench.bench.env.names));
    REQUIRE(bench.AddInside(FirstFunctionId, GlossNode, CalledModelType,
                            bench.Model(ShadingModelPreset::ClearCoat)));
    REQUIRE(bench.Add(InnerCallNode, CalledCallType, bench.Call(FirstFunctionId)));
    MaterialTraitsDesc traits;
    traits.shadingModel = ShadingModelPreset::FromMaterialExpression;
    const auto follow = [&]() noexcept {
        (void)pins.Follow(traits, bench.bench.mutator->View(), NodeAssetsGraph);
        return pins.Look(MaterialOutputPin::CustomData0).active;
    };
    CHECK(!follow());
    REQUIRE(pins.SetFunctionSources(bench.Sources()));
    CHECK(follow());
    traits.shadingModel = ShadingModelPreset::DefaultLit;
    CHECK(!follow());
    pins.Stop();
}

// 줄마다 이름, 기본값, 함수다. 한 번 누르면 고르기만 하고 두 번 눌러야 연다.
TEST(MaterialCalledParameterList_OpensOnDoubleClick) {
    CalledListBench bench;
    REQUIRE(bench.ok);
    Array<MaterialCalledParameter> parameters(bench.allocator);
    REQUIRE(bench.Add(parameters, GlossNode, "Gloss", "0.5") &&
            bench.Add(parameters, EmptyNode, "", ""));
    bench.list->SetParameters(Move(parameters));
    REQUIRE(bench.Frame());
    REQUIRE(bench.list->List()->RowCount() == 2u);
    CHECK(bench.Cell(0, 0) == StringView("Gloss"));
    CHECK(bench.Cell(0, 1) == StringView("0.5"));
    CHECK(bench.Cell(0, 2) == StringView("MF_Wear"));
    CHECK(bench.Cell(1, 0) == StringView("None"));
    CHECK(bench.Cell(1, 1) == StringView("None"));

    const Vec2 at{20.0f, editor::MaterialTableRowHeight * 0.5f};
    const Vec2 point = bench.list->List()->GetGeometry().render.Apply(at);
    ui::PointerEvent down{ui::PointerEventType::Down, point};
    ui::PointerEvent up{ui::PointerEventType::Up, point};
    down.button = input::MouseButton::Left;
    up.button = input::MouseButton::Left;
    REQUIRE(bench.app.RoutePointer(down) && bench.app.RoutePointer(up));
    CHECK(bench.opens == 0u);
    down.clickCount = 2;
    REQUIRE(bench.app.RoutePointer(down) && bench.app.RoutePointer(up));
    CHECK(bench.opens == 1u && bench.opened == GlossNode);
}

} // namespace material_called_parameters_tests_file

#endif
