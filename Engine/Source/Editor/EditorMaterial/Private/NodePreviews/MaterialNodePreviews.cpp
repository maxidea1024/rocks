#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodePreviews.h"

#include "../EditorMaterialLog.h"
#include "../MaterialShaderReport.h"
#include "../Preview/MaterialEditorPreferences.h"
#include "MaterialNodePicture.h"
#include "MaterialNodePreviewAllocator.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

namespace {

// 한 프레임에 번역하는 노드 수다. 큰 그래프를 열거나 고칠 때 편집기가 멈추지 않게 나눈다.
constexpr usize NodeTranslationsPerFrame = 4;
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

} // namespace

struct MaterialNodePreviews::Drawing {
    Drawing(Allocator& allocator, MaterialNodePreview&& built) noexcept
        : preview(Move(built)), textures(allocator) {
    }

    MaterialNodePreview preview;
    // 참조 표의 텍스처 순서다. 이 그림이 읽지 않는 칸은 null이다.
    Array<AssetId> textures;
    uint32 collectionCount = 0;
    uint32 sparseVolumeTextureCount = 0;
    SharedPtr<ui::MaterialBrush> brush;
    // 컴파일된 셰이더로 바뀌기를 기다리며 그린 프레임 수다.
    uint32 adoptionFrames = 0;
    // 묶음 표에 올렸다.
    bool holdsBundle = false;
};

MaterialNodePreviews::MaterialNodePreviews(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), formatId_(allocator),
      textures_(allocator, args_.textures), changes_(allocator), dependencies_(allocator),
      states_(allocator) {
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
    textures_.ReleaseRetired();
}

bool MaterialNodePreviews::NeedsFrames(bool canTranslate) const noexcept {
    if (!started_ || states_.IsEmpty()) {
        return false;
    }

    if (brushesStale_ || textures_.NeedsUpdate() || (canTranslate && IsGraphStale())) {
        return true;
    }

    for (const NodeState& state : states_) {
        const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
        if (!picture) {
            continue;
        }

        if ((canTranslate && state.isStale && picture->WasPainted()) ||
            (isRealtime_ && state.shown && picture->IsPainted())) {
            return true;
        }

        if (!state.pending) {
            continue;
        }

        const MaterialNodeShaderState shaders =
            args_.bundles.StateOf(*state.pending->preview.bundle);
        if (shaders == MaterialNodeShaderState::Failed ||
            (shaders == MaterialNodeShaderState::Compiled &&
             state.pending->adoptionFrames < NodeShaderAdoptionFrames) ||
            (shaders == MaterialNodeShaderState::Ready &&
             TextureStateOf(*state.pending) != MaterialNodeTextureState::Waiting)) {
            return true;
        }
    }

    return false;
}

void MaterialNodePreviews::RefreshAll() noexcept {
    MarkAllStale();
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
        if (WasPainted(state) && (state.isStale || state.pending)) {
            return false;
        }
    }

    return true;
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

