#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialAssetReferencePath.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialNodeLibraryListener.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <Meta/GeneratedType.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼 노드 라이브러리 시험이다(Docs/Design/Terrain 14.6.1절): 등록 오류와 번호, 스냅숏의
// 불변성과 lease, 할당 실패, 구독, 사용자 출력 정의의 검사, 에셋 참조 선언의 해석.
namespace rocks::material::node_library_tests {

namespace {

constexpr MaterialPinDefinition LibraryPins[] = {
    MaterialInput("A", MaterialPinType::Numeric, "A", MaterialPinDefault::Scalar(0.0f)),
    MaterialOutput("Result", MaterialPinType::Numeric, "Result"),
};

constexpr MaterialNodeDefinition LibraryNode(StringView type) noexcept {
    return MaterialNode(type).Pins(LibraryPins).Menu("Library", "Test", "", "A test node.");
}

constexpr MaterialNodeDefinition FirstNodes[] = {LibraryNode("Test.LibraryA"),
                                                 LibraryNode("Test.LibraryB")};
constexpr MaterialNodeDefinition SecondNodes[] = {LibraryNode("Test.LibraryC")};
constexpr MaterialNodeDefinition CaseClashNodes[] = {LibraryNode("test.LIBRARYa")};
constexpr MaterialNodeDefinition BuiltinPrefixNodes[] = {LibraryNode("material.Library")};
constexpr MaterialNodeDefinition RepeatedNodes[] = {LibraryNode("Test.LibraryD"),
                                                    LibraryNode("Test.LibraryD")};
// 버전 2에 migrate가 없어 정의 검사를 지나지 못한다.
constexpr MaterialNodeDefinition BrokenNodes[] = {LibraryNode("Test.LibraryE").Version(2, nullptr)};

// 사용자 출력 시험의 노드다: 입력 핀 A·B, 출력 핀이 있는 노드, 입력 수가 변하는 노드.
constexpr MaterialPinDefinition OutputPins[] = {
    MaterialInput("A", MaterialPinType::Numeric, "A"),
    MaterialInput("B", MaterialPinType::Numeric, "B"),
};

Result<void> NoDynamicPins(const nodegraph::DynamicPinsInput&, nodegraph::PinList&) noexcept {
    return Result<void>::Success();
}

constexpr MaterialNodeDefinition OutputNodes[] = {
    MaterialNode("Test.StaticOutput").Pins(OutputPins).Menu("Static", "Test", "", "A test node."),
    LibraryNode("Test.ValueNode"),
    MaterialNode("Test.DynamicOutput")
        .DynamicPins(&NoDynamicPins)
        .Menu("Dynamic", "Test", "", "A test node."),
};
constexpr MaterialNodeDefinition OtherOutputNodes[] = {
    MaterialNode("Test.OtherOutput").Pins(OutputPins).Menu("Other", "Test", "", "A test node."),
};
constexpr Span<const MaterialNodeDefinition> OutputLists[] = {OutputNodes};
constexpr Span<const MaterialNodeDefinition> OtherOutputLists[] = {OtherOutputNodes};
constexpr MaterialCustomOutputInput OutputInputs[] = {MaterialOutputInput("A", 1, 0.0f),
                                                      MaterialRequiredOutputInput("b", 3)};

constexpr MaterialCustomOutputKind StaticKind(StringView name, StringView defineName) noexcept {
    return MaterialCustomOutput("Test.StaticOutput", name, defineName, OutputInputs);
}

constexpr MaterialCustomOutputKind DynamicKind(StringView name, uint8 width) noexcept {
    return MaterialDynamicCustomOutput("Test.DynamicOutput", name, "DYNAMIC", width,
                                       MaterialCustomOutputMissing::Skip);
}

constexpr Span<const MaterialNodeDefinition> FirstLists[] = {FirstNodes};
constexpr Span<const MaterialNodeDefinition> SecondLists[] = {SecondNodes};
constexpr Span<const MaterialNodeDefinition> CaseClashLists[] = {CaseClashNodes};
constexpr Span<const MaterialNodeDefinition> BuiltinPrefixLists[] = {BuiltinPrefixNodes};
constexpr Span<const MaterialNodeDefinition> RepeatedLists[] = {RepeatedNodes};
constexpr Span<const MaterialNodeDefinition> BrokenLists[] = {BrokenNodes};

// 사본 수를 세는 lease다.
struct CountedLease {
    ModuleLease Acquire() noexcept {
        auto lease = ModuleLease::Acquire(
            this, [](void* context) noexcept { ++static_cast<CountedLease*>(context)->count; },
            [](void* context) noexcept { --static_cast<CountedLease*>(context)->count; });
        return lease ? Move(lease.Value()) : ModuleLease();
    }

