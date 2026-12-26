#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/ContentSignature.h>
#include <Config/CVar.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Object/ObjectRegistryOptions.h>

// EngineAssets 모듈 안에서 함께 쓰는 로그 범주, CVar와 예산 읽기다(Docs/Design/AssetSystem 11.8절
// 3).
namespace rocks::engine_assets_detail {

inline constexpr LogCategory LogEngineAssets{"EngineAssets"};

extern BootCVar<String> CookedRootVar;
extern BootCVar<String> RuntimeProfileVar;
extern BootCVar<int32> LoaderWorkersVar;
extern BootCVar<int32> IoWorkersVar;
extern BootCVar<int64> MaxPackagesInFlightVar;
extern BootCVar<int64> MaxTempBytesVar;
extern BootCVar<bool> EditorSourceVar;
extern CVar<double> PumpMillisecondsVar;
extern CVar<int64> PumpMaxUnitsVar;
extern CVar<int64> PumpMaxPostLoadsVar;
extern CVar<int64> PumpMaxDiscardsVar;
extern CVar<double> GcMillisecondsVar;
extern CVar<int64> GcMaxObjectsVar;
extern CVar<double> GcRetrySecondsVar;

// 밀리초 CVar 값을 ns로 바꾼다(소수 부분은 버린다).
uint64 MillisecondsToNanoseconds(double milliseconds) noexcept;
// 0이면 unlimited, 아니면 그 값이다(CVar 범위가 uint32 안이다).
uint32 CountOrUnlimited(int64 value, uint32 unlimited) noexcept;
// 지금 설정 snapshot의 Pump·GC 예산이다(게임 스레드 — 프레임마다 읽는다).
ROCKS_ENGINEASSETS_API AssetManagerPumpBudget ReadPumpBudget() noexcept;
ROCKS_ENGINEASSETS_API GcBudget ReadGcBudget() noexcept;

// SetContentTrust로 등록한 신뢰 정보다(없으면 null — 어느 스레드에서 불러도 된다).
const ContentTrust* RegisteredContentTrust() noexcept;

} // namespace rocks::engine_assets_detail
