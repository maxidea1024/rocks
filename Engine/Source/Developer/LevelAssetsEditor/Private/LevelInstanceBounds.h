#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <LevelAssets/LevelInstanceRow.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <Object/AssetId.h>

// 따로 읽는 레벨 인스턴스의 스트리밍 행 상자다(Docs/Design/WorldStreaming 3.10절). 저장할 때 안쪽
// 레벨은 다른 Level이라 인스턴스 행에는 자기 자리의 점만 있다. 셀을 고르기 전에 안쪽 레벨의 크기로
// 바꾼다.
namespace rocks::level_detail {

// 안쪽 레벨 좌표의 상자를 transform으로 옮긴 상자다. 배율이 한 값이면 옮긴 내용을 담는다. 편입
// 규칙은 Component의 위치와 scale을 성분별로 곱하므로, 비균등 scale이면 가장 큰 배율로 넓혀
// 어림한다. 상자만으로는 Component의 pivot을 알 수 없어, 내용이 pivot에서 먼 Component는 벗어날 수
// 있다.
BoxSphereBounds<double> PlaceLevelBox(const Transform& transform, const Vec3d& low,
                                      const Vec3d& high) noexcept;

// 레벨 하나를 쿠킹하는 동안 안쪽 레벨의 상자를 계산해 기억한다. outer는 바깥 레벨의 문맥이고(안쪽
// 레벨을 여는 길과 진단의 자리) 이 객체보다 오래 살아야 한다.
//
// 사용 예:
//   LevelInstanceBounds bounds(allocator, context);
//   if (auto widened = bounds.Widen(level, standaloneLevels, descriptors); !widened) {
//       return widened;
//   }
class LevelInstanceBounds {
public:
    LevelInstanceBounds(Allocator& allocator, CookContext& outer) noexcept
        : allocator_(allocator), outer_(outer), boxes_(allocator), warned_(allocator) {
    }

    LevelInstanceBounds(const LevelInstanceBounds&) = delete;
    LevelInstanceBounds& operator=(const LevelInstanceBounds&) = delete;

    // rows에서 instances(entity = 행의 entity)의 행 상자를 안쪽 레벨의 상자로 바꾼다. 크기가 있는
    // 행이면(배치가 펼친 다른 Actor) 합친다. 안쪽 레벨이 다시 담은 레벨도 센다.
    //
    // 색인에 없는 레벨, 빈 레벨, 실행 때 읽지 못하는 자리(scale 0)의 인스턴스는 점을 그대로 둔다.
    // 자기로 돌아오는 레벨과 스트리밍을 켠 레벨은 실행 때 읽지 않으므로 레벨마다 한 번 Warning을
    // 남기고 세지 않는다.
    //
    // 오류(바깥 레벨의 진단·Error 로그): 스트리밍 행이 없는 안쪽 레벨이나 행이 없는 인스턴스
    // CorruptData(StreamingDescriptorsStale — related = 다시 저장할 레벨), 중첩이
    // MaxLevelDepth를 넘거나 고리를 MaxCyclicMeasures번 넘게 다시 셈 CapacityExceeded, 안쪽 레벨
    // 열기 오류, 할당 실패.
    Result<void> Widen(AssetId owner, Span<const LevelInstanceRow> instances,
                       Span<StreamingActorDescriptor> rows) noexcept;

    // 레벨 인스턴스가 겹칠 수 있는 깊이다(MaxEmbeddedLevelDepth와 같다).
    static constexpr usize MaxLevelDepth = 64;
    // 고리에 든 레벨의 상자는 어느 레벨 안에 있는지에 달려 다시 센다. 서로 얽힌 레벨이 많으면 그
    // 수가 지수로 늘므로 여기서 멈춘다.
    static constexpr usize MaxCyclicMeasures = 4096;

private:
    enum class BoxState : uint8 {
        None,
        // 계산하는 중이다(다시 만나면 고리다).
        Open,
        Known,
        // 고리에 든 레벨을 바깥 레벨 바로 아래에서 센 것이다. 다른 레벨 안에서는 쓰지 않는다.
        KnownAtTop,
    };

    // 건너뛴 조상이 없다는 깊이다.
    static constexpr usize NoCut = NumericLimits<usize>::Max();

    struct LevelBox {
        Vec3d low;
        Vec3d high;
        // 자리가 있는 행이 하나라도 있는지다.
        bool filled = false;
        BoxState state = BoxState::None;
        // 계산하는 중이면 그 깊이다.
        usize depth = 0;
    };

    // 안쪽 레벨의 표 사본이다.
    struct LevelRows {
        explicit LevelRows(Allocator& allocator) noexcept
            : descriptors(allocator), instances(allocator) {
        }

        Array<StreamingActorDescriptor> descriptors;
        // 굽는 것과 따로 읽는 것 모두다.
        Array<LevelInstanceRow> instances;
        bool found = false;
        // 스트리밍 레벨은 주 Level로만 읽는다(LevelLoader).
        bool streaming = false;
    };

    static void Add(LevelBox& box, const Vec3d& low, const Vec3d& high) noexcept;
    Result<void> BoxOf(AssetId owner, AssetId level, LevelBox& out) noexcept;
    Result<void> Measure(AssetId owner, AssetId level, LevelBox& box) noexcept;
    // 레벨마다 한 번만 알리도록 level을 적는다. 처음이면 참이다.
    Result<bool> NoteOnce(AssetId level) noexcept;
    Result<void> Read(AssetId level, LevelRows& out) noexcept;
    Result<void> Fail(AssetId level, AssetDiagnosticCode code, ErrorCode error) noexcept;
    Result<void> Stale(AssetId level) noexcept;

    Allocator& allocator_;
    CookContext& outer_;
    HashMap<AssetId, LevelBox, SeededHash<AssetId>> boxes_;
    HashSet<AssetId, SeededHash<AssetId>> warned_;
    usize depth_ = 0;
    // 지금 세는 레벨 아래에서 건너뛴 조상 가운데 가장 얕은 깊이다.
    usize cut_ = NoCut;
    usize cyclicMeasures_ = 0;
};

} // namespace rocks::level_detail