    int32 count = 0;
};

MaterialNodeGroup Group(StringView name, Span<const Span<const MaterialNodeDefinition>> lists,
                        ModuleLease lease = {}) noexcept {
    return MaterialNodeGroup{name, lists, {}, nullptr, Move(lease)};
}

// 알림 수와 알림 안에서 읽은 번호다.
struct LibraryProbe {
    explicit LibraryProbe(MaterialNodeLibrary& source) noexcept : library(&source) {
    }

    static void OnChanged(void* context) noexcept {
        auto& self = *static_cast<LibraryProbe*>(context);
        ++self.calls;
        auto current = self.library->Current();
        self.revision = current ? current.Value()->Revision() : 0;
    }

    MaterialNodeLibrary* library;
    uint32 calls = 0;
    uint64 revision = 0;
};

} // namespace

// 엔진 노드만 있는 첫 스냅숏과, 등록 오류마다 번호와 스냅숏이 그대로인 것을 본다.
TEST(MaterialNodeLibrary_RegisterRejects) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    auto initial = library.Current();
    REQUIRE(initial);
    CHECK(initial.Value()->Revision() == start);
    CHECK(initial.Value()->Groups().Size() == 1);
    CHECK(initial.Value()->RegisteredGroups().IsEmpty());
    CHECK(initial.Value()->Groups()[0].definitions.Data() == BuiltinMaterialNodeGroups().Data());
    const MaterialNodeDefinition* add = initial.Value()->Find("material.ADD");
    REQUIRE(add != nullptr);
    CHECK(add->type == StringView("Material.Add"));

    CHECK(library.Register(Group("", FirstLists)).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Empty", {})).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Prefix", BuiltinPrefixLists)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Repeated", RepeatedLists)).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Register(Group("Broken", BrokenLists)).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Revision() == start);

    auto first = library.Register(Group("First", FirstLists));
    REQUIRE(first);
    CHECK(library.Revision() == start + 1);
    CHECK(library.Register(Group("Clash", CaseClashLists)).Error() == ErrorCode::AlreadyExists);
    CHECK(library.Revision() == start + 1);

    // 바뀌지 않으면 같은 스냅숏을 준다. 옛 스냅숏은 그대로다.
    auto current = library.Current();
    auto again = library.Current();
    REQUIRE(current && again);
    CHECK(current.Value().Get() == again.Value().Get());
    CHECK(current.Value()->Find("Test.LibraryB") == &FirstNodes[1]);
    CHECK(initial.Value()->Find("Test.LibraryB") == nullptr);

    first.Value().Reset();
    CHECK(library.Revision() == start + 2);
    first.Value().Reset();
    CHECK(library.Revision() == start + 2);
    // 뺀 이름은 다시 쓸 수 있다.
    auto clash = library.Register(Group("Clash", CaseClashLists));
    CHECK(clash.IsOk());
}

// 새 노드 속성 hook은 속성이 있는 노드에만 둘 수 있다.
TEST(MaterialNodeLibrary_NewPropertiesNeedSchema) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const auto hook = [](nodegraph::NodePropertyWriter&, nodegraph::GraphIdSource&,
                         Allocator&) noexcept { return Result<void>::Success(); };
    const MaterialNodeDefinition without[] = {
        LibraryNode("Test.NewProperties").NewProperties(hook)};
    const Span<const MaterialNodeDefinition> withoutLists[] = {without};
    CHECK(library.Register(Group("Without", withoutLists)).Error() == ErrorCode::InvalidArgument);
    const MaterialNodeDefinition with[] = {
        without[0].Properties(&GeneratedType<LayerStackDefaults>::Schema)};
    const Span<const MaterialNodeDefinition> withLists[] = {with};
    CHECK(library.Register(Group("With", withLists)).IsOk());
}

