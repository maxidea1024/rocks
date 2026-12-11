#pragma once

#include "SettingsCatalogSection.h"

#include <Core/Containers/Array.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <SettingsEditor/SettingsSectionObject.h>

namespace rocks::editor {

// 설정 화면 편집 문서다(Docs/Design/RocksStrata 31장 STD129·STD139, 31.4 세부 2·6). 설정 세션의
// 대리 Registry 위에 있고 절마다 대리 객체(SettingsSectionObject) 하나를 늦게 만든다. 대리 값은
// config 값 사본이다(Transaction 밖 — 문서 기준값). 편집 검증: 쓸 층이 없는 절은 PermissionDenied,
// Editor Preferences 절은 UserConfig 멤버만 받는다(그 밖 PermissionDenied — 31.4 세부 6), 담긴 형
// 바꾸기(value 통째 쓰기)는 PermissionDenied다. 원형 편집 위치(EditScope::Archetype)다. 소유 스레드
// 전용이다.
//
// 수명: objects보다 먼저 부순다(대리 객체 root를 놓는다 — 세션이 문서 → Registry 순으로 내린다).
class SettingsDocument final : public EditDocument {
public:
    // 대리 객체 하나다. branch·section·schema는 config 등록을 빌린다(문맥 수명).
    struct Proxy {
        TypeId type{};
        SettingsContainer container = SettingsContainer::ProjectSettings;
        StringView branch{};
        StringView section{};
        const SettingsSchema* schema = nullptr;
        // 담긴 struct의 lease다(대리 Registry 형식 등록부의 것).
        TypeLease lease;
        RootRef<SettingsSectionObject> root;
        // 대상 층에 쓸 수 있다(SettingsTarget::CanWrite).
        bool writable = false;
    };

    SettingsDocument(Allocator& allocator, ObjectRegistry& objects) noexcept;
    ~SettingsDocument() override;

    // 편집 기록을 시작하고 문서를 시작한다.
    Result<void> Start() noexcept override;

    bool Contains(ObjectHandle object) const noexcept override;

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Archetype;
    }

    Result<void> CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                           const FieldValue& value) const noexcept override;

    // section의 대리 객체를 찾거나 만든다. 새로 만들면 configValue(config 문맥의 그 설정 값)를
    // 복사해 넣는다. 오류: 형식 등록부에 없음 NotFound, 담을 수 없거나 복사할 수 없는 struct
    // Unsupported·InvalidArgument, 객체 생성·할당 실패. 실패하면 대리 객체는 남지 않는다.
    Result<ObjectHandle> Open(const SettingsCatalogSection& section, const void* configValue,
                              bool writable) noexcept;

    // proxy 값을 configValue 사본으로 바꾼다(기록 없음 — 바깥 변경·실패 되돌리기). 오류: 복사
    // 실패(대리 값은 그대로다), 접근 실패.
    Result<void> Reload(const Proxy& proxy, const void* configValue) noexcept;

    // proxy 값의 주소다(쓰기 Borrow를 out에 쥔다 — 그 동안 유효). 오류: 접근 실패, 비어 있음
    // InvalidArgument.
    Result<void*> ValueOf(const Proxy& proxy, Borrow<SettingsSectionObject>& out) noexcept;

    const Proxy* Find(ObjectHandle object) const noexcept;
    const Proxy* FindType(TypeId type) const noexcept;

    Span<const Proxy> Proxies() const noexcept {
        return proxies_.View();
    }

    ObjectRegistry& Objects() const noexcept {
        return objects_;
    }

private:
    Result<void> CheckMember(const Proxy& proxy, PropertyPath path) const noexcept;

    ObjectRegistry& objects_;
    RegistryEditing editing_;
    Array<Proxy> proxies_;
};

} // namespace rocks::editor
