#pragma once

#include <EditorBackend/Documents/EditDocument.h>

namespace rocks::editor {

// 자식의 창이 부모의 값을 꺼진 채로 보이는 데 쓰는 문서다(Docs/Design/AnimationComposition 14.5절).
// 속성 화면은 문서가 담은 객체만 보인다. 부모의 창이 쓰는 문서는 그 창과 함께 닫히므로 빌리지
// 않는다. 등록하지 않고 늘 읽기 전용이다. 소유 스레드 전용이다.
//
// 수명: 이 문서를 보이는 화면을 먼저 놓고, editing보다 먼저 부순다.
class AnimationCompositionParentDocument final : public EditDocument {
public:
    // editing은 자식 문서의 것이다. asset과 package는 열린 부모 에셋과 그 Package 객체다.
    AnimationCompositionParentDocument(Allocator& allocator, RegistryEditing& editing,
                                       AssetId asset, ObjectHandle package) noexcept
        : EditDocument(allocator, editing), asset_(asset), package_(package) {
    }

    ~AnimationCompositionParentDocument() override {
        Stop();
    }

    bool IsReadOnly() const noexcept override {
        return true;
    }

    bool Contains(ObjectHandle object) const noexcept override;

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Archetype;
    }

    bool ConcernsPackages(Span<const AssetId> packages) const noexcept override;

private:
    AssetId asset_;
    ObjectHandle package_;
};

} // namespace rocks::editor
