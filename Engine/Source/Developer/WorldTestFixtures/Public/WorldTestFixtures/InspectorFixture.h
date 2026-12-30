#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/StructRefArray.h>
#include <World/Actor.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// Inspector 행 생성 시험의 struct 멤버 fixture다(Docs/Design/RocksStrata 29.5절): 노출 멤버 둘,
// 노출 없는 멤버, DisplayOnly 멤버, DisplayAfter로 앞당긴 멤버.
ROCKS_STRUCT()
struct InspectorProbeRange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, DisplayAfter = "low") int32 step = 1;
    ROCKS_PROPERTY(Edit) int32 low = 0;
    ROCKS_PROPERTY(Edit) int32 high = 10;
    ROCKS_PROPERTY() int32 internal = 0;
    ROCKS_PROPERTY(DisplayOnly) float ratio = 0.5f;
};

// FlattenStruct 시험 struct다(멤버가 바깥 마디 없이 범주에 놓인다).
ROCKS_STRUCT()
struct InspectorProbeTint {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) float red = 1.0f;
    ROCKS_PROPERTY(Edit) float green = 1.0f;
};

// enum 값 칸 fixture다(29.5절 — 표시 이름 있는 열거자, 숨김 열거자는 콤보에 없다). 숨김 뒤의
// 열거자(Pause)는 선택지 번호와 열거자 번호가 다른 경우다(Docs/Design/Localization LZ5a3b2).
ROCKS_ENUM()
enum class InspectorProbeMode : uint8 {
    Idle = 0,
    Run ROCKS_ENUMERATOR(DisplayName = "Running", Help = "The probe runs.") = 1,
    Debug ROCKS_ENUMERATOR(Hidden) = 2,
    Pause ROCKS_ENUMERATOR(DisplayName = "Paused") = 3,
};

// Inspector 행 생성 fixture다(29.5절): 범주·묶음(Behavior|Limits)·PrioritizeCategories(Behavior가
// 먼저)·HideCategories(Internal)·고급·DisplayOnly·setter 없는 ReadOnly·DisplayAfter·struct
// 펼침·FlattenStruct·범주 없는 필드(타입 표시 이름 범주)·노출 없는 필드·컨테이너(ST6b3 전에는 행
// 없음). 파생 시험을 위해 final이 아니다(InspectorProbeChildComponent).
ROCKS_CLASS(PrioritizeCategories = "Behavior", HideCategories = "Internal")
class InspectorProbeComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), note(allocator), values(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rendering") float brightness = 1.0f;
    ROCKS_PROPERTY(DisplayOnly, Category = "Rendering") int32 drawCount = 0;
    ROCKS_PROPERTY(Edit, Category = "Rendering", FlattenStruct) InspectorProbeTint tint;
    ROCKS_PROPERTY(Edit, Category = "Behavior", DisplayAfter = "speed") int32 acceleration = 2;
    ROCKS_PROPERTY(Edit, Category = "Behavior", Help = "Units per second.") int32 speed = 3;
    ROCKS_PROPERTY(Edit, Category = "Behavior", Advanced) bool verbose = false;
    ROCKS_PROPERTY(ReadOnly, Edit, Category = "Behavior") int32 fixedLimit = 4;
    ROCKS_PROPERTY(Edit, Category = "Behavior|Limits") InspectorProbeRange range;
    ROCKS_PROPERTY(Edit, Category = "Internal") int32 secret = 0;
    ROCKS_PROPERTY(Edit) String note;
    ROCKS_PROPERTY(Edit) Name tag;
    ROCKS_PROPERTY(Edit, Category = "Behavior", Help = "Values to keep.") Array<int32> values;
    ROCKS_PROPERTY(Edit, Category = "Behavior") InspectorProbeMode mode = InspectorProbeMode::Idle;
    ROCKS_PROPERTY() int32 notShown = 0;
};

// 파생 대상 fixture다(부모·자식 대상의 기준 타입은 부모 — 자식 필드 extra는 보이지 않는다).
ROCKS_CLASS()
class InspectorProbeChildComponent final : public InspectorProbeComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorProbeChildComponent(Allocator& allocator) noexcept
        : InspectorProbeComponent(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Child") int32 extra = 0;
};

// 내놓지 않은 struct 멤버의 편집 시험 struct다(Docs/Design/RocksStrata 29장 ST6d23): 행으로 보이는
// 멤버 하나, 값 칸이 직접 고치는 멤버, 형식이 다른 멤버, 강한 참조(StructRefArray 원소가 되는 참조
// struct).
ROCKS_STRUCT()
struct InspectorProbeHolder {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 weight = 1;
    ROCKS_PROPERTY() InspectorProbeRange stored;
    ROCKS_PROPERTY() int32 count = 0;
    ROCKS_PROPERTY() ObjectRef<Actor> link;
};

// 위 struct를 쓰는 자리 셋이다: 필드, 배열 원소, 고칠 수 없는 필드.
ROCKS_CLASS()
class InspectorHolderComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorHolderComponent(Allocator& allocator) noexcept
        : Component(allocator), holders(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Holder") InspectorProbeHolder holder;
    ROCKS_PROPERTY(Edit, Category = "Holder") StructRefArray<InspectorProbeHolder> holders;
    ROCKS_PROPERTY(DisplayOnly, Category = "Holder") InspectorProbeHolder fixedHolder;
    ROCKS_PROPERTY(Edit, Category = "Holder") int32 other = 0;
};

// 부모 필드를 숨기는 클래스다(EditorMetadata 2.12절 — 값 하나, struct 통째, FlattenStruct).
ROCKS_CLASS(HideFields = "speed;range;tint")
class InspectorProbeHidingComponent final : public InspectorProbeComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorProbeHidingComponent(Allocator& allocator) noexcept
        : InspectorProbeComponent(allocator) {
    }
};

} // namespace rocks::world_fixture
