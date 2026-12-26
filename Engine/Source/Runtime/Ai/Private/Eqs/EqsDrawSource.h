#pragma once

#include <Object/ObjectHandle.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/DebugTextSource.h>

namespace rocks {

class World;

namespace detail {

// EqsDrawComponent의 디버그 그리기 공급자다. component가 World에 등록된 동안만 있다.
class EqsDrawSource final : public DebugDrawSource, public DebugTextSource {
public:
    EqsDrawSource(World& world, ObjectHandle component) noexcept;
    // World의 공급자 목록에서 빠진다.
    ~EqsDrawSource();

    EqsDrawSource(const EqsDrawSource&) = delete;
    EqsDrawSource& operator=(const EqsDrawSource&) = delete;

    // World의 공급자 목록에 든다. 그리는 Subsystem이 없는 World에서는 그만큼 빠진다.
    void Attach() noexcept;

    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;
    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    World& world_;
    ObjectHandle component_;
    bool drawsLines_ = false;
    bool drawsText_ = false;
};

} // namespace detail

} // namespace rocks
