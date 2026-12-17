#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 쿠킹의 머티리얼 노드 카탈로그다(Docs/Design/MaterialSystem 12.8절 MS3c): 번역(노드 정의)과 그래프
// semantic hash(노드 종류 등록부 — 5.5절)가 쓰는 엔진 노드 등록을 쿠킹 Registry의 NamePool 위에 한
// 번 만든다(머티리얼·함수 두 도메인). 처리기가 명령 동안 쥔다.
//
// 사용 예:
//   MaterialCookCatalog catalog(allocator, *registry.Names());
//   if (auto ready = catalog.Initialize(); !ready) { ... }
//   input.catalog = catalog.Catalog();
//
// 스레드: 만든 뒤 읽기만 하면 여러 스레드가 함께 쓸 수 있다(등록부 규칙).
namespace rocks {

class ROCKS_MATERIALCOOK_API MaterialCookCatalog {
public:
    MaterialCookCatalog(Allocator& allocator, NamePool& names) noexcept;

    MaterialCookCatalog(const MaterialCookCatalog&) = delete;
    MaterialCookCatalog& operator=(const MaterialCookCatalog&) = delete;

    // 등록부를 열고 두 도메인 schema와 엔진 노드 묶음을 등록한다. 오류: 등록 오류, 할당 실패.
    Result<void> Initialize() noexcept;

    const material::MaterialNodeCatalog& Catalog() const noexcept {
        return catalog_;
    }

    const nodegraph::NodeTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    // 바꿀 수 있는 등록부다(Docs/Design/MaterialEditor 5.8절 — 머티리얼 편집기의 그래프 세션 결합이
    // NodeTypeRegistry&를 받는다). 스레드: 구독 붙이기·떼기(AddListener·RemoveListener —
    // GraphEditing::Watch)는 등록부를 바꾸므로 소유 스레드에서 다른 스레드가 읽지 않을 때만 부른다.
    // 노드 종류 등록·해제는 하지 않는다(엔진 노드 묶음은 Initialize만 등록한다). 편집기용 catalog는
    // 쿠킹·원천 구독자의 catalog와 따로 둔다(그쪽은 준비 스레드에서 읽는다).
    nodegraph::NodeTypeRegistry& MutableRegistry() noexcept {
        return registry_;
    }

    NamePool& Names() const noexcept {
        return *names_;
    }

private:
    NamePool* names_;
    nodegraph::NodeTypeRegistry registry_;
    material::MaterialNodeCatalog catalog_;
    material::MaterialGraphSchema materialSchema_;
    material::MaterialGraphSchema functionSchema_;
};

} // namespace rocks
