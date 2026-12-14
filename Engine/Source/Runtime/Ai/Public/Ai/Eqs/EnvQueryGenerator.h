#pragma once

#include <Ai/Eqs/EnvQueryNode.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

class EnvQueryBuildContext;
class EnvQueryRuntimeGenerator;

// 생성기 에셋 기반이다(UE UEnvQueryGenerator — Docs/Design/AiRuntime 11.6절). option 하나의 item을
// 만든다. 동작과 item 형식은 CreateRuntimeGenerator가 만든 실행 생성기가 가진다.
//
// 사용 예(새 생성기):
//   ROCKS_CLASS()
//   class MyRing final : public EnvQueryGenerator {
//       Result<UniquePtr<EnvQueryRuntimeGenerator>>
//       CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override {
//           return context.MakeGenerator<MyRingRuntime>(radius);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Generator") float radius = 300.0f;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_AI_API EnvQueryGenerator : public EnvQueryNode {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGenerator(Allocator& allocator) noexcept
        : EnvQueryNode(allocator), optionName(allocator) {
    }

    // 실행 생성기를 만든다(UE 생성기 복제 자리). context.MakeGenerator로 만들고, 기반 설정(option
    // 이름·시험 자동 정렬·정규화)은 만들기가 채운다. 오류: 설정 오류 InvalidArgument(원인 Error
    // 로그), 할당 실패.
    virtual Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept = 0;

    // option 이름이다(UE OptionName — 로그).
    ROCKS_PROPERTY(Edit, Category = "Option", Help = "Name of the option in logs.")
    String optionName;
    // 질의 전에 시험을 성능 순으로 정렬한다(UE bAutoSortTests, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Option",
                   Help = "Sort the tests for best performance before running the query.")
    bool autoSortTests = true;
    // 결과 점수 정규화다(UE EnvQueryResultNormalizationOption — Default는 AllMatching만).
    ROCKS_PROPERTY(Edit, Category = "Option",
                   Help = "Normalization of result scores. Default normalizes All Matching only.")
    EnvQueryResultNormalization normalization = EnvQueryResultNormalization::Default;
};

} // namespace rocks
