#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_retarget_test {

// UE가 남긴 리타기팅 결과다(Docs/Design/UnrealExchange 26.7절 — URocksExportGoldenLibrary::
// WriteRetargetPoses). 모든 변환은 component 공간이다.
struct ExchangeRetargetGoldenPoses {
    struct Pose {
        explicit Pose(Allocator& allocator) noexcept : bones(allocator) {
        }

        uint32 frame = 0;
        Array<Transform3d> bones;
    };

    static constexpr int32 NoSolver = -1;

    // 켠 op과 솔버만 다른 한 번의 재생이다.
    struct Run {
        explicit Run(Allocator& allocator) noexcept
            : name(allocator), ops(allocator), profile(allocator), poses(allocator),
              goals(allocator) {
        }

        // op의 이름이 목록에 있는지다. Poses는 늘 켜져 있다.
        bool Has(StringView op) const noexcept;

        String name;
        // 쉼표로 나눈 이름이다.
        String ops;
        // 켠 프로필이나 오버라이드 묶음이다. 비면 아무것도 켜지 않았다.
        String profile;
        // 켠 솔버 하나의 번호다. NoSolver면 모두 껐다.
        int32 solver = NoSolver;
        Array<Pose> poses;
        // op들이 정한 목표다(Hand, Foot, Knee 차례). IK op을 켠 때만 있다.
        Array<Pose> goals;
    };

    explicit ExchangeRetargetGoldenPoses(Allocator& allocator) noexcept
        : source(allocator), runs(allocator) {
    }

    // 저장소의 GoldenRetargetPoses.txt를 읽는다. 모르는 줄이나 이어지지 않는 본 번호가 있으면
    // 거짓이다.
    bool Read(Allocator& allocator) noexcept;

    // 넣을 원본의 pose다. 프레임마다 하나다.
    Array<Pose> source;
    Array<Run> runs;
};

} // namespace rocks::exchange_retarget_test
