#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectTagFilteringPolicy.h>
#include <SmartObjects/SmartObjectTagMergingPolicy.h>

namespace rocks {

class World;

// Smart Object 프로젝트 설정이다(설정 branch Engine, 섹션 SmartObjects — UE USmartObjectSettings,
// Docs/Design/SmartObject 3.1절). 새 정의를 만드는 편집기가 읽는다. 실행 중에는 읽지 않는다.
//
// 사용 예:
//   if (const SmartObjectSettings* settings = SmartObjectSettings::Find(world)) {
//       (void)InitializeNewSmartObjectDefinition(registry, access, definition, *settings);
//   }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "SmartObjects"), DisplayName = "Smart Objects")
struct SmartObjectSettings {
    ROCKS_GENERATED_BODY()

    // world 설정 문맥의 값이다. 문맥이 없거나 등록되지 않았으면 nullptr이다. 설정 문맥이 층을 다시
    // 게시할 때까지 유효하다.
    ROCKS_SMARTOBJECTS_API static const SmartObjectSettings* Find(const World& world) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Definition",
                   Help = "How new definitions combine the user tag filters of object and slot.")
    SmartObjectTagFilteringPolicy defaultUserTagsFilteringPolicy =
        SmartObjectTagFilteringPolicy::Override;
    ROCKS_PROPERTY(Edit, Category = "Definition",
                   Help = "How new definitions combine the activity tags of object and slot.")
    SmartObjectTagMergingPolicy defaultActivityTagsMergingPolicy =
        SmartObjectTagMergingPolicy::Override;
};

} // namespace rocks
