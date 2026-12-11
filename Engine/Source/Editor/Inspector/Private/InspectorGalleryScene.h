#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>

namespace rocks::editor {

// 부품 갤러리 Inspector 쪽의 장면이다(Docs/Design/RocksStrata 29장 ST6e2): 갤러리 전용 형식 등록부
// (World 형식과 InspectorGallery 형식만 — 셸 클래스 고르기·Add Component 목록에 보이지 않는다)·이름
// pool·편집 World·그 문서(자기 문서 표에 등록)·편집 명령, 그리고 갤러리 Actor 둘(각각
// InspectorGalleryComponent — 둘째는 Basic·Math 몇 값을 달리해 여럿 보기에서 Multiple Values가
// 보인다). 셸 레벨 문서와 따로라 Edit 메뉴 Undo는 이 장면 편집을 되돌리지 않는다(쪽 안 되돌리기
// 화살표는 쓴다). 소유 스레드 전용이다.
//
// 사용 예:
//   InspectorGalleryScene scene(allocator);
//   if (scene.Start()) { const ObjectHandle part = scene.ComponentAt(0); ... }
class InspectorGalleryScene {
public:
    // 장면의 Actor(컴포넌트) 수다.
    static constexpr usize ObjectCount = 2;

    explicit InspectorGalleryScene(Allocator& allocator) noexcept;
    // 문서 등록 해제 → 문서 → World → 형식 등록 해제 → 이름 pool 순으로 내린다.
    ~InspectorGalleryScene() noexcept;

    InspectorGalleryScene(const InspectorGalleryScene&) = delete;
    InspectorGalleryScene& operator=(const InspectorGalleryScene&) = delete;

    // 형식을 등록하고 World·문서를 세워 Actor 둘을 만든다. 한 번만 부른다(AlreadyExists). 오류:
    // 이름 pool·형식 등록·World·문서 오류, 할당 실패. 실패하면 장면은 쓸 수 없다(다시 부르지
    // 않는다).
    Result<void> Start() noexcept;

    bool IsStarted() const noexcept {
        return started_;
    }

    // index번째 갤러리 컴포넌트·Actor다(범위 밖이나 시작 전이면 null 핸들).
    ObjectHandle ComponentAt(usize index) const noexcept;
    ObjectHandle ActorAt(usize index) const noexcept;

    // 시작 뒤에만 쓴다.
    WorldDocument& Document() noexcept {
        return *document_;
    }

    EditCommands& Commands() noexcept {
        return commands_;
    }

    World& GetWorld() noexcept {
        return *world_;
    }

    TypeRegistry& Types() noexcept {
        return types_;
    }

private:
    // 컴포넌트 기본값을 채운다(컨테이너·글자·이름·Optional·InstancedStruct). second는 둘째 대상이다
    // (Basic·Math 몇 값을 달리한다).
    Result<void> Fill(ObjectHandle component, bool second) noexcept;

    Allocator& allocator_;
    TypeRegistry types_;
    ModuleRegistration modules_;
    NamePool names_;
    EditDocuments documents_;
    EditCommands commands_;
    UniquePtr<World> world_;
    UniquePtr<WorldDocument> document_;
    ObjectHandle actors_[ObjectCount]{};
    ObjectHandle components_[ObjectCount]{};
    bool namesReady_ = false;
    bool typesRegistered_ = false;
    bool documentRegistered_ = false;
    bool started_ = false;
    bool startCalled_ = false;
};

} // namespace rocks::editor
