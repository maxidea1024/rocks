#pragma once

#include <Ai/Eqs/AiDynamicParam.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Ai/Eqs/EqsDrawComponent.h>
#include <Ai/Eqs/EqsHighlightMode.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Gameplay/Character.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Object/SubobjectDefaultsContext.h>

namespace rocks {

// 레벨에 놓아 EQS 질의를 다듬는 Pawn이다(Docs/Design/AiRuntime 16장, UE AEQSTestingPawn). 게임을
// 시작하지 않아도 레벨 에디터에서 질의를 돌리고 결과를 그 자리에 그린다. 설정을 바꾸거나 옮기면
// 다시 돈다. 질의의 주인은 이 Pawn이고, 돌리는 것은 EqsTestSubsystem이다.
//
// 충돌하지 않고 떨어지지 않는다. 경로를 찾을 때의 agent 크기는 이동 component의
// navAgentProperties다.
//
// 사용 예:
//   auto pawn = world.SpawnActorDeferred<EqsTestPawn>(SpawnParams::At(transform));
//   (void)world.With<EqsTestPawn>(pawn.Value(), [&](EqsTestPawn& value) noexcept {
//       value.queryingMode = EnvQueryRunMode::SingleResult;
//       return value.queryTemplate.TryAssign(findCover, "");
//   });
//   (void)world.FinishSpawning(pawn.Value());
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_AI_API EqsTestPawn : public Character {
    ROCKS_GENERATED_BODY()

public:
    explicit EqsTestPawn(Allocator& allocator) noexcept;
    ~EqsTestPawn() noexcept override;

    // capsule의 충돌을 끄고 이동을 멈춰 둔다(UE 생성자).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    AssetId RootEditorSprite() const noexcept override;
#endif

    // 결과를 그리는 component다. 파괴되면 null이다.
    ObjectHandle DrawComponentHandle() const noexcept {
        return drawComponent.Handle();
    }

    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Query to run.")
    SoftObjectRef<EnvQuery> queryTemplate;
    // 질의가 요구하지 않는 이름은 무시한다. 여기에 없는 이름은 질의의 기본값으로 돈다.
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Values for the query parameters. A parameter that is not listed here "
                          "uses its default.")
    Array<AiDynamicParam> queryConfig;
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "How the query picks its result.")
    EnvQueryRunMode queryingMode = EnvQueryRunMode::AllMatching;
    ROCKS_PROPERTY(Edit, Category = "EQS", Min = 0, Units = "Milliseconds",
                   Help = "Time the query may use each frame. 0 runs the whole query at once.")
    float stepTimeLimitMs = 0.0f;
    // 0은 생성기, 그다음부터는 시험이다. 단계의 수보다 크면 마지막 단계다.
    ROCKS_PROPERTY(Edit, Category = "EQS", Min = -1,
                   Help = "Step to draw. 0 is the generator, and each test adds one. -1 draws the "
                          "last step.")
    int32 stepToDraw = -1;
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Which items are drawn at full size.")
    EqsHighlightMode highlightMode = EqsHighlightMode::All;
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Draw the score next to each item.")
    bool drawLabels = true;
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Draw items that a test filtered out.")
    bool drawFailedItems = true;
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Run the query again only after a move ends, not while dragging.")
    bool rerunOnlyOnFinishedMove = true;
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Run the query again whenever the editor selection changes, and draw it "
                          "even when this pawn is not selected.")
    bool rerunOnSelectionChange = false;
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Also run the query while the game is running.")
    bool runInGame = false;

protected:
    // World의 EqsTestSubsystem에 들고 난다(편집 World에서도 불린다).
    void OnFrameworkComponentsRegistered() noexcept final;
    void OnFrameworkComponentsUnregistering() noexcept final;

    ROCKS_PROPERTY(Subobject) ObjectRef<EqsDrawComponent> drawComponent;
};

} // namespace rocks
