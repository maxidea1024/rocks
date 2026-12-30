#include "../Private/Apply/MaterialDraftValues.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <Object/AssetId.h>
#include <TestSupport/Test.h>

// 편집한 수 기본값을 적용하기 전에 보이는 시험이다(Docs/Design/MaterialEditor 15.9절 MED116).
#if ROCKS_WITH_EDITOR_DATA

namespace material_draft_values_tests_file {

using namespace material_graph_tools_test;
using editor::MaterialDraftTarget;
using editor::MaterialDraftValues;
using rocks::material::MaterialParameterType;

namespace {

constexpr AssetId Edited{Guid{0x5344, 1}};
constexpr Guid GlossNode = ToolNode(1);
constexpr Guid TintNode = ToolNode(2);
constexpr Guid RowNode = ToolNode(3);
constexpr Guid SwitchNode = ToolNode(4);
constexpr StringView RowType = "Material.CurveAtlasRowParameter";
// 행을 고르는 노드가 가리키는 커브와 아틀라스다. 에셋은 없어도 된다.
constexpr AssetId RowCurve{Guid{0x5344, 2}};
constexpr AssetId RowAtlas{Guid{0x5344, 3}};
constexpr StringView GlossType = "Material.ScalarParameter";
constexpr float FirstGloss = 0.5f;
constexpr float SecondGloss = 0.75f;

struct DraftBench : GraphToolsBench {
    DraftBench() noexcept : shown(nodes.env.allocator), values(nodes.env.allocator) {
        ok = ok && AddParameter(GlossNode, GlossType) &&
             AddParameter(TintNode, "Material.VectorParameter") && AddRow() &&
             AddParameter(SwitchNode, "Material.StaticSwitchParameter") && Open();
    }

    Array<uint8> Properties(Guid id, StringView type, float value) noexcept {
        const TypeSchema& schema =
            nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
        NodePropertyWriter writer(nodes.env.allocator, schema);
        const bool isWritten = writer.WriteText("parameterName", type) &&
                               writer.WriteGuid("parameterId", id) &&
                               (!(type == GlossType) || writer.WriteFloat("defaultValue", value));
        auto bytes =
            isWritten ? writer.Finish() : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(nodes.env.allocator);
    }

    bool AddParameter(Guid id, StringView type) noexcept {
        return Add(0, id, nodes.Intern(type), Properties(id, type, FirstGloss).View());
    }

    // 커브와 아틀라스가 모두 있어야 값이 행 번호다.
    bool AddRow() noexcept {
        const Name type = nodes.Intern(RowType);
        const Array<uint8> plain = Properties(RowNode, RowType, FirstGloss);
        Array<uint8> withCurve(nodes.env.allocator);
        Array<uint8> withBoth(nodes.env.allocator);
        return nodes.WithReference(type, plain.View(), "curve", RowCurve, withCurve) &&
               nodes.WithReference(type, withCurve.View(), "atlas", RowAtlas, withBoth) &&
               Add(0, RowNode, type, withBoth.View());
    }

    bool SetGloss(float value) noexcept {
        GraphCommandList list(nodes.env.allocator);
        return list.SetNodeProperties(NodeAssetsGraph, GlossNode,
                                      Properties(GlossNode, GlossType, value).View()) &&
               model->Execute(list, Text(Invariant("Edit"))).IsSuccess();
    }

    MaterialDraftTarget Target() noexcept {
        MaterialDraftTarget target;
        target.set =
            Delegate<Result<void>(AssetId, Span<const MaterialDraftDefault>)>::CreateLambda(
                [this](AssetId asset, Span<const MaterialDraftDefault> drafts) noexcept {
                    CHECK(asset == Edited);
                    ++sends;
                    shown.Clear();
                    return failure != ErrorCode::None ? Result<void>::Failure(failure)
                                                      : shown.TryAppend(drafts);
                });
        target.release = Delegate<void(AssetId)>::CreateLambda([this](AssetId asset) noexcept {
            CHECK(asset == Edited);
            ++releases;
        });
        return target;
    }

    void Start(uint64 revision) noexcept {
        values.Start(Edited, nodes.catalog.Catalog(), Target(), revision);
    }

    void Update(uint64 revision, bool isDragging = false) noexcept {
        auto read = model->Read();
        CHECK(read);
        if (read) {
            values.Update(read.Value().View(), revision, isDragging);
        }
    }

    void Stop() noexcept {
        auto read = model->Read();
        CHECK(read);
        if (read) {
            const auto view = read.Value().View();
            values.Stop(&view);
        }
    }

    const MaterialDraftDefault* Shown(Guid parameter) const noexcept {
        for (const MaterialDraftDefault& draft : shown) {
            if (draft.parameterId == parameter) {
                return &draft;
            }
        }

        return nullptr;
    }

