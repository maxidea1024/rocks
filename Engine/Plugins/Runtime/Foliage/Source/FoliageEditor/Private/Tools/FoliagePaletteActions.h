#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageType.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

struct FoliageToolContext;

// 팔레트의 줄에 하는 일이다(Docs/Design/Foliage 11.9절, 11.10절). 하나가 되돌리기 하나다. 하지 못한
// 까닭은 알린다. 지우기 전에 묻는 것은 화면이 한다.
//
// Replace는 새 타입의 값을 읽을 때까지 기다린다. NeedsTick이 참인 동안 Tick을 부른다.
//
// 수명: context를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliagePaletteActions {
public:
    explicit FoliagePaletteActions(FoliageToolContext& context) noexcept : context_(context) {
    }

    FoliagePaletteActions(const FoliagePaletteActions&) = delete;
    FoliagePaletteActions& operator=(const FoliagePaletteActions&) = delete;

    // types를 팔레트에 더하고 켠다. 이미 있는 것은 켜기만 한다. 하지 못했으면 거짓이다.
    bool Add(Span<const SoftObjectRef<FoliageType>> types) noexcept;
    // types를 팔레트에서 빼고 놓인 것도 지운다.
    void Remove(Span<const AssetId> types) noexcept;
    // from의 놓인 식생을 모두 to로 바꾸고, 팔레트에서도 바꾼다. from에 든 to는 지나간다.
    void Replace(Span<const AssetId> from, const SoftObjectRef<FoliageType>& to) noexcept;

    // --- 액터 타입에만 듣는다. 다른 타입은 지나간다.

    // 놓인 액터를 에셋의 지금 값에 맞춘다.
    void UpdateActors(Span<const AssetId> types) noexcept;
    // 레벨에 놓인 같은 클래스의 Actor를 모두 식생으로 넣는다.
    void IncludeActors(Span<const AssetId> types) noexcept;
    // 놓인 식생을 모두 보통 Actor로 남긴다.
    void ExcludeActors(Span<const AssetId> types) noexcept;

    // --- 고르기

    // types의 놓인 식생을 앞서 고른 것에 더하거나 뺀다.
    void SelectInstances(Span<const AssetId> types, bool isSelected) noexcept;
    // 고른 식생의 타입을 out 뒤에 붙인다. 오류: 할당 실패.
    Result<void> AppendSelectedTypes(Array<AssetId>& out) const noexcept;

    bool NeedsTick() const noexcept {
        return !replacement_.IsNull();
    }

    void Tick() noexcept;

    // 기다리던 Replace를 버린다.
    void Forget() noexcept;

private:
    // title의 되돌리기 안에서 work를 부른다. work는 바꾼 것이 있는지(Result<bool>)를 답한다. 바꾼
    // 것이 없거나 실패하면 되돌린다. 실패만 거짓이고, 까닭을 알렸다. what은 로그의 말이다.
    template <class Work>
    bool Run(StringView title, StringView what, const Work& work) noexcept;
    void RunReplace() noexcept;
    bool IsEnabled(Span<const AssetId> types) const noexcept;

    FoliageToolContext& context_;
    // Replace가 기다리는 새 타입이다. 없으면 빈 참조다.
    SoftObjectRef<FoliageType> replacement_{FoliageAllocator()};
    Array<AssetId> replaced_{FoliageAllocator()};
    // 새 타입이 목록에 없던 것인지다. 그러면 켜고 끈 것도 옮긴다.
    bool isReplacementNew_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
