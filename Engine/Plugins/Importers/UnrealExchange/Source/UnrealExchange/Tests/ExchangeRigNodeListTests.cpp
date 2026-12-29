#include "ExchangeRigListTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/Json.h>

// UE의 모든 rig 노드(Tests/RigNodes/UnrealRigNodes.json)를 하나씩 옮겨 보는 시험이다
// (Docs/Design/UnrealExchange 28.14절). 노드마다 출력을 모두 읽는 그래프를 만들고 변환과 컴파일이
// 되는지 본다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_node_list_tests_file {

namespace {

// 시험을 나눠 돌리는 수다.
constexpr usize PartCount = 4;

// 옮길 수 없는 노드다. 까닭은 표에 있다.
constexpr StringView Untranslated[] = {
    "RigUnit_HierarchyReset",
    "RigUnit_PoseAssetApplyAllPoses",
    "RigUnit_PoseAssetApplyMultiplePoses",
    "RigUnit_PoseAssetContainsPose",
    "RigUnit_PoseAssetGetActivePoses",
    "RigUnit_PoseAssetGetBoneIndex",
    "RigUnit_PoseAssetGetBoneNames",
    "RigUnit_PoseAssetGetCurveNames",
    "RigUnit_PoseAssetGetInfluences",
    "RigUnit_PoseAssetGetPoseForItems",
    "RigUnit_PoseAssetGetPoseNames",
    "RigUnit_PoseAssetGetRigPose",
    "RigUnit_PoseAssetHasRootMotion",
    "RigUnit_PoseAssetIsAdditive",
    "RigUnit_SetupShapeLibraryFromUserData",
    "RigUnit_ShapeExists",
    // 반복 밖에서는 컴파일되지 않는다.
    "RigVMFunction_BreakFromLoop",
    "RigVMFunction_ContinueLoop",
    "RigVMFunction_GetWorldTime",
    "RigVMFunction_MathMatrixFromTransformV2",
    "RigVMFunction_MathMatrixFromVectors",
    "RigVMFunction_MathMatrixInverse",
    "RigVMFunction_MathMatrixMul",
    "RigVMFunction_MathMatrixToTransform",
    "RigVMFunction_MathMatrixToVectors",
    "RigVMFunction_StringFind",
    "RigVMFunction_StringJoin",
    "RigVMFunction_StringLength",
    "RigVMFunction_StringReverse",
    "RigVMFunction_StringSplit",
    "RigVMFunction_StringToInteger",
    "RigVMFunction_StringTrimWhitespace",
};

StringView TextOf(JsonValue owner, StringView key) noexcept {
    const JsonValue value = owner.Find(key);
    return value.IsString() ? value.GetString() : StringView();
}

bool IsTrue(JsonValue owner, StringView key) noexcept {
    const JsonValue value = owner.Find(key);
    return value.IsBool() && value.GetBool();
}

StringView ShortName(StringView path) noexcept {
    StringView package;
    StringView name;
    return path.Split(".", package, name) ? name : path;
}

enum class NodeUse : uint8 {
    // 입력은 노드에 적은 값이다.
    Constants,
    // 설정이 아닌 입력도 변수에서 읽는다.
    Linked,
    // 벡터와 회전과 변환의 출력은 그 성분도 읽는다.
    Parts,
};

struct PinShape {
    StringView type;
    StringView object;
    bool isArray = false;
};

struct PartOfType {
    StringView type;
    StringView part;
};

constexpr PartOfType Parts[] = {
    {"FVector", "Z"},
    {"FVector2D", "Y"},
    {"FQuat", "W"},
    {"FRotator", "Yaw"},
    {"FTransform", "Rotation.Z"},
    {"FTransform", "Translation.X"},
    {"FTransform", "Scale3D.Y"},
};

// 노드 하나의 그래프다. 출력과 고치는 핀은 변수에 잇는다.
class NodeGraph {
public:
    NodeGraph(RigGraphScene& scene, JsonValue types) noexcept
        : scene_(scene), typeList_(types), types_(scene.allocator), nodes_(scene.allocator),
          links_(scene.allocator), variables_(scene.allocator), last_(scene.allocator) {
        JsonWriter writer(types_);
        CHECK(writer.Value(types));
    }

