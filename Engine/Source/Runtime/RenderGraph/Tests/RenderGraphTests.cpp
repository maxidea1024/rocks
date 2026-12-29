#include "GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// RG1 완료 기준 (a)–(d)의 기록 backend 시험이다(Docs/Design/RenderBase 8절).
using namespace rocks;
namespace render_graph_tests_file {

using namespace rocks::render;
using namespace rocks::render::testing;
using graphics::ResourceAccess;

namespace {

TraceScopeName PassNames[] = {TraceScopeName("Graph.Pass0"), TraceScopeName("Graph.Pass1"),
                              TraceScopeName("Graph.Pass2"), TraceScopeName("Graph.Pass3"),
                              TraceScopeName("Graph.Pass4"), TraceScopeName("Graph.Pass5"),
                              TraceScopeName("Graph.Pass6"), TraceScopeName("Graph.Pass7")};

PassLog passLog;

// 실행되면 순번을 기록하고 삼각형 하나를 그리는 pass 함수를 만든다.
auto Logged(uint32 id) noexcept {
    return [id](GraphPassContext& pass) noexcept {
        passLog.Add(id);
        pass.Commands().Draw(3);
    };
}

// 실행되면 texture를 셰이더로 읽고 그리는 pass 함수를 만든다.
auto Sampling(uint32 id, GraphTexture texture) noexcept {
    return [id, texture](GraphPassContext& pass) noexcept {
        passLog.Add(id);
        pass.Commands().SetTexture(graphics::ShaderStage::Pixel, 0, pass.Texture(texture));
        pass.Commands().Draw(3);
    };
}

bool SameRecord(const GraphTransitionRecord& record, uint32 pass, uint32 resource,
                ResourceAccess before, ResourceAccess after, bool attachment, uint32 firstMip = 0,
                uint32 mipCount = 1) noexcept {
    return record.pass == pass && record.resource == resource && record.before == before &&
           record.after == after && record.attachment == attachment &&
           record.firstMip == firstMip && record.mipCount == mipCount;
}

} // namespace

// (a) 미사용 체인 제거와 HasSideEffects·외부 출력·export 보존.
TEST(RenderGraph_CullsUnusedChainsAndKeepsOutputs) {
    GraphBench bench;
    passLog.Reset();
    const RenderHandle external = bench.ExternalTarget();
    const usize createdBefore = bench.Count(RecordingDevice::Op::CreateTexture);

    RenderGraph graph(bench.Next());
    auto unusedA = graph.CreateTexture(TargetDesc(), "UnusedA");
    auto unusedB = graph.CreateTexture(TargetDesc(), "UnusedB");
    auto history = graph.CreateTexture(TargetDesc(), "History");
    auto debug = graph.CreateTexture(TargetDesc(), "Debug");
    auto output = graph.ImportTexture(external, "Output");
    REQUIRE(unusedA && unusedB && history && debug && output);

    // 0 → 1: 아무도 쓰지 않는 체인이다.
    GraphPassAccesses a0(graph);
    a0.RenderTarget(unusedA.Value());
    REQUIRE(
        graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::None, a0, Logged(0)));
    GraphPassAccesses a1(graph);
    a1.Texture(unusedA.Value(), ResourceAccess::SrvGraphics).RenderTarget(unusedB.Value());
    REQUIRE(graph.AddPass(PassNames[1], GraphPassKind::Raster, GraphPassFlags::None, a1,
                          Sampling(1, unusedA.Value())));
    // 2: export로 살린다(Execute 때).
    GraphPassAccesses a2(graph);
    a2.RenderTarget(history.Value());
    auto historyPass =
        graph.AddPass(PassNames[2], GraphPassKind::Raster, GraphPassFlags::None, a2, Logged(2));
    REQUIRE(historyPass);
    // export 전에는 아직 아무도 기대지 않는다(점진 culling: export 뿌리는 Execute 때 정한다).
    CHECK(graph.IsCulled(historyPass.Value()));
    // 3: import 자원에 쓰는 외부 출력이다(AddPass 때 살아난다).
    GraphPassAccesses a3(graph);
    a3.RenderTarget(output.Value());
    auto outputPass =
        graph.AddPass(PassNames[3], GraphPassKind::Raster, GraphPassFlags::None, a3, Logged(3));
    REQUIRE(outputPass);
    CHECK(!graph.IsCulled(outputPass.Value()));
    // 4: 부수 효과 pass다.
    GraphPassAccesses a4(graph);
    a4.RenderTarget(debug.Value());
    auto sidePass = graph.AddPass(PassNames[4], GraphPassKind::Raster,
                                  GraphPassFlags::HasSideEffects, a4, Logged(4));
    REQUIRE(sidePass);
    CHECK(!graph.IsCulled(sidePass.Value()));
    // 5: 읽기만 하는 compute pass는 결과가 없으므로 제거된다.
    GraphPassAccesses a5(graph);
    a5.Texture(unusedB.Value(), ResourceAccess::SrvCompute);
    REQUIRE(
        graph.AddPass(PassNames[5], GraphPassKind::Compute, GraphPassFlags::None, a5, Logged(5)));
    REQUIRE(graph.ExportTexture(history.Value()));
    REQUIRE(graph.Execute());

