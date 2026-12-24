#include "GraphGallerySample.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphDomainVisuals.h>
#include <NodeGraph/GraphValidation.h>

namespace rocks::editor {

namespace {

// 핀 타입 색이다(UE FloatPinTypeColor·VectorPinTypeColor, 흐름 칸은 흐름 색 — 쓰지 않는다).
constexpr LinearColor GalleryPinColors[GraphGalleryPinTypeCount] = {
    {0.357667f, 1.0f, 0.06f, 1.0f}, {1.0f, 0.591255f, 0.016512f, 1.0f}, GraphFlowPinColor};

// 표본 id의 상위값과 id 원천의 씨앗·문서 자산 id다(결정적 — 같은 표본을 늘 같은 id로 연다,
// 자산 id는 노드 id와 겹치지 않는 0).
constexpr uint64 GalleryIdHigh = 0x47414c4c45525900ull;
constexpr uint64 GalleryIdSeed = 0x47414c4c45525931ull;
constexpr Guid GalleryAsset{GalleryIdHigh, 0};
// 표본 리플렉션 Registry의 문맥 id다("GALLERYO").
constexpr Guid GalleryObjectContext{0x47414c4c4552594full, 1};

// 표본 그래프·노드 id다.
constexpr Guid GalleryMain{GalleryIdHigh, 100};
constexpr Guid GalleryConstantA{GalleryIdHigh, 1};
constexpr Guid GalleryConstantB{GalleryIdHigh, 2};
constexpr Guid GalleryAdd{GalleryIdHigh, 3};
constexpr Guid GalleryMultiply{GalleryIdHigh, 4};
constexpr Guid GalleryClamp{GalleryIdHigh, 5};
constexpr Guid GalleryOutput{GalleryIdHigh, 6};
constexpr Guid GalleryLegacy{GalleryIdHigh, 7};
constexpr Guid GalleryFirstStep{GalleryIdHigh, 8};
constexpr Guid GallerySecondStep{GalleryIdHigh, 9};

// 노드 자리다(그래프 좌표).
struct GalleryPlace {
    Guid node;
    Vec2 position;
};

constexpr GalleryPlace GalleryPlaces[] = {
    {GalleryConstantA, {0.0f, 0.0f}},     {GalleryConstantB, {0.0f, 140.0f}},
    {GalleryAdd, {240.0f, 40.0f}},        {GalleryMultiply, {480.0f, 80.0f}},
    {GalleryClamp, {720.0f, 60.0f}},      {GalleryOutput, {960.0f, 60.0f}},
    {GalleryLegacy, {240.0f, 260.0f}},    {GalleryFirstStep, {0.0f, 460.0f}},
    {GallerySecondStep, {240.0f, 460.0f}}};

// 주석 상자 표본이다(11.4.12절 NG6b1 — 큰 상자 안의 작은 상자, 어두운 색과 밝은 색).
struct GalleryComment {
    Guid id;
    StringView text;
    Vec2 position;
    Vec2 size;
    LinearColor color;
};

constexpr GalleryComment GalleryComments[] = {{{GalleryIdHigh, 20},
                                               "Flow steps",
                                               {-48.0f, 368.0f},
                                               {512.0f, 224.0f},
                                               {0.15f, 0.15f, 0.15f, 0.5f}},
                                              {{GalleryIdHigh, 21},
                                               "First step",
                                               {-24.0f, 412.0f},
                                               {224.0f, 156.0f},
                                               {0.9f, 0.55f, 0.1f, 0.5f}}};
constexpr uint32 GalleryCommentFontSize = 18;

// 말풍선 문구·진단 문구다(도메인 표본 데이터 — 실행 메시지처럼 영어).
constexpr StringView GalleryBubble = "Sum of the two constants";
constexpr StringView GalleryErrorMessage = "Scale is out of range";
constexpr StringView GalleryWarningMessage = "Color input is unused";

} // namespace

GraphGallerySample::GraphGallerySample(Allocator& allocator, ModuleLease lease) noexcept
    : allocator_(allocator), lease_(Move(lease)), names_(allocator), registry_(allocator, names_),
      document_(allocator), layout_(allocator), ids_(GalleryIdSeed, GalleryAsset),
      diagnostics_(allocator) {
}

GraphGallerySample::~GraphGallerySample() noexcept {
    // 모델이 문서·등록표를 참조하므로 먼저 놓는다(캔버스는 이미 놓았어야 한다).
    model_ = SharedPtr<GraphMutatorModel>();
    // 문맥 → 객체 Registry → 타입 Registry 순으로 닫는다(Registry는 Shutdown 없이 부수면 안 된다).
    text_.Reset();
    if (objects_.Get() != nullptr) {
        if (auto closed = objects_->Shutdown(objects_->OwnerAccess()); !closed) {
            Log::Error(LogGraphView,
                       "The node graph gallery sample could not shut down its objects ({Error})",
                       ErrorCodeName(closed.Error()));
        }

        objects_.Reset();
    }

    if (types_.Get() != nullptr) {
        if (auto closed = types_->Shutdown(); !closed) {
            Log::Error(LogGraphView,
                       "The node graph gallery sample could not shut down its types ({Error})",
                       ErrorCodeName(closed.Error()));
        }

        types_.Reset();
    }
}

Guid GraphGallerySample::Asset() const noexcept {
    return GalleryAsset;
}

Result<void> GraphGallerySample::BuildTextContext() noexcept {
    auto types = UniquePtr<TypeRegistry>::TryMake(allocator_, allocator_);
    if (!types) {
        return Result<void>::Failure(types.Error());
    }

    types_ = Move(types.Value());
    RegistryOptions options;
    options.names = &names_;
    auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, *types_,
                                                      GalleryObjectContext, options);
    if (!objects) {
        return Result<void>::Failure(objects.Error());
    }

