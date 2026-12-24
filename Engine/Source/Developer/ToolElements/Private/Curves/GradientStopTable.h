#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/GradientSources.h>
#include <ToolElements/Curves/GradientStopMark.h>

namespace rocks::ui {

inline constexpr usize GradientChannelCount = 4;
inline constexpr usize GradientAlphaChannel = 3;

// 네 곡선에서 정지점을 뽑아 둔다(Docs/Design/UiToolkit 53.12.6절). 채널 번호는 R·G·B·A가 0–3이다.
//
// 사용 예:
//   (void)table.SetSources(sources);
//   if (table.Sync()) { Redraw(table.Stops(GradientStopKind::Color)); }
class GradientStopTable {
public:
    explicit GradientStopTable(Allocator& allocator) noexcept;

    // 소스를 바꾸고 읽는다. 실패하면 앞 소스 그대로다. 오류: R·G·B 가운데 일부만 있거나 A만
    // 있으면 InvalidArgument, 읽기 오류.
    Result<void> SetSources(const GradientSources& sources) noexcept;
    bool HasSources() const noexcept;
    bool HasAlpha() const noexcept;
    CurveSource* Source(usize channel) const noexcept;
    Span<const CurveKeyView> Keys(usize channel) const noexcept;
    // 그 줄을 고칠 수 있는지다(소스가 모두 있고 읽기 전용이 아니다).
    bool IsEditable(GradientStopKind kind) const noexcept;

    // 바뀐 소스를 다시 읽는다. 바뀌었으면 참이다. 읽지 못하면 로그를 남기고 다음에 다시 읽는다.
    bool Sync() noexcept;

    // 시간 순서다. 다음 Sync까지 유효하다.
    Span<const GradientStopMark> Stops(GradientStopKind kind) const noexcept;
    // 짝이 없어 정지점이 되지 못한 색 키가 있는지다.
    bool HasUnpairedKeys() const noexcept;
    // 보이는 색이다. 불투명도 키가 하나도 없으면 불투명이다.
    LinearColor ColorAt(double time) const noexcept;

private:
    struct Channel {
        explicit Channel(Allocator& allocator) noexcept : keys(allocator) {
        }

        CurveSource* source = nullptr;
        uint64 revision = 0;
        bool read = false;
        Array<CurveKeyView> keys;
    };

    static Result<void> Read(Channel& channel) noexcept;
    Result<void> BuildStops() noexcept;

    Allocator& allocator_;
    Channel channels_[GradientChannelCount];
    Array<GradientStopMark> color_;
    Array<GradientStopMark> opacity_;
    bool unpaired_ = false;
};

} // namespace rocks::ui