// 사용자 출력 정의의 오류마다 등록이 실패하고 라이브러리가 그대로다.
TEST(MaterialNodeLibrary_CustomOutputRejects) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    const auto submit = [&](Span<const MaterialCustomOutputKind> outputs,
                            Span<const Span<const MaterialNodeDefinition>> lists) noexcept {
        return library.Register(MaterialNodeGroup{"Outputs", lists, outputs, nullptr, {}});
    };
    const auto rejects = [&](const MaterialCustomOutputKind& kind, ErrorCode expected) noexcept {
        auto registered = submit(Span<const MaterialCustomOutputKind>(&kind, 1), OutputLists);
        return !registered && registered.Error() == expected && library.Revision() == start;
    };
    constexpr ErrorCode Invalid = ErrorCode::InvalidArgument;

    // 이름: 비었거나 숫자로 시작·끝나거나 식별자가 아니다. Foo의 10번과 Foo1의 0번은 같은 함수
    // 이름이 된다.
    const StringView names[] = {"", "Foo1", "1Foo", "Foo Bar", "Foo-Bar", "Foo.Bar"};
    for (const StringView name : names) {
        CHECK(rejects(StaticKind(name, "FOO"), Invalid));
        CHECK(rejects(StaticKind("Foo", name), Invalid));
        CHECK(rejects(DynamicKind(name, 1), Invalid));
    }

    // 대표 노멀 검사는 엔진 노드만 쓴다.
    CHECK(rejects(StaticKind("Foo", "FOO").NormalRoot(), Invalid));

    // 입력: 핀마다 한 번씩이고, 없는 핀·겹친 핀·빠진 핀은 받지 않는다.
    const MaterialCustomOutputInput missingPin[] = {MaterialOutputInput("A", 1, 0.0f)};
    const MaterialCustomOutputInput repeatedPin[] = {MaterialOutputInput("A", 1, 0.0f),
                                                     MaterialOutputInput("a", 1, 0.0f)};
    const MaterialCustomOutputInput unknownPin[] = {MaterialOutputInput("A", 1, 0.0f),
                                                    MaterialOutputInput("B", 1, 0.0f),
                                                    MaterialOutputInput("C", 1, 0.0f)};
    const MaterialCustomOutputInput noWidth[] = {MaterialOutputInput("A", 0, 0.0f),
                                                 MaterialOutputInput("B", 1, 0.0f)};
    const MaterialCustomOutputInput wide[] = {MaterialOutputInput("A", 5, 0.0f),
                                              MaterialOutputInput("B", 1, 0.0f)};
    MaterialCustomOutputInput both[] = {MaterialOutputInput("A", 1, 0.0f),
                                        MaterialRequiredOutputInput("B", 1)};
    both[1].hasDefault = true;
    const Span<const MaterialCustomOutputInput> inputs[] = {
        {}, missingPin, repeatedPin, unknownPin, noWidth, wide, both};
    for (const Span<const MaterialCustomOutputInput> list : inputs) {
        CHECK(rejects(MaterialCustomOutput("Test.StaticOutput", "Foo", "FOO", list), Invalid));
    }

    // 노드: 정의가 없거나, 출력 핀이 있거나, 동적 여부가 다르다.
    CHECK(rejects(MaterialCustomOutput("Test.NoNode", "Foo", "FOO", OutputInputs), Invalid));
    CHECK(rejects(MaterialCustomOutput("Test.ValueNode", "Foo", "FOO", missingPin), Invalid));
    CHECK(rejects(MaterialCustomOutput("Test.DynamicOutput", "Foo", "FOO", {}), Invalid));
    CHECK(rejects(MaterialDynamicCustomOutput("Test.StaticOutput", "Foo", "FOO", 1,
                                              MaterialCustomOutputMissing::Zero),
                  Invalid));
    CHECK(rejects(DynamicKind("Foo", 0), Invalid));
    CHECK(rejects(DynamicKind("Foo", 5), Invalid));
    MaterialCustomOutputKind mixed = DynamicKind("Foo", 1);
    mixed.inputs = OutputInputs;
    CHECK(rejects(mixed, Invalid));

    // 묶음 안에서 겹친다: 종류, 이름, 정의 이름(대소문자를 구분하지 않는다).
    const MaterialCustomOutputKind sameType[] = {StaticKind("Foo", "FOO"),
                                                 StaticKind("Bar", "BAR")};
    const MaterialCustomOutputKind sameName[] = {StaticKind("Foo", "FOO"), DynamicKind("foo", 1)};
    const MaterialCustomOutputKind sameDefine[] = {StaticKind("Foo", "dynamic"),
                                                   DynamicKind("Bar", 1)};
    CHECK(submit(sameType, OutputLists).Error() == Invalid);
    CHECK(submit(sameName, OutputLists).Error() == Invalid);
    CHECK(submit(sameDefine, OutputLists).Error() == Invalid);

    // 엔진 노드의 출력과 겹친다.
    CHECK(rejects(StaticKind("BentNormal", "FOO"), ErrorCode::AlreadyExists));
    CHECK(rejects(StaticKind("Foo", "bentnormal"), ErrorCode::AlreadyExists));
    CHECK(library.Revision() == start);

    // 맞는 정의는 등록되고 종류 이름으로 찾는다. 다른 묶음과 이름이 겹치면 AlreadyExists다.
    const MaterialCustomOutputKind valid[] = {StaticKind("Foo", "FOO"), DynamicKind("Bar", 4)};
    auto registered = submit(valid, OutputLists);
    REQUIRE(registered);
    const MaterialCustomOutputKind clash[] = {
        MaterialCustomOutput("Test.OtherOutput", "BAR", "OTHER", OutputInputs)};
    CHECK(submit(clash, OtherOutputLists).Error() == ErrorCode::AlreadyExists);
    auto nodes = library.Current();
    REQUIRE(nodes);
    CHECK(nodes.Value()->FindRegisteredCustomOutput("test.staticoutput") == &valid[0]);
    CHECK(nodes.Value()->FindRegisteredCustomOutput("Test.DynamicOutput") == &valid[1]);
    CHECK(nodes.Value()->FindRegisteredCustomOutput("Test.ValueNode") == nullptr);
    // 엔진 노드의 출력은 등록한 출력이 아니다.
    CHECK(nodes.Value()->FindRegisteredCustomOutput("Material.BentNormalOutput") == nullptr);
    registered.Value().Reset();
    auto other = submit(clash, OtherOutputLists);
    CHECK(other.IsOk());
}

