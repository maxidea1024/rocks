#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialShaderBundleRecord.h>
#include <Object/AssetId.h>

// 쿠킹 실행 안 셰이더 묶음 표다(Docs/Design/MaterialSystem 12.8절 MS3d4 — 처리기가 이번 실행에서
// 만든 Record를 (AssetId, cookKey)로 두고, 셰이더 묶음 원천이 너겟보다 먼저 찾는다 — 너겟이
// 꺼졌거나 밀려도 이번에 쿠킹한 머티리얼은 다시 번역하지 않는다).
//
// 스레드: 쿠킹 실행기 스레드 전용이다(처리기 Cook과 단계 Run이 같은 스레드에서 차례로 돈다).
namespace rocks {

class ROCKS_MATERIALCOOK_API MaterialShaderBundleTable {
public:
    explicit MaterialShaderBundleTable(Allocator& allocator) noexcept;

    MaterialShaderBundleTable(const MaterialShaderBundleTable&) = delete;
    MaterialShaderBundleTable& operator=(const MaterialShaderBundleTable&) = delete;

    // (asset, cookKey)의 Record를 둔다(있으면 바꾼다 — record는 옮긴다). 오류: 할당 실패.
    Result<void> Put(AssetId asset, const ContentHash& cookKey,
                     MaterialShaderBundleRecord&& record) noexcept;

    // (asset, cookKey)의 Record다(없으면 null — 표가 살아 있고 Put하지 않는 동안 유효하다).
    const MaterialShaderBundleRecord* Find(AssetId asset,
                                           const ContentHash& cookKey) const noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        AssetId asset{};
        ContentHash cookKey{};
        UniquePtr<MaterialShaderBundleRecord> record;
    };

    Allocator* allocator_;
    Array<Entry> entries_;
};

} // namespace rocks