    objects_ = Move(objects.Value());
    auto text = UniquePtr<nodegraph::GraphTextContext>::TryMake(allocator_, allocator_, names_,
                                                                *objects_, objects_->OwnerAccess());
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    text_ = Move(text.Value());
    return Result<void>::Success();
}

Guid GraphGallerySample::SelectedNode() const noexcept {
    return GalleryMultiply;
}

GraphPinRef GraphGallerySample::MenuPin() const noexcept {
    return GraphPinRef{GalleryConstantB, keys_.value, nodegraph::PinDirection::Output};
}

Name GraphGallerySample::Intern(StringView text, Result<void>& status) noexcept {
    if (!status) {
        return Name();
    }

    auto name = names_.TryIntern(text);
    if (!name) {
        status = Result<void>::Failure(name.Error());
        return Name();
    }

    return name.Value();
}

Result<void> GraphGallerySample::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    initialized_ = true;
    if (auto named = names_.Initialize(); !named) {
        return named;
    }

    if (auto ready = registry_.Initialize(); !ready) {
        return ready;
    }

    if (auto keys = InternKeys(); !keys) {
        return keys;
    }

    // 단계마다 실패 원인을 남긴다(쪽은 결과 코드만 남긴다).
    if (auto registered = RegisterTypes(); !registered) {
        Log::Error(LogGraphView,
                   "The node graph gallery sample could not register its types ({Error})",
                   ErrorCodeName(registered.Error()));
        return registered;
    }

    if (auto built = BuildDocument(); !built) {
        Log::Error(LogGraphView,
                   "The node graph gallery sample document could not be built ({Error})",
                   ErrorCodeName(built.Error()));
        return built;
    }

    if (auto visuals = BuildVisuals(); !visuals) {
        return visuals;
    }

    if (auto text = BuildTextContext(); !text) {
        Log::Error(LogGraphView,
                   "The node graph gallery sample could not build its clipboard context ({Error})",
                   ErrorCodeName(text.Error()));
        return text;
    }

    auto model = GraphMutatorModel::TryMake(allocator_, document_, layout_, registry_, ids_);
    if (!model) {
        Log::Error(LogGraphView,
                   "The node graph gallery sample model could not be opened ({Error})",
                   ErrorCodeName(model.Error()));
        return Result<void>::Failure(model.Error());
    }

    model_ = model.Value();
    return Result<void>::Success();
}

