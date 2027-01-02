#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialDependencies.h"
#include "MaterialNodeChanges.h"
#include "MaterialNodePreviewBundles.h"
#include "MaterialNodeTextures.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GraphView/GraphNodeBodySource.h>
#include <Localization/Text.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Rendering/UiMaterial.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;
class MaterialTranslationPrepared;
struct MaterialNodePreview;
struct MaterialReferenceTables;

} // namespace rocks

namespace rocks::ui {

class MaterialBrush;
class TextShaper;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class AppliedAssetReader;
class MaterialEditorPreferences;
class MaterialStandIn;
class MaterialNodePicture;

// 머티리얼 창 하나의 노드 그림이다(Docs/Design/MaterialEditor 12.5b절 — UE
// FMaterialEditor::RefreshExpressionPreviews). 펼친 노드가 처음 화면에 나오면 그 노드의 결과를 UI
// 머티리얼로 번역하고, 셰이더와 텍스처가 준비되면 그림을 바꾼다. 준비하는 동안은 앞 그림을 보인다.
//
// 언제 다시 그리나: All Node Previews가 켜져 있으면 결과가 달라질 수 있는 편집마다 모든 노드다.
// 꺼져 있으면 바뀐 노드(MaterialNodeChanges)와 실시간으로 정한 노드(NodeLayout::bodyLive)만이다.
// Live Update의 Preview Material과는 무관하다.
//
// 사용 예:
//   auto previews = SharedPtr<MaterialNodePreviews>::TryMake(allocator, allocator, args);
//   (void)previews.Value()->Initialize();
//   canvas->SetNodeBodySource(previews.Value());
//   ... 프레임마다 previews->Update(canTranslate) ...
//   canvas->SetNodeBodySource({});
//   previews->Stop();
//
// 수명: Args가 가리키는 것은 Stop까지 산다. 명령 목록은 이 객체를 약하게 잡는다. 스레드: UI 스레드
// 전용이다.
class MaterialNodePreviews final : public GraphNodeBodySource {
public:
    struct Args {
        EditorPackageSet& packages;
        const MaterialCookCatalog& catalog;
        // 머티리얼 문서의 revision이다(바뀌면 그래프를 다시 본다).
        Delegate<uint64()> readRevision;
        // Material이나 MaterialFunction(standIn과 함께) 객체다.
        ObjectHandle material{};
        // 노드가 지금 캔버스에 보이는가다. 보이지 않는 노드는 보일 때 만든다. 없으면 한 번이라도
        // 그린 노드를 모두 만든다.
        Delegate<bool(Guid)> isInView;
        material::MaterialTranslationTarget target{};
        // 셰이더를 만들 형식이다(부르는 동안만 빌린다).
        StringView formatId;
        ui::UiRenderer& renderer;
        SharedPtr<ui::TextShaper> shaper;
        MaterialNodePreviewBundles& bundles;
        SharedPtr<MaterialNodeTextureAccess> textures;
        MaterialEditorPreferences& preferences;
        // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판).
        AppliedAssetReader* applied = nullptr;
        // 이 창이 고치는 에셋이다. 늘 열린 판을 읽는다.
        AssetId edited{};
        // material이 함수일 때 대신 번역할 임시 머티리얼이다(머티리얼이면 null). Stop까지 산다.
        MaterialStandIn* standIn = nullptr;
    };

    MaterialNodePreviews(Allocator& allocator, Args&& args) noexcept;
    ~MaterialNodePreviews() noexcept override;

    MaterialNodePreviews(const MaterialNodePreviews&) = delete;
    MaterialNodePreviews& operator=(const MaterialNodePreviews&) = delete;

    // 켜짐 값을 사용자 설정에서 읽고 시작한다. 오류: 할당 실패.
    Result<void> Initialize() noexcept;
    // 그림을 모두 거두고 셰이더와 텍스처를 놓는다(여러 번 불러도 된다). 캔버스에서 먼저 뗀다.
    void Stop() noexcept;

    bool IsStarted() const noexcept {
        return started_;
    }

    bool HasBody(const nodegraph::GraphNode& node) const noexcept override;
    Vec2 BodySize() const noexcept override;
    Result<SharedPtr<ui::Element>> MakeBody(Guid node) noexcept override;

