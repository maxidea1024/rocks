#pragma once

#include <EditorFramework/Shell/AssetOpenToken.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 하나를 여는 함수다(편집기·레벨 열기). 실패 알림(대화상자·로그)은 여는 쪽이 한다.
using AssetOpener = Delegate<Result<void>(AssetId)>;

// 여는 쪽 등록 내용이다. type은 대표 에셋 타입(색인 항목 type)이고 lease는 등록한 모듈의 코드
// lease다(등록이 남은 동안 함수 코드를 보존한다 — 셸 자신은 비워도 된다).
struct AssetOpenerDesc {
    TypeId type{};
    AssetOpener open{};
    ModuleLease lease{};
};

// 에셋 여는 쪽 등록부다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD62 — UE
// UAssetDefinition::OpenAssets 대응의 최소판). 대표 에셋 타입마다 여는 함수 하나를 둔다. Asset
// Browser 두 번 누르기가 Open을 부른다. 셸이 LevelAsset을 등록하고(레벨 세션 — 24장 세부 9),
// 에셋 편집기(ST8d)가 자기 타입을 등록한다. 소유 스레드(UI 스레드)에서만 쓴다.
//
// 사용 예:
//   auto token = shell->AssetOpeners().Register(
//       {.type = GeneratedType<LevelAsset>::Id(),
//        .open = AssetOpener::CreateLambda([&levels](AssetId id) noexcept { return levels.Open(id);
//        })});
//   ...
//   (void)registry.Open(entry.type, entry.id);   // 없으면 NotFound
//
// 수명: 토큰은 등록부보다 먼저 놓는다. 여는 함수 안에서 그 등록을 놓지 않는다.
class ROCKS_EDITORFRAMEWORK_API AssetOpenRegistry {
public:
    explicit AssetOpenRegistry(Allocator& allocator) noexcept;
    // 놓지 않은 등록이 남았으면 Error다(토큰이 등록부보다 오래 살면 안 된다 — 남은 토큰은 끊는다).
    ~AssetOpenRegistry() noexcept;

    AssetOpenRegistry(const AssetOpenRegistry&) = delete;
    AssetOpenRegistry& operator=(const AssetOpenRegistry&) = delete;

    // 여는 쪽을 등록한다. 오류: null 타입·함수 없음 InvalidArgument, 같은 타입이 이미 있음
    // AlreadyExists, 할당 실패.
    Result<AssetOpenToken> Register(AssetOpenerDesc&& desc) noexcept;

    // type의 여는 쪽이 있는지다.
    bool CanOpen(TypeId type) const noexcept;

    // type의 여는 쪽으로 id를 연다. 오류: 여는 쪽 없음 NotFound, 여는 함수의 오류.
    Result<void> Open(TypeId type, AssetId id) noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

private:
    friend class AssetOpenToken;

    struct Entry {
        uint64 handle = 0;
        AssetOpenerDesc desc;
    };

    void Release(uint64 handle) noexcept;
    const Entry* Find(TypeId type) const noexcept;

    Array<Entry> entries_;
    uint64 nextHandle_ = 1;
};

} // namespace rocks::editor