    CHECK(graph.IsCulled(GraphPass{0}));
    CHECK(graph.IsCulled(GraphPass{1}));
    CHECK(!graph.IsCulled(GraphPass{2}));
    CHECK(!graph.IsCulled(GraphPass{3}));
    CHECK(!graph.IsCulled(GraphPass{4}));
    CHECK(graph.IsCulled(GraphPass{5}));
    // pass 이름은 제거된 pass도 선언 순서로 남는다(진단 — 렌더러 pass 순서 대조).
    CHECK(graph.PassCount() == 6);
    for (uint32 index = 0; index < 6; ++index) {
        CHECK(graph.PassName(GraphPass{index}) == StringView(PassNames[index].Name()));
    }

    CHECK(graph.PassName(GraphPass{6}).IsEmpty());
    CHECK(graph.PassName(GraphPass{}).IsEmpty());
    const uint32 executed[] = {2, 3, 4};
    CHECK(passLog.Equals(Span<const uint32>(executed)));
    CHECK(graph.Stats().culledPasses == 3);
    CHECK(graph.Stats().executedPasses == 3);
    // 제거된 체인의 자원은 만들지 않는다(History·Debug만 풀에서 만든다).
    CHECK(bench.Count(RecordingDevice::Op::CreateTexture) == createdBefore + 2);
    CHECK(graph.Lifetime(unusedA.Value()).firstPass == GraphIndexNone);
    CHECK(graph.Lifetime(unusedB.Value()).references == 0);
}