// 출력마다 물리 재질을 주는 종류는 배열 원소의 PhysicalMaterial 참조를 가리켜야 하고, 라이브러리에
// 하나만 등록된다(Docs/Design/MaterialSystem 21.4절).
TEST(MaterialNodeLibrary_PhysicalMaterialOutputs) {
    constexpr MaterialAssetReferenceRole Physical = MaterialAssetReferenceRole::PhysicalMaterial;
    const TypeSchema& (*const element)() noexcept = &GeneratedType<LayerStackLayer>::Schema;
    const MaterialAssetReferenceField references[] = {
        {"layers[].layer", Physical, element},
        {"layers[].blend", MaterialAssetReferenceRole::Texture, element},
    };
    const auto dynamicNode = [&](StringView type) noexcept {
        return MaterialNode(type)
            .Properties(&GeneratedType<LayerStackDefaults>::Schema)
            .DynamicPins(&NoDynamicPins)
            .AssetReferences(references)
            .Menu("Physical", "Test", "", "A test node.");
    };
    const MaterialNodeDefinition nodes[] = {
        dynamicNode("Test.PhysicalA"),
        dynamicNode("Test.PhysicalB"),
        MaterialNode("Test.PhysicalStatic")
            .Properties(&GeneratedType<LayerStackDefaults>::Schema)
            .Pins(OutputPins)
            .AssetReferences(references)
            .Menu("Physical", "Test", "", "A test node."),
    };
    const MaterialNodeDefinition otherNodes[] = {dynamicNode("Test.PhysicalC")};
    const Span<const MaterialNodeDefinition> lists[] = {nodes};
    const Span<const MaterialNodeDefinition> otherLists[] = {otherNodes};
    const auto kind = [](StringView type, StringView name, StringView field) noexcept {
        return MaterialDynamicCustomOutput(type, name, name, 1, MaterialCustomOutputMissing::Zero)
            .PhysicalMaterials(field);
    };

    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    const auto submit = [&](Span<const MaterialCustomOutputKind> outputs,
                            Span<const Span<const MaterialNodeDefinition>> definitions) noexcept {
        return library.Register(MaterialNodeGroup{"Physical", definitions, outputs, nullptr, {}});
    };
    constexpr StringView Layer = "layers[].layer";
    const MaterialCustomOutputKind wrong[] = {
        // 입력이 정해진 출력이다.
        MaterialCustomOutput("Test.PhysicalStatic", "Foo", "FOO", OutputInputs)
            .PhysicalMaterials(Layer),
        kind("Test.PhysicalA", "Foo", "layers[].blend"), // 역할이 다르다.
        kind("Test.PhysicalA", "Foo", "layers[].none"),  // 선언이 없다.
        kind("Test.PhysicalA", "Foo", "layers"),
        kind("Test.PhysicalA", "Foo", "LAYERS[].layer"), // 선언과 글자가 같아야 한다.
    };
    for (const MaterialCustomOutputKind& output : wrong) {
        CHECK(submit(Span<const MaterialCustomOutputKind>(&output, 1), lists).Error() ==
              ErrorCode::InvalidArgument);
    }

    // 배열이 아닌 참조는 출력 번호와 짝이 되지 않는다.
    const MaterialAssetReferenceField single[] = {{"texture", Physical}};
    const MaterialNodeDefinition singleNodes[] = {
        MaterialNode("Test.PhysicalSingle")
            .Properties(&GeneratedType<TextureSampleProperties>::Schema)
            .DynamicPins(&NoDynamicPins)
            .AssetReferences(single)
            .Menu("Physical", "Test", "", "A test node.")};
    const Span<const MaterialNodeDefinition> singleLists[] = {singleNodes};
    const MaterialCustomOutputKind singleKind[] = {kind("Test.PhysicalSingle", "Foo", "texture")};
    CHECK(submit(singleKind, singleLists).Error() == ErrorCode::InvalidArgument);

    const MaterialCustomOutputKind both[] = {kind("Test.PhysicalA", "Foo", Layer),
                                             kind("Test.PhysicalB", "Bar", Layer)};
    CHECK(submit(both, lists).Error() == ErrorCode::InvalidArgument);
    CHECK(library.Revision() == start);

    // 물리 재질을 주지 않는 종류와는 함께 둘 수 있다. 다른 묶음의 두 번째는 받지 않는다.
    const MaterialCustomOutputKind valid[] = {
        kind("Test.PhysicalA", "Foo", Layer),
        MaterialDynamicCustomOutput("Test.PhysicalB", "Bar", "BAR", 1,
                                    MaterialCustomOutputMissing::Zero)};
    auto registered = submit(valid, lists);
    REQUIRE(registered);
    const MaterialCustomOutputKind other[] = {kind("Test.PhysicalC", "Baz", Layer)};
    CHECK(submit(other, otherLists).Error() == ErrorCode::AlreadyExists);
    registered.Value().Reset();
    auto later = submit(other, otherLists);
    CHECK(later.IsOk());
}

