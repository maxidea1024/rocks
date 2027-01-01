#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodePreviews.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialStandIn.h"
#include "../Functions/MaterialSubject.h"
#include "../MaterialShaderAllocator.h"
#include "../MaterialShaderReport.h"
#include "../Preview/MaterialEditorPreferences.h"
#include "MaterialNodePicture.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

namespace {

// 한 프레임에 적어도 이만큼은 번역하고, 시간이 남으면 더 한다. 큰 그래프를 열거나 고칠 때 편집기가
// 멈추지 않게 나눈다.
constexpr usize MinNodeTranslationsPerFrame = 4;
constexpr uint64 NodeTranslationMilliseconds = 8;
constexpr uint64 NodeTranslationMillisecondsPerSecond = 1000;
// 컴파일한 셰이더로 바꾸게 하려고 이어 그리는 프레임 수의 상한이다. 렌더러가 새 셰이더를 받지
// 못해도 끝없이 그리지 않는다.
constexpr uint32 NodeShaderAdoptionFrames = 600;

constexpr TextLiteral NodePreviewFailedText =
    Loc("MaterialEditor.NodePreview.Failed", "The preview of this node could not be made",
        {.note = "Tooltip of the warning icon inside a material node"});
constexpr TextLiteral NodePreviewNoOutputText =
    Loc("MaterialEditor.NodePreview.NoOutput", "The material has no Material Output node");
constexpr TextLiteral NodePreviewTextureText =
    Loc("MaterialEditor.NodePreview.Texture", "A texture that this node uses could not be loaded");
constexpr TextLiteral NodePreviewStoppedText =
    Loc("MaterialEditor.NodePreview.Stopped",
        "The shaders of this node were not compiled. Use Force Refresh Previews to try again.");
constexpr TextLiteral NodePreviewNotAdoptedText = Loc(
    "MaterialEditor.NodePreview.NotAdopted", "The renderer did not take the shaders of this node");

bool HasGraphNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

struct MaterialNodePreviews::Drawing {
    Drawing(Allocator& allocator, MaterialNodePreview&& built) noexcept
        : preview(Move(built)), textures(allocator), collections(allocator),
          collectionValues(allocator) {
    }

    MaterialNodePreview preview;
    // 참조 표의 텍스처 순서다. 이 그림이 읽지 않는 칸은 null이다.
    Array<AssetId> textures;
    // 참조 표의 컬렉션 순서다. values는 collectionValues를 가리킨다. 읽지 못한 칸은 비었다.
    Array<material::MaterialCollectionValues> collections;
    Array<Vec4> collectionValues;
    uint32 sparseVolumeTextureCount = 0;
    uint32 virtualTextureCount = 0;
    SharedPtr<ui::MaterialBrush> brush;
    // 컴파일된 셰이더로 바뀌기를 기다리며 그린 프레임 수다.
    uint32 adoptionFrames = 0;
    // 묶음 표에 올렸다.
    bool holdsBundle = false;
    // 그림 대신 보이고 있는 까닭.
    Refusal refusal = Refusal::None;
};

MaterialNodePreviews::MaterialNodePreviews(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), formatId_(allocator),
      textures_(allocator, args_.textures), changes_(allocator),
      dependencies_(allocator, args_.applied), states_(allocator) {
}

MaterialNodePreviews::~MaterialNodePreviews() noexcept {
    Stop();
}

Result<void> MaterialNodePreviews::Initialize() noexcept {
    if (auto copied = formatId_.TryAssign(args_.formatId); !copied) {
        return copied;
    }

    args_.formatId = formatId_.View();
    const MaterialEditorSettings& settings = args_.preferences.Values();
    isRealtime_ = settings.realtimeNodes;
    showsAllChanges_ = settings.allNodePreviews;
    started_ = true;
    return Result<void>::Success();
}

void MaterialNodePreviews::Stop() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    StopReading();
    for (NodeState& state : states_) {
        // 노드 요소는 캔버스가 더 오래 쥘 수 있다.
        if (const SharedPtr<MaterialNodePicture> picture = state.picture.Lock()) {
            picture->Clear();
        }

        DropDrawing(state.pending);
        DropDrawing(state.shown);
    }