bool MaterialNodePreviews::WasPainted(const NodeState& state) noexcept {
    const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
    return picture && picture->WasPainted();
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
    ObjectRegistry& registry = args_.packages.Registry();
    auto borrow = registry.Resolve<Material>(args_.packages.Access(), args_.material);
    auto material = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    Array<Guid> stale(allocator_);
    auto changed = changes_.Note(material.Value()->graph, stale);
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

    for (const nodegraph::GraphLayout& graph : material.Value()->layout.graphs) {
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
    NodeState* nodes[NodeTranslationsPerFrame] = {};
    usize count = 0;
    for (NodeState& state : states_) {
        if (count == NodeTranslationsPerFrame) {
            break;
        }

        if (state.isStale && WasPainted(state)) {
            nodes[count++] = &state;
            // 실패해도 같은 그래프를 프레임마다 다시 번역하지 않는다.
            state.isStale = false;
        }
    }

    if (count == 0) {
        return;
    }

    const Span<NodeState* const> chosen(nodes, count);
    if (auto translated = Translate(chosen); !translated) {
        Log::Warning(LogEditorMaterial, "The node previews could not be made ({Error})",
                     ErrorCodeName(translated.Error()));
        for (NodeState* state : chosen) {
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
    EditorDependencyOpener opener(args_.packages, opens);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = args_.packages.Access(), .opener = &opener};
    // 머티리얼 읽기 borrow를 쥐므로 이 함수 안에서 끝낸다.
    MaterialTranslationPrepared prepared(allocator_);
    if (auto ready = prepared.Prepare(gather, args_.catalog, args_.material); !ready) {
        return ready;
    }

    if (auto tracked = dependencies_.Track(args_.packages, prepared); !tracked) {
        return tracked;
    }

    if (!HasMaterialOutput(prepared.Root()->graph, *names)) {
        for (NodeState* state : nodes) {
            Refuse(*state, Text(NodePreviewNoOutputText));
        }

        return Result<void>::Success();
    }

    MaterialReferenceTables references(allocator_);
    if (auto collected = CollectMaterialReferenceTables(prepared.Sources(), references);
        !collected) {
        return collected;
    }

    for (NodeState* state : nodes) {
        if (auto translated = TranslateNode(prepared, references, *state); !translated) {
            Log::Warning(LogEditorMaterial,
                         "The preview of the material node {Node} could not be made ({Error})",
                         state->node, ErrorCodeName(translated.Error()));
            Refuse(*state, Text(NodePreviewFailedText));
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialNodePreviews::TranslateNode(const MaterialTranslationPrepared& prepared,
                                                 const MaterialReferenceTables& references,
                                                 NodeState& state) noexcept {
    ++translations_;
    // 셰이더 묶음은 다른 스레드가 이 창보다 오래 쥘 수 있다.
    Allocator& lasting = MaterialNodePreviewAllocator();
    MaterialNodePreview preview(lasting);
    if (auto built = BuildMaterialNodePreview(lasting,
                                              {.names = *args_.packages.Registry().Names(),
                                               .catalog = args_.catalog,
                                               .prepared = prepared,
                                               .references = references,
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

    auto drawing = MakeDrawing(Move(preview), references, prepared);
    if (!drawing) {
        return Result<void>::Failure(drawing.Error());
    }

    DropDrawing(state.pending);
    state.pending = Move(drawing.Value());
    return Result<void>::Success();
}

Result<UniquePtr<MaterialNodePreviews::Drawing>>
MaterialNodePreviews::MakeDrawing(MaterialNodePreview&& preview,
                                  const MaterialReferenceTables& references,
                                  const MaterialTranslationPrepared& prepared) noexcept {
    using DrawingResult = Result<UniquePtr<Drawing>>;
    auto made = UniquePtr<Drawing>::TryMake(allocator_, allocator_, Move(preview));
    if (!made) {
        return made;
    }

    Drawing& drawing = *made.Value();
    drawing.collectionCount = static_cast<uint32>(references.collections.Size());
    drawing.sparseVolumeTextureCount = static_cast<uint32>(references.sparseVolumeTextures.Size());
    if (auto sized = drawing.textures.TryResize(references.textures.Size()); !sized) {
        return DrawingResult::Failure(sized.Error());
    }

    const auto fail = [&](ErrorCode error) noexcept {
        DropDrawing(made.Value());
        return DrawingResult::Failure(error);
    };
    const material::MaterialArtifact& artifact = drawing.preview.artifacts[0];
    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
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
    desc.parameterCollectionCount = drawing.collectionCount;
    desc.referencedSparseVolumeTextureCount = drawing.sparseVolumeTextureCount;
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
        return;
    case MaterialNodeShaderState::Failed:
        Refuse(state, ReadShaderProblem(pending));
        return;
    case MaterialNodeShaderState::Compiled:
        // 렌더러는 프레임을 그릴 때 새 셰이더로 바꾼다.
        if (pending.adoptionFrames < NodeShaderAdoptionFrames) {
            ++pending.adoptionFrames;
            picture->InvalidatePaint();
        }

        return;
    case MaterialNodeShaderState::Ready:
        break;
    }

    const MaterialNodeTextureState textures = TextureStateOf(pending);
    if (textures == MaterialNodeTextureState::Waiting) {
        return;
    }

    if (textures == MaterialNodeTextureState::Failed) {
        Refuse(state, Text(NodePreviewTextureText));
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
    state.hasProblem = false;
    state.problem = Text();
    picture->ShowBrush(pending.brush);
    UniquePtr<Drawing> before = Move(state.shown);
    state.shown = Move(state.pending);
    DropDrawing(before);
}

void MaterialNodePreviews::RemakeBrush(NodeState& state) noexcept {
    const SharedPtr<MaterialNodePicture> picture = state.picture.Lock();
    if (!state.shown || !picture) {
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
    state.hasProblem = true;
    state.problem = Move(problem);
    if (const SharedPtr<MaterialNodePicture> picture = state.picture.Lock()) {
        picture->ShowProblem(state.problem);
    }

    DropDrawing(state.pending);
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