// 에셋 참조 선언은 최상위 필드이거나 struct 배열 원소의 필드다. 둘 다 아니면 노드를 등록하지
// 않는다.
TEST(MaterialNodeLibrary_AssetReferencePaths) {
    constexpr MaterialAssetReferenceRole Role = MaterialAssetReferenceRole::Texture;
    const TypeSchema& list = GeneratedType<LayerStackDefaults>::Schema();
    const TypeSchema& (*const element)() noexcept = &GeneratedType<LayerStackLayer>::Schema;
    const auto path = ResolveMaterialAssetReference(
        list, MaterialAssetReferenceField{"layers[].blend", Role, element});
    REQUIRE(path.HasValue());
    CHECK(path->list == StringView("layers"));
    CHECK(path->field == StringView("blend"));
    const auto top = ResolveMaterialAssetReference(GeneratedType<TextureSampleProperties>::Schema(),
                                                   MaterialAssetReferenceField{"texture", Role});
    REQUIRE(top.HasValue());
    CHECK(top->list.IsEmpty());
    CHECK(top->field == StringView("texture"));

    const MaterialAssetReferenceField wrong[] = {
        {"layers", Role},                    // 배열 그 자체다.
        {"layers[].blend", Role},            // 원소 schema가 없다.
        {"layers[].visible", Role, element}, // 참조가 아니다.
        {"layers[].none", Role, element},
        {"none[].blend", Role, element},
        {"[].blend", Role, element},
        {"layers[].", Role, element},
        // 원소 schema가 다르다.
        {"layers[].texture", Role, &GeneratedType<TextureSampleProperties>::Schema},
    };
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    for (const MaterialAssetReferenceField& field : wrong) {
        CHECK(!ResolveMaterialAssetReference(list, field).HasValue());
        const MaterialNodeDefinition nodes[] = {
            LibraryNode("Test.References")
                .Properties(&GeneratedType<LayerStackDefaults>::Schema)
                .AssetReferences(Span<const MaterialAssetReferenceField>(&field, 1))};
        const Span<const MaterialNodeDefinition> lists[] = {nodes};
        CHECK(library.Register(Group("References", lists)).Error() == ErrorCode::InvalidArgument);
    }

    // 에셋 형식은 Opaque 역할만, 그리고 반드시 준다.
    constexpr auto Declared = &GeneratedType<TextureSampleProperties>::Id;
    constexpr MaterialAssetReferenceRole Opaque = MaterialAssetReferenceRole::Opaque;
    const MaterialAssetReferenceField untyped[] = {
        {"layers[].blend", Opaque, element},
        {"layers[].blend", Role, element, Declared},
        {"layers[].blend", Opaque, element, Declared},
    };
    for (const MaterialAssetReferenceField& field : untyped) {
        const MaterialNodeDefinition nodes[] = {
            LibraryNode("Test.References")
                .Properties(&GeneratedType<LayerStackDefaults>::Schema)
                .AssetReferences(Span<const MaterialAssetReferenceField>(&field, 1))};
        const Span<const MaterialNodeDefinition> lists[] = {nodes};
        CHECK(library.Register(Group("References", lists)).IsOk() == (&field == &untyped[2]));
    }

    // 원소 schema는 배열 선언에만 준다.
    CHECK(!ResolveMaterialAssetReference(GeneratedType<TextureSampleProperties>::Schema(),
                                         MaterialAssetReferenceField{"texture", Role, element})
               .HasValue());
    const MaterialAssetReferenceField fields[] = {{"layers[].layer", Role, element},
                                                  {"layers[].blend", Role, element}};
    const MaterialNodeDefinition nodes[] = {
        LibraryNode("Test.References")
            .Properties(&GeneratedType<LayerStackDefaults>::Schema)
            .AssetReferences(fields)};
    const Span<const MaterialNodeDefinition> lists[] = {nodes};
    auto registered = library.Register(Group("References", lists));
    CHECK(registered.IsOk());
}