    states_.Clear();
    textures_.ReleaseRetired();
}

bool MaterialNodePreviews::HasBody(const nodegraph::GraphNode& node) const noexcept {
    const material::MaterialNodeDefinition* definition =
        started_ ? args_.catalog.Catalog().Find(node.type) : nullptr;
    if (definition == nullptr || definition->preview == material::MaterialNodePreviewMode::Hidden) {
        return false;
    }

    if (definition->dynamicPins != nullptr) {
        return true;
    }

    for (const material::MaterialPinDefinition& pin : definition->pins) {
        if (pin.direction == nodegraph::PinDirection::Output) {
            return true;
        }
    }

    return false;
}

Vec2 MaterialNodePreviews::BodySize() const noexcept {
    return {MaterialNodeBodySize, MaterialNodeBodySize};
}

Result<SharedPtr<ui::Element>> MaterialNodePreviews::MakeBody(Guid node) noexcept {
    using BodyResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return BodyResult::Failure(ErrorCode::NotReady);
    }

    auto picture = SharedPtr<MaterialNodePicture>::TryMake(allocator_, allocator_, args_.shaper);
    if (!picture) {
        return BodyResult::Failure(picture.Error());
    }

    NodeState* state = FindState(node);
    if (state == nullptr) {
        auto added = states_.TryEmplaceBack();
        if (!added) {
            return BodyResult::Failure(added.Error());
        }

        state = added.Value();
        state->node = node;
    }

    // 앞 요소가 남아 있어도 놓을 브러시를 쥐지 않게 한다.
    if (const SharedPtr<MaterialNodePicture> before = state->picture.Lock()) {
        before->Clear();
    }

    state->picture = WeakPtr<MaterialNodePicture>(picture.Value());
    if (state->hasProblem) {
        picture.Value()->ShowProblem(state->problem);
    } else if (state->shown) {
        picture.Value()->ShowBrush(state->shown->brush);
    }

    return BodyResult::Success(SharedPtr<ui::Element>(Move(picture.Value())));
}

void MaterialNodePreviews::Update(bool canTranslate) noexcept {
    if (!started_) {
        return;
    }

    DropGone();
    if (textures_.Update()) {
        brushesStale_ = true;
    }

    if (canTranslate) {
        NoteChanges();
        TranslateStale();
    }

    NoteShaderResults();
    for (NodeState& state : states_) {
        if (brushesStale_) {
            RemakeBrush(state);
        }

        Advance(state);
        if (!isRealtime_ || !state.shown) {
            continue;
        }

        // 화면에 보이는 동안만 이어 그린다.
        const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
        if (picture && picture->TakePainted()) {
            picture->InvalidatePaint();
        }
    }

    brushesStale_ = false;
    UpdateValues();
    textures_.ReleaseRetired();
}

bool MaterialNodePreviews::NeedsFrames(bool canTranslate) const noexcept {
    if (!started_ || states_.IsEmpty()) {
        return false;
    }

    if (brushesStale_ || textures_.NeedsUpdate() || (canTranslate && IsGraphStale()) ||
        args_.bundles.Table().ResultsRevision() != notedResults_ || NeedsValues()) {
        return true;
    }

    for (const NodeState& state : states_) {
        const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
        if (!picture) {
            continue;
        }

        if ((canTranslate && state.isStale && IsShown(state)) ||
            (isRealtime_ && state.shown && picture->IsPainted())) {
            return true;
        }

        if (!state.pending) {
            continue;
        }

        switch (args_.bundles.StateOf(*state.pending->preview.bundle)) {
        case MaterialNodeShaderState::Waiting:
            break;
        case MaterialNodeShaderState::Failed:
        case MaterialNodeShaderState::Stopped:
        case MaterialNodeShaderState::Compiled:
            if (state.pending->refusal != Refusal::Shader) {
                return true;
            }

            break;
        case MaterialNodeShaderState::Ready:
            switch (TextureStateOf(*state.pending)) {
            case MaterialNodeTextureState::Waiting:
                break;
            case MaterialNodeTextureState::Failed:
                if (state.pending->refusal != Refusal::Texture) {
                    return true;
                }

                break;
            case MaterialNodeTextureState::Ready:
                return true;
            }

            break;
        }
    }

    return false;
}

