/*
 *  Copyright 2019-2022 Diligent Graphics LLC
 *  Copyright 2015-2019 Egor Yusov
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

#include <sstream>
#include <vector>
#include <thread>

#include "GPUTestingEnvironment.hpp"
#include "DurationQueryHelper.hpp"
#include "ThreadSignal.hpp"

#include "gtest/gtest.h"

using namespace Diligent;
using namespace Diligent::Testing;

extern "C"
{
    int TestQueryCInterface(void* pQuery);
}

namespace
{

// clang-format off
const std::string QueryTest_ProceduralQuadVS{
R"(
struct PSInput
{
    float4 Pos   : SV_POSITION;
};

void main(in uint VertId : SV_VertexID,
          out PSInput PSIn)
{
    float HalfTexel = 0.5 / 512.0;
    float size = 0.25;
    float4 Pos[4];

    Pos[0] = float4(-size-HalfTexel, -size-HalfTexel, 0.0, 1.0);
    Pos[1] = float4(-size-HalfTexel, +size-HalfTexel, 0.0, 1.0);
    Pos[2] = float4(+size-HalfTexel, -size-HalfTexel, 0.0, 1.0);
    Pos[3] = float4(+size-HalfTexel, +size-HalfTexel, 0.0, 1.0);

    PSIn.Pos = Pos[VertId];
}
)"
};

const std::string QueryTest_PS{
R"(
struct PSInput
{
    float4 Pos   : SV_POSITION;
};

float4 main(in PSInput PSIn) : SV_Target
{
    return float4(1.0, 0.0, 0.0, 1.0);
}
)"
};
// clang-format on


class QueryTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        auto* pEnv    = GPUTestingEnvironment::GetInstance();
        auto* pDevice = pEnv->GetDevice();

        TextureDesc TexDesc;
        TexDesc.Name      = "Mips generation test texture";
        TexDesc.Type      = RESOURCE_DIM_TEX_2D;
        TexDesc.Format    = TEX_FORMAT_RGBA8_UNORM;
        TexDesc.Width     = sm_TextureSize;
        TexDesc.Height    = sm_TextureSize;
        TexDesc.BindFlags = BIND_RENDER_TARGET;
        TexDesc.MipLevels = 1;
        TexDesc.Usage     = USAGE_DEFAULT;
        RefCntAutoPtr<ITexture> pRenderTarget;
        pDevice->CreateTexture(TexDesc, nullptr, &pRenderTarget);
        ASSERT_NE(pRenderTarget, nullptr) << "TexDesc:\n"
                                          << TexDesc;
        sm_pRTV = pRenderTarget->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
        ASSERT_NE(sm_pRTV, nullptr);

        GraphicsPipelineStateCreateInfo PSOCreateInfo;
        PipelineStateDesc&              PSODesc          = PSOCreateInfo.PSODesc;
        GraphicsPipelineDesc&           GraphicsPipeline = PSOCreateInfo.GraphicsPipeline;

        PSODesc.Name                 = "Query command test - procedural quad";
        PSODesc.ImmediateContextMask = ~0ull;

        PSODesc.PipelineType                          = PIPELINE_TYPE_GRAPHICS;
        GraphicsPipeline.NumRenderTargets             = 1;
        GraphicsPipeline.RTVFormats[0]                = TexDesc.Format;
        GraphicsPipeline.PrimitiveTopology            = PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
        GraphicsPipeline.DepthStencilDesc.DepthEnable = False;

        ShaderCreateInfo ShaderCI;
        ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
        ShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);

        RefCntAutoPtr<IShader> pVS;
        {
            ShaderCI.EntryPoint = "main";
            ShaderCI.Desc       = {"Query test vertex shader", SHADER_TYPE_VERTEX, true};
            ShaderCI.Source     = QueryTest_ProceduralQuadVS.c_str();
            pDevice->CreateShader(ShaderCI, &pVS);
            ASSERT_NE(pVS, nullptr);
        }

        RefCntAutoPtr<IShader> pPS;
        {
            ShaderCI.Desc       = {"Query test pixel shader", SHADER_TYPE_PIXEL, true};
            ShaderCI.EntryPoint = "main";
            ShaderCI.Source     = QueryTest_PS.c_str();
            pDevice->CreateShader(ShaderCI, &pPS);
            ASSERT_NE(pVS, nullptr);
        }

        PSOCreateInfo.pVS = pVS;
        PSOCreateInfo.pPS = pPS;
        pDevice->CreateGraphicsPipelineState(PSOCreateInfo, &sm_pPSO);
        ASSERT_NE(sm_pPSO, nullptr);
    }

    static void TearDownTestSuite()
    {
        sm_pPSO.Release();
        sm_pRTV.Release();

        auto* pEnv = GPUTestingEnvironment::GetInstance();
        pEnv->Reset();
    }

    static void DrawQuad(IDeviceContext* pContext)
    {
        ITextureView* pRTVs[] = {sm_pRTV};
        pContext->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        const float ClearColor[] = {0.f, 0.f, 0.f, 0.0f};
        pContext->ClearRenderTarget(pRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        pContext->SetPipelineState(sm_pPSO);

        DrawAttribs drawAttrs{4, DRAW_FLAG_VERIFY_ALL, 32};
        pContext->Draw(drawAttrs);
    }

    static constexpr Uint32 sm_NumTestQueries = 3;
    static constexpr Uint32 sm_NumFrames      = 5;

    void InitTestQueries(IDeviceContext* pContext, std::vector<RefCntAutoPtr<IQuery>>& Queries, const QueryDesc& queryDesc)
    {
        auto* pEnv       = GPUTestingEnvironment::GetInstance();
        auto* pDevice    = pEnv->GetDevice();
        auto  deviceInfo = pDevice->GetDeviceInfo();

        if (Queries.empty())
        {
            Queries.resize(sm_NumTestQueries);
            for (auto& pQuery : Queries)
            {
                pDevice->CreateQuery(queryDesc, &pQuery);
                ASSERT_NE(pQuery, nullptr) << "Failed to create pipeline stats query";
            }
        }

        // Nested queries are not supported by OpenGL and Vulkan
        for (Uint32 i = 0; i < sm_NumTestQueries; ++i)
        {
            pContext->BeginQuery(Queries[i]);
            for (Uint32 j = 0; j < i + 1; ++j)
            {
                DrawQuad(pContext);
                // WebGPU measures complete passes. Exercise one or more
                // passes per query and end the query after the last pass closes.
                if (deviceInfo.IsWebGPUDevice() && queryDesc.Type == QUERY_TYPE_DURATION)
                {
                    pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
                }
            }
            pContext->EndQuery(Queries[i]);
            Queries[i]->GetData(nullptr, 0);

            if (deviceInfo.IsMetalDevice())
            {
                // Metal may not support queries for draw calls.
                // Flush() is one of the ways to begin new render pass.
                pContext->Flush();
            }
        }

        if (queryDesc.Type == QUERY_TYPE_DURATION)
        {
            // FinishFrame() must be called to finish the disjoint query
            pContext->Flush();
            pContext->FinishFrame();
        }
        pContext->WaitForIdle();
        if (deviceInfo.IsGLDevice())
        {
            // glFinish() is not a guarantee that queries will become available.
            // Even using glFenceSync + glClientWaitSync does not help.
            for (Uint32 i = 0; i < sm_NumTestQueries; ++i)
            {
                WaitForQuery(Queries[i]);
            }
        }
    }

    static void WaitForQuery(IQuery* pQuery)
    {
        while (!pQuery->GetData(nullptr, 0))
            std::this_thread::sleep_for(std::chrono::microseconds{1});
    }

    static constexpr Uint32 sm_TextureSize = 512;

    static RefCntAutoPtr<ITextureView>   sm_pRTV;
    static RefCntAutoPtr<IPipelineState> sm_pPSO;
};

RefCntAutoPtr<ITextureView>   QueryTest::sm_pRTV;
RefCntAutoPtr<IPipelineState> QueryTest::sm_pPSO;

TEST_F(QueryTest, PipelineStats)
{
    const auto& DeviceInfo = GPUTestingEnvironment::GetInstance()->GetDevice()->GetDeviceInfo();
    if (!DeviceInfo.Features.PipelineStatisticsQueries)
    {
        GTEST_SKIP() << "Pipeline statistics queries are not supported by this device";
    }

    const auto IsGL = DeviceInfo.IsGLDevice();

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    auto* pEnv = GPUTestingEnvironment::GetInstance();
    for (Uint32 q = 0; q < pEnv->GetNumImmediateContexts(); ++q)
    {
        auto* pContext = pEnv->GetDeviceContext(q);

        if ((pContext->GetDesc().QueueType & COMMAND_QUEUE_TYPE_GRAPHICS) != COMMAND_QUEUE_TYPE_GRAPHICS)
            continue;

        QueryDesc queryDesc;
        queryDesc.Name = "Pipeline stats query";
        queryDesc.Type = QUERY_TYPE_PIPELINE_STATISTICS;

        std::vector<RefCntAutoPtr<IQuery>> Queries;
        for (Uint32 frame = 0; frame < sm_NumFrames; ++frame)
        {
            InitTestQueries(pContext, Queries, queryDesc);

            for (Uint32 i = 0; i < sm_NumTestQueries; ++i)
            {
                Uint32 DrawCounter = 1 + i;

                QueryDataPipelineStatistics QueryData;

                auto QueryReady = Queries[i]->GetData(nullptr, 0);
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                QueryReady = Queries[i]->GetData(&QueryData, sizeof(QueryData));
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                if (!IsGL)
                {
                    EXPECT_GE(QueryData.InputVertices, 4 * DrawCounter);
                    EXPECT_GE(QueryData.InputPrimitives, 2 * DrawCounter);
                    EXPECT_GE(QueryData.ClippingPrimitives, 2 * DrawCounter);
                    EXPECT_GE(QueryData.VSInvocations, 4 * DrawCounter);
                    auto NumPixels = sm_TextureSize * sm_TextureSize / 16;
                    EXPECT_GE(QueryData.PSInvocations, NumPixels * DrawCounter);
                }
                EXPECT_GE(QueryData.ClippingInvocations, 2 * DrawCounter);
            }
        }
    }
}

TEST_F(QueryTest, Occlusion)
{
    const auto& DeviceInfo = GPUTestingEnvironment::GetInstance()->GetDevice()->GetDeviceInfo();
    if (!DeviceInfo.Features.OcclusionQueries)
    {
        GTEST_SKIP() << "Occlusion queries are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    auto* pEnv = GPUTestingEnvironment::GetInstance();
    for (Uint32 q = 0; q < pEnv->GetNumImmediateContexts(); ++q)
    {
        auto* pContext = pEnv->GetDeviceContext(q);

        if ((pContext->GetDesc().QueueType & COMMAND_QUEUE_TYPE_GRAPHICS) != COMMAND_QUEUE_TYPE_GRAPHICS)
            continue;

        QueryDesc queryDesc;
        queryDesc.Name = "Occlusion query";
        queryDesc.Type = QUERY_TYPE_OCCLUSION;

        std::vector<RefCntAutoPtr<IQuery>> Queries;
        for (Uint32 frame = 0; frame < sm_NumFrames; ++frame)
        {
            InitTestQueries(pContext, Queries, queryDesc);

            for (Uint32 i = 0; i < sm_NumTestQueries; ++i)
            {
                Uint32 DrawCounter = 1 + i;

                QueryDataOcclusion QueryData;

                auto QueryReady = Queries[i]->GetData(nullptr, 0);
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                QueryReady = Queries[i]->GetData(&QueryData, sizeof(QueryData));
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                auto NumPixels = sm_TextureSize * sm_TextureSize / 16;

                // Bug in Dawn D3D12 backend
                if (DeviceInfo.IsWebGPUDevice())
                    EXPECT_GE(QueryData.NumSamples, 1);
                else
                    EXPECT_GE(QueryData.NumSamples, NumPixels * DrawCounter);
            }
        }
    }
}

TEST_F(QueryTest, BinaryOcclusion)
{
    const auto& DeviceInfo = GPUTestingEnvironment::GetInstance()->GetDevice()->GetDeviceInfo();
    if (!DeviceInfo.Features.BinaryOcclusionQueries)
    {
        GTEST_SKIP() << "Binary occlusion queries are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    auto* pEnv = GPUTestingEnvironment::GetInstance();
    for (Uint32 q = 0; q < pEnv->GetNumImmediateContexts(); ++q)
    {
        auto* pContext = pEnv->GetDeviceContext(q);

        if ((pContext->GetDesc().QueueType & COMMAND_QUEUE_TYPE_GRAPHICS) != COMMAND_QUEUE_TYPE_GRAPHICS)
            continue;

        QueryDesc queryDesc;
        queryDesc.Name = "Binary occlusion query";
        queryDesc.Type = QUERY_TYPE_BINARY_OCCLUSION;

        std::vector<RefCntAutoPtr<IQuery>> Queries;
        for (Uint32 frame = 0; frame < sm_NumFrames; ++frame)
        {
            InitTestQueries(pContext, Queries, queryDesc);

            for (Uint32 i = 0; i < sm_NumTestQueries; ++i)
            {
                QueryDataBinaryOcclusion QueryData;

                auto QueryReady = Queries[i]->GetData(nullptr, 0);
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                Queries[i]->GetData(&QueryData, sizeof(QueryData));
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                EXPECT_TRUE(QueryData.AnySamplePassed);
            }
        }
    }
}

TEST_F(QueryTest, Timestamp)
{
    auto* pEnv    = GPUTestingEnvironment::GetInstance();
    auto* pDevice = pEnv->GetDevice();

    const auto& DeviceInfo = pDevice->GetDeviceInfo();
    if (!DeviceInfo.Features.TimestampQueries)
    {
        GTEST_SKIP() << "Timestamp queries are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    for (Uint32 q = 0; q < pEnv->GetNumImmediateContexts(); ++q)
    {
        auto* pContext = pEnv->GetDeviceContext(q);

        if ((pContext->GetDesc().QueueType & COMMAND_QUEUE_TYPE_GRAPHICS) != COMMAND_QUEUE_TYPE_GRAPHICS)
            continue;

        QueryDesc queryDesc;
        queryDesc.Name = "Timestamp query";
        queryDesc.Type = QUERY_TYPE_TIMESTAMP;

        RefCntAutoPtr<IQuery> pQueryStart;
        pDevice->CreateQuery(queryDesc, &pQueryStart);
        ASSERT_NE(pQueryStart, nullptr) << "Failed to create timestamp query";

        RefCntAutoPtr<IQuery> pQueryEnd;
        pDevice->CreateQuery(queryDesc, &pQueryEnd);
        ASSERT_NE(pQueryEnd, nullptr) << "Failed to create timestamp query";

        for (Uint32 frame = 0; frame < sm_NumFrames; ++frame)
        {
            pContext->EndQuery(pQueryStart);
            pQueryStart->GetData(nullptr, 0);
            DrawQuad(pContext);
            pContext->EndQuery(pQueryEnd);
            pQueryEnd->GetData(nullptr, 0);

            pContext->Flush();
            pContext->FinishFrame();
            pContext->WaitForIdle();
            if (pDevice->GetDeviceInfo().IsGLDevice())
            {
                // glFinish() is not a guarantee that queries will become available
                // Even using glFenceSync + glClientWaitSync does not help.
                WaitForQuery(pQueryStart);
                WaitForQuery(pQueryEnd);
            }

            QueryDataTimestamp QueryStartData, QueryEndData;

            auto QueryReady = pQueryStart->GetData(nullptr, 0);
            ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
            QueryReady = pQueryStart->GetData(&QueryStartData, sizeof(QueryStartData));
            ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";

            QueryReady = pQueryEnd->GetData(nullptr, 0);
            ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
            QueryReady = pQueryEnd->GetData(&QueryEndData, sizeof(QueryEndData), false);
            ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
            EXPECT_EQ(TestQueryCInterface(pQueryEnd.RawPtr()), 0);
            if (DeviceInfo.IsWebGPUDevice())
            {
                // Timestamp quantization can round both boundaries to the same tick.
                EXPECT_EQ(QueryStartData.Frequency, 1'000'000'000u);
                EXPECT_EQ(QueryEndData.Frequency, QueryStartData.Frequency);
                EXPECT_GE(QueryEndData.Counter, QueryStartData.Counter);
            }
            else
            {
                EXPECT_TRUE(QueryStartData.Frequency == 0 || QueryEndData.Frequency == 0 || QueryEndData.Counter > QueryStartData.Counter);
            }
        }
    }
}


TEST_F(QueryTest, Duration)
{
    const auto& DeviceInfo = GPUTestingEnvironment::GetInstance()->GetDevice()->GetDeviceInfo();
    if (!DeviceInfo.Features.DurationQueries)
    {
        GTEST_SKIP() << "Duration queries are not supported by this device";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    auto* pEnv = GPUTestingEnvironment::GetInstance();
    for (Uint32 q = 0; q < pEnv->GetNumImmediateContexts(); ++q)
    {
        auto* pContext = pEnv->GetDeviceContext(q);

        if ((pContext->GetDesc().QueueType & COMMAND_QUEUE_TYPE_GRAPHICS) != COMMAND_QUEUE_TYPE_GRAPHICS)
            continue;

        QueryDesc queryDesc;
        queryDesc.Name = "Duration query";
        queryDesc.Type = QUERY_TYPE_DURATION;

        std::vector<RefCntAutoPtr<IQuery>> Queries;
        for (Uint32 frame = 0; frame < sm_NumFrames; ++frame)
        {
            InitTestQueries(pContext, Queries, queryDesc);

            for (Uint32 i = 0; i < sm_NumTestQueries; ++i)
            {
                QueryDataDuration QueryData;

                auto QueryReady = Queries[i]->GetData(nullptr, 0);
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                QueryReady = Queries[i]->GetData(&QueryData, sizeof(QueryData));
                ASSERT_TRUE(QueryReady) << "Query data must be available after idling the context";
                if (DeviceInfo.IsWebGPUDevice())
                {
                    EXPECT_EQ(QueryData.Frequency, 1'000'000'000u);
                }
                else
                {
                    EXPECT_TRUE(QueryData.Frequency == 0 || QueryData.Duration > 0);
                }
            }
        }
    }
}

// Reuse a duration query across a compute pass, a deferred clear and a render
// pass. Only the scopes containing an actual pass should report a valid timer.
TEST_F(QueryTest, WebGPUDurationPassBoundaries)
{
    GPUTestingEnvironment* pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice  = pEnv->GetDevice();
    IDeviceContext*        pContext = pEnv->GetDeviceContext();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice() || !pDevice->GetDeviceInfo().Features.DurationQueries)
    {
        GTEST_SKIP() << "WebGPU duration queries are unavailable";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc           = {"Duration query test - CS", SHADER_TYPE_COMPUTE};
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_WGSL;
    ShaderCI.EntryPoint     = "main";
    ShaderCI.Source         = "@compute @workgroup_size(1) fn main() {}";
    RefCntAutoPtr<IShader> pCS;
    pDevice->CreateShader(ShaderCI, &pCS);
    ASSERT_NE(pCS, nullptr);

    ComputePipelineStateCreateInfo PSOCreateInfo;
    PSOCreateInfo.PSODesc.Name = "Duration query test - compute PSO";
    PSOCreateInfo.pCS          = pCS;
    RefCntAutoPtr<IPipelineState> pPSO;
    pDevice->CreateComputePipelineState(PSOCreateInfo, &pPSO);
    ASSERT_NE(pPSO, nullptr);

    RefCntAutoPtr<IQuery> pQuery;
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_DURATION}, &pQuery);
    ASSERT_NE(pQuery, nullptr);

    // Both dispatches belong to the same timed pass, even though EndQuery
    // is called between them.
    pContext->BeginQuery(pQuery);
    pContext->SetPipelineState(pPSO);
    pContext->DispatchCompute(DispatchComputeAttribs{1, 1, 1});
    pContext->EndQuery(pQuery);
    pContext->DispatchCompute(DispatchComputeAttribs{1, 1, 1});
    pContext->WaitForIdle();

    QueryDataDuration Data;
    ASSERT_TRUE(pQuery->GetData(&Data, sizeof(Data)));
    EXPECT_EQ(Data.Frequency, 1'000'000'000u);

    // The clear is deferred until a draw starts the render pass.
    pContext->SetPipelineState(pPSO);
    pContext->DispatchCompute(DispatchComputeAttribs{1, 1, 1});
    ITextureView* pRTV = sm_pRTV;
    pContext->SetRenderTargets(1, &pRTV, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    const float ClearColor[4]{};
    pContext->BeginQuery(pQuery);
    pContext->ClearRenderTarget(pRTV, ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->EndQuery(pQuery);
    ASSERT_TRUE(pQuery->GetData(&Data, sizeof(Data)));
    EXPECT_EQ(Data.Frequency, 0u);
    EXPECT_EQ(Data.Duration, 0u);

    // The clear remains pending across both query boundaries and becomes
    // the load operation of the pass that contains both draws.
    pContext->BeginQuery(pQuery);
    pContext->SetPipelineState(sm_pPSO);
    const DrawAttribs DrawAttrs{4, DRAW_FLAG_VERIFY_ALL};
    pContext->Draw(DrawAttrs);
    pContext->EndQuery(pQuery);
    pContext->Draw(DrawAttrs);
    pContext->WaitForIdle();
    ASSERT_TRUE(pQuery->GetData(&Data, sizeof(Data)));
    EXPECT_EQ(Data.Frequency, 1'000'000'000u);
}

// Standalone timestamps and duration queries must share the same pass boundaries,
// including queries issued inside a pass and after the last pass has closed.
TEST_F(QueryTest, WebGPUSharedPassTimestamps)
{
    GPUTestingEnvironment*  pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*          pDevice  = pEnv->GetDevice();
    IDeviceContext*         pContext = pEnv->GetDeviceContext();
    const RenderDeviceInfo& Info     = pDevice->GetDeviceInfo();
    if (!Info.IsWebGPUDevice())
    {
        GTEST_SKIP() << "This test requires WebGPU";
    }

    ASSERT_EQ(Info.Features.DurationQueries, Info.Features.TimestampQueries);
    if (!Info.Features.TimestampQueries)
    {
        GTEST_SKIP() << "WebGPU time queries are unavailable";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    RefCntAutoPtr<IQuery> pStart, pEnd, pLast, pDuration, pInner;
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_TIMESTAMP}, &pStart);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_TIMESTAMP}, &pEnd);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_TIMESTAMP}, &pLast);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_DURATION}, &pDuration);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_DURATION}, &pInner);
    ASSERT_TRUE(pStart && pEnd && pLast && pDuration && pInner);

    pContext->EndQuery(pStart);
    EXPECT_FALSE(pStart->GetData(nullptr, 0));
    pContext->BeginQuery(pDuration);
    DrawQuad(pContext);
    pContext->BeginQuery(pInner);
    pContext->EndQuery(pInner);
    pContext->EndQuery(pEnd);
    pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
    DrawQuad(pContext);
    pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
    pContext->EndQuery(pLast);
    pContext->EndQuery(pDuration);
    pContext->WaitForIdle();

    QueryDataTimestamp Start, End, Last;
    QueryDataDuration  Inner, Duration;
    ASSERT_TRUE(pStart->GetData(&Start, sizeof(Start)));
    ASSERT_TRUE(pEnd->GetData(&End, sizeof(End)));
    ASSERT_TRUE(pLast->GetData(&Last, sizeof(Last)));
    ASSERT_TRUE(pInner->GetData(&Inner, sizeof(Inner)));
    ASSERT_TRUE(pDuration->GetData(&Duration, sizeof(Duration)));
    EXPECT_EQ(Start.Frequency, 1'000'000'000u);
    EXPECT_EQ(End.Frequency, Start.Frequency);
    EXPECT_EQ(Last.Frequency, Start.Frequency);
    EXPECT_EQ(Inner.Frequency, Start.Frequency);
    EXPECT_EQ(Duration.Frequency, Start.Frequency);
    EXPECT_EQ(Inner.Duration, End.Counter - Start.Counter);
    EXPECT_EQ(Duration.Duration, Last.Counter - Start.Counter);

    // Reuse the timestamp without a pass. A flush must not return the end
    // of a pass from the previous submission or stale data from a reused slot.
    pContext->EndQuery(pLast);
    EXPECT_FALSE(pLast->GetData(nullptr, 0));
    pContext->WaitForIdle();
    ASSERT_TRUE(pLast->GetData(&Last, sizeof(Last)));
    EXPECT_EQ(Last.Frequency, 0u);
    EXPECT_EQ(Last.Counter, 0u);
}

// Create the first time queries after a pass has started. Its missing timestamps
// must stay invalid even when the next pass records both boundaries.
TEST_F(QueryTest, WebGPUUntimedPass)
{
    GPUTestingEnvironment*  pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*          pDevice  = pEnv->GetDevice();
    IDeviceContext*         pContext = pEnv->GetDeviceContext();
    const RenderDeviceInfo& Info     = pDevice->GetDeviceInfo();
    if (!Info.IsWebGPUDevice() || !Info.Features.TimestampQueries || !Info.Features.DurationQueries)
    {
        GTEST_SKIP() << "WebGPU time queries are unavailable";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    DrawQuad(pContext);
    RefCntAutoPtr<IQuery> pInside, pAfter, pDuration;
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_TIMESTAMP}, &pInside);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_TIMESTAMP}, &pAfter);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_DURATION}, &pDuration);
    ASSERT_TRUE(pInside && pAfter && pDuration);

    pContext->EndQuery(pInside);
    pContext->BeginQuery(pDuration);
    pContext->SetRenderTargets(0, nullptr, nullptr, RESOURCE_STATE_TRANSITION_MODE_NONE);
    pContext->EndQuery(pAfter);
    DrawQuad(pContext);
    pContext->EndQuery(pDuration);
    pContext->WaitForIdle();

    QueryDataTimestamp Inside, After;
    QueryDataDuration  Duration;
    ASSERT_TRUE(pInside->GetData(&Inside, sizeof(Inside)));
    ASSERT_TRUE(pAfter->GetData(&After, sizeof(After)));
    ASSERT_TRUE(pDuration->GetData(&Duration, sizeof(Duration)));
    EXPECT_EQ(Inside.Frequency, 0u);
    EXPECT_EQ(After.Frequency, 0u);
    EXPECT_EQ(Duration.Frequency, 0u);

    // Reuse the queries before the first pass of a new submission.
    pContext->EndQuery(pInside);
    pContext->BeginQuery(pDuration);
    DrawQuad(pContext);
    pContext->EndQuery(pDuration);
    pContext->WaitForIdle();
    ASSERT_TRUE(pInside->GetData(&Inside, sizeof(Inside)));
    ASSERT_TRUE(pDuration->GetData(&Duration, sizeof(Duration)));
    EXPECT_EQ(Inside.Frequency, 1'000'000'000u);
    EXPECT_EQ(Duration.Frequency, Inside.Frequency);
}

// Simulate presenting multiple canvases while retaining a duration query.
// The next query must be ready after a single WaitForIdle().
TEST_F(QueryTest, WebGPURetainedQueryReadback)
{
    GPUTestingEnvironment* pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice  = pEnv->GetDevice();
    IDeviceContext*        pContext = pEnv->GetDeviceContext();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice() || !pDevice->GetDeviceInfo().Features.DurationQueries)
    {
        GTEST_SKIP() << "WebGPU duration queries are unavailable";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    RefCntAutoPtr<IQuery> pFirst, pSecond;
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_DURATION}, &pFirst);
    pDevice->CreateQuery(QueryDesc{QUERY_TYPE_DURATION}, &pSecond);
    ASSERT_TRUE(pFirst && pSecond);

    pContext->BeginQuery(pFirst);
    DrawQuad(pContext);
    pContext->EndQuery(pFirst);

    // Each Present() calls Flush(). Resolving the same result on every flush
    // would exhaust all 16 staging buffers before the browser can run callbacks.
    for (Uint32 i = 0; i < 16; ++i)
    {
        pContext->Flush();
    }

    pContext->BeginQuery(pSecond);
    DrawQuad(pContext);
    pContext->EndQuery(pSecond);
    pContext->WaitForIdle();

    QueryDataDuration Data;
    ASSERT_TRUE(pFirst->GetData(&Data, sizeof(Data)));
    EXPECT_EQ(Data.Frequency, 1'000'000'000u);
    ASSERT_TRUE(pSecond->GetData(&Data, sizeof(Data)));
    EXPECT_EQ(Data.Frequency, 1'000'000'000u);
}

// An empty frame produces invalid timestamps. The helper must discard that
// pair and return the following frame's measurement on the next poll.
TEST_F(QueryTest, WebGPUDurationHelperEmptyFrame)
{
    GPUTestingEnvironment* pEnv     = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice  = pEnv->GetDevice();
    IDeviceContext*        pContext = pEnv->GetDeviceContext();
    if (!pDevice->GetDeviceInfo().IsWebGPUDevice() || !pDevice->GetDeviceInfo().Features.TimestampQueries)
    {
        GTEST_SKIP() << "WebGPU timestamp queries are unavailable";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    DurationQueryHelper Helper{pDevice, 2};
    double              Duration = -1;
    Helper.Begin(pContext);
    EXPECT_FALSE(Helper.End(pContext, Duration));
    pContext->WaitForIdle();

    Helper.Begin(pContext);
    DrawQuad(pContext);
    EXPECT_FALSE(Helper.End(pContext, Duration));
    EXPECT_EQ(Duration, -1);
    pContext->WaitForIdle();

    Helper.Begin(pContext);
    DrawQuad(pContext);
    EXPECT_TRUE(Helper.End(pContext, Duration));
    EXPECT_GE(Duration, 0);
}

TEST_F(QueryTest, DeferredContexts)
{
    auto* const pEnv       = GPUTestingEnvironment::GetInstance();
    auto* const pDevice    = pEnv->GetDevice();
    const auto& DeviceInfo = pDevice->GetDeviceInfo();
    if (!DeviceInfo.Features.DurationQueries && !DeviceInfo.Features.TimestampQueries)
    {
        GTEST_SKIP() << "Time queries are not supported by this device";
    }

    Uint32 NumDeferredCtx = static_cast<Uint32>(pEnv->GetNumDeferredContexts());
    if (NumDeferredCtx == 0)
    {
        GTEST_SKIP() << "Deferred contexts are not supported by this device";
    }

    if (DeviceInfo.IsMetalDevice())
    {
        GTEST_SKIP() << "Queries are not supported in deferred contexts on Metal";
    }

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    std::vector<RefCntAutoPtr<IQuery>> pDurations;
    if (DeviceInfo.Features.DurationQueries)
    {
        QueryDesc queryDesc;
        queryDesc.Name = "Duration query";
        queryDesc.Type = QUERY_TYPE_DURATION;
        pDurations.resize(NumDeferredCtx);
        for (Uint32 i = 0; i < NumDeferredCtx; ++i)
        {
            pDevice->CreateQuery(queryDesc, &pDurations[i]);
            ASSERT_NE(pDurations[i], nullptr);
        }
    }

    std::vector<RefCntAutoPtr<IQuery>> pStartTimestamps, pEndTimestamps;
    if (DeviceInfo.Features.TimestampQueries)
    {
        QueryDesc queryDesc;
        queryDesc.Type = QUERY_TYPE_TIMESTAMP;
        pStartTimestamps.resize(NumDeferredCtx);
        pEndTimestamps.resize(NumDeferredCtx);
        for (Uint32 i = 0; i < NumDeferredCtx; ++i)
        {
            queryDesc.Name = "Start timestamp query";
            pDevice->CreateQuery(queryDesc, &pStartTimestamps[i]);
            ASSERT_NE(pStartTimestamps[i], nullptr);

            queryDesc.Name = "End timestamp query";
            pDevice->CreateQuery(queryDesc, &pEndTimestamps[i]);
            ASSERT_NE(pEndTimestamps[i], nullptr);
        }
    }

    auto* pSwapChain = pEnv->GetSwapChain();
    for (Uint32 q = 0; q < pEnv->GetNumImmediateContexts(); ++q)
    {
        auto* pImmediateCtx = pEnv->GetDeviceContext(q);

        if ((pImmediateCtx->GetDesc().QueueType & COMMAND_QUEUE_TYPE_GRAPHICS) != COMMAND_QUEUE_TYPE_GRAPHICS)
            continue;

        const float ClearColor[] = {0.25f, 0.5f, 0.75f, 1.0f};

        ITextureView* pRTVs[] = {pSwapChain->GetCurrentBackBufferRTV()};
        pImmediateCtx->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        pImmediateCtx->ClearRenderTarget(pRTVs[0], ClearColor, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        std::vector<std::thread>                 WorkerThreads(NumDeferredCtx);
        std::vector<RefCntAutoPtr<ICommandList>> CmdLists(NumDeferredCtx);
        std::vector<ICommandList*>               CmdListPtrs(NumDeferredCtx);

        std::atomic<Uint32> NumCmdListsReady{0};
        Threading::Signal   FinishFrameSignal;
        Threading::Signal   ExecuteCommandListsSignal;
        for (Uint32 i = 0; i < NumDeferredCtx; ++i)
        {
            WorkerThreads[i] = std::thread(
                [&](Uint32 thread_id) //
                {
                    auto* pCtx = pEnv->GetDeferredContext(thread_id);

                    pCtx->Begin(pImmediateCtx->GetDesc().ContextId);
                    pCtx->SetRenderTargets(1, pRTVs, nullptr, RESOURCE_STATE_TRANSITION_MODE_VERIFY);

                    pCtx->SetPipelineState(sm_pPSO);

                    if (DeviceInfo.Features.DurationQueries)
                        pCtx->BeginQuery(pDurations[thread_id]);

                    if (DeviceInfo.Features.TimestampQueries)
                        pCtx->EndQuery(pStartTimestamps[thread_id]);

                    DrawAttribs drawAttrs{4, DRAW_FLAG_VERIFY_ALL, 32};
                    pCtx->Draw(drawAttrs);

                    if (DeviceInfo.Features.DurationQueries)
                        pCtx->EndQuery(pDurations[thread_id]);

                    if (DeviceInfo.Features.TimestampQueries)
                        pCtx->EndQuery(pEndTimestamps[thread_id]);

                    pCtx->FinishCommandList(&CmdLists[thread_id]);
                    CmdListPtrs[thread_id] = CmdLists[thread_id];

                    // Atomically increment the number of completed threads
                    const auto NumReadyLists = NumCmdListsReady.fetch_add(1) + 1;
                    if (NumReadyLists == NumDeferredCtx)
                        ExecuteCommandListsSignal.Trigger();

                    FinishFrameSignal.Wait(true, NumDeferredCtx);

                    // IMPORTANT: In Metal backend FinishFrame must be called from the same
                    //            thread that issued rendering commands.
                    pCtx->FinishFrame();
                },
                i);
        }

        // Wait for the worker threads
        ExecuteCommandListsSignal.Wait(true, 1);

        pImmediateCtx->ExecuteCommandLists(NumDeferredCtx, CmdListPtrs.data());

        FinishFrameSignal.Trigger(true);
        for (auto& t : WorkerThreads)
            t.join();

        pImmediateCtx->WaitForIdle();

        for (IQuery* pQuery : pDurations)
        {
            QueryDataDuration QueryData;

            auto QueryReady = pQuery->GetData(nullptr, 0);
            EXPECT_TRUE(QueryReady) << "Query data must be available after idling the context";
            pQuery->GetData(&QueryData, sizeof(QueryData));
            EXPECT_TRUE(QueryReady) << "Query data must be available after idling the context";
            EXPECT_TRUE(QueryData.Frequency == 0 || QueryData.Duration > 0);
        }

        if (DeviceInfo.Features.TimestampQueries)
        {
            for (Uint32 i = 0; i < NumDeferredCtx; ++i)
            {
                IQuery* pQueryStart = pStartTimestamps[i];
                IQuery* pQueryEnd   = pEndTimestamps[i];

                QueryDataTimestamp QueryStartData, QueryEndData;

                auto QueryReady = pQueryStart->GetData(nullptr, 0);
                EXPECT_TRUE(QueryReady) << "Query data must be available after idling the context";
                QueryReady = pQueryStart->GetData(&QueryStartData, sizeof(QueryStartData));
                EXPECT_TRUE(QueryReady) << "Query data must be available after idling the context";

                QueryReady = pQueryEnd->GetData(nullptr, 0);
                EXPECT_TRUE(QueryReady) << "Query data must be available after idling the context";
                QueryReady = pQueryEnd->GetData(&QueryEndData, sizeof(QueryEndData), false);
                EXPECT_TRUE(QueryReady) << "Query data must be available after idling the context";
                EXPECT_TRUE(QueryStartData.Frequency == 0 || QueryEndData.Frequency == 0 || QueryEndData.Counter > QueryStartData.Counter);
            }
        }
    }
}

} // namespace