// (a) 생산자 간선: 살린 pass가 읽는 자원의 생산자 체인도 산다.
TEST(RenderGraph_SideEffectPassKeepsItsProducerChain) {
    GraphBench bench;
    passLog.Reset();
    RenderGraph graph(bench.Next());
    auto first = graph.CreateTexture(TargetDesc(), "First");
    auto second = graph.CreateTexture(TargetDesc(), "Second");
    auto third = graph.CreateTexture(TargetDesc(), "Third");
    REQUIRE(first && second && third);
    GraphPassAccesses a0(graph);
    a0.RenderTarget(first.Value());
    REQUIRE(
        graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::None, a0, Logged(0)));
    GraphPassAccesses a1(graph);
    a1.Texture(first.Value(), ResourceAccess::SrvGraphics).RenderTarget(second.Value());
    REQUIRE(graph.AddPass(PassNames[1], GraphPassKind::Raster, GraphPassFlags::None, a1,
                          Sampling(1, first.Value())));
    CHECK(graph.IsCulled(GraphPass{0}));
    GraphPassAccesses a2(graph);
    a2.Texture(second.Value(), ResourceAccess::SrvGraphics).RenderTarget(third.Value());
    REQUIRE(graph.AddPass(PassNames[2], GraphPassKind::Raster, GraphPassFlags::HasSideEffects, a2,
                          Sampling(2, second.Value())));
    // 부수 효과 pass를 넣는 순간 생산자 체인이 살아난다.
    CHECK(!graph.IsCulled(GraphPass{0}));
    CHECK(!graph.IsCulled(GraphPass{1}));
    REQUIRE(graph.Execute());
    const uint32 executed[] = {0, 1, 2};
    CHECK(passLog.Equals(Span<const uint32>(executed)));
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// (b) 기대 전이 열: 읽기 → 읽기 전이 0, UAV → UAV는 생략 표시가 없을 때만, attachment 전이는
// 장치 Begin이 낸다. 분리 전이를 끈 열이다(켠 열은 RenderGraphSplitTests).
TEST(RenderGraph_TransitionsMatchTheExpectedSequence) {
    GraphBench bench;
    passLog.Reset();
    const RenderHandle external = bench.ExternalTarget();
    RenderGraphDesc desc = bench.Next();
    desc.splitTransitions = false;
    RenderGraph graph(desc);
    auto scene = graph.CreateTexture(TargetDesc(), "SceneColor");
    graphics::BufferDesc particlesDesc;
    particlesDesc.size = 64;
    auto particles = graph.CreateBuffer(particlesDesc, "Particles");
    GraphImportOptions importOptions;
    importOptions.initialAccess = ResourceAccess::SrvGraphics;
    importOptions.finalAccess = ResourceAccess::SrvGraphics;
    auto output = graph.ImportTexture(external, "Output", importOptions);
    REQUIRE(scene && particles && output);
    const uint32 sceneIndex = scene.Value().index;
    const uint32 particlesIndex = particles.Value().index;
    const uint32 outputIndex = output.Value().index;

    GraphPassAccesses a0(graph);
    a0.RenderTarget(scene.Value());
    REQUIRE(
        graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::None, a0, Logged(0)));
    // 1·2: 순서가 필요한 UAV 쓰기 둘이다(UAV barrier).
    for (uint32 pass = 1; pass <= 2; ++pass) {
        GraphPassAccesses uav(graph);
        uav.Buffer(particles.Value(), ResourceAccess::UavCompute);
        REQUIRE(graph.AddPass(PassNames[pass], GraphPassKind::Compute, GraphPassFlags::None, uav,
                              Logged(pass)));
    }

    // 3·4: 겹쳐도 되는 UAV 쓰기다. 3은 앞 쓰기(표시 없음) 뒤라 barrier, 4는 생략한다.
    for (uint32 pass = 3; pass <= 4; ++pass) {
        GraphPassAccesses uav(graph);
        uav.Buffer(particles.Value(), ResourceAccess::UavCompute, GraphAccessFlags::NoUavBarrier);
        REQUIRE(graph.AddPass(PassNames[pass], GraphPassKind::Compute, GraphPassFlags::None, uav,
                              Logged(pass)));
    }

    // 5: compute가 SceneColor를 읽고(뒤 pass 6의 그래픽 읽기와 한 상태로 합친다) 버퍼도 읽는다.
    GraphPassAccesses a5(graph);
    a5.Texture(scene.Value(), ResourceAccess::SrvCompute)
        .Buffer(particles.Value(), ResourceAccess::SrvCompute);
    REQUIRE(graph.AddPass(PassNames[5], GraphPassKind::Compute, GraphPassFlags::HasSideEffects, a5,
                          Logged(5)));
    GraphPassAccesses a6(graph);
    a6.Texture(scene.Value(), ResourceAccess::SrvGraphics).RenderTarget(output.Value());
    REQUIRE(graph.AddPass(PassNames[6], GraphPassKind::Raster, GraphPassFlags::None, a6,
                          Sampling(6, scene.Value())));
    REQUIRE(graph.Execute());

    const ResourceAccess sceneRead = ResourceAccess::SrvCompute | ResourceAccess::SrvGraphics;
    Span<const GraphTransitionRecord> transitions = graph.Transitions();
    REQUIRE(transitions.Size() == 8);
    CHECK(SameRecord(transitions[0], 0, sceneIndex, ResourceAccess::Unknown,
                     ResourceAccess::RenderTarget, true));
    CHECK(SameRecord(transitions[1], 1, particlesIndex, ResourceAccess::Unknown,
                     ResourceAccess::UavCompute, false));
    CHECK(SameRecord(transitions[2], 2, particlesIndex, ResourceAccess::UavCompute,
                     ResourceAccess::UavCompute, false));
    CHECK(SameRecord(transitions[3], 3, particlesIndex, ResourceAccess::UavCompute,
                     ResourceAccess::UavCompute, false));
    CHECK(
        SameRecord(transitions[4], 5, sceneIndex, ResourceAccess::RenderTarget, sceneRead, false));
    CHECK(SameRecord(transitions[5], 5, particlesIndex, ResourceAccess::UavCompute,
                     ResourceAccess::SrvCompute, false));
    CHECK(SameRecord(transitions[6], 6, outputIndex, ResourceAccess::SrvGraphics,
                     ResourceAccess::RenderTarget, true));
    CHECK(SameRecord(transitions[7], GraphIndexNone, outputIndex, ResourceAccess::RenderTarget,
                     ResourceAccess::SrvGraphics, false));

    // 읽기 → 읽기 전이는 없다.
    for (const GraphTransitionRecord& record : transitions) {
        CHECK(!(graphics::IsReadOnlyAccess(record.before) &&
                graphics::IsReadOnlyAccess(record.after)));
    }

    // 장치에는 attachment를 뺀 같은 열이 같은 순서로 내려간다.
    Span<const RecordingDevice::TransitionCall> lowered = bench.device.TransitionLog();
    REQUIRE(lowered.Size() == 6);
    const usize expected[] = {1, 2, 3, 4, 5, 7};
    for (usize index = 0; index < lowered.Size(); ++index) {
        const GraphTransitionRecord& record = transitions[expected[index]];
        CHECK(lowered[index].before == record.before);
        CHECK(lowered[index].after == record.after);
        CHECK(lowered[index].texture == (record.kind == GraphResourceKind::Texture));
    }

    CHECK(graph.Stats().transitions == 6);
    CHECK(graph.Stats().attachmentTransitions == 2);
    // 장치가 추적한 상태와 선언이 어긋나지 않았다(검증 오류 0, 그리기는 읽을 수 있는 상태만
    // 묶었다).
    CHECK(bench.device.ValidationErrorCount() == 0);
    CHECK(bench.device.TextureAccess(bench.DeviceTexture(external)) == ResourceAccess::SrvGraphics);
    const uint32 executed[] = {0, 1, 2, 3, 4, 5, 6};
    CHECK(passLog.Equals(Span<const uint32>(executed)));
}

