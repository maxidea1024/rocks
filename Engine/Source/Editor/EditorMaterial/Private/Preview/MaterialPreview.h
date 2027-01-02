#pragma once

#include "MaterialFlatPreview.h"
#include "MaterialPreviewChoice.h"
#include "MaterialPreviewSlots.h"

#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorViewport/EditorPreviewMesh.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <Object/AssetId.h>
#include <Object/Object.h>
#include <RenderData/MaterialEnums.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

class Material;
class NamePool;

} // namespace rocks

namespace rocks::editor {

class AssetDocument;
class AssetThumbnailService;
class EditorAssetSession;
class EditorPreviewScene;
class EditorPreviewViewport;
class EditorViewportModuleApi;
class MaterialApplyFlow;
class MaterialEditorPreferences;
class ShellAssetBrowsing;
class ShellSceneRendering;
struct AssetEditorArgs;
struct PanelSelfCheckContext;

// 미리보기가 머티리얼을 보일 수 없는 까닭이다(Docs/Design/MaterialEditor 6.2절 MED17).
enum class MaterialPreviewProblem : uint8 {
    None,
    // 부모가 없는 머티리얼 인스턴스다. 도형은 기본 머티리얼로 보인다.
    NoParent,
    // 인스턴스의 부모를 읽지 못했다. 도형은 기본 머티리얼로 보인다.
    MissingParent,
    // 보일 방법이 없는 도메인이다(Post Process 등). 도형을 숨긴다(기본 머티리얼을 자기 머티리얼로
    // 오해하지 않게).
    Domain,
    // 함수의 미리보기를 쓸 수 없다: 저장한 적이 없다, 가리키는 에셋이 없다, 읽기 전용이다, 그 밖.
    // 함수는 그대로 그릴 수 없어 도형은 기본 머티리얼로 보인다.
    FunctionNoFile,
    FunctionMissingReference,
    FunctionReadOnly,
    FunctionFailed,
    // 메시를 찾거나 로드하지 못했다.
    Mesh,
    // 머티리얼을 로드하거나 풀지 못했다.
    Material,
    // 평면 그림의 텍스처를 읽지 못했다.
    Texture,
    // 읽는 파라미터 컬렉션이 없거나 쿠킹한 뒤 배치가 바뀌었다.
    ParameterCollection,
    // UI 렌더러가 그리지 못하는 머티리얼이다(12.5c절 MED55).
    TextureKind
};

// 그림이 마지막 변경이 아닐 때의 안내다.
enum class MaterialPreviewNotice : uint8 {
    None,
    // 마지막 변경을 보이지 못해 앞의 모습을 보이고 있다(50.4절).
    OldVersion,
    // Live Update가 꺼져 있다(12.4절).
    LiveUpdateOff,
    // 저장된 판을 보인다(15.5c절). 저장한 적이 없다, 저장할 수 없다, 가리키는 에셋이 없다.
    SavedNoFile,
    SavedReadOnly,
    SavedMissingReference
};

// 보일 머티리얼에서 미리보기가 읽는 값이다.
struct MaterialPreviewValues {
    // 머티리얼이 정한 메시다. null이면 사용자 설정의 도형이다.
    AssetId mesh{};
    MaterialDomain domain = MaterialDomain::Surface;
    // 정적 메시용 셰이더를 만든다고 선언했다(DeclaresStaticMeshInput).
    bool hasStaticMeshInput = false;
    // None이 아니면 에셋 대신 도형의 기본 머티리얼을 보이고 이 까닭을 알린다.
    MaterialPreviewProblem problem = MaterialPreviewProblem::None;
    // 창이 아는 까닭이다. None이 아니면 미리보기가 스스로 찾은 것보다 앞선다.
    MaterialPreviewNotice notice = MaterialPreviewNotice::None;

