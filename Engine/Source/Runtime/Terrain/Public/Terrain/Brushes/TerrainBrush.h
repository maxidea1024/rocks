#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <Terrain/Brushes/TerrainBrushArea.h>
#include <Terrain/Brushes/TerrainBrushLayer.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

// GPU로 지형의 높이와 weight를 바꾸는 Actor의 기반이다(Docs/Design/Terrain 18장 — UE
// ALandscapeBlueprintBrushBase). 지형의 edit layer 하나에 붙는다. 에디터가 그 layer까지 병합한 값을
// render target으로 주고, brush가 다른 render target에 그린 것을 다시 읽어 그 위의 layer와
// 병합한다. 결과는 레벨에 저장되고 게임은 그것만 읽는다. 그래서 EditorOnly다.
//
// 에디터가 brush를 놓으면 지형과 layer가 저절로 정해진다. 코드에서 만들면 직접 붙인다. 지형을 다시
// 그리는 때는 brush의 필드나 자리가 바뀐 때, 아래 layer가 바뀐 때, RequestUpdate를 부른 때다.
//
// 사용 예(Sparks — 땅을 Strength cm만큼 올린다):
//   class RaiseBrush : TerrainBrush {
//       @edit var Strength: float = 500.0;
//       var Material: DynamicMaterial? = null;
//       var InputTarget: RenderTarget? = null;
//       var OutputTarget: RenderTarget? = null;
//
//       override fn ReceiveRenderLayer(layer: TerrainBrushLayer): Result<void> {
//           if (Material == null) {
//               Material = World.Rendering.CreateMaterial(Asset("/Game/Terrain/M_RaiseBrush"));
//           }
//           InputTarget = Input();
//           OutputTarget = Output();
//           Material?.SetRenderTarget("Input", InputTarget);
//           Material?.SetScalar("Strength", Strength);
//           OutputTarget?.Draw(Material);
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract, EditorOnly, ScriptExtensible, DisplayName = "Terrain Brush")
class ROCKS_TERRAIN_API TerrainBrush : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainBrush(Allocator& allocator) noexcept;

    // 선언 root의 기본값이다.
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // 지형의 어디를 편집하든 결과에 들어가므로 늘 로드한다(UE와 같다).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 terrain을 바꾸면 editLayer가 따라간다: 새 지형에 지금 layer가 있으면 그대로, 아니면
    // brush를 받는 첫 layer, 지형을 비우면 0이다.
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
    void AfterEdit(const EditChange& change) noexcept;

    // 지형도 함께 복제했으면 editLayer를 사본의 layer로 바꾼다(Docs/Design/Terrain 19.5절). 아니면
    // 원래 지형에 그대로 붙는다.
    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override;
