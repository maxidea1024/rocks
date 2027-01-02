#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <ReflectionTestFixtures/InterfaceFixture.h>

namespace rocks::reflection_fixture {

// 편집 메타데이터 지정자 fixture다(Docs/Design/EditorMetadata 2장 CU1b —
// EditorMetaRegistrationTests). 생성 코드가 지정자마다 편집 블록을 맞게 내는지(노출·편집
// 위치·도움말·범주·숫자 범위와 Float32 반올림· 끝 빼기·단위·표시 플래그·배열 제목·표시 순서) 실행
// 중에 본다.
// 편집 조건 fixture의 enum이다(EditorMetadata 3장 CU1c1 — enum 비교·Flags 비트 시험).
ROCKS_ENUM(DisplayName = "Editor Meta Mode", Help = "How fast the fixture runs.")
enum class EditorMetaMode : uint8 {
    Off = 0,
    Fast = 1,
    Slow = 2,
    // 숫자로 시작하는 열거자 도구 이름도 식에서 쓴다(EditorMetadata 3.6절).
    Double ROCKS_ENUMERATOR(Name = "2x") = 3,
};

ROCKS_ENUM(Flags)
enum class EditorMetaFeatures : uint32 {
    None = 0,
    Shadows = 1,
    Fog = 2,
};

ROCKS_STRUCT(DisplayName = "Editor Meta Entry", Category = "Fixtures")
struct EditorMetaEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, EditScope = "Instance", Min = 0) int32 rank = 0;
    ROCKS_PROPERTY(Edit) int32 weight = 1;
};

// 타입 편집 메타(EditorMetadata 2.9절 — CU1d): 표시 문자열과 범주 목록. EditorMetaChild가 목록을
// 병합한다(UHT 규칙).
ROCKS_CLASS(DisplayName = "Editor Meta Holder", Category = "Fixtures|Editor",
            Help = "Holds every editor specifier.", HideCategories = "Hidden;Base|Inner",
            AutoExpandCategories = "Tuning", AutoCollapseCategories = "Lists",
            PrioritizeCategories = "Tuning", HiddenInPicker, CollapseCategories)
class EditorMetaHolder : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMetaHolder(Allocator& allocator) noexcept
        : note(allocator), entries(allocator), preset(allocator), allocator_(&allocator) {
    }

    // preset의 후보 목록이다(Options): Low·High, delay가 100보다 크면 Ultra도(CallEditOptions
    // 교집합 시험).
    ROCKS_FUNCTION(Pure) Array<String> PresetOptions() const noexcept {
        Array<String> options(*allocator_);
        const char* names[] = {"Low", "High", "Ultra"};
        const usize count = delay > 100 ? 3 : 2;
        for (usize index = 0; index < count; ++index) {
            String option(*allocator_);
            if (!option.TryAssign(StringView(names[index])) || !options.TryPushBack(Move(option))) {
                break;
            }
        }

        return options;
    }

    // 편집 조건이 부르는 함수다(EnableIf·ShowIf — 멤버 Function()·static Type::Function()).
    ROCKS_FUNCTION(Pure) bool IsTunable() const noexcept {
        return delay > 0;
    }

    ROCKS_FUNCTION(Pure) static bool AlwaysShown() noexcept {
        return true;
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
                   AllowedTypes = "rocks::reflection_fixture::EditorMetaHolder", NoClear, Instanced)
    ObjectRef<Object> link;
    ROCKS_PROPERTY(Edit, Category = "Refs", AllowAbstract,
                   MustImplement = "rocks::reflection_fixture::IFixtureMarked")
    ClassRef<EditorMetaHolder> kind;
    ROCKS_PROPERTY(Edit, Category = "Text", Options = "PresetOptions") String preset;
    // 편집 조건(EditorMetadata 3장): 인라인 토글 bool과 그것 하나만 읽는 EnableIf, enum·Flags·숫자·
    // 참조·함수 연산을 모두 쓰는 식, bool == false와 NoInlineToggle.
    ROCKS_PROPERTY(Edit, Category = "Conditions", InlineToggle) bool useLimit = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "useLimit") int32 limit = 10;
    ROCKS_PROPERTY(Edit, Category = "Conditions") EditorMetaMode mode = EditorMetaMode::Off;
    ROCKS_PROPERTY(Edit, Category = "Conditions")
    EditorMetaFeatures features = EditorMetaFeatures::None;
    ROCKS_PROPERTY(Edit, Category = "Conditions",
                   EnableIf = "mode == EditorMetaMode::Fast && features & "
                              "rocks::reflection_fixture::EditorMetaFeatures::Fog",
                   ShowIf = "ratio > 0.1 || limit >= -2 || bytes != 7 || link == null || "
                            "IsTunable() || "
                            "rocks::reflection_fixture::EditorMetaHolder::AlwaysShown()")
    float strength = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions") bool advancedMode = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", ShowIf = "mode == EditorMetaMode::2x")
    int32 boost = 0;
    ROCKS_PROPERTY(Edit, Category = "Refs") WeakObjectRef<Object> watch;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "advancedMode == false",
                   NoInlineToggle)
    int32 fallback = 0;
    // 필드별 enum 거름(EditorMetadata 2.11절): 열거자 도구 이름(숫자로 시작하는 2x 포함)과
    // Optional 값 대상.
    ROCKS_PROPERTY(Edit, Category = "Conditions", AllowedValues = "Fast,2x")
    EditorMetaMode pace = EditorMetaMode::Fast;
    ROCKS_PROPERTY(Edit, Category = "Conditions", ExcludedValues = "Off")
    Optional<EditorMetaMode> fallbackPace;