void MaterialNodePreviews::RefreshAll() noexcept {
    MarkAllStale();
    for (NodeState& state : states_) {
        state.retriesShaders = true;
    }
}

void MaterialNodePreviews::SetRealtime(bool isRealtime) noexcept {
    if (isRealtime_ == isRealtime) {
        return;
    }

    isRealtime_ = isRealtime;
    // 시간을 멈출지는 브러시를 만들 때 정한다.
    brushesStale_ = true;
    // 저장하지 못한 까닭은 preferences가 남긴다.
    (void)args_.preferences.SetRealtimeNodes(isRealtime);
}

void MaterialNodePreviews::SetShowsAllChanges(bool showsAll) noexcept {
    if (showsAllChanges_ == showsAll) {
        return;
    }

    showsAllChanges_ = showsAll;
    if (showsAll) {
        RefreshAll();
    }

    (void)args_.preferences.SetAllNodePreviews(showsAll);
}

SharedPtr<MaterialNodePicture> MaterialNodePreviews::FindPicture(Guid node) const noexcept {
    const NodeState* state = FindState(node);
    return state != nullptr ? state->picture.Lock() : SharedPtr<MaterialNodePicture>{};
}

StringView MaterialNodePreviews::ProblemPattern(Guid node) const noexcept {
    const NodeState* state = FindState(node);
    return state != nullptr && state->hasProblem ? state->problem.SourcePattern() : StringView();
}

void MaterialNodePreviews::PublishShaders() noexcept {
    if (started_ && args_.bundles.CanPublish()) {
        args_.bundles.Publish();
    }
}

bool MaterialNodePreviews::IsSettled() const noexcept {
    if (IsGraphStale()) {
        return false;
    }

    for (const NodeState& state : states_) {
        if (IsShown(state) &&
            (state.isStale || (state.pending && state.pending->refusal == Refusal::None))) {
            return false;
        }
    }

    return true;
}

const MaterialNodePreviews::NodeState* MaterialNodePreviews::FindHovered() const noexcept {
    for (const NodeState& state : states_) {
        const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
        if (picture && picture->IsHovered() && state.shown && state.shown->brush) {
            return &state;
        }
    }

    return nullptr;
}

bool MaterialNodePreviews::IsReading(const NodeState& state) const noexcept {
    const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
    return picture && reading_.node == state.node &&
           reading_.material == state.shown->brush->Id() && reading_.hover == picture->HoverCount();
}

bool MaterialNodePreviews::HasReadValues(const MaterialNodePicture& picture) const noexcept {
    return reading_.hasRead && !isRealtime_ && picture.HasValues() &&
           reading_.shaders == args_.bundles.AdoptionNumber();
}

bool MaterialNodePreviews::NeedsValues() const noexcept {
    const NodeState* hovered = FindHovered();
    if (hovered == nullptr) {
        // 나간 뒤에 한 번 거둔다.
        return !(reading_.material == ui::NoUiMaterial);
    }

    return !IsReading(*hovered) || reading_.request != 0 ||
           (!reading_.hasFailed && !HasReadValues(*hovered->picture.Lock()));
}

void MaterialNodePreviews::UpdateValues() noexcept {
    const NodeState* hovered = FindHovered();
    if (hovered == nullptr) {
        StopReading();
        return;
    }

    const SharedPtr<MaterialNodePicture> picture = hovered->picture.Lock();
    if (!IsReading(*hovered)) {
        StopReading();
        reading_.node = hovered->node;
        reading_.material = hovered->shown->brush->Id();
        reading_.hover = picture->HoverCount();
    }

    if (reading_.request != 0) {
        Array<LinearColor> values(allocator_);
        auto taken = args_.renderer.TakeMaterialValues(reading_.request, values);
        if (!taken && taken.Error() == ErrorCode::NotReady) {
            return;
        }

        reading_.request = 0;
        if (taken) {
            taken = picture->SetValues(Move(values), hovered->shown->preview.components);
        }

        if (!taken) {
            FailValues(*picture, taken.Error());
            return;
        }

        reading_.hasRead = true;
    }

    if (reading_.hasFailed || HasReadValues(*picture)) {
        return;
    }

    reading_.shaders = args_.bundles.AdoptionNumber();
    auto request = args_.renderer.RequestMaterialValues(reading_.material, MaterialNodeValueSide,
                                                        MaterialNodeValueSide);
    if (!request) {
        FailValues(*picture, request.Error());
        return;
    }

    reading_.request = request.Value();
}