#endif

    // --- 값 ---

    bool AffectsHeight() const noexcept {
        return affectHeight_;
    }

    bool AffectsWeights() const noexcept {
        return affectWeights_;
    }

    bool AffectsVisibility() const noexcept {
        return affectVisibility_;
    }

    // 바꾸는 종류가 하나라도 있는지다. 칠 layer를 하나도 고르지 않은 weight는 세지 않는다.
    bool AffectsAnything() const noexcept {
        return affectHeight_ || affectVisibility_ || (affectWeights_ && !affectedLayers_.IsEmpty());
    }

    // AffectsWeights일 때 바꾸는 칠 layer의 이름이다.
    Span<const String> AffectedLayers() const noexcept {
        return affectedLayers_.View();
    }

    bool UpdatesOnPropertyChange() const noexcept {
        return updateOnPropertyChange_;
    }

    bool IsBrushVisible() const noexcept {
        return isBrushVisible_;
    }

    // 붙은 지형의 주인 Actor다(비었으면 붙지 않았다).
    const SoftEntityId& TerrainRef() const noexcept {
        return terrain_;
    }

    // 붙은 edit layer의 GUID다(0이면 붙지 않았다).
    const Guid& EditLayer() const noexcept {
        return editLayer_;
    }

    // 같은 layer 안의 순서다. 큰 것이 뒤에 그린다. 같으면 BrushKey의 순서다.
    int32 Order() const noexcept {
        return order_;
    }

    // 놓을 때의 설정을 했는지다(18.9절). 복사본도 참이다.
    bool IsPlaced() const noexcept {
        return isPlaced_;
    }

    // 값 바꾸기다. 같은 값이면 아무 일도 하지 않는다. 오류: 필드 통지의 오류, 목록과 참조는 할당
    // 실패(값 그대로).
    Result<void> SetAffectsHeight(bool affects) noexcept;
    Result<void> SetAffectsWeights(bool affects) noexcept;
    Result<void> SetAffectsVisibility(bool affects) noexcept;
    Result<void> SetAffectedLayers(const Array<String>& layers) noexcept;
    Result<void> SetUpdatesOnPropertyChange(bool updates) noexcept;
    Result<void> SetBrushVisible(bool visible) noexcept;
    // terrain이 null이면 붙지 않은 것이 된다.
    Result<void> SetTerrain(const EntityRef& terrain) noexcept;
    Result<void> SetEditLayer(const Guid& layer) noexcept;
    Result<void> SetOrder(int32 order) noexcept;
    Result<void> MarkPlaced() noexcept;

    // 레벨 안에서 이 brush를 가리키는 키다. 저장하고 다시 열어도, 레벨을 레벨 인스턴스로 넣어도
    // 같다.
    Guid BrushKey() const noexcept;

    // 지형을 다시 그리게 한다. 필드가 아닌 것(다른 Actor의 자리, 머티리얼)이 바뀐 때 부른다. 다음
    // 프레임에 그린다. 게임에서는 아무 일도 하지 않는다.
    ROCKS_FUNCTION(ScriptCallable) void RequestUpdate() noexcept;

    // RequestUpdate를 부른 횟수다. 부르는 쪽이 앞의 값과 견준다.
    uint32 UpdateRequests() const noexcept {
        return updateRequests_;
    }

    // C++ 파생의 계산을 바꾸면 올린다. 레벨에 저장한 결과가 낡은 것이 된다. Sparks 파생은 코드의
    // 해시가 이 일을 한다.
    virtual uint32 CodeVersion() const noexcept {
        return 0;
    }

    // RenderLayer 안에서 받은 render target이다. 그 밖에서는 null이다. 입력은 그리지 않고 읽기만
    // 하고, 출력에는 이미 입력과 같은 값이 들어 있다. 높이는 지형 원점에서 잰 cm(R), weight와
    // 구멍은 0–1(R)이다.
    const RenderTargetRef& InputTarget() const noexcept {
        return inputTarget_;
    }

    const RenderTargetRef& OutputTarget() const noexcept {
        return outputTarget_;
    }

    // --- 에디터가 부르는 함수 ---
    // Sparks 재정의가 돌려면 부르는 쪽이 EditorScriptScope를 연다. 재정의의 fault는
    // DependencyFailed다. 까닭은 스크립트 쪽이 이미 로그에 남겼다.

    Result<void> CallPlaced() noexcept {
        return OnPlaced();
    }

    Result<void> CallInitialize(const TerrainBrushArea& area) noexcept {
        return Initialize(area);
    }

    // 부르는 동안만 input과 output이 InputTarget과 OutputTarget이다.
    Result<void> CallRenderLayer(const TerrainBrushLayer& layer, const RenderTargetRef& input,
                                 const RenderTargetRef& output) noexcept;

    Result<void> CallEditorTick(double seconds) noexcept {
        return EditorTick(seconds);
    }

    // --- Sparks가 재정의하는 함수(18.8절) ---

    // 처음 놓일 때 한 번 부른다. 무엇을 바꾸는 brush인지를 여기서 정한다(Sparks는 물려받은 필드의
    // 기본값을 바꾸지 못한다). 복사본과 redo로 되살린 brush에는 부르지 않는다. 자기 필드만
    // 바꾸고, 저장하지 않는 필드에 여기서 넣은 값에 기대지 않는다.
    //
    // 사용 예(Sparks — 칠 layer "Rock"만 바꾼다):
    //   override fn ReceivePlaced(): Result<void> {
    //       AffectHeight = false;
    //       AffectWeights = true;
    //       AffectedLayers = ["Rock"];
    //   }
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<void> ReceivePlaced() noexcept;
    // 지형의 자리나 크기가 바뀌면 그리기보다 먼저 부른다. 처음 그릴 때도 부른다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceiveInitialize(const TerrainBrushArea& area) noexcept;
    // 높이, 바꾸는 칠 layer마다의 weight, 구멍에 한 번씩 부른다. Output()에 그린다. 그리지 않으면
    // 그 값은 바뀌지 않는다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceiveRenderLayer(const TerrainBrushLayer& layer) noexcept;
    // 편집 화면을 그리는 프레임마다 부른다. 다른 Actor를 따라가는 brush가 자리를 견주고
    // RequestUpdate를 부르는 데 쓴다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceiveEditorTick(float seconds) noexcept;

