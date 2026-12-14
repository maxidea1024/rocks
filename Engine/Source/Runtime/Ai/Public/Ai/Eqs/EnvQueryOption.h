#pragma once

#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 질의 option 하나다(UE UEnvQueryOption — Docs/Design/AiRuntime 11.6절). 생성기가 item을 만들고
// 시험이 에셋 순서대로(자동 정렬이 켜져 있으면 template이 정렬한 순서로) 거르고 점수를 매긴다.
// 유효 item이 없으면 다음 option을 돈다.
//
// 사용 예:
//   const TypeId type = TypeIdOf<EnvQueryOption>();
//   auto option = registry.NewObject<EnvQueryOption>(access, type, query, "");
//   // 쓰기 Borrow 안에서 registry.SetReference(access, option, data.generator, grid).
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryOption final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryOption(Allocator& allocator) noexcept : tests(allocator) {
    }

    // item 생성기다(UE Generator — 비면 그 option은 만들기가 뺀다).
    ROCKS_PROPERTY(Edit, Category = "Option") ObjectRef<EnvQueryGenerator> generator;
    // 시험이다(UE Tests — 에셋 순서가 시험 순서).
    ROCKS_PROPERTY(Edit, Category = "Option") ObjectRefArray<EnvQueryTest> tests;
};

} // namespace rocks
