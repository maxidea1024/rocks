#pragma once

#include <Ai/Blackboard/BlackboardKeyType.h>
#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// blackboard 에셋의 key 항목이다(UE FBlackboardEntry — Docs/Design/AiRuntime 2.3절).
// instanceSynced key는 같은 에셋을 쓰는 모든 blackboard component가 값을 나눈다.
ROCKS_STRUCT()
struct ROCKS_AI_API BlackboardEntry {
    ROCKS_GENERATED_BODY()

    explicit BlackboardEntry(Allocator& allocator) noexcept
        : keyType(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          entryDescription(allocator)
#endif
    {
    }

    // other를 복사한다. 실패(OutOfMemory)면 이것은 그대로다.
    Result<void> TryCopyFrom(const BlackboardEntry& other) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Blackboard") Name entryName;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeyType keyType;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") bool instanceSynced = false;

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Blackboard") String entryDescription;
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Blackboard") Name entryCategory;
#endif
};

} // namespace rocks
