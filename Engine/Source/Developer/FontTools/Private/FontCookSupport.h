#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <Object/ObjectRegistry.h>

// 글꼴 쿠킹 처리기들이 함께 쓰는 것이다(Docs/Design/Font 14.5절, 15.3절).
namespace rocks::font_cook {

// 실패 진단을 채우고 error를 돌려준다. 할당 실패의 진단 코드는 늘 None이다.
Result<void> Fail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail = 0) noexcept;

// 쿠킹하는 패키지의 대표 에셋이다. 타입이 type이 아니면 TypeMismatch다. 실패의 진단까지 남긴다.
Result<ObjectHandle> FindAsset(const CookContext& context, TypeId type) noexcept;

// 로그에 적는 에셋 경로다.
StringView AssetPath(const CookContext& context) noexcept;

// ref의 bulk를 읽는다. 결과는 scratch나 bulk 원본의 것이라 원본을 다시 부를 때까지 유효하다.
// 실패의 진단까지 남긴다.
Result<Span<const uint8>> ReadBulk(const CookContext& context, const BulkDataRef& ref,
                                   Array<uint8>& scratch) noexcept;

// source에서 읽은 bytes를 placement에 더하고 그 ref를 준다. 화면이 없는 프로파일이면 빈 ref다.
// 읽은 byte가 source와 다르면 CorruptData다. 실패의 진단까지 남긴다.
Result<BulkDataRef> PlaceBulk(const CookContext& context, const BulkDataRef& source,
                              Span<const uint8> bytes, PackageBulkPlacement placement,
                              CookChainedBulkSource& bulk) noexcept;

// asset(타입 T)의 field 값이다.
template <class T>
Result<BulkDataRef> BulkField(const CookContext& context, ObjectHandle asset,
                              BulkDataRef T::* field) noexcept {
    auto borrowed = context.registry->Resolve<T>(context.access, asset);
    if (!borrowed) {
        return Result<BulkDataRef>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? Result<BulkDataRef>::Success(value.Value()->*field)
                 : Result<BulkDataRef>::Failure(value.Error());
}

template <class T>
Result<void> SetBulkField(const CookContext& context, ObjectHandle asset, BulkDataRef T::* field,
                          const BulkDataRef& ref) noexcept {
    auto borrowed = context.registry->ResolveForWrite<T>(context.access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    value.Value()->*field = ref;
    return Result<void>::Success();
}

// field의 bulk를 placement에 둔 쿠킹 패키지를 쓴다. source는 field의 지금 값이고 bytes는 그것을
// 읽은 것이다. 에디터 객체의 field는 쓰는 동안만 바꾸고, 성공과 실패 모두 되돌린다. 실패의 진단까지
// 남긴다.
//
// 사용 예:
//   return WriteWithBulk(context, asset, &TextLibraryData::data, source, bytes,
//                        PackageBulkPlacement::Package);
template <class T>
Result<void> WriteWithBulk(const CookContext& context, ObjectHandle asset, BulkDataRef T::* field,
                           const BulkDataRef& source, Span<const uint8> bytes,
                           PackageBulkPlacement placement) noexcept {
    CookChainedBulkSource bulk(*context.allocator, context.bulkSource);
    auto placed = PlaceBulk(context, source, bytes, placement, bulk);
    if (!placed) {
        return Result<void>::Failure(placed.Error());
    }

    if (auto set = SetBulkField(context, asset, field, placed.Value()); !set) {
        return Fail(context, AssetDiagnosticCode::None, set.Error());
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    const Result<void> cooked = DefaultCookProcessor().Cook(write);
    // 되돌리지 못하면 에디터 객체가 쿠킹의 ref를 쥔 채 남으므로 쓰기 오류보다 먼저 알린다.
    if (auto restored = SetBulkField(context, asset, field, source); !restored) {
        return Fail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked ? Result<void>::Success() : Result<void>::Failure(cooked.Error());
}

} // namespace rocks::font_cook