// (b) 복사 읽기는 셰이더 읽기와 pass 사이에서 합치지 않는다(RenderBase 개정 77 — Vulkan은 두
// layout이 달라 합친 상태를 셰이더 읽기가 다시 좁힌다). 복사 읽기끼리는 합친다.
TEST(RenderGraph_CopyReadsDoNotMergeWithShaderReads) {
    GraphBench bench;
    passLog.Reset();
    RenderGraphDesc desc = bench.Next();
    desc.splitTransitions = false;
    RenderGraph graph(desc);
    auto scene = graph.CreateTexture(TargetDesc(), "SceneColor");
    auto copyA = graph.CreateTexture(TargetDesc(), "CopyA");
    auto copyB = graph.CreateTexture(TargetDesc(), "CopyB");
    REQUIRE(scene && copyA && copyB);
    const uint32 sceneIndex = scene.Value().index;

    GraphPassAccesses a0(graph);
    a0.RenderTarget(scene.Value());
    REQUIRE(
        graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::None, a0, Logged(0)));
    GraphPassAccesses a1(graph);
    a1.Texture(scene.Value(), ResourceAccess::SrvCompute);
    REQUIRE(graph.AddPass(PassNames[1], GraphPassKind::Compute, GraphPassFlags::HasSideEffects, a1,
                          Logged(1)));
    const GraphTexture copies[] = {copyA.Value(), copyB.Value()};
    for (uint32 index = 0; index < 2; ++index) {
        GraphPassAccesses copy(graph);
        copy.Texture(scene.Value(), ResourceAccess::CopySource)
            .Texture(copies[index], ResourceAccess::CopyDestination);
        const uint32 id = 2 + index;
        REQUIRE(graph.AddPass(PassNames[id], GraphPassKind::Copy, GraphPassFlags::HasSideEffects,
                              copy, [id](GraphPassContext&) noexcept { passLog.Add(id); }));
    }

    REQUIRE(graph.Execute());
    uint32 sceneTransitions = 0;
    bool separate = false;
    for (const GraphTransitionRecord& record : graph.Transitions()) {
        if (record.resource != sceneIndex) {
            continue;
        }

        ++sceneTransitions;
        CHECK(!(graphics::HasAnyAccess(record.after, ResourceAccess::CopySource) &&
                graphics::HasAnyAccess(record.after, graphics::SrvAccessMask)));
        separate = separate || SameRecord(record, 2, sceneIndex, ResourceAccess::SrvCompute,
                                          ResourceAccess::CopySource, false);
    }

    // RenderTarget → SrvCompute(pass 1), SrvCompute → CopySource(pass 2, pass 3은 합친다)다.
    CHECK(sceneTransitions == 3);
    CHECK(separate);
    CHECK(bench.device.ValidationErrorCount() == 0);
    const uint32 executed[] = {0, 1, 2, 3};
    CHECK(passLog.Equals(Span<const uint32>(executed)));
}

// (b) subresource 추적: mip 범위마다 상태를 따로 추적하고 연속 mip을 한 범위로 묶는다.
TEST(RenderGraph_TracksSubresourcesPerMip) {
    GraphBench bench;
    passLog.Reset();
    RenderGraph graph(bench.Next());
    auto chain = graph.CreateTexture(TargetDesc(8, 4), "MipChain");
    graphics::BufferDesc bufferDesc;
    bufferDesc.size = 16;
    auto sink = graph.CreateBuffer(bufferDesc, "Sink");
    auto target = graph.CreateTexture(TargetDesc(), "Target");
    REQUIRE(chain && sink && target);
    GraphPassAccesses a0(graph);
    a0.RenderTarget(target.Value());
    REQUIRE(graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::HasSideEffects, a0,
                          Logged(0)));
    // compute가 mip 0–3 전체를 UAV로 쓴다.
    GraphPassAccesses a1(graph);
    a1.Texture(chain.Value(), ResourceAccess::UavCompute);
    REQUIRE(
        graph.AddPass(PassNames[1], GraphPassKind::Compute, GraphPassFlags::None, a1, Logged(1)));
    // mip 0은 읽고 mip 1–2는 다시 쓴다(mip마다 다른 전이).
    GraphPassAccesses a2(graph);
    a2.Texture(chain.Value(), ResourceAccess::SrvCompute, {0, 1, 0, 1})
        .Texture(chain.Value(), ResourceAccess::UavCompute, {1, 2, 0, 1})
        .Buffer(sink.Value(), ResourceAccess::UavCompute);
    REQUIRE(graph.AddPass(PassNames[2], GraphPassKind::Compute, GraphPassFlags::HasSideEffects, a2,
                          Logged(2)));
    REQUIRE(graph.Execute());

    const uint32 chainIndex = chain.Value().index;
    Span<const GraphTransitionRecord> transitions = graph.Transitions();
    REQUIRE(transitions.Size() == 5);
    CHECK(SameRecord(transitions[1], 1, chainIndex, ResourceAccess::Unknown,
                     ResourceAccess::UavCompute, false, 0, 4));
    CHECK(SameRecord(transitions[2], 2, chainIndex, ResourceAccess::UavCompute,
                     ResourceAccess::SrvCompute, false, 0, 1));
    CHECK(SameRecord(transitions[3], 2, chainIndex, ResourceAccess::UavCompute,
                     ResourceAccess::UavCompute, false, 1, 2));
    CHECK(bench.device.ValidationErrorCount() == 0);
}

