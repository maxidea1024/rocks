#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <LevelAssetsEditor/LevelComponentCookInput.h>
#include <Meta/TypeSchema.h>

// 레벨 componentData 행의 형별 쿠커다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절 —
// LevelPlacementCooker와 같은 꼴). 쿠킹 패키지는 편집 원천을 담지 않으므로, 행마다 그 노드 형의
// 쿠커가 에디터 byte(native 편집 데이터)에서 쿠킹 byte를 만든다(예: 지형 렌더 데이터·충돌). 쿠킹
// byte는 레벨 로드가 편입 전에 그 형의 ReadCookedLevelData hook에 넘긴다(7.6절 — 쿠커 형에 hook이
// 없으면 쿠킹이 Unsupported로 실패한다). 쿠커는 LevelCookProcessor::AddComponentDataCooker로 건다.
// 쿠커는 노드 형부터 base 사슬로 찾는다(파생 형도 base 쿠커로 쿠킹된다).
//
// 사용 예(구현):
//   class MyComponentCooker final : public LevelComponentDataCooker {
//       Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
//                                  const AssetIndex& index) const noexcept override {
//           writer.WriteU32(MyCookedFormatVersion);   // 쿠킹 byte 판
//           return Result<void>::Success();
//       }
//       Result<void> WriteComponentKey(NuggetKeyWriter& writer,
//                                      const LevelComponentCookInput& input) const noexcept
//                                      override;
//       Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
//                                  Array<uint8>& out) const noexcept override;
//   };
namespace rocks {

// componentData 행 쿠커다. 쿠킹 실행기 스레드(Registry 소유 스레드) 전용이다. 임시 Registry에
// Sparks runtime이 묶인 구간에서 불리므로(03-SaveLoad.ko.md 3.7절) 쿠커 안에서 다른 임시 Registry
// 본문 작업(레벨·prefab 본문 해석)을 열지 않는다.
//
// 쿠킹 byte는 접속할 때 견주는 콘텐츠 해시에 들지 않는다(Docs/Design/GameNetworking 6.69절). 서버와
// 클라이언트의 것이 달라도 접속되므로, 두 쪽이 같아야 하는 값은 여기가 아니라 노드의 필드에 둔다.
class LevelComponentDataCooker {
public:
    virtual ~LevelComponentDataCooker() = default;

    // 참이면 편집 행이 없는 노드도 쿠킹한다. 처리기는 Cooked 본문에 실린 노드 가운데 이 쿠커에
    // 걸리는 형이고 행이 없는 것마다 빈 행(bytes 없음, hash 0, rowIndex
    // LevelComponentDataNoRow)으로 WriteComponentKey와 CookComponent를 부른다. 리플렉션 값과 의존
    // 에셋만으로 쿠킹 byte를 만드는 형이 쓴다. 저장할 편집 소스가 없으므로 노드가 빈 편집 데이터를
    // 저장하게 하지 않는다. context는 언제나 쿠킹하는 레벨의 것이다(구운 안쪽 레벨의 노드도 같다).
    // 기본은 거짓이다.
    virtual bool CooksWithoutEditData() const noexcept {
        return false;
    }

    // 레벨 level의 cookKey 유도 입력을 writer에 쓴다(LevelCookProcessor::WriteDerivedKey가 그 형
    // Guid 뒤에 부른다). 색인만 본다 — 쿠커 설정·쿠킹 byte 판을 쓴다(판이 바뀌면 레벨이 다시
    // 쿠킹된다). 행 너겟 키에도 같은 출력이 들어간다(설정이 바뀌면 행 너겟도 모두 놓친다 — 같은
    // 입력에 같은 byte를 써야 한다). 오류는 그대로 키 유도 실패, 행 너겟 키에서는 그 행 쿠킹
    // 실패다.
    virtual Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                                       const AssetIndex& index) const noexcept = 0;

    // 이 레벨에 굽는 다른 레벨 embedded의 추가 cookKey 입력을 쓴다(WriteLevelKey(embedded) 뒤에
    // 부른다). 레벨의 cookKey는 자기 Hard 의존의 수정은 따르지만 embedded의 의존은 따르지 않는다.
    // 쿠커가 의존 에셋의 내용을 읽어 행을 만들거나 거부하면, 읽는 에셋의 지문을 여기에 쓴다(색인만
    // 본다). 행 너겟 키에는 들지 않는다: 그쪽은 WriteComponentKey가 쓴다. 기본은 쓰는 것이 없다.
    // 오류는 키 유도 실패다.
    virtual Result<void> WriteEmbeddedLevelKey(NuggetKeyWriter& writer,
                                               const AssetIndexEntry& embedded,
                                               const AssetIndex& index) const noexcept {
        (void)writer;
        (void)embedded;
        (void)index;
        return Result<void>::Success();
    }

    // 행 하나의 너겟 키 입력을 쓴다(7.5절). 처리기가 앞에 처리기 머리·노드 형·쿠커 형·프로필
    // 설정·이 쿠커의 WriteLevelKey 출력·자기 에디터 byte hash를 쓰고, 쿠커는 그 밖에 쿠킹 결과가
    // 기대는 입력을 모두 쓴다: 이웃 행 hash와 없음 표지, 읽는 노드 리플렉션 값(과 그 값이 가리키는
    // 에셋), 읽는 에셋마다의 지문(input.index의 fingerprint — 의존의 의존처럼 간접으로 읽는 에셋
    // 포함). 너겟 캐시가 있을 때만 CookComponent 전에 불린다(적중이면 CookComponent는 불리지
    // 않는다). 빠진 입력은 낡은 쿠킹 byte의 재사용이다. 오류는 그 행 쿠킹 실패다(처리기 진단 —
    // context가 없으므로 진단을 둘 수 없다).
    virtual Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                           const LevelComponentCookInput& input) const noexcept = 0;

    // 행 하나를 쿠킹해 out(빈 배열로 온다)에 쓴다. out을 비워 두면 쿠킹 패키지에 그 행이 없다.
    // 실패하면 그 오류를 돌려준다 — 레벨 쿠킹이 실패한다. 진단을 두려면 context.failure의 code나
    // error를 채운다(related = 원인 에셋 등). 처리기가 error를 돌려준 오류로 맞추고 asset = 레벨,
    // detail = 행 색인을 채운다. 두지 않으면 처리기가 진단을 만든다. 처리기는 부르기 전과 성공한
    // 뒤에 진단을 비운다(성공 경로의 진단은 남지 않는다).
    virtual Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                                       Array<uint8>& out) const noexcept = 0;

    // 행 하나의 쿠킹 byte를 정한 뒤 한 번 불린다. 새로 구웠든 행 너겟에 있던 것이든 같다. byte가
    // 비면 부르지 않는다. 쿠킹은 됐지만 사용자가 알아야 할 것(빠진 형상 등)을 bytes에서 읽어
    // context.warnings에 둔다. CookComponent에서 알리면 너겟이 적중한 쿠킹은 조용하다. 기본은 하는
    // 것이 없다. 오류는 그 행 쿠킹 실패다.
    virtual Result<void> ReportCooked(CookContext& context, const LevelComponentCookInput& input,
                                      Span<const uint8> bytes) const noexcept {
        (void)context;
        (void)input;
        (void)bytes;
        return Result<void>::Success();
    }
};

// 노드 형 하나와 그 쿠커다(LevelCookProcessor가 TypeId 순으로 든다). cooker는 처리기보다 오래
// 산다.
struct LevelComponentDataCookerRow {
    TypeId type{};
    const LevelComponentDataCooker* cooker = nullptr;
};

} // namespace rocks
