/*
 *  Copyright 2026 Diligent Graphics LLC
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


#include "WinHPreface.h"
#include <d3d12.h>
#include "WinHPostface.h"

#include "RenderDeviceD3D12.h"
#include "DeviceContextD3D12.h"
#include "BufferD3D12.h"

#include "GPUTestingEnvironment.hpp"
#include "GraphicsTypesX.hpp"
#include "MapHelper.hpp"
#include "RefCntAutoPtr.hpp"

#include "gtest/gtest.h"

using namespace Diligent;
using namespace Diligent::Testing;

namespace
{

// Counts the root constant buffer views that are set in native command lists
class RootCBVCallCounter
{
public:
    explicit RootCBVCallCounter(ID3D12GraphicsCommandList* pCmdList) :
        m_pVTable{*reinterpret_cast<void***>(pCmdList)}
    {
        NumCalls               = 0;
        OrigSetComputeRootCBV  = reinterpret_cast<SetRootCBVType>(ReplaceMethod(SetComputeRootCBVIndex, reinterpret_cast<void*>(SetComputeRootCBV)));
        OrigSetGraphicsRootCBV = reinterpret_cast<SetRootCBVType>(ReplaceMethod(SetGraphicsRootCBVIndex, reinterpret_cast<void*>(SetGraphicsRootCBV)));
    }

    ~RootCBVCallCounter()
    {
        ReplaceMethod(SetComputeRootCBVIndex, reinterpret_cast<void*>(OrigSetComputeRootCBV));
        ReplaceMethod(SetGraphicsRootCBVIndex, reinterpret_cast<void*>(OrigSetGraphicsRootCBV));
    }

    // clang-format off
    RootCBVCallCounter           (const RootCBVCallCounter&) = delete;
    RootCBVCallCounter& operator=(const RootCBVCallCounter&) = delete;
    // clang-format on

    // Returns the number of calls since the previous call to this method
    Uint32 GetNumCalls()
    {
        const Uint32 Calls = NumCalls;
        NumCalls           = 0;
        return Calls;
    }

    UINT GetLastRootIndex() const { return LastRootIndex; }

private:
    using SetRootCBVType = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT, D3D12_GPU_VIRTUAL_ADDRESS);

    // Method positions in ID3D12GraphicsCommandListVtbl
    static constexpr size_t SetComputeRootCBVIndex  = 37;
    static constexpr size_t SetGraphicsRootCBVIndex = 38;

    static void STDMETHODCALLTYPE SetComputeRootCBV(ID3D12GraphicsCommandList* pCmdList, UINT RootIndex, D3D12_GPU_VIRTUAL_ADDRESS Address)
    {
        ++NumCalls;
        LastRootIndex = RootIndex;
        OrigSetComputeRootCBV(pCmdList, RootIndex, Address);
    }

    static void STDMETHODCALLTYPE SetGraphicsRootCBV(ID3D12GraphicsCommandList* pCmdList, UINT RootIndex, D3D12_GPU_VIRTUAL_ADDRESS Address)
    {
        ++NumCalls;
        LastRootIndex = RootIndex;
        OrigSetGraphicsRootCBV(pCmdList, RootIndex, Address);
    }

    void* ReplaceMethod(size_t Index, void* pNewMethod)
    {
        void* pOldMethod = m_pVTable[Index];
        DWORD OldProtect = 0;
        if (!VirtualProtect(&m_pVTable[Index], sizeof(void*), PAGE_EXECUTE_READWRITE, &OldProtect))
        {
            ADD_FAILURE() << "Failed to make the command list method table writable";
            return pOldMethod;
        }
        m_pVTable[Index] = pNewMethod;
        VirtualProtect(&m_pVTable[Index], sizeof(void*), OldProtect, &OldProtect);
        return pOldMethod;
    }

    void** const m_pVTable;

    static SetRootCBVType OrigSetComputeRootCBV;
    static SetRootCBVType OrigSetGraphicsRootCBV;
    static Uint32         NumCalls;
    static UINT           LastRootIndex;
};

RootCBVCallCounter::SetRootCBVType RootCBVCallCounter::OrigSetComputeRootCBV  = nullptr;
RootCBVCallCounter::SetRootCBVType RootCBVCallCounter::OrigSetGraphicsRootCBV = nullptr;
Uint32                             RootCBVCallCounter::NumCalls               = 0;
UINT                               RootCBVCallCounter::LastRootIndex          = 0;

RefCntAutoPtr<IShader> CreateTestShader(const char* Name, SHADER_TYPE Type, const char* Source)
{
    GPUTestingEnvironment* pEnv = GPUTestingEnvironment::GetInstance();

    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc           = {Name, Type, true};
    ShaderCI.SourceLanguage = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.ShaderCompiler = pEnv->GetDefaultCompiler(ShaderCI.SourceLanguage);
    ShaderCI.EntryPoint     = "main";
    ShaderCI.Source         = Source;

    RefCntAutoPtr<IShader> pShader;
    pEnv->GetDevice()->CreateShader(ShaderCI, &pShader);
    return pShader;
}

TEST(RootConstantBufferViewD3D12, Compute)
{
    GPUTestingEnvironment* pEnv    = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice = pEnv->GetDevice();
    if (pDevice->GetDeviceInfo().Type != RENDER_DEVICE_TYPE_D3D12)
        GTEST_SKIP() << "This test is specific to Direct3D12";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    IDeviceContext*                    pContext = pEnv->GetDeviceContext();
    RefCntAutoPtr<IDeviceContextD3D12> pContextD3D12{pContext, IID_DeviceContextD3D12};
    ASSERT_TRUE(pContextD3D12);

    RefCntAutoPtr<IShader> pCS = CreateTestShader("Root CBV test CS", SHADER_TYPE_COMPUTE, R"(
cbuffer cbConstants { uint4 g_Value; }
RWStructuredBuffer<uint> g_Output;
[numthreads(1, 1, 1)]
void main()
{
    InterlockedAdd(g_Output[0], g_Value.x);
}
)");
    ASSERT_TRUE(pCS);

    RefCntAutoPtr<IShader> pNoCBCS = CreateTestShader("Root CBV test CS without constants", SHADER_TYPE_COMPUTE, R"(
RWStructuredBuffer<uint> g_Output;
[numthreads(1, 1, 1)]
void main()
{
    InterlockedAdd(g_Output[0], 1);
}
)");
    ASSERT_TRUE(pNoCBCS);

    Uint32     Total = 0;
    BufferDesc OutputDesc{"Root CBV test output", sizeof(Total), BIND_UNORDERED_ACCESS};
    OutputDesc.Mode              = BUFFER_MODE_STRUCTURED;
    OutputDesc.ElementByteStride = sizeof(Total);
    BufferData             OutputData{&Total, sizeof(Total)};
    RefCntAutoPtr<IBuffer> pOutput;
    pDevice->CreateBuffer(OutputDesc, &OutputData, &pOutput);
    ASSERT_TRUE(pOutput);

    RefCntAutoPtr<IBuffer> pReadback;
    pDevice->CreateBuffer({"Root CBV test readback", sizeof(Total), BIND_NONE, USAGE_STAGING, CPU_ACCESS_READ}, nullptr, &pReadback);
    ASSERT_TRUE(pReadback);

    RefCntAutoPtr<IBuffer> pConstants;
    pDevice->CreateBuffer({"Root CBV test constants", sizeof(Uint32) * 4, BIND_UNIFORM_BUFFER, USAGE_DYNAMIC, CPU_ACCESS_WRITE}, nullptr, &pConstants);
    ASSERT_TRUE(pConstants);

    const Uint32           NativeValue[4] = {100000, 0, 0, 0};
    BufferData             NativeData{NativeValue, sizeof(NativeValue)};
    RefCntAutoPtr<IBuffer> pNativeConstants;
    pDevice->CreateBuffer({"Root CBV test native constants", sizeof(NativeValue), BIND_UNIFORM_BUFFER, USAGE_IMMUTABLE}, &NativeData, &pNativeConstants);
    RefCntAutoPtr<IBufferD3D12> pNativeConstantsD3D12{pNativeConstants, IID_BufferD3D12};
    ASSERT_TRUE(pNativeConstantsD3D12);

    RefCntAutoPtr<IPipelineState>         pPSO, pNoCBPSO;
    RefCntAutoPtr<IShaderResourceBinding> pSRB, pNoCBSRB;

    auto CreatePSO = [&](IShader* pShader, IPipelineState** ppPSO, IShaderResourceBinding** ppSRB) {
        ComputePipelineStateCreateInfoX PsoCI{"Root CBV test"};
        PsoCI.AddShader(pShader);
        PsoCI.PSODesc.ResourceLayout.DefaultVariableType = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
        pDevice->CreateComputePipelineState(PsoCI, ppPSO);
        ASSERT_NE(*ppPSO, nullptr);
        (*ppPSO)->CreateShaderResourceBinding(ppSRB, true);
        ASSERT_NE(*ppSRB, nullptr);
        (*ppSRB)->GetVariableByName(SHADER_TYPE_COMPUTE, "g_Output")->Set(pOutput->GetDefaultView(BUFFER_VIEW_UNORDERED_ACCESS));
    };
    ASSERT_NO_FATAL_FAILURE(CreatePSO(pCS, &pPSO, &pSRB));
    ASSERT_NO_FATAL_FAILURE(CreatePSO(pNoCBCS, &pNoCBPSO, &pNoCBSRB));
    pSRB->GetVariableByName(SHADER_TYPE_COMPUTE, "cbConstants")->Set(pConstants);

    Uint32 Value = 0;

    auto UpdateConstants = [&](Uint32 NewValue) {
        MapHelper<Uint32> Data{pContext, pConstants, MAP_WRITE, MAP_FLAG_DISCARD};
        Data[0] = Value = NewValue;
    };
    auto Bind = [&]() {
        pContext->SetPipelineState(pPSO);
        pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    };
    auto Dispatch = [&]() {
        pContext->DispatchCompute({1, 1, 1});
        Total += Value;
    };

    // Start with an empty command list
    pContext->Flush();
    pContext->InvalidateState();

    RootCBVCallCounter Counter{pContextD3D12->GetD3D12CommandList()};

    UpdateConstants(10);
    Bind();
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 1u);

    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 0u) << "The address did not change";

    Bind();
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 0u) << "The same resources were committed again";

    UpdateConstants(200);
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 1u) << "The buffer was mapped again";

    pContext->SetPipelineState(pNoCBPSO);
    pContext->CommitShaderResources(pNoCBSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->DispatchCompute({1, 1, 1});
    Total += 1;
    Bind();
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 1u) << "The root signature was changed and restored";

    pContext->Flush();
    Bind();
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 1u) << "A new command list was started";

    // Replace the view behind the context
    Uint64 NativeOffset = 0;

    ID3D12Resource* const           pd3d12NativeConstants = pNativeConstantsD3D12->GetD3D12Buffer(NativeOffset, pContext);
    const D3D12_GPU_VIRTUAL_ADDRESS NativeAddress         = pd3d12NativeConstants->GetGPUVirtualAddress() + NativeOffset;

    ID3D12GraphicsCommandList* pd3d12CmdList = pContextD3D12->GetD3D12CommandList();
    pd3d12CmdList->SetComputeRootConstantBufferView(Counter.GetLastRootIndex(), NativeAddress);
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 2u) << "The view was replaced in the native command list";

    pd3d12CmdList->SetComputeRootConstantBufferView(Counter.GetLastRootIndex(), NativeAddress);
    pContext->InvalidateState();
    Bind();
    Dispatch();
    EXPECT_EQ(Counter.GetNumCalls(), 2u) << "The view was replaced and the state was invalidated";

    pContext->CopyBuffer(pOutput, 0, RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                         pReadback, 0, sizeof(Total), RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->WaitForIdle();

    MapHelper<Uint32> Data{pContext, pReadback, MAP_READ, MAP_FLAG_DO_NOT_WAIT};
    ASSERT_NE(static_cast<Uint32*>(Data), nullptr);
    EXPECT_EQ(Data[0], Total);
}

TEST(RootConstantBufferViewD3D12, Graphics)
{
    GPUTestingEnvironment* pEnv    = GPUTestingEnvironment::GetInstance();
    IRenderDevice*         pDevice = pEnv->GetDevice();
    if (pDevice->GetDeviceInfo().Type != RENDER_DEVICE_TYPE_D3D12)
        GTEST_SKIP() << "This test is specific to Direct3D12";

    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    IDeviceContext*                    pContext = pEnv->GetDeviceContext();
    RefCntAutoPtr<IDeviceContextD3D12> pContextD3D12{pContext, IID_DeviceContextD3D12};
    ASSERT_TRUE(pContextD3D12);

    RefCntAutoPtr<IShader> pVS = CreateTestShader("Root CBV test VS", SHADER_TYPE_VERTEX, R"(
float4 main(uint VertexId : SV_VertexID) : SV_Position
{
    return float4(VertexId == 1 ? 3.0 : -1.0, VertexId == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
)");
    ASSERT_TRUE(pVS);

    RefCntAutoPtr<IShader> pPS = CreateTestShader("Root CBV test PS", SHADER_TYPE_PIXEL, R"(
cbuffer cbConstants { float4 g_Color; }
float4 main() : SV_Target
{
    return g_Color;
}
)");
    ASSERT_TRUE(pPS);

    RefCntAutoPtr<IShader> pNoCBPS = CreateTestShader("Root CBV test PS without constants", SHADER_TYPE_PIXEL, R"(
float4 main() : SV_Target
{
    return float4(0.0, 0.0, 0.0, 1.0);
}
)");
    ASSERT_TRUE(pNoCBPS);

    RefCntAutoPtr<ITexture> pRenderTarget = pEnv->CreateTexture("Root CBV test render target", TEX_FORMAT_RGBA8_UNORM, BIND_RENDER_TARGET, 16, 16);
    ASSERT_TRUE(pRenderTarget);

    RefCntAutoPtr<IBuffer> pConstants;
    pDevice->CreateBuffer({"Root CBV test constants", sizeof(float) * 4, BIND_UNIFORM_BUFFER, USAGE_DYNAMIC, CPU_ACCESS_WRITE}, nullptr, &pConstants);
    ASSERT_TRUE(pConstants);

    GraphicsPipelineStateCreateInfoX PsoCI{"Root CBV test"};
    PsoCI
        .AddShader(pVS)
        .AddShader(pPS)
        .AddRenderTarget(TEX_FORMAT_RGBA8_UNORM)
        .SetPrimitiveTopology(PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    PsoCI.GraphicsPipeline.RasterizerDesc.CullMode      = CULL_MODE_NONE;
    PsoCI.GraphicsPipeline.DepthStencilDesc.DepthEnable = False;
    PsoCI.PSODesc.ResourceLayout.DefaultVariableType    = SHADER_RESOURCE_VARIABLE_TYPE_MUTABLE;
    RefCntAutoPtr<IPipelineState> pPSO, pNoCBPSO;
    pDevice->CreateGraphicsPipelineState(PsoCI, &pPSO);
    ASSERT_TRUE(pPSO);

    PsoCI.AddShader(pNoCBPS);
    pDevice->CreateGraphicsPipelineState(PsoCI, &pNoCBPSO);
    ASSERT_TRUE(pNoCBPSO);

    RefCntAutoPtr<IShaderResourceBinding> pSRB;
    pPSO->CreateShaderResourceBinding(&pSRB, true);
    ASSERT_TRUE(pSRB);
    pSRB->GetVariableByName(SHADER_TYPE_PIXEL, "cbConstants")->Set(pConstants);

    auto UpdateConstants = [&](float Red) {
        MapHelper<float> Data{pContext, pConstants, MAP_WRITE, MAP_FLAG_DISCARD};
        Data[0] = Red;
        Data[1] = Data[2] = Data[3] = 1;
    };

    // Start with an empty command list
    pContext->Flush();
    pContext->InvalidateState();

    RootCBVCallCounter Counter{pContextD3D12->GetD3D12CommandList()};

    ITextureView* pRTV = pRenderTarget->GetDefaultView(TEXTURE_VIEW_RENDER_TARGET);
    pContext->SetRenderTargets(1, &pRTV, nullptr, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

    UpdateConstants(0.25f);
    pContext->SetPipelineState(pPSO);
    pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    EXPECT_EQ(Counter.GetNumCalls(), 1u);

    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    EXPECT_EQ(Counter.GetNumCalls(), 0u) << "The address did not change";

    UpdateConstants(0.75f);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    EXPECT_EQ(Counter.GetNumCalls(), 1u) << "The buffer was mapped again";

    pContext->SetPipelineState(pNoCBPSO);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    pContext->SetPipelineState(pPSO);
    pContext->CommitShaderResources(pSRB, RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    pContext->Draw({3, DRAW_FLAG_VERIFY_ALL});
    EXPECT_EQ(Counter.GetNumCalls(), 1u) << "The root signature was changed and restored";
}

} // namespace
