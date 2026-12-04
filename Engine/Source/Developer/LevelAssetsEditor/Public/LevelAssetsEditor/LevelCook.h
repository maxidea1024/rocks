#pragma once

#include <AssetCooker/CookProcessor.h>

// LevelAsset 쿠킹 처리기다(Docs/Design/LevelPackage/04-CookDuplicateReferences.ko.md 4.1절 LP4).
// 에디터 본문을 정책 없는 임시 Registry로 해석해 Cooked 구성으로 다시 인코딩하고, 본문 Soft 쓰임을
// 쿠킹 색인으로 다시 분류해(2.4절 — EditorOnly 쓰임은 빠진다) 쿠킹 LevelAsset을 쓴다:
// - assetReferences = Hard 대상(쿠커가 연 의존 패키지의 객체 — import), softReferences = 다른 레벨·
//   LazyLoad 값, entityLevels = Cooked 본문에 남은 다른 Level 값의 행만, bodyTypes·bodySubobjects =
//   Cooked 지문, 본문 bulk는 sidecar(프로필이 sidecar를 만들지 않으면 패키지 안 — 3.4절).
// - 쓰기는 에디터 객체의 필드를 잠깐 쿠킹 값으로 바꾸고 쓴 뒤 되돌린다(성공·실패 모두 — 에디터
// 객체는
//   그대로다).
// - 없는 대상은 쿠킹 경고 MissingDependency(Required 쓰임이면 오류).
// EditorOnly 클래스 객체 빼기(World StripEditorOnlyLevelObjects)와 쿠킹 저장 검증(6.4절)은 World
// LP2w·LP3w가 생기면 해석과 인코딩 사이에 더한다(그 전에는 graph Exclude가 EditorOnly 클래스 객체를
// 빼고 참조를 null로 쓴다).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   LevelCookProcessor levelCook;
//   (void)RegisterLevelCookProcessor(&levelCook, table);
namespace rocks {

inline constexpr NuggetProcessorId LevelCookProcessorId{
    Guid{0x524f434b4c455643ull, 0x0000000000000001ull},
    Guid{0x524f434b4c455656ull, 0x0000000000000001ull}};

// GeneratedType<LevelAsset>에 등록한다. 한 스레드에서 쓴다(쿠킹 실행기와 같다). Cook 오류(진단은
// context.failure): 색인·의존 열기 없음 InvalidArgument, LevelAsset이 아님 TypeMismatch, 본문 해석
// 오류(CorruptPackage·UnsupportedVersion), Required 대상 없음 MissingDependency, 의존 열기 오류,
// 쓰기 오류, 할당 실패.
class ROCKS_LEVELASSETSEDITOR_API LevelCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return LevelCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;
};

// 쿠킹 처리기 등록이다(state = LevelCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_LEVELASSETSEDITOR_API Result<void>
RegisterLevelCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
