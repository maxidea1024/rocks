#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssetsEditor/LevelCook.h>

#include "LevelComponentCook.h"
#include "LevelInstanceBounds.h"
#include "LevelStreamingCook.h"

// 스트리밍 레벨의 쿠킹이 Embedded 레벨 인스턴스의 안쪽 레벨을 바깥 레벨에 굽는다(Docs/Design/
// WorldStreaming 3.8절). 셀을 나누기 전에 안쪽 Actor·배치·스트리밍 행·componentData 행을 모두 바깥
// 레벨의 것으로 만들므로, 나누기와 인코딩은 안쪽 레벨을 모른다.
namespace rocks::level_detail {

// 굽는 레벨 에셋 하나다. 그 레벨을 가리키는 인스턴스가 함께 쓴다.
struct LevelEmbedSource {
    LevelEmbedSource(Allocator& allocator, const CookContext& outer,
                     Span<const LevelComponentDataCookerRow> cookers) noexcept
        : context(outer), host(context), types(allocator), subobjects(allocator), body(allocator),
          descriptors(allocator), embedded(allocator), standalone(allocator), entities(allocator),
          components(allocator, context, cookers) {
    }

    LevelEmbedSource(const LevelEmbedSource&) = delete;
    LevelEmbedSource& operator=(const LevelEmbedSource&) = delete;

    // 바깥 레벨의 문맥에서 entry·package·bulkSource만 이 레벨의 것이다. 진단과 쿠커의 읽기가 이
    // 레벨을 가리킨다.
    CookContext context;
    LevelStreamingCookHost host;
    // 풀린 본문과 그 표다.
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    Array<uint8> body;
    // 이 레벨의 지역 값이다.
    Array<StreamingActorDescriptor> descriptors;
    Array<LevelInstanceRow> embedded;
    Array<LevelInstanceRow> standalone;
    Array<LevelEntityLevel> entities;
    // 읽어 푼 componentData 행이다(바깥 레벨의 행 표가 byte와 경로를 빌린다).
    LevelComponentCookState components;
};

// 에디터 패키지에서 레벨 level의 값과 본문을 source에 읽는다(source.context의
// entry·package·bulkSource도 이 레벨의 것이 된다). cookComponents면 componentData 표의 사본을
// componentRows에 둔다(행 byte는 ReadLevelComponentCookRows가 읽는다). 아니면 행을 읽지 않고 Info만
// 남긴다. 오류(opened에 진단 코드를 둔다): 색인에 없음 NotFound, LevelAsset이 아님 TypeMismatch,
// 패키지 열기·bulk 읽기·본문 풀기 오류, 할당 실패.
Result<void> ReadLevelEmbedSource(AssetId level, bool cookComponents, LevelEmbedSource& source,
                                  Array<LevelComponentData>& componentRows,
                                  AssetDiagnostic& opened) noexcept;

// 레벨 하나에 굽는 상태다. 쿠킹 패키지를 다 쓸 때까지 산다.
struct LevelEmbedCookState {
    LevelEmbedCookState(Allocator& allocator, CookContext& cookContext,
                        LevelStreamingCookState& streamingState,
                        LevelComponentCookState& componentState,
                        Array<LevelEntityLevel>& entityRows) noexcept
        : context(&cookContext), streaming(&streamingState), components(&componentState),
          entities(&entityRows), embedded(allocator), standalone(allocator), sources(allocator),
          sourceIndices(allocator) {
    }

    // 바깥 레벨이다.
    CookContext* context = nullptr;
    LevelStreamingCookState* streaming = nullptr;
    LevelComponentCookState* components = nullptr;
    // 안쪽 레벨이 담은 따로 읽는 인스턴스의 행 상자다(3.10절).
    LevelInstanceBounds* bounds = nullptr;
    // 바깥 레벨의 다른 Level 행이다(안쪽 레벨의 행을 더한다 — entity 순으로 남긴다).
    Array<LevelEntityLevel>* entities = nullptr;
    // componentData 행을 쿠킹하는지다(쿠커가 없으면 행을 읽지 않는다).
    bool cookComponents = false;
    // 배치 쿠커를 부르는지다(Tryout은 배치를 저장한 대로 둔다).
    bool cookPlacements = true;
    Span<const LevelPlacementCookerRow> placementCookers;
    // 바깥 레벨의 LevelAsset::embeddedLevels와 standaloneLevels 사본이다. 스트리밍을 켜지 않은
    // 레벨도 채운다(본문과 대조한다).
    Array<LevelInstanceRow> embedded;
    Array<LevelInstanceRow> standalone;
    // 연 안쪽 레벨과, 레벨 id마다의 번호다.
    Array<UniquePtr<LevelEmbedSource>> sources;
    HashMap<AssetId, uint32, SeededHash<AssetId>> sourceIndices;
};

// LevelRecodeCells::embed다(user = LevelEmbedCookState*). level(Strip하고 배치를 고친 임시
// Registry의 바깥 Level)에서 Embedded 레벨 인스턴스 Actor를 빼고 안쪽 레벨을 그 자리에 합친다(중첩
// 포함). streaming의 스트리밍 행, components의 행, entities도 합친 레벨의 것이 되고, 합친
// 인스턴스를 streaming의 embeddedInstances에 더한다. 스트리밍을 켜지 않은 레벨은 그대로이고, 저장한
// 행이 없는 레벨 인스턴스가 있으면 Warning만 남긴다(그 레벨이 쿠킹 대상에서 빠질 수 있다).
//
// 오류(진단은 문제가 있는 레벨의 문맥 — Error 로그): 스트리밍 행이나 레벨 인스턴스 행이 본문과 다름
// CorruptData(StreamingDescriptorsStale), 자기를 담는 레벨 InvalidArgument(UnsupportedCycle),
// 중첩이 MaxEmbeddedLevelDepth를 넘음 CapacityExceeded, 뺀 Actor를 강하게 가리키는 Actor
// InvalidArgument, 쿠킹에서 뺀 레벨 InvalidArgument(NeverCookReferenced), socket이나 root 아닌
// Component에 붙은 Component Unsupported, 안쪽 레벨 열기·해석·검증 오류, 쿠커 오류, 객체 접근 오류,
// 할당 실패.
Result<void> EmbedLevelInstances(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle level, void* user) noexcept;

// 레벨 인스턴스가 겹칠 수 있는 깊이다(Prefab MaxPrefabEntityPathDepth와 같다).
inline constexpr usize MaxEmbeddedLevelDepth = 64;

} // namespace rocks::level_detail