private:
    ROCKS_NATIVE() Allocator* allocator_;
};

// 부모 목록을 병합하는 파생 클래스다: 숨긴 부모 경로 아래 범주를 다시 보이고(Base|Inner|Leaf),
// 숨김 항목을 보이고(Hidden), 부모가 펼친 범주를 접는다(Tuning). 우선 범주는 물려받는다.
ROCKS_CLASS(ShowCategories = "Base|Inner|Leaf;Hidden", AutoCollapseCategories = "Tuning")
class EditorMetaChild : public EditorMetaHolder {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMetaChild(Allocator& allocator) noexcept : EditorMetaHolder(allocator) {
    }
};

// 하위 클래스 필드 숨김·여러 줄(EditorMetadata 2.12절): 기반 필드 둘(offset·bytes)을 숨기고 기반
// 문자열(preset)을 여러 줄로 편집한다.
ROCKS_CLASS(HideFields = "offset;bytes", MultiLineFields = "preset")
class EditorMetaHiding : public EditorMetaHolder {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMetaHiding(Allocator& allocator) noexcept
        : EditorMetaHolder(allocator), caption(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Text") String caption;
};

// 병합(2.12절 5): 부모가 숨긴 offset을 다시 보이고 부모 필드 caption을 숨긴다. 숨김 순서는 부모
// 남은 것(bytes) 뒤 자기 것(caption)이고 여러 줄(preset)은 물려받는다.
ROCKS_CLASS(ShowFields = "offset", HideFields = "caption")
class EditorMetaShowing : public EditorMetaHiding {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMetaShowing(Allocator& allocator) noexcept : EditorMetaHiding(allocator) {
    }
};

// CheckEditDefaults 시험용(EditorMetadata 4.4절 — CU1e1): 기본값이 일부러 강제 범위 밖이다. 범위 안
// 필드(fine)·숫자 struct 바깥 범위(entry — weight 1 > Max 0)·ReadOnly 필드(locked)·끝 빼기(scale)를
// 섞는다.
ROCKS_CLASS()
class EditorMetaOutOfRange : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EditorMetaOutOfRange(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Edit, Category = "Tuning", Min = 0, Max = 10) int32 count = 50;
    ROCKS_PROPERTY(Edit, Category = "Tuning", Min = 0, Max = 10) int32 fine = 5;
    ROCKS_PROPERTY(Edit, Category = "Tuning", Min = 0, ExclusiveMin) float scale = 0.0f;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Tuning", Max = 5) int32 locked = 9;
    ROCKS_PROPERTY(Edit, Category = "Tuning", Max = 0) EditorMetaEntry entry;
    // 위반이 아닌 것: unset Optional(값 없음), Transient(기본값 레코드에 없음 — 검사 기준 없음).
    ROCKS_PROPERTY(Edit, Category = "Tuning", Min = 1) Optional<float> maybe;
    ROCKS_PROPERTY(Transient, Edit, Category = "Tuning", Max = 1) int32 cache = 7;
};

// struct 기본 생성 값이 자기 범위 밖이다(CheckEditDefaults struct 경로).
ROCKS_STRUCT()
struct EditorMetaOutOfRangeEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Max = 1) int32 level = 3;
    ROCKS_PROPERTY(Edit, Max = 1) int32 ok = 1;
};

// Registry 컨테이너(links)를 담아 경로의 시작 위치가 될 수 없는 struct다(CheckEditDefaults가 값
// 자리로 읽는다 — CompositeFontDesc와 같은 모양). level과 안쪽 struct의 level이 범위 밖이다.
ROCKS_STRUCT()
struct EditorMetaReferenceEntry {
    ROCKS_GENERATED_BODY()

    explicit EditorMetaReferenceEntry(Allocator& allocator) noexcept : links(allocator) {
    }

    ROCKS_PROPERTY(Edit, Max = 1) int32 level = 3;
    ROCKS_PROPERTY(Edit, Min = 0, ExclusiveMin) float scale = 1.0f;
    ROCKS_PROPERTY(Edit) EditorMetaOutOfRangeEntry entry;
    ROCKS_PROPERTY(Edit) ObjectRefArray<EditorMetaOutOfRange> links;
};

} // namespace rocks::reflection_fixture