    friend bool operator==(const MaterialPreviewValues&,
                           const MaterialPreviewValues&) noexcept = default;
};

// 미리보기의 재료다. 포인터는 MaterialPreview::Release까지 산다.
struct MaterialPreviewArgs {
    // 보일 에셋과 Live Update를 정한다. 없으면 문서의 에셋을 보인다.
    MaterialApplyFlow* applying = nullptr;
    // viewport에서 바꾼 조명을 저장할 모듈이다. 없으면 이 창에만 남는다.
    EditorViewportModuleApi* viewports = nullptr;
    // UI 머티리얼을 그릴 서비스다. 없으면 UI 머티리얼은 문제 글이다.
    MaterialFlatServices flat{};
    // 문서가 Material이 아닐 때(인스턴스) 처음 값이다. 바뀌면 창이 SetValues로 넘긴다. 비면 문서의
    // Material에서 읽는다.
    Optional<MaterialPreviewValues> values{};
};

// 머티리얼 편집기의 미리보기다(Docs/Design/MaterialEditor 6장 — UE
// SMaterialEditor3DPreviewViewport). 미리보기 장면에 도형 하나를 놓고 편집 중인 머티리얼을 고른
// 슬롯에 넣는다(처음은 0번 — 12.5절 MED35). 도형은 정적 메시나 스킨 메시이고, 메시를 viewport에
// 끌어 놓아 고를 수도 있다(12.5절 MED37). 머티리얼은 적용하지 않은 변경까지 든 미리보기
// 에셋이다(12.2절 MED28). 도형은 머티리얼의 preview.mesh, 없으면 사용자 설정으로 정하고,
// 툴바(MaterialPreviewToolBar)에서 바꾼다. UI 도메인이면 3D 화면 대신 평면 화면을
// 보인다(MaterialFlatPreview — 12.5c절).
//
// 사용 예(창 내용 짓기):
//   auto preview = SharedPtr<MaterialPreview>::TryMake(allocator, allocator);
//   if (auto built = preview.Value()->Build(*args.editor, preferences); !built) { return built; }
//   ...preview.Value()->Viewport()를 Viewport 탭 내용으로...
//   preview.Value()->Release();   // 문서를 닫기 전, 창보다 먼저
//
// 수명: viewport 요소와 툴바 메뉴는 창보다 오래 남을 수 있다 — 메뉴는 이 객체를 약하게 잡고,
// Release 뒤에는 아무것도 바꾸지 않는다. preferences는 Release까지 산다. 스레드: UI 스레드
// 전용이다.
class MaterialPreview final : private PreviewWorldFrameClient {
public:
    explicit MaterialPreview(Allocator& allocator) noexcept;
    ~MaterialPreview() noexcept;

    MaterialPreview(const MaterialPreview&) = delete;
    MaterialPreview& operator=(const MaterialPreview&) = delete;

    // viewport와 장면을 짓고 처음 도형을 놓는다. 장면을 만들 수 없으면(셸 렌더 없음·만들기 실패)
    // viewport만 두고 성공이다 — 까닭은 로그와 안내 글이고 그래프는 그대로 편집한다. 오류: 문서가
    // 에셋 문서가 아님 InvalidArgument, 머티리얼 객체를 읽지 못함, viewport 만들기의 오류.
    Result<void> Build(const AssetEditorArgs& editor, MaterialEditorPreferences& preferences,
                       MaterialPreviewArgs&& args = {}) noexcept;

    // 문서에서 읽지 않는 미리보기의 값을 바꾼다(MaterialPreviewArgs::values를 준 때만 — 아니면
    // 무동작). 메시가 바뀌면 도형을 다시 놓는다. 같은 값이면 무동작이라 프레임마다 불러도 된다.
    void SetValues(const MaterialPreviewValues& values) noexcept;

    // 장면을 부수고 문서·설정에서 손을 뗀다(여러 번 불러도 된다).
    void Release() noexcept;

    const SharedPtr<EditorPreviewViewport>& Viewport() const noexcept {
        return viewport_;
    }

    const MaterialPreviewChoice& Choice() const noexcept {
        return choice_;
    }

    // 그림 위에 알리는 것이다. 가운데 안내 글이 있는 동안에는 viewport가 감춘다.
    MaterialPreviewNotice Notice() const noexcept {
        return notice_;
    }

    MaterialPreviewProblem Problem() const noexcept {
        return problem_;
    }

    // 평면 화면이다(만들지 못했으면 null). 보이는 것은 UI 도메인일 때다.
    const SharedPtr<MaterialFlatPreview>& Flat() const noexcept {
        return flat_;
    }

    bool IsFlatShown() const noexcept {
        return isFlat_ && flat_;
    }

    // 평면 화면이 다음 프레임을 바라는가다(3D 화면은 셸 장면이 이어 그린다).
    bool NeedsFrames() const noexcept;

