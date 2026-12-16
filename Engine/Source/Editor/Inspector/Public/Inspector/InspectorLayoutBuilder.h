#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorTargets.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// 클래스 배치 함수가 받는 작성기다(Docs/Design/RocksStrata 29장 STD112·ST6d 세부 2 — UE
// IDetailLayoutBuilder). 등록부는 InspectorClassLayout.h다.
namespace rocks::editor {

// 범주 정렬 우선순위다(UE ECategoryPriority와 같은 순서 — 앞이 먼저 보인다). 지정하지 않은 범주는
// Default다.
enum class InspectorCategoryPriority : uint8 {
    Variable,
    Transform,
    Important,
    TypeSpecific,
    Default,
    Uncommon
};

// 짓기 한 번에 배치 함수들이 남길 수 있는 기록 수 상한이다(넘으면 CapacityExceeded).
inline constexpr usize InspectorMaxLayoutEdits = 256;

// 짓기 한 번의 객체 구획 수·구획 하나의 행 수 상한이다(넘으면 CapacityExceeded — 29장 ST6d 세부
// 3).
inline constexpr usize InspectorMaxObjectSections = 8;
inline constexpr usize InspectorMaxSectionRows = 16;

// 객체 구획 행 하나다: 구획 필드(struct)의 멤버 도구 이름과 행 이름(UE FComponentTransformDetails의
// "Location" 같은 이름 — Transaction 제목 "Set {이름}"·"Reset {이름}"에도 쓴다). name은 코드
// 문구다(Loc — 필수, 기본값이 없다). keepsRatio는 비율 행이다(29장 ST6d2c2 — x·y·z 숫자 멤버
// struct면 값 칸이 배율 칸이고 이름 뒤에 잠금 버튼, InspectorUserSettings::preserveScaleRatio가
// 켜져 있으면 한 축 쓰기가 대상마다 다른 축을 비율로 맞춘다 — UE FComponentTransformDetails Scale
// 행).
struct InspectorSectionRow {
    StringView member{};
    TextLiteral name;
    bool keepsRatio = false;
};

// 객체 구획이다(29장 ST6d 세부 3 — UE IDetailLayoutBuilder 범주에 다른 객체의 사용자 정의 행을
// 넣기): objects(같은 문서의 객체 — 대상과 달라도 된다)의 field(struct 필드 도구 이름)에서 rows
// 멤버를 그 순서·이름으로 category(맨 위 범주 이름) 맨 위 행으로 넣는다. 행의 읽기·쓰기·명령·
// 기본값은 objects를 대상으로 한다.
struct InspectorObjectSection {
    StringView category{};
    Span<const ObjectHandle> objects{};
    StringView field{};
    Span<const InspectorSectionRow> rows{};
};

// 배치 함수가 받는 작성기다(짓기 동안만 산다 — 함수 밖에 두지 않는다). 기준 타입·대상을 읽고 범주
// 우선순위·숨김·표시 이름을 기록한다. 같은 범주에 우선순위를 여러 번 주면 마지막 것이고, 표시
// 이름은 비지 않은 이름을 준 마지막 기록이다(파생 배치가 부모 뒤에 불리므로 파생이 이긴다). 실패한
// 배치 함수의 기록은 모두 버린다. 소유 스레드 전용이다.
//
// 사용 예(배치 함수):
//   Result<void> LayoutLamp(InspectorLayoutBuilder& layout) noexcept {
//       if (auto edited = layout.EditCategory("Light", InspectorCategoryPriority::Important);
//           !edited) {
//           return edited;
//       }
//
//       return layout.HideField("debugColor");
//   }
class ROCKS_INSPECTOR_API InspectorLayoutBuilder {
public:
    InspectorLayoutBuilder(Allocator& allocator, const TypeLease& base,
                           Span<const ObjectHandle> targets, ObjectRegistry& registry,
                           const ObjectAccessContext& access) noexcept;

    InspectorLayoutBuilder(const InspectorLayoutBuilder&) = delete;
    InspectorLayoutBuilder& operator=(const InspectorLayoutBuilder&) = delete;

