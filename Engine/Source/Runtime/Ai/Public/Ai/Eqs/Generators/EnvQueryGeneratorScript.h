#pragma once

#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Ai/Eqs/Generators/EnvQueryScriptItemType.h>
#include <Ai/Eqs/Script/EnvQueryScriptGenerator.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>

namespace rocks {

// Sparks 클래스가 item을 만드는 생성기다(UE 질의의 BP 생성기 노드 — Docs/Design/AiRuntime 14.15절).
// 에셋은 클래스와 설정만 갖고, 스크립트 객체는 질의를 처음 돌릴 때 EnvQueryManager가 만든다.
// 클래스는 template 때 해석하지 않는다(AID90).
//
// 사용 예:
//   node.scriptClass = ClassRef<EnvQueryScriptGenerator>(aboveClassId);   // Sparks 클래스 TypeId
//   node.generatedItemType = EnvQueryScriptItemType::Point;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorScript final : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorScript(Allocator& allocator) noexcept;

    // 오류(Error 로그 뒤): 클래스 null·기반 자신, 어긋난 context InvalidArgument, 할당 실패.
    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // item을 만드는 Sparks 클래스다.
    ROCKS_PROPERTY(Edit, Category = "Script", Help = "Sparks class that generates the items.")
    ClassRef<EnvQueryScriptGenerator> scriptClass;
    // 이 노드의 객체에만 주는 필드 값이다(BtTaskScriptNode::scriptValues와 같다).
    ROCKS_PROPERTY(Edit, Category = "Script",
                   Help = "Field values for this generator only. Names match the script fields.")
    PropertyBag scriptValues;
    // ContextLocations·ContextActors가 읽는 context다(UE Context, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context the script generates around.")
    Guid context;
    // 만드는 item의 종류다(UE GeneratedItemType).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Kind of the generated items.")
    EnvQueryScriptItemType generatedItemType = EnvQueryScriptItemType::Actor;
};

} // namespace rocks
