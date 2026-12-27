#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <World/World.h>

// 레벨 저장이 적는 월드 스트리밍 정보다(Docs/Design/WorldStreaming 2.5절).
// SaveLevel·SaveLevelCopy가 함께 쓴다.
namespace rocks::level_detail {

// 저장할 스트리밍 정보다.
struct LevelStreamingDraft {
    explicit LevelStreamingDraft(Allocator& allocator) noexcept
        : descriptors(allocator), layers(allocator), embeddedLevels(allocator),
          standaloneLevels(allocator) {
    }

    // WorldSettings::streaming.enabled다(LevelAsset::streaming).
    bool enabled = false;
    // 저장 Actor·배치마다의 행이다(StreamingDescriptorLess 순).
    Array<StreamingActorDescriptor> descriptors;
    // 맵 설정과 Actor가 가리키는 층 에셋 id다((high, low) 순·중복 없음).
    Array<AssetId> layers;
    // 굽는 레벨 인스턴스 행이다(entity 순).
    Array<LevelInstanceRow> embeddedLevels;
    // 따로 읽는 레벨 인스턴스 행이다(StandaloneLevelRowLess 순).
    Array<LevelInstanceRow> standaloneLevels;
};

// level(편집 World의 안전 지점 — 배치 동기화와 저장 검증을 지난 뒤)의 스트리밍 정보를 out에
// 만든다. 배치 원소의 인스턴스 Guid는 hooks의 LevelPlacementRemapExtension으로 읽는다. World를
// 바꾸지 않는다. asset은 로그용이다.
//
// 메시 정보가 아직 오지 않은 Component의 크기는 packages에서 그 메시를 잠깐 열어 읽는다(2.5.1절).
// 읽지 못한 메시는 한 줄로 알리고 그 Component를 상자에서 뺀다.
//
// 위치를 알 수 없는 공간 로드 Actor(root 없음·유한하지 않은 bounds)와 펼치지 못한 배치는 공간
// 로드를 끈 행으로 적고 한 줄로 알린다(스트리밍을 켠 레벨은 Warning, 아니면 Info). 인스턴스 hook이
// 없는 배치 원소는 행을 만들지 못한다(타입마다 Warning).
//
// 오류: 객체 접근 오류, 참조 모으기 오류(CollectActorReferences), 이름 조회 오류, 할당 실패.
Result<void> DraftLevelStreaming(Allocator& allocator, World& world, ObjectHandle level,
                                 AssetId asset, EditorPackageSet& packages,
                                 const AssetTypeHookTable* hooks,
                                 LevelStreamingDraft& out) noexcept;

// 레벨 에셋 asset에 저장된 스트리밍 정보를 out에 복사한다. 쿠킹이 읽는 값이다. asset은 packages에
// 열려 있어야 한다. out.layers는 비운다(층 에셋은 저장할 때 보았다).
//
// 오류: 열려 있지 않음 NotReady, 레벨 에셋이 아님 TypeMismatch, 객체 접근 오류, 할당 실패, 에디터
// 데이터가 없는 구성 Unsupported.
Result<void> ReadSavedLevelStreaming(EditorPackageSet& packages, AssetId asset,
                                     LevelStreamingDraft& out) noexcept;

// layers가 모두 월드 층 에셋(WorldLayerAsset)인지 set의 색인으로 본다. 색인에 없는 대상은
// 넘어간다(의존 표가 없는 대상으로 이미 알린다). 오류: 다른 타입 TypeMismatch(Error 로그 — wrong에
// 그 에셋), 색인 조회 오류.
Result<void> CheckWorldLayerAssets(EditorPackageSet& set, AssetId asset, Span<const AssetId> layers,
                                   AssetId& wrong) noexcept;

} // namespace rocks::level_detail