void MaterialNodePreviews::FailValues(MaterialNodePicture& picture, ErrorCode error) noexcept {
    reading_.hasFailed = true;
    picture.ClearValues();
    Log::Warning(LogEditorMaterial,
                 "The value of the material node {Node} could not be read ({Error})", reading_.node,
                 ErrorCodeName(error));
}

void MaterialNodePreviews::StopReading() noexcept {
    if (reading_.request != 0) {
        args_.renderer.CancelMaterialValues(reading_.request);
    }

    reading_ = {};
}

const MaterialNodePreviews::NodeState* MaterialNodePreviews::FindState(Guid node) const noexcept {
    for (const NodeState& state : states_) {
        if (state.node == node) {
            return &state;
        }
    }

    return nullptr;
}

MaterialNodePreviews::NodeState* MaterialNodePreviews::FindState(Guid node) noexcept {
    return const_cast<NodeState*>(static_cast<const MaterialNodePreviews*>(this)->FindState(node));
}

bool MaterialNodePreviews::IsShown(const NodeState& state) const noexcept {
    const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
    return picture && picture->WasPainted() &&
           (!args_.isInView.IsBound() || args_.isInView.Execute(state.node));
}

void MaterialNodePreviews::DropGone() noexcept {
    for (usize index = states_.Size(); index > 0; --index) {
        NodeState& state = states_[index - 1];
        if (state.picture.Lock()) {
            continue;
        }

        DropDrawing(state.pending);
        DropDrawing(state.shown);
        (void)states_.TryRemoveAtSwap(index - 1);
    }
}

bool MaterialNodePreviews::IsGraphStale() const noexcept {
    return args_.readRevision.Execute() != notedRevision_ ||
           dependencies_.HasChanges(args_.packages);
}

void MaterialNodePreviews::NoteChanges() noexcept {
    // 펼친 노드가 없으면 볼 것도 없다. 나중에 펼친 노드는 처음부터 낡은 것이다.
    if (states_.IsEmpty() || !IsGraphStale()) {
        return;
    }

    const bool dependenciesChanged = dependencies_.HasChanges(args_.packages);
    dependencies_.Refresh(args_.packages);
    notedRevision_ = args_.readRevision.Execute();
    if (auto read = ReadChanges(dependenciesChanged); !read) {
        // 무엇이 바뀌었는지 모르면 모두 다시 만든다.
        Log::Warning(LogEditorMaterial,
                     "The changed nodes of a material could not be found ({Error}); all node "
                     "previews are updated",
                     ErrorCodeName(read.Error()));
        MarkAllStale();
    }
}

Result<void> MaterialNodePreviews::ReadChanges(bool dependenciesChanged) noexcept {
    const auto subject =
        MaterialSubject::Read(args_.packages.Registry(), args_.packages.Access(), args_.material);
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    Array<Guid> stale(allocator_);
    auto changed = changes_.Note(subject.Value().Graph(), stale);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    const bool isChanged = changed.Value() || dependenciesChanged;
    // 다른 에셋이 바뀌면 어느 노드가 그 에셋을 쓰는지 가리지 않는다.
    if (dependenciesChanged || (isChanged && showsAllChanges_)) {
        MarkAllStale();
    }

    for (const Guid& node : stale) {
        if (NodeState* state = FindState(node)) {
            state->isStale = true;
        }
    }

    for (NodeState& state : states_) {
        // 다른 노드를 고쳐서 풀리는 문제가 많다.
        state.isStale = state.isStale || (isChanged && state.hasProblem);
    }

    for (const nodegraph::GraphLayout& graph : subject.Value().Layout().graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            NodeState* state = FindState(node.node);
            if (state == nullptr) {
                continue;
            }

            // 방금 켰으면 지금 그래프를 보인다.
            state->isStale = state->isStale || (node.bodyLive && (isChanged || !state->isLive));
            state->isLive = node.bodyLive;
        }
    }

    return Result<void>::Success();
}

