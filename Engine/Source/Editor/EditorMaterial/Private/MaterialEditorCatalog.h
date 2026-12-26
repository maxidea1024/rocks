#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialNodeLibraryListener.h>

namespace rocks {
class MaterialCookCatalog;
class NamePool;
} // namespace rocks

namespace rocks::nodegraph {
class NodeTypeRegistry;
} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphVisualRegistry;

// 편집기 catalog의 deleter다(allocator에 직접 할당한다 — 그래프 세션을 닫지 못하면 소유를 놓아
// 등록부를 남길 수 있게, Docs/Design/MaterialEditor 5.8절 ME1c 세부 8).
struct MaterialEditorCatalogDeleter {
    Allocator* allocator = nullptr;

    void operator()(MaterialCookCatalog* catalog) const noexcept;
};

// catalog를 바꾸거나 놓을 때 쓰는 쪽에 묻는 함수들이다. 함수는 모두 있어야 한다.
struct MaterialEditorCatalogUsers {
    void* context = nullptr;
    // 등록부를 구독하는 창이 하나라도 열려 있는가다.
    bool (*anyWindow)(void* context) noexcept = nullptr;
    // registry를 쓰는 그래프 세션을 모두 닫는다(창을 닫아도 세션은 남는다). 닫은 수를 돌려준다.
    // 오류면 세션이 registry를 계속 가리킨다.
    Result<usize> (*closeSessions)(void* context,
                                   const nodegraph::NodeTypeRegistry& registry) noexcept = nullptr;
};

// 머티리얼 편집기의 노드 catalog와 그래프 색 테이블이다(Docs/Design/Terrain 14.6.1절 "에디터
// catalog"). 첫 창이나 첫 만들기에서 만들고, 노드 라이브러리의 등록이 바뀌면 열린 창이 없을 때 새
// 스냅숏으로 바꾼다. 쉬는 동안(열린 창 없음) 등록이 바뀌면 바로 놓아, 내려가는 모듈의 lease를
// 붙잡지 않는다.
//
// 사용 예:
//   if (auto ready = catalog_.Ensure(names); !ready) { return ...; }
//   ... catalog_.Get()->MutableRegistry(), catalog_.Visuals()
//
// 스레드: 만든 스레드 전용이다. 다른 스레드에서 등록이 바뀌면 다음 Ensure가 바꾼다.
class MaterialEditorCatalog final {
public:
    // library는 이 객체보다 오래 산다(시험이 따로 만든 것을 줄 수 있다).
    MaterialEditorCatalog(
        Allocator& allocator, const MaterialEditorCatalogUsers& users,
        material::MaterialNodeLibrary& library = material::MaterialNodeLibrary::Get()) noexcept;
    ~MaterialEditorCatalog() noexcept;

    MaterialEditorCatalog(const MaterialEditorCatalog&) = delete;
    MaterialEditorCatalog& operator=(const MaterialEditorCatalog&) = delete;

    // catalog가 없으면 만들고, 등록이 바뀌었으면 새것으로 바꾼다. names는 에셋 Registry의 Name
    // pool이고 catalog보다 오래 산다. 이미 catalog가 있으면 바꾸지 못해도 성공이고 옛것을 쓴다:
    // 열린 창이 있으면 Warning(등록 번호마다 한 번), 새것을 만들지 못하거나 세션을 닫지 못하면
    // Error를 남긴다. 오류(catalog가 없을 때): names null NotReady, catalog·색 테이블의 오류.
    Result<void> Ensure(NamePool* names) noexcept;

    // 세션을 닫고 catalog를 부순다. 닫지 못하면 Error를 남기고 catalog를 부수지 않은 채 소유만
    // 놓는다(의도한 누수 — 세션이 등록부를 가리킨다). catalog가 없으면 아무것도 하지 않는다.
    void Release() noexcept;

    // 지금 catalog다(만들기 전이거나 놓았으면 null). 다음 Ensure·Release나 등록 변경까지 산다.
    // 창이 열려 있는 동안에는 바뀌지 않는다.
    MaterialCookCatalog* Get() const noexcept {
        return catalog_.Get();
    }

    // catalog와 같이 만든 그래프 색 테이블이다(없으면 null). 캔버스가 공유 소유로 쥔다.
    const SharedPtr<const GraphVisualRegistry>& Visuals() const noexcept {
        return visuals_;
    }

private:
    using CatalogPtr = UniquePtr<MaterialCookCatalog, MaterialEditorCatalogDeleter>;

    // 지금 스냅숏으로 catalog와 색 테이블을 만든다(실패면 out이 그대로다).
    Result<void> Build(NamePool& names, CatalogPtr& outCatalog,
                       SharedPtr<const GraphVisualRegistry>& outVisuals) const noexcept;
    static void OnNodesChanged(void* context) noexcept;

    Allocator* allocator_;
    MaterialEditorCatalogUsers users_;
    material::MaterialNodeLibrary* library_;
    uint64 ownerThread_;
    // 열린 창 때문에 바꾸지 못했다고 알린 등록 번호다.
    uint64 warnedRevision_ = 0;
    CatalogPtr catalog_;
    SharedPtr<const GraphVisualRegistry> visuals_;
    // 다른 멤버보다 먼저 없어진다(콜백이 위 멤버를 쓴다).
    material::MaterialNodeLibraryListener listener_;
};

} // namespace rocks::editor