    // 셸 프레임마다 부른다. canTranslate가 거짓이면(끄는 중) 그래프를 읽지 않고, 이미 만든 그림의
    // 셰이더와 텍스처만 이어 간다.
    void Update(bool canTranslate) noexcept;
    // 다음 Update가 할 일이 있는가다. 셰이더와 텍스처를 기다리기만 하는 동안은 거짓이다.
    bool NeedsFrames(bool canTranslate) const noexcept;

    // 모든 노드의 그림을 다시 만든다(UE Force Refresh Previews).
    void RefreshAll() noexcept;

    // 시간에 따라 달라지는 노드를 움직이는 그림으로 보인다(UE Realtime Nodes). 다음에 여는 창의
    // 처음 값으로 저장한다.
    bool IsRealtime() const noexcept {
        return isRealtime_;
    }

    void SetRealtime(bool isRealtime) noexcept;

    // 편집마다 모든 노드의 그림을 다시 만든다(UE All Node Previews). 켜면 바로 다시 만들고, 다음에
    // 여는 창의 처음 값으로 저장한다.
    bool ShowsAllChanges() const noexcept {
        return showsAllChanges_;
    }

    void SetShowsAllChanges(bool showsAll) noexcept;

    // node의 그림이다(펼치지 않았으면 null — 시험·self-test).
    SharedPtr<MaterialNodePicture> FindPicture(Guid node) const noexcept;
    // node가 그림 대신 보이는 까닭의 원문이다. 까닭이 없으면 비어 있다(시험).
    StringView ProblemPattern(Guid node) const noexcept;
    // 새로 필요한 셰이더를 지금 컴파일하게 한다. 셸 프레임에서는 등록 쪽이 모든 창의 것을 모아
    // 한다(self-test).
    void PublishShaders() noexcept;
    // 화면에 나온 그림이 모두 준비됐는가다(시험·self-test).
    bool IsSettled() const noexcept;

    // 지금까지 번역한 노드 수다(시험).
    uint64 TranslationCount() const noexcept {
        return translations_;
    }

private:
    // 그림 하나를 그리는 머티리얼이다. 셰이더 묶음 하나와 texturesOf의 텍스처를 쓴다.
    struct Drawing;

    // 준비 중인 그림이 까닭을 보이고 있는가와 그 까닭이다. 까닭이 달라지면 다시 보인다.
    enum class Refusal : uint8 {
        None,
        // 셰이더를 컴파일하지 못했거나 렌더러가 받지 않았다.
        Shader,
        // 텍스처를 읽지 못했다.
        Texture,
    };

    struct NodeState {
        Guid node{};
        WeakPtr<MaterialNodePicture> picture;
        // 다시 번역해야 한다.
        bool isStale = true;
        // 그래프가 바뀔 때마다 다시 만드는 노드다.
        bool isLive = false;
        // 다음 번역에서 실패했던 셰이더도 다시 컴파일한다.
        bool retriesShaders = false;
        bool hasProblem = false;
        Text problem{};
        UniquePtr<Drawing> shown;
        // 셰이더나 텍스처를 기다린다. 준비되면 shown을 바꾼다. 실패해도 쥐고 있어서, 셰이더 파일을
        // 고쳐 다시 컴파일되거나 읽지 못하던 텍스처가 올라오면 그림이 나온다.
        UniquePtr<Drawing> pending;
    };

    // 마우스가 있는 그림의 값을 읽는 일이다.
    struct ValueReading {
        Guid node{};
        // 읽는 머티리얼이다. 그림이 바뀌면 새로 시작한다.
        ui::UiMaterialId material = ui::NoUiMaterial;
        // 몇 번째로 들어온 마우스인가다(MaterialNodePicture::HoverCount).
        uint32 hover = 0;
        // 요청할 때의 셰이더 번호다. 셰이더 파일을 고치면 같은 그림의 값도 달라진다.
        uint64 shaders = 0;
        // 렌더러에 보낸 요청이다(0이면 없다).
        uint64 request = 0;
        // 이 머티리얼의 값을 한 번 받았다.
        bool hasRead = false;
        // 읽지 못했다. 마우스가 나갔다가 들어오거나 그림이 바뀔 때까지 다시 하지 않는다.
        bool hasFailed = false;
    };