// 페이지 필드는 Font 참조에만, 그리고 반드시 준다. 최상위 int32 속성이다(Docs/Design/MaterialSystem
// 6.15절).
TEST(MaterialNodeLibrary_ChecksFontPageField) {
    constexpr MaterialAssetReferenceRole FontRole = MaterialAssetReferenceRole::Font;
    constexpr MaterialAssetReferenceRole TextureRole = MaterialAssetReferenceRole::Texture;
    const struct {
        MaterialAssetReferenceField field;
        bool accepted;
    } cases[] = {
        {{.field = "font", .role = FontRole}, false},
        {{.field = "font", .role = FontRole, .pageField = "none"}, false},
        {{.field = "font", .role = FontRole, .pageField = "font"}, false},
        {{.field = "font", .role = FontRole, .pageField = "shared"}, false},
        {{.field = "font", .role = TextureRole, .pageField = "fontTexturePage"}, false},
        {{.field = "font", .role = FontRole, .pageField = "fontTexturePage"}, true},
    };
    for (const auto& testCase : cases) {
        SystemAllocator allocator;
        MaterialNodeLibrary library(allocator);
        const MaterialNodeDefinition nodes[] = {
            LibraryNode("Test.Font")
                .Properties(&GeneratedType<FontSampleParameterProperties>::Schema)
                .AssetReferences(Span<const MaterialAssetReferenceField>(&testCase.field, 1))};
        const Span<const MaterialNodeDefinition> lists[] = {nodes};
        auto registered = library.Register(Group("Font", lists));
        CHECK(registered.IsOk() == testCase.accepted);
        CHECK(testCase.accepted || registered.Error() == ErrorCode::InvalidArgument);
    }
}