protected:
    // --- C++ 재정의 ---
    // 기본 본문은 같은 뜻의 Sparks 함수가 재정의되었으면 그것을 부르고, 아니면 아무 일도 하지
    // 않는다.
    virtual Result<void> OnPlaced() noexcept;
    virtual Result<void> Initialize(const TerrainBrushArea& area) noexcept;
    // 재정의가 없으면 Unsupported다.
    virtual Result<void> RenderLayer(const TerrainBrushLayer& layer) noexcept;
    virtual Result<void> EditorTick(double seconds) noexcept;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;

    // 필드 setter의 Apply다. 붙은 곳을 다시 검사하게 한다. 다시 그릴지는 에디터가 값으로 정한다.
    void OnBrushValueAssigned() noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 지형 색인(TerrainWorldSubsystem::Brushes)에 들고 난다.
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;
#endif

private:
    // Sparks가 name을 재정의했는지다.
    bool HasScript(StringView name) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "affectHeight",
                   ScriptWritable, Edit, Category = "Settings", DisplayName = "Affect Height",
                   Help = "Whether the brush changes the height of the terrain.")
    bool affectHeight_ = true;
    ROCKS_SETTER(AssignAffectHeight, affectHeight_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "affectWeights",
                   ScriptWritable, Edit, Category = "Settings", DisplayName = "Affect Weights",
                   Help = "Whether the brush changes the weights of the paint layers in Affected "
                          "Layers.")
    bool affectWeights_ = false;
    ROCKS_SETTER(AssignAffectWeights, affectWeights_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "affectVisibility",
                   ScriptWritable, Edit, Category = "Settings", DisplayName = "Affect Visibility",
                   Help = "Whether the brush changes the holes of the terrain.")
    bool affectVisibility_ = false;
    ROCKS_SETTER(AssignAffectVisibility, affectVisibility_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "affectedLayers",
                   ScriptWritable, Edit, Category = "Settings", DisplayName = "Affected Layers",
                   Help = "Names of the paint layers the brush changes when Affect Weights is on.")
    Array<String> affectedLayers_;
    ROCKS_SETTER(AssignAffectedLayers, affectedLayers_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "updateOnPropertyChange", ScriptWritable, Edit,
                   Category = "Settings", DisplayName = "Update On Property Change",
                   Help = "Redraws the terrain when a value of the brush changes. When false, the "
                          "terrain is redrawn only after the brush moves, its settings here "
                          "change, or an update is requested.")
    bool updateOnPropertyChange_ = true;
    ROCKS_SETTER(AssignUpdateOnPropertyChange, updateOnPropertyChange_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "isBrushVisible", Edit,
                   Category = "Settings", DisplayName = "Brush Visible",
                   Help = "When false, the brush does not change the terrain.")
    bool isBrushVisible_ = true;
    ROCKS_SETTER(AssignIsBrushVisible, isBrushVisible_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "terrain", Edit,
                   AllowedTypes = "rocks::Terrain", Category = "Settings",
                   Help = "The terrain the brush changes.")
    SoftEntityId terrain_;
    ROCKS_SETTER(AssignTerrain, terrain_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "editLayer", Edit,
                   Category = "Settings", DisplayName = "Edit Layer",
                   Help = "The edit layer of the terrain the brush belongs to.")
    Guid editLayer_;
    ROCKS_SETTER(AssignEditLayer, editLayer_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBrushValueAssigned", Name = "order")
    int32 order_ = 0;
    ROCKS_SETTER(AssignOrder, order_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "isPlaced")
    bool isPlaced_ = false;
    ROCKS_SETTER(AssignIsPlaced, isPlaced_)

    ROCKS_NATIVE() RenderTargetRef inputTarget_ {};
    ROCKS_NATIVE() RenderTargetRef outputTarget_ {};
    ROCKS_NATIVE() uint32 updateRequests_ = 0;
};

} // namespace rocks