Result<void> GraphGallerySample::InternKeys() noexcept {
    Result<void> status = Result<void>::Success();
    schema_.domain = Intern(GraphGalleryDomainName, status);
    keys_.value = Intern("Value", status);
    keys_.a = Intern("A", status);
    keys_.b = Intern("B", status);
    keys_.result = Intern("Result", status);
    keys_.scale = Intern("Scale", status);
    keys_.in = Intern("In", status);
    keys_.out = Intern("Out", status);
    keys_.max = Intern("Max", status);
    keys_.color = Intern("Color", status);
    keys_.bias = Intern("Bias", status);
    keys_.legacyInput = Intern("Input", status);
    keys_.thenFirst = Intern("Then_0", status);
    keys_.thenSecond = Intern("Then_1", status);
    keys_.constantType = Intern("Gallery.Constant", status);
    keys_.addType = Intern("Gallery.Add", status);
    keys_.multiplyType = Intern("Gallery.Multiply", status);
    keys_.clampType = Intern("Gallery.Clamp", status);
    keys_.outputType = Intern("Gallery.Output", status);
    keys_.sequenceType = Intern("Gallery.Sequence", status);
    // 등록하지 않은 종류다(자리 노드 — GD14).
    keys_.legacyType = Intern("Gallery.Legacy", status);
    // 도메인 메뉴 항목 "Constant Clamp"가 쓰는 이름이다(11.4.7절 NG5e1).
    schema_.constantType = keys_.constantType;
    schema_.clampType = keys_.clampType;
    schema_.valuePin = keys_.value;
    schema_.inPin = keys_.in;
    schema_.maxPin = keys_.max;
    return status;
}

