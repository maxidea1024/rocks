#pragma once

#include "ExchangeFieldReader.h"
#include "ExchangeMeshCommon.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Transform.h>
#include <UnrealExchange/ExchangeControlRig.h>

namespace rocks::exchange_detail {

inline constexpr LogCategory LogUnrealExchangeControlRig{"UnrealExchangeControlRig"};

// 교환 Control Rig 변환의 단계들이 함께 쓰는 문맥이다. 무엇이 문제인지는 로그에 적고, 경고와 오류의
// 번호는 ExchangeControlRigRow다.
struct ExchangeRigContext : ExchangeMeshContext {
    // 에셋의 UE 경로다.
    StringView asset;

    Result<void> CorruptRow(ExchangeControlRigRow row, StringView place) noexcept {
        Log::Error(LogUnrealExchangeControlRig,
                   "Unreal Control Rig {Asset}: {Place} has an invalid value", asset, place);
        return Corrupt(static_cast<uint64>(row));
    }

    // item은 문서를 가리키는 이름이고 reason은 로그에 적을 문장이다.
    Result<void> WarnItem(ExchangeControlRigRow row, StringView item, StringView reason) noexcept {
        Log::Warning(LogUnrealExchangeControlRig, "Unreal Control Rig {Asset}: {Item}: {Reason}",
                     asset, item, reason);
        return Warn(AssetDiagnosticCode::UnsupportedSetting, static_cast<uint64>(row), item);
    }

    ExchangeFieldReader MakeReader(ExchangeControlRigRow row, StringView place) noexcept {
        return ExchangeFieldReader(*this, asset, static_cast<uint64>(row), place);
    }

    // value가 배열이면 원소마다 read(원소, 번호) -> Result<void>를 부른다. 없는 값은 빈 배열이다.
    template <class Function>
    Result<void> ForEach(JsonValue value, ExchangeControlRigRow row, StringView place,
                         Function&& read) noexcept {
        if (!OptArray(value)) {
            return CorruptRow(row, place);
        }

        for (usize index = 0; value.IsValid() && index < value.Size(); ++index) {
            if (auto done = read(value.At(index), index); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    // UE FTransform을 읽는다. 없는 칸은 항등이다. 거짓이면 쓸 수 없는 칸이 있어 항등으로 두었다.
    static bool ReadTransform(JsonValue value, Transform3d& out) noexcept;
};

} // namespace rocks::exchange_detail
