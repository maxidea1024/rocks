#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 열린 에셋 패키지 하나의 문서다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.4절 — UE 에셋
// 편집기 하나). AssetEditing이 만들고 소유한다(OpenDocument — 직접 만들지 않는다). 한 집합의 에셋
// 문서는 RegistryEditing 하나(기록부 하나)를 나눠 쓰고, 기록부 통지는 자기 패키지 것만
// 센다(ConcernsPackages). 대상은 그 패키지의 살아 있는 객체이고 모두 원형이다(EditorMetadata 7.3
// (a)). undo 장벽은 걸지 않는다(STD28 — 모달 편집기가 원하면 History().PushUndoBarrier()를 직접
// 쓴다).
//
// 사용 예:
//   auto opened = editing.OpenDocument(heroId);
//   if (!opened) { return Result<void>::Failure(opened.Error()); }
//   AssetDocument& document = *opened.Value();
//   (void)commands.SetProperty(document.Id(), ...);
class ROCKS_EDITORBACKEND_API AssetDocument final : public EditDocument {
public:
    // editing은 set Registry의 편집 기반, package는 열린 패키지 id의 Package 객체다.
    AssetDocument(Allocator& allocator, RegistryEditing& editing, const EditorPackageSet& set,
                  AssetId id, ObjectHandle package) noexcept;
    ~AssetDocument() override;

    AssetId GetAssetId() const noexcept {
        return id_;
    }

    ObjectHandle Package() const noexcept {
        return package_;
    }

    // 살아 있고 Outermost가 이 패키지인 객체인지다.
    bool Contains(ObjectHandle object) const noexcept override;

    // 늘 Archetype이다(에셋 객체는 배치 인스턴스가 아니다).
    EditScope TargetScope(ObjectHandle object) const noexcept override;

    // SetReadOnly 값이거나 패키지가 읽기 전용(EditorPackageInfo::readOnly — 열린 뒤 MarkReadOnly
    // 포함)이다.
    bool IsReadOnly() const noexcept override;

    // packages에 이 패키지가 있는지다(빈 목록은 모름 — 참).
    bool ConcernsPackages(Span<const AssetId> packages) const noexcept override;

    AssetDocument* AsAssetDocument() noexcept override {
        return this;
    }

private:
    const EditorPackageSet& set_;
    AssetId id_;
    ObjectHandle package_;
};

} // namespace rocks::editor
