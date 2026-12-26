#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <WorldConditions/WorldConditionDataRef.h>

namespace rocks {

class TypeRegistry;
class WorldConditionSchema;

// 스키마의 문맥 data 서술을 옮긴 불변 사본이다(Docs/Design/SmartObject 2.2절). 같은 스키마로 만든
// 식들이 하나를 같이 쓰므로, 문맥 하나를 채워 그 식들을 모두 평가한다.
//
// 사용 예:
//   auto layout = WorldConditionContextLayout::Make(types, schema, "Bench", allocator);
//   if (!layout) { return layout.Error(); }
//
// 스레드: 불변이라 어느 스레드에서도 읽는다.
class ROCKS_WORLDCONDITIONS_API WorldConditionContextLayout {
public:
    explicit WorldConditionContextLayout(Allocator& allocator) noexcept
        : text_(allocator), entries_(allocator) {
    }

    WorldConditionContextLayout(const WorldConditionContextLayout&) = delete;
    WorldConditionContextLayout& operator=(const WorldConditionContextLayout&) = delete;

    // schema의 서술을 확인하고 옮긴다. owner는 로그에 쓰는 에셋 이름이다. 오류: 이름이 비었거나
    // 겹침, 등록되지 않은 형식이면 Error 뒤 InvalidArgument, 서술이
    // WorldConditionMaxContextData보다 많으면 Error 뒤 CapacityExceeded, 할당 실패.
    static Result<SharedPtr<const WorldConditionContextLayout>>
    Make(TypeRegistry& types, const WorldConditionSchema& schema, StringView owner,
         Allocator& allocator) noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

    StringView NameAt(usize index) const noexcept {
        const Entry& entry = entries_[index];
        return StringView(text_.Data() + entry.nameBegin, entry.nameSize);
    }

    TypeId TypeAt(usize index) const noexcept {
        return entries_[index].type;
    }

    // 그 data의 형식이 클래스인지다(아니면 struct).
    bool IsClassAt(usize index) const noexcept {
        return entries_[index].isClass;
    }

    // 이름이 name인 data의 번호다. 없으면 빈 번호다. 형식은 보지 않는다.
    WorldConditionDataRef Find(StringView name) const noexcept;

private:
    struct Entry {
        TypeId type;
        uint32 nameBegin = 0;
        uint32 nameSize = 0;
        WorldConditionContextType contextType = WorldConditionContextType::Dynamic;
        bool isClass = false;
    };

    String text_;
    Array<Entry> entries_;
};

} // namespace rocks
