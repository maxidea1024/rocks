#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::nodegraph {

class NodeTypeRegistry;
struct GraphMenuQuery;

} // namespace rocks::nodegraph

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::ui {

class BindingManager;
class CommandSet;
class TextShaper;

} // namespace rocks::ui

namespace rocks {

class AssetIndex;

} // namespace rocks

namespace rocks::editor {

class GraphCanvas;
class MaterialFunctionLibrary;
class MaterialNodeFavorites;
class MaterialNodeKeys;
class MaterialPalette;
class MaterialRerouteEntries;
class ShellAssetEvents;

// Palette와 노드 메뉴에 항목을 대는 쪽이다(Docs/Design/MaterialEditor 9.2절 MEN1–MEN2c — UE
// UMaterialGraphSchema::GetPaletteActions·GetMaterialFunctionActions). Palette를 만들어 노드 종류와
// 라이브러리 함수를 넣고, 캔버스의 노드 메뉴에 함수를 더한다. 노드를 만드는 키도 잇는다. 에셋
// 색인이 바뀌면 함수 목록을 다시 모은다.
//
// 사용 예:
//   MaterialPaletteFeed feed(allocator);
//   if (auto started = feed.Start(sources, *canvas, shaper); !started) { return started; }
//   docks.RegisterSpawner(..., feed.Palette());
//   ...
//   feed.Stop();   // 창을 닫을 때(캔버스를 놓기 전)
//
// 수명: Sources와 캔버스는 Stop까지 산다. 항목의 글은 이 객체가 부서질 때까지 산다(닫히는 메뉴가
// 읽는다). 소유 스레드 전용이다.
class MaterialPaletteFeed final {
public:
    struct Sources {
        // catalog의 노드 종류 등록부와 정의다.
        const nodegraph::NodeTypeRegistry& registry;
        const material::MaterialNodeCatalog& nodes;
        const AssetIndex& index;
        // 색인이 바뀌었음을 알린다(null이면 Start 때의 함수 목록이 남는다).
        ShellAssetEvents* events = nullptr;
        // 키로 노드를 만드는 명령 셋과 단축키다(9.2절 MEN4 — 하나라도 비었으면 키를 쓰지 않는다).
        SharedPtr<const ui::CommandSet> nodeCommands{};
        ui::BindingManager* bindings = nullptr;
        // 즐겨 찾는 노드다(없으면 "Favorites" 분류가 없다).
        const MaterialNodeFavorites* favorites = nullptr;
        // 창이 고치는 함수다(머티리얼 창이면 null). 자기를 다시 부르게 될 함수를 뺀다.
        AssetId editedFunction{};
    };

    explicit MaterialPaletteFeed(Allocator& allocator) noexcept;
    ~MaterialPaletteFeed() noexcept;

    MaterialPaletteFeed(const MaterialPaletteFeed&) = delete;
    MaterialPaletteFeed& operator=(const MaterialPaletteFeed&) = delete;

    // Palette를 만들고 canvas의 노드 메뉴에 잇는다. 캔버스에는 모델이 이미 있어야 하고, 그 문서의
    // 도메인(머티리얼이나 함수)에서 쓸 수 있는 노드만 나온다. 오류: 두 번 부르면 AlreadyExists,
    // 모델이 없으면 InvalidArgument, 등록부에 함수 호출 종류가 없으면 NotReady(Error 로그), 모델
    // 읽기, 할당 실패와 목록 모으기 오류(아무것도 잇지 않은 채다).
    Result<void> Start(const Sources& sources, GraphCanvas& canvas,
                       const SharedPtr<ui::TextShaper>& shaper) noexcept;

    // 즐겨 찾는 노드가 바뀌었으면 Palette를 다시 채운다. 창이 프레임마다 부른다.
    void Update() noexcept;

    // 알림과 노드 메뉴를 끊고 Palette를 비운다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // Palette 탭의 내용이다(Start 전이면 null). Stop 뒤에는 빈 목록이다.
    const SharedPtr<MaterialPalette>& Palette() const noexcept {
        return palette_;
    }

private:
    // 노드 종류와 주석 항목을 모은다.
    Result<void> CollectExpressions(const Sources& sources, Name domain) noexcept;
    // 모은 항목과 그 가운데 즐겨 찾는 것을 Palette에 준다.
    Result<void> ShowExpressions() noexcept;
    // entries 가운데 즐겨 찾는 노드 종류를 "Favorites" 분류로 한 번 더 넣는다.
    Result<void> AppendFavorites(Array<nodegraph::GraphActionEntry>& entries) const noexcept;
    // 노드를 만드는 키를 캔버스와 Palette 글자에 잇는다.
    Result<void> ConnectKeys(const Sources& sources, GraphCanvas& canvas) noexcept;
    // 노드 메뉴에 즐겨 찾는 노드, 핀을 채운 Convert, 이름 있는 재경유의 사용, 라이브러리 함수를
    // 더한다(핀에서 연 메뉴면 그 핀과 이을 수 있는 것만).
    Result<void> AppendMenuEntries(const nodegraph::GraphMenuQuery& query,
                                   Array<nodegraph::GraphActionEntry>& entries) noexcept;
    // 문서의 재경유 선언마다 사용 노드를 만드는 항목을 더한다. 출력 핀에서 연 메뉴에는 없다(사용
    // 노드에는 입력이 없다).
    Result<void> AppendReroutes(const nodegraph::GraphMenuQuery& query,
                                Array<nodegraph::GraphActionEntry>& entries) noexcept;
    // 에셋 색인이 바뀌었다. 함수 목록이 달라졌으면 Palette를 바꾸고 열린 노드 메뉴를 닫는다.
    void RefreshFunctions() noexcept;
    // 지금 함수 목록을 Palette에 준다.
    Result<void> ShowFunctions() noexcept;

    Allocator& allocator_;
    // 노드 종류와 주석 항목이다(글은 등록부의 것).
    Array<nodegraph::GraphActionEntry> expressions_;
    // 핀을 채운 Convert 노드의 항목이다. expressions_에도 있다.
    Array<nodegraph::GraphActionEntry> converts_;
    const material::MaterialNodeCatalog* nodes_ = nullptr;
    const nodegraph::NodeTypeRegistry* registry_ = nullptr;
    const MaterialNodeFavorites* favorites_ = nullptr;
    uint64 favoritesRevision_ = 0;
    // Palette와 노드 메뉴가 글을 빌린다.
    UniquePtr<MaterialFunctionLibrary> functions_;
    // 노드 메뉴가 글을 빌린다(메뉴를 열 때마다 다시 모은다).
    UniquePtr<MaterialRerouteEntries> reroutes_;
    SharedPtr<MaterialPalette> palette_;
    UniquePtr<MaterialNodeKeys> keys_;
    GraphCanvas* canvas_ = nullptr;
    ShellAssetEvents* events_ = nullptr;
    uint64 eventsHandle_ = 0;
    // 함수 호출 노드 종류 이름이다.
    Name functionCallType_{};
    // 모은 목록이 아직 Palette에 없다(보이지 못하면 다음 알림이 다시 한다).
    bool functionsPending_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