// (c) 할당·해제 pass 번호(참조 수 수명)와 같은 그래프 안 재사용(RG2): A가 놓인 뒤 처음 쓰는 C가
// A의 장치 객체를 이어 쓴다.
TEST(RenderGraph_LifetimesFollowReferenceCounts) {
    GraphBench bench;
    passLog.Reset();
    const RenderHandle external = bench.ExternalTarget();
    {
        RenderGraph graph(bench.Next());
        auto a = graph.CreateTexture(TargetDesc(), "A");
        auto b = graph.CreateTexture(TargetDesc(), "B");
        auto c = graph.CreateTexture(TargetDesc(), "C");
        auto unused = graph.CreateTexture(TargetDesc(), "Unused");
        auto output = graph.ImportTexture(external, "Output");
        REQUIRE(a && b && c && unused && output);
        GraphPassAccesses a0(graph);
        a0.RenderTarget(a.Value());
        REQUIRE(graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::None, a0,
                              Logged(0)));
        GraphPassAccesses a1(graph);
        a1.Texture(a.Value(), ResourceAccess::SrvGraphics).RenderTarget(b.Value());
        REQUIRE(graph.AddPass(PassNames[1], GraphPassKind::Raster, GraphPassFlags::None, a1,
                              Sampling(1, a.Value())));
        // 2: 제거되는 pass다. A를 읽어도 A의 수명을 늘리지 않는다.
        GraphPassAccesses a2(graph);
        a2.Texture(a.Value(), ResourceAccess::SrvGraphics).RenderTarget(unused.Value());
        REQUIRE(graph.AddPass(PassNames[2], GraphPassKind::Raster, GraphPassFlags::None, a2,
                              Sampling(2, a.Value())));
        GraphPassAccesses a3(graph);
        a3.Texture(b.Value(), ResourceAccess::SrvGraphics).RenderTarget(c.Value());
        REQUIRE(graph.AddPass(PassNames[3], GraphPassKind::Raster, GraphPassFlags::None, a3,
                              Sampling(3, b.Value())));
        GraphPassAccesses a4(graph);
        a4.Texture(c.Value(), ResourceAccess::SrvGraphics).RenderTarget(output.Value());
        REQUIRE(graph.AddPass(PassNames[4], GraphPassKind::Raster, GraphPassFlags::None, a4,
                              Sampling(4, c.Value())));
        REQUIRE(graph.Execute());

        const GraphLifetime lifeA = graph.Lifetime(a.Value());
        CHECK(lifeA.firstPass == 0 && lifeA.lastPass == 1 && lifeA.references == 2);
        CHECK(lifeA.released);
        const GraphLifetime lifeB = graph.Lifetime(b.Value());
        CHECK(lifeB.firstPass == 1 && lifeB.lastPass == 3 && lifeB.references == 2);
        const GraphLifetime lifeC = graph.Lifetime(c.Value());
        CHECK(lifeC.firstPass == 3 && lifeC.lastPass == 4 && lifeC.released);
        // A는 pass 1 뒤에 놓이고 C는 pass 3에서 처음 쓰므로 A의 객체를 이어 쓴다. B는 pass 1–3이라
        // A와 겹친다.
        CHECK(!lifeA.reusedWithinGraph && !lifeB.reusedWithinGraph && lifeC.reusedWithinGraph);
        const GraphLifetime lifeUnused = graph.Lifetime(unused.Value());
        CHECK(lifeUnused.firstPass == GraphIndexNone && lifeUnused.references == 0 &&
              !lifeUnused.released);
        // import 자원은 해제하지 않는다.
        const GraphLifetime lifeOutput = graph.Lifetime(output.Value());
        CHECK(lifeOutput.firstPass == 4 && lifeOutput.lastPass == 4 && !lifeOutput.released);
        CHECK(graph.Stats().createdResources == 2);
        CHECK(graph.Stats().reusedWithinGraph == 1);
        // C의 첫 전이(attachment)는 이전 내용 무효(Discard)에서 시작한다.
        bool discardFound = false;
        for (const GraphTransitionRecord& record : graph.Transitions()) {
            if (record.resource == c.Value().index && record.pass == 3) {
                discardFound = record.before == ResourceAccess::Discard && record.attachment;
            }
        }

        CHECK(discardFound);
        const uint32 executed[] = {0, 1, 3, 4};
        CHECK(passLog.Equals(Span<const uint32>(executed)));
    }

    // 풀 반환은 그래프 끝이다. 다음 그래프는 같은 desc를 다시 쓴다(GPU 완료를 기다리지 않는다:
    // 단일 queue).
    const GraphPoolStats pooled = bench.pool.Stats();
    CHECK(pooled.resources == 2 && pooled.inUse == 0);
    {
        RenderGraph graph(bench.Next());
        auto again = graph.CreateTexture(TargetDesc(), "Again");
        REQUIRE(again);
        GraphPassAccesses a0(graph);
        a0.RenderTarget(again.Value());
        REQUIRE(graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                              a0, Logged(0)));
        REQUIRE(graph.Execute());
        CHECK(graph.Stats().reusedResources == 1 && graph.Stats().createdResources == 0);
    }

    CHECK(bench.device.ValidationErrorCount() == 0);
}