// 핀 원소 선언은 id가 있는 struct 배열이고 이름과 에셋 필드도 그 원소의 것이다(Docs/Design/
// MaterialEditor 7.7절). 아니면 노드를 등록하지 않는다.
TEST(MaterialNodeLibrary_PinElements) {
    // 다른 모듈 함수의 주소는 Modular에서 상수식이 아니므로 이 시험 모듈의 TypeOf를 가리킨다.
    constexpr auto Element = &TypeOf<FunctionCallInput>;
    const auto isAccepted = [](Span<const MaterialPinElementField> fields,
                               nodegraph::DynamicPinsFn pins,
                               MaterialPropertiesSchemaFn properties =
                                   &GeneratedType<FunctionCallProperties>::Schema) noexcept {
        SystemAllocator allocator;
        MaterialNodeLibrary library(allocator);
        const MaterialNodeDefinition nodes[] = {LibraryNode("Test.Elements")
                                                    .Properties(properties)
                                                    .DynamicPins(pins)
                                                    .PinElements(fields)};
        const Span<const MaterialNodeDefinition> lists[] = {nodes};
        auto registered = library.Register(Group("Elements", lists));
        return registered.IsOk();
    };
    const MaterialPinElementField wrong[] = {
        {.field = "inputs"}, // 원소 schema가 없다.
        {.field = "none", .elementSchema = Element},
        {.field = "materialFunction", .elementSchema = Element}, // 배열이 아니다.
        // 원소 schema가 다르다.
        {.field = "outputs", .elementSchema = Element},
        // 이름 필드와 빈 이름은 함께 준다.
        {.field = "inputs", .elementSchema = Element, .nameField = "inputName"},
        {.field = "inputs", .elementSchema = Element, .emptyName = "In"},
        // 글 필드가 아니다.
        {.field = "inputs", .elementSchema = Element, .nameField = "id", .emptyName = "In"},
        // 에셋 필드와 접두도 함께 주고, 에셋 필드는 에셋 참조다.
        {.field = "inputs", .elementSchema = Element, .assetField = "inputName"},
        {.field = "inputs", .elementSchema = Element, .assetField = "id", .pinPrefix = "P_"},
    };
    for (const MaterialPinElementField& field : wrong) {
        CHECK(!isAccepted(Span<const MaterialPinElementField>(&field, 1), &NoDynamicPins));
    }

    // 원소에 Guid 필드 "id"가 없다.
    const MaterialPinElementField layers[] = {
        {.field = "layers", .elementSchema = &GeneratedType<LayerStackLayer>::Schema}};
    CHECK(!isAccepted(layers, &NoDynamicPins, &GeneratedType<LayerStackDefaults>::Schema));

    const MaterialPinElementField inputs{
        .field = "inputs", .elementSchema = Element, .nameField = "inputName", .emptyName = "In"};
    const MaterialPinElementField twice[] = {inputs, inputs};
    CHECK(!isAccepted(twice, &NoDynamicPins));
    const MaterialPinElementField once[] = {inputs};
    // 동적 핀이 없는 노드는 원소로 핀을 만들지 않는다.
    CHECK(!isAccepted(once, nullptr));
    CHECK(isAccepted(once, &NoDynamicPins));
}

// 등록 순서로 묶음이 나오고, 이동한 등록은 한 번만 뺀다.
TEST(MaterialNodeLibrary_OrderAndMove) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    auto first = library.Register(Group("First", FirstLists));
    auto second = library.Register(Group("Second", SecondLists));
    REQUIRE(first && second);
    {
        auto nodes = library.Current();
        REQUIRE(nodes);
        REQUIRE(nodes.Value()->RegisteredGroups().Size() == 2);
        CHECK(nodes.Value()->RegisteredGroups()[0].name == StringView("First"));
        CHECK(nodes.Value()->RegisteredGroups()[1].name == StringView("Second"));
    }

    const uint64 before = library.Revision();
    MaterialNodeRegistration moved = Move(first.Value());
    CHECK(!first.Value());
    CHECK(static_cast<bool>(moved));
    CHECK(library.Revision() == before);
    // 대입은 쥐고 있던 묶음을 뺀다.
    moved = Move(second.Value());
    CHECK(library.Revision() == before + 1);
    auto nodes = library.Current();
    REQUIRE(nodes);
    REQUIRE(nodes.Value()->RegisteredGroups().Size() == 1);
    CHECK(nodes.Value()->RegisteredGroups()[0].name == StringView("Second"));
}

