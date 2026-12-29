#pragma once

#include <EditorFramework/Shell/AssetCreationDesc.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class MenuRegistry;

// 에셋 종류 등록부다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD146–STD148 — UE
// UAssetDefinitionRegistry 대응). 대표 에셋 타입마다 종류 하나(표시 이름·아이콘·색·범주·여는
// 함수)를 둔다. 조회는 부모 사슬이다: 타입에서 base로 올라가며 처음 등록된 종류다(TypeRegistry가
// 없으면 정확히 같은 타입만). 셸이 편집기 없는 엔진 형식과 LevelAsset을 등록하고, 에셋 편집기
// 모듈(ST12)이 자기 형식을 등록한다. Asset Browser가 형식 칸·Filters 메뉴·두 번 누르기에 쓴다.
// 소유 스레드(UI 스레드)에서만 쓴다.
//
// 사용 예:
//   auto token = shell->AssetKinds().Register(
//       {.type = GeneratedType<LevelAsset>::Id(),
//        .displayName = Text(Loc("AssetKind.LevelAsset", "Level")),
//        .icon = ui::VectorImageKey::FromPath("AssetBrowser/Level"),
//        .tint = ui::ThemeSlot::AccentOrange,
//        .categories = AssetCategoryBit(AssetCategory::Basic),
//        .open = AssetOpener::CreateLambda([&levels](AssetId id) noexcept {
//            return levels.Open(id);
//        })});
//   ...
//   if (const AssetKindDesc* kind = registry.Find(entry.type)) { /* 이름·아이콘 */ }
//   (void)registry.Open(entry.type, entry.id);   // 여는 쪽 없으면 NotFound
//
// 수명: 토큰은 등록부보다 먼저 놓는다. 여는 함수 안에서 그 등록을 놓지 않는다. Find가 돌려준
// 포인터는 다음 Register·놓기 전까지만 쓴다. types는 등록부보다 오래 산다.
class ROCKS_EDITORFRAMEWORK_API AssetKindRegistry {
public:
    explicit AssetKindRegistry(Allocator& allocator, TypeRegistry* types = nullptr) noexcept;
    // 놓지 않은 등록이 남았으면 Error다(토큰이 등록부보다 오래 살면 안 된다 — 남은 토큰은 끊는다).
    ~AssetKindRegistry() noexcept;

    AssetKindRegistry(const AssetKindRegistry&) = delete;
    AssetKindRegistry& operator=(const AssetKindRegistry&) = delete;

    // 부모 사슬을 걸을 타입 등록부를 바꾼다(셸이 타입 세션을 연 뒤 건다 — null이면 정확한 타입만).
    // 메뉴가 걸려 있으면 종류 메뉴를 다시 맞춘다.
    void SetTypes(TypeRegistry* types) noexcept;

    // 종류 문맥 메뉴를 menus에 건다(33.11절 2 — UE FAssetContextMenu::RegisterMenuHierarchy).
    // 종류마다 메뉴 AssetContextMenuPrefix + 도구 이름을 자기 소유자("AssetKinds")로 등록한다.
    // 부모는 가장 가까운 조상 종류의 메뉴이고, 없으면 AssetContextMenuBase다. 등록·놓기·SetTypes
    // 때마다 다시 맞춘다(실패는 Warning — 등록 자체는 성공). 형식 등록부가 없으면 도구 이름을 몰라
    // 종류 메뉴를 등록하지 않는다. null이면 떼고 종류 메뉴를 모두 뺀다. menus는 다시 떼기 전까지
    // 산다(셸이 등록부보다 먼저 뗀다).
    //
    // 사용 예:
    //   kinds.AttachMenus(&menus);
    //   String menu(allocator);
    //   if (kinds.MenuName(kinds.CommonKindType(selectedTypes), menu)) { /* Fill(menu) */ }
    //   kinds.AttachMenus(nullptr);
    void AttachMenus(MenuRegistry* menus) noexcept;

    // type 종류(부모 사슬)의 메뉴 이름을 out에 쓴다(덮어쓴다). 오류: 종류 없음 NotFound, 형식
    // 등록부 없음 NotReady, 형식 조회 실패, 할당 실패.
    Result<void> MenuName(TypeId type, String& out) const noexcept;

    // 여러 타입의 공통 종류 타입이다(UE GetCommonClass — 첫 타입 사슬에서 종류가 있고 나머지가 모두
    // 그 자신이거나 파생인 가장 가까운 타입). 없거나 types가 비면 빈 TypeId다.
    TypeId CommonKindType(Span<const TypeId> types) const noexcept;

    // 종류를 등록한다. 오류: null 타입·빈 표시 이름·한쪽만 정한 placement InvalidArgument, 같은
    // 타입이 이미 있음 AlreadyExists, 할당 실패.
    Result<AssetKindToken> Register(AssetKindDesc&& desc) noexcept;

    // type 자신이나 가장 가까운 조상의 종류다(없으면 null).
    const AssetKindDesc* Find(TypeId type) const noexcept;
    // 정확히 type으로 등록된 종류다(없으면 null).
    const AssetKindDesc* FindExact(TypeId type) const noexcept;