Result<void> GraphGallerySample::RegisterTypes() noexcept {
    const Keys& k = keys_;
    if (auto schema = registry_.RegisterSchema(schema_, lease_); !schema) {
        return Result<void>::Failure(schema.Error());
    }

    using nodegraph::InputPin;
    using nodegraph::OutputPin;
    const nodegraph::PinDescriptor constantPins[] = {
        OutputPin(k.value, GraphGalleryFloatType, "Value")};
    const nodegraph::PinDescriptor addPins[] = {
        InputPin(k.a, GraphGalleryFloatType, "A"), InputPin(k.b, GraphGalleryFloatType, "B"),
        OutputPin(k.result, GraphGalleryFloatType, "Result")};
    nodegraph::PinDescriptor advanced = InputPin(k.scale, GraphGalleryFloatType, "Scale");
    advanced.advanced = true;
    const nodegraph::PinDescriptor multiplyPins[] = {
        InputPin(k.a, GraphGalleryFloatType, "A"), InputPin(k.b, GraphGalleryFloatType, "B"),
        advanced, OutputPin(k.result, GraphGalleryFloatType, "Result")};
    const nodegraph::PinDescriptor clampPins[] = {InputPin(k.in, GraphGalleryFloatType, "In"),
                                                  InputPin(k.max, GraphGalleryFloatType, "Max"),
                                                  OutputPin(k.out, GraphGalleryFloatType, "Out")};
    const nodegraph::PassThroughPair clampPass[] = {{k.in, k.out}};
    const nodegraph::PinDescriptor outputPins[] = {
        InputPin(k.value, GraphGalleryFloatType, "Value"),
        InputPin(k.color, GraphGalleryVectorType, "Color")};
    const nodegraph::PinDescriptor sequencePins[] = {
        InputPin(k.in, GraphGalleryFlowType, "", nodegraph::PinKind::Flow),
        OutputPin(k.thenFirst, GraphGalleryFlowType, "Then 0", nodegraph::PinKind::Flow),
        OutputPin(k.thenSecond, GraphGalleryFlowType, "Then 1", nodegraph::PinKind::Flow)};

    // 메뉴 서술은 노드 생성 메뉴(11.4.7절 NG5e1)의 분류·검색 키워드·tooltip이다.
    struct TypeEntry {
        Name type;
        Span<const nodegraph::PinDescriptor> pins;
        nodegraph::NodeMenuInfo menu;
        Span<const nodegraph::PassThroughPair> passThrough;
    };

    const TypeEntry types[] = {
        {k.constantType,
         constantPins,
         {"Constant", "Constants", "value number scalar", "Outputs a constant float value."},
         {}},
        {k.addType, addPins, {"Add", "Math", "plus sum +", "Adds B to A."}, {}},
        {k.multiplyType,
         multiplyPins,
         {"Multiply", "Math", "times product *", "Multiplies A by B, then by Scale."},
         {}},
        {k.clampType,
         clampPins,
         {"Clamp", "Math", "limit min max range", "Limits In to at most Max."},
         clampPass},
        {k.outputType, outputPins, {"Output", "", "result final", "The graph result."}, {}},
        {k.sequenceType,
         sequencePins,
         {"Sequence", "Flow Control", "then order", "Runs its outputs in order."},
         {}}};
    for (const TypeEntry& entry : types) {
        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = entry.type;
        descriptor.schemaVersion = GraphGalleryTypeSchemaVersion;
        descriptor.staticPins = entry.pins;
        descriptor.menu = entry.menu;
        descriptor.passThrough = entry.passThrough;
        if (!entry.passThrough.IsEmpty()) {
            descriptor.capabilities =
                nodegraph::DefaultNodeCapabilities | nodegraph::NodeCapabilities::AllowDisable;
        }

        if (auto registered = registry_.RegisterNodeType(schema_.domain, descriptor, lease_);
            !registered) {
            return Result<void>::Failure(registered.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> GraphGallerySample::BuildDocument() noexcept {
    const Keys& k = keys_;
    document_.domain = schema_.domain;
    document_.mainGraph = GalleryMain;
    nodegraph::Graph main(allocator_);
    main.id = GalleryMain;
    main.role = nodegraph::GraphRole::Main;
    auto node = [&](Guid id, Name type) noexcept {
        nodegraph::GraphNode made(allocator_);
        made.id = id;
        made.type = type;
        made.typeSchemaVersion = GraphGalleryTypeSchemaVersion;
        return made;
    };

    nodegraph::GraphNode add = node(GalleryAdd, k.addType);
    // 고아 핀이다(서술에서 사라진 입력 Bias — 간선이 남아 있다).
    nodegraph::RetainedPin orphan(allocator_);
    orphan.key = k.bias;
    orphan.direction = nodegraph::PinDirection::Input;
    orphan.lastType = GraphGalleryFloatType;
    nodegraph::GraphNode clamp = node(GalleryClamp, k.clampType);
    clamp.enableState = nodegraph::NodeEnableState::Disabled;
    if (auto kept = add.retainedPins.TryPushBack(Move(orphan)); !kept) {
        return kept;
    }

    nodegraph::GraphNode nodes[] = {node(GalleryConstantA, k.constantType),
                                    node(GalleryConstantB, k.constantType),
                                    Move(add),
                                    node(GalleryMultiply, k.multiplyType),
                                    Move(clamp),
                                    node(GalleryOutput, k.outputType),
                                    node(GalleryLegacy, k.legacyType),
                                    node(GalleryFirstStep, k.sequenceType),
                                    node(GallerySecondStep, k.sequenceType)};
    for (nodegraph::GraphNode& entry : nodes) {
        if (auto pushed = main.nodes.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    auto edge = [](Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        nodegraph::GraphEdge made;
        made.fromNode = from;
        made.fromPin = fromPin;
        made.toNode = to;
        made.toPin = toPin;
        return made;
    };

    const nodegraph::GraphEdge edges[] = {
        edge(GalleryConstantA, k.value, GalleryAdd, k.a),
        edge(GalleryConstantB, k.value, GalleryAdd, k.b),
        edge(GalleryConstantB, k.value, GalleryAdd, k.bias),
        edge(GalleryAdd, k.result, GalleryMultiply, k.a),
        edge(GalleryConstantB, k.value, GalleryMultiply, k.b),
        edge(GalleryMultiply, k.result, GalleryClamp, k.in),
        edge(GalleryClamp, k.out, GalleryOutput, k.value),
        edge(GalleryConstantA, k.value, GalleryLegacy, k.legacyInput),
        edge(GalleryFirstStep, k.thenFirst, GallerySecondStep, k.in)};
    for (const nodegraph::GraphEdge& entry : edges) {
        if (auto pushed = main.edges.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    nodeCount_ = main.nodes.Size();
    edgeCount_ = main.edges.Size();
    if (auto pushed = document_.graphs.TryPushBack(Move(main)); !pushed) {
        return pushed;
    }

    nodegraph::GraphLayout entry(allocator_);
    entry.graph = GalleryMain;
    for (const GalleryPlace& place : GalleryPlaces) {
        nodegraph::NodeLayout position(allocator_);
        position.node = place.node;
        position.position = place.position;
        if (place.node == GalleryAdd) {
            position.bubbleVisible = true;
            if (auto copied = position.bubble.TryAssign(GalleryBubble); !copied) {
                return copied;
            }
        }

        if (auto pushed = entry.nodes.TryPushBack(Move(position)); !pushed) {
            return pushed;
        }
    }

    for (const GalleryComment& sample : GalleryComments) {
        nodegraph::CommentBox comment(allocator_);
        comment.id = sample.id;
        comment.position = sample.position;
        comment.size = sample.size;
        comment.color = sample.color;
        comment.fontSize = GalleryCommentFontSize;
        if (auto copied = comment.text.TryAssign(sample.text); !copied) {
            return copied;
        }

        if (auto pushed = entry.comments.TryPushBack(Move(comment)); !pushed) {
            return pushed;
        }
    }

    commentCount_ = entry.comments.Size();
    if (auto pushed = layout_.graphs.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    // 진단 둘(오류·경고)이다 — 캔버스 오류 줄과 경고 줄.
    nodegraph::GraphDiagnostic error(allocator_);
    error.graph = GalleryMain;
    error.node = GalleryMultiply;
    error.severity = nodegraph::GraphDiagnosticSeverity::Error;
    nodegraph::GraphDiagnostic warning(allocator_);
    warning.graph = GalleryMain;
    warning.node = GalleryOutput;
    warning.severity = nodegraph::GraphDiagnosticSeverity::Warning;
    if (auto copied = error.message.TryAssign(GalleryErrorMessage); !copied) {
        return copied;
    }

    if (auto copied = warning.message.TryAssign(GalleryWarningMessage); !copied) {
        return copied;
    }

    if (auto pushed = diagnostics_.TryPushBack(Move(error)); !pushed) {
        return pushed;
    }

    if (auto pushed = diagnostics_.TryPushBack(Move(warning)); !pushed) {
        return pushed;
    }

    // 노드·간선·배치를 정규 순서(GI5 — 6.3절)로 둔다.
    return nodegraph::CanonicalizeGraphDocument(document_, &layout_, names_, allocator_);
}

Result<void> GraphGallerySample::BuildVisuals() noexcept {
    auto visuals = SharedPtr<GraphVisualRegistry>::TryMake(allocator_, allocator_);
    if (!visuals) {
        return Result<void>::Failure(visuals.Error());
    }

    GraphDomainVisuals domain;
    domain.domain = schema_.domain;
    domain.pinTypeColors = GalleryPinColors;
    if (auto registered = visuals.Value()->RegisterDomain(domain); !registered) {
        return registered;
    }

    visuals_ = visuals.Value();
    return Result<void>::Success();
}

} // namespace rocks::editor
