#pragma once

// 식생 도구 시험의 공용 틀이다(Docs/Design/Foliage 11.7절, 11.14절 FL3a4): 편집하는 타입을 가진
// 소스, 알림과 물음을 적는 도구 세션. 화면은 없고 위에서 내려다보는 광선을 준다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Tools/FoliageEditPrompter.h"
#include "../Private/Tools/FoliageToolSession.h"
#include "../Private/Tools/FoliageTypeOpener.h"
#include "FoliageEditorTestSupport.h"

namespace rocks::test::foliage_tools_support {

using namespace rocks::test::foliage_editor;

// 편집하는 타입의 패키지 번호가 여기서 시작한다.
inline constexpr uint64 FirstEditedType = 0x7f80;

// 편집하는 타입을 만들어 준다. 넣지 않은 타입은 NotFound다.
class EditedTypes final : public FoliageTypeOpener {
public:
    explicit EditedTypes(StrokeBench& bench) noexcept
        : registry_(*bench.surface.plants.env.source) {
    }

    template <class Fill>
    void Add(uint64 id, Fill&& fill) noexcept {
        auto package =
            NewPackage(registry_, registry_.OwnerAccess(),
                       asset_test::FixedId(FirstEditedType + types_.Size()), PackageKind::Editor);
        REQUIRE(package);
        const ObjectHandle made = asset_test::Make<FoliageTypeStaticMesh>(
            registry_, GeneratedType<FoliageTypeStaticMesh>::Id(), package.Value().Handle(), "");
        CHECK(!made.IsNull() && types_.TryPushBack(Entry{asset_test::FixedId(id), made}));
        Edit(id, fill);
    }

    template <class Fill>
    void Edit(uint64 id, Fill&& fill) noexcept {
        auto found = Open(asset_test::FixedId(id));
        REQUIRE(found);
        CHECK(asset_test::WithBorrow<FoliageTypeStaticMesh>(registry_, found.Value().asset,
                                                            [&](FoliageTypeStaticMesh& type) {
                                                                fill(type);
                                                                return true;
                                                            }));
    }

    Result<FoliageOpenType> Open(const AssetId& type) noexcept override {
        for (const Entry& entry : types_) {
            if (entry.type == type) {
                return Result<FoliageOpenType>::Success({&registry_, entry.edited});
            }
        }

        return Result<FoliageOpenType>::Failure(ErrorCode::NotFound);
    }

private:
    struct Entry {
        AssetId type;
        ObjectHandle edited;
    };

    ObjectRegistry& registry_;
    Array<Entry> types_{FoliageAllocator()};
};

// 창 대신 물은 것을 적는다. accept를 부르면 사람이 그러겠다고 답한 것이다.
struct FillQuestion final : FoliageEditPrompter {
    void AskFill(uint64 asked, Delegate<void()>&& answer) noexcept override {
        ++count;
        plants = asked;
        accept = Move(answer);
    }

    int32 count = 0;
    uint64 plants = 0;
    Delegate<void()> accept;
};

inline Ray<double> RayAt(double x, double y) noexcept {
    return Ray<double>{Vec3d(x, y, TraceReach), Vec3d(0.0, 0.0, -1.0)};
}

// 풀을 켠 도구다. 붓은 반지름이 BrushRadius이고 밀도를 다 쓰므로, 빈 곳에 한 번 찍으면
// BrushCount개를 놓는다. bench가 이 객체보다 오래 산다.
struct ToolRig final : editor::TransactionListener {
    explicit ToolRig(StrokeBench& painted, bool withGrass = true) noexcept
        : editor(painted), types(painted) {
        if (withGrass) {
            types.Add(GrassType, &FillGrass);
        }

        FoliageToolContext::Parts parts;
        parts.world = &painted.Current();
        parts.history = &editor.History();
        parts.selection = editor.selection;
        parts.sources = &types;
        parts.prompter = &question;
        parts.canEditLevel =
            Delegate<bool()>::CreateLambda([this]() noexcept { return canEditLevel; });
        parts.notify = Delegate<void(const FoliageEditNotice&)>::CreateLambda(
            [this](const FoliageEditNotice& notice) noexcept {
                CHECK(notices.TryPushBack(notice));
            });
        parts.seed = 11;
        auto made = FoliageToolSession::Make(Move(parts));
        REQUIRE(made);
        session = Move(made.Value());
        FoliageToolValues values;
        values.brushSize = static_cast<float>(BrushRadius);
        values.paintDensity = 1.0f;
        session->SetValues(values);
        CHECK(editor.History().AddListener(*this));
        if (withGrass) {
            CHECK(session->Types().Add(painted.type));
        }
    }

    ~ToolRig() {
        editor.History().RemoveListener(*this);
    }

    ToolRig(const ToolRig&) = delete;
    ToolRig& operator=(const ToolRig&) = delete;

    // 모드처럼 기록부의 일을 도구에 전한다.
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override {
        if (session) {
            (void)session->OnTransactionEvent(event.kind);
        }
    }

    World& Current() noexcept {
        return editor.Current();
    }

    // 타입을 다 읽을 때까지 돌린다.
    void Load() noexcept {
        constexpr int32 MaxRounds = 8;
        for (int32 round = 0; round < MaxRounds && session->Types().IsWaiting(); ++round) {
            CHECK(editor.bench.surface.rig.Settle());
            session->Tick({});
        }

        CHECK(!session->Types().IsWaiting());
    }

    // 편집기의 한 프레임이다.
    void Tick(const FoliageToolInput& input = {}) noexcept {
        session->Tick(input);
        CHECK(editor.bench.surface.rig.Tick());
    }

    // 한 자리를 눌렀다 뗀다.
    bool Click(double x, double y, const FoliageToolInput& input = {}) noexcept {
        const bool isTaken = session->Press(RayAt(x, y), input);
        Tick(input);
        session->EndPress();
        CHECK(!editor.History().IsOpen() && editor.bench.surface.rig.Tick());
        return isTaken;
    }

    usize Count() noexcept {
        return editor.bench.CountAll();
    }

    // kind의 알림이 온 수다.
    usize Heard(FoliageEditNoticeKind kind) const noexcept {
        usize heard = 0;
        for (const FoliageEditNotice& notice : notices) {
            heard += notice.kind == kind ? 1 : 0;
        }

        return heard;
    }

    EditorRig editor;
    EditedTypes types;
    FillQuestion question;
    Array<FoliageEditNotice> notices{FoliageAllocator()};
    bool canEditLevel = true;
    SharedPtr<FoliageToolSession> session;
};

} // namespace rocks::test::foliage_tools_support
#endif