// 해제한 뒤에도 스냅숏을 쥔 쪽이 있으면 lease가 남고, 마지막 사본이 없어질 때 모두 돌아온다.
TEST(MaterialNodeLibrary_SnapshotKeepsLease) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    CountedLease lease;
    auto registered = library.Register(Group("First", FirstLists, lease.Acquire()));
    REQUIRE(registered);
    CHECK(lease.count == 1);
    auto held = library.Current();
    REQUIRE(held);
    CHECK(lease.count == 2);

    registered.Value().Reset();
    CHECK(lease.count == 1);
    CHECK(held.Value()->Find("Test.LibraryA") == &FirstNodes[0]);
    auto after = library.Current();
    REQUIRE(after);
    CHECK(after.Value()->Find("Test.LibraryA") == nullptr);
    CHECK(lease.count == 1);
    held.Value().Reset();
    CHECK(lease.count == 0);

    // 등록에 실패하면 lease를 갖지 않는다.
    CHECK(!library.Register(Group("Broken", BrokenLists, lease.Acquire())));
    CHECK(lease.count == 0);
}

// 등록의 할당 실패는 아무것도 바꾸지 않는다. 해제는 할당하지 않는다. 스냅숏을 만들지 못하면 다시
// 부를 수 있다.
TEST(MaterialNodeLibrary_AllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    MaterialNodeLibrary library(allocator);
    const uint64 start = library.Revision();
    allocator.FailFromAttempt(1);
    CHECK(library.Register(Group("First", FirstLists)).Error() == ErrorCode::OutOfMemory);
    CHECK(library.Current().Error() == ErrorCode::OutOfMemory);
    CHECK(library.Revision() == start);
    allocator.DisableFailure();

    auto first = library.Register(Group("First", FirstLists));
    auto second = library.Register(Group("Second", SecondLists));
    REQUIRE(first && second);
    // 스냅숏 할당의 모든 자리에서 실패해 본다.
    for (uint64 attempt = 1;; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto nodes = library.Current();
        const bool reached = allocator.Attempts() >= attempt;
        allocator.DisableFailure();
        if (!reached) {
            CHECK(nodes.IsOk());
            break;
        }

        CHECK(nodes.Error() == ErrorCode::OutOfMemory);
    }

    allocator.FailFromAttempt(1);
    first.Value().Reset();
    CHECK(allocator.Attempts() == 0);
    CHECK(library.Revision() == start + 3);
    allocator.DisableFailure();
    auto nodes = library.Current();
    REQUIRE(nodes);
    CHECK(nodes.Value()->Find("Test.LibraryA") == nullptr);
    CHECK(nodes.Value()->Find("Test.LibraryC") == &SecondNodes[0]);
}

// 구독은 등록과 해제마다 한 번 불리고, 콜백 안의 Current는 새 번호다. 실패한 등록은 알리지 않는다.
// 가운데 구독을 먼저 없애도 나머지가 이어진다.
TEST(MaterialNodeLibrary_Listeners) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    LibraryProbe probes[] = {LibraryProbe(library), LibraryProbe(library), LibraryProbe(library)};
    MaterialNodeLibraryListener first(library, &probes[0], &LibraryProbe::OnChanged);
    {
        MaterialNodeLibraryListener second(library, &probes[1], &LibraryProbe::OnChanged);
        MaterialNodeLibraryListener third(library, &probes[2], &LibraryProbe::OnChanged);
        CHECK(!library.Register(Group("Broken", BrokenLists)));
        CHECK(probes[0].calls == 0);
        auto registered = library.Register(Group("First", FirstLists));
        REQUIRE(registered);
        for (const LibraryProbe& probe : probes) {
            CHECK(probe.calls == 1);
            CHECK(probe.revision == library.Revision());
        }
    }

    // 등록 객체가 블록 끝에서 먼저 없어지며 세 구독 모두에 알렸다.
    CHECK(probes[0].calls == 2);
    CHECK(probes[1].calls == 2);
    CHECK(probes[2].calls == 2);
    auto registered = library.Register(Group("Second", SecondLists));
    REQUIRE(registered);
    CHECK(probes[0].calls == 3);
    CHECK(probes[1].calls == 2);
    CHECK(probes[2].calls == 2);
}

} // namespace rocks::material::node_library_tests
