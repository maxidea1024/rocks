#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/InterfaceFixture.h>

namespace rocks::reflection_fixture {

// 편집 메타데이터 지정자 fixture다(Docs/Design/EditorMetadata 2장 CU1b —
// EditorMetaRegistrationTests). 생성 코드가 지정자마다 편집 블록을 맞게 내는지(노출·편집
// 위치·도움말·범주·숫자 범위와 Float32 반올림· 끝 빼기·단위·표시 플래그·배열 제목·표시 순서) 실행
// 중에 본다.
ROCKS_STRUCT()
struct EditorMetaEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, EditScope = "Instance", Min = 0) int32 rank = 0;
    ROCKS_PROPERTY(Edit) int32 weight = 1;
};

ROCKS_CLASS()
class EditorMetaHolder : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMetaHolder(Allocator& allocator) noexcept
        : note(allocator), entries(allocator), preset(allocator), allocator_(&allocator) {
    }

    // preset의 후보 목록이다(Options — 비어 있다, 시험은 함수 ID만 본다).
    ROCKS_FUNCTION(Pure) Array<String> PresetOptions() const noexcept {
        return Array<String>(*allocator_);
    }

    ROCKS_PROPERTY(Edit, Category = "Tuning|Limits",
                   Help = "Seconds before respawn.\nZero disables.", Min = 0, Max = 600,
                   SliderMax = 120, Step = 5, Units = "Seconds")
    int32 delay = 30;
    ROCKS_PROPERTY(Edit, Category = "Tuning", Min = 0, Max = 0.1, ExclusiveMin, Advanced)
    float ratio = 0.05f;
    ROCKS_PROPERTY(Edit, Category = "Tuning|Limits", Min = -1.5, SliderExponent = 2,
                   DisplayAfter = "delay")
    double offset = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Text", MultiLine) String note;
    ROCKS_PROPERTY(Edit, Category = "Lists", ElementTitle = "Rank {rank}", FixedOrder, NoDuplicate)
    Array<EditorMetaEntry> entries;
    ROCKS_PROPERTY(DisplayOnly, Category = "Lists", Units = "Bytes", FixedUnits) uint32 bytes = 0;
    ROCKS_PROPERTY() int32 hidden = 0;
    ROCKS_PROPERTY(Edit, Category = "Refs",
                   AllowedTypes = "rocks::reflection_fixture::EditorMetaHolder", NoClear)
    ObjectRef<Object> link;
    ROCKS_PROPERTY(Edit, Category = "Refs", AllowAbstract,
                   MustImplement = "rocks::reflection_fixture::IFixtureMarked")
    ClassRef<EditorMetaHolder> kind;
    ROCKS_PROPERTY(Edit, Category = "Text", Options = "PresetOptions") String preset;

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

} // namespace rocks::reflection_fixture