    bool Convert(JsonValue node, NodeUse use) noexcept {
        for (StringBuilderBase* const text :
             {static_cast<StringBuilderBase*>(&nodes_), static_cast<StringBuilderBase*>(&links_),
              static_cast<StringBuilderBase*>(&variables_)}) {
            text->Clear();
        }

        const JsonValue pins = node.Find("pins");
        StringBuilder<> pinText(scene_.allocator);
        JsonWriter writer(pinText);
        CHECK(writer.Value(pins));
        CHECK(nodes_.TryAppendFormat(
            R"({{"name": "Node", "kind": "Unit", "type": "{}", "position": [0, 0], "pins": {}}})",
            TextOf(node, "type"), pinText.View()));
        LinkExecution(pins);
        for (usize index = 0; index < pins.Size(); ++index) {
            AddPin(pins.At(index), use == NodeUse::Linked);
            if (use == NodeUse::Parts) {
                ReadParts(pins.At(index));
            }
        }

        StringBuilder<> graphs(scene_.allocator);
        StringBuilder<> variables(scene_.allocator);
        CHECK(graphs.TryAppendFormat(
            R"([{{"path": "RigVMModel", "role": "Event", "nodes": [{}], "links": [{}]}}])",
            nodes_.View(), links_.View()));
        CHECK(variables.TryAppendFormat("[{}]", variables_.View()));
        return scene_.Import(variables.View(), types_.View(), graphs.View());
    }

private:
    // 노드를 이벤트에 잇는다. 노드가 이벤트면 그것에서 시작한다. 갈라지는 노드의 뒤는 마지막
    // 출력이다.
    void LinkExecution(JsonValue pins) noexcept {
        StringView entry;
        StringView exit;
        for (usize index = 0; index < pins.Size(); ++index) {
            const JsonValue pin = pins.At(index);
            if (!IsTrue(pin, "isExecute")) {
                continue;
            }

            const StringView direction = TextOf(pin, "direction");
            entry = direction == "Output" ? entry : TextOf(pin, "name");
            exit = direction == "Input" ? exit : TextOf(pin, "name");
        }

        const bool isEvent = entry.IsEmpty() && !exit.IsEmpty();
        StringBuilder<> place(scene_.allocator);
        if (!isEvent) {
            CHECK(nodes_.TryAppend(
                R"(, {"name": "Begin", "kind": "Unit", "type": "/Script/ControlRig.RigUnit_BeginExecution", "position": [0, 0], "pins": [{"name": "ExecutePin", "direction": "IO", "isExecute": true, "type": "FRigVMExecutePin", "isArray": false}]})"));
            SetLast("Begin.ExecutePin");
        }

        if (!entry.IsEmpty()) {
            CHECK(place.TryAppendFormat("Node.{}", entry));
            Link(last_.View(), place.View());
            place.Clear();
        }

        if (!exit.IsEmpty()) {
            CHECK(place.TryAppendFormat("Node.{}", exit));
            SetLast(place.View());
        }
    }

    void SetLast(StringView place) noexcept {
        last_.Clear();
        CHECK(last_.TryAppend(place));
    }

    void Link(StringView from, StringView to) noexcept {
        CHECK(links_.TryAppendFormat(R"({}["{}", "{}"])",
                                     links_.View().IsEmpty() ? StringView() : StringView(", "),
                                     from, to));
    }

    static PinShape ShapeOf(JsonValue pin) noexcept {
        return PinShape{TextOf(pin, "type"), TextOf(pin, "typeObject"), IsTrue(pin, "isArray")};
    }

    void AddVariable(StringView name, const PinShape& shape) noexcept {
        CHECK(variables_.TryAppendFormat(
            R"({}{{"name": "{}", "isPublic": true, "value": null, "type": "{}", "typeObject": "{}", "isArray": {}}})",
            variables_.View().IsEmpty() ? StringView() : StringView(","), name, shape.type,
            shape.object, shape.isArray ? StringView("true") : StringView("false")));
    }

    void AddVariableNode(StringView name, StringView variable, const PinShape& shape,
                         bool isGetter) noexcept {
        CHECK(nodes_.TryAppendFormat(
            R"(, {{"name": "{}", "kind": "Variable", "type": "", "position": [0, 0], "variable": "{}", "isGetter": {}, "scope": "Rig", "pins": [)",
            name, variable, isGetter ? StringView("true") : StringView("false")));
        if (!isGetter) {
            CHECK(nodes_.TryAppend(
                R"({"name": "ExecutePin", "direction": "IO", "isExecute": true, "type": "FRigVMExecutePin", "isArray": false}, )"));
        }

        CHECK(nodes_.TryAppendFormat(
            R"({{"name": "Value", "direction": "{}", "type": "{}", "typeObject": "{}", "isArray": {}}}]}})",
            isGetter ? StringView("Output") : StringView("Input"), shape.type, shape.object,
            shape.isArray ? StringView("true") : StringView("false")));
    }

