#pragma once

#include <Ai/Eqs/AiDynamicParam.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Ai/Eqs/EqsDrawStyle.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EqsTestPawn;
class World;

namespace detail {

// 시험용 Pawn 하나의 질의를 돌린다(Docs/Design/AiRuntime 16.2절). Pawn에는 설정만 있고, 로드한
// 질의와 도는 상태는 여기에 있다. EqsTestSubsystem이 프레임마다 Update를 부른다.
class EqsTestRun {
public:
    EqsTestRun(Allocator& allocator, ObjectHandle pawn) noexcept;

    EqsTestRun(const EqsTestRun&) = delete;
    EqsTestRun& operator=(const EqsTestRun&) = delete;

    ObjectHandle Pawn() const noexcept {
        return pawn_;
    }

    // Pawn의 설정을 읽고, 로드하고, 필요하면 처음부터 다시 돌리고, 그린다. ready는 질의가 로드되면
    // OnQueryReady를 부르는 함수다.
    void Update(World& world, ComponentAssetReadyFn ready) noexcept;

    void OnQueryReady(const ComponentAssetReady& ready) noexcept;

    // 도는 질의와 로드한 에셋과 그림을 놓는다. 다시 Update하면 처음부터 한다.
    void Stop(World& world) noexcept;

    // Pawn이 사라졌다. 더 돌리지 않는다.
    void Close() noexcept {
        closed_ = true;
    }

    bool IsClosed() const noexcept {
        return closed_;
    }

    // 쉬고 있는 편집 World에 프레임이 하나 더 필요한가다: 멈춘 것을 확인하기, 시작이나 다음 단계,
    // 바뀐 그림을 화면에 내기.
    bool NeedsFrame() const noexcept {
        return moving_ || drawChanged_ || instance_ || (template_ && startNeeded_);
    }

private:
    // Pawn의 queryConfig 하나다. 이름은 World의 이름 풀의 것이다.
    struct ParamOverride {
        Name name;
        float value = 0.0f;
        // 값을 읽을 blackboard key다. 쓰지 않으면 None이다.
        Name key;
    };

    // Pawn의 설정을 읽는다. 질의를 다시 돌려야 하는 것이 바뀌었으면 startNeeded_를 켠다. Pawn이
    // 없으면 거짓이다.
    bool ReadPawn(World& world) noexcept;
    void ReadParams(Span<const AiDynamicParam> params) noexcept;
    void ReadTransform(const Transform& transform) noexcept;
    void ReadSelection(World& world, bool rerunOnSelectionChange) noexcept;

    void RequestQuery(World& world, ComponentAssetReadyFn ready) noexcept;
    void Start(World& world) noexcept;
    // 시간이 허락하는 만큼 돌린다.
    void Advance(World& world) noexcept;
    void Draw(World& world) noexcept;
    // 도는 질의와 단계의 기록을 버린다.
    void Reset(World& world) noexcept;
    // 질의가 요구한 매개변수 param의 값이다.
    EnvQueryParamValue ParamValue(World& world, const AiDynamicParam& param) const noexcept;

    Allocator& allocator_;
    const ObjectHandle pawn_;
    bool closed_ = false;

    // Pawn에서 읽은 것이다.
    AssetId query_;
    bool querySubObject_ = false;
    // 하위 객체 경로를 쓸 수 없다고 알렸다.
    bool subObjectReported_ = false;
    Array<ParamOverride> overrides_;
    EnvQueryRunMode mode_ = EnvQueryRunMode::AllMatching;
    double stepTimeLimitMs_ = 0.0;
    int32 stepToDraw_ = -1;
    EqsDrawStyle style_;
    bool rerunOnlyOnFinishedMove_ = true;
    bool runInGame_ = false;
    ObjectHandle drawComponent_;
    Transform transform_;
    bool transformKnown_ = false;
    // 옮기는 중이다. 편집 World에서만 켠다.
    bool moving_ = false;
    uint64 selectionSerial_ = 0;

    // 로드한 질의와, 질의가 요구한 매개변수의 기본값이다. 매개변수의 이름은 질의의 이름 풀의
    // 것이다.
    AssetId requested_;
    SharedPtr<const EnvQueryTemplate> template_;
    Array<AiDynamicParam> params_;

    bool startNeeded_ = true;
    // 마지막 Update에서 World가 AI를 쓰고 있었다. 바뀌면 처음부터 다시 한다.
    bool aiEnabled_ = true;
    SharedPtr<EnvQueryInstance> instance_;
    Array<SharedPtr<const EnvQueryRecord>> steps_;
    // 마지막으로 그리게 한 기록과 방법이다. 이번 Update에서 바뀌었으면 drawChanged_다.
    SharedPtr<const EnvQueryRecord> drawn_;
    EqsDrawStyle drawnStyle_;
    bool drawChanged_ = false;
};

} // namespace detail

} // namespace rocks
