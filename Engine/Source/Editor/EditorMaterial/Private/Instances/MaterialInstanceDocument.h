#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRow.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <EditorMaterial/MaterialParameterObject.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// 인스턴스 창의 대리 문서다(Docs/Design/MaterialEditor 15.5절). 자기 Registry 위에 속성 객체
// 하나와, 값 칸이 있는 줄마다 값 객체 하나를 갖는다. 값은 인스턴스의 사본이고 이 문서의 편집
// 기록은 되돌리기에 쓰지 않는다(에셋 기록이 되돌린다). 읽기 전용은 owner 문서를 따른다. 소유
// 스레드 전용이다.
//
// 수명: objects·documents보다 먼저 부순다.
class MaterialInstanceDocument final : public EditDocument {
public:
    MaterialInstanceDocument(Allocator& allocator, ObjectRegistry& objects,
                             const EditDocuments& documents, DocumentId owner) noexcept;
    ~MaterialInstanceDocument() override;

    // 속성 객체를 만들고 문서를 시작한다.
    Result<void> Start() noexcept override;

    bool Contains(ObjectHandle object) const noexcept override;
    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Archetype;
    }

    // owner 문서가 읽기 전용이거나 닫혔다.
    bool IsReadOnly() const noexcept override;

    // 줄과 객체를 rows의 것으로 모두 바꾼다(편집 기록을 비우고 옛 객체를 회수한다). 오류: 기록부가
    // 쉬지 않거나 끌기가 열려 있음 Busy, 할당·객체 생성 실패. 실패하면 옛 줄이 그대로다.
    Result<void> Replace(Array<MaterialInstanceRow>&& rows) noexcept;

    Span<MaterialInstanceRow> Rows() noexcept {
        return rows_.View();
    }

    Span<const MaterialInstanceRow> Rows() const noexcept {
        return rows_.View();
    }

    // index 줄의 값 객체다. 칸이 없는 줄은 null이다. 다음 Replace까지 유효하다.
    ObjectHandle RowObject(usize index) const noexcept {
        return objectsOfRows_[index].Handle();
    }

    // object가 값 객체인 줄의 번호다. 없으면 IndexNone이다.
    usize FindRow(ObjectHandle object) const noexcept;

    // 보이고 고치는 속성 객체다.
    ObjectHandle Settings() const noexcept {
        return settings_.Handle();
    }

    // 물려받은 속성이다(되돌리기의 기준).
    ObjectHandle InheritedSettings() const noexcept {
        return inherited_.Handle();
    }

    // 인스턴스와 마지막으로 맞춘 속성이다(무엇을 고쳤는지는 이것과 견준다).
    ObjectHandle StoredSettings() const noexcept {
        return stored_.Handle();
    }

    // object를 T로 빌려 visit(T&)를 부른다. T는 이 문서의 객체 형이다.
    template <typename T, typename Body>
    Result<void> Visit(ObjectHandle object, Body&& visit) const noexcept {
        auto lease = objects_.ResolveForWrite<T>(objects_.OwnerAccess(), object);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto target = lease.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        visit(*target.Value());
        return Result<void>::Success();
    }

private:
    // 어느 root도 잡지 않는 객체를 회수한다.
    void Reclaim() noexcept;

    Allocator& allocator_;
    ObjectRegistry& objects_;
    const EditDocuments& documents_;
    DocumentId owner_;
    RegistryEditing editing_;
    RootRef<MaterialInstanceObject> settings_;
    RootRef<MaterialInstanceObject> inherited_;
    RootRef<MaterialInstanceObject> stored_;
    Array<MaterialInstanceRow> rows_;
    // rows_와 같은 순서다.
    Array<RootRef<MaterialParameterObject>> objectsOfRows_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