    // 출력 from을 변수 variable에 넣는 노드를 줄의 끝에 더한다.
    void Store(StringView from, StringView variable, const PinShape& shape) noexcept {
        StringBuilder<> node(scene_.allocator);
        StringBuilder<> to(scene_.allocator);
        StringBuilder<> execute(scene_.allocator);
        CHECK(node.TryAppendFormat("Set{}", variable));
        CHECK(to.TryAppendFormat("{}.Value", node.View()));
        CHECK(execute.TryAppendFormat("{}.ExecutePin", node.View()));
        AddVariableNode(node.View(), variable, shape, false);
        Link(from, to.View());
        Link(last_.View(), execute.View());
        SetLast(execute.View());
    }

    void ReadParts(JsonValue pin) noexcept {
        const PinShape shape = ShapeOf(pin);
        const StringView direction = TextOf(pin, "direction");
        if (shape.isArray || (direction != "Output" && direction != "IO")) {
            return;
        }

        for (const PartOfType& part : Parts) {
            if (part.type != shape.type) {
                continue;
            }

            StringBuilder<> variable(scene_.allocator);
            StringBuilder<> from(scene_.allocator);
            CHECK(variable.TryAppendFormat("p{}{}", variableCount_++, TextOf(pin, "name")));
            CHECK(from.TryAppendFormat("Node.{}.{}", TextOf(pin, "name"), part.part));
            AddVariable(variable.View(), PinShape{"double", StringView(), false});
            Store(from.View(), variable.View(), PinShape{"double", StringView(), false});
        }
    }

    // bool, 열거형, 에셋이거나 안에 그것을 가진 구조인지다. 요소의 열쇠는 아니다.
    bool HoldsSetting(JsonValue owner, uint32 depth) const noexcept {
        constexpr uint32 MaxDepth = 8;
        const StringView type = TextOf(owner, "type");
        if (type == "bool" || type.StartsWith("E", StringComparison::CaseSensitive) ||
            type.StartsWith("TObjectPtr") || type.StartsWith("TEnumAsByte")) {
            return true;
        }

        if (type == "FRigElementKey" || depth == MaxDepth) {
            return false;
        }

        const StringView path = TextOf(owner, "typeObject");
        for (usize index = 0; !path.IsEmpty() && index < typeList_.Size(); ++index) {
            const JsonValue found = typeList_.At(index);
            if (TextOf(found, "path") != path) {
                continue;
            }

            const JsonValue fields = found.Find("fields");
            if (TextOf(found, "kind") == "Struct" && fields.Size() == 0) {
                // 담을 값이 없는 구조다.
                return true;
            }

            for (usize field = 0; field < fields.Size(); ++field) {
                if (HoldsSetting(fields.At(field), depth + 1)) {
                    return true;
                }
            }
        }

        return false;
    }

    void AddPin(JsonValue pin, bool isLinked) noexcept {
        const StringView direction = TextOf(pin, "direction");
        const StringView name = TextOf(pin, "name");
        const StringView type = TextOf(pin, "type");
        const bool isCurve = type == "FRuntimeFloatCurve";
        const bool isEdited = direction == "IO" && !isCurve;
        // 노드에 적은 값만 옮길 수 있는 핀은 잇지 않는다. Entries와 Effectors는 원소의 칸마다
        // 나뉘어 옮겨지고, ExcludedBones는 속성이 되는 배열이다.
        const bool isSetting = isCurve || name == "Entries" || name == "Effectors" ||
                               name == "ExcludedBones" || direction == "Visible" ||
                               IsTrue(pin, "isConstant") || HoldsSetting(pin, 0);
        const bool isRead = direction == "Input" && isLinked && !isSetting;
        const bool isGiven = direction == "Output" && !isCurve;
        if (IsTrue(pin, "isExecute") || (!isEdited && !isGiven && !isRead)) {
            return;
        }

        StringBuilder<> variable(scene_.allocator);
        StringBuilder<> node(scene_.allocator);
        StringBuilder<> from(scene_.allocator);
        StringBuilder<> to(scene_.allocator);
        CHECK(variable.TryAppendFormat("v{}", name));
        AddVariable(variable.View(), ShapeOf(pin));
        if (isEdited || isRead) {
            CHECK(node.TryAppendFormat("Get{}", name));
            AddVariableNode(node.View(), variable.View(), ShapeOf(pin), true);
            CHECK(from.TryAppendFormat("{}.Value", node.View()));
            CHECK(to.TryAppendFormat("Node.{}", name));
            Link(from.View(), to.View());
            if (!isEdited) {
                return;
            }

            from.Clear();
        }

        CHECK(from.TryAppendFormat("Node.{}", name));
        Store(from.View(), variable.View(), ShapeOf(pin));
    }