namespace {

// 즉시·지연 대조용 그래프다. readMerge면 compute 읽기와 그래픽 읽기가 이어져 지연 모드에서 한
// 상태로 합쳐진다. 같은 그래프 안 재사용은 Deferred만 하므로(Immediate는 앞을 내다볼 수 없다) 두
// 텍스처의 desc를 달리해 재사용이 없는 그래프로 대조한다(재사용은 RenderGraphReuseTests).
void BuildEquivalenceGraph(RenderGraph& graph, RenderHandle external, bool readMerge) noexcept {
    auto scene = graph.CreateTexture(TargetDesc(), "Scene");
    auto blur = graph.CreateTexture(TargetDesc(8), "Blur");
    graphics::BufferDesc bufferDesc;
    bufferDesc.size = 32;
    auto histogram = graph.CreateBuffer(bufferDesc, "Histogram");
    GraphImportOptions options;
    options.finalAccess = ResourceAccess::SrvGraphics;
    auto output = graph.ImportTexture(external, "Output", options);
    REQUIRE(scene && blur && histogram && output);

    GraphPassAccesses a0(graph);
    a0.RenderTarget(scene.Value());
    REQUIRE(
        graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::None, a0, Logged(0)));
    GraphPassAccesses a1(graph);
    a1.Texture(scene.Value(), ResourceAccess::SrvCompute)
        .Buffer(histogram.Value(), ResourceAccess::UavCompute);
    REQUIRE(graph.AddPass(PassNames[1], GraphPassKind::Compute, GraphPassFlags::HasSideEffects, a1,
                          Logged(1)));
    GraphPassAccesses a2(graph);
    if (readMerge) {
        a2.Texture(scene.Value(), ResourceAccess::SrvGraphics);
    }

    a2.RenderTarget(blur.Value());
    if (readMerge) {
        REQUIRE(graph.AddPass(PassNames[2], GraphPassKind::Raster, GraphPassFlags::None, a2,
                              Sampling(2, scene.Value())));
    } else {
        REQUIRE(graph.AddPass(PassNames[2], GraphPassKind::Raster, GraphPassFlags::None, a2,
                              Logged(2)));
    }

    GraphPassAccesses a3(graph);
    a3.Texture(blur.Value(), ResourceAccess::SrvGraphics).RenderTarget(output.Value());
    REQUIRE(graph.AddPass(PassNames[3], GraphPassKind::Raster, GraphPassFlags::None, a3,
                          Sampling(3, blur.Value())));
    REQUIRE(graph.Execute());
}

bool IsTransitionOp(RecordingDevice::Op op) noexcept {
    return op == RecordingDevice::Op::Transition || op == RecordingDevice::Op::BeginTransitions ||
           op == RecordingDevice::Op::EndTransitions;
}

// 전이(분리 전이 포함)를 뺀 장치 호출 열이 같은지다.
bool SameCallsWithoutTransitions(const RecordingDevice& left,
                                 const RecordingDevice& right) noexcept {
    usize l = 0;
    usize r = 0;
    Span<const RecordingDevice::Call> a = left.Calls();
    Span<const RecordingDevice::Call> b = right.Calls();
    for (;;) {
        while (l < a.Size() && IsTransitionOp(a[l].op)) {
            ++l;
        }

        while (r < b.Size() && IsTransitionOp(b[r].op)) {
            ++r;
        }

        if (l == a.Size() || r == b.Size()) {
            return l == a.Size() && r == b.Size();
        }

        if (!(a[l] == b[r])) {
            return false;
        }

        ++l;
        ++r;
    }
}

} // namespace

// (d) 즉시·지연 모드 명령 열 동치: 전이를 뺀 장치 호출 열이 같고, 두 모드 모두 각 pass가 맞는
// 상태를 본다(검증 오류 0). 읽기 병합이 없는 그래프는 전이까지 같다.
TEST(RenderGraph_ImmediateAndDeferredModesAreEquivalent) {
    const bool variants[] = {true, false};
    for (const bool readMerge : variants) {
        GraphBench deferred;
        GraphBench immediate;
        const RenderHandle deferredOutput = deferred.ExternalTarget();
        const RenderHandle immediateOutput = immediate.ExternalTarget();
        passLog.Reset();
        uint32 deferredTransitions = 0;
        {
            RenderGraph graph(deferred.Next(GraphMode::Deferred));
            BuildEquivalenceGraph(graph, deferredOutput, readMerge);
            deferredTransitions = graph.Stats().transitions;
        }

        PassLog deferredLog = passLog;
        passLog.Reset();
        uint32 immediateTransitions = 0;
        {
            RenderGraph graph(immediate.Next(GraphMode::Immediate));
            BuildEquivalenceGraph(graph, immediateOutput, readMerge);
            immediateTransitions = graph.Stats().transitions;
        }

        CHECK(deferredLog.Equals(Span<const uint32>(passLog.values, passLog.count)));
        CHECK(SameCallsWithoutTransitions(deferred.device, immediate.device));
        CHECK(deferred.device.ValidationErrorCount() == 0);
        CHECK(immediate.device.ValidationErrorCount() == 0);
        CHECK(deferred.device.TextureAccess(deferred.DeviceTexture(deferredOutput)) ==
              immediate.device.TextureAccess(immediate.DeviceTexture(immediateOutput)));
        if (readMerge) {
            // 지연 모드는 compute 읽기와 그래픽 읽기를 한 상태로 합쳐 전이가 하나 적다.
            CHECK(deferredTransitions + 1 == immediateTransitions);
        } else {
            CHECK(deferredTransitions == immediateTransitions);
            Span<const RecordingDevice::TransitionCall> a = deferred.device.TransitionLog();
            Span<const RecordingDevice::TransitionCall> b = immediate.device.TransitionLog();
            REQUIRE(a.Size() == b.Size());
            for (usize index = 0; index < a.Size(); ++index) {
                CHECK(a[index] == b[index]);
            }

            Span<const RecordingDevice::Call> calls = deferred.device.Calls();
            REQUIRE(calls.Size() == immediate.device.Calls().Size());
            for (usize index = 0; index < calls.Size(); ++index) {
                CHECK(calls[index] == immediate.device.Calls()[index]);
            }
        }
    }
}