    // 마우스가 있고 값을 읽을 수 있는 그림의 노드다.
    const NodeState* FindHovered() const noexcept;
    bool IsReading(const NodeState& state) const noexcept;
    // 지금 그림의 값을 이미 읽었는가다. 움직이는 그림은 늘 다시 읽는다.
    bool HasReadValues(const MaterialNodePicture& picture) const noexcept;
    // 마우스가 있는 그림의 값을 읽는다(12.5b절 ME6d4 세부).
    void UpdateValues() noexcept;
    bool NeedsValues() const noexcept;
    void FailValues(MaterialNodePicture& picture, ErrorCode error) noexcept;
    void StopReading() noexcept;
    NodeState* FindState(Guid node) noexcept;
    const NodeState* FindState(Guid node) const noexcept;
    // 화면에 없는 노드의 상태를 놓는다.
    void DropGone() noexcept;
    bool IsGraphStale() const noexcept;
    // 바뀐 그래프에서 다시 만들 노드를 고른다.
    void NoteChanges() noexcept;
    Result<void> ReadChanges(bool dependenciesChanged) noexcept;
    void MarkAllStale() noexcept;
    // 화면에 보이는 낡은 노드를 몇 개 번역한다.
    void TranslateStale() noexcept;
    // nodes를 앞에서부터 한 프레임의 몫만큼 번역한다. 남은 노드는 낡은 채로 둔다. 오류: 번역 입력을
    // 모으지 못함.
    Result<void> Translate(Span<NodeState* const> nodes) noexcept;
    Result<void> TranslateNode(const MaterialTranslationPrepared& prepared,
                               NodeState& state) noexcept;
    Result<UniquePtr<Drawing>> MakeDrawing(MaterialNodePreview&& preview,
                                           const MaterialTranslationPrepared& prepared) noexcept;
    // 참조 표의 컬렉션마다 배치와 기본값을 옮긴다. 그림은 World 밖이라 기본값으로 그린다
    // (Docs/Design/MaterialSystem 9.10절).
    static Result<void> FillCollections(const MaterialTranslationPrepared& prepared,
                                        Drawing& drawing) noexcept;
    Result<SharedPtr<ui::MaterialBrush>> MakeBrush(const Drawing& drawing) const noexcept;
    // 기다리던 셰이더와 텍스처가 준비됐으면 그림을 바꾼다.
    void Advance(NodeState& state) noexcept;
    // 텍스처나 시간 설정이 바뀐 그림의 브러시를 새로 만든다.
    void RemakeBrush(NodeState& state) noexcept;
    // 셰이더를 다시 만들어 실패한 그림을 거둔다(pending으로 돌린다).
    void NoteShaderResults() noexcept;
    // 그림을 거두고 까닭을 보인다.
    void Refuse(NodeState& state, Text&& problem) noexcept;
    // Refuse와 같지만 pending은 남긴다. 셰이더나 텍스처가 회복하면 이어서 그린다.
    void RefuseForNow(NodeState& state, Refusal refusal, Text&& problem) noexcept;
    Text ReadShaderProblem(const Drawing& drawing) const noexcept;
    MaterialNodeTextureState TextureStateOf(const Drawing& drawing) const noexcept;
    void DropDrawing(UniquePtr<Drawing>& drawing) noexcept;
    // 이은 텍스처를 잃었는가다.
    bool LostTexture(const Drawing& drawing) const noexcept;
    // 한 번이라도 그렸고 지금 화면에 있는가다.
    bool IsShown(const NodeState& state) const noexcept;

    Allocator& allocator_;
    Args args_;
    String formatId_;
    MaterialNodeTextures textures_;
    MaterialNodeChanges changes_;
    MaterialDependencies dependencies_;
    Array<NodeState> states_;
    ValueReading reading_{};
    // 마지막으로 본 문서 revision이다(0은 아직 보지 않았다).
    uint64 notedRevision_ = 0;
    // 마지막으로 본 셰이더 결과의 순번이다.
    uint64 notedResults_ = 0;
    uint64 translations_ = 0;
    bool isRealtime_ = false;
    bool showsAllChanges_ = true;
    bool brushesStale_ = false;
    bool started_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
