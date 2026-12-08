#pragma once

#include <EditorBackend/Documents/EditDocument.h>
#include <World/World.h>

namespace rocks::editor {

// 편집 World 하나의 문서다(Docs/Design/RocksStrata/18-SelectionAndCommands.ko.md 18.3절). World는
// 빌리고(문서보다 오래 산다) 그 Registry의 RegistryEditing을 소유한다. 대상은 World Registry의 살아
// 있는 객체다(Actor·Component는 파괴 대기가 아니어야 한다). 모든 대상은 배치 인스턴스다.
//
// 사용 예:
//   WorldDocument document(allocator, world);
//   if (auto started = document.Start(); !started) { return started; }
//   (void)SpawnActorRecorded(document.History(), world, params);
class ROCKS_EDITORBACKEND_API WorldDocument final : public EditDocument {
public:
    WorldDocument(Allocator& allocator, World& world, TransactionLimits limits = {}) noexcept;
    ~WorldDocument() override;

    // RegistryEditing을 시작하고(관찰자 목록을 World Registry에 건다) 문서 구독을 건다. 오류:
    // RegistryEditing::Start·EditDocument::Start의 오류. 문서 구독에서 실패했으면 다시 부를 수
    // 있다(RegistryEditing은 시작된 채 둔다).
    Result<void> Start() noexcept override;

    World& GetWorld() const noexcept {
        return world_;
    }

    bool Contains(ObjectHandle object) const noexcept override;

    EditScope TargetScope(ObjectHandle object) const noexcept override;

    // World Tick·hook 안이면(구조 진입 도중 — World::CheckSettle) 선택을 바꾸지 않는다(18.4절 기록
    // 3항 — 생성 단계보다 앞에 선택 단계가 기록되지 않게).
    Result<void> CheckSelectionEntry() const noexcept override;

    WorldDocument* AsWorldDocument() noexcept override {
        return this;
    }

private:
    World& world_;
    RegistryEditing editing_;
};

} // namespace rocks::editor
