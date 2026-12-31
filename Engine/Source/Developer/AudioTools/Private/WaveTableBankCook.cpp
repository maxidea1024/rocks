#include <AudioTools/WaveTableBankCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

// WaveTable bank 쿠킹 처리기다(Docs/Design/AudioSystem 3.57.47절 f10b).
namespace rocks {

namespace {

Result<void> BankCookFail(const CookContext& context, AssetDiagnosticCode code,
                          ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

// 표 만들기 오류의 진단 코드다.
AssetDiagnosticCode BuildFailureCode(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::InvalidArgument:
        return AssetDiagnosticCode::InvalidSetting;
    case ErrorCode::NotReady:
    case ErrorCode::CorruptData:
        return AssetDiagnosticCode::InvalidSource;
    default:
        return AssetDiagnosticCode::None;
    }
}

Result<Span<const uint8>> ReadCookBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<PackageBulkSource*>(context)->ReadBulk(ref);
}

// 쓰기 Borrow 안에서 tables bulk를 교환한다.
Result<void> SwapBankTables(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle handle, BulkDataRef& tables) noexcept {
    auto borrowed = registry.ResolveForWrite<WaveTableBank>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const BulkDataRef held = value.Value()->tables;
    value.Value()->tables = tables;
    tables = held;
    return Result<void>::Success();
}

} // namespace

Result<void> WaveTableBankCookProcessor::Cook(CookContext& context) const noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return BankCookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return BankCookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<WaveTableBank>()) {
        return BankCookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    // 표를 만들어 tables byte로 쓴다.
    Array<uint8> bytes(allocator);
    {
        auto borrowed = registry.Resolve<WaveTableBank>(access, asset.Value());
        if (!borrowed) {
            return BankCookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto bank = borrowed.Value().Get();
        if (!bank) {
            return BankCookFail(context, AssetDiagnosticCode::None, bank.Error());
        }

        auto built = BuildWaveTableBankData(*bank.Value(), allocator, registry, access,
                                            context.bulkSource != nullptr ? &ReadCookBulk : nullptr,
                                            context.bulkSource);
        if (!built) {
            return BankCookFail(context, BuildFailureCode(built.Error()), built.Error());
        }

        if (auto encoded = EncodeWaveTableBankTables(*built.Value(), bytes); !encoded) {
            return BankCookFail(context, AssetDiagnosticCode::None, encoded.Error());
        }
    }

    // 쿠킹 값을 교환해 쓰고, 성공·실패 모두 다시 교환한다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    auto added = bulk.Add(bytes.View());
    if (!added) {
        return BankCookFail(context, AssetDiagnosticCode::None, added.Error());
    }

    BulkDataRef tables = added.Value();
    if (auto swapped = SwapBankTables(registry, access, asset.Value(), tables); !swapped) {
        return BankCookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    Result<void> cooked = WriteCookedPackage(write, 0);
    // 되돌리기 실패는 에디터 객체에 쿠킹 값이 남은 것이라 쓰기 오류보다 먼저 알린다.
    if (auto restored = SwapBankTables(registry, access, asset.Value(), tables); !restored) {
        return BankCookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked;
}

Result<void> RegisterWaveTableBankCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<WaveTableBank>(),
                          *static_cast<const WaveTableBankCookProcessor*>(state));
}

} // namespace rocks