// slice 단위 추적(A0-G): 2D 배열(mip 2 × layer 3)을 import해 layer 1만 UAV로 쓰고 다음 pass가
// 전체를 읽는다. 전이 기록은 같은 전이의 mip·slice 직사각형으로 묶이고 장치 추적 상태와 맞는다.
TEST(RenderGraph_TracksSubresourcesPerSlice) {
    GraphBench bench;
    passLog.Reset();
    graphics::TextureDesc arrayDesc;
    arrayDesc.dimension = graphics::TextureDimension::Texture2DArray;
    arrayDesc.width = 4;
    arrayDesc.height = 4;
    arrayDesc.arraySize = 3;
    arrayDesc.mipLevels = 2;
    arrayDesc.format = graphics::PixelFormat::RGBA8Unorm;
    auto created = bench.device.CreateTexture(arrayDesc, {});
    auto reserved = bench.handles.Reserve(RenderResourceKind::Texture);
    REQUIRE(created && reserved && bench.handles.BindTexture(reserved.Value(), created.Value()));

    RenderGraph graph(bench.Next());
    GraphImportOptions options;
    options.initialAccess = ResourceAccess::SrvGraphics;
    options.finalAccess = ResourceAccess::SrvGraphics;
    options.mipLevels = 2;
    options.slices = 3;
    auto layers = graph.ImportTexture(reserved.Value(), "Layers", options);
    auto sink = graph.CreateBuffer(BufferOf(16), "Sink");
    auto target = graph.CreateTexture(TargetDesc(), "Target");
    REQUIRE(layers && sink && target);
    // compute pass는 열린 장치 기록 안에서 실행되므로 Raster pass로 기록을 연다.
    GraphPassAccesses opener(graph);
    opener.RenderTarget(target.Value());
    REQUIRE(graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                          opener, Logged(0)));
    GraphPassAccesses a0(graph);
    a0.Texture(layers.Value(), ResourceAccess::UavCompute,
               {0, graphics::RemainingSubresources, 1, 1})
        .Buffer(sink.Value(), ResourceAccess::UavCompute);
    REQUIRE(graph.AddPass(PassNames[1], GraphPassKind::Compute, GraphPassFlags::HasSideEffects, a0,
                          Logged(1)));
    GraphPassAccesses a1(graph);
    a1.Texture(layers.Value(), ResourceAccess::SrvCompute)
        .Buffer(sink.Value(), ResourceAccess::UavCompute);
    REQUIRE(graph.AddPass(PassNames[2], GraphPassKind::Compute, GraphPassFlags::HasSideEffects, a1,
                          Logged(2)));
    REQUIRE(graph.Execute());

    const uint32 index = layers.Value().index;
    Span<const GraphTransitionRecord> transitions = graph.Transitions();
    usize found = 0;
    for (const GraphTransitionRecord& record : transitions) {
        if (record.kind != GraphResourceKind::Texture || record.resource != index) {
            continue;
        }

        ++found;
        if (record.pass == 1) {
            // layer 1의 두 mip이 한 기록이다.
            CHECK(record.firstMip == 0 && record.mipCount == 2 && record.firstSlice == 1 &&
                  record.sliceCount == 1 && record.after == ResourceAccess::UavCompute);
        } else if (record.pass == 2) {
            CHECK(record.firstMip == 0 && record.mipCount == 2);
            CHECK(record.after == ResourceAccess::SrvCompute);
        }
    }

    CHECK(found >= 3);
    CHECK(bench.device.ValidationErrorCount() == 0);
    const graphics::TextureHandle device = created.Value();
    CHECK(bench.device.TextureAccess(device, 1, 1) == ResourceAccess::SrvGraphics);
    CHECK(bench.device.TextureAccess(device, 0, 2) == ResourceAccess::SrvGraphics);

    // slice 범위가 밖이면 그 pass 선언은 InvalidArgument다.
    RenderGraph rejected(bench.Next());
    auto imported = rejected.ImportTexture(reserved.Value(), "Layers", options);
    REQUIRE(imported);
    GraphPassAccesses outside(rejected);
    outside.Texture(imported.Value(), ResourceAccess::SrvCompute, {0, 1, 3, 1});
    auto added = rejected.AddPass(PassNames[3], GraphPassKind::Compute,
                                  GraphPassFlags::HasSideEffects, outside, Logged(2));
    CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
}

