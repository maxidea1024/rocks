#pragma once

#include "SkyAir.h"
#include "SkyCloudMaterial.h"
#include "SkyLayer.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Renderer/VolumetricCloudColumn.h>
#include <Renderer/VolumetricCloudColumnSegment.h>

namespace rocks::bake_extract {

// 하늘 cube의 한 면을 덮는 구름 기둥들이다(Docs/Design/Ignis 14.13.5절). 격자의 칸마다 광선 하나를
// 끝까지 추적해 두고, 임의의 방향과 거리에서 그 앞의 구름을 읽는다. 면을 바꾸면 앞 면의 기둥은
// 버린다.
//
// 스레드: Trace는 게임 스레드에서, Front는 Trace 사이에 여러 스레드에서 부른다.
class SkyCloudColumns {
public:
    // resolution은 cube 한 변이다. 격자는 256을 넘지 않는다(결정 IGD90).
    SkyCloudColumns(ExtractState& state, const SkyAir& air, uint32 resolution) noexcept;

    // 한 면이 드는 가장 큰 byte다. sampleCount는 광선 하나의 최대 표본 수다.
    uint64 WorkingBytes(double sampleCount, bool hasTargets) const noexcept;

    // 면 하나를 추적한다. input은 방향을 뺀 추적 입력이다. hasTargets면 거리마다의 공중 원근도
    // 담는다 (먼 표면이 구름을 자른다). 머티리얼 평가 실패는 진단이고 성공을 돌려준다. 오류: 할당
    // 실패, 취소.
    Result<void> Trace(SkyCloudMaterial& material, const render::VolumetricCloudTraceInput& input,
                       uint32 face, bool hasTargets) noexcept;

    // 지금 면 쪽 direction(단위 벡터)으로 distance(cm) 앞에 있는 구름이다. 구름에 덮인 대기와
    // 안개를 담고 있다.
    SkyLayer Front(const Vec3d& direction, double distance) const noexcept;

private:
    // 격자의 가로줄 하나다.
    struct Row {
        explicit Row(Allocator& allocator) noexcept
            : columns(allocator), segments(allocator), aerial(allocator) {
        }

        Row(Row&&) noexcept = default;
        Row& operator=(Row&&) noexcept = default;

        Array<render::VolumetricCloudColumn> columns;
        // 기둥들이 나눠 쓰는 구간이다.
        Array<render::VolumetricCloudColumnSegment> segments;
        // 기둥마다 aerialStride_개의 공중 원근(휘도, 투과율)이다: 기둥 끝의 것, 그다음은 추적
        // 구간을 고르게 나눈 자리의 것이다.
        Array<Vec4> aerial;
    };

    uint32 AerialStride(bool hasTargets) const noexcept;
    Vec3d ColumnDirection(uint32 x, uint32 y) const noexcept;
    Result<void> TraceRow(render::VolumetricCloudMedium& medium,
                          const render::VolumetricCloudTraceInput& input, uint32 y) noexcept;
    // segments는 줄의 구간 전체다.
    void FillAerial(Row& row, uint32 x, const Vec3d& direction,
                    Span<const render::VolumetricCloudColumnSegment> segments) const noexcept;
    SkyLayer AerialOf(const Row& row, uint32 x, double distance, bool isWhole) const noexcept;
    // 기둥 하나에서 distance 앞의 구름이다.
    SkyLayer ColumnFront(uint32 x, uint32 y, double distance) const noexcept;

    ExtractState& state_;
    const SkyAir& air_;
    // 격자 한 변이다.
    uint32 side_;
    uint32 face_ = 0;
    uint32 aerialStride_ = 0;
    double stopThreshold_ = 0.0;
    Array<Row> rows_;
};

} // namespace rocks::bake_extract