void MaterialNodePreviews::MarkAllStale() noexcept {
    for (NodeState& state : states_) {
        state.isStale = true;
    }
}

void MaterialNodePreviews::TranslateStale() noexcept {
    Array<NodeState*> nodes(allocator_);
    for (NodeState& state : states_) {
        // 자리가 모자라면 모은 것만 한다.
        if (state.isStale && IsShown(state) && !nodes.TryPushBack(&state)) {
            break;
        }
    }

    if (nodes.IsEmpty()) {
        return;
    }

    if (auto translated = Translate(nodes.View()); !translated) {
        Log::Warning(LogEditorMaterial, "The node previews could not be made ({Error})",
                     ErrorCodeName(translated.Error()));
        for (NodeState* state : nodes) {
            // 실패해도 같은 그래프를 프레임마다 다시 번역하지 않는다.
            state->isStale = false;
            Refuse(*state, Text(NodePreviewFailedText));
        }
    }
}

Result<void> MaterialNodePreviews::Translate(Span<NodeState* const> nodes) noexcept {
    ObjectRegistry& registry = args_.packages.Registry();
    const NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 연 의존 패키지는 열어 둔다(MaterialDiagnosis와 같다).
    uint64 opens = 0;
    AppliedDependencyOpener opener(args_.packages, opens, args_.applied, args_.edited);
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = args_.packages.Access(),
                                           .opener = &opener,
                                           .nodes = &args_.catalog.Nodes()};
    const uint64 started = platform::MonotonicTicks();
    auto translated = args_.standIn != nullptr ? args_.standIn->Refresh()
                                               : Result<ObjectHandle>::Success(args_.material);
    if (!translated) {
        return Result<void>::Failure(translated.Error());
    }

    // 머티리얼 읽기 borrow를 쥐므로 이 함수 안에서 끝낸다.
    MaterialTranslationPrepared prepared(allocator_);
    if (auto ready = prepared.Prepare(gather, args_.catalog, translated.Value()); !ready) {
        return ready;
    }

    if (auto tracked = dependencies_.Track(args_.packages, prepared); !tracked) {
        return tracked;
    }

    if (!HasMaterialOutput(prepared.Root()->graph, *names)) {
        for (NodeState* state : nodes) {
            state->isStale = false;
            Refuse(*state, Text(NodePreviewNoOutputText));
        }

        return Result<void>::Success();
    }

    // 준비가 오래 걸리는 그래프에서는 그만큼 더 번역한다. 준비를 되풀이하는 시간이 절반을 넘지
    // 않는다.
    const uint64 begun = platform::MonotonicTicks();
    const uint64 share = platform::MonotonicTickFrequency() * NodeTranslationMilliseconds /
                         NodeTranslationMillisecondsPerSecond;
    const uint64 budget = begun - started > share ? begun - started : share;
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (index >= MinNodeTranslationsPerFrame && platform::MonotonicTicks() - begun > budget) {
            break;
        }

        NodeState& state = *nodes[index];
        state.isStale = false;
        // 지운 노드의 요소는 다음 프레임에 없어진다.
        if (!HasGraphNode(prepared.Root()->graph, state.node)) {
            continue;
        }

        if (auto drawn = TranslateNode(prepared, state); !drawn) {
            Log::Warning(LogEditorMaterial,
                         "The preview of the material node {Node} could not be made ({Error})",
                         state.node, ErrorCodeName(drawn.Error()));
            Refuse(state, Text(NodePreviewFailedText));
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialNodePreviews::TranslateNode(const MaterialTranslationPrepared& prepared,
                                                 NodeState& state) noexcept {
    ++translations_;
    const bool retriesShaders = state.retriesShaders;
    state.retriesShaders = false;
    // 셰이더 묶음은 다른 스레드가 이 창보다 오래 쥘 수 있다.
    Allocator& lasting = MaterialShaderAllocator();
    MaterialNodePreview preview(lasting);
    if (auto built = BuildMaterialNodePreview(lasting,
                                              {.names = *args_.packages.Registry().Names(),
                                               .catalog = args_.catalog,
                                               .prepared = prepared,
                                               .formatId = formatId_.View(),
                                               .target = args_.target},
                                              state.node, preview);
        !built) {
        return built;
    }

    if (!preview.IsReady()) {
        Refuse(state, Text::FromValue(preview.problem.View()));
        return Result<void>::Success();
    }

    auto drawing = MakeDrawing(Move(preview), prepared);
    if (!drawing) {
        return Result<void>::Failure(drawing.Error());
    }

    if (retriesShaders) {
        args_.bundles.Retry(*drawing.Value()->preview.bundle);
    }

    DropDrawing(state.pending);
    state.pending = Move(drawing.Value());
    return Result<void>::Success();
}

Result<UniquePtr<MaterialNodePreviews::Drawing>>
MaterialNodePreviews::MakeDrawing(MaterialNodePreview&& preview,
                                  const MaterialTranslationPrepared& prepared) noexcept {
    using DrawingResult = Result<UniquePtr<Drawing>>;
    auto made = UniquePtr<Drawing>::TryMake(allocator_, allocator_, Move(preview));
    if (!made) {
        return made;
    }

    const MaterialReferenceTables& references = prepared.References();
    Drawing& drawing = *made.Value();
    drawing.sparseVolumeTextureCount = static_cast<uint32>(references.sparseVolumeTextures.Size());
    drawing.virtualTextureCount = static_cast<uint32>(references.virtualTextures.Size());
    if (auto sized = drawing.textures.TryResize(references.textures.Size()); !sized) {
        return DrawingResult::Failure(sized.Error());
    }

    if (auto filled = FillCollections(prepared, drawing); !filled) {
        return DrawingResult::Failure(filled.Error());
    }

    const auto fail = [&](ErrorCode error) noexcept {
        DropDrawing(made.Value());
        return DrawingResult::Failure(error);
    };
    const material::MaterialArtifact& artifact = drawing.preview.artifacts[0];
    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        // sparse volume texture와 런타임 가상 텍스처의 번호는 다른 표의 것이다.
        if (!material::ReadsReferencedTextures(artifact.textures[slot].kind)) {
            continue;
        }

        const uint32 index =
            material::MaterialTextureReference(artifact, drawing.preview.parameters.View(), slot);
        if (index >= references.textures.Size() || !drawing.textures[index].IsNull()) {
            continue;
        }

        for (const MaterialCookReference& reference : prepared.Sources().References()) {
            if (!(reference.object == references.textures[index])) {
                continue;
            }

            if (auto held = textures_.Hold(reference.asset); !held) {
                return fail(held.Error());
            }

            drawing.textures[index] = reference.asset;
            break;
        }
    }

    if (auto added = args_.bundles.Add(drawing.preview.bundle); !added) {
        return fail(added.Error());
    }

    drawing.holdsBundle = true;
    return made;
}

