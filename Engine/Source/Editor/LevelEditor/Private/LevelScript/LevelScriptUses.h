#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 레벨 스크립트가 Actor를 가리키는 자리 하나다.
struct LevelScriptUse {
    explicit LevelScriptUse(Allocator& allocator) noexcept
        : field(allocator), steps(allocator), keys(allocator), keyBytes(allocator) {
    }

    // 자리까지의 경로다. 이 값이 바뀌지 않는 동안 유효하다.
    PropertyPath Path() const noexcept {
        return PropertyPath{steps.View(), keys.View()};
    }

    // 자리를 가진 객체다(레벨 스크립트나 그 아래 객체).
    ObjectHandle object{};
    // 가리키는 Actor다.
    ObjectHandle actor{};
    // 맨 위 필드의 이름이다.
    String field;
    // 저장되는 참조(SoftEntityId)인지다. 이런 값은 Actor를 지워도 남아 레벨의 저장을 막는다.
    // 거짓이면 객체 참조이고 Actor를 지우면 저절로 빈다.
    bool isSaved = false;
    // 아래 셋은 isSaved일 때만 채운다. keys의 byte는 keyBytes에 있다.
    Array<PathStep> steps;
    Array<PathKey> keys;
    Array<uint8> keyBytes;
};

// level의 레벨 스크립트와 그 아래 객체의 저장되는 값에서, actors나 그 아래 객체를 가리키는 자리를
// 찾는다(Docs/Design/LevelScript 11.10절 "지우기 경고"). 배열·Map·struct 안의 값도 찾는다. 레벨
// 스크립트가 없으면 비어 있다. 저장되지 않는 객체와 파괴 대기 객체는 보지 않는다. 읽지 못한 값이
// 있으면 그 값만 빼고 isComplete가 거짓이다(까닭은 Warning으로 남긴다). 오류: 할당 실패(out은 비어
// 있다).
//
// 사용 예:
//   Array<LevelScriptUse> uses(allocator);
//   bool isComplete = true;
//   auto found = FindLevelScriptUses(world, level, selected, uses, isComplete);
//   if (found && (!uses.IsEmpty() || !isComplete)) { /* 지워도 되는지 묻는다 */ }
Result<void> FindLevelScriptUses(World& world, ObjectHandle level, Span<const ObjectHandle> actors,
                                 Array<LevelScriptUse>& out, bool& isComplete) noexcept;

} // namespace rocks::editor