    // 평면 화면의 그림을 갱신한다. 창이 프레임마다 UI를 그리기 전에 부른다. 그린 다음에 놓은 그림은
    // 그 프레임의 제출에서 이미 없다(UpdateFrame은 그린 다음에 돈다).
    void Update() noexcept;

    // 도형을 놓은 장면이다(장면을 만들지 못했거나 Release 뒤면 null).
    EditorPreviewScene* Scene() const noexcept {
        return scene_.Get();
    }

    // 머티리얼을 입은 메시 컴포넌트다(정적 메시나 스킨 메시, 장면이 없으면 null handle). 메시의
    // 종류를 바꾸면 달라진다.
    ObjectHandle MeshComponent() const noexcept {
        return mesh_.Component();
    }

    // 툴바에서 도형을 고른다: 이 창에 보이고 다음에 여는 창의 처음 도형으로 저장한다. 머티리얼은
    // 고치지 않는다(MED15). Release 뒤에는 무동작이다.
    void Choose(const MaterialPreviewChoice& choice) noexcept;

    // 슬롯 slot이 편집 중인 머티리얼로 보이는가다. 끈 슬롯은 메시의 원래 머티리얼이다.
    bool IsSlotShown(usize slot) const noexcept;
    // 슬롯 하나, 또는 지금 메시의 모든 슬롯을 켜고 끈다. 이 창에 보이고 다음에 여는 창의 처음
    // 값으로 저장한다. 메시에 없는 번호의 값은 그대로다. Release 뒤에는 무동작이다.
    void ShowSlot(usize slot, bool isShown) noexcept;
    void ShowAllSlots(bool isShown) noexcept;
    // 지금 메시의 슬롯 수다(로드 전이면 0).
    usize SlotCount() const noexcept;
    // 지금 메시의 슬롯이다(ReadMaterialPreviewSlots).
    Result<void> ReadSlots(Array<MaterialPreviewSlot>& out) const noexcept;

    // 오른쪽 아래에 셰이더 수를 보인다("Shaders: N" — 12.5절 MED34). 0이면 지운다.
    void SetShaderCount(uint32 count) noexcept;

    // 미리보기 메시에 custom primitive data를 넣는다(13.6절 MED86 — UE
    // FMaterialEditor::SetCustomPrimitiveData). 빈 목록이면 뺀다. 메시의 종류를 바꿔도 그대로다.
    // 값은 MaxCustomPrimitiveDataFloats개까지다. 실패는 Warning이다. Release 뒤에는 무동작이다.
    void SetCustomPrimitiveData(Span<const float> values) noexcept;

    // 머티리얼 전체 대신 노드 node를 보인다고 알린다(12.5b절 MED52). 보일 내용은 applying의 사본이
    // 정하므로 MaterialApplyFlow::SetViewedNode를 먼저 부른다. banner는 뷰포트 위쪽의 띠에 쓸
    // 글이다. 0과 빈 글이면 머티리얼로 돌아간다. 새 모습이 올 때까지 준비 중이라고 알린다.
    void SetViewedNode(Guid node, const Text& banner) noexcept;

    // 메시 선택기에 쓰는 셸 서비스다(셸 밖이면 null).
    ShellAssetBrowsing* Browsing() const noexcept {
        return browsing_;
    }