    // 대체 여는 쪽을 건다(33.10절 9 — 셸 일반 에셋 창, UE UAssetDefinitionDefault::OpenAssets의
    // FSimpleAssetEditor). 찾은 종류에 여는 함수가 없으면 이것으로 연다. 종류가 없는 형식은 쓰지
    // 않는다. lease는 함수 코드 lease다(셸 자신은 비워도 된다). 토큰을 놓으면 떨어진다. 오류: 빈
    // 함수 InvalidArgument, 이미 걸림 AlreadyExists.
    Result<AssetKindToken> SetFallbackOpener(AssetOpener&& open, ModuleLease lease = {}) noexcept;

    bool HasFallbackOpener() const noexcept {
        return fallback_.IsBound();
    }

    // type으로 정확히 등록된 종류에 만드는 함수가 있는지다(33.12절 5 — 파생 타입은 물려받지
    // 않는다).
    bool CanCreate(TypeId type) const noexcept;
    // args.type 종류의 만드는 함수를 부른다. 오류: 만드는 함수 없음 NotFound, 그 밖은 만드는 쪽
    // 오류다(알림은 만드는 쪽이 했다).
    //
    // 사용 예:
    //   auto made = kinds.Create({.path = "/Game/Maps/NewLevelAsset", .type = levelType});
    Result<AssetId> Create(const AssetCreateArgs& args) noexcept;

    // 같은 타입을 다른 처음 내용으로 만드는 방법을 더한다(33.12절 11). 한 타입에 여럿이어도 된다.
    // 오류: null 타입·빈 표시 이름·빈 처음 이름 InvalidArgument, create와
    // begin이 둘 다 비었거나 둘 다 있음 InvalidArgument, 할당 실패.
    Result<AssetKindToken> RegisterCreation(AssetCreationDesc&& desc) noexcept;

    // 더한 만드는 방법 하나다.
    struct Creation {
        // 등록마다 다르다. 다시 쓰지 않는다.
        uint64 id = 0;
        AssetCreationDesc desc;
    };

    // 더한 만드는 방법들이다(등록 순서). 다음 RegisterCreation·놓기 전까지만 쓴다.
    Span<const Creation> Creations() const noexcept {
        return creations_.View();
    }

    // id의 만드는 방법이다(놓였으면 null). 포인터의 수명은 Creations와 같다.
    //
    // 사용 예:
    //   const auto* layer = kinds.FindCreation(id);
    //   if (layer != nullptr) { (void)layer->desc.create.Execute({.path = path, .type = type}); }
    const Creation* FindCreation(uint64 id) const noexcept;

    // type을 열 수 있는지다(찾은 종류에 여는 함수가 있거나, 종류가 있고 대체 여는 쪽이 있다).
    bool CanOpen(TypeId type) const noexcept;
    // type의 종류로 id를 연다(여는 함수가 없으면 대체 여는 쪽). 오류: 종류가 없거나 여는 함수도
    // 대체 여는 쪽도 없음 NotFound, 여는 함수의 오류.
    Result<void> Open(TypeId type, AssetId id) noexcept;

    // type의 종류(부모 사슬에서 가장 가까운 것)가 주는 미리듣기다(없으면 null). 포인터는 다음
    // Register·놓기 전까지만 쓴다.
    //
    // 사용 예(Space 키):
    //   if (const AssetPreview* preview = kinds.Preview(type)) { preview->toggle.Execute(id); }
    const AssetPreview* Preview(TypeId type) const noexcept;

    // type의 종류(부모 사슬에서 가장 가까운 것)를 레벨에 놓는 방법이다(없으면 null — 42.10절 2).
    // 포인터는 다음 Register나 토큰 해제 전까지만 쓴다.
    //
    // 사용 예(레벨 viewport 놓기):
    //   if (const AssetPlacement* placement = kinds.Placement(type)) { ... placement->actor ... }
    const AssetPlacement* Placement(TypeId type) const noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    // index번째 등록이다(등록 순서 — 0 ≤ index < Count()).
    const AssetKindDesc& At(usize index) const noexcept {
        return entries_[index].desc;
    }

    // 등록·놓기마다 오르는 번호다(형식 칸 캐시가 다시 풀 때를 안다).
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    friend class AssetKindToken;

    struct Entry {
        uint64 handle = 0;
        AssetKindDesc desc;
    };

    void Release(uint64 handle) noexcept;

    // 찾은 종류의 여는 함수다(없으면 대체 여는 쪽, 그것도 없으면 null).
    const AssetOpener* OpenerFor(TypeId type) const noexcept;
    // type 바로 위 조상부터 찾은 종류다(형식 등록부가 없거나 조상 종류가 없으면 null).
    const AssetKindDesc* FindAncestor(TypeId type) const noexcept;
    // type이 ancestor 자신이거나 파생인지다(형식 등록부가 없으면 같은 타입만).
    bool IsSameOrDerived(TypeId type, TypeId ancestor) const noexcept;
    // 정확히 kindType인 종류의 메뉴 이름이다(접두 + 도구 이름).
    Result<void> KindMenuName(TypeId kindType, String& out) const noexcept;
    // 종류 메뉴를 모두 다시 등록한다(메뉴가 걸려 있지 않으면 소유자만 놓는다).
    void SyncMenus() noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
    Array<Creation> creations_;
    AssetOpener fallback_{};
    ModuleLease fallbackLease_{};
    // 대체 여는 쪽 토큰 handle이다(걸리지 않았으면 0).
    uint64 fallbackHandle_ = 0;
    TypeRegistry* types_ = nullptr;
    MenuRegistry* menus_ = nullptr;
    MenuOwnerToken menuOwner_{};
    uint64 nextHandle_ = 1;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