// import 선언(mip·slice 수)이 장치 텍스처 구성과 다르면 InvalidArgument다
// (Device::GetTextureSubresources 대조).
TEST(RenderGraph_ImportRejectsSubresourceMismatch) {
    GraphBench bench;
    graphics::TextureDesc arrayDesc;
    arrayDesc.dimension = graphics::TextureDimension::Texture2DArray;
    arrayDesc.width = 4;
    arrayDesc.height = 4;
    arrayDesc.arraySize = 3;
    arrayDesc.format = graphics::PixelFormat::RGBA8Unorm;
    auto created = bench.device.CreateTexture(arrayDesc, {});
    auto reserved = bench.handles.Reserve(RenderResourceKind::Texture);
    REQUIRE(created && reserved && bench.handles.BindTexture(reserved.Value(), created.Value()));
    auto shape = bench.device.GetTextureSubresources(created.Value());
    REQUIRE(shape);
    CHECK(shape.Value().mipLevels == 1 && shape.Value().slices == 3);
    CHECK(shape.Value().width == 4 && shape.Value().height == 4);

    RenderGraph graph(bench.Next());
    GraphImportOptions options;
    options.slices = 2;
    auto wrong = graph.ImportTexture(reserved.Value(), "Layers", options);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    options.slices = 3;
    auto right = graph.ImportTexture(reserved.Value(), "Layers", options);
    CHECK(right.IsOk());
}

// mipLevelsFromDevice면 선언한 mip 수와 달라도 장치의 값으로 들인다. 그래서 전이도 장치가 가진
// mip을 모두 덮는다. slice 수는 그대로 대조한다.
TEST(RenderGraph_ImportTakesMipLevelsFromTheDevice) {
    for (const uint32 declared : {1u, 3u, 5u}) {
        GraphBench bench;
        passLog.Reset();
        graphics::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.mipLevels = 3;
        desc.format = graphics::PixelFormat::RGBA8Unorm;
        auto created = bench.device.CreateTexture(desc, {});
        auto reserved = bench.handles.Reserve(RenderResourceKind::Texture);
        REQUIRE(created && reserved &&
                bench.handles.BindTexture(reserved.Value(), created.Value()));

        RenderGraph graph(bench.Next());
        GraphImportOptions options;
        options.mipLevels = declared;
        options.mipLevelsFromDevice = true;
        options.finalAccess = ResourceAccess::SrvGraphics;
        auto source = graph.ImportTexture(reserved.Value(), "Source", options);
        auto target = graph.CreateTexture(TargetDesc(), "Target");
        REQUIRE(source && target);
        CHECK(graph.MipLevels(source.Value()) == 3 && graph.MipLevels(target.Value()) == 1);
        GraphTexture unknown = source.Value();
        ++unknown.graph;
        CHECK(graph.MipLevels(unknown) == 0 && graph.MipLevels(GraphTexture{}) == 0);

        GraphPassAccesses accesses(graph);
        accesses.Texture(source.Value(), ResourceAccess::SrvGraphics).RenderTarget(target.Value());
        REQUIRE(graph.AddPass(PassNames[0], GraphPassKind::Raster, GraphPassFlags::HasSideEffects,
                              accesses, Logged(0)));
        REQUIRE(graph.Execute());
        bool covered = false;
        for (const GraphTransitionRecord& record : graph.Transitions()) {
            covered = covered || (record.kind == GraphResourceKind::Texture &&
                                  record.resource == source.Value().index && record.firstMip == 0 &&
                                  record.mipCount == 3);
        }

        CHECK(covered);

        // 한 프레임에 다시 들일 때도 같다. 앞의 자원을 돌려주고 mip 수는 장치의 것 그대로다.
        RenderGraph sliced(bench.Next());
        auto first = sliced.ImportTexture(reserved.Value(), "Source", options);
        options.mipLevels = declared + 1;
        auto again = sliced.ImportTexture(reserved.Value(), "Again", options);
        REQUIRE(first && again);
        CHECK(again.Value().index == first.Value().index);
        CHECK(sliced.MipLevels(again.Value()) == 3);

        // slice 수와, 장치의 수를 쓰지 않는 import의 mip 수는 앞의 것과 대조한다.
        options.slices = 2;
        CHECK(!sliced.ImportTexture(reserved.Value(), "Source", options));
        options.slices = 1;
        options.mipLevelsFromDevice = false;
        CHECK(!sliced.ImportTexture(reserved.Value(), "Source", options));

        RenderGraph fresh(bench.Next());
        options.mipLevelsFromDevice = true;
        options.slices = 2;
        CHECK(!fresh.ImportTexture(reserved.Value(), "Source", options));
    }
}
} // namespace render_graph_tests_file