    // 슬롯 메뉴의 그림과 글에 쓰는 셸 서비스다(썸네일은 셸 밖이면 null).
    AssetThumbnailService* Thumbnails() const noexcept {
        return thumbnails_;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // self-test 검사다: 머티리얼이 보일 때까지 프레임을 돌리고 처음 도형(MaterialPreview.ppm),
    // Cube(MaterialPreviewCube.ppm), 셰이더 볼(MaterialShaderBall.ppm)과 슬롯 메뉴
    // (MaterialSlots.ppm), 조명 화살표(MaterialLightArrow.ppm), 프로필 메뉴
    // (MaterialPreviewSceneMenu.ppm), 후처리를 끈 그림(MaterialPreviewNoPost.ppm), 스킨 메시
    // (MaterialSkeletalMesh.ppm — 프로젝트에 하나라도 있을 때)를 캡처한 뒤 처음으로 되돌린다.
    // context에 프레임·캡처 함수가 없으면 아무것도 보지 않고 참이다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;
    // 프레임을 그리고 캡처하며 미리보기를 볼 수 있는 실행인가다.
    bool CanSelfCheck(const PanelSelfCheckContext& context) const noexcept;
    // self-test 검사다: 지금 모습이 보일 때까지 기다린다. capture가 있으면 캡처한다.
    // expectsChange면 앞의 검사 뒤로 그림이 바뀌었어야 한다.
    bool SelfCheckPicture(const PanelSelfCheckContext& context, StringView capture,
                          bool expectsChange) noexcept;
    // self-test 검사다: UI 도메인의 평면 화면이 보일 때까지 기다려 바둑판과 경계선을 켠 그림
    // (MaterialFlatPreview.ppm)과 펼친 보기 메뉴(MaterialFlatMenu.ppm)를 남긴다. 설정은 저장하지
    // 않고 배경과 경계선은 되돌린다. CanSelfCheck가 참일 때만 부른다.
    bool SelfCheckFlat(const PanelSelfCheckContext& context) noexcept;

private:
    // --- PreviewWorldFrameClient --- 문서·메시·머티리얼의 바뀜을 본다(6.3절 4).
    void UpdateFrame(double seconds) noexcept override;

    Result<MaterialPreviewValues> ReadEdited() const noexcept;
    void TakeValues(const MaterialPreviewValues& values) noexcept;
    // 지금 슬롯에 넣을 에셋이다.
    AssetId AssetToShow() const noexcept;
    // 지금 메시(mesh)를 그리는 데 모자란 정점 입력을 미리보기 에셋에만 더한다(12.5절 MED38).
    void ShareMesh(AssetId mesh) noexcept;
    Result<void> BuildScene(const AssetEditorArgs& editor) noexcept;
    // choice를 장면에 놓는다. 실패는 로그와 Mesh 문제로 남는다.
    void Show(const MaterialPreviewChoice& choice) noexcept;
    // 고른 메시의 종류가 색인에서 바뀌었으면(늦게 색인된 스킨 메시) 다시 놓는다.
    void UpdateKind() noexcept;
    AssetId MeshOf(const MaterialPreviewChoice& choice) const noexcept;
    EditorPreviewMeshKind KindOf(AssetId mesh) const noexcept;
    // 메시 컴포넌트를 돌리고 보이거나 숨긴다.
    Result<void> PlaceMesh() noexcept;
    Result<void> SetSlots(usize first, usize count) noexcept;
    Result<void> PlacePrimitiveData() noexcept;
    // 고른 슬롯 가운데 changed 비트를 slots 값으로 바꿔 저장하고 메시에 넣는다.
    void ChangeSlots(uint64 changed, uint64 slots) noexcept;
    // 메시에 편집 중인 머티리얼로 보이는 슬롯이 있는가다.
    bool ShowsMaterial(usize slots) const noexcept;
    void ReadDocument() noexcept;
    // 보일 에셋이 바뀌었으면 슬롯을 바꾼다.
    void UpdateAsset() noexcept;
    void UpdateSlots() noexcept;
    void UpdateProblem() noexcept;
    // 함수의 미리보기가 없는 까닭이다.
    MaterialPreviewProblem FunctionProblem() const noexcept;
    // 화면에 있는 머티리얼의 도메인을 정하고 3D와 평면 화면을 바꾼다(12.5c절 MED54).
    void UpdateScreen() noexcept;
    // 두 화면이 함께 쓰는 상태다.
    struct ScreenState {
        MaterialPreviewProblem problem = MaterialPreviewProblem::None;
        bool isOld = false;
        bool isPreparing = false;
    };

    // 평면 화면이 보일 에셋이다(3D 화면이면 null).
    AssetId FlatAsset() const noexcept {
        return isFlat_ ? shownAsset_ : AssetId{};
    }

    ScreenState ReadMeshScreen() noexcept;
    ScreenState ReadFlatScreen() const noexcept;
    bool IsMeshShown() const noexcept;
    // 보이는 머티리얼을 메시에 보일 수 있는 도메인인가다. 노드 하나는 Post Process만 빼고 Surface로
    // 보인다(12.5b절 MED49).
    bool IsDomainShown() const noexcept;
    void PlaceMeshOrWarn() noexcept;
    Optional<Box<double>> TargetBounds() const noexcept;
    // --- self-test --- (사용자 설정은 건드리지 않는다)
    bool WaitUntilShown(const PanelSelfCheckContext& context) noexcept;
    bool DrawSelfCheckFrame(const PanelSelfCheckContext& context) noexcept;
    // 방금 한 편집의 모습이 아직 오지 않았는가다.
    bool IsScreenUpdating() const noexcept;
    // 보일 새 판을 더 기다릴 것 없이 문제가 남았는지다. 갱신 중의 문제는 앞 판의 것이다. 방금 그린
    // 프레임에서 새 판이 섰을 수 있으므로 문제가 남아 있으면 다시 읽고 답한다.
    bool HasFailedToShow() noexcept;
    bool CaptureLightArrow(const PanelSelfCheckContext& context) noexcept;
    // 후처리를 껐다 켠다. 그림이 두 번 다 바뀌어야 한다.
    bool CheckPostProcessing(const PanelSelfCheckContext& context) noexcept;
    // 지금 메시의 슬롯을 모두 껐다 켠다. 그림이 두 번 다 바뀌어야 한다.
    bool CheckSlotToggle(const PanelSelfCheckContext& context) noexcept;
    // 프로젝트의 스킨 메시 가운데 처음으로 그려지는 것에 머티리얼을 보인다. 하나도 없으면 참이다.
    bool CaptureSkeletalMesh(const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    SharedPtr<EditorPreviewViewport> viewport_{};
    UniquePtr<EditorPreviewScene> scene_;
    ShellSceneRendering* scenes_ = nullptr;
    PreviewWorldHost* host_ = nullptr;
    ShellAssetBrowsing* browsing_ = nullptr;
    AssetThumbnailService* thumbnails_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_{};
    const AssetDocument* document_ = nullptr;
    MaterialEditorPreferences* preferences_ = nullptr;
    MaterialApplyFlow* applying_ = nullptr;
    ObjectHandle material_{};
    // 슬롯에 넣은 에셋이다.
    AssetId shownAsset_{};
    EditorPreviewMesh mesh_;
    MaterialPreviewChoice choice_{};
    // 메시에 넣은 custom primitive data다.
    float primitiveData_[material::MaxCustomPrimitiveDataFloats] = {};
    usize primitiveDataCount_ = 0;
    MaterialPreviewValues edited_{};
    // 값을 창이 준다(문서에서 읽지 않는다).
    bool hasGivenValues_ = false;
    // 화면에 있는 머티리얼의 도메인이다. Live Update가 꺼져 있으면 edited_와 다를 수 있다.
    MaterialDomain shownDomain_ = MaterialDomain::Surface;
    // 화면에 온 판의 도메인이 shownDomain_과 다르다.
    bool isDomainPending_ = false;
    bool isFlat_ = false;
    // 마지막 Update 뒤로 흐른 시간(초)이다.
    double flatSeconds_ = 0.0;
    // 메시가 보이는 상태로 놓였는가다.
    bool isMeshPlaced_ = true;
    SharedPtr<MaterialFlatAccess> materials_{};
    SharedPtr<MaterialFlatPreview> flat_{};
    // ReadDocument가 본 문서 revision이다.
    uint64 seenRevision_ = 0;
    // 고른 슬롯의 비트 묶음이다(MaterialEditorSettings::previewSlots).
    uint64 slots_ = 1;
    // 값을 정한 슬롯 수다.
    usize filledSlots_ = 0;
    bool meshMissing_ = false;
    // 메시를 갱신하지 못한 까닭을 한 번만 남긴다.
    bool meshUpdateFailed_ = false;
    // 놓으려고 한 메시의 종류다(놓지 못해도 적는다 — 프레임마다 다시 하지 않는다).
    EditorPreviewMeshKind shownKind_ = EditorPreviewMeshKind::Static;
    // 미리보기 에셋에 넘긴 메시다(머티리얼이 선언한 정적 메시 입력으로 그려지면 null).
    AssetId shownOn_{};
    // 그 메시의 셰이더를 더한 미리보기 에셋이 아직 화면에 오지 않았다.
    bool isAdapting_ = false;
    // 머티리얼 대신 보이는 노드다(없으면 0).
    Guid viewedNode_{};
    // 바뀐 노드의 모습이 아직 화면에 오지 않았다.
    bool isSwitchingNode_ = false;
    // 메시가 보이고 로드가 끝났는데 머티리얼이 렌더 캐시에 없는 프레임 수다.
    uint32 unknownFrames_ = 0;
    MaterialPreviewProblem problem_ = MaterialPreviewProblem::None;
    // 지금 그림이 마지막 변경이 아닌 까닭이다.
    MaterialPreviewNotice notice_ = MaterialPreviewNotice::None;
};

} // namespace rocks::editor
