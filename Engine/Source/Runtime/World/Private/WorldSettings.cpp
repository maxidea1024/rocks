#include <Base/Compiler.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

// Actor label 필드의 FieldId다(처음 부를 때 한 번 찾는다 — 생성 스키마는 정적 수명).
Guid FindLabelFieldId() noexcept {
    for (const FieldSchema& schema : GeneratedType<Actor>::Schema().fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == Actor::LabelFieldName) {
            return schema.id;
        }
    }

    return Guid{};
}

} // namespace

bool WorldSettings::CanEdit(const EditQuery& query) const noexcept {
    // 사용자·도구 편집만 잠근다(undo·복사는 UE도 CanEditChange를 거치지 않는다).
    if (query.origin != EditOrigin::User && query.origin != EditOrigin::Tool) {
        return true;
    }

    static const Guid labelField = FindLabelFieldId();
    return labelField == Guid{} || query.memberField != labelField;
}
#endif

} // namespace rocks