    // 맨 위 범주 name(범주 경로의 첫 이름 — "Behavior|Limits"면 "Behavior")의 우선순위를 정한다
    // (UE IDetailLayoutBuilder::EditCategory). displayName이 비지 않으면 그 범주 행 이름이다(UE
    // NewLocalizedDisplayName — 리플렉션 필드가 없는 레이아웃 범주는 CategoryText가 수집되지
    // 않으므로 Loc을 준다, Docs/Design/Localization 6.2절 LZ5a3d). 비우면 범주 메타데이터 Text다.
    // name은 식별자(범주 경로)다. 그 범주 행이 없으면 아무 일도 없다. 오류: 빈 이름
    // InvalidArgument, 기록 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예:
    //   layout.EditCategory("Transform", InspectorCategoryPriority::Transform,
    //                       Loc("Inspector.Category.Transform", "Transform"));
    Result<void> EditCategory(StringView name, InspectorCategoryPriority priority,
                              Text displayName = Text()) noexcept;
    // 맨 위 범주 name을 숨긴다(그 아래 묶음·필드 모두). 오류는 EditCategory와 같다.
    Result<void> HideCategory(StringView name) noexcept;
    // 기준 타입의 최상위 필드 하나(도구 이름 — FlattenStruct 필드면 올린 멤버 모두)를 숨긴다. 없는
    // 필드면 아무 일도 없다. 오류는 EditCategory와 같다.
    Result<void> HideField(StringView toolName) noexcept;
    // 기준 타입의 최상위 필드 하나와 그 아래 행(원소·Map 값·struct 멤버)의 ClassReference 후보를
    // base나 그 파생으로 더 좁힌다(UE IPropertyHandle::SetInstanceMetaData("MetaClass") — 필드 형을
    // 적은 모듈이 그 클래스를 모를 때). 필드 메타 거름·행 기대 형식에 더해지는 조건이고 지금 값
    // 표시·쓰기 검사는 바꾸지 않는다. 같은 필드에 여러 번이면 마지막 기록(파생 배치)이 이긴다. 없는
    // 필드면 아무 일도 없다(이름은 배치가 확인한다). 오류: 빈 이름·빈 base InvalidArgument, 기록
    // 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예(WorldSettings의 ClassRef<Actor> 필드를 GameDirector로):
    //   layout.RestrictFieldClass("directorOverride", GeneratedType<GameDirector>::Id());
    Result<void> RestrictFieldClass(StringView toolName, TypeId base) noexcept;
    // 객체 구획을 기록한다(복사한다 — 객체 거르기·필드 확인은 짓는 쪽이 하고 맞지 않으면 그
    // 구획·행을 짓지 않고 Warning이다). 오류: 빈 category·field·objects·rows·멤버 이름
    // InvalidArgument, objects가 InspectorMaxTargets 넘음·구획 수·행 수 상한 CapacityExceeded,
    // 할당 실패.
    Result<void> AddObjectSection(const InspectorObjectSection& section) noexcept;

    const TypeLease& BaseType() const noexcept {
        return base_;
    }

    Span<const ObjectHandle> Targets() const noexcept {
        return targets_;
    }

    ObjectRegistry& Registry() const noexcept {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 배치 함수의 임시 할당에 쓰는 allocator다(짓기 동안).
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 짓는 쪽 읽기다: 범주 우선순위(지정 없으면 Default), 숨긴 범주·필드인지.
    InspectorCategoryPriority PriorityOf(StringView category) const noexcept;
    // 비지 않은 표시 이름을 준 마지막 EditCategory의 Text다(없으면 null). 다음 기록·Rollback까지
    // 유효하다.
    const Text* CategoryDisplayNameOf(StringView category) const noexcept;
    bool IsCategoryHidden(StringView category) const noexcept;
    bool IsFieldHidden(StringView toolName) const noexcept;
    // RestrictFieldClass의 마지막 기록 base다(없으면 빈 TypeId).
    TypeId FieldClassOf(StringView toolName) const noexcept;

    // 기록한 구획 행·구획이다(짓는 쪽 읽기 — 기록 순서).
    struct SectionRow {
        String member;
        TextLiteral name;
        bool keepsRatio = false;
    };

    struct Section {
        String category;
        Array<ObjectHandle> objects;
        String field;
        Array<SectionRow> rows;
    };

    Span<const Section> Sections() const noexcept {
        return sections_.View();
    }

    // 지금까지의 기록 위치다. Rollback(mark)은 그 뒤 기록을 버린다(배치 함수 하나가 실패하면 그
    // 함수 기록만 버린다 — 범주·숨김·구획 모두).
    struct Marker {
        usize edits = 0;
        usize sections = 0;
    };

    Marker Mark() const noexcept {
        return Marker{.edits = edits_.Size(), .sections = sections_.Size()};
    }

    void Rollback(Marker mark) noexcept;

private:
    enum class EditKind : uint8 {
        Category,
        HiddenCategory,
        HiddenField,
        FieldClass
    };

    struct Edit {
        EditKind kind = EditKind::Category;
        InspectorCategoryPriority priority = InspectorCategoryPriority::Default;
        String name;
        // 범주 표시 이름이다(EditCategory만 — 비면 범주 메타데이터 Text).
        Text displayName{};
        // 좁힐 클래스다(RestrictFieldClass만).
        TypeId type{};
    };

    Result<void> Record(EditKind kind, StringView name, InspectorCategoryPriority priority,
                        Text displayName, TypeId type = {}) noexcept;

    Allocator& allocator_;
    const TypeLease& base_;
    Span<const ObjectHandle> targets_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Array<Edit> edits_;
    Array<Section> sections_;
};

} // namespace rocks::editor