    RigGraphScene& scene_;
    JsonValue typeList_;
    StringBuilder<> types_;
    StringBuilder<> nodes_;
    StringBuilder<> links_;
    StringBuilder<> variables_;
    StringBuilder<> last_;
    uint32 variableCount_ = 0;
};

bool IsUntranslated(StringView name) noexcept {
    for (const StringView known : Untranslated) {
        if (known == name) {
            return true;
        }
    }

    return false;
}

void ConvertPart(usize part, NodeUse use) noexcept {
    RigGraphScene scene;
    Array<char> bytes(scene.allocator);
    JsonDocument list(scene.allocator);
    REQUIRE(ReadRepositoryFile(scene.allocator, RigNodeListPath, bytes));
    REQUIRE(list.Parse(StringView(bytes.Data(), bytes.Size())).Succeeded());
    const JsonValue nodes = list.Root().Find("nodes");
    REQUIRE(nodes.Size() > 600);
    NodeGraph graph(scene, list.Root().Find("types"));
    usize wrongCount = 0;
    for (usize index = part; index < nodes.Size(); index += PartCount) {
        const JsonValue node = nodes.At(index);
        const StringView name = ShortName(TextOf(node, "type"));
        if (IsTrue(node, "isDeprecated") || TextOf(node, "kind") != "Unit") {
            continue;
        }

        const bool isBuilt = graph.Convert(node, use);
        const bool isLost = !isBuilt || scene.DisabledCount() != 0;
        const bool isClean =
            isBuilt && (isLost || (scene.Compile() && scene.diagnostics.items.IsEmpty()));
        if (isClean && isLost == IsUntranslated(name)) {
            continue;
        }

        ++wrongCount;
        printf("%s %.*s\n",
               !isBuilt ? "UNBUILT"
               : isLost ? "LOST"
                        : "BROKEN",
               static_cast<int>(name.ByteCount()), name.Data());
        scene.PrintWarnings();
        if (isBuilt && !isLost) {
            scene.PrintDiagnostics();
        }
    }

    CHECK(wrongCount == 0);
}

} // namespace

TEST(UnrealExchangeRigNodeList_ConstantPart0) {
    ConvertPart(0, NodeUse::Constants);
}

TEST(UnrealExchangeRigNodeList_ConstantPart1) {
    ConvertPart(1, NodeUse::Constants);
}

TEST(UnrealExchangeRigNodeList_ConstantPart2) {
    ConvertPart(2, NodeUse::Constants);
}

TEST(UnrealExchangeRigNodeList_ConstantPart3) {
    ConvertPart(3, NodeUse::Constants);
}

TEST(UnrealExchangeRigNodeList_LinkedPart0) {
    ConvertPart(0, NodeUse::Linked);
}

TEST(UnrealExchangeRigNodeList_LinkedPart1) {
    ConvertPart(1, NodeUse::Linked);
}

TEST(UnrealExchangeRigNodeList_LinkedPart2) {
    ConvertPart(2, NodeUse::Linked);
}

TEST(UnrealExchangeRigNodeList_LinkedPart3) {
    ConvertPart(3, NodeUse::Linked);
}

TEST(UnrealExchangeRigNodeList_PartsPart0) {
    ConvertPart(0, NodeUse::Parts);
}

TEST(UnrealExchangeRigNodeList_PartsPart1) {
    ConvertPart(1, NodeUse::Parts);
}

TEST(UnrealExchangeRigNodeList_PartsPart2) {
    ConvertPart(2, NodeUse::Parts);
}

TEST(UnrealExchangeRigNodeList_PartsPart3) {
    ConvertPart(3, NodeUse::Parts);
}

} // namespace exchange_rig_node_list_tests_file
