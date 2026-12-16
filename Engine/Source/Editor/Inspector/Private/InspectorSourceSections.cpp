#include "InspectorFieldLookup.h"
#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/RuntimeTypeOps.h>

// 원본의 객체 구획 몫이다(Docs/Design/RocksStrata 29장 ST6d 세부 3 — UE IDetailLayoutBuilder에 다른
// 객체의 사용자 정의 행을 넣기): 배치가 기록한 구획을 대상 묶음으로 확인하고, 구획 행 Transaction
// 제목("Set·Reset·Paste {행 이름}")을 만든다.
namespace rocks::editor {

namespace {

// 구획 행 하나의 짓는 쪽 범위다(행 배열이 다 자란 뒤 Span으로 바꾼다).
struct SectionRowRange {
    usize start = 0;
    usize count = 0;
};

// 구획 필드가 될 수 있는지다(노출된 struct 필드).
bool IsSectionField(const FieldSchema& field) noexcept {
    return field.kind != FieldKind::Event && field.editor != nullptr &&
           field.editor->exposure != EditExposure::None && field.value.kind == ValueKind::Struct;
}

} // namespace

Result<void> InspectorSource::ResolveSections(const InspectorLayoutBuilder& layout,
                                              Array<InspectorBuildSection>& sections,
                                              Array<InspectorBuildSectionRow>& rows) noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    Array<SectionRowRange> ranges(allocator_);
    for (const InspectorLayoutBuilder::Section& recorded : layout.Sections()) {
        // 객체 거르기는 대상 거르기와 같다(중복·문서 밖·타입을 읽지 못함은 뺀다 — Warning).
        TargetGroup group{.objects = Array<ObjectHandle>(allocator_), .type = TypeLease{}};
        HashSet<ObjectHandle> seen(allocator_);
        bool commonBase = true;
        uint32 skipped = 0;
        for (const ObjectHandle object : recorded.objects) {
            auto added = seen.Add(object);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                continue;
            }

            if (!document_->Contains(object)) {
                ++skipped;
                continue;
            }

            auto type = registry.AcquireType(access, object);
            if (!type) {
                ++skipped;
                continue;
            }

            if (auto pushed = group.objects.TryPushBack(object); !pushed) {
                return pushed;
            }

            if (!group.type.IsValid()) {
                if (commonBase) {
                    group.type = Move(type.Value());
                }

                continue;
            }

            auto widened = WidenBase(group.type, type.Value());
            if (!widened) {
                return Result<void>::Failure(widened.Error());
            }

            commonBase = widened.Value();
        }

        if (skipped != 0) {
            Log::Warning(LogInspector,
                         "The Inspector skipped {Count} objects of the {Category} section that its "
                         "document does not hold or whose type could not be read",
                         skipped, recorded.category.View());
        }

        if (group.objects.IsEmpty() || !group.type.IsValid()) {
            Log::Warning(LogInspector,
                         "The Inspector shows no {Category} section ({Field}): no objects with a "
                         "common type",
                         recorded.category.View(), recorded.field.View());
            continue;
        }

        const TypeSchema& schema = group.type.Schema();
        const usize field = FindFieldByToolName(schema, recorded.field.View());
        if (field == TypeLease::NoField || !IsSectionField(schema.fields[field])) {
            Log::Warning(LogInspector,
                         "The Inspector shows no {Category} section: {Type} has no shown struct "
                         "field {Field}",
                         recorded.category.View(), group.type.Name(), recorded.field.View());
            continue;
        }

        const StructView fieldStruct = group.type.FieldStruct(field);
        if (fieldStruct.IsEmpty()) {
            Log::Warning(LogInspector,
                         "The Inspector shows no {Category} section: the struct of {Field} is not "
                         "available",
                         recorded.category.View(), recorded.field.View());
            continue;
        }

        const usize start = rows.Size();
        for (const InspectorLayoutBuilder::SectionRow& row : recorded.rows) {
            const usize member = FindFieldByToolName(fieldStruct.Schema(), row.member.View());
            if (member == TypeLease::NoField) {
                Log::Warning(LogInspector,
                             "The Inspector shows no {Row} row in the {Category} section: {Field} "
                             "has no member {Member}",
                             row.name.Source(), recorded.category.View(), recorded.field.View(),
                             row.member.View());
                continue;
            }

            // 행 이름은 Loc Text이고(표시 — Docs/Design/Localization 6.2절 LZ5a3b1) 원문은 묶음
            // 찾기·Transaction 제목이 쓴다(정적 저장소라 view가 남는다).
            if (auto pushed =
                    rows.TryPushBack(InspectorBuildSectionRow{.member = static_cast<uint32>(member),
                                                              .name = row.name.Source(),
                                                              .text = Text(row.name),
                                                              .keepsRatio = row.keepsRatio});
                !pushed) {
                return pushed;
            }
        }

        if (rows.Size() == start) {
            continue;
        }

        const RuntimeFieldOps* ops = group.type.FieldOps(field);
        const bool topSetter = ops != nullptr && ops->setter != nullptr;
        if (auto kept = groups_.TryPushBack(Move(group)); !kept) {
            return kept;
        }

        // 스키마·struct 보기는 묶음 lease(groups_ 안 — 옮겨도 같은 스키마)가 지킨다.
        const TypeLease& kept = groups_.Last().type;
        if (auto pushed = sections.TryPushBack(
                InspectorBuildSection{.category = recorded.category.View(),
                                      .group = static_cast<uint32>(groups_.Size()),
                                      .field = &kept.Schema().fields[field],
                                      .fieldStruct = kept.FieldStruct(field),
                                      .topSetter = topSetter,
                                      .rows = {}});
            !pushed) {
            return pushed;
        }

        if (auto pushed =
                ranges.TryPushBack(SectionRowRange{.start = start, .count = rows.Size() - start});
            !pushed) {
            return pushed;
        }
    }

    // 행 배열이 다 자란 뒤 구획마다 범위를 Span으로 둔다.
    for (usize index = 0; index < sections.Size(); ++index) {
        sections[index].rows = Span<const InspectorBuildSectionRow>(
            rows.Data() + ranges[index].start, ranges[index].count);
    }

    return Result<void>::Success();
}

StringView InspectorSource::SectionName(const InspectorNode& node) const noexcept {
    for (const InspectorNode* current = &node; current != nullptr;
         current = current->parent != InspectorNoNode ? &table_.nodes[current->parent] : nullptr) {
        if (current->sectionRow) {
            return current->displayName.View();
        }

        if (current->group == 0) {
            return {};
        }
    }

    return {};
}

Result<bool> InspectorSource::SectionTitle(const InspectorNode& node, StringView prefix,
                                           String& out) const noexcept {
    const StringView name = SectionName(node);
    if (name.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto titled = out.TryAssign(prefix);
    if (titled) {
        titled = out.TryAppend(name);
    }

    return titled ? Result<bool>::Success(true) : Result<bool>::Failure(titled.Error());
}

} // namespace rocks::editor
