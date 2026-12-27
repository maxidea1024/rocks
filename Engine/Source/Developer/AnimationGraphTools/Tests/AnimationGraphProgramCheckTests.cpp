#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/AnimationProgramTables.h>

// 컴파일한 프로그램의 속성과 참조를 고쳐 로드가 거부하는지 본다(Docs/Design/AnimationGraph 13.9절).
// 속성 Record를 손으로 만들지 않으려고 컴파일러를 거친다.
namespace animation_graph_program_check_tests {

using namespace animation_graph_tools_test;

// Record의 머리에서 struct의 id와 버전이 있는 자리다(Serialization/Record.h).
constexpr usize RecordSchemaIdOffset = 12;
constexpr usize RecordSchemaVersionOffset = 28;

constexpr Guid ProbeCurve{3, 1};

// 커브 하나를 읽는 그래프의 표다.
struct CurveProgram {
    explicit CurveProgram(ToolsEnv& environment) noexcept
        : env(environment), tables(environment.Memory()) {
        GraphScene scene(env);
        scene.AddAsset(AnimationReferenceKind::Curve, ProbeCurve);
        scene.AddWeightOutput(scene.Add("Animation.Curve", env.CurveAsset(ProbeCurve)), "Result");
        ready = scene.Compile().IsOk() &&
                ReadAnimationProgramTables(scene.program.View(), env.assets.names, tables).IsOk() &&
                tables.commands.Size() == 1 && tables.references.Size() == 1;
        // 표는 노드의 키를 scene.program의 글자로 갖는다. 정적 글자로 바꿔 둔다.
        for (AnimationProgramNodeType& type : tables.nodeTypes) {
            const RegisteredAnimationNode* node = env.nodes.Find(type.key);
            ready = ready && node != nullptr;
            type.key = node != nullptr ? node->type.key : StringView();
        }
    }

    uint8& PropertyByte(usize offset) noexcept {
        return tables.properties[tables.commands[0].properties.first + offset];
    }

    ErrorCode Link() noexcept {
        auto linked = LinkAnimationProgram(tables, env.nodes, env.assets.names, env.Memory());
        return linked ? ErrorCode::None : linked.Error();
    }

    ToolsEnv& env;
    AnimationProgramTables tables;
    bool ready = false;
};

TEST(AnimationGraphProgramCheck_Properties) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CurveProgram good(env);
    REQUIRE(good.ready);
    CHECK(good.Link() == ErrorCode::None);

    CurveProgram version(env);
    REQUIRE(version.ready);
    ++version.PropertyByte(RecordSchemaVersionOffset);
    CHECK(version.Link() == ErrorCode::Unsupported);

    CurveProgram other(env);
    REQUIRE(other.ready);
    ++other.PropertyByte(RecordSchemaIdOffset);
    CHECK(other.Link() == ErrorCode::CorruptData);

    CurveProgram cut(env);
    REQUIRE(cut.ready);
    --cut.tables.commands[0].properties.count;
    CHECK(cut.Link() == ErrorCode::CorruptData);
}

TEST(AnimationGraphProgramCheck_AssetsOutsideTheTable) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CurveProgram missing(env);
    REQUIRE(missing.ready);
    missing.tables.references[0].asset = Guid{3, 2};
    CHECK(missing.Link() == ErrorCode::CorruptData);

    // id가 같아도 종류가 다르면 다른 에셋이다.
    CurveProgram kind(env);
    REQUIRE(kind.ready);
    kind.tables.references[0].kind = AnimationReferenceKind::Clip;
    CHECK(kind.Link() == ErrorCode::CorruptData);
}

} // namespace animation_graph_program_check_tests
