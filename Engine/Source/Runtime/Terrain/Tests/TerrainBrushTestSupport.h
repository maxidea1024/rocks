#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// C++ 파생 스크립트 brush와 그 등록이다(Docs/Design/Terrain 18장 시험).
namespace rocks::test {

class TestTerrainBrush final : public TerrainBrush {
    ROCKS_NATIVE_TYPE(TestTerrainBrush, TerrainBrush, 0x7465727261627273ull, 0x9d41c7f05e2ab836ull)

public:
    explicit TestTerrainBrush(Allocator& allocator) noexcept : TerrainBrush(allocator) {
    }

    uint32 placed = 0;
    uint32 initialized = 0;
    uint32 rendered = 0;
    uint32 ticked = 0;
    // EditorTick이 받은 시간의 합이다.
    double tickedSeconds = 0.0;
    // EditorTick이 돌려줄 오류다.
    ErrorCode tickError = ErrorCode::None;
    // EditorTick이 자리를 이만큼 옮긴다.
    double tickMove = 0.0;
    // OnPlaced가 돌려줄 오류다.
    ErrorCode placedError = ErrorCode::None;
    // OnPlaced가 켤 값이다.
    bool affectsHeight = true;
    RenderTargetRef seenInput;
    RenderTargetRef seenOutput;
    // RenderLayer가 부른다. 비었으면 아무것도 그리지 않는다.
    Function<Result<void>(TestTerrainBrush&, const TerrainBrushLayer&)> onRender;

protected:
    Result<void> OnPlaced() noexcept override {
        ++placed;
        if (auto set = SetAffectsHeight(affectsHeight); !set) {
            return set;
        }

        return placedError == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(placedError);
    }

    Result<void> Initialize(const TerrainBrushArea&) noexcept override {
        ++initialized;
        return Result<void>::Success();
    }

    Result<void> RenderLayer(const TerrainBrushLayer& layer) noexcept override {
        ++rendered;
        seenInput = InputTarget();
        seenOutput = OutputTarget();
        return onRender ? onRender(*this, layer) : Result<void>::Success();
    }

    Result<void> EditorTick(double seconds) noexcept override {
        ++ticked;
        tickedSeconds += seconds;
        if (tickError != ErrorCode::None) {
            return Result<void>::Failure(tickError);
        }

        return tickMove == 0.0 ? Result<void>::Success()
                               : SetActorLocation(ActorLocation() + Vec3d(tickMove, 0.0, 0.0));
    }
};

// 아무것도 재정의하지 않은 brush다.
class TestEmptyTerrainBrush final : public TerrainBrush {
    ROCKS_NATIVE_TYPE(TestEmptyTerrainBrush, TerrainBrush, 0x7465727261627273ull,
                      0x9d41c7f05e2ab837ull)

public:
    explicit TestEmptyTerrainBrush(Allocator& allocator) noexcept : TerrainBrush(allocator) {
    }
};

// 두 brush 형을 types에 등록하고, 끝나면 World를 먼저 없앤 뒤 푼다. World보다 뒤에 만든다.
class TerrainBrushTypes final {
public:
    TerrainBrushTypes(TypeRegistry& types, UniquePtr<World>& world) noexcept
        : types_(types), world_(world) {
        auto brush = RegisterNativeClass<TestTerrainBrush>(types);
        auto empty = RegisterNativeClass<TestEmptyTerrainBrush>(types);
        CHECK(brush && empty);
        if (brush && empty) {
            brush_ = brush.Value();
            empty_ = empty.Value();
            isReady_ = true;
        }
    }

    ~TerrainBrushTypes() {
        world_.Reset();
        if (isReady_) {
            CHECK(types_.Unregister(empty_));
            CHECK(types_.Unregister(brush_));
        }
    }

    TerrainBrushTypes(const TerrainBrushTypes&) = delete;
    TerrainBrushTypes& operator=(const TerrainBrushTypes&) = delete;

private:
    TypeRegistry& types_;
    UniquePtr<World>& world_;
    TypeRegistrationToken brush_{};
    TypeRegistrationToken empty_{};
    bool isReady_ = false;
};

} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