    Array<MaterialDraftDefault> shown;
    uint32 sends = 0;
    uint32 releases = 0;
    ErrorCode failure = ErrorCode::None;
    // 대상이 위의 것을 쓴다.
    MaterialDraftValues values;
};

} // namespace

// 문서가 바뀐 뒤에만 보내고, 값만 바꿔 보일 수 있는 파라미터만 보낸다. 끄는 동안에는 문서 번호가
// 그대로여도 다시 읽는다.
TEST(MaterialDraftValues_SendsEditedNumbers) {
    DraftBench bench;
    REQUIRE(bench.ok);
    constexpr uint64 Opened = 7;
    bench.Start(Opened);
    CHECK(!bench.values.HasWork(Opened, false) && bench.values.HasWork(Opened, true));
    REQUIRE(bench.SetGloss(SecondGloss));
    CHECK(bench.values.HasWork(Opened + 1, false));
    bench.Update(Opened + 1);
    CHECK(!bench.values.HasWork(Opened + 1, false) && bench.sends == 1);

    REQUIRE(bench.shown.Size() == 2);
    const MaterialDraftDefault* gloss = bench.Shown(GlossNode);
    const MaterialDraftDefault* tint = bench.Shown(TintNode);
    REQUIRE(gloss != nullptr && tint != nullptr);
    CHECK(gloss->owner == Edited && gloss->type == MaterialParameterType::Scalar);
    CHECK(gloss->values[0] == static_cast<double>(SecondGloss));
    CHECK(tint->type == MaterialParameterType::Vector);

    // 보내지 못해도 창은 그대로다.
    bench.failure = ErrorCode::OutOfMemory;
    bench.Update(Opened + 2);
    CHECK(bench.sends == 2 && !bench.values.HasWork(Opened + 2, false));
}

// 끌기를 취소하면 문서 번호가 그대로다. 끌기가 끝난 뒤 한 번 더 보내 되돌린 값을 보인다.
TEST(MaterialDraftValues_ShowsCancelledDrag) {
    DraftBench bench;
    REQUIRE(bench.ok);
    bench.Start(1);
    REQUIRE(bench.SetGloss(SecondGloss));
    bench.Update(1, true);
    REQUIRE(bench.Shown(GlossNode) != nullptr);
    CHECK(bench.Shown(GlossNode)->values[0] == static_cast<double>(SecondGloss));
    REQUIRE(bench.SetGloss(FirstGloss));
    CHECK(bench.values.HasWork(1, false));
    bench.Update(1);
    REQUIRE(bench.Shown(GlossNode) != nullptr);
    CHECK(bench.Shown(GlossNode)->values[0] == static_cast<double>(FirstGloss));
    CHECK(!bench.values.HasWork(1, false));

    // 읽을 수 없는 문서는 바뀔 때까지 다시 보지 않는다.
    CHECK(bench.values.HasWork(2, false));
    bench.values.Skip(2);
    CHECK(!bench.values.HasWork(2, false) && bench.values.HasWork(3, false));
}

// 닫을 때의 문서를 마지막으로 보내고 놓는다: 버린 편집은 되돌린 값이다. 읽을 수 없으면 비운다.
// 고치지 않은 창은 아무것도 보내지 않는다.
TEST(MaterialDraftValues_LeavesLastValues) {
    DraftBench untouched;
    REQUIRE(untouched.ok);
    untouched.Start(1);
    untouched.Stop();
    CHECK(untouched.sends == 0 && untouched.releases == 0);

    DraftBench bench;
    REQUIRE(bench.ok);
    bench.Start(1);
    REQUIRE(bench.SetGloss(SecondGloss));
    bench.Update(2);
    REQUIRE(bench.SetGloss(FirstGloss));
    bench.Stop();
    REQUIRE(bench.Shown(GlossNode) != nullptr);
    CHECK(bench.Shown(GlossNode)->values[0] == static_cast<double>(FirstGloss));
    CHECK(bench.sends == 2 && bench.releases == 1);
    CHECK(!bench.values.HasWork(3, true));
    bench.Stop();
    CHECK(bench.sends == 2 && bench.releases == 1);

    DraftBench closed;
    REQUIRE(closed.ok);
    closed.Start(1);
    closed.Update(2);
    closed.values.Stop(nullptr);
    CHECK(closed.shown.IsEmpty() && closed.sends == 2 && closed.releases == 1);
}

// 장면이 없는 셸에서는 아무것도 하지 않는다.
TEST(MaterialDraftValues_WithoutScenes) {
    DraftBench bench;
    REQUIRE(bench.ok);
    MaterialDraftTarget none = editor::MakeShellDraftTarget(nullptr);
    CHECK(!none.set.IsBound() && !none.release.IsBound());
    bench.values.Start(Edited, bench.nodes.catalog.Catalog(), Move(none), 1);
    CHECK(!bench.values.HasWork(2, true));
    bench.Update(2);
    bench.Stop();
    CHECK(bench.sends == 0 && bench.releases == 0);
}

} // namespace material_draft_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
