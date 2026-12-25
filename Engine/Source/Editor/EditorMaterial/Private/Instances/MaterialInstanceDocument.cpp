#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceDocument.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialParameterObject.generated.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

MaterialInstanceDocument::MaterialInstanceDocument(Allocator& allocator, ObjectRegistry& objects,
                                                   const EditDocuments& documents,
                                                   DocumentId owner) noexcept
    : EditDocument(allocator, editing_), allocator_(allocator), objects_(objects),
      documents_(documents), owner_(owner), editing_(allocator, objects, objects.OwnerAccess()),
      rows_(allocator), objectsOfRows_(allocator) {
}

MaterialInstanceDocument::~MaterialInstanceDocument() {
    Stop();
    objectsOfRows_.Clear();
}

Result<void> MaterialInstanceDocument::Start() noexcept {
    RootRef<MaterialInstanceObject>* const roots[] = {&settings_, &inherited_, &stored_};
    for (RootRef<MaterialInstanceObject>* root : roots) {
        auto object = objects_.NewObject<MaterialInstanceObject>(
            objects_.OwnerAccess(), TypeIdOf<MaterialInstanceObject>());
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        *root = Move(object.Value());
    }

    if (!editing_.IsStarted()) {
        if (auto started = editing_.Start(); !started) {
            return started;
        }
    }

    return EditDocument::Start();
}

bool MaterialInstanceDocument::Contains(ObjectHandle object) const noexcept {
    return object == settings_.Handle() || FindRow(object) != IndexNone;
}

bool MaterialInstanceDocument::IsReadOnly() const noexcept {
    const EditDocument* owner = documents_.Find(owner_);
    return EditDocument::IsReadOnly() || owner == nullptr || owner->IsReadOnly();
}

usize MaterialInstanceDocument::FindRow(ObjectHandle object) const noexcept {
    for (usize index = 0; index < objectsOfRows_.Size(); ++index) {
        if (!object.IsNull() && objectsOfRows_[index].Handle() == object) {
            return index;
        }
    }

    return IndexNone;
}

Result<void> MaterialInstanceDocument::Replace(Array<MaterialInstanceRow>&& rows) noexcept {
    if (auto idle = History().CheckIdle(); !idle) {
        return idle;
    }

    if (OpenDrags() != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Array<RootRef<MaterialParameterObject>> objects(allocator_);
    if (auto reserved = objects.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    const auto fail = [&](ErrorCode error) noexcept {
        objects.Clear();
        Reclaim();
        return Result<void>::Failure(error);
    };
    for (const MaterialInstanceRow& row : rows) {
        RootRef<MaterialParameterObject> root;
        if (row.cell != MaterialInstanceCell::None) {
            auto object = objects_.NewObject<MaterialParameterObject>(
                objects_.OwnerAccess(), TypeIdOf<MaterialParameterObject>());
            if (!object) {
                return fail(object.Error());
            }

            root = Move(object.Value());
        }

        (void)objects.TryPushBack(Move(root));
    }

    // 옛 기록은 곧 사라질 객체를 가리킨다.
    if (auto reset = History().Reset(); !reset) {
        return fail(reset.Error());
    }

    rows_ = Move(rows);
    objectsOfRows_ = Move(objects);
    Reclaim();
    return Result<void>::Success();
}

void MaterialInstanceDocument::Reclaim() noexcept {
    // 대리 Registry에는 줄 수만큼의 객체뿐이라 전체 수집이 싸다. 실패하면(값을 보는 중) 다음
    // Replace나 Registry 종료가 회수한다.
    if (auto collected = objects_.Collect(objects_.OwnerAccess()); !collected) {
        Log::Warning(LogEditorMaterial, "Old instance rows were not reclaimed yet ({Error})",
                     ErrorCodeName(collected.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
