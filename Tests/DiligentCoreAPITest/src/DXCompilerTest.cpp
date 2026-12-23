/*
 *  Copyright 2019-2026 Diligent Graphics LLC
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

#include "DXCompiler.hpp"
#include "GPUTestingEnvironment.hpp"
#include "ShaderSourceFactoryUtils.hpp"
#include "StringTools.hpp"

#include "gtest/gtest.h"

#include <atlcomcli.h>
#include <d3d12shader.h>

#include "dxc/dxcapi.h"

#ifndef NTDDI_WIN10_VB // First defined in Win SDK 10.0.19041.0
#    define D3D_SIT_RTACCELERATIONSTRUCTURE (D3D_SIT_UAV_RWSTRUCTURED_WITH_COUNTER + 1)
#endif

using namespace Diligent;
using namespace Diligent::Testing;

namespace
{

const std::string ReflectionTest_RG = R"hlsl(

#ifdef ASSIGN_BINDINGS
#   define REGISTER(r, s) : register(r, s)
#else
#   define REGISTER(r, s)
#endif

RaytracingAccelerationStructure g_TLAS        REGISTER(t11, space2);
RWTexture2D<float4>             g_ColorBuffer REGISTER(u2,  space1);
Texture2D                       g_Tex[2]      REGISTER(t23, space5);
SamplerState                    g_TexSampler  REGISTER(s15, space4);

cbuffer cbConstants REGISTER(b17, space15)
{
    float4 g_CBData;
}

struct RTPayload
{
    float4 Color;
};

[shader("raygeneration")]
void main()
{
    const float2 uv = float2(DispatchRaysIndex().xy) / float2(DispatchRaysDimensions().xy - 1);

    RayDesc ray;
    ray.Origin    = float3(uv.x, 1.0 - uv.y, -1.0);
    ray.Direction = float3(0.0, 0.0, 1.0);
    ray.TMin      = 0.01;
    ray.TMax      = 10.0;

    RTPayload payload = {float4(0, 0, 0, 0)};
    TraceRay(g_TLAS,         // Acceleration Structure
             RAY_FLAG_NONE,  // Ray Flags
             ~0,             // Instance Inclusion Mask
             0,              // Ray Contribution To Hit Group Index
             1,              // Multiplier For Geometry Contribution To Hit Group Index
             0,              // Miss Shader Index
             ray,
             payload);

    g_ColorBuffer[DispatchRaysIndex().xy] =
        payload.Color +
        g_Tex[0].SampleLevel(g_TexSampler, uv, 0) +
        g_Tex[1].SampleLevel(g_TexSampler, uv, 0) +
        g_CBData;
}
)hlsl";

const wchar_t* DXCArgs[] = {
    L"-Zpc", // Matrices in column-major order
#ifdef DILIGENT_DEBUG
    L"-Zi", // Debug info
    L"-Od"  // Disable optimization

// Silence the following warning:
// no output provided for debug - embedding PDB in shader container.  Use -Qembed_debug to silence this warning.
// L"-Qembed_debug", // Requires DXC1.5+
#else
    L"-O3" // Optimization level 3
#endif
};

TEST(DXCompilerTest, IncludeResolution)
{
    auto pDXC = CreateDXCompiler(DXCompilerTarget::Direct3D12, 0, nullptr);
    ASSERT_TRUE(pDXC);

    auto pShaderSourceFactory = CreateMemoryShaderSourceFactory({
        {"Shaders/Main.hlsl", R"(
#include "Nested/Local.hlsli"

float4 main() : SV_Target
{
    return GetColor();
}
)"},
        {"Shaders/Nested/Local.hlsli", R"(
#include "Config.hlsli"
#include <System.hlsli>
#include "Fallback.hlsli"

float4 GetColor()
{
    return LOCAL_COLOR + SYSTEM_COLOR + FALLBACK_COLOR;
}
)"},
        {"Nested/Local.hlsli", "#error The include must be resolved relative to Shaders/Main.hlsl"},
        {"Shaders/Nested/Config.hlsli", "#define LOCAL_COLOR float4(1.0, 0.0, 0.0, 0.0)"},
        {"Config.hlsli", "#error A local include must be resolved relative to its includer"},
        {"Shaders/Nested/System.hlsli", "#error A system include must not be resolved relative to its includer"},
        {"System.hlsli", "#define SYSTEM_COLOR float4(0.0, 1.0, 0.0, 0.0)"},
        {"Fallback.hlsli", "#define FALLBACK_COLOR float4(0.0, 0.0, 1.0, 1.0)"},
    });
    ASSERT_TRUE(pShaderSourceFactory);

    ShaderCreateInfo ShaderCI;
    ShaderCI.Desc.Name                  = "DXC include resolution test";
    ShaderCI.Desc.ShaderType            = SHADER_TYPE_PIXEL;
    ShaderCI.FilePath                   = "Shaders/Main.hlsl";
    ShaderCI.EntryPoint                 = "main";
    ShaderCI.SourceLanguage             = SHADER_SOURCE_LANGUAGE_HLSL;
    ShaderCI.pShaderSourceStreamFactory = pShaderSourceFactory;

    CComPtr<IDxcBlob>        pDXIL;
    RefCntAutoPtr<IDataBlob> pCompilerOutput;
    pDXC->Compile(ShaderCI, ShaderVersion{6, 0}, nullptr, &pDXIL, nullptr, &pCompilerOutput);

    ASSERT_TRUE(pDXIL) << (pCompilerOutput != nullptr ? static_cast<const char*>(pCompilerOutput->GetConstDataPtr()) : "");
}

TEST(DXCompilerTest, Reflection)
{
    auto pDXC = CreateDXCompiler(DXCompilerTarget::Direct3D12, 0, nullptr);
    ASSERT_TRUE(pDXC);

    auto MaxSM = pDXC->GetMaxShaderModel();
    if (MaxSM > ShaderVersion{6, 6})
    {
        LOG_WARNING_MESSAGE("DXC reports maximum shader model ", MaxSM.Major, "_", MaxSM.Minor, ", but only up to 6_6 is expected by the test");
        MaxSM = ShaderVersion{6, 6};
    }

    for (Uint32 MinorVersion = 3; MinorVersion <= MaxSM.Minor; ++MinorVersion)
    {
        std::wstring Profile = L"lib_6_" + std::to_wstring(MinorVersion);
        LOG_INFO_MESSAGE("Testing shader profile ", NarrowString(Profile));

        IDXCompiler::CompileAttribs CA;
        CA.Source       = ReflectionTest_RG.c_str();
        CA.SourceLength = static_cast<Uint32>(ReflectionTest_RG.length());
        CA.EntryPoint   = L"main";
        CA.Profile      = Profile.c_str();
        CA.pArgs        = DXCArgs;
        CA.ArgsCount    = _countof(DXCArgs);

        DxcDefine Defines[] = {{L"ASSIGN_BINDINGS", L"1"}};
        CA.pDefines         = Defines;
        CA.DefinesCount     = _countof(Defines);

        CComPtr<IDxcBlob> pDXIL, pOutput;
        CA.ppBlobOut        = &pDXIL.p;
        CA.ppCompilerOutput = &pOutput.p;
        pDXC->Compile(CA);
        ASSERT_TRUE(pDXIL) << (pOutput ? std::string{reinterpret_cast<const char*>(pOutput->GetBufferPointer()), pOutput->GetBufferSize()} : "");

        CComPtr<ID3D12ShaderReflection> pReflection;
        pDXC->GetD3D12ShaderReflection(pDXIL, &pReflection);
        ASSERT_TRUE(pReflection);

        D3D12_SHADER_DESC ShaderDesc;
        EXPECT_HRESULT_SUCCEEDED(pReflection->GetDesc(&ShaderDesc));
        EXPECT_EQ(ShaderDesc.BoundResources, 5U);

        D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
        EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TLAS", &BindDesc));
        EXPECT_STREQ(BindDesc.Name, "g_TLAS");
        EXPECT_EQ(BindDesc.Type, D3D_SIT_RTACCELERATIONSTRUCTURE);
        EXPECT_EQ(BindDesc.BindPoint, 11U);
        EXPECT_EQ(BindDesc.BindCount, 1U);
        EXPECT_EQ(BindDesc.Space, 2U);

        EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer", &BindDesc));
        EXPECT_STREQ(BindDesc.Name, "g_ColorBuffer");
        EXPECT_EQ(BindDesc.Type, D3D_SIT_UAV_RWTYPED);
        EXPECT_EQ(BindDesc.BindPoint, 2U);
        EXPECT_EQ(BindDesc.BindCount, 1U);
        EXPECT_EQ(BindDesc.Space, 1U);

        EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex", &BindDesc));
        EXPECT_STREQ(BindDesc.Name, "g_Tex");
        EXPECT_EQ(BindDesc.Type, D3D_SIT_TEXTURE);
        EXPECT_EQ(BindDesc.BindPoint, 23U);
        EXPECT_EQ(BindDesc.BindCount, 2U);
        EXPECT_EQ(BindDesc.Space, 5U);

        EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
        EXPECT_STREQ(BindDesc.Name, "g_TexSampler");
        EXPECT_EQ(BindDesc.Type, D3D_SIT_SAMPLER);
        EXPECT_EQ(BindDesc.BindPoint, 15U);
        EXPECT_EQ(BindDesc.BindCount, 1U);
        EXPECT_EQ(BindDesc.Space, 4U);

        EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants", &BindDesc));
        EXPECT_STREQ(BindDesc.Name, "cbConstants");
        EXPECT_EQ(BindDesc.Type, D3D_SIT_CBUFFER);
        EXPECT_EQ(BindDesc.BindPoint, 17U);
        EXPECT_EQ(BindDesc.BindCount, 1U);
        EXPECT_EQ(BindDesc.Space, 15U);
    }
}

TEST(DXCompilerTest, RemapBindingsRG)
{
    auto pDXC = CreateDXCompiler(DXCompilerTarget::Direct3D12, 0, nullptr);
    ASSERT_TRUE(pDXC);

    auto MaxSM = pDXC->GetMaxShaderModel();
    if (MaxSM > ShaderVersion{6, 6})
    {
        LOG_WARNING_MESSAGE("DXC reports maximum shader model ", MaxSM.Major, "_", MaxSM.Minor, ", but only up to 6_6 is expected by the test");
        MaxSM = ShaderVersion{6, 6};
    }

    for (Uint32 MinorVersion = 3; MinorVersion <= MaxSM.Minor; ++MinorVersion)
    {
        std::wstring Profile = L"lib_6_" + std::to_wstring(MinorVersion);
        LOG_INFO_MESSAGE("Testing shader profile ", NarrowString(Profile));

        IDXCompiler::CompileAttribs CA;
        CA.Source       = ReflectionTest_RG.c_str();
        CA.SourceLength = static_cast<Uint32>(ReflectionTest_RG.length());
        CA.EntryPoint   = L"main";
        CA.Profile      = Profile.c_str();
        CA.pArgs        = DXCArgs;
        CA.ArgsCount    = _countof(DXCArgs);

        CComPtr<IDxcBlob> pDXIL, pOutput;
        CA.ppBlobOut        = &pDXIL.p;
        CA.ppCompilerOutput = &pOutput.p;
        pDXC->Compile(CA);
        ASSERT_TRUE(pDXIL) << (pOutput ? std::string{reinterpret_cast<const char*>(pOutput->GetBufferPointer()), pOutput->GetBufferSize()} : "");

        IDXCompiler::TResourceBindingMap BindigMap;
        // clang-format off
        BindigMap["g_TLAS"]        = { 15, 0, 1, SHADER_RESOURCE_TYPE_ACCEL_STRUCT   };
        BindigMap["g_ColorBuffer"] = {  7, 1, 1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["g_Tex"]         = {101, 0, 2, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_TexSampler"]  = {  0, 2, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["cbConstants"]   = {  9, 0, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["g_AnotherRes"]  = {567, 5, 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        // clang-format on
        CComPtr<IDxcBlob> pRemappedDXIL;
        pDXC->RemapResourceBindings(BindigMap, pDXIL, &pRemappedDXIL);
        ASSERT_TRUE(pRemappedDXIL);

        {
            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TLAS", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 15U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 7U);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 101U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 2U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 9U);
            EXPECT_EQ(BindDesc.Space, 0U);
        }

        // clang-format off
        BindigMap["g_TLAS"]        = {0, 0, 1, SHADER_RESOURCE_TYPE_ACCEL_STRUCT   };
        BindigMap["g_ColorBuffer"] = {1, 0, 1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["g_Tex"]         = {2, 0, 2, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_TexSampler"]  = {0, 1, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["cbConstants"]   = {1, 1, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        // clang-format on
        CComPtr<IDxcBlob> pRemappedDXIL2;
        pDXC->RemapResourceBindings(BindigMap, pRemappedDXIL, &pRemappedDXIL2);
        ASSERT_TRUE(pRemappedDXIL2);

        {
            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL2, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TLAS", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 1U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 2U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 1U);
            EXPECT_EQ(BindDesc.Space, 1U);
        }
    }
}

TEST(DXCompilerTest, RemapBindingsPS_1)
{
    const std::string ShaderSource = R"hlsl(
Texture2D               g_Tex1;
Texture2D               g_Tex2;
SamplerState            g_TexSampler;
SamplerComparisonState  g_CmpSampler;

cbuffer cbConstants1
{
    float4 g_CBData1;

    // compiler will use legacy alignment
    column_major float4x4 g_Matrix;
}

cbuffer cbConstants2
{
    float4 g_CBData2;
}

float4 main() : SV_TARGET
{
    float2 uv = float2(0.0, 1.0);
    return g_Tex1.Sample   (g_TexSampler, uv)      * g_CBData1 +
           g_Tex2.SampleCmp(g_CmpSampler, uv, 0.5) * g_CBData2;
}
)hlsl";

    auto pDXC = CreateDXCompiler(DXCompilerTarget::Direct3D12, 0, nullptr);
    ASSERT_TRUE(pDXC);

    auto MaxSM = pDXC->GetMaxShaderModel();
    if (MaxSM > ShaderVersion{6, 6})
    {
        LOG_WARNING_MESSAGE("DXC reports maximum shader model ", MaxSM.Major, "_", MaxSM.Minor, ", but only up to 6_6 is expected by the test");
        MaxSM = ShaderVersion{6, 6};
    }

    for (Uint32 MinorVersion = 0; MinorVersion <= MaxSM.Minor; ++MinorVersion)
    {
        std::wstring Profile = L"ps_6_" + std::to_wstring(MinorVersion);
        LOG_INFO_MESSAGE("Testing shader profile ", NarrowString(Profile));

        IDXCompiler::CompileAttribs CA;
        CA.Source       = ShaderSource.c_str();
        CA.SourceLength = static_cast<Uint32>(ShaderSource.length());
        CA.EntryPoint   = L"main";
        CA.Profile      = Profile.c_str();
        CA.pArgs        = DXCArgs;
        CA.ArgsCount    = _countof(DXCArgs);

        CComPtr<IDxcBlob> pDXIL, pOutput;
        CA.ppBlobOut        = &pDXIL.p;
        CA.ppCompilerOutput = &pOutput.p;
        pDXC->Compile(CA);
        ASSERT_TRUE(pDXIL) << (pOutput ? std::string{reinterpret_cast<const char*>(pOutput->GetBufferPointer()), pOutput->GetBufferSize()} : "");

        IDXCompiler::TResourceBindingMap BindigMap;
        // clang-format off
        BindigMap["g_Tex1"]       = {101, 0, 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_Tex2"]       = { 22, 0, 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_TexSampler"] = {  2, 0, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["g_CmpSampler"] = {  6, 0, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["cbConstants1"] = {  9, 0, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["cbConstants2"] = {  3, 0, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["g_AnotherRes"] = {567, 0, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        // clang-format on

        CComPtr<IDxcBlob> pRemappedDXIL;
        pDXC->RemapResourceBindings(BindigMap, pDXIL, &pRemappedDXIL);
        ASSERT_TRUE(pRemappedDXIL);

        {
            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 101U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 22U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 2U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_CmpSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 6U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 9U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 3U);
            EXPECT_EQ(BindDesc.Space, 0U);
        }

        BindigMap.clear();
        // clang-format off
        BindigMap["g_Tex1"]       = {  0, 2, 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_Tex2"]       = { 55, 4, 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_TexSampler"] = {  1, 2, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["g_CmpSampler"] = {  4, 5, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["cbConstants1"] = {  8, 3, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["cbConstants2"] = {  4, 6, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["g_AnotherRes"] = {567, 0, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
        // clang-format on

        pRemappedDXIL = nullptr;
        pDXC->RemapResourceBindings(BindigMap, pDXIL, &pRemappedDXIL);
        ASSERT_TRUE(pRemappedDXIL);

        {
            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 2U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 55U);
            EXPECT_EQ(BindDesc.Space, 4U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 1U);
            EXPECT_EQ(BindDesc.Space, 2U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_CmpSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 4U);
            EXPECT_EQ(BindDesc.Space, 5U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 8U);
            EXPECT_EQ(BindDesc.Space, 3U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("cbConstants2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 4U);
            EXPECT_EQ(BindDesc.Space, 6U);
        }
    }
}

// Verify complete quoted buffer names when remapping original and already patched DXIL.
TEST(DXCompilerTest, RemapBindingsPS_Globals)
{
    const std::string ShaderSource = R"hlsl(
// Global-scope uniforms are placed in the implicit $Globals constant buffer
float4 g_Tint;

cbuffer $Globals$Other
{
    float4 g_OtherTint;
}

Texture2D    g_Tex;
SamplerState g_TexSampler;

float4 main(float2 uv : TEXCOORD0) : SV_TARGET
{
    return g_Tex.Sample(g_TexSampler, uv) * g_Tint + g_OtherTint;
}
)hlsl";

    auto pDXC = CreateDXCompiler(DXCompilerTarget::Direct3D12, 0, nullptr);
    ASSERT_TRUE(pDXC);

    auto MaxSM = pDXC->GetMaxShaderModel();
    if (MaxSM > ShaderVersion{6, 6})
    {
        LOG_WARNING_MESSAGE("DXC reports maximum shader model ", MaxSM.Major, "_", MaxSM.Minor, ", but only up to 6_6 is expected by the test");
        MaxSM = ShaderVersion{6, 6};
    }

    for (Uint32 MinorVersion = 0; MinorVersion <= MaxSM.Minor; ++MinorVersion)
    {
        std::wstring Profile = L"ps_6_" + std::to_wstring(MinorVersion);
        LOG_INFO_MESSAGE("Testing shader profile ", NarrowString(Profile));

        IDXCompiler::CompileAttribs CA;
        CA.Source       = ShaderSource.c_str();
        CA.SourceLength = static_cast<Uint32>(ShaderSource.length());
        CA.EntryPoint   = L"main";
        CA.Profile      = Profile.c_str();
        CA.pArgs        = DXCArgs;
        CA.ArgsCount    = _countof(DXCArgs);

        CComPtr<IDxcBlob> pDXIL, pOutput;
        CA.ppBlobOut        = &pDXIL.p;
        CA.ppCompilerOutput = &pOutput.p;
        pDXC->Compile(CA);
        ASSERT_TRUE(pDXIL) << (pOutput ? std::string{reinterpret_cast<const char*>(pOutput->GetBufferPointer()), pOutput->GetBufferSize()} : "");

        for (Uint32 RemapPass = 0; RemapPass < 2; ++RemapPass)
        {
            SCOPED_TRACE(RemapPass);
            IDXCompiler::TResourceBindingMap BindingMap;
            // clang-format off
            BindingMap["$Globals"]       = { 12 + RemapPass, 3, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
            BindingMap["$Globals$Other"] = { 15 + RemapPass, 4, 1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
            BindingMap["g_Tex"]          = {101 + RemapPass, 1, 1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
            BindingMap["g_TexSampler"]   = {  2 + RemapPass, 2, 1, SHADER_RESOURCE_TYPE_SAMPLER        };
            // clang-format on

            CComPtr<IDxcBlob> pRemappedDXIL;
            pDXC->RemapResourceBindings(BindingMap, pDXIL, &pRemappedDXIL);
            ASSERT_TRUE(pRemappedDXIL);

            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("$Globals", &BindDesc));
            EXPECT_EQ(BindDesc.Type, D3D_SIT_CBUFFER);
            EXPECT_EQ(BindDesc.BindPoint, 12U + RemapPass);
            EXPECT_EQ(BindDesc.Space, 3U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("$Globals$Other", &BindDesc));
            EXPECT_EQ(BindDesc.Type, D3D_SIT_CBUFFER);
            EXPECT_EQ(BindDesc.BindPoint, 15U + RemapPass);
            EXPECT_EQ(BindDesc.Space, 4U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 101U + RemapPass);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 2U + RemapPass);
            EXPECT_EQ(BindDesc.Space, 2U);

            pDXIL = pRemappedDXIL;
        }
    }
}

TEST(DXCompilerTest, RemapBindingsPS_2)
{
    const std::string ShaderSource = R"hlsl(
Texture2D     g_Tex[4] : register(t91, space7);
Texture3D     g_Tex3D : register(t527);
SamplerState  g_TexSampler;

RWTexture2D<float4> g_ColorBuffer1;
RWTexture2D<float4> g_ColorBuffer2;
RWTexture2D<float4> g_ColorBuffer3;

StructuredBuffer<float4> g_Buffer1[5] : register(t29, space5);
RWByteAddressBuffer      g_Buffer2[] : register(u5, space1);

struct Matrix
{
    // compiler will use legacy alignment
    column_major float4x4 m;
};
StructuredBuffer<Matrix> g_MatrixBuffer;

// try to break resource type detection
cbuffer Texture2DConstants
{
    uint2 Range1;
    uint2 Range2;
};

struct CBData
{
	float4 f4;
	uint4  u4;
};
ConstantBuffer<CBData> g_CB[];

float4 main(in float4 f4Position : SV_Position) : SV_TARGET
{
    float2 UV  = f4Position.xy;
    int2   pos = int2(1,2);

    g_ColorBuffer1[pos] = g_Buffer1[3][1];
    g_ColorBuffer2[pos] = g_ColorBuffer3[pos];

    uint4 col = uint4(0, 1, 2, 3);
    for (uint j = Range2.x; j < Range2.y; ++j)
    {
        g_Buffer2[j].Store4((j+1)*4, col);
        col += g_Buffer2[j].Load4(j*4);
    }

    return g_Tex[1].Sample(g_TexSampler, UV) *
           g_Tex[3].Sample(g_TexSampler, UV) +
           g_Tex3D.Sample(g_TexSampler, UV.xxy) +
           g_Buffer1[1][9] * g_Buffer1[4][100] +
           g_MatrixBuffer[3].m[0] + 
           g_Buffer1[Range2.x + 1][26] + 
           g_CB[15].f4 +
           g_CB[Range2.y + 5].f4;
}
)hlsl";

    auto pDXC = CreateDXCompiler(DXCompilerTarget::Direct3D12, 0, nullptr);
    ASSERT_TRUE(pDXC);

    auto MaxSM = pDXC->GetMaxShaderModel();
    if (MaxSM > ShaderVersion{6, 6})
    {
        LOG_WARNING_MESSAGE("DXC reports maximum shader model ", MaxSM.Major, "_", MaxSM.Minor, ", but only up to 6_6 is expected by the test");
        MaxSM = ShaderVersion{6, 6};
    }

    if (pDXC->GetVersion() <= Version{1, 3})
    {
        GTEST_SKIP() << "DXC version 1.3 or older does not support ConstantBuffer<...> syntax";
    }

    for (Uint32 MinorVersion = 0; MinorVersion <= MaxSM.Minor; ++MinorVersion)
    {
        std::wstring Profile = L"ps_6_" + std::to_wstring(MinorVersion);
        LOG_INFO_MESSAGE("Testing shader profile ", NarrowString(Profile));

        IDXCompiler::CompileAttribs CA;
        CA.Source       = ShaderSource.c_str();
        CA.SourceLength = static_cast<Uint32>(ShaderSource.length());
        CA.EntryPoint   = L"main";
        CA.Profile      = Profile.c_str();
        CA.pArgs        = DXCArgs;
        CA.ArgsCount    = _countof(DXCArgs);

        CComPtr<IDxcBlob> pDXIL, pOutput;
        CA.ppBlobOut        = &pDXIL.p;
        CA.ppCompilerOutput = &pOutput.p;
        pDXC->Compile(CA);
        ASSERT_TRUE(pDXIL) << (pOutput ? std::string{reinterpret_cast<const char*>(pOutput->GetBufferPointer()), pOutput->GetBufferSize()} : "");

        IDXCompiler::TResourceBindingMap BindigMap;
        // clang-format off
        BindigMap["g_Tex"]              = {101, 0,  4, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_Tex3D"]            = { 22, 0,  1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_TexSampler"]       = {  0, 0,  1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["g_Buffer1"]          = {  9, 0,  5, SHADER_RESOURCE_TYPE_BUFFER_SRV     };
        BindigMap["g_Buffer2"]          = {  0, 1, 10, SHADER_RESOURCE_TYPE_BUFFER_UAV     };
        BindigMap["g_ColorBuffer1"]     = {180, 0,  1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["g_ColorBuffer2"]     = {333, 0,  1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["g_ColorBuffer3"]     = {  1, 0,  1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["Texture2DConstants"] = {  8, 0,  1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["g_MatrixBuffer"]     = { 14, 0,  1, SHADER_RESOURCE_TYPE_BUFFER_SRV     };
        BindigMap["g_CB"]               = {316, 0,  1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER };
        BindigMap["g_AnotherRes"]       = {567, 0,  1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        // clang-format on
        CComPtr<IDxcBlob> pRemappedDXIL;
        pDXC->RemapResourceBindings(BindigMap, pDXIL, &pRemappedDXIL);
        ASSERT_TRUE(pRemappedDXIL);

        {
            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 101U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex3D", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 22U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Buffer1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 9U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Buffer2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 180U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 333U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer3", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 1U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("Texture2DConstants", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 8U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_CB", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 316U);
            EXPECT_EQ(BindDesc.Space, 0U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_MatrixBuffer", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 14U);
            EXPECT_EQ(BindDesc.Space, 0U);
        }

        BindigMap.clear();
        // clang-format off
        BindigMap["g_Tex"]              = { 77,   1,   4, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_Tex3D"]            = { 90,   1,   1, SHADER_RESOURCE_TYPE_TEXTURE_SRV    };
        BindigMap["g_TexSampler"]       = {  0,   1,   1, SHADER_RESOURCE_TYPE_SAMPLER        };
        BindigMap["g_Buffer1"]          = { 15,   6,   5, SHADER_RESOURCE_TYPE_BUFFER_SRV     };
        BindigMap["g_Buffer2"]          = {  2,   7, 100, SHADER_RESOURCE_TYPE_BUFFER_UAV     };
        BindigMap["g_ColorBuffer1"]     = { 33,   6,   1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["g_ColorBuffer2"]     = { 10, 100,   1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["g_ColorBuffer3"]     = { 11, 100,   1, SHADER_RESOURCE_TYPE_TEXTURE_UAV    };
        BindigMap["Texture2DConstants"] = {  9,   3,   1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        BindigMap["g_MatrixBuffer"]     = { 10,   5,   1, SHADER_RESOURCE_TYPE_BUFFER_SRV     };
        BindigMap["g_CB"]               = {132,   8,   1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER };
        BindigMap["g_AnotherRes"]       = {567,   0,   1, SHADER_RESOURCE_TYPE_CONSTANT_BUFFER};
        // clang-format on
        pRemappedDXIL = nullptr;
        pDXC->RemapResourceBindings(BindigMap, pDXIL, &pRemappedDXIL);
        ASSERT_TRUE(pRemappedDXIL);

        {
            CComPtr<ID3D12ShaderReflection> pReflection;
            pDXC->GetD3D12ShaderReflection(pRemappedDXIL, &pReflection);
            ASSERT_TRUE(pReflection);

            D3D12_SHADER_INPUT_BIND_DESC BindDesc = {};
            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 77U);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Tex3D", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 90U);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_TexSampler", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 0U);
            EXPECT_EQ(BindDesc.Space, 1U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Buffer1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 15U);
            EXPECT_EQ(BindDesc.Space, 6U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_Buffer2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 2U);
            EXPECT_EQ(BindDesc.Space, 7U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer1", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 33U);
            EXPECT_EQ(BindDesc.Space, 6U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer2", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 10U);
            EXPECT_EQ(BindDesc.Space, 100U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_ColorBuffer3", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 11U);
            EXPECT_EQ(BindDesc.Space, 100U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("Texture2DConstants", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 9U);
            EXPECT_EQ(BindDesc.Space, 3U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_CB", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 132U);
            EXPECT_EQ(BindDesc.Space, 8U);

            EXPECT_HRESULT_SUCCEEDED(pReflection->GetResourceBindingDescByName("g_MatrixBuffer", &BindDesc));
            EXPECT_EQ(BindDesc.BindPoint, 10U);
            EXPECT_EQ(BindDesc.Space, 5U);
        }
    }
}

} // namespace