Result<void> MaterialNodePreviews::FillCollections(const MaterialTranslationPrepared& prepared,
                                                   Drawing& drawing) noexcept {
    const MaterialCookSources& sources = prepared.Sources();
    for (const ObjectHandle object : prepared.References().collections) {
        material::MaterialCollectionValues collection;
        for (const MaterialCookReference& reference : sources.References()) {
            const material::MaterialCollectionLayout* const layout =
                reference.object == object ? sources.FindCollection(reference.asset.value)
                                           : nullptr;
            if (layout == nullptr) {
                continue;
            }

            collection.collection = reference.asset;
            collection.layout =
                material::MaterialCollectionSignature(layout->entries, layout->vectors);
            // 모두 쌓은 뒤에 자리를 잡는다. 지금은 수만 뜻이 있다.
            collection.values = sources.CollectionValues(reference.asset.value);
            if (auto copied = drawing.collectionValues.TryAppend(collection.values); !copied) {
                return copied;
            }

            break;
        }

        if (auto added = drawing.collections.TryPushBack(collection); !added) {
            return added;
        }
    }

    usize first = 0;
    for (material::MaterialCollectionValues& collection : drawing.collections) {
        const usize count = collection.values.Size();
        collection.values = drawing.collectionValues.View().Slice(first, count);
        first += count;
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::MaterialBrush>>
MaterialNodePreviews::MakeBrush(const Drawing& drawing) const noexcept {
    Array<ui::UiTextureId> textures(allocator_);
    for (const AssetId& asset : drawing.textures) {
        const ui::UiTextureId texture = asset.IsNull() ? ui::NoUiTexture : textures_.Find(asset);
        if (auto added = textures.TryPushBack(texture); !added) {
            return Result<SharedPtr<ui::MaterialBrush>>::Failure(added.Error());
        }
    }

    ui::UiMaterialDesc desc;
    desc.parameters = drawing.preview.parameters.View();
    desc.artifacts = drawing.preview.artifacts.View();
    desc.formatArtifacts = drawing.preview.formatArtifacts.View();
    desc.referencedTextureCount = static_cast<uint32>(textures.Size());
    desc.parameterCollectionCount = static_cast<uint32>(drawing.collections.Size());
    desc.parameterCollections = drawing.collections.View();
    desc.referencedSparseVolumeTextureCount = drawing.sparseVolumeTextureCount;
    desc.virtualTextureCount = drawing.virtualTextureCount;
    desc.textures = textures.View();
    desc.freezeTime = !isRealtime_;
    return ui::MaterialBrush::TryCreate(args_.renderer, desc, allocator_);
}

MaterialNodeTextureState
MaterialNodePreviews::TextureStateOf(const Drawing& drawing) const noexcept {
    bool waits = false;
    for (const AssetId& asset : drawing.textures) {
        if (asset.IsNull()) {
            continue;
        }

        const MaterialNodeTextureState state = textures_.StateOf(asset);
        if (state == MaterialNodeTextureState::Failed) {
            return state;
        }

        waits = waits || state == MaterialNodeTextureState::Waiting;
    }

    return waits ? MaterialNodeTextureState::Waiting : MaterialNodeTextureState::Ready;
}

void MaterialNodePreviews::Advance(NodeState& state) noexcept {
    const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
    if (!state.pending || !picture) {
        return;
    }

    Drawing& pending = *state.pending;
    switch (args_.bundles.StateOf(*pending.preview.bundle)) {
    case MaterialNodeShaderState::Waiting:
        // 다시 컴파일하면 까닭도 다시 읽는다.
        pending.refusal = Refusal::None;
        return;
    case MaterialNodeShaderState::Failed:
        if (pending.refusal != Refusal::Shader) {
            RefuseForNow(state, Refusal::Shader, ReadShaderProblem(pending));
        }

        return;
    case MaterialNodeShaderState::Stopped:
        if (pending.refusal != Refusal::Shader) {
            RefuseForNow(state, Refusal::Shader, Text(NodePreviewStoppedText));
        }

        return;
    case MaterialNodeShaderState::Compiled:
        // 렌더러는 프레임을 그릴 때 새 셰이더로 바꾼다.
        if (pending.adoptionFrames < NodeShaderAdoptionFrames) {
            ++pending.adoptionFrames;
            pending.refusal = Refusal::None;
            picture->InvalidatePaint();
        } else if (pending.refusal != Refusal::Shader) {
            RefuseForNow(state, Refusal::Shader, Text(NodePreviewNotAdoptedText));
        }

        return;
    case MaterialNodeShaderState::Ready:
        break;
    }

    const MaterialNodeTextureState textures = TextureStateOf(pending);
    if (textures == MaterialNodeTextureState::Waiting) {
        // 앞의 까닭은 지난 것이다. 텍스처가 끝나면 그림이나 새 까닭으로 바뀐다.
        pending.refusal = Refusal::None;
        return;
    }

    if (textures == MaterialNodeTextureState::Failed) {
        // 텍스처를 쥐고 있어야 회복한 것을 안다.
        if (pending.refusal != Refusal::Texture) {
            RefuseForNow(state, Refusal::Texture, Text(NodePreviewTextureText));
        }

        return;
    }

    auto brush = MakeBrush(pending);
    if (!brush) {
        Log::Warning(LogEditorMaterial,
                     "The preview of the material node {Node} could not be drawn ({Error})",
                     state.node, ErrorCodeName(brush.Error()));
        Refuse(state, Text(NodePreviewFailedText));
        return;
    }

    pending.brush = Move(brush.Value());
    pending.refusal = Refusal::None;
    state.hasProblem = false;
    state.problem = Text();
    picture->ShowBrush(pending.brush);
    UniquePtr<Drawing> before = Move(state.shown);
    state.shown = Move(state.pending);
    DropDrawing(before);
}

void MaterialNodePreviews::NoteShaderResults() noexcept {
    const uint64 revision = args_.bundles.Table().ResultsRevision();
    if (revision == notedResults_) {
        return;
    }

    notedResults_ = revision;
    for (NodeState& state : states_) {
        const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
        if (!state.shown || !picture ||
            args_.bundles.StateOf(*state.shown->preview.bundle) !=
                MaterialNodeShaderState::Failed) {
            continue;
        }

        // 고친 셰이더 파일이 틀렸다. 라이브러리에서 빠진 셰이더의 그림은 단색으로 보인다.
        picture->Clear();
        if (state.pending) {
            DropDrawing(state.shown);
            continue;
        }

        state.shown->brush.Reset();
        state.shown->adoptionFrames = 0;
        state.pending = Move(state.shown);
    }
}

bool MaterialNodePreviews::LostTexture(const Drawing& drawing) const noexcept {
    for (const AssetId& asset : drawing.textures) {
        if (!asset.IsNull() && textures_.Find(asset) == ui::NoUiTexture) {
            return true;
        }
    }

    return false;
}

void MaterialNodePreviews::RemakeBrush(NodeState& state) noexcept {
    const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
    if (!state.shown || !picture) {
        return;
    }

    if (LostTexture(*state.shown)) {
        if (state.pending) {
            picture->Clear();
            DropDrawing(state.shown);
        } else {
            // 다음 Advance가 까닭을 보이고 텍스처를 기다린다.
            picture->Clear();
            state.shown->brush.Reset();
            state.pending = Move(state.shown);
        }

        return;
    }

    auto brush = MakeBrush(*state.shown);
    if (!brush) {
        // 앞 브러시는 곧 놓을 텍스처를 쓴다.
        Log::Warning(LogEditorMaterial,
                     "The preview of the material node {Node} could not be updated ({Error})",
                     state.node, ErrorCodeName(brush.Error()));
        picture->Clear();
        DropDrawing(state.shown);
        return;
    }

    picture->ShowBrush(brush.Value());
    state.shown->brush = Move(brush.Value());
}

Text MaterialNodePreviews::ReadShaderProblem(const Drawing& drawing) const noexcept {
    MaterialShaderReport report(allocator_);
    const auto read = ReadMaterialShaderReport(args_.bundles.Table(),
                                               drawing.preview.bundle->source.View(), {}, report);
    return read && !report.errors.IsEmpty() ? Text::FromValue(report.errors[0].message.View())
                                            : Text(NodePreviewFailedText);
}

void MaterialNodePreviews::Refuse(NodeState& state, Text&& problem) noexcept {
    RefuseForNow(state, Refusal::Shader, Move(problem));
    DropDrawing(state.pending);
}

void MaterialNodePreviews::RefuseForNow(NodeState& state, Refusal refusal,
                                        Text&& problem) noexcept {
    state.hasProblem = true;
    state.problem = Move(problem);
    if (const SharedPtr<MaterialNodePicture> picture = state.picture.Lock()) {
        picture->ShowProblem(state.problem);
    }

    if (state.pending) {
        state.pending->refusal = refusal;
    }

    DropDrawing(state.shown);
}

void MaterialNodePreviews::DropDrawing(UniquePtr<Drawing>& drawing) noexcept {
    if (!drawing) {
        return;
    }

    // 브러시가 텍스처를 쓰므로 먼저 놓는다.
    drawing->brush.Reset();
    for (const AssetId& asset : drawing->textures) {
        if (!asset.IsNull()) {
            textures_.Drop(asset);
        }
    }

    if (drawing->holdsBundle) {
        args_.bundles.Remove(*drawing->preview.bundle);
    }

    drawing.Reset();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
