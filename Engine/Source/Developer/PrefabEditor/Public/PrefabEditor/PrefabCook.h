#pragma once

#include <AssetCooker/CookProcessor.h>

// PrefabAsset 쿠킹 처리기다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절). PF8(쿠킹 평탄화)
// 전까지는 쿠킹을 거부한다 — 편집 본문(Editor 구성 graph)을 그대로 쿠킹 패키지에 담지 않는다
// (조용한 대체 없음).
//
// 사용 예(쿠커 처리기 묶음):
//   PrefabCookProcessor prefab;
//   if (auto registered = RegisterPrefabCookProcessor(&prefab, table); !registered) {
//       return registered;
//   }
namespace rocks {

// 프리팹 처리기 정체성이다(PF8이 출력 의미를 정하면 버전 Guid를 바꾼다).
inline constexpr NuggetProcessorId PrefabCookProcessorId{
    Guid{0x524f434b50524643ull, 0x0000000000000001ull},
    Guid{0x524f434b50524656ull, 0x0000000000000001ull}};

class ROCKS_PREFABEDITOR_API PrefabCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return PrefabCookProcessorId;
    }

    // 언제나 Unsupported와 Error 로그("Prefab cooking requires PF8 flattening")로 실패한다.
    // context.failure가 있으면 진단(코드 None·error Unsupported·asset = 대상)을 채운다.
    Result<void> Cook(CookContext& context) const noexcept override;
};

// state(PrefabCookProcessor*)를 PrefabAsset 처리기로 table에 등록한다. 처리기는 표보다 오래 산다.
// 오류: null state InvalidArgument, CookProcessorTable::Register의 오류(이미 등록 AlreadyExists
// 등).
ROCKS_PREFABEDITOR_API Result<void> RegisterPrefabCookProcessor(void* state,
                                                                CookProcessorTable& table) noexcept;

} // namespace rocks
